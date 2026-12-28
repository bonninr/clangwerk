# Takes the functions that objcheck reports as different, and compares their instructions with stack slots, strings and
# direct or indirect addresses named the same way on both sides. Usage: OBJCHECK_ALL=1 objcheck A B N | objsame.py A B N
import re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from collections import defaultdict
A, B, N = sys.argv[1], sys.argv[2], int(sys.argv[3]); DUMP = '/root/llvm-rel/bin/llvm-objdump'; NM = '/root/llvm-rel/bin/llvm-nm'
shared, local, other = set(), set(), []
for l in sys.stdin:
    w = l.split()
    if l.startswith('  differs '): shared.add(w[1])
    elif l.startswith('  local differs '): local.add((int(w[2]), w[3]))
    elif re.match(r'  (gone|new|local is new) ', l): other.append(l.strip())
first = {}
def names(a):
    d, i = a; return a, subprocess.run([NM, '--defined-only', '--format=just-symbols', f'{d}/{i}.o'], capture_output=True, text=True).stdout.split()
pool = ThreadPoolExecutor(32)
have = dict(pool.map(names, [(d, i) for d in (A, B) for i in range(N)]))
for d in (A, B):
    for i in range(N):
        for n in have[d, i]:
            if n in shared: first.setdefault((d, n), i)
plain = lambda n: re.sub(r'\.\d+$', '', n)
def code(d, i, name):
    out = subprocess.run([DUMP, '-dr', '--no-show-raw-insn', '--disassemble-symbols=' + name, f'{d}/{i}.o'], capture_output=True, text=True).stdout
    slots, text, rows = {}, [], []
    for l in out.split('\n'):
        m = re.match(r'\s*([0-9a-f]+):\s+(.*)', l)
        if m and re.match(r'(data16\s+)*nop', m[2]): continue # padding after the function
        if m: rows.append((None if m[2].startswith('R_X86') else int(m[1], 16), m[2]))
    at = {a: k for k, a in enumerate(a for a, _ in rows if a is not None)}
    for a, l in rows:
        # A jump inside the function goes to an instruction. How far that is depends on the length of others.
        l = re.sub(r'^(j\w+|callq)\s+0x([0-9a-f]+) <([^>+]*)\+0x[0-9a-f]+>', lambda m: f'{m[1]} to {at[int(m[2], 16)]}' if int(m[2], 16) in at else f'{m[1]} to the end' if int(m[2], 16) > max(at) else m[0], l)
        # An address in the same section has no relocation, but a name in the comment.
        l = re.sub(r'\t-?0x[0-9a-f]+\(%rip\)(.*?)\s*# 0x[0-9a-f]+ <([^>]*)>', lambda m: f'\t[{plain(m[2])}]{m[1]}', l)
        l = re.sub(r'\s*#.*', '', l).strip()
        l = re.sub(r'-?0x[0-9a-f]+(?=\(%r[bs]p\))', lambda m: slots.setdefault(m[0], f'slot{len(slots)}'), l)
        l = re.sub(r'^movq\t\(%rip\)', 'leaq\t(%rip)', l); l = re.sub(r'R_X86_64_\w+', 'R', l); l = re.sub(r'(?<=^R\t)(_ZN\S*[a-zE])C1(?=E)', r'\1C2', l); l = re.sub(r'\.L\.str[.\d]*', 'STRING', l); l = re.sub(r'\.L(CPI|JTI)\d+_\d+', r'\1', l); l = re.sub(r'(\w)\.\d+(?=[-+]0x)', r'\1', l)
        l = re.sub(r'^(callq|j\w+)\t0x[0-9a-f]+ <([^>]*)>', lambda m: f'{m[1]} {plain(m[2])}', l)
        text.append(l)
    return '\n'.join(text)
def one(job):
    if isinstance(job, str): a, b = [code(A, first[A, job], job)], [code(B, first[B, job], job)]
    else: a, b = ([code(d, job[0], n) for n in have[d, job[0]] if plain(n) == job[1]] for d in (A, B))
    a, b = sorted(set(a)), sorted(set(b)); return job, a == b or (not isinstance(job, str) and set(b) <= set(a)), a, b
bad = [(j, a, b) for j, ok, a, b in pool.map(one, sorted(shared) + sorted(local)) if not ok]
print(f'  {len(shared)} shared and {len(local)} local ones compared by instruction: {len(bad)} still differ, {len(other)} missing or new')
for j, a, b in bad[:3]:
    print('  ', j); x, y = '\n'.join(a).split('\n'), '\n'.join(b).split('\n')
    for k in range(min(len(x), len(y))):
        if x[k] != y[k]: print('     ', repr(x[k]), '|', repr(y[k])); break
for l in other[:5]: print('  ', l[:200])
