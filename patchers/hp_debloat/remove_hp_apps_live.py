#!/usr/bin/env python3
r"""
remove_hp_apps_live.py — Safe, allowlisted, zero-corruption live HP bloatware uninstaller
for OnePlus 3 running W10M 10.0.14393.953 (HP Elite x3 FFU).

HOW IT WORKS:
  Calls W10M's official Windows.Management.Deployment.PackageManager.RemovePackageAsync
  over USB loopback (IpOverUsbSvc) via:
    - Primary backend (--backend wdp, default):
        Windows Device Portal REST API at http://127.0.0.1:10080 (forwarded by IpOverUsbSvc
        [Web] to 127.0.0.1:80, or auto-followed via 302 redirect to self-signed HTTPS /
        IpOverUsbSvc [WebHttps] 127.0.0.1:10443):
          GET    /api/app/packagemanager/packages
          DELETE /api/app/packagemanager/package?package=<PackageFullName>
          GET    /api/app/packagemanager/state   (if async HTTP 202)
        Handles self-signed WDP TLS certificates (`ssl._create_unverified_context()`),
        resolves 301/302/307/308 redirects once on initial GET so subsequent DELETE requests
        hit the resolved https:// endpoint directly (never mangled to GET by redirectors),
        and automatically captures & forwards `CSRF-Token` cookie -> `X-CSRF-Token` header.
    - Secondary backend (--backend winappdeploy):
        Windows 10 SDK WinAppDeployCmd.exe over IpOverUsbSvc [WPSirep] (127.0.0.1:29917):
          WinAppDeployCmd.exe uninstall -package <PackageFullName> -ip 127.0.0.1

  Using the OS's own PackageManager atomically cleans ALL 6 OS stores with zero corruption:
    1. StateRepository-Machine.srd
    2. StateRepository-Deployment.srd
    3. SOFTWARE\Classes\Local Settings\...\PackageRepository & SecurityManager
    4. Start Screen TileDataLayer live tiles
    5. C:\Data\Programs\WindowsApps\AD2F1837.*
    6. C:\Data\Users\DefApps\AppData\Local\Packages\AD2F1837.* & all 14+ HP background tasks

SAFETY GUARANTEES:
  - Strict explicit allowlist of the 11 verified HP Inc. (AD2F1837.* / v10z8vjag6ke6) apps
    plus optional HP-preinstalled WinZip OEM (default ON; pass --keep-winzip to preserve)
    and optional Microsoft Remote Desktop (default OFF; pass --include-rdp to remove).
  - Unbypassable hard denylist guard protecting Microsoft/Windows OS, Continuum (42EB8343),
    MiracastView (906BEEDA), Settings, Store, Camera, Groove, Phone, VCLibs, .NET.Native,
    Qualcomm, FIH, NXP, and MMO packages.
  - Post-removal live re-query asserting 0 target HP apps remain AND all critical OS apps intact.
  - Built-in --dry-run and --self-test (tests BOTH direct HTTP AND real 302->self-signed-HTTPS
    with CSRF-Token cookie/X-CSRF-Token enforcement, seeded from the real 188-package SRD).
"""
import argparse
import datetime
import json
import sqlite3
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path

# 11 verified HP Inc. (PublisherId = v10z8vjag6ke6) apps from live StateRepository-Machine.srd
HP_ALLOWLIST_FAMILIES = {
    "AD2F1837.29906868EB4DC_v10z8vjag6ke6": "HP 12C Financial Calculator for X3",
    "AD2F1837.HPDisplayTools_v10z8vjag6ke6": "HP Display Tools",
    "AD2F1837.HPEmergencyCall_v10z8vjag6ke6": "HP Emergency Call",
    "AD2F1837.HPGarage_v10z8vjag6ke6": "HP Device Hub",
    "AD2F1837.HPMobileHardwareDiagnostics_v10z8vjag6ke6": "HP Mobile Hardware Diagnostics",
    "AD2F1837.HPOOBEWinMobile_v10z8vjag6ke6": "HP Elite X3 Registration",
    "AD2F1837.HPPicks_v10z8vjag6ke6": "HP Picks",
    "AD2F1837.HPPrinterControl_v10z8vjag6ke6": "HP All-in-One Printer Remote",
    "AD2F1837.HPSalesforceLauncher_v10z8vjag6ke6": "HP Salesforce Launcher",
    "AD2F1837.HPSettings_v10z8vjag6ke6": "HP Double Tap / HP Settings",
    "AD2F1837.HPWorkspace_v10z8vjag6ke6": "HP Workspace",
}

WINZIP_OEM_FAMILY = "WinZipComputing.WinZipUniversalOEM_3ykzqggjzj4z0"
MS_RDP_FAMILY = "Microsoft.RemoteDesktop_8wekyb3d8bbwe"

