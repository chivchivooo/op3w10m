#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
root="$(cd ../.. && pwd)"
dtb_bytes=$(stat -L -c %s "$root/dtb/stock-dtb-section.bin")
checkpoint=${1:-ae0}
marker_flags=()
console_flags=(-DCON_CLEAN_FB)
vector_flags=(-DVEC_SAVE=0x80001000)
thumb_site=0x802039AA
variant="$checkpoint"
extra_objects=()
mode=${2:-}
if [[ ${OP3_DRVPATCH:-} == 3 ]]; then
  OP3_BC_TREE_TRACE=1
fi
if [[ ${OP3_BC_TREE_TRACE:-0} == 1 ]]; then
  if [[ $mode != --windows-boot || ${OP3_KERNEL_GUARD:-0} != 1 ||
        ${OP3_BUGCHECK_SHOW:-0} != 1 || ${OP3_BC_WAIT_DIAG:-0} != 1 ||
        ${OP3_GOP_720P:-0} != 1 || ${OP3_GPU_TREE:-0} != 1 ]]; then
    echo 'QcTree tracing requires the TREE, 720p GOP, BugCheck and null-wait diagnostics' >&2
    exit 2
  fi
fi
if [[ ${OP3_GOP_OOBE_ZOOM:-0} == 1 ]]; then
  if [[ $mode != --windows-boot || ${OP3_GOP_1440P:-0} != 1 ||
        ${OP3_KERNEL_GUARD:-0} != 1 || ${OP3_GUARD_RESERVED:-0} != 1 ||
        ${OP3_GUARD_PANEL_KICK:-0} != 1 || ${OP3_GUARD_WIDE:-0} != 1 ||
        ${OP3_GOP_DECIMATE:-0} == 1 || ${OP3_GUARD_PREBOOT:-0} == 1 ]]; then
    echo 'OOBE footer zoom requires the 1440 GOP, a reserved panel guard and wide timing' >&2
    exit 2
  fi
fi
usage="Usage: $0 [ae0|39aa|39ae|39b6 [--auto-fastboot|--progress-fastboot|--smem-fastboot|--smem-version-fastboot|--smem-ram-fastboot|--precache-fastboot|--postcache-fastboot|--secend-fastboot|--dxecore-fastboot|--boottrace-fastboot|--kerneltrace|--kernelresume|--kernelpost|--kernel-init-return|--kernel-debug-return|--kernel-second-init-call|--kernel-second-init-return|--kernel-bugcheck|--kernel-fpu-check|--kernel-idle|--kernel-phase1|--kernel-phase1-hal|--kernel-ufs-entry|--kernel-ufs-find|--kernel-ufs-mode|--kernel-ufs-early-fail|--kernel-ufs-regs|--kernel-ufs-config|--kernel-ufs-map|--kernel-ufs-hce|--kernel-ufs-linkup|--kernel-ufs-after-phy|--kernel-ufs-nop|--kernel-ufs-ready|--kernel-ufs-start|--kernel-ufs-link|--kernel-ufs-init|--windows-boot|--acpi-audit]]"
case "$mode" in
  ''|--auto-fastboot|--progress-fastboot|--smem-fastboot|--smem-version-fastboot|--smem-ram-fastboot|--precache-fastboot|--postcache-fastboot|--secend-fastboot|--dxecore-fastboot|--boottrace-fastboot|--kerneltrace|--kernelresume|--kernelpost|--kernel-init-return|--kernel-debug-return|--kernel-second-init-call|--kernel-second-init-return|--kernel-bugcheck|--kernel-fpu-check|--kernel-idle|--kernel-phase1|--kernel-phase1-hal|--kernel-ufs-entry|--kernel-ufs-find|--kernel-ufs-mode|--kernel-ufs-early-fail|--kernel-ufs-regs|--kernel-ufs-config|--kernel-ufs-map|--kernel-ufs-hce|--kernel-ufs-linkup|--kernel-ufs-after-phy|--kernel-ufs-nop|--kernel-ufs-ready|--kernel-ufs-start|--kernel-ufs-link|--kernel-ufs-init|--windows-boot|--acpi-audit) ;;
  *) echo "$usage" >&2; exit 2 ;;
esac
if [[ $# -gt 2 || ($mode != '' && $checkpoint != 39b6) ]]; then
  echo "$usage" >&2
  exit 2
fi
case "$checkpoint" in
  ae0) ;;
  39aa|39ae|39b6)
    thumb_site="0x8020${checkpoint}"
    marker_flags=(-DSEC_THUMB_SITE="$thumb_site" "-DSEC_CHECKPOINT_NAME=\"${checkpoint^^}\"")
    console_flags+=(-DCON_BACKGROUND=0)
    ;;
  *) echo "$usage" >&2; exit 2 ;;
esac
boot_trace=false
dxe_trace=false
kernel_probe=false
if [[ $mode == --kerneltrace || $mode == --kernelresume || $mode == --kernelpost || $mode == --kernel-*-return || $mode == --kernel-second-init-call || $mode == --kernel-bugcheck || $mode == --kernel-fpu-check || $mode == --kernel-idle || $mode == --kernel-phase1* || $mode == --kernel-ufs-* ]]; then
  kernel_probe=true
fi
if [[ $mode == --boottrace-fastboot || $mode == --windows-boot || $mode == --acpi-audit ]] || $kernel_probe; then
  boot_trace=true
fi
if [[ $mode == --dxecore-fastboot ]] || $boot_trace; then
  dxe_trace=true
fi
if [[ $mode != '' ]]; then
  variant=39b6-fastboot
  marker_flags+=(-DSEC_AUTO_FASTBOOT)
  fastboot_flags=()
  if $boot_trace; then
    fastboot_flags+=(-DOP3_BOOT_TRACE)
  fi
  clang --target=armv7-none-eabi -march=armv7-a -nostdlib \
    "${fastboot_flags[@]}" -c sec_fastboot.S -o "sec_fastboot_${mode#--}.o"
  extra_objects=("sec_fastboot_${mode#--}.o")
