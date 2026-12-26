# op3haptics.sys: vibration motor

Clean-room ARM32 WDM driver for the OnePlus 3 vibration motor on Windows 10 Mobile `10.0.14393.953`. It takes the place of `qchwnhaptics8996.sys` and `mshwnclx.sys` on `ACPI\QCOM24A4` (`HWN1`) and offers Windows the same interface, so ring tones, alarms, notifications and fingerprint feedback need no other changes. The keys below the screen vibrate through [op3touch.sys](../op3touch/README.md).

**Status:** experimental. Passes the emulator tests; on one phone the fingerprint and key pulses work and the device goes to D3 after each one. Known problem: with an earlier version, which kept the device in D0, 2 of 4 power-offs got stuck after Windows had shut down, with a black screen until a forced reset. With this version five timed power-offs were normal, two of them after the display had been off for minutes, and one is unclear. The cause is not confirmed.

## Why a new driver

The HP Elite x3 has a linear actuator, the OnePlus 3 a brushed motor (ERM). The fingerprint reader asks for 40 ms pulses, hardly enough for the motor to start turning; alarms, with 300 ms, can be felt with the original driver too. `op3haptics.sys` runs every pulse for at least 80 ms.

`SYSTEM\TOUCH\BUTTONS` also has a 35 ms pulse for keys, but the shell seems to use it only for presses it handles itself. In three traces of the phone the motor never ran for a key: `op3touch.sys` reports them as ordinary HID buttons, so it asks for the pulse itself.

| | Value | Source |
|---|---|---|
| Registers | PMI8996, SPMI slave 3, `0xC000`, through `qcspmi8996.sys` | OnePlus 3 device tree, `HWN1._CRS` |
| Drive | direct, square wave, 5.26 ms period, brake 3-3-0-0 | device tree |
| Voltage | up to 2668 mV (23 steps of 116 mV), scaled by the requested strength | device tree: 2700 mV |
| Current limit | 800 mA | device tree |
| Short circuit | cleared at the next pulse, given up after 3 in a row | |

The motor also stops when the program that started it closes or crashes.

## Power

The driver owns the power policy of the device. The device is in D0 only while the motor runs and in D3 at all other times.

- **Shutdown and sleep:** the motor is switched off and the device goes to D3 before the system request ends. New pulses are refused. The driver waits at most 3 s for a pulse that is still running.
- **Bus:** a request that gets no answer within 500 ms is cancelled.
- **After D3:** one register is checked. If the block has lost its settings, they are written again.

## Build and test

Needs `clang`, `lld-link`, `llvm-dlltool`, `python3`; the test also `pip install unicorn pefile`.

```bash
bash drivers/op3haptics/build_op3haptics.sh op3haptics.sys
python3 drivers/op3haptics/test_op3haptics.py drivers/op3haptics/op3haptics.sys
```

The test runs the built driver in an ARM emulator against a model of the kernel, the bus and the motor block: pulse lengths, strengths, bus errors, a silent bus, short circuits, device power, shutdown, start, stop and removal.

## Install

1. Back up the `SYSTEM` hive. Copy `op3haptics.sys` to `Windows\System32\drivers`. Leave the original driver where it is.
2. Point the device at the new driver and put the hive back **in place** (see the hive rules in [ARCHITECTURE.md](../../docs/ARCHITECTURE.md)):

   ```bash
   python3 drivers/op3haptics/stage_op3haptics_hive.py SYSTEM SYSTEM.new
   ```

3. To go back, run it again with `--original`.