# Unbypassable safety denylist substrings (case-insensitive)
HARD_DENY_SUBSTRINGS = (
    "42eb8343-f0bf-4208-bcc6-52f5e308e81b",  # Microsoft Continuum
    "906beeda-b7e6-4ddc-ba8d-ad5031223ef9",  # Microsoft MiracastView
    "windows.immersivecontrolpanel",
    "microsoft.windowsstore",
    "microsoft.windowscamera",
    "microsoft.zunemusic",
    "microsoft.commsphone",
    "microsoft.messaging",
    "microsoft.microsoftedge",
    "microsoft.vclibs",
    "microsoft.net.native",
    "windows.shell",
    "windows.system",
    "windows.cortana",
    "windows.cbs",
    "qualcomm",
    "fih.",
    "nxp.",
    "mmo.",
)

# Critical OS families verified present before & after debloat
CRITICAL_OS_FAMILIES = (
    "42EB8343-F0BF-4208-BCC6-52F5E308E81B_8wekyb3d8bbwe",  # Continuum
    "906BEEDA-B7E6-4DDC-BA8D-AD5031223EF9_8wekyb3d8bbwe",  # MiracastView
    "Microsoft.WindowsStore_8wekyb3d8bbwe",
    "Microsoft.WindowsCamera_8wekyb3d8bbwe",
    "Microsoft.ZuneMusic_8wekyb3d8bbwe",
    "Microsoft.CommsPhone_8wekyb3d8bbwe",
)

DEFAULT_WINAPPDEPLOY = Path(
    r"C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\WinAppDeployCmd.exe"
)


class _NoRedirectHandler(urllib.request.HTTPRedirectHandler):
    """Prevent urllib from silently following redirects (which mangles DELETE -> GET)."""

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


class WdpSession:
    """HTTP/HTTPS session for Windows Device Portal with self-signed TLS, 302 resolution, and CSRF."""

    def __init__(self, base_url: str, fallback_https_url: str = "https://127.0.0.1:10443"):
        self.initial_base_url = base_url.rstrip("/")
        self.base_url = self.initial_base_url
        self.fallback_https_url = fallback_https_url.rstrip("/") if fallback_https_url else None
        self.ssl_ctx = ssl._create_unverified_context()
        self.opener = urllib.request.build_opener(
            _NoRedirectHandler(),
            urllib.request.HTTPSHandler(context=self.ssl_ctx),
        )
        self.cookies = {}
        self.csrf_token = None
        self.resolved = False

    def _absorb_headers(self, headers):
        if headers is None:
            return
        set_cookies = headers.get_all("Set-Cookie") if hasattr(headers, "get_all") else []
        if not set_cookies and "Set-Cookie" in headers:
            set_cookies = [headers["Set-Cookie"]]
        for raw_sc in set_cookies or []:
            first = raw_sc.split(";", 1)[0].strip()
            if "=" in first:
                k, v = first.split("=", 1)
                k = k.strip()
                v = v.strip()
                if k:
                    self.cookies[k] = v
                    if k.lower() == "csrf-token" and v:
                        self.csrf_token = v

    def _build_headers(self, method: str) -> dict:
        hdrs = {}
        if self.cookies:
            hdrs["Cookie"] = "; ".join(f"{k}={v}" for k, v in self.cookies.items())
        if self.csrf_token:
            hdrs["X-CSRF-Token"] = self.csrf_token
        if method.upper() in ("DELETE", "POST", "PUT"):
            hdrs["Origin"] = self.base_url
            hdrs["Referer"] = self.base_url + "/"
        return hdrs

    def raw_request(self, url: str, method: str = "GET", timeout: int = 120):
        req = urllib.request.Request(url, method=method, headers=self._build_headers(method))
        try:
            with self.opener.open(req, timeout=timeout) as resp:
                self._absorb_headers(resp.headers)
                body = resp.read().decode("utf-8", errors="replace")
                data = _safe_json(body)
                return resp.status, data, body, resp.headers
        except urllib.error.HTTPError as e:
            self._absorb_headers(e.headers)
            body = e.read().decode("utf-8", errors="replace") if e.fp else ""
            data = _safe_json(body)
            return e.code, data, body, e.headers

    def resolve(self, probe_path: str = "/api/app/packagemanager/packages", timeout: int = 30):
        """Resolve any initial 301/302/307/308 redirect (e.g. HTTP -> self-signed HTTPS) once."""
        if self.resolved:
            return self.base_url
        cur_url = self.base_url + probe_path
        for hop in range(5):
            try:
                status, data, body, headers = self.raw_request(cur_url, "GET", timeout=timeout)
            except (urllib.error.URLError, OSError) as exc:
                parsed = urllib.parse.urlparse(cur_url)
                if (
                    self.fallback_https_url
                    and parsed.scheme == "https"
                    and parsed.hostname in ("127.0.0.1", "localhost")
                    and (parsed.port in (None, 443))
                    and self.base_url != self.fallback_https_url
                ):
                    print(f"[WDP] {cur_url} unreachable ({exc}); retrying IpOverUsb WebHttps {self.fallback_https_url}")
                    self.base_url = self.fallback_https_url
                    cur_url = self.base_url + probe_path
                    continue
                raise

            if status in (301, 302, 307, 308):
                loc = headers.get("Location") if headers else None
                if not loc:
                    raise RuntimeError(f"HTTP {status} from {cur_url} without Location header")
                next_url = urllib.parse.urljoin(cur_url, loc)
                p = urllib.parse.urlparse(next_url)
                new_base = f"{p.scheme}://{p.netloc}"
                print(f"[WDP] Resolved HTTP {status} redirect: {self.base_url} -> {new_base} (Location={loc})")
                self.base_url = new_base
                cur_url = next_url
                continue

            self.resolved = True
            return self.base_url

        raise RuntimeError(f"Too many redirects resolving WDP base URL from {self.initial_base_url}")

    def request_json(self, path_and_query: str, method: str = "GET", timeout: int = 120):
        if not self.resolved:
            self.resolve(timeout=min(timeout, 30))
        url = self.base_url + path_and_query
        status, data, body, headers = self.raw_request(url, method=method, timeout=timeout)

        # Handle unexpected per-endpoint redirect (307/308 or 301/302) preserving exact HTTP method
        if status in (301, 302, 307, 308) and headers and headers.get("Location"):
            next_url = urllib.parse.urljoin(url, headers["Location"])
            p = urllib.parse.urlparse(next_url)
            self.base_url = f"{p.scheme}://{p.netloc}"
            print(f"[WDP] Followed {method} HTTP {status} -> {next_url} (preserving {method})")
            status, data, body, headers = self.raw_request(next_url, method=method, timeout=timeout)

        # If a mutating call returns 403 and we haven't harvested a CSRF cookie from `/` yet, refresh once
        if status == 403 and method.upper() in ("DELETE", "POST", "PUT"):
            old_csrf = self.csrf_token
            self.raw_request(self.base_url + "/", method="GET", timeout=15)
            if self.csrf_token and self.csrf_token != old_csrf:
                print("[WDP] Refreshed CSRF-Token from GET /; retrying", method)
                status, data, body, headers = self.raw_request(self.base_url + path_and_query, method=method, timeout=timeout)

        return status, data, body


