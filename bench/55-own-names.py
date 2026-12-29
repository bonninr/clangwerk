# A file has something of its own instead of a header that it no longer includes. The other shared headers have to stay in use.
# Usage: 55-own-names.py CWK. Environment: CLANG, LEVELS, DIR (work folder), J (cases at a time)
import os, re, shutil, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor
cwk, clang = os.path.abspath(sys.argv[1]), os.environ.get('CLANG', '/root/llvm-rel/bin/clang++'); W = os.environ.get('DIR', '/root/w/t55'); os.environ['CWK_CACHE'] = ''
# What the header has, what the file has instead, and how both use it
KINDS = {'a constant': ('constexpr int n = 13;', 'constexpr int n = 14;', 'n'), 'a type': ('struct S { int a = 1; int get() const { return a; } };', 'namespace { struct S { long a = 2; int get() const { return a * 5; } }; }', 'S().get()'),
 'an enumeration': ('enum E { one = 1, two };', 'enum E { zero, one, two = 7 };', 'two'), 'a static function': ('static int f(int x) { return x; }', 'static int f(int x) { return x + 4; }', 'f(3)'),
 'an alias': ('using T = char;', 'using T = long;', '(int)sizeof(T)'), 'a template': ('template <class T> T twice(T x) { return x * 2; }', 'template <class T> static T twice(T x) { return x * 3; }', 'twice(5)'),
 'a macro': ('#define M 5', '#define M 6', 'M'), 'a function with another result': ('inline int g() { return 1; }', 'static double g() { return 2.5; }', '(int)(g() * 2)')}
def run(job):
    level, files, kind = job; old, new, use = KINDS[kind]; builds = wrong = 0; lines = []
    D = f'{W}/{abs(hash((level, files, kind))) % 10**9}'; shutil.rmtree(D, ignore_errors=True); os.makedirs(D); flags = ['-std=c++20', '-w', *level.split()]
    def write(name, text): open(f'{D}/{name}', 'w', newline='\n').write(text)
    write('choice.h', '#pragma once\n' + old + '\n'); write('last.h', '#pragma once\n#include <string>\ninline int last(int x) { return x; }\n')
    head = '#include <map>\n#include <vector>\n#include <cstdio>\n#include "choice.h"\n#include "last.h"\n'
    sources = ['a.cc'] + [f'b{i}.cc' for i in range(files - 1)]
    for i in range(files - 1): write(f'b{i}.cc', f'{head}int b{i}() {{ return {use}; }}\n')
    main = ''.join(f'int b{i}();\n' for i in range(files - 1)) + 'int main() { std::vector<int> v(3); std::map<int, int> m; printf("%d %d %d\\n", ' + use + ', last(1), (int)v.size()' + ''.join(f' + b{i}()' for i in range(files - 1)) + '); }\n'
    def out(command, app):
        r = subprocess.run(command, cwd=D, capture_output=True, text=True, stdin=subprocess.DEVNULL)
        return ('an error' if r.returncode else subprocess.run([f'{D}/{app}'], capture_output=True, text=True).stdout.strip()), r.stderr
    def build(what, shared=False):
        nonlocal builds, wrong
        a, log = out([cwk, '-v', '-objdir', 'o', '-o', 'app', '--', *flags, *sources], 'app'); b, _ = out([clang, *flags, '-o', 'ref', *sources], 'ref'); builds += 1
        layers = re.findall(r'^cwk: round: .* layers (.*)$', log, re.M); alone = shared and layers and '0:' in layers[-1]
        if a != b or b == 'an error' or alone: wrong += 1; lines.append(f'WRONG {level} {files} files, {kind}, {what}: {a}, Clang {b}, layers {layers}'); write('wrong.log', log)
    write('a.cc', head + main); build('the first build'); time.sleep(.4) # the server loads the headers now
    write('a.cc', head.replace('#include "choice.h"', new) + main); build('its own one', True); time.sleep(.2)
    write('a.cc', head.replace('#include "choice.h"', new) + main.replace('last(1)', 'last(2)')); build('an edit after it', True)
    write('a.cc', head + main); build('the header again')
    subprocess.run([cwk, '-stop', '-objdir', 'o'], cwd=D, capture_output=True)
    if not wrong: shutil.rmtree(D)
    return builds, wrong, lines
jobs = [(level, files, kind) for level in os.environ.get('LEVELS', '-O0,-O0 -g,-O3').split(',') for files in (1, 3) for kind in KINDS]
with ThreadPoolExecutor(int(os.environ.get('J', '8'))) as pool: results = list(pool.map(run, jobs))
for _, _, lines in results:
    for l in lines: print(l)
print(f'{sum(r[0] for r in results)} builds, {sum(r[1] for r in results)} wrong'); sys.exit(any(r[1] for r in results))
