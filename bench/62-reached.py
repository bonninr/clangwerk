# Edits that switch functions on and off that main could not reach. After each one, the output has to be that of Clang
# Usage: 62-reached.py CWK [LEVEL] [EDITS]. SEED repeats an order, DIR is the work folder, CLANG the compiler to compare with.
import os, random, shutil, subprocess, sys, time
cwk, level, count = os.path.abspath(sys.argv[1]), sys.argv[2] if len(sys.argv) > 2 else '-O3', int(sys.argv[3]) if len(sys.argv) > 3 else 40
W, clang = os.environ.get('DIR', '/tmp/t62'), os.environ.get('CLANG', 'clang++'); rnd = random.Random(int(os.environ.get('SEED', 1)))
os.environ['CWK_CACHE'] = ''; shutil.rmtree(W, ignore_errors=True); os.makedirs(W); os.chdir(W); FILES, EACH = 12, 6
def put(name, text): open(name, 'w', newline='\n').write(text)
# Each function calls some with a higher number, of any file. Some do so through a table, a virtual function, a template or a local function.
ALL = [(f, k) for f in range(FILES) for k in range(EACH)]; calls = {x: rnd.sample(ALL[n + 1:], min(2, len(ALL) - n - 1)) for n, x in enumerate(ALL)}; value = {x: rnd.randrange(100) for x in ALL}
put('all.h', '#pragma once\n#include <iostream>\n#include <vector>\n' + ''.join(f'int f{f}_{k}(int);\n' for f, k in ALL) + 'struct Base { virtual ~Base() {} virtual int get(int) = 0; };\ntemplate <class T> T twice(T x) { return x + x; }\ninline int shared(int x) { static int n = 0; return x + ++n % 3; }\n')
def source(f):
    t = '#include "all.h"\n'
    for k in range(EACH):
        c = calls[f, k]; n = [f'f{a}_{b}' for a, b in c]; e = ' + '.join(['x * 3 % 1009', str(value[f, k]), *(f'{m}(x % 7)' for m in n)]); kind = (f + k) % 6
        if kind == 1 and n: t += f'static int (*const table{k}[])(int) = {{{", ".join(n)}}};\n'; e = f'x + {value[f, k]} + table{k}[x % {len(n)}](x % 5)'
        if kind == 2: t += f'namespace {{ struct D{k} : Base {{ int get(int x) override {{ return {e}; }} }}; }}\n'; e = f'D{k}().get(x)'
        if kind == 3: t += f'static __attribute__((noinline)) int local{k}(int x) {{ return {e}; }}\n'; e = f'local{k}(x) + twice(x)'
        if kind == 4: e += ' + shared(x)'
        if kind == 5: t += f'static std::vector<int> v{k} = {{1, 2, {value[f, k]}}};\n'; e += f' + v{k}[x % 3]'
        t += f'int f{f}_{k}(int x) {{ return ({e}) % 100003; }}\n'
    return t
def main(used): put('main.cc', '#include "all.h"\nint main() { int s = 0; ' + ' '.join(f'std::cout << f{f}_{k}({n + 1}) << " ";' for n, (f, k) in enumerate(used)) + ' std::cout << "\\n"; }\n')
names = [f'f{f}.cc' for f in range(FILES)] + ['main.cc']; flags = ['-std=c++17', level, '-w']
for f in range(FILES): put(f'f{f}.cc', source(f))
used = [ALL[-1]]; main(used); wrong = 0; times = []
def check(what):
    global wrong
    t = time.time(); r = subprocess.run([cwk, '-v', '-objdir', 'o', '-o', 'app', '--', *flags, *names], capture_output=True, text=True); times.append(time.time() - t)
    subprocess.run('for f in *.cc; do echo $f; done | xargs -P 8 -I{} ' + f'{clang} {" ".join(flags)} -c {{}} -o ref-{{}}.o && {clang} -o ref ref-*.o', shell=True, check=True)
    a, b = (subprocess.run(['./' + p], capture_output=True, text=True) for p in ('app', 'ref'))
    if r.returncode or (a.returncode, a.stdout) != (b.returncode, b.stdout): wrong += 1; print('WRONG:', what, r.returncode, a.stdout[:80], '|', b.stdout[:80], r.stderr[-600:], flush=True)
    return r.stderr
