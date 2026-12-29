# Edits of a header at every moment after the answer, while the server still reads what the last build used.
# The header is large, so that reading it takes a while, and an edit keeps its size.
# Usage: 52-edit-while-reading.py CWK. DIR is the work folder, J the number of programs at a time, STEPS and STEP (ms) the moments.
import os, shutil, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor
cwk, W = os.path.abspath(sys.argv[1]), os.environ.get('DIR', '/root/w/t52'); os.environ['CWK_CACHE'] = ''
steps, step, J = int(os.environ.get('STEPS', '80')), float(os.environ.get('STEP', '1')), int(os.environ.get('J', '4'))
TEXT = b'#pragma once\n' + b'// A line of a long header that has no code\n' * int(os.environ.get('LINES', '1000000')) # 43 MB
def run(k):
    D = f'{W}/{k}'; shutil.rmtree(D, ignore_errors=True); os.makedirs(D); wrong = []; n = 0
    def write(value): # a new size
        with open(f'{D}/large.h', 'wb') as f: f.write(TEXT + b'inline int value() { return %d; }\n' % value)
    def edit(value): # the same size, only the number is written
        with open(f'{D}/large.h', 'r+b') as f: f.seek(len(TEXT) + 28), f.write(b'%d' % value)
    def build(what, value):
        nonlocal n
        n += 1; r = subprocess.run([cwk, '-j', '2', '-objdir', 'o', '-o', 'app', '--', '-O0', 'a.cc', 'b.cc'], cwd=D, capture_output=True, text=True, stdin=subprocess.DEVNULL)
        if value is None: return # the edit has to come soon
        out = f'exit {r.returncode}' if r.returncode else subprocess.run([f'{D}/app'], capture_output=True, text=True).stdout.strip()
        if out != f'{value} {value}': wrong.append(f'WRONG {what}: {out}, not {value} {value}')
    open(f'{D}/a.cc', 'w').write('#include "large.h"\n#include <cstdio>\nint b();\nint main() { printf("%d %d\\n", value(), b()); }\n'); open(f'{D}/b.cc', 'w').write('#include "large.h"\nint b() { return value(); }\n')
    for i in range(k, steps, J):
        digits = 1 if i // J % 2 else 10
        write(2 * digits); build('a new size', None); time.sleep(i * step / 1000)
        edit(3 * digits); build(f'an edit {i * step:g} ms after the answer', 3 * digits)
    subprocess.run([cwk, '-stop', '-objdir', 'o'], cwd=D, capture_output=True)
    if not wrong: shutil.rmtree(D)
    return n, wrong
with ThreadPoolExecutor(J) as pool: results = list(pool.map(run, range(J)))
for _, wrong in results:
    for l in wrong: print(l)
print(f'{sum(n for n, _ in results)} builds, {sum(len(w) for _, w in results)} wrong'); sys.exit(any(w for _, w in results))