fi
if [[ $mode == --progress-fastboot || $mode == --smem-* || $mode == --precache-fastboot || $mode == --postcache-fastboot || $mode == --secend-fastboot ]] || $dxe_trace; then
  variant=39b6-progress
  marker_flags+=(-DSEC_PROGRESS)
  vector_flags+=(-DVEC_SEC_PROGRESS)
  progress_flags=()
  if [[ $mode != --progress-fastboot ]]; then
    variant=39b6-smem
    progress_flags=(-DSEC_SMEM)
  fi
  if [[ $mode == --smem-version-fastboot ]]; then
    variant=39b6-smem-version
    progress_flags+=(-DSEC_SMEM_VERSION)
  fi
  if [[ $mode == --smem-ram-fastboot ]]; then
    variant=39b6-smem-ram
    progress_flags+=(-DSEC_SMEM_RAM)
    clang --target=armv7-none-eabi -march=armv7-a -nostdlib -c sec_smem_ram.S -o sec_smem_ram.o
    extra_objects+=(sec_smem_ram.o)
  fi
  if [[ $mode == --precache-fastboot ]]; then
    variant=39b6-precache
    progress_flags+=(-DSEC_SMEM_RAM -DSEC_PRECACHE)
    clang --target=armv7-none-eabi -march=armv7-a -nostdlib -DSEC_PRECACHE -c sec_smem_ram.S -o sec_smem_ram_precache.o
    clang --target=armv7-none-eabi -march=armv7-a -nostdlib -c sec_precache.S -o sec_precache.o
    extra_objects+=(sec_smem_ram_precache.o sec_precache.o)
  fi
  if [[ $mode == --postcache-fastboot ]]; then
    variant=39b6-postcache
    progress_flags+=(-DSEC_SMEM_RAM -DSEC_PRECACHE -DSEC_POSTCACHE)
    clang --target=armv7-none-eabi -march=armv7-a -nostdlib -DSEC_PRECACHE -c sec_smem_ram.S -o sec_smem_ram_precache.o
    clang --target=armv7-none-eabi -march=armv7-a -nostdlib -c sec_postcache.S -o sec_postcache.o
    extra_objects+=(sec_smem_ram_precache.o sec_postcache.o)
  fi
  if [[ $mode == --secend-fastboot ]]; then
    variant=39b6-secend
    progress_flags+=(-DSEC_SMEM_RAM -DSEC_PRECACHE -DSEC_POSTCACHE -DSEC_END)
    clang --target=armv7-none-eabi -march=armv7-a -nostdlib -DSEC_PRECACHE -c sec_smem_ram.S -o sec_smem_ram_precache.o
    clang --target=armv7-none-eabi -march=armv7-a -nostdlib -DSEC_END -c sec_postcache.S -o sec_secend.o
    extra_objects+=(sec_smem_ram_precache.o sec_secend.o)
  fi
  if $dxe_trace; then
    variant=39b6-dxecore
    progress_flags+=(-DSEC_SMEM_RAM -DSEC_PRECACHE -DSEC_POSTCACHE -DSEC_DXECORE)
    console_flags+=(-DCON_WRAP_CLEAR)
    dxe_flags=()
    trace_flags=()
    freestanding_arm=(--target=armv7-none-eabi -march=armv7-a -marm -Os -ffreestanding -fno-builtin
                      -fno-stack-protector -fno-unwind-tables -fno-asynchronous-unwind-tables -nostdlib)
    if [[ -n "${DXE_MAX_DRIVERS:-}" ]]; then
      dxe_flags=(-DDXE_MAX_DRIVERS="$DXE_MAX_DRIVERS")
    fi
    if $boot_trace; then
      variant=39b6-boottrace
      dxe_flags=(-DDXE_MAX_DRIVERS=255 -DOP3_BOOT_TRACE)
      trace_flags=(-DOP3_BOOT_TRACE)
      console_flags+=(-DOP3_BOOT_TRACE)
      if [[ $mode == --windows-boot ]]; then
        variant=39b6-windows-boot
        trace_flags+=(-DOP3_WINDOWS_BOOT)
        if [[ ${OP3_KERNEL_GUARD:-0} == 1 ]]; then
          variant+=-guard
          trace_flags+=(-DOP3_WINDOWS_BOOT_GUARD)
          guard_flags=(-DOP3_GUARD_DXE -DOP3_GUARD_CPU_FIXED=0x101)
          if [[ ${OP3_GUARD_RESERVED:-0} == 1 ]]; then
            variant+=-reserved-guard
            guard_flags+=(-DOP3_GUARD_RESERVED)
            trace_flags+=(-DOP3_GUARD_RESERVED)
            if [[ ${OP3_GUARD_PREBOOT:-0} == 1 ]]; then
              variant+=-preboot-guard
              trace_flags+=(-DOP3_GUARD_PREBOOT)
            fi
          fi
          if [[ ${OP3_GUARD_WATCHDOG_AUDIT:-0} == 1 ]]; then
            variant+=-wdt-audit
            guard_flags+=(-DOP3_GUARD_WATCHDOG_AUDIT)
          fi
          if [[ ${OP3_GUARD_UFS_AUDIT:-0} == 1 ]]; then
            variant+=-ufs-audit
            guard_flags+=(-DOP3_GUARD_UFS_AUDIT)
          fi
          if [[ ${OP3_GUARD_PANEL_KICK:-0} == 1 ]]; then
            variant+=-panel-kick
            guard_flags+=(-DOP3_GUARD_PANEL_KICK)
            trace_flags+=(-DOP3_GUARD_PANEL_KICK)
          fi
          if [[ ${OP3_GUARD_WIDE:-0} == 1 ]]; then
            variant+=-wide
            guard_flags+=(-DOP3_GUARD_WIDE)
          elif (( ${OP3_WINDOWS_BOOT_GUARD_SECONDS:-0} > 223 )); then
            echo 'Guard windows above 223 s overflow the 32-bit counter difference; set OP3_GUARD_WIDE=1' >&2
            exit 1
          fi
          if [[ -n ${OP3_WINDOWS_BOOT_GUARD_SECONDS:-} ]]; then
            variant+=-${OP3_WINDOWS_BOOT_GUARD_SECONDS}s
            trace_flags+=(-DOP3_WINDOWS_BOOT_GUARD_SECONDS=${OP3_WINDOWS_BOOT_GUARD_SECONDS}U)
          fi
          if [[ ${OP3_GOP_OOBE_ZOOM:-0} == 1 ]]; then
            guard_flags+=(-DOP3_GOP_OOBE_ZOOM)
          fi
          if [[ ${OP3_BUGCHECK_SHOW:-0} == 1 ]]; then
            guard_flags+=(-DOP3_GUARD_BUGCHECK)
          fi
          if [[ ${OP3_BC_TREE_TRACE:-0} == 1 ]]; then
            guard_flags+=(-DOP3_BC_TREE_TRACE)
          fi
          if [[ ${OP3_GUARD_DEATHWATCH:-0} == 1 ]]; then
            guard_flags+=(-DOP3_GUARD_DEATHWATCH)
          fi
          if [[ -n ${OP3_GUARD_QUIET_AFTER:-} ]]; then
            guard_flags+=(-DOP3_GUARD_QUIET_AFTER=${OP3_GUARD_QUIET_AFTER})
          fi
          clang --target=armv7-none-eabi -march=armv7-a -nostdlib \
            "${guard_flags[@]}" -c op3_reset_guard.S -o op3_reset_guard_windows.o
          extra_objects+=(op3_reset_guard_windows.o)
        fi
      fi
      if [[ $mode == --acpi-audit ]]; then
        variant=39b6-acpi-audit
        trace_flags+=(-DOP3_ACPI_AUDIT -DOP3_WINDOWS_BOOT)
        clang "${freestanding_arm[@]}" -mfloat-abi=soft -mfpu=none -c op3_acpi_audit.c -o op3_acpi_audit.o
        extra_objects+=(op3_acpi_audit.o)
      fi
      if $kernel_probe; then
        variant=39b6-${mode#--}
        trace_flags+=(-DOP3_KERNEL_TRACE)
        entry_flags=()
        if [[ $mode == --kernelresume ]]; then
          trace_flags+=(-DOP3_KERNEL_RESUME -DOP3_NT_CAVE_DELTA=0xF600)
          entry_flags=(-DOP3_KERNEL_RESUME -DOP3_NT_CAVE_DELTA=0xF600 -DOP3_NT_ENTRY_WAIT_SHIFT=2)
        elif [[ $mode == --kernel-bugcheck ]]; then
          trace_flags+=(-DOP3_KERNEL_BUGCHECK)
          if [[ ${OP3_KERNEL_BUGCHECK_COMMON:-0} == 1 ]]; then
            variant+=-common
            trace_flags+=(-DOP3_KERNEL_BUGCHECK_COMMON -DOP3_NT_CAVE_DELTA=0xA90CC)
          else
            trace_flags+=(-DOP3_NT_CAVE_DELTA=0xFD3B4)
          fi
          entry_flags=(-DOP3_NT_TIMER_ONLY -DOP3_NT_BUGCHECK_TIMING)
          case ${OP3_BUGCHECK_BITS:-} in
            '') ;;
            0) variant+=-low; entry_flags+=(-DOP3_NT_BUGCHECK_SHIFT=0) ;;
            4) variant+=-high; entry_flags+=(-DOP3_NT_BUGCHECK_SHIFT=4) ;;
            param1) variant+=-param1; entry_flags+=(-DOP3_NT_BUGCHECK_PARAM1) ;;
            param2) variant+=-param2; entry_flags+=(-DOP3_NT_BUGCHECK_PARAM2) ;;
            caller110) variant+=-caller110; entry_flags+=(-DOP3_NT_BUGCHECK_CALLER110) ;;
            timer110) variant+=-timer110; entry_flags+=(-DOP3_NT_BUGCHECK_TIMER110) ;;
            timergsiv) variant+=-timergsiv; entry_flags+=(-DOP3_NT_TIMER_GSIV) ;;
            status0|status4|status8)
                variant+=-${OP3_BUGCHECK_BITS}
                entry_flags+=("-DOP3_NT_TIMER_STATUS_SHIFT=${OP3_BUGCHECK_BITS#status}")
                ;;
            *) echo 'Unsupported OP3_BUGCHECK_BITS selector' >&2; exit 2 ;;
          esac
        elif [[ $mode == --kernel-idle ]]; then
          trace_flags+=(-DOP3_KERNEL_IDLE -DOP3_NT_CAVE_DELTA=0x1A8D90)
          entry_flags=(-DOP3_NT_TIMER_ONLY -DOP3_NT_POST_WAIT=8)
        elif [[ $mode == --kernel-phase1 ]]; then
          marker_rva=${OP3_NT_PHASE1_MARKER:-}
          trace_flags+=(-DOP3_KERNEL_PHASE1=1)
          if [[ -z $marker_rva ]]; then
            trace_flags+=(-DOP3_NT_CAVE_DELTA=0x126020)
          else
            case $marker_rva in
              360304) signature=(20194605 f5b4214b 4620fa3f fcdcf195) ;;
              36031c) signature=(46204629 fc5cf18e f92cf05d 883ce8bd) ;;
              360324) signature=(f92cf05d 883ce8bd) ;; # Relocated literals follow the two instructions.
              2cd698) signature=(4830e92d 0b08f10d 2500b08c 940a2420) ;;
              2cdef4) signature=(4830e92d 0b08f10d 2420b08c 9c11940a) ;;
              2f7bf8) signature=(e92db40f f10d4ff0 f52f0b1c f5adf823) ;;
              43df64) signature=(e92db40f f10d4ff0 f7e80b1c b09cf66d) ;;
              2e9c50) signature=(4ff0e92d 0b1cf10d 4689b085 3f70ee1d) ;;
              2293c) signature=(4ff0e92d 0b1cf10d ee1db085 f0255f70) ;;
              *) echo "Unsupported Phase 1 RVA: $marker_rva" >&2; exit 2 ;;
            esac
            variant+=-$marker_rva
            trace_flags+=("-DOP3_NT_PHASE1_RVA=0x$marker_rva" "-DOP3_NT_CAVE_DELTA=$((0x486300-0x$marker_rva))")
            for index in "${!signature[@]}"; do
              trace_flags+=("-DOP3_NT_PHASE1_WORD$index=0x${signature[$index]}U")
            done
          fi
          entry_flags=(-DOP3_NT_TIMER_ONLY -DOP3_NT_POST_WAIT=8)
          case $marker_rva in
            2f7bf8|43df64)
              trace_flags+=(-DOP3_NT_PROCESS_SYSCALL_REPLAY=6)
              entry_flags+=(-DOP3_NT_PROCESS_SYSCALL_REPLAY=6)
              ;;
            2e9c50|2293c)
              trace_flags+=(-DOP3_NT_PROCESS_SYSCALL_REPLAY=4)
              entry_flags+=(-DOP3_NT_PROCESS_SYSCALL_REPLAY=4)
              ;;
          esac
          if [[ $marker_rva == @(2cd698|2cdef4|2f7bf8|43df64|2e9c50|2293c) ]]; then
            trace_flags+=(-DOP3_KERNEL_SMSS_FILE)
            entry_flags+=(-DOP3_KERNEL_SMSS_FILE)
            case ${OP3_NT_FILE_PROCESS:-smss} in
              smss) entry_flags+=('-DOP3_NT_PROCESS_NAME="smss.exe"') ;;
              csrss|wininit|services)
                variant+=-${OP3_NT_FILE_PROCESS}
                entry_flags+=("-DOP3_NT_PROCESS_NAME=\"${OP3_NT_FILE_PROCESS}.exe\"")
                ;;
              *) echo 'Unsupported process name for the user-mode syscall probe' >&2; exit 2 ;;
            esac
          fi
        elif [[ $mode == --kernel-phase1-hal ]]; then
          marker_rva=${OP3_NT_PHASE1_MARKER:-}
          trace_flags+=(-DOP3_KERNEL_PHASE1=2)
          if [[ -z $marker_rva ]]; then
            trace_flags+=(-DOP3_NT_CAVE_DELTA=0x35294)
          else
            case $marker_rva in
              4ee3a8) signature=(f3d8f79f da072800 92002200 23032207) ;;
              4ee6f0) signature=(0000f8d9 f7bf2100 b940f8ff f8df2300) ;;
              4ee784) signature=(20014631 f9b0f013 2065b910 fb44f434) ;;
              4ee8a4) signature=(623b2c00 627b9b23 454cda09 2301d007) ;;
              4ee8f8) signature=(fd9ef019 f01f2000 f8d6fda7 f8d33084) ;;
              4eeaf0) signature=(f0b8f738 8ff0e8bd) ;; # Relocated literals follow.
              4f5ccc) signature=(4800e92d f00046eb b908f81f e0152000) ;;
              4f5cdc) signature=(f8b8f003 2100b920 f496200b e7f5fab1) ;;
              4f5cec) signature=(681b4b08 f428b90b 4b05fa6d b113681b) ;;
              4ef3fc) signature=(49f0e92d 0b14f10d f7fdb09b f7fffd71) ;;
              4ef4c0) signature=(f4254604 b108f8e1 f9def425 da072c00) ;;
              4ef520) signature=(22014b0d 701a2100 aa084b0a 93082000) ;;
              *) echo "Unsupported Phase 1 RVA: $marker_rva" >&2; exit 2 ;;
            esac
            variant+=-$marker_rva
            trace_flags+=("-DOP3_NT_PHASE1_RVA=0x$marker_rva" "-DOP3_NT_CAVE_DELTA=$((0x523500-0x$marker_rva))")
            for index in "${!signature[@]}"; do
              trace_flags+=("-DOP3_NT_PHASE1_WORD$index=0x${signature[$index]}U")
            done
          fi
          entry_flags=(-DOP3_NT_TIMER_ONLY -DOP3_NT_POST_WAIT=8)
          if [[ $marker_rva == 4ef4c0 ]]; then
            entry_flags+=(-DOP3_NT_STATUS_TIMING)
          fi
        elif [[ $mode == --kernel-ufs-* ]]; then
          trace_flags+=(-DOP3_KERNEL_UFS)
          case $mode in
            --kernel-ufs-find) ufs_site=14d0; signature=(4bf0e92d 0b18f10d fdb2f7ff 9e18b08f) ;;
            --kernel-ufs-mode) ufs_site=14d0; signature=(4bf0e92d 0b18f10d fdb2f7ff 9e18b08f) ;;
            --kernel-ufs-early-fail)
              if [[ ${OP3_UFS_INLINE:-0} == 1 ]]; then
                ufs_site=1544; signature=(f8d7e0b5 f5073228 f605700b f8c51448)
              else
                ufs_site=1542; signature=(e0b52002 3228f8d7 700bf507 1448f605)
              fi
              ;;
            --kernel-ufs-regs) ufs_site=15e4; signature=(63332303 6327f44f f8d667f3 210430cc) ;;
            --kernel-ufs-config) ufs_site=15d4; signature=(46284631 f898f002 b90b682b e0662003) ;;
            --kernel-ufs-map) ufs_site=15dc; signature=(b90b682b e0662003 63332303 6327f44f) ;;
            --kernel-ufs-hce) ufs_site=2384; signature=(0124f105 f0014630 f420fd01 46306280) ;;
            --kernel-ufs-linkup) ufs_site=2428; signature=(d1012c05 e1cb48eb 3944f8d6 0800f06f) ;;
            --kernel-ufs-after-phy) ufs_site=2460; signature=(22006835 f1054630 f5060160 f0017ab8) ;;
            --kernel-ufs-nop) ufs_site=2624; signature=(f1b89f04 f04f0f05 f43f4980 f896aefd) ;;
            --kernel-ufs-ready) ufs_site=2778; signature=(0200f06f 0120f107 f0014630 f107faf3) ;;
            --kernel-ufs-start) ufs_site=22a8; signature=(4ff0e92d 0b1cf10d fec6f7fe 4606b092) ;;
            --kernel-ufs-link) ufs_site=1688; signature=(39aef895 308af886 61f32340 39fcf895) ;;
            --kernel-ufs-init) ufs_site=16bc; signature=(4830e92d 0b08f10d fcbcf7ff 4604b095) ;;
          esac
          if [[ $mode != --kernel-ufs-entry ]]; then
            trace_flags+=("-DOP3_UFS_SITE=0x$ufs_site" "-DOP3_NT_CAVE_DELTA=$((0x3e80-0x$ufs_site))")
            for index in "${!signature[@]}"; do
              trace_flags+=("-DOP3_UFS_WORD$index=0x${signature[$index]}U")
            done
          fi
          entry_flags=(-DOP3_NT_TIMER_ONLY -DOP3_NT_POST_WAIT=5)
          if [[ $mode == --kernel-ufs-config ]]; then
            entry_flags+=(-DOP3_NT_UFS_CONFIG_TIMING)
          elif [[ $mode == --kernel-ufs-mode ]]; then
            entry_flags+=(-DOP3_NT_UFS_MODE_TIMING)
          elif [[ $mode == --kernel-ufs-map ]]; then
            entry_flags+=(-DOP3_NT_UFS_MAP_TIMING)
          elif [[ $mode == --kernel-ufs-linkup ]]; then
            entry_flags+=(-DOP3_NT_UFS_LINKUP_TIMING)
          elif [[ $mode == --kernel-ufs-nop ]]; then
            entry_flags+=(-DOP3_NT_UFS_NOP_TIMING)
          fi
          if [[ ${OP3_UFS_INLINE:-0} == 1 && $mode != --kernel-ufs-entry ]]; then
            variant+=-inline
            trace_flags+=(-DOP3_UFS_INLINE)
          fi
        elif [[ $mode == --kernel-fpu-check ]]; then
          trace_flags+=(-DOP3_KERNEL_FPU_CHECK)
          entry_flags=(-DOP3_NT_TIMER_ONLY -DOP3_NT_FPU_TIMING)
        elif [[ $mode == --kernelpost || $mode == --kernel-*-return || $mode == --kernel-second-init-call ]]; then
          post_wait=${OP3_NT_ENTRY_WAIT:-8}
          case $post_wait in
            8) ;;
            24) variant+=-long ;;
            *) echo "OP3_NT_ENTRY_WAIT must be 8 or 24 for $mode" >&2; exit 2 ;;
          esac
          entry_flags=(-DOP3_NT_POST_WAIT="$post_wait")
          case $mode in
            --kernel-init-return) trace_flags+=(-DOP3_KERNEL_INIT_RETURN); entry_flags+=(-DOP3_NT_TIMER_ONLY) ;;
            --kernel-debug-return) trace_flags+=(-DOP3_KERNEL_DEBUG_RETURN); entry_flags+=(-DOP3_NT_TIMER_ONLY) ;;
            --kernel-second-init-call) trace_flags+=(-DOP3_KERNEL_SECOND_INIT_CALL); entry_flags+=(-DOP3_NT_TIMER_ONLY) ;;
            --kernel-second-init-return) trace_flags+=(-DOP3_KERNEL_SECOND_INIT_RETURN); entry_flags+=(-DOP3_NT_TIMER_ONLY) ;;
            --kernelpost) trace_flags+=(-DOP3_KERNEL_POST_ENTRY) ;;
          esac
        else
          case ${OP3_NT_ENTRY_WAIT:-16} in
            16) wait_shift=4 ;;
            32) wait_shift=5; variant+=-long ;;
            *) echo 'OP3_NT_ENTRY_WAIT must be 16 or 32' >&2; exit 2 ;;
          esac
          entry_flags=(-DOP3_NT_ENTRY_WAIT_SHIFT="$wait_shift")
        fi
        if [[ ${OP3_KERNEL_LPB_DATA_ALIAS:-0} == 1 ]]; then
          if [[ $mode != --kernel-phase1 || $marker_rva != @(2cd698|2293c|2f7bf8) ||
                ${OP3_KERNEL_GUARD:-0} != 1 ||
                ${OP3_GUARD_RESERVED:-0} != 1 || ${OP3_KERNEL_GUARD_RESERVE_CPU:-0} != 1 ]]; then
            echo 'The loader-block alias image requires a guarded wininit probe' >&2
            exit 2
          fi
          trace_flags+=(-DOP3_KERNEL_LPB_DATA_ALIAS)
          if [[ $marker_rva == 2f7bf8 ]]; then
            if [[ ${OP3_NT_FILE_PROCESS:-smss} != smss ]]; then
              echo 'The process creation probe expects smss.exe as caller' >&2
              exit 2
            fi
            entry_flags+=(-DOP3_NT_WININIT_CREATE)
            case ${OP3_NT_WININIT_CREATE:-} in
              attempt)
                variant+=-attempt
                entry_flags+=(-DOP3_NT_WININIT_ATTEMPT)
                ;;
              status)
                variant+=-status
                trace_flags+=(-DOP3_NT_WININIT_RETURN)
                case ${OP3_NT_WININIT_STATUS_SHIFT:-} in
                  '') ;;
                  0|4|8|12|16|20|24|28)
                    variant+="-nibble${OP3_NT_WININIT_STATUS_SHIFT}"
                    entry_flags+=("-DOP3_NT_WININIT_STATUS_SHIFT=${OP3_NT_WININIT_STATUS_SHIFT}")
                    ;;
                  *) echo 'Invalid status nibble shift' >&2; exit 2 ;;
                esac
                ;;
              *) echo 'Select attempt or status for the wininit creation probe' >&2; exit 2 ;;
            esac
          else
            if [[ ${OP3_NT_FILE_PROCESS:-smss} != wininit ]]; then
              echo 'The wininit progress probe expects wininit.exe as caller' >&2
              exit 2
            fi
            entry_flags=(-DOP3_NT_TIMER_ONLY -DOP3_NT_POST_WAIT=12 -DOP3_KERNEL_SMSS_FILE
                         '-DOP3_NT_PROCESS_NAME="wininit.exe"')
            if [[ $marker_rva == 2293c ]]; then
              entry_flags+=(-DOP3_NT_PROCESS_SYSCALL_REPLAY=4)
            fi
          fi
          lpb_flags=()
          if [[ ${OP3_KERNEL_LPB_VERIFY:-0} == 1 ]]; then
            lpb_flags+=(-DOP3_KERNEL_LPB_VERIFY)
          fi
          if [[ ${OP3_KERNEL_LPB_BASIC_DISPLAY:-0} == 1 ]]; then
            lpb_flags+=(-DOP3_KERNEL_LPB_BASIC_DISPLAY)
          fi
          if [[ ${OP3_KERNEL_LPB_BSOD_VISIBLE:-0} == 1 ]]; then
            lpb_flags+=(-DOP3_KERNEL_LPB_BSOD_VISIBLE)
          fi
          clang --target=armv7-none-eabi -march=armv7-a -nostdlib "${lpb_flags[@]}" -c op3_lpb_data_alias.S -o op3_lpb_data_alias.o
          extra_objects+=(op3_lpb_data_alias.o)
        fi
        if [[ ${OP3_KERNEL_GUARD:-0} == 1 ]]; then
          variant+=-guard
          trace_flags+=(-DOP3_KERNEL_GUARD)
          guard_flags=(-DOP3_GUARD_DXE)
          if [[ ${OP3_KERNEL_GUARD_RESERVE_CPU:-0} == 1 && ${OP3_WINDOWS_ACPI:-0} == 1 ]]; then
            variant+=-reserve
            guard_flags+=(-DOP3_GUARD_CPU_FIXED=0x101)
          fi
          if [[ ${OP3_GUARD_RESERVED:-0} == 1 ]]; then
            variant+=-reserved-guard
            guard_flags+=(-DOP3_GUARD_RESERVED)
            trace_flags+=(-DOP3_GUARD_RESERVED)
          fi
          clang --target=armv7-none-eabi -march=armv7-a -nostdlib "${guard_flags[@]}" \
            -c op3_reset_guard.S -o op3_reset_guard_dxe.o
          extra_objects+=(op3_reset_guard_dxe.o)
        fi
        clang "${freestanding_arm[@]}" "${trace_flags[@]}" -mfloat-abi=soft -mfpu=none \
          -c op3_kernel_trace.c -o "op3_kernel_trace_$variant.o"
        clang --target=armv7-none-eabi -march=armv7-a -nostdlib "${entry_flags[@]}" \
          -c op3_kernel_entry.S -o "op3_kernel_entry_$variant.o"
        extra_objects+=("op3_kernel_trace_$variant.o" "op3_kernel_entry_$variant.o")
      fi
      if [[ ${OP3_WINDOWS_ACPI:-0} == 1 ]]; then
        variant+=-acpi
        trace_flags+=(-DOP3_WINDOWS_ACPI)
        acpi_flags=(-DOP3_WINDOWS_ACPI)
        table_flags=()
        if [[ ${OP3_KERNEL_GUARD:-0} == 1 ]] &&
           [[ $mode == --windows-boot || ( $kernel_probe == true && ${OP3_KERNEL_GUARD_RESERVE_CPU:-0} == 1 ) ]]; then
          acpi_flags+=(-DOP3_WINDOWS_RESERVE_CPU)
        fi
        if [[ ${OP3_WINDOWS_OP3_TIMER:-0} == 1 ]]; then
          variant+=-op3-timer
          acpi_flags+=(-DOP3_WINDOWS_OP3_TIMER)
        fi
        if [[ ${OP3_WINDOWS_ARCH_TIMER_ONLY:-0} == 1 ]]; then
          variant+=-arch-timer
          acpi_flags+=(-DOP3_WINDOWS_ARCH_TIMER_ONLY)
        fi
        if [[ ${OP3_WINDOWS_OP3_GIC:-0} == 1 ]]; then
          variant+=-op3-gic
          acpi_flags+=(-DOP3_WINDOWS_OP3_GIC)
        fi
        if [[ ${OP3_WINDOWS_NO_HP_MSI:-0} == 1 ]]; then
          variant+=-no-hp-msi
          acpi_flags+=(-DOP3_WINDOWS_NO_HP_MSI)
        fi
        if [[ ${OP3_WINDOWS_NO_QC_WATCHDOG:-0} == 1 ]]; then
          variant+=-no-qc-watchdog
          acpi_flags+=(-DOP3_WINDOWS_NO_QC_WATCHDOG)
        fi
        if [[ ${OP3_WINDOWS_OP3_UFS:-0} == 1 ]]; then
          variant+=-op3-ufs
          acpi_flags+=(-DOP3_WINDOWS_OP3_UFS)
          table_flags+=(-DOP3_WINDOWS_OP3_UFS)
          iasl -p op3_ufs op3_ufs.asl
        fi
        if [[ ${OP3_WINDOWS_UFS_IN_DSDT:-0} == 1 ]]; then
          if [[ ${OP3_WINDOWS_OP3_UFS:-0} == 1 ]]; then
            echo 'Direct UFS declaration cannot be combined with a UFS SSDT' >&2
            exit 2
          fi
        fi
        if [[ ${OP3_WINDOWS_MIN_DSDT:-0} == 1 ]]; then
          variant+=-min-dsdt
          table_flags+=(-DOP3_WINDOWS_MIN_DSDT)
          asl_flags=()
          if [[ ${OP3_WIFI_ENABLE:-0} == 1 ]]; then
            if [[ ${OP3_QC_PLATFORM_ENABLE:-0} != 1 || ${OP3_AUDIO_ENABLE:-0} != 1 ||
                  ${OP3_WINDOWS_NO_HP_MSI:-0} == 1 || ${OP3_QC_STAGE1A:-0} == 1 ||
                  ${OP3_QC_STAGE1B:-0} == 1 ]]; then
              echo 'RC0 requires the full QC platform, PM01/audio and the MADT MSI frame' >&2
              exit 2
            fi
            variant+=-wifi
            asl_flags+=(-D OP3_WIFI_ENABLE)
            acpi_flags+=(-DOP3_WIFI_ENABLE)
            table_flags+=(-DOP3_WIFI_ENABLE)
            if [[ ${OP3_WIFI_STRAP:-0} == 1 ]]; then asl_flags+=(-D OP3_WIFI_STRAP); fi
            if [[ ${OP3_WIFI_COLD:-0} == 1 ]]; then asl_flags+=(-D OP3_WIFI_COLD); fi
            if [[ ${OP3_WIFI_MMU9:-0} == 1 ]]; then asl_flags+=(-D OP3_WIFI_MMU9); fi
          fi
          if [[ ${OP3_WINDOWS_BOOT_CPU_ONLY:-0} == 1 ]]; then
            variant+=-boot-cpu
            asl_flags+=(-D OP3_DECLARE_BOOT_CPU_ONLY)
            acpi_flags+=(-DOP3_WINDOWS_BOOT_CPU_ONLY)
          fi
          if [[ ${OP3_KERNEL_GUARD:-0} != 1 ]] ||
             [[ $mode != --windows-boot && ${OP3_KERNEL_GUARD_RESERVE_CPU:-0} != 1 ]]; then
            asl_flags+=(-D OP3_DECLARE_CPU3)
          fi
          if [[ ${OP3_WINDOWS_UFS_IN_DSDT:-0} == 1 ]]; then
            variant+=-ufs-in-dsdt
            asl_flags+=(-D OP3_UFS_IN_DSDT)
          fi
          if [[ ${OP3_WINDOWS_UFS_MAP_PHY:-0} == 1 ]]; then
            variant+=-ufs-phy
            asl_flags+=(-D OP3_UFS_MAP_PHY)
          fi
          if [[ ${OP3_TOUCH_ENABLE:-0} == 1 ]]; then
            variant+=-touch
            asl_flags+=(-D OP3_TOUCH_ENABLE)
            if [[ ${OP3_TOUCHKEY_ENABLE:-0} == 1 ]]; then
              asl_flags+=(-D OP3_TOUCHKEY_ENABLE)
            fi
          fi
          if [[ ${OP3_QC_PLATFORM_ENABLE:-0} == 1 ]]; then
            variant+=-qcplat
            asl_flags+=(-D OP3_QC_PLATFORM_ENABLE)
            if [[ ${OP3_QC_STAGE1A:-0} == 1 ]]; then
              variant+=-1a
              asl_flags+=(-D OP3_QC_STAGE1A)
            elif [[ ${OP3_QC_STAGE1B:-0} == 1 ]]; then
              variant+=-1b
              asl_flags+=(-D OP3_QC_STAGE1B)
            fi
            if [[ ${OP3_PEP_NO_CPR_AGING:-0} == 1 ]]; then
              variant+=-noaging
              asl_flags+=(-D OP3_PEP_NO_CPR_AGING)
            fi
            if [[ ${OP3_PEP_NO_APC_CPR:-0} == 1 ]]; then
              variant+=-noapccpr
              asl_flags+=(-D OP3_PEP_NO_APC_CPR)
            fi
            if [[ ${OP3_PEP_NO_GFX_CPR:-0} == 1 ]]; then
              variant+=-nogfxcpr
              asl_flags+=(-D OP3_PEP_NO_GFX_CPR)
            fi
            if [[ ${OP3_PEP_GFX_OPENLOOP:-0} == 1 ]]; then
              variant+=-gfxol
              asl_flags+=(-D OP3_PEP_GFX_OPENLOOP)
            fi
            if [[ ${OP3_PEP_NO_UFS_OFF:-0} == 1 ]]; then
              variant+=-noufsoff
              asl_flags+=(-D OP3_PEP_NO_UFS_OFF)
            fi
            if [[ ${OP3_PEP_EMPTY_LDRS:-0} == 1 ]]; then
              variant+=-emptyldrs
              asl_flags+=(-D OP3_PEP_EMPTY_LDRS)
            fi
            if [[ ${OP3_QC_NO_SMMU:-0} == 1 ]]; then
              variant+=-nosmmu
              asl_flags+=(-D OP3_QC_NO_SMMU)
            fi
            if [[ ${OP3_SMMU_KEEP_MMSS:-0} == 1 ]]; then
              variant+=-smmummss
              asl_flags+=(-D OP3_SMMU_KEEP_MMSS)
            fi
            if [[ ${OP3_NO_MMU0:-0} == 1 ]]; then
              variant+=-nommu0
              asl_flags+=(-D OP3_NO_MMU0)
            fi
            if [[ ${OP3_NO_MMU3:-0} == 1 ]]; then
              variant+=-nommu3
              asl_flags+=(-D OP3_NO_MMU3)
            fi
            if [[ ${OP3_NO_MMU4:-0} == 1 ]]; then
              variant+=-nommu4
              asl_flags+=(-D OP3_NO_MMU4)
            fi
            if [[ ${OP3_PEP_RAILS_ON:-0} == 1 ]]; then
              variant+=-railson
              asl_flags+=(-D OP3_PEP_RAILS_ON)
            fi
            if [[ ${OP3_PEP_3CPU:-0} == 1 ]]; then
              variant+=-3cpu
              asl_flags+=(-D OP3_PEP_3CPU)
            fi
            if [[ ${OP3_PEP_NO_CLUSTER_LPM:-0} == 1 ]]; then
              variant+=-noclpm
              asl_flags+=(-D OP3_PEP_NO_CLUSTER_LPM)
            fi
            if [[ ${OP3_PEP_NO_SYSTEM_LPM:-0} == 1 ]]; then
              variant+=-nosyslpm
              asl_flags+=(-D OP3_PEP_NO_SYSTEM_LPM)
            fi
            if [[ ${OP3_PEP_WFI_ONLY:-0} == 1 ]]; then
              variant+=-wfionly
              asl_flags+=(-D OP3_PEP_WFI_ONLY)
            fi
            if [[ ${OP3_PEP_SMPS_RPM_ONLY:-0} == 1 ]]; then
              variant+=-smpsrpm
              asl_flags+=(-D OP3_PEP_SMPS_RPM_ONLY)
            fi
            if [[ ${OP3_PEP_CLOCKS_ON:-0} == 1 ]]; then
              variant+=-clkon
              asl_flags+=(-D OP3_PEP_CLOCKS_ON)
            fi
            if [[ ${OP3_PEP_VDD_FLOOR:-0} == 1 ]]; then
              variant+=-vddfloor
              asl_flags+=(-D OP3_PEP_VDD_FLOOR)
            fi
            if [[ -n ${OP3_PEP_DROP:-} ]]; then
              variant+=-pepdrop
              for m in $OP3_PEP_DROP; do asl_flags+=(-D "OP3_PEP_DROP_$m"); done
            fi
          fi
          if [[ ${OP3_GPU_ENABLE:-0} == 1 ]]; then
            variant+=-gpu
            asl_flags+=(-D OP3_GPU_ENABLE)
            if [[ ${OP3_DCS_BRIGHTNESS:-0} == 1 ]]; then
              asl_flags+=(-D OP3_DCS_BRIGHTNESS)
            fi
            if [[ ${OP3_GPU_TREE:-0} == 1 ]]; then
              variant+=-tree
              asl_flags+=(-D OP3_GPU_TREE)
            fi
          fi
          if [[ ${OP3_AUDIO_ENABLE:-0} == 1 ]]; then
            variant+=-audio
            asl_flags+=(-D OP3_AUDIO_ENABLE)
            # op3_audio.asli already provides PM01 and PM02. Reuse those controllers.
            if [[ ${OP3_SIDE_KEYS:-0} == 1 ]]; then
              asl_flags+=(-D OP3_SIDE_KEYS)
            fi
            if [[ ${OP3_RTC_ENABLE:-0} == 1 ]]; then
              asl_flags+=(-D OP3_RTC_ENABLE)
            fi
            if [[ ${OP3_HAPTICS:-0} == 1 ]]; then
              asl_flags+=(-D OP3_HAPTICS)
            fi
            if [[ ${OP3_RGB:-0} == 1 ]]; then
              asl_flags+=(-D OP3_RGB)
            fi
            if [[ ${OP3_BLUETOOTH:-0} == 1 ]]; then
              asl_flags+=(-D OP3_BLUETOOTH)
            fi
            if [[ ${OP3_USB_PERIPHERAL:-0} == 1 ]]; then
              asl_flags+=(-D OP3_USB_PERIPHERAL)
            fi
            if [[ ${OP3_AUDIO_STAGE1A:-0} == 1 ]]; then
              variant+=-a1a
              asl_flags+=(-D OP3_AUDIO_STAGE1A)
            elif [[ ${OP3_AUDIO_ADSP_ONLY:-0} == 1 ]]; then
              variant+=-a1b
              asl_flags+=(-D OP3_AUDIO_ADSP_ONLY)
            fi
            if [[ ${OP3_AUDIO_NO_SPMD:-0} == 1 ]]; then
              asl_flags+=(-D OP3_AUDIO_NO_SPMD)
            fi
          fi
          iasl "${asl_flags[@]}" -p op3_minimal_dsdt op3_minimal_dsdt.asl
        elif [[ ${OP3_WINDOWS_UFS_IN_DSDT:-0} == 1 ]]; then
          variant+=-ufs-in-dsdt
          table_flags+=(-DOP3_WINDOWS_HP_UFS_DSDT)
          asl_flags=()
          if [[ ${OP3_WINDOWS_UFS_MAP_PHY:-0} == 1 ]]; then
            variant+=-ufs-phy
            asl_flags+=(-D OP3_UFS_MAP_PHY)
          fi
          iasl "${asl_flags[@]}" -p op3_ufs_embedded op3_ufs.asl
          python3 - <<'PY'