def _safe_json(body: str):
    if not body or not body.strip():
        return {}
    try:
        return json.loads(body)
    except Exception:
        return {"raw": body}


def http_json(url: str, method: str = "GET", timeout: int = 120, session: WdpSession = None):
    """Backwards-compatible helper using unverified SSL + redirect-preserving WdpSession."""
    p = urllib.parse.urlparse(url)
    base = f"{p.scheme}://{p.netloc}"
    path_q = p.path + (f"?{p.query}" if p.query else "")
    sess = session or WdpSession(base)
    return sess.request_json(path_q, method=method, timeout=timeout)


def build_allowed_families(include_winzip: bool, include_rdp: bool) -> dict:
    allowed = dict(HP_ALLOWLIST_FAMILIES)
    if include_winzip:
        allowed[WINZIP_OEM_FAMILY] = "WinZip Universal (OEM, HP preinstalled)"
    if include_rdp:
        allowed[MS_RDP_FAMILY] = "Microsoft Remote Desktop (optional)"
    return allowed


def assert_safe_to_remove(full_name: str, family_name: str, allowed_families: dict, include_rdp: bool):
    fn_l = full_name.lower()
    fam_l = family_name.lower()

    # 1. Hard denylist always wins
    for bad in HARD_DENY_SUBSTRINGS:
        if bad in fn_l or bad in fam_l:
            raise RuntimeError(f"SAFETY GUARD BLOCKED PROTECTED PACKAGE: {full_name} (matched '{bad}')")

    # 2. Never touch Microsoft.* or Windows.* unless explicit --include-rdp for Microsoft.RemoteDesktop ONLY
    if fn_l.startswith("windows.") or fam_l.startswith("windows."):
        raise RuntimeError(f"SAFETY GUARD BLOCKED WINDOWS PACKAGE: {full_name}")
    if fn_l.startswith("microsoft.") or fam_l.startswith("microsoft."):
        if not (include_rdp and fam_l == MS_RDP_FAMILY.lower()):
            raise RuntimeError(f"SAFETY GUARD BLOCKED MICROSOFT PACKAGE: {full_name}")

    # 3. Must match explicit allowlist
    allowed_lower = {k.lower() for k in allowed_families}
    if fam_l not in allowed_lower:
        raise RuntimeError(f"SAFETY GUARD BLOCKED NON-ALLOWLISTED PACKAGE: {full_name} (family={family_name})")


