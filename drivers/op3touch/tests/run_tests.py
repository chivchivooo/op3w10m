#!/usr/bin/env python3
"""Every check of a built op3touch.sys, in an ARM emulator on the PC. Takes a minute or two.
Needs: pip install unicorn capstone pefile. Usage: python3 run_tests.py [op3touch.sys]   (its .map and .layout beside it)"""
import os, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
SYS = Path(sys.argv[1] if len(sys.argv) > 1 else HERE.parent / 'op3touch.sys').resolve()
JOBS = [['test_profile.py'], ['test_key_pulse.py'], ['test_home.py'], ['test_lifetime.py'], ['test_cancel_race.py'], ['test_teardown.py']]
JOBS += [['test_ufs_sleep.py', str(i)] for i in range(8)]      # one race each


def run(job):
    p = subprocess.run([sys.executable, '-B', *job], cwd=HERE, capture_output=True, text=True, encoding='utf-8', timeout=600,
                       env={**os.environ, 'OP3TOUCH_SYS': str(SYS), 'PYTHONIOENCODING': 'utf-8'})
    out = p.stdout + p.stderr
    return ' '.join(job), p.returncode == 0 and 'FAIL' not in out, out


for f in (SYS, SYS.with_suffix('.map'), SYS.with_suffix('.layout')):
    if not f.exists():
        sys.exit('missing %s: run build_op3touch.sh first' % f)
with ThreadPoolExecutor(max(2, (os.cpu_count() or 4) - 2)) as pool:
    results = list(pool.map(run, JOBS))
for name, ok, out in results:
    print('ok  ' if ok else 'FAIL', name)
    if not ok:
        print(out[-2000:])
bad = sum(not ok for _, ok, _ in results)
print('%d of %d passed' % (len(results) - bad, len(results)))
sys.exit(bool(bad))