from pathlib import Path
import struct

def read_table(path, signature):
    data = Path(path).read_bytes()
    assert data[:4] == signature
    assert len(data) == struct.unpack_from('<I',data,4)[0]
    assert sum(data) % 256 == 0
    return data

dsdt = bytearray(read_table('../../w10m/ffu-extract/PLAT/ACPI/dsdt.aml',b'DSDT'))
ufs = read_table('op3_ufs_embedded.aml',b'SSDT')
assert b'QCOM24A5\0' not in dsdt and b'QCOM24A5\0' in ufs
dsdt.extend(ufs[36:])          # Append the new Scope term to the DSDT AML term list.
struct.pack_into('<I',dsdt,4,len(dsdt))
dsdt[9] = 0
dsdt[9] = (-sum(dsdt)) & 255
Path('op3_hp_ufs_dsdt.aml').write_bytes(dsdt)
PY
        fi
        clang "${freestanding_arm[@]}" "${acpi_flags[@]}" -mfloat-abi=soft -mfpu=none \
          -c op3_acpi_audit.c -o op3_acpi_install.o
        clang --target=armv7-none-eabi -march=armv7-a -nostdlib "${table_flags[@]}" -c op3_acpi_tables.S -o op3_acpi_tables.o
        extra_objects+=(op3_acpi_install.o op3_acpi_tables.o)
      fi
      if [[ ${OP3_WINDOWS_DATA_ALIAS:-0} == 1 ]]; then
        if [[ ${OP3_KERNEL_GUARD:-0} != 1 || ${OP3_GUARD_RESERVED:-0} != 1 ||
              ( $mode != --windows-boot && ( $mode != --kernel-phase1 ||
                                            ${OP3_KERNEL_GUARD_RESERVE_CPU:-0} != 1 ) ) ]]; then
          echo 'The Data volume alias requires Windows boot or a Phase 1 probe with a reserved guard' >&2
          exit 2
        fi
        variant+=-data-alias
        trace_flags+=(-DOP3_WINDOWS_DATA_ALIAS)
        alias_flags=()
        if [[ ${OP3_WINDOWS_DATA_ALIAS_WIDE:-0} == 1 ]]; then
          variant+=-bins
          alias_flags+=(-DOP3_WINDOWS_DATA_ALIAS_WIDE)
          trace_flags+=(-DOP3_WINDOWS_DATA_ALIAS_WIDE)
        fi
        clang "${freestanding_arm[@]}" "${alias_flags[@]}" -mfloat-abi=soft -mfpu=none -c op3_data_alias.c -o op3_data_alias.o
        extra_objects+=(op3_data_alias.o)
      fi
      if [[ ${OP3_KERNEL_LPB_DATA_ALIAS:-0} == 1 ]]; then
        variant+=-lpb-data-alias
        if [[ ${OP3_KERNEL_LPB_BASIC_DISPLAY:-0} == 1 ]]; then
          variant+=-basic-display
        fi
        if [[ ${OP3_KERNEL_LPB_BSOD_VISIBLE:-0} == 1 ]]; then
          variant+=-bsod-vis
        fi
        if [[ ${OP3_KERNEL_LPB_VERIFY:-0} == 1 ]]; then
          variant+=-verify
        fi
      fi
      if [[ ${OP3_TOUCH_PROBE:-0} == 1 || ${OP3_TOUCHKEY_PROBE:-0} == 1 || ${OP3_TOUCHKEY_PROBE:-0} == calibrate ]]; then
        trace_flags+=(-DOP3_TOUCH_PROBE)
        probe_flags=()
        if [[ ${OP3_TOUCHKEY_PROBE:-0} == calibrate ]]; then
          variant+=-touchkey-calibrate
          probe_flags+=(-DOP3_TOUCHKEY_CALIBRATE)
        elif [[ ${OP3_TOUCHKEY_PROBE:-0} == 1 ]]; then
          variant+=-touchkey-probe
          probe_flags+=(-DOP3_TOUCHKEY_PROBE)
        else
          variant+=-touch-probe
        fi
        if [[ ${OP3_TOUCH_VREG_ONLY:-0} == 1 ]]; then
          probe_flags+=(-DOP3_TOUCH_VREG_ONLY)
        fi
        if [[ ${OP3_TOUCH_GLINK_BITS:-0} == 1 ]]; then
          probe_flags+=(-DOP3_TOUCH_GLINK_BITS)
        fi
        if [[ ${OP3_TOUCH_FIND_ONLY:-0} == 1 ]]; then
          probe_flags+=(-DOP3_TOUCH_FIND_ONLY)
        fi
        clang "${freestanding_arm[@]}" "${probe_flags[@]}" -mfloat-abi=soft -mfpu=none -c op3_touch_probe.c -o op3_touch_probe.o
        extra_objects+=(op3_touch_probe.o)
      elif [[ ${OP3_TOUCH_ENABLE:-0} == 1 ]]; then
        trace_flags+=(-DOP3_TOUCH_ENABLE)
        touch_cflags=()
        if [[ ${OP3_TOUCHKEY_ENABLE:-0} == 1 ]]; then
          variant+=-s1302
          touch_cflags+=(-DOP3_TOUCHKEY_ENABLE)
        fi
        if [[ ${OP3_GPU_ENABLE:-0} == 1 ]]; then
          touch_cflags+=(-DOP3_GPU_ENABLE)
        fi
        clang "${freestanding_arm[@]}" "${touch_cflags[@]}" -mfloat-abi=soft -mfpu=none -c op3_touch_probe.c -o op3_touch_probe.o
        extra_objects+=(op3_touch_probe.o)
      fi
      if [[ ${OP3_CI_DEV:-0} == 1 ]]; then
        variant+=-cidev
        trace_flags+=(-DOP3_CI_DEV)
        clang "${freestanding_arm[@]}" -mfloat-abi=soft -mfpu=none -c op3_ci_dev.c -o op3_ci_dev.o
        extra_objects+=(op3_ci_dev.o)
      fi
      if [[ -n ${OP3_DRVPATCH:-} ]]; then
        [[ $OP3_DRVPATCH == 3 ]] || variant+=-dp${OP3_DRVPATCH}
        trace_flags+=(-DOP3_DRVPATCH)
        clang "${freestanding_arm[@]}" -mfloat-abi=soft -mfpu=none -DOP3_DRVPATCH_SET=${OP3_DRVPATCH} -c op3_drvpatch.c -o op3_drvpatch.o
        extra_objects+=(op3_drvpatch.o)
        if [[ $OP3_DRVPATCH == 3 ]]; then
          clang --target=armv7-none-eabi -march=armv7-a -nostdlib -c op3_qctree_trace.S -o op3_qctree_trace.o
          extra_objects+=(op3_qctree_trace.o)
        fi
      fi
      if [[ ${OP3_BUGCHECK_SHOW:-0} == 1 ]]; then
        variant+=-bcshow
        [[ ${OP3_GUARD_DEATHWATCH:-0} == 1 ]] && variant+=-dw
        [[ -n ${OP3_GUARD_QUIET_AFTER:-} ]] && variant+=-q${OP3_GUARD_QUIET_AFTER}
        bc_flags=()
        if [[ ${OP3_BC_WAIT_DIAG:-0} == 1 ]]; then
          bc_flags+=(-DOP3_BC_WAIT_DIAG)
          if [[ ${OP3_DRVPATCH:-} == 3 ]]; then
            variant+=-treeprobe
          elif [[ ${OP3_BC_TREE_TRACE:-0} == 1 ]]; then
            variant+=-treeread
          else
            variant+=-waitdiag
          fi
        fi
        if [[ ${OP3_BC_TREE_TRACE:-0} == 1 ]]; then
          bc_flags+=(-DOP3_BC_TREE_TRACE)
        fi
        trace_flags+=(-DOP3_BUGCHECK_SHOW)
        clang "${freestanding_arm[@]}" "${bc_flags[@]}" -mfloat-abi=soft -mfpu=none -c op3_bugcheck_show.c -o op3_bugcheck_show.o
        clang --target=armv7-none-eabi -march=armv7-a -nostdlib "${bc_flags[@]}" -c op3_bugcheck_stub.S -o op3_bugcheck_stub.o
        extra_objects+=(op3_bugcheck_show.o op3_bugcheck_stub.o)
      fi
      if [[ ${OP3_GOP_1440P:-0} == 1 ]]; then
        variant+=-gop1440
        dxe_flags+=(-DOP3_GOP_1440P)
        trace_flags+=(-DOP3_GOP_1440P)
        if [[ ${OP3_GOP_DECIMATE:-0} == 1 ]]; then
          variant+=-decimate
          trace_flags+=(-DOP3_GOP_DECIMATE)
        elif [[ ${OP3_GOP_OOBE_ZOOM:-0} == 1 ]]; then
          variant+=-oobe-zoom
          dxe_flags+=(-DOP3_GOP_OOBE_ZOOM)
          trace_flags+=(-DOP3_GOP_OOBE_ZOOM)
        fi
      elif [[ -n ${OP3_GOP_TEST_MODE:-} ]]; then
        case "$OP3_GOP_TEST_MODE" in
          1280x2560|1408x2560|1440x2272) ;;
          *) echo 'OP3_GOP_TEST_MODE must be 1280x2560, 1408x2560 or 1440x2272' >&2; exit 2 ;;
        esac
        variant+=-gop${OP3_GOP_TEST_MODE}
        dxe_flags+=("-DOP3_GOP_TEST_WIDTH=${OP3_GOP_TEST_MODE%x*}")
        trace_flags+=("-DOP3_GOP_TEST_WIDTH=${OP3_GOP_TEST_MODE%x*}" "-DOP3_GOP_TEST_HEIGHT=${OP3_GOP_TEST_MODE#*x}")
      elif [[ ${OP3_GOP_720P:-0} == 1 ]]; then
        variant+=-gop720
        trace_flags+=(-DOP3_GOP_720P)
      fi
      clang "${freestanding_arm[@]}" "${trace_flags[@]}" -c op3_boot_trace.c -o "op3_boot_trace_$variant.o"
      extra_objects+=("op3_boot_trace_$variant.o")
    fi
    clang --target=armv7-none-eabi -march=armv7-a -nostdlib -DSEC_PRECACHE -c sec_smem_ram.S -o sec_smem_ram_precache.o
    clang --target=armv7-none-eabi -march=armv7-a -nostdlib "${dxe_flags[@]}" -c sec_dxecore.S -o sec_dxecore.o
    var_flags=()
    if [[ -n ${OP3_RTC_OFFSET:-} ]]; then
      if [[ ${OP3_RTC_ENABLE:-0} != 1 || ! $OP3_RTC_OFFSET =~ ^[1-9][0-9]{0,9}$ ]] ||
         (( OP3_RTC_OFFSET > 4294967295 )); then
        echo 'RTC offset must be a positive uint32 in seconds with OP3_RTC_ENABLE=1' >&2
        exit 2
      fi
      var_flags+=("-DOP3_RTC_OFFSET=${OP3_RTC_OFFSET}U")
    fi
    clang "${freestanding_arm[@]}" "${var_flags[@]}" -c emu_var.c -o "emu_var_$variant.o"
    clang "${freestanding_arm[@]}" "${trace_flags[@]}" -c op3_gop.c -o "op3_gop_$variant.o"
    extra_objects+=(sec_smem_ram_precache.o sec_dxecore.o "emu_var_$variant.o" "op3_gop_$variant.o")
  fi
  clang --target=armv7-none-eabi -march=armv7-a -nostdlib \
    "${progress_flags[@]}" -c sec_progress.S -o "sec_progress_$variant.o"
  extra_objects+=("sec_progress_$variant.o")