def wdp_list_packages(session: WdpSession, timeout: int = 30) -> list:
    path = "/api/app/packagemanager/packages"
    status, data, body = session.request_json(path, "GET", timeout=timeout)
    if status != 200:
        raise RuntimeError(f"GET {session.base_url}{path} failed with HTTP {status}: {body[:300]}")
    pkgs = data.get("InstalledPackages")
    if pkgs is None:
        raise RuntimeError(f"Unexpected WDP response (missing InstalledPackages): {list(data.keys())}")
    return pkgs


def wdp_wait_idle(session: WdpSession, max_wait_s: int = 90):
    path = "/api/app/packagemanager/state"
    deadline = time.time() + max_wait_s
    while time.time() < deadline:
        status, data, _ = session.request_json(path, "GET", timeout=15)
        if status == 204:
            return True, data
        if status == 200:
            if data.get("Reason") == "Installation is running":
                time.sleep(1.0)
                continue
            return data.get("Success", True), data
        if status == 500:
            return False, data
        time.sleep(1.0)
    return False, {"Reason": "Timed out waiting for /api/app/packagemanager/state"}


def wdp_remove_package(session: WdpSession, full_name: str, retries: int = 5):
    qs = urllib.parse.urlencode({"package": full_name})
    path = "/api/app/packagemanager/package?" + qs
    for attempt in range(1, retries + 1):
        status, data, body = session.request_json(path, "DELETE", timeout=180)
        if status in (200, 204):
            return True, status, data
        if status == 202:
            ok, st_data = wdp_wait_idle(session)
            return ok, status, st_data
        reason = str(data.get("Reason", body))
        if "Another deployment is running" in reason and attempt < retries:
            time.sleep(2.0)
            continue
        return False, status, data
    return False, 500, {"Reason": "Exceeded retries"}


def canonical_family(pkg: dict) -> str:
    """Derive canonical '<Name>_<PublisherId>' family from PackageFullName.

    W10M 14393 WebManagement.exe (VA 0x46b47c + 0x46bca2) populates JSON 'PackageFamilyName'
    from IPackageFamily::get_Name() (e.g. 'AD2F1837.HPSettings' WITHOUT '_v10z8vjag6ke6'),
    while 'PackageFullName' always carries the complete '<Name>_<Ver>_<Arch>_<Res>_<PubId>'.
    """
    full = (pkg.get("PackageFullName") or "").strip()
    fam = (pkg.get("PackageFamilyName") or "").strip()
    if "_" in full:
        parts = full.split("_")
        if len(parts) >= 2 and parts[0] and parts[-1]:
            return f"{parts[0]}_{parts[-1]}"
    return fam


def select_targets(installed_pkgs: list, allowed_families: dict, include_rdp: bool):
    allowed_lower = {k.lower(): (k, v) for k, v in allowed_families.items()}
    main_targets = []
    other_targets = []
    for pkg in installed_pkgs:
        full = (pkg.get("PackageFullName") or "").strip()
        fam = canonical_family(pkg)
        if fam.lower() in allowed_lower:
            assert_safe_to_remove(full, fam, allowed_families, include_rdp)
            entry = {
                "PackageFullName": full,
                "PackageFamilyName": fam,
                "RawPackageFamilyName": pkg.get("PackageFamilyName", ""),
                "DisplayName": allowed_lower[fam.lower()][1],
                "CanUninstall": pkg.get("CanUninstall"),
                "UninstallDeniedReason": pkg.get("UninstallDeniedReason"),
            }
            if "_neutral_~_" in full or "_neutral_split." in full:
                other_targets.append(entry)
            else:
                main_targets.append(entry)
    main_targets.sort(key=lambda x: x["PackageFullName"])
    other_targets.sort(key=lambda x: x["PackageFullName"])
    return main_targets, other_targets


