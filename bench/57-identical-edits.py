# Random edits with cwk -identical: after each one, the object and the messages have to be those of Clang.
# Usage: 57-identical-edits.py CWK SEED. Environment: CLANG (the one of this cwk), PROJECT (a folder), FLAGS (a file with options), SOURCES (a file with names),
#   LEVELS, CASES (files), EDITS (for each), J (cases at a time), DIR (work folder)
import os, random, re, shutil, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor
cwk, seed = os.path.abspath(sys.argv[1]), int(sys.argv[2]); E = os.environ.get; clang = E('CLANG', '/root/llvm-rel/bin/clang++'); W = E('DIR', '/root/w/t57')
P = E('PROJECT', '/root/src/rocksdb'); flags = open(E('FLAGS', '/root/w/fl.txt')).read().split(); sources = [s for s in open(E('SOURCES', '/root/w/src.txt')).read().split() if s.startswith(P + '/')]
levels = E('LEVELS', '-O0,-O0 -g,-O2,-O2 -g,-O3').split(','); cases, edits, J = int(E('CASES', 24)), int(E('EDITS', 8)), int(E('J', 24)); shutil.rmtree(W, ignore_errors=True); os.makedirs(W)
FUNCTION = re.compile(r'^[A-Za-z][^\n;#=]*\)(?: const)?(?: noexcept)?(?: override)? \{\n', re.M)
def run(number):
    pick = random.Random(seed * 1000 + number); source = pick.choice(sources); level = levels[number % len(levels)]; D = f'{W}/{number}'; shutil.copytree(P, D, symlinks=True, ignore=shutil.ignore_patterns('.git', 'java', 'docs')) # no links: they would change the time of the headers for all cases
    S = D + source[len(P):]; own = [f.replace(P, D) for f in flags] + [*level.split()] + (['-w'] if number % 3 else ['-Wall']); lines, wrong, waited, times = [], 0, 0, []; os.chdir(W)
    def write(path, text): open(path + '.new', 'w', newline='\n').write(text); os.replace(path + '.new', path)
    def compare(what):
        nonlocal wrong, waited
        O = f'{D}/cwk.o'; t = time.time()
        a = subprocess.run([cwk, '-v', '-identical', '-objdir', O, '-o', f'{D}/app.so', '--', *own, '-fPIC', '-shared', S], capture_output=True, text=True, stdin=subprocess.DEVNULL); t1 = time.time() - t; t = time.time()
        b = subprocess.run([clang, *own, '-fPIC', '-c', S, '-o', f'{D}/plain.o'], capture_output=True, text=True, stdin=subprocess.DEVNULL); t2 = time.time() - t; times.append((t1, t2)); waited += ' 1 by a' in a.stderr
        objects = [n for n in (os.listdir(O + '/identical') if os.path.isdir(O + '/identical') else []) if n.endswith('.o')]; mine = '\n'.join(l for l in a.stderr.split('\n') if not l.startswith('cwk: ')).strip()
        same = bool(a.returncode) == bool(b.returncode) and mine == b.stderr.strip() and (b.returncode or (len(objects) == 1 and open(f'{O}/identical/{objects[0]}', 'rb').read() == open(f'{D}/plain.o', 'rb').read()))
        if not same: wrong += 1; lines.append(f'WRONG {number} {level} {source[len(P) + 1:]}, {what}: exit {a.returncode}, Clang {b.returncode}, {len(objects)} objects, messages {"the same" if mine == b.stderr.strip() else "differ: " + mine[:300] + " / " + b.stderr[:300]}'); shutil.copy(S, f'{D}/wrong{wrong}.cc')
    compare('first')
    for n in range(edits):
        text = open(S).read(); includes = [m.end() for m in re.finditer(r'^#include.*\n', text[:FUNCTION.search(text).start() if FUNCTION.search(text) else len(text)], re.M)]; places = [m.end() for m in FUNCTION.finditer(text)]; ends = [m.end() for m in re.finditer(r'\n', text)]
        after = [e for e in ends if not includes or e > includes[-1]] or ends; kind = pick.choice(['body', 'body', 'body', 'again', 'comment', 'blank', 'long', 'tail', 'top', 'first line', 'include', 'error', 'delete', 'header']); header = None; back = None
        if kind == 'body' and places: at = pick.choice(places); new = text[:at] + f'  volatile int cwk_e{n} = {n * 37}; (void)cwk_e{n};\n' + text[at:]
        elif kind == 'again' and 'cwk_e' in text: new = re.sub(r'(cwk_e\d+ = )\d+', rf'\g<1>{pick.randrange(10 ** pick.randrange(1, 9))}', text, count=1)
        elif kind == 'comment': at = pick.choice(after); new = text[:at] + '// ' + 'x' * pick.randrange(60) + '\n' + text[at:]
        elif kind == 'blank': at = pick.choice(after); new = text[:at] + '\n' * pick.randrange(1, 4) + text[at:]
        elif kind == 'long': new = text + ''.join(f'// {k} long\n' for k in range(20000)) if n % 2 else text + f'static const char cwk_l{n}[] = "{"ab" * 40000}"; const char *cwk_p{n}() {{ return cwk_l{n}; }}\n'
        elif kind == 'tail': new = text + f'namespace {{ struct T{n} {{ T{n}(); int a; }}; T{n}::T{n}() : a({n}) {{}} T{n} cwk_t{n}; }}\nint cwk_f{n}() {{ return cwk_t{n}.a; }}'
        elif kind == 'top' and includes: new = text[:includes[-1]] + f'static inline int cwk_i{n}(int x) {{ return x * {n}; }}\nint cwk_j{n}(int x) {{ return cwk_i{n}(x) + __LINE__; }}\n' + text[includes[-1]:]
        elif kind == 'first line': new = f'// {n}\n' + text
        elif kind == 'include' and includes: new = text[:includes[-1]] + pick.choice(['#include <deque>\n', '#include <regex>\n', '#include <vector>\n']) + text[includes[-1]:]
        elif kind == 'error': at = pick.choice(after); back = text; new = text[:at] + f'int cwk_x{n} = ;\n' + text[at:]
        elif kind == 'delete' and 'cwk_e' in text: new = re.sub(r'.*cwk_e\d+ = .*\n', '', text, count=1)
        elif kind == 'header': header = f'{D}/include/rocksdb/status.h'; old = open(header).read(); write(header, old.replace('#pragma once', f'#pragma once\nstruct CwkHeader{n} {{ int a[{n + 1}]; }};', 1)); new = text
        else: kind = 'touch'; new = text; os.utime(S)
        if new != text: write(S, new)
        compare(kind)
        if back is not None: write(S, back); compare('without the error')
    if not wrong: shutil.rmtree(D)
    return wrong, len(times), lines, times, waited
with ThreadPoolExecutor(J) as pool: results = list(pool.map(run, range(cases)))
for r in results:
    for l in r[2]: print(l)
times = [t for r in results for t in r[3][1:]]; mid = lambda v: sorted(v)[len(v) // 2]
print(f'median {mid([a for a, b in times]):.2f} s, Clang {mid([b for a, b in times]):.2f} s; {sum(r[4] for r in results)} of {sum(r[1] for r in results)} builds by a compiler that waited, {sum(r[0] for r in results)} wrong'); sys.exit(any(r[0] for r in results))