fi
tag="sec-$variant"
shim="bootshim_sec_$variant"
clang --target=armv7-none-eabi -march=armv7-a -nostdlib \
  -DSTOCK_DTB_BYTES="$dtb_bytes" -DWITH_VECTORS -DWITH_SEC_AE0 \
  -c bootshim_con32_reloc.S -o "$shim.o"
clang --target=armv7-none-eabi -march=armv7-a -nostdlib \
  "${console_flags[@]}" -c con32.S -o "con32_$variant.o"
clang --target=armv7-none-eabi -march=armv7-a -nostdlib \
  "${vector_flags[@]}" -c ../vec32/vec32.S -o "vec32_$variant.o"
clang --target=armv7-none-eabi -march=armv7-a -nostdlib \
  "${marker_flags[@]}" -c sec_ae0.S -o "sec_$variant.o"
ld.lld --defsym="sec_thumb_site=$thumb_site" -T link_sec_ae0.ld -o "$shim.elf" \
  "$shim.o" "con32_$variant.o" "sec_$variant.o" "${extra_objects[@]}" "vec32_$variant.o"
llvm-objcopy -O binary "$shim.elf" "$shim.bin"
llvm-nm -n --defined-only "$shim.elf" > "$tag-symbols.txt"
python3 - "$shim" "$tag" "$checkpoint" <<'PY'
from pathlib import Path
import hashlib, json, re, struct
import sys

