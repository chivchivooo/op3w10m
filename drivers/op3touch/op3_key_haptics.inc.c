/*
 * Short pulse of the vibration motor for every press of Back, Home and Search.
 *
 * Windows does not ask for one: its shell only vibrates for presses that it handles itself. The request goes to
 * the vibrator interface, so it works with op3haptics.sys and with the original driver. The touch thread only
 * leaves a note (key_pulse); everything here runs in op3_fpc_thread and does not wait for the pulse to end.
 */
#define KEY_PULSE_100NS          800000ULL      /* 80 ms: what this motor needs to be felt */
#define KEY_PULSE_STRENGTH       45U           /* percent; 100 and 60 were too strong for a key on the phone */
#define IOCTL_HWN_SET_STATE      0x00228000U

/* {825E8FD3-6467-4A5B-ABFB-BB010734FF4D} */
static const GUID g_guid_vibrator = {
    0x825E8FD3U, 0x6467U, 0x4A5BU, { 0xABU, 0xFBU, 0xBBU, 0x01U, 0x07U, 0x34U, 0xFFU, 0x4DU }
};

static __attribute__((noinline, minsize)) NTSTATUS op3_motor(OP3_DEV_EXT *d, ULONG on) {
    /* header: size, version, count | id, type 2 = vibrator, strength, five unused settings, state */
    ULONG packet[12] = { sizeof(packet), 1U, 1U, 0U, 2U, KEY_PULSE_STRENGTH, 0U, 0U, 0U, 0U, 0U, on };
    KEVENT ev;
    IO_STATUS_BLOCK iosb = { 0, 0 };
    KeInitializeEvent(&ev, 0, 0);
    IRP *irp = IoBuildDeviceIoControlRequest(IOCTL_HWN_SET_STATE, d->motor_dev, packet, sizeof(packet), 0, 0, 0, &ev, &iosb);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    (irp->CurrentStackLocation - 1)->FileObject = d->motor_file;
    NTSTATUS st = IofCallDriver(d->motor_dev, irp);
    if (st == STATUS_PENDING) {
        KeWaitForSingleObject(&ev, 0, 0, 0, 0);
        st = iosb.Status;
    }
    return st;
}

/* Ends a pulse at once or, from the tick, when its time is up. The file is only held during a pulse. */
static __attribute__((noinline, minsize)) void op3_key_pulse_end(OP3_DEV_EXT *d) {
    if (!d->motor_file) return;
    if (!NT_SUCCESS(op3_motor(d, 0U))) (void)op3_motor(d, 0U);
    ObfDereferenceObject(d->motor_file);
    d->motor_file = 0;
}

static __attribute__((noinline, minsize)) void op3_key_pulse_tick(OP3_DEV_EXT *d) {
    if (d->motor_file) {
        /* A press during a pulse belongs to it. */
        d->key_pulse = 0U;
        if (KeQueryInterruptTime() - d->motor_since >= KEY_PULSE_100NS) op3_key_pulse_end(d);
        return;
    }
    if (!d->key_pulse) return;
    d->key_pulse = 0U;
    WCHAR *link = 0;
    if (NT_SUCCESS(IoGetDeviceInterfaces(&g_guid_vibrator, 0, 0, &link)) && link && link[0]) {
        UNICODE_STRING name;
        RtlInitUnicodeString(&name, link);
        if (!NT_SUCCESS(IoGetDeviceObjectPointer(&name, FILE_READ_DATA_WRITE_DATA, &d->motor_file, &d->motor_dev))) {
            d->motor_file = 0;
        } else {
            d->motor_since = KeQueryInterruptTime();
            if (!NT_SUCCESS(op3_motor(d, 1U))) op3_key_pulse_end(d);
        }
    }
    if (link) ExFreePool(link);
}