def run_wdp_debloat(base_url: str, include_winzip: bool, include_rdp: bool, dry_run: bool, report_path: Path = None):
    allowed = build_allowed_families(include_winzip, include_rdp)
    session = WdpSession(base_url)
    session.resolve()
    before_pkgs = wdp_list_packages(session)
    before_fams = {canonical_family(p).lower() for p in before_pkgs}
    present_critical = [f for f in CRITICAL_OS_FAMILIES if f.lower() in before_fams]
    sample_raw = before_pkgs[:3]

    main_targets, other_targets = select_targets(before_pkgs, allowed, include_rdp)
    print(f"Connected to {session.base_url} (csrf={'yes' if session.csrf_token else 'none'}): {len(before_pkgs)} installed packages enumerated.")
    print(f"Critical OS apps seen: {len(present_critical)}/{len(CRITICAL_OS_FAMILIES)} ({present_critical})")
    if sample_raw:
        print(f"Sample raw WDP package[0]: {json.dumps(sample_raw[0])[:240]}")
    print(f"Matched {len(main_targets)} main target app(s) (+ {len(other_targets)} split/bundle entries):")
    for t in main_targets:
        print(f"  - {t['PackageFullName']}  [{t['DisplayName']}]  CanUninstall={t['CanUninstall']} DeniedReason={t['UninstallDeniedReason']}")

    if len(present_critical) == 0:
        raise RuntimeError(
            f"SANITY ABORT: 0/{len(CRITICAL_OS_FAMILIES)} critical OS apps recognized out of {len(before_pkgs)} packages! "
            f"Sample raw packages: {sample_raw}"
        )

    results = []
    if dry_run:
        print("[DRY-RUN] No packages were modified.")
        report = {
            "mode": "dry_run",
            "initial_url": base_url,
            "resolved_url": session.base_url,
            "csrf_captured": bool(session.csrf_token),
            "before_count": len(before_pkgs),
            "targets": main_targets,
            "critical_os_present_before": present_critical,
            "sample_raw_packages": sample_raw,
        }
        if report_path:
            report_path.write_text(json.dumps(report, indent=2), encoding="utf-8")
        return report

    # Remove main packages first (PackageManager automatically removes parent bundle & resource splits)
    for t in main_targets:
        pfn = t["PackageFullName"]
        fam = t["PackageFamilyName"]
        assert_safe_to_remove(pfn, fam, allowed, include_rdp)
        t0 = time.time()
        ok, status, data = wdp_remove_package(session, pfn)
        dt = round(time.time() - t0, 2)
        tag = "OK" if ok else "FAIL"
        print(f"  [{tag}] DELETE {pfn} -> HTTP {status} ({dt}s) {data if not ok else ''}")
        results.append({
            "PackageFullName": pfn,
            "PackageFamilyName": fam,
            "DisplayName": t["DisplayName"],
            "ok": ok,
            "http_status": status,
            "elapsed_s": dt,
            "detail": data,
        })

    # Re-query live packages to verify complete removal & critical OS preservation
    after_pkgs = wdp_list_packages(session)
    rem_main, rem_other = select_targets(after_pkgs, allowed, include_rdp)

    # Clean up any stray bundle/split entry only if still listed after main removal
    for t in rem_other:
        pfn = t["PackageFullName"]
        fam = t["PackageFamilyName"]
        assert_safe_to_remove(pfn, fam, allowed, include_rdp)
        ok, status, data = wdp_remove_package(session, pfn)
        print(f"  [{'OK' if ok else 'FAIL'}] CLEANUP {pfn} -> HTTP {status}")
        results.append({
            "PackageFullName": pfn,
            "PackageFamilyName": fam,
            "DisplayName": t["DisplayName"],
            "ok": ok,
            "http_status": status,
            "detail": data,
        })
    if rem_other:
        after_pkgs = wdp_list_packages(session)
        rem_main, rem_other = select_targets(after_pkgs, allowed, include_rdp)

    after_fams = {canonical_family(p).lower() for p in after_pkgs}
    missing_critical = [f for f in present_critical if f.lower() not in after_fams]
    if missing_critical:
        raise RuntimeError(f"CRITICAL OS APPS MISSING AFTER DEBLOAT: {missing_critical}")

    remaining_all = rem_main + rem_other
    all_ok = (len(present_critical) > 0) and (len(remaining_all) == 0) and all(r["ok"] for r in results)
    print(f"Post-check: before={len(before_pkgs)} after={len(after_pkgs)} remaining_hp={len(remaining_all)} critical_os_intact={len(present_critical)}/{len(present_critical)} all_ok={all_ok}")

    report = {
        "mode": "live_wdp",
        "initial_url": base_url,
        "resolved_url": session.base_url,
        "csrf_captured": bool(session.csrf_token),
        "include_winzip": include_winzip,
        "include_rdp": include_rdp,
        "before_count": len(before_pkgs),
        "after_count": len(after_pkgs),
        "removed_count": sum(1 for r in results if r["ok"]),
        "failed_count": sum(1 for r in results if not r["ok"]),
        "remaining_targets": remaining_all,
        "critical_os_verified_intact": present_critical,
        "sample_raw_packages": sample_raw,
        "all_ok": all_ok,
        "results": results,
    }
    if report_path:
        report_path.write_text(json.dumps(report, indent=2), encoding="utf-8")
    if not all_ok:
        raise RuntimeError(f"Debloat incomplete: {len(remaining_all)} target(s) still present")
    return report


