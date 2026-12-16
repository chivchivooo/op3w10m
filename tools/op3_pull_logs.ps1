# Pull SYSTEM (+LOGs) from MainOS and OP3Trace.etl from Data via TWRP (read-only
# mounts), replay the hive, and convert the ETL to CSV + timeline.
param(
    [Parameter(Mandatory)] [string]$Out,
    [string]$Op3 = $env:OP3_SERIAL
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
New-Item -ItemType Directory -Force $Out | Out-Null
$t = [Diagnostics.Stopwatch]::StartNew()
while ($t.Elapsed.TotalSeconds -lt 90) {
    if ((adb devices 2>&1 | Out-String) -match "$Op3\s+recovery") { break }
    Start-Sleep -Seconds 1
}
Start-Sleep -Seconds 3
@'
set -e
mkdir -p /tmp/m /tmp/d /tmp/pull
umount /tmp/m /tmp/d 2>/dev/null || true
/sbin/mount.ntfs -o ro /dev/block/sda16 /tmp/m
cp /tmp/m/Windows/System32/config/SYSTEM /tmp/pull/SYSTEM
cp /tmp/m/Windows/System32/config/SYSTEM.LOG1 /tmp/pull/SYSTEM.LOG1 2>/dev/null || true
cp /tmp/m/Windows/System32/config/SYSTEM.LOG2 /tmp/pull/SYSTEM.LOG2 2>/dev/null || true
umount /tmp/m
/sbin/mount.ntfs -o ro /dev/block/sda19 /tmp/d
cp /tmp/d/PROGRAMDATA/OP3Trace.etl /tmp/pull/OP3Trace.etl 2>/dev/null || echo "no etl"
umount /tmp/d
ls -la /tmp/pull
'@.Replace("`r", '') | adb -s $Op3 shell sh
adb -s $Op3 pull /tmp/pull/. $Out
adb -s $Op3 shell rm -rf /tmp/pull
python (Join-Path $root 'tools\hive_replay.py') (Join-Path $Out 'SYSTEM') (Join-Path $Out 'SYSTEM.replayed') --accept-base
$etl = Join-Path $Out 'OP3Trace.etl'
if (Test-Path $etl) {
    $csv = Join-Path $Out 'trace.csv'
    tracerpt $etl -o $csv -of CSV -y | Out-Null
    python (Join-Path $root 'tools\etl_csv_timeline.py') $csv > (Join-Path $Out 'timeline.txt')
    Write-Host "Timeline: $(Join-Path $Out 'timeline.txt')"
}
