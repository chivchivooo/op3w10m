DefinitionBlock ("", "DSDT", 2, "ONEPLS", "OP3MIN", 1)
{
    Scope (\_SB)
    {
        Device (CPU0)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, Zero)
        }

#ifndef OP3_DECLARE_BOOT_CPU_ONLY
        Device (CPU1)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, One)
        }

        Device (CPU2)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 2)
        }
#ifdef OP3_DECLARE_CPU3
        Device (CPU3)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 3)
        }
#endif
#endif
#ifdef OP3_UFS_IN_DSDT
#include "op3_ufs_device.asli"
#endif
#ifdef OP3_TOUCH_ENABLE
#include "op3_touch_device.asli"
#endif
#ifdef OP3_QC_PLATFORM_ENABLE
#include "op3_qc_platform.asli"
#ifdef OP3_GPU_ENABLE
#include "op3_gpu0.asli"
#endif
#ifdef OP3_AUDIO_ENABLE
#include "op3_audio.asli"
#ifdef OP3_WIFI_ENABLE
#include "op3_wifi.asli"
#endif
#ifdef OP3_SIDE_KEYS
#include "op3_buttons.asli"
#endif
#ifdef OP3_RTC_ENABLE
#include "op3_rtc.asli"
#endif
#ifdef OP3_HAPTICS
#include "op3_hwn1.asli"
#endif
#ifdef OP3_RGB
#include "op3_hwn0.asli"
#endif
#ifdef OP3_BLUETOOTH
#include "op3_bt.asli"
#endif
#ifdef OP3_USB_PERIPHERAL
#include "op3_usbfn.asli"
#endif
#endif
#endif
    }
#ifdef OP3_QC_PLATFORM_ENABLE
#ifndef OP3_QC_STAGE1A
#ifndef OP3_QC_STAGE1B
#include "op3_qc_pep_scopes.asli"
#ifdef OP3_GPU_ENABLE
#include "op3_gpu_pep_scopes.asli"
#endif
#ifdef OP3_AUDIO_ENABLE
#include "op3_audio_pep_scopes.asli"
#ifdef OP3_WIFI_ENABLE
#ifndef OP3_BLUETOOTH
#include "op3_wifi_ewmd.asli"
#endif
#endif
#ifdef OP3_BLUETOOTH
#include "op3_bt_pep_scopes.asli"
#endif
#ifdef OP3_USB_PERIPHERAL
#include "op3_usbfn_pep_scopes.asli"
#endif
#endif
#endif
#endif
#endif
}
