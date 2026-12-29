# Edits of a header right after it was added, right after a server started, and right after an error: each build has to have the new code
# Usage: 51-new-headers.py CWK. LEVELS selects some, DIR is the work folder, ALL=1 shows every build
import os, re, shutil, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor
cwk, W = os.path.abspath(sys.argv[1]), os.environ.get('DIR', '/root/w/t51'); os.environ['CWK_CACHE'] = ''
def run(level, pause, headers):
    D = f'{W}/{level.replace(" ", "")}-{pause}-{headers}'; shutil.rmtree(D, ignore_errors=True); os.makedirs(D); lines = []
    # `v` has what each function returns now, so the test knows the answer
    v = {'used': 1, 'method': 2, 'pattern': 3, 'fresh': 10, 'get': 100, 'c_function': 1000}; new = broken = False; users = range(1, 3)
    def write():
        files = {'h.h': '#pragma once\n' + ''.join(f'#include "more{k}.h"\n' for k in range(headers)) + f'inline int used() {{ return {v["used"]}; }}\nstruct Old {{ int method() const {{ return {v["method"]}; }} }};\n'
          f'template <class T> T pattern(T x) {{ return x * {v["pattern"]}; }}\ninline int broken() {{ return {"missing" if broken else 0}; }}\n',
         'new.h': f'#pragma once\ninline int fresh() {{ return {v["fresh"]}; }}\nstruct New {{ int get() const {{ return {v["get"]}; }} }};\nextern "C" inline int c_function() {{ return {v["c_function"]}; }}\n',
         **{f'more{k}.h': f'#pragma once\ninline int more{k}() {{ return {k}; }}\n' for k in range(headers)},
         **{f'f{i}.cc': '#include "h.h"\n' + ('#include "new.h"\n' if new and i in users else '') + f'int f{i}() {{ return used() + Old().method() + pattern(1) + broken()' + (' + fresh() + New().get() + c_function()' if new and i in users else '') + '; }\n' for i in range(1, 5)},
         'main.cc': '#include <cstdio>\nint f1(); int f2(); int f3(); int f4();\nint main() { printf("%d\\n", f1() + f2() + f3() + f4()); }\n'}
        for name, text in files.items():
            if not os.path.exists(f'{D}/{name}') or open(f'{D}/{name}').read() != text: open(f'{D}/{name}', 'w', newline='\n').write(text)
    def build(what):
        write(); r = subprocess.run([cwk, '-v', '-j', '4', '-objdir', 'o', '-o', 'app', '--', *level.split(), '-std=c++17', '-w', *[f'f{i}.cc' for i in range(1, 5)], 'main.cc'], cwd=D, capture_output=True, text=True, stdin=subprocess.DEVNULL)
        got = 'an error' if r.returncode else subprocess.run([f'{D}/app'], capture_output=True, text=True).stdout.strip()
        want = 'an error' if broken else str(4 * (v['used'] + v['method'] + v['pattern']) + (2 * (v['fresh'] + v['get'] + v['c_function']) if new else 0))
        n = re.findall(r'(\d+) of \d+ files compiled', r.stderr); lines.append(f'{"right" if got == want else "WRONG"} {level}, pause {pause}, {headers} more headers: {what}: {got}, expected {want}, {n[-1] if n else 0} files')
        if got != want: open(f'{D}/wrong-{len(lines)}.log', 'w').write(r.stderr + r.stdout)
        time.sleep(pause)
    def stop(): subprocess.run([cwk, '-stop', '-objdir', 'o'], cwd=D, capture_output=True)
    build('the first build'); new = True; build('a new header')
    for name in 'fresh', 'get', 'c_function': v[name] += 5; build(f'an edit of {name} in it')
    for name in 'used', 'method', 'pattern', 'fresh', 'get', 'c_function': # the first edit that a server sees
        stop(); v[name] += 1; build(f'{name} without a server'); stop(); v['used'] += 1; build('the same again'); v[name] += 1; build(f'{name} after that')
    broken = True; build('an error'); stop(); build('the error without a server'); broken = False; build('corrected'); v['used'] += 1; build('an edit after it'); v['get'] += 1; build('one of the new header')
    stop()
    wrong = sum(l.startswith('WRONG') for l in lines)
    if not wrong: shutil.rmtree(D)
    return lines, wrong
jobs = [(l, p, h) for l in os.environ.get('LEVELS', '-O0,-O0 -g,-O3').split(',') for p in (0, .3) for h in (0, 3)]
with ThreadPoolExecutor(int(os.environ.get('J', '6'))) as pool: results = list(pool.map(lambda x: run(*x), jobs))
for lines, _ in results:
    for l in lines if os.environ.get('ALL') else [l for l in lines if l.startswith('WRONG')]: print(l)
print(f'{sum(len(l) for l, _ in results)} builds, {sum(w for _, w in results)} wrong'); sys.exit(any(w for _, w in results))