shim, tag, checkpoint = sys.argv[1:]
code = Path(f'{shim}.bin').read_bytes()
symbols = {n: int(a,16) for a,_,n in (line.split() for line in Path(f'{tag}-symbols.txt').read_text().splitlines())}
magic,start,end,endian = struct.unpack_from('<4I',code,0x24)
test_gop = re.search(r'-gop\d+x\d+$', tag)
dxe_build = (re.sub(r'-\d+s(?=-acpi)|-gop\d+x\d+$', '', tag)
             .removesuffix('-decimate').removesuffix('-oobe-zoom').removesuffix('-gop720').removesuffix('-gop1440')
             .removesuffix('-treeprobe').removesuffix('-treeread').removesuffix('-waitdiag').removesuffix('-q3').removesuffix('-q15').removesuffix('-dw').removesuffix('-bcshow').removesuffix('-dp1').removesuffix('-dp2').removesuffix('-dp3').removesuffix('-dp4').removesuffix('-dp5').removesuffix('-dp6').removesuffix('-dp7').removesuffix('-dp8').removesuffix('-dp9').removesuffix('-cidev').removesuffix('-s1302').removesuffix('-touch-probe').removesuffix('-touchkey-probe').removesuffix('-touchkey-calibrate')
             .removesuffix('-lpb-data-alias-basic-display-bsod-vis-verify').removesuffix('-lpb-data-alias-basic-display-bsod-vis').removesuffix('-lpb-data-alias-basic-display-verify').removesuffix('-lpb-data-alias-basic-display').removesuffix('-lpb-data-alias-verify').removesuffix('-lpb-data-alias').removesuffix('-data-alias-bins').removesuffix('-data-alias').removesuffix('-a1b').removesuffix('-a1a').removesuffix('-audio').removesuffix('-tree').removesuffix('-gpu').removesuffix('-pepdrop').removesuffix('-vddfloor').removesuffix('-clkon').removesuffix('-smpsrpm').removesuffix('-wfionly').removesuffix('-nosyslpm').removesuffix('-noclpm').removesuffix('-3cpu').removesuffix('-railson').removesuffix('-nommu4').removesuffix('-nommu3').removesuffix('-nommu0').removesuffix('-smmummss').removesuffix('-nosmmu').removesuffix('-emptyldrs').removesuffix('-noufsoff').removesuffix('-gfxol').removesuffix('-nogfxcpr').removesuffix('-noapccpr').removesuffix('-noaging').removesuffix('-1b').removesuffix('-1a').removesuffix('-qcplat').removesuffix('-touch').removesuffix('-ufs-phy').removesuffix('-ufs-in-dsdt').removesuffix('-boot-cpu').removesuffix('-wifi').removesuffix('-min-dsdt')
             .removesuffix('-op3-ufs').removesuffix('-no-qc-watchdog')
             .removesuffix('-no-hp-msi').removesuffix('-op3-gic').removesuffix('-arch-timer')
             .removesuffix('-op3-timer').removesuffix('-acpi')
             .removesuffix('-28s').removesuffix('-210s').removesuffix('-240s').removesuffix('-300s').removesuffix('-180s').removesuffix('-420s').removesuffix('-600s')
             .removesuffix('-wide')
             .removesuffix('-panel-kick').removesuffix('-ufs-audit').removesuffix('-wdt-audit')
             .removesuffix('-preboot-guard').removesuffix('-reserved-guard')
             .removesuffix('-reserve')
             .removesuffix('-guard').removesuffix('-low').removesuffix('-high')
             .removesuffix('-inline')
             .removesuffix('-param1').removesuffix('-param2').removesuffix('-caller110')
             .removesuffix('-timer110').removesuffix('-timergsiv')
             .removesuffix('-status0').removesuffix('-status4').removesuffix('-status8').removesuffix('-common')
             .removesuffix('-csrss').removesuffix('-wininit').removesuffix('-services')
             .removesuffix('-nibble28').removesuffix('-nibble24').removesuffix('-nibble20')
             .removesuffix('-nibble16').removesuffix('-nibble12').removesuffix('-nibble8')
             .removesuffix('-nibble4').removesuffix('-nibble0').removesuffix('-status').removesuffix('-attempt')
             .removesuffix('-2cdef4').removesuffix('-2f7bf8').removesuffix('-43df64').removesuffix('-2e9c50')
             .removesuffix('-2293c')
             .removesuffix('-360304').removesuffix('-36031c').removesuffix('-360324').removesuffix('-2cd698')
             .removesuffix('-4ee3a8').removesuffix('-4ee6f0').removesuffix('-4ee784')
             .removesuffix('-4ee8a4').removesuffix('-4ee8f8').removesuffix('-4eeaf0')
             .removesuffix('-4ef3fc').removesuffix('-4ef4c0').removesuffix('-4ef520')
             .removesuffix('-4f5ccc').removesuffix('-4f5cdc').removesuffix('-4f5cec')) in (
    'sec-39b6-dxecore', 'sec-39b6-boottrace', 'sec-39b6-kerneltrace', 'sec-39b6-kerneltrace-long',
    'sec-39b6-kernelresume', 'sec-39b6-kernelpost', 'sec-39b6-kernelpost-long',
    'sec-39b6-kernel-init-return', 'sec-39b6-kernel-init-return-long',
    'sec-39b6-kernel-second-init-return', 'sec-39b6-kernel-second-init-return-long',
    'sec-39b6-kernel-second-init-call', 'sec-39b6-kernel-second-init-call-long',
    'sec-39b6-kernel-bugcheck', 'sec-39b6-kernel-fpu-check', 'sec-39b6-kernel-idle', 'sec-39b6-kernel-phase1', 'sec-39b6-kernel-phase1-hal', 'sec-39b6-kernel-ufs-entry', 'sec-39b6-kernel-ufs-find', 'sec-39b6-kernel-ufs-mode', 'sec-39b6-kernel-ufs-early-fail', 'sec-39b6-kernel-ufs-regs', 'sec-39b6-kernel-ufs-config', 'sec-39b6-kernel-ufs-map', 'sec-39b6-kernel-ufs-hce', 'sec-39b6-kernel-ufs-linkup', 'sec-39b6-kernel-ufs-after-phy', 'sec-39b6-kernel-ufs-nop', 'sec-39b6-kernel-ufs-ready', 'sec-39b6-kernel-ufs-start', 'sec-39b6-kernel-ufs-link', 'sec-39b6-kernel-ufs-init',
    'sec-39b6-kernel-debug-return', 'sec-39b6-kernel-debug-return-long',
    'sec-39b6-windows-boot', 'sec-39b6-acpi-audit',
)
if dxe_build:
    assert (magic,start,endian)==(0x016F2818,0,0x04030201) and 0x182000 <= end <= 0x1F8000