def run_winappdeploy_debloat(tool_path: Path, ip: str, srd_path: Path, include_winzip: bool, include_rdp: bool, dry_run: bool, report_path: Path = None):
    if not tool_path.exists():
        raise FileNotFoundError(f"WinAppDeployCmd.exe not found at {tool_path}")
    if not srd_path or not srd_path.exists():
        raise FileNotFoundError("Provide --srd <StateRepository-Machine.srd> to resolve exact PackageFullNames for WinAppDeployCmd")
    allowed = build_allowed_families(include_winzip, include_rdp)
    conn = sqlite3.connect(f"file:{srd_path}?mode=ro", uri=True)
    rows = conn.execute(
        """
        SELECT p.PackageFullName, pf.PackageFamilyName
        FROM Package p
        JOIN PackageFamily pf ON p.PackageFamily = pf._PackageFamilyID
        WHERE p.PackageType = 1
        ORDER BY p.PackageFullName
        """
    ).fetchall()
    conn.close()
    pkgs = [{"PackageFullName": pfn, "PackageFamilyName": fam} for pfn, fam in rows]
    main_targets, _ = select_targets(pkgs, allowed, include_rdp)
    print(f"[WinAppDeployCmd] {len(main_targets)} target(s) -> {ip}")
    results = []
    for t in main_targets:
        pfn = t["PackageFullName"]
        assert_safe_to_remove(pfn, t["PackageFamilyName"], allowed, include_rdp)
        cmd = [str(tool_path), "uninstall", "-package", pfn, "-ip", ip]
        if dry_run:
            print("  [DRY-RUN]", " ".join(cmd))
        else:
            res = subprocess.run(cmd, capture_output=True, text=True)
            out = (res.stdout + res.stderr).strip()
            print(f"  [rc={res.returncode}] {pfn}: {out[:200]}")
            results.append({"PackageFullName": pfn, "returncode": res.returncode, "output": out[:400]})
    if report_path:
        report_path.write_text(json.dumps({"mode": "winappdeploy", "ip": ip, "results": results}, indent=2), encoding="utf-8")


def _generate_ephemeral_self_signed_cert(cert_path: Path, key_path: Path):
    """Generate a self-signed localhost TLS cert/key for --self-test."""
    from cryptography import x509
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import rsa
    from cryptography.x509.oid import NameOID
    import ipaddress

    key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    subj = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "127.0.0.1")])
    now = datetime.datetime.now(datetime.timezone.utc)
    cert = (
        x509.CertificateBuilder()
        .subject_name(subj)
        .issuer_name(subj)
        .public_key(key.public_key())
        .serial_number(x509.random_serial_number())
        .not_valid_before(now - datetime.timedelta(minutes=5))
        .not_valid_after(now + datetime.timedelta(days=1))
        .add_extension(
            x509.SubjectAlternativeName([
                x509.IPAddress(ipaddress.IPv4Address("127.0.0.1")),
                x509.DNSName("localhost"),
            ]),
            critical=False,
        )
        .sign(key, hashes.SHA256())
    )
    cert_path.write_bytes(cert.public_bytes(serialization.Encoding.PEM))
    key_path.write_bytes(
        key.private_bytes(
            serialization.Encoding.PEM,
            serialization.PrivateFormat.TraditionalOpenSSL,
            serialization.NoEncryption(),
        )
    )


def _make_mock_wdp_handler(store: dict, required_csrf: str = None, delete_log: list = None):
    class MockWDPHandler(BaseHTTPRequestHandler):
        def log_message(self, fmt, *args):
            return

        def _send(self, code, obj, extra_headers=None):
            raw = json.dumps(obj).encode("utf-8")
            self.send_response(code)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(raw)))
            if extra_headers:
                for k, v in extra_headers.items():
                    self.send_header(k, v)
            self.end_headers()
            self.wfile.write(raw)

        def do_GET(self):
            parsed = urllib.parse.urlparse(self.path)
            extra = {"Set-Cookie": f"CSRF-Token={required_csrf}; Path=/"} if required_csrf else None
            if parsed.path == "/api/app/packagemanager/packages":
                self._send(200, {"InstalledPackages": list(store.values())}, extra)
            elif parsed.path == "/api/app/packagemanager/state":
                self._send(200, {"Success": True, "Code": 0}, extra)
            elif parsed.path == "/":
                self._send(200, {"ok": True}, extra)
            else:
                self._send(404, {"Reason": "Not found"})

        def do_DELETE(self):
            if required_csrf:
                got_hdr = self.headers.get("X-CSRF-Token")
                got_ck = self.headers.get("Cookie", "")
                if got_hdr != required_csrf or f"CSRF-Token={required_csrf}" not in got_ck:
                    self._send(403, {"Reason": "CSRF token missing or invalid"})
                    return
            parsed = urllib.parse.urlparse(self.path)
            if parsed.path == "/api/app/packagemanager/package":
                qs = urllib.parse.parse_qs(parsed.query)
                pkg = qs.get("package", [None])[0]
                if not pkg:
                    self._send(400, {"Reason": "Missing package name query parameter."})
                    return
                if pkg not in store:
                    self._send(500, {"Reason": "Failed to retrieve package"})
                    return
                if delete_log is not None:
                    delete_log.append(pkg)
                del store[pkg]
                self._send(200, {})
            else:
                self._send(404, {"Reason": "Not found"})

    return MockWDPHandler


