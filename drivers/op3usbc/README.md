# op3usbc - USB Accessories (OTG)

Lets a mouse, a keyboard, a flash drive or a hub work on the USB-C port of the OnePlus 3. Without it the port stays a device port for a PC: nothing in Windows talks to the port chip of this phone, asks for the host role or feeds the port.

**Status:** experimental, do not use it daily yet. A mouse, three flash drives (one of them UASP), a hub and a Realtek network adapter work. Version 2 froze the phone once when an accessory was plugged in and did not notice unplugging. Version 3 notices it, and the freeze has not come back, but it was rare. Version 4 also notices a dead device port (below), but its repair did not work the one time it was needed.

## How It Works

1. The `FUSB301` port chip (I2C7, address `0x21`) reports an accessory (`TYPE = 0x10`). Its ID line is PMI8996 GPIO 6.
2. The driver asks `urscx01000.sys` for no role, waits until the power of the USB block has gone, switches it on itself and only then asks for the host role. The new role writes to the controller without checking its power, and a write without power freezes the phone. The driver also removes the role Windows remembers, so that a crash cannot leave the phone in host mode.
3. It switches on 5 V: `OTG_CFG` by command, pulse skipping off (`0x211F6`), 20 ms, then bit 0 of `0x21242`.
4. While the phone is a host, the driver checks the ID line, the chip and whether the controller sees a device. After 3 s without one it switches 5 V off briefly and restarts the chip.
5. On unplugging, 5 V go off first, then the port becomes a device port again the same way.

6. Sometimes the device port is dead from the start of Windows: the cable is noticed, but the PC never sees the phone, and replugging does not help. If a PC or charger is attached, the controller has power and got no address from a PC for 10 s, the driver ends the device role and starts it again as in step 2. It does so once per cable and twice per start of Windows at most. While it does, `Parameters\Restarting` is 1: if the phone freezes over it, the next start finds the mark and leaves the port alone. Set the value to 0 to allow it again. On the phone this has not helped yet: the old role never gave up its power, so the driver did not ask for the new one. Restarting Windows helps.

5 V are refused if the chip does not report an accessory or if there is already a voltage on the port. They go off on a fault, when the driver stops and when the system powers down. After three faults in a row the driver waits until the accessory is unplugged.

With the display off and nothing attached the driver does not poll, so an accessory is noticed when the display is on.

## Build and Test

```bash
./build_op3usbc.sh                 # clang, lld, llvm
pip install unicorn pefile
python3 test_op3usbc.py            # 120 checks against a model of the phone
```

## Install

Copy `op3usbc.sys` to `Windows\System32\drivers` and prepare the offline `SYSTEM` hive. The script adds the service and the device, gives flash drives with UASP the ordinary USB storage driver, and keeps the host controller awake, because it does not notice new devices once it sleeps:

```bash
python3 stage_op3usbc_hive.py SYSTEM SYSTEM.new
```

Keep `RoleSwitchMode = 2` in `Control\usb`: the phone has to start as a USB device.

The driver keeps its last 64 events in `Services\op3usbc\Parameters\Log` (time in 0.82 ms units, event, value; the list of events is in the source). `RegistersSilent` and `RegistersLinked` hold the controller registers of a dead and of a working port.
