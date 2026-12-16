# Set REG_DWORD/REG_SZ values in MainOS SYSTEM from TWRP: pull SYSTEM (+LOGs), replay,
# edit with hivedit, push back, truncate the LOGs, read back the SHA-256.
#   .\tools\op3_system_set.ps1 -Out <dir> -Key 'ControlSet001\Services\qcpep\Parameters' -Values 'BCLMode=dword:0','EapsFlags=dword:0'
param(
    [Parameter(Mandatory)] [string]$Out,
    [Parameter(Mandatory)] [string]$Key,
    [Parameter(Mandatory)] [string[]]$Values,
    [string]$Op3 = $env:OP3_SERIAL
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
New-Item -ItemType Directory -Force $Out | Out-Null
@'
set -e
mkdir -p /tmp/m /tmp/sp
umount /tmp/m 2>/dev/null || true
/sbin/mount.ntfs -o ro /dev/block/sda16 /tmp/m
cp /tmp/m/Windows/System32/config/SYSTEM /tmp/sp/SYSTEM
cp /tmp/m/Windows/System32/config/SYSTEM.LOG1 /tmp/sp/SYSTEM.LOG1 2>/dev/null || true
cp /tmp/m/Windows/System32/config/SYSTEM.LOG2 /tmp/sp/SYSTEM.LOG2 2>/dev/null || true
umount /tmp/m
'@.Replace("`r", '') | adb -s $Op3 shell sh
$pre = Join-Path $Out 'system_set_pre'
New-Item -ItemType Directory -Force $pre | Out-Null
adb -s $Op3 pull /tmp/sp/. $pre | Out-Null
adb -s $Op3 shell rm -rf /tmp/sp
$rep = Join-Path $Out 'SYSTEM.set'
python (Join-Path $root 'tools\hive_replay.py') (Join-Path $pre 'SYSTEM') $rep --accept-base
$hivedit = if ($env:HIVEDIT_DIR) { Join-Path $env:HIVEDIT_DIR 'hivedit.py' } else { Join-Path $PSScriptRoot 'hivedit.py' }; python -I $hivedit $rep $Key @Values
$h = (Get-FileHash $rep -Algorithm SHA256).Hash.ToLower()
Write-Host "New SYSTEM $h"
adb -s $Op3 push $rep /tmp/SYSTEM.set | Out-Null
@'
set -e
/sbin/fsck.ntfs -d /dev/block/sda16 >/dev/null 2>&1 || true
/sbin/mount.ntfs -o rw,remove_hiberfile /dev/block/sda16 /tmp/m
cat /tmp/SYSTEM.set > /tmp/m/Windows/System32/config/SYSTEM
: > /tmp/m/Windows/System32/config/SYSTEM.LOG1
: > /tmp/m/Windows/System32/config/SYSTEM.LOG2
sync
umount /tmp/m
/sbin/mount.ntfs -o ro /dev/block/sda16 /tmp/m
echo "RB $(sha256sum /tmp/m/Windows/System32/config/SYSTEM | cut -c1-64)"
umount /tmp/m
rm -f /tmp/SYSTEM.set
'@.Replace("`r", '') | adb -s $Op3 shell sh