def run_self_test(srd_path: Path):
    """End-to-end offline self-test:
    1) Denylist unit assertions
    2) Direct plain-HTTP mock WDP server seeded from live 188-package SRD
    3) HTTP 302 -> self-signed HTTPS mock WDP server enforcing CSRF-Token cookie + X-CSRF-Token header
       and verifying DELETE goes straight to the resolved https:// endpoint without redirect mangling!
    """
    assert srd_path.exists(), f"Missing SRD for self-test: {srd_path}"
    conn = sqlite3.connect(f"file:{srd_path}?mode=ro", uri=True)
    rows = conn.execute(
        """
        SELECT p.PackageFullName, pf.PackageFamilyName, p.PackageType, p.IsInbox, p.PackageOrigin, COALESCE(x.Flags, 0)
        FROM Package p
        JOIN PackageFamily pf ON p.PackageFamily = pf._PackageFamilyID
        LEFT JOIN Xap x ON x.Package = p._PackageID
        WHERE p.PackageType = 1
        ORDER BY p.PackageFullName
        """
    ).fetchall()
    conn.close()

    # 1) Verify denylist hard-blocks Continuum, MiracastView, Settings, Store, Camera, Groove, Phone
    allowed_all = build_allowed_families(include_winzip=True, include_rdp=False)
    for bad_pfn, bad_fam in [
        ("42EB8343-F0BF-4208-BCC6-52F5E308E81B_1.0.11111.0_arm__8wekyb3d8bbwe", "42EB8343-F0BF-4208-BCC6-52F5E308E81B_8wekyb3d8bbwe"),
        ("906BEEDA-B7E6-4DDC-BA8D-AD5031223EF9_1.0.11111.0_arm__8wekyb3d8bbwe", "906BEEDA-B7E6-4DDC-BA8D-AD5031223EF9_8wekyb3d8bbwe"),
        ("Microsoft.WindowsStore_11606.1001.39.0_arm__8wekyb3d8bbwe", "Microsoft.WindowsStore_8wekyb3d8bbwe"),
        ("Microsoft.RemoteDesktop_10.1.870.0_arm__8wekyb3d8bbwe", "Microsoft.RemoteDesktop_8wekyb3d8bbwe"),
        ("Microsoft.VCLibs.140.00_14.0.24123.0_arm__8wekyb3d8bbwe", "Microsoft.VCLibs.140.00_8wekyb3d8bbwe"),
    ]:
        blocked = False
        try:
            assert_safe_to_remove(bad_pfn, bad_fam, allowed_all, include_rdp=False)
        except RuntimeError:
            blocked = True
        assert blocked, f"Denylist FAILED to block {bad_pfn}!"

    def make_store(short_family_names: bool = False):
        s = {}
        for pfn, fam, ptype, is_inbox, origin, xflags in rows:
            # W10M 14393 WebManagement.exe (VA 0x46b47c + 0x46bca2) emits short Name without _<PublisherId>
            emitted_fam = fam.rsplit("_", 1)[0] if (short_family_names and "_" in fam) else fam
            s[pfn] = {
                "PackageFullName": pfn,
                "PackageFamilyName": emitted_fam,
                "PackageOrigin": origin,
                "CanUninstall": (is_inbox == 0),
                "UninstallDeniedReason": 0 if is_inbox == 0 else 1,
            }
        return s

    # 2) Direct HTTP mock WDP test (using W10M 14393 real short PackageFamilyName without _<PublisherId>!)
    store1 = make_store(short_family_names=True)
    srv1 = HTTPServer(("127.0.0.1", 0), _make_mock_wdp_handler(store1))
    t1 = threading.Thread(target=srv1.serve_forever, daemon=True)
    t1.start()
    try:
        url1 = f"http://127.0.0.1:{srv1.server_address[1]}"
        dry1 = run_wdp_debloat(url1, include_winzip=True, include_rdp=False, dry_run=True)
        assert len(dry1["targets"]) == 12
        assert len(dry1["critical_os_present_before"]) == len(CRITICAL_OS_FAMILIES)
        assert len(dry1["sample_raw_packages"]) == 3
        live1 = run_wdp_debloat(url1, include_winzip=True, include_rdp=False, dry_run=False)
        assert live1["all_ok"] is True and live1["removed_count"] == 12
        assert len(live1["critical_os_verified_intact"]) == len(CRITICAL_OS_FAMILIES)
        assert any(canonical_family(p) == MS_RDP_FAMILY for p in store1.values())
    finally:
        srv1.shutdown()
        srv1.server_close()

    # 3) Real HTTP 302 -> self-signed HTTPS + CSRF-Token enforcement test (also with real 14393 short family names!)
    store2 = make_store(short_family_names=True)
    csrf_tok = "op3_wdp_csrf_9f8a7b6c5d"
    https_deletes = []
    http_delete_hits = []
    with tempfile.TemporaryDirectory(prefix="wdp_tls_test_") as td:
        cert_p = Path(td) / "wdp.crt"
        key_p = Path(td) / "wdp.key"
        _generate_ephemeral_self_signed_cert(cert_p, key_p)

        https_srv = HTTPServer(("127.0.0.1", 0), _make_mock_wdp_handler(store2, required_csrf=csrf_tok, delete_log=https_deletes))
        srv_ssl_ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        srv_ssl_ctx.load_cert_chain(certfile=str(cert_p), keyfile=str(key_p))
        https_srv.socket = srv_ssl_ctx.wrap_socket(https_srv.socket, server_side=True)
        https_port = https_srv.server_address[1]

        class RedirectToHttpsHandler(BaseHTTPRequestHandler):
            def log_message(self, fmt, *args):
                return

            def do_GET(self):
                self.send_response(302)
                self.send_header("Location", f"https://127.0.0.1:{https_port}{self.path}")
                self.send_header("Content-Length", "0")
                self.end_headers()

            def do_DELETE(self):
                http_delete_hits.append(self.path)
                self.send_response(405)
                self.end_headers()

        http_redir_srv = HTTPServer(("127.0.0.1", 0), RedirectToHttpsHandler)
        http_port = http_redir_srv.server_address[1]
        t_tls = threading.Thread(target=https_srv.serve_forever, daemon=True)
        t_red = threading.Thread(target=http_redir_srv.serve_forever, daemon=True)
        t_tls.start()
        t_red.start()
        try:
            start_url = f"http://127.0.0.1:{http_port}"
            dry2 = run_wdp_debloat(start_url, include_winzip=True, include_rdp=False, dry_run=True)
            assert dry2["resolved_url"] == f"https://127.0.0.1:{https_port}"
            assert dry2["csrf_captured"] is True
            assert len(dry2["targets"]) == 12

            live2 = run_wdp_debloat(start_url, include_winzip=True, include_rdp=False, dry_run=False)
            assert live2["all_ok"] is True
            assert live2["resolved_url"] == f"https://127.0.0.1:{https_port}"
            assert live2["csrf_captured"] is True
            assert live2["removed_count"] == 12
            assert len(https_deletes) == 12, f"Expected 12 direct HTTPS DELETEs, got {len(https_deletes)}"
            assert len(http_delete_hits) == 0, f"DELETE must NEVER hit HTTP redirector! hits={http_delete_hits}"
            assert len(live2["remaining_targets"]) == 0
            assert len(live2["critical_os_verified_intact"]) == len(CRITICAL_OS_FAMILIES)
            assert any(canonical_family(p) == MS_RDP_FAMILY for p in store2.values())
        finally:
            http_redir_srv.shutdown()
            http_redir_srv.server_close()
            https_srv.shutdown()
            https_srv.server_close()

    print(
        f"SELF_TEST_PASSED: direct HTTP (12/12) + 302->self-signed HTTPS + CSRF-Token (12/12 direct HTTPS DELETEs, "
        f"0 redirected DELETEs), protected all {len(CRITICAL_OS_FAMILIES)} critical OS apps + RemoteDesktop + denylist OK"
    )
    return live2