log = check('the first build')
if 'left out' not in log and not any('left out' in open('o/' + x, errors='replace').read() for x in os.listdir('o') if x.endswith('.log')): print('nothing was left out')
for n in range(count):
    kind = rnd.choice(['main', 'main', 'call', 'value', 'both', 'header'])
    if kind in ('main', 'both'): used = rnd.sample(ALL, rnd.choice([1, 1, 2, 5])); main(used)
    if kind in ('call', 'both'): x = rnd.choice(ALL[:-3]); calls[x] = rnd.sample(ALL[ALL.index(x) + 1:], 2); put(f'f{x[0]}.cc', source(x[0]))
    if kind == 'value': x = rnd.choice(ALL); value[x] = rnd.randrange(100); put(f'f{x[0]}.cc', source(x[0]))
    if kind == 'header': t = open('all.h').read(); put('all.h', t.replace('return x + x;', 'return x + x + 1;') if 'x + x;' in t else t.replace('return x + x + 1;', 'return x + x;'))
    check(f'edit {n}: {kind}')
    pause = rnd.choice([0, 0, .1, .4, 1.5])
    if rnd.random() < .15: subprocess.run([cwk, '-stop', '-objdir', 'o'], capture_output=True)
    elif rnd.random() < .1: subprocess.run([cwk, '-stop', '-objdir', 'o'], capture_output=True); shutil.rmtree('o')
    time.sleep(pause)
subprocess.run([cwk, '-stop', '-objdir', 'o'], capture_output=True); times.sort()
# After a full build, the server compiles the complete files, in a folder of their own. The next build comes when it has just
# compiled an edited file and not yet the others: the program has to have the edit
os.makedirs('m'); os.chdir('m'); N, turns = 24, int(os.environ.get('TURNS', 10)); hit = old = 0; sources = [f'm{i}.cc' for i in range(N)] + ['main.cc']
def one(i, n): put(f'm{i}.cc', f'#include <string>\n#include <vector>\n#include <map>\nstatic const int value = {n};\nint m{i}() {{ return value * {i + 1}; }}\n')
put('main.cc', '#include <cstdio>\n' + ''.join(f'int m{i}();\n' for i in range(N)) + 'int spare() { return 1; }\nint main() { printf("%d\\n", ' + ' + '.join(f'm{i}()' for i in range(N)) + '); }\n')
def again(): return subprocess.run([cwk, '-j', '3', '-objdir', 'o', '-o', 'app', '--', *flags, *sources], capture_output=True, text=True, timeout=60)
for turn in range(turns):
    shutil.rmtree('o', ignore_errors=True); v = [turn + 1] * N
    for i in range(N): one(i, v[i])
    again(); k = turn * 7 % N; time_of = lambda: os.stat(f'o/{k}.o').st_mtime_ns; before = time_of(); v[k] += 1; one(k, v[k]); end = time.time() + 5
    while time.time() < end:
        if os.path.exists(f'o/whole/{k}.text'): hit += 1; break
        if time_of() != before: break
        time.sleep(.0005)
    time.sleep(.002); r = again(); got = subprocess.run(['./app'], capture_output=True, text=True).stdout.strip(); want = str(sum(x * (i + 1) for i, x in enumerate(v)))
    if r.returncode or got != want: old += 1; print(f'WRONG: turn {turn}: {got}, expected {want}', flush=True)
    subprocess.run([cwk, '-stop', '-objdir', 'o'], capture_output=True)
print(f'{count} edits, {wrong} wrong, median {times[len(times) // 2]:.2f} s, and {turns} edits while the complete files compile, {hit} at the right moment, {old} wrong'); sys.exit(wrong + old > 0)
