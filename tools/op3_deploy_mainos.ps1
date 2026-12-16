# Write files onto MainOS (sda16) from TWRP with SHA-256 readback.
# Each pair is "<local file>=<path under MainOS root>", e.g.
#   native\op3touch\op3touch.gio0.sys=Windows/System32/Drivers/op3touch.sys
# The previous file is pulled to <Backup>\<basename>.prev before overwrite.
param(
    [Parameter(Mandatory)] [string[]]$Pairs,
    [Parameter(Mandatory)] [string]$Backup,
    [string]$Op3 = $env:OP3_SERIAL
)
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force $Backup | Out-Null
$script = "set -e`nmkdir -p /tmp/m`numount /tmp/m 2>/dev/null || true`n/sbin/fsck.ntfs -d /dev/block/sda16 >/dev/null 2>&1 || true`n/sbin/mount.ntfs -o rw,remove_hiberfile /dev/block/sda16 /tmp/m`n"
$i = 0
foreach ($p in $Pairs) {
    $local, $remote = $p.Split('=', 2)
    $h = (Get-FileHash $local -Algorithm SHA256).Hash.ToLower()
    Write-Host "$local -> $remote ($h)"
    adb -s $Op3 push $local "/tmp/dep$i" | Out-Null
    $script += "cp -f '/tmp/m/$remote' '/tmp/prev$i' 2>/dev/null || true`nrm -f '/tmp/m/$remote'`ncp /tmp/dep$i '/tmp/m/$remote'`n"
    $i++
}
$script += "sync`numount /tmp/m`n/sbin/mount.ntfs -o ro /dev/block/sda16 /tmp/m`n"
$i = 0
foreach ($p in $Pairs) {
    $remote = $p.Split('=', 2)[1]
    $script += "echo RB$i `$(sha256sum '/tmp/m/$remote' | cut -c1-64)`n"
    $i++
}
$script += "umount /tmp/m`n"
$script.Replace("`r", '') | adb -s $Op3 shell sh
$i = 0
foreach ($p in $Pairs) {
    $remote = $p.Split('=', 2)[1]
    $name = Split-Path $remote -Leaf
    adb -s $Op3 pull "/tmp/prev$i" (Join-Path $Backup "$name.prev") 2>$null | Out-Null
    $i++
}
adb -s $Op3 shell 'rm -f /tmp/dep* /tmp/prev*'