else:
    assert (magic,start,end,endian)==(0x016F2818,0,0x182000,0x04030201)
assert len(code)==end
smem_probe = dxe_build or tag in ('sec-39b6-smem', 'sec-39b6-smem-version', 'sec-39b6-smem-ram', 'sec-39b6-precache', 'sec-39b6-postcache', 'sec-39b6-secend')
if tag in ('sec-39b6-fastboot', 'sec-39b6-progress') or smem_probe:
    lk = Path('../../backup/aboot.img').read_bytes()
    assert hashlib.sha256(lk).hexdigest() == '7d597c442835dddfd6492281d2f7ee837a07d0423618890679e655004311838d'
    assert struct.unpack_from('<3I', lk, 0x4DFCC) == (0xE3A00002,0xE28DD008,0xE8BD4010)
    assert struct.unpack_from('<I',lk,0x4DFD8)[0] == 0xEAFFD523
fd = Path('../out/elite-x3-uefi-nopatch.fd').read_bytes()
assert len(fd)==0x180000 and code[0x2000:0x182000]==fd
assert struct.unpack_from('<I',fd,0xAC0)[0]==0xEE0C0F10
assert struct.unpack_from('<I',fd,0xAE0)[0]==0xFA000BAA
marker=symbols['sec_ae0_marker']
offset=int(checkpoint,16)
site=0x80200000+offset
patches={0xAC0:0xE320F000}
if tag == 'sec-39b6-progress' or smem_probe:
    original_calls = {0x39B6:'05f04bfb', 0x906C:'fdf73afd', 0x9070:'03f0c4fb',
                      0xC824:'f6f72cfd', 0xC83C:'f4f786e9', 0x9074:'03f080fe'}
    if smem_probe:
        original_calls.update({0x9078:'f7f7baea', 0x9084:'fdf7fefa', 0x689C:'07f042ff',
                               0xE750:'fff704ff', 0xE772:'f5f75ffc', 0xE784:'00f044f9'})
    if tag == 'sec-39b6-smem-ram':
        original_calls.update({0xE7D2:'f5f72ffc', 0x68B4:'fff740fb', 0x68B8:'40498842',
                               0x5F6E:'fef761f8', 0x5F98:'fdf776ff'})
    if tag == 'sec-39b6-precache':
        original_calls.update({0xE7D2:'f5f72ffc', 0x68B4:'fff740fb', 0x3F74:'f0b5c3b0',
                               0x908A:'fcf777fd', 0x909C:'fdf776fa', 0x90AC:'faf79cf9',
                               0x90B0:'02f00efc', 0x90B8:'fbf710fc',
                               0x5F6E:'fef761f8', 0x5F98:'fdf776ff'})
        assert fd[0xED5C:0xED60] == bytes.fromhex('f8b50446')
        patches[0xED5C] = 0x47704608
    if tag == 'sec-39b6-postcache':
        original_calls.update({0xE7D2:'f5f72ffc', 0x68B4:'fff740fb', 0x3F74:'f0b5c3b0',
                               0x908A:'fcf777fd', 0x909C:'fdf776fa', 0x90AC:'faf79cf9',
                               0x90B0:'02f00efc', 0x6922:'d0e90a78', 0x90B8:'fbf710fc',
                               0x90EA:'fef73dfa', 0x9116:'fdf773fc', 0x9142:'fbf7e1f8',
                               0x9146:'f7f7c5ff', 0x9150:'03f060fa',
                               0x5F6E:'fef761f8', 0x5F98:'fdf776ff'})
        assert fd[0xED5C:0xED60] == bytes.fromhex('f8b50446')
        patches[0xED5C] = 0x47704608
    if tag == 'sec-39b6-secend':
        original_calls.update({0xE7D2:'f5f72ffc', 0x68B4:'fff740fb', 0x3F74:'f0b5c3b0',
                               0x908A:'fcf777fd', 0x909C:'fdf776fa', 0x90AC:'faf79cf9',
                               0x90B0:'02f00efc', 0x6922:'d0e90a78', 0x90B8:'fbf710fc',
                               0x90EA:'fef73dfa', 0x9116:'fdf773fc', 0x9142:'fbf7e1f8',
                               0x9146:'f7f7c5ff', 0x9150:'03f060fa', 0x918E:'fbf78bf8',
                               0x91B4:'fef7cafb',
                               0x5F6E:'fef761f8', 0x5F98:'fdf776ff'})
        assert fd[0xED5C:0xED60] == bytes.fromhex('f8b50446')
        patches[0xED5C] = 0x47704608
    if dxe_build:
        original_calls.update({0xE7D2:'f5f72ffc', 0x68B4:'fff740fb', 0x3F74:'f0b5c3b0',
                               0x908A:'fcf777fd', 0x909C:'fdf776fa', 0x90AC:'faf79cf9',
                               0x90B0:'02f00efc', 0x6922:'d0e90a78', 0x90B8:'fbf710fc',
                               0xC38E:'02f0e5fc', 0x6DF8:'07f0b0ff', 0x7864:'48468847',
                               0x5F6E:'fef761f8', 0x5F98:'fdf776ff'})
        assert fd[0xED5C:0xED60] == bytes.fromhex('f8b50446')
        patches[0xED5C] = 0x47704608
        assert fd[0x65A0:0x65A4] == bytes.fromhex('4ff04c71')
        assert fd[0x65A6:0x65AA] == bytes.fromhex('04f14c70')
        patches[0x65A0] = 0x711CF04F
        patches[0x65A6] = 0x701CF104
    table = symbols['sec_progress_patches'] - 0x80008000
    for i, (call, original) in enumerate(original_calls.items()):
        address, target = struct.unpack_from('<2I', code, table + i*8)
        assert address == 0x80200000 + call
        assert fd[call:call+4] == bytes.fromhex(original)
        disp = target - ((address + 4) & ~3)
        assert disp % 4 == 0 and -0x400000 <= disp < 0
        first = 0xF400 | ((disp >> 12) & 0x3FF)
        second = 0xE800 | ((disp >> 1) & 0x7FE)
        patches[call] = (second << 16) | first
    assert struct.unpack_from('<2I', code, table + len(original_calls)*8) == (0, 0)
