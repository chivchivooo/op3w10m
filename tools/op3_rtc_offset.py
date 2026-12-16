"""Calculate a build-time RTCInfo offset for a connected OnePlus 3 in recovery."""
import argparse
import datetime as dt
import json
import os
import subprocess
import time

def read_adb(serial, *args):
    cmd = ['adb'] + (['-s', serial] if serial else []) + list(args)
    return subprocess.check_output(cmd, text=True, timeout=6).strip()

def measure(serial):
    if read_adb(serial, 'get-state') != 'recovery':
        raise RuntimeError('Expected OP3 recovery')
    start = time.time()
    ticks = int(read_adb(serial, 'shell', 'cat /sys/class/rtc/rtc0/since_epoch'))
    end = time.time()
    if not 0 < ticks < 0xffffffff or not 0 <= end - start < 1:
        raise RuntimeError('Invalid or slow PMIC read')
    return (start + end) / 2, ticks

if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--serial', '-s', default=os.environ.get('OP3_SERIAL', ''), help='ADB device serial (or set OP3_SERIAL)')
    args = ap.parse_args()
    epoch = dt.datetime(1980, 1, 6, tzinfo=dt.timezone.utc).timestamp()
    t0, first = measure(args.serial)
    time.sleep(1.2)
    t1, last = measure(args.serial)
    if last <= first or abs((t1 - t0) - (last - first)) > 1:
        raise RuntimeError('RTC is not advancing at the expected rate')
    offset = int(t1 - epoch) - last
    if not 0 < offset <= 0xffffffff:
        raise RuntimeError('No valid positive RTCInfo offset')
    print(json.dumps(dict(host_utc=dt.datetime.fromtimestamp(t1, dt.timezone.utc).isoformat(),
                          pmic=last, offset=offset)))