def main():
    ap = argparse.ArgumentParser(description="Safe allowlisted live HP bloatware uninstaller for OP3 W10M")
    ap.add_argument("--backend", choices=("wdp", "winappdeploy"), default="wdp")
    ap.add_argument("--url", default="http://127.0.0.1:10080", help="WDP URL via IpOverUsbSvc [Web] (auto-resolves 302 -> HTTPS)")
    ap.add_argument("--ip", default="127.0.0.1", help="Target IP for WinAppDeployCmd backend")
    ap.add_argument("--winappdeploy", type=Path, default=DEFAULT_WINAPPDEPLOY)
    ap.add_argument("--srd", type=Path, help="Path to StateRepository-Machine.srd (for --self-test or --backend winappdeploy)")
    ap.add_argument("--keep-winzip", action="store_true", help="Keep HP-preinstalled WinZip Universal OEM")
    ap.add_argument("--include-rdp", action="store_true", help="Also remove Microsoft Remote Desktop (kept by default)")
    ap.add_argument("--dry-run", action="store_true", help="List matched packages without removing")
    ap.add_argument("--report", type=Path, help="Optional JSON output report path")
    ap.add_argument("--self-test", action="store_true", help="Run offline mock WDP (HTTP + 302->HTTPS + CSRF) self-test")
    args = ap.parse_args()

    if args.self_test:
        srd = args.srd or (Path(__file__).resolve().parent / "srd_ro_copy" / "StateRepository-Machine.srd")
        run_self_test(srd)
        return

    include_winzip = not args.keep_winzip
    if args.backend == "wdp":
        run_wdp_debloat(args.url, include_winzip, args.include_rdp, args.dry_run, args.report)
    else:
        run_winappdeploy_debloat(args.winappdeploy, args.ip, args.srd, include_winzip, args.include_rdp, args.dry_run, args.report)


if __name__ == "__main__":
    main()