elif checkpoint == 'ae0':
    disp=marker-(site+8)
    assert disp%4==0 and -(1<<25)<=disp<(1<<25)
    patches[offset]=0xEA000000|((disp>>2)&0xFFFFFF)
else:
    original_words = {'39aa': '09f07dfa', '39ae': '09f047f9', '39b6': '05f04bfb'}
    assert fd[offset:offset+4] == bytes.fromhex(original_words[checkpoint])
    patches[offset]=symbols['sec_thumb_patch']
expected=bytearray(fd)
for patch_offset, word in patches.items():
    struct.pack_into('<I',expected,patch_offset,word)
if dxe_build or tag in ('sec-39b6-postcache', 'sec-39b6-secend'):
    assert expected[0x11C79] == ord('0') and expected[0x11CDC] == ord('1') and expected[0x11CE8] == ord('1')
    expected[0x11C79] = ord('#')
    expected[0x11CDC] = ord('0')
    expected[0x11CE8] = ord('2')
if dxe_build:
    assert expected[0x11D23:0x11D2B] == b'Conv,   '
    assert expected[0x126C8:0x126D0] == b'Conv,   '
    expected[0x11D23:0x11D2B] = b'BsCode, '
    expected[0x126C8:0x126D0] = b'BsCode, '
    assert expected[0x1207A] == ord('0') and expected[0x12087] == ord('8')
    expected[0x1207A] = ord('3')
    if tag.endswith('-gop1440-oobe-zoom'):
        assert expected[0x12086] == ord('0')
        expected[0x12086:0x12088] = b'14'
        assert expected[0x1225F] == ord('0') and expected[0x1226B] == ord('8')
        expected[0x1225F] = ord('8')
        expected[0x1226B] = ord('0')
    elif tag.removesuffix('-decimate').endswith('-gop1440') or test_gop:
        assert expected[0x12086] == ord('0')
        expected[0x12086] = ord('1')
        expected[0x12087] = ord('0')
        assert expected[0x1225F] == ord('0') and expected[0x1226B] == ord('8')
        expected[0x1225F] = ord('4')
        expected[0x1226B] = ord('4')
    else:
        expected[0x12087] = ord('C')
    assert expected[0x1220A:0x1220C] == b'33'
    expected[0x1220A:0x1220C] = b'27'
    assert expected[0x13686:0x13688] == b'7F'
    expected[0x13686:0x13688] = b'00'
