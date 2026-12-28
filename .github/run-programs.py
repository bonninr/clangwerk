# Runs the programs of windows-programs.sh and compares what they print and return
# Usage: run-programs.py DIR
import os, subprocess, sys
bad = right = 0; lines = []
def run(folder, name):
    read = lambda n: open(os.path.join(folder, n), 'rb').read() if os.path.exists(os.path.join(folder, n)) else b''
    try: r = subprocess.run([os.path.join(folder, name), *read('arguments').decode().split()], input=read('input'), capture_output=True, timeout=120)
    except (OSError, subprocess.TimeoutExpired) as e: return None, str(e).encode(), b''
    return r.returncode, r.stdout.replace(b'\r\n', b'\n'), r.stderr.replace(b'\r\n', b'\n')
for name in sorted(os.listdir(sys.argv[1])):
    folder = os.path.abspath(os.path.join(sys.argv[1], name)); programs = sorted(f for f in os.listdir(folder) if f.endswith('.exe') and f != 'ref.exe')
    want = run(folder, 'ref.exe') if os.path.exists(os.path.join(folder, 'ref.exe')) else (None, b'no ref.exe', b'')
    if expected := os.path.exists(os.path.join(folder, 'expected')) and open(os.path.join(folder, 'expected'), 'rb').read():
        print(f'{name}: the normal Clang is {"right" if want[1] == expected else "wrong"}'); want = (0, expected, b'')
    if want[0] is None or not want[1]: bad += 1; print(f'WRONG {name}: the program to compare with gives {want}'); continue
    if not programs: bad += 1; print(f'WRONG {name}: no program of cwk'); continue
    for p in programs:
        got = run(folder, p)
        if got == want: right += 1; print(f'right {name}/{p}: exit {got[0]}, {len(got[1])} bytes'); continue
        bad += 1; print(f'WRONG {name}/{p}: exit {got[0]} instead of {want[0]}')
        a, b = (got[1] + got[2]).decode(errors='replace').splitlines(), (want[1] + want[2]).decode(errors='replace').splitlines()
        for i in range(max(len(a), len(b))):
            x, y = a[i] if i < len(a) else '(nothing)', b[i] if i < len(b) else '(nothing)'
            if x != y: print(f'  {x[:150]}  |  {y[:150]}')
        if a == b: print(f'  {got[1:]}'[:400], f'  {want[1:]}'[:400], sep='\n')
print(result := f'{right} right, {bad} wrong')
if os.environ.get('GITHUB_STEP_SUMMARY'): open(os.environ['GITHUB_STEP_SUMMARY'], 'a').write(f'Programs of cwk against those of a normal Clang on Windows: {result}\n')
sys.exit(bad > 0 or not right)