Path(f'../out/elite-x3-uefi-{tag}-expected.fd').write_bytes(expected)
dtb=Path('../../dtb/stock-dtb-section.bin').read_bytes()
assert dtb[:4]==bytes.fromhex('d00dfeed') and (end+len(dtb))%4==0
kernel=code+dtb
Path(f'{tag}-kernel.bin').write_bytes(kernel)
layout={
 'prefix_bytes':end,'kernel_bytes':len(kernel),'fd_source':symbols['fd_payload_start'],
 'fd_source_end':symbols['fd_payload_end'],'fd_destination':0x80200000,'fd_bytes':len(fd),
 'relocated_dtb_section':[0x80008000+end,0x80008000+len(kernel)],
 'preserved_lk_dtb':0x42000000,'marker':marker,'checkpoint':site,
 'fd_source_sha256':hashlib.sha256(fd).hexdigest(),
 'fd_expected_sha256':hashlib.sha256(expected).hexdigest(),
 'patches':{f'{patch_offset:#X}':f'{word:08X}' for patch_offset, word in patches.items()},
}
Path(f'../out/{tag}-layout.json').write_text(json.dumps(layout,indent=2)+'\n')
print(f'{tag}: prefix={end:#x}, kernel={len(kernel):#x}, marker={marker:#x}')
PY
/root/op3-venv/bin/python3 /root/Mu-Silicium/Resources/Scripts/mkbootimg.py \
  --kernel "$PWD/$tag-kernel.bin" --ramdisk "$root/dtb/stock-ramdisk.gz" \
  --header_version 1 --pagesize 4096 --base 0x80000000 --kernel_offset 0x00008000 \
  --ramdisk_offset 0x01000000 --second_offset 0x00f00000 --tags_offset 0x00f00000 \
  -o "$root/native/out/oneplus3-w10m-32$tag-reloc.img"
sha256sum "$root/native/out/oneplus3-w10m-32$tag-reloc.img"
