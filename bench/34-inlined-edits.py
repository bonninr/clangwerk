# Edits that have to reach callers which have the edited function inside their own code
# Usage: 34-inlined-edits.py CWK. Tests -O0 and -O3, with a server and with -once. LEVELS=-O0 and MODES=-once do some of it, DIR is the work folder.
import os, shutil, subprocess, sys, tempfile, time
from concurrent.futures import ThreadPoolExecutor
os.environ['CWK_CACHE'] = ''
cwk, W = sys.argv[1], os.environ.get('DIR', '/root/w/t34')
shutil.rmtree(W, ignore_errors=True); os.makedirs(W)
START = {
 'low.h': '#pragma once\n#include <string>\n#include <vector>\ninline int low(int x) { return x + 1; }\nstruct Low { int a = 1; int get() const { return a; } ~Low() { extern int gone; gone += 1; } };\ntemplate <class T> T twice(T x) { return x + x; }\n'
   'inline std::string word = std::string("w") + std::to_string(low(1));\ntemplate <class T> struct Count { static std::vector<int> all; };\ntemplate <class T> std::vector<int> Count<T>::all = {1, 2, int(sizeof(T))};\n'
   'struct Base { virtual ~Base() { extern int gone; gone += 1000; } virtual int v() { return 1; } };\ntemplate <int N> struct Derived : Base { std::string s = "d"; ~Derived() { extern int gone; gone += N; } int v() override { return N + int(s.size()); } };\n',
 'mid.h': '#pragma once\n#include "low.h"\ninline int mid(int x) { return low(x) * 2; }\nstruct Mid { Low low; int sum() const { return low.get() + 10; } };\ninline bool before(int a, int b) { return a < b; }\n',
 'a.cc': '#include "mid.h"\n#include <algorithm>\nint a(int x) { return mid(x); }\nint sum() { Mid m; return m.sum(); }\nstatic std::string mine = "a" + word; static int early = int(mine.size());\nint va() { Base *b = new Derived<100>; int r = b->v() + early + Count<int>::all[2]; delete b; return r; }\nint first(std::vector<int> v) { std::sort(v.begin(), v.end(), before); return v[0]; }\n',
 'b.cc': '#include "mid.h"\nint b(int x) { return low(x) + mid(x); }\nint t(int x) { return twice(x); }\nstatic std::string mine = "bb" + word; static int early = int(mine.size());\nint vb() { Base *b = new Derived<100>; int r = b->v() + early + Count<long>::all[2]; delete b; Derived<200> d; return r + d.v(); }\n',
 'main.cc': '#include <cstdio>\n#include "low.h"\nint a(int); int b(int); int sum(); int t(int); int first(std::vector<int>); int va(); int vb();\nint gone = 0;\nint main() { int s = sum(), x = va(), y = vb(); printf("%d %d %d %d %d %d %d %d %d %s\\n", a(1), b(1), s, t(3), first({3, 1, 2}), gone, low(5), x, y, word.c_str()); }\n',
}
EDITS = [ # name, file, old text, new text
 ('an inline function', 'low.h', 'return x + 1;', 'return x + 5;'),
 ('a function between', 'mid.h', 'low(x) * 2', 'low(x) * 3'),
 ('a method', 'low.h', 'return a; }', 'return a + 100; }'),
 ('a destructor', 'low.h', 'gone += 1;', 'gone += 7;'),
 ('a default value', 'low.h', 'int a = 1;', 'int a = 9;'),
 ('a template', 'low.h', 'return x + x;', 'return x + x + x;'),
 ('a comparison for the library', 'mid.h', 'return a < b;', 'return a > b;'),
 ('a new member', 'low.h', 'int a = 1;', 'long b = 4; int a = 2;'),
 ('a virtual function', 'low.h', 'return N + int(s.size());', 'return N * 2 + int(s.size());'),
 ('a virtual destructor', 'low.h', 'gone += N;', 'gone += N * 3;'),
 ('an inline variable', 'low.h', 'std::string("w")', 'std::string("new")'),
 ('a static member', 'low.h', '{1, 2, int(sizeof(T))}', '{1, 2, 7 + int(sizeof(T))}'),
 ('a comment', 'low.h', '#pragma once', '#pragma once // text'),
 ('a source file', 'b.cc', 'low(x) + mid(x)', 'low(x) - mid(x)'),
]
NAMES = ['a.cc', 'b.cc', 'main.cc']
def write(at, changes={}):
    for name, text in {**START, **changes}.items():
        path = f'{at}/{name}'
        if not os.path.exists(path) or open(path).read() != text: open(path, 'w', newline='\n').write(text)
def output(program): return subprocess.run([program], capture_output=True, text=True).stdout
def reference(changes):
    at = tempfile.mkdtemp(dir=W); write(at, changes)
    subprocess.run(['/root/llvm-rel/bin/clang++', '-std=c++17', '-w', *NAMES, '-o', 'ref'], check=True, cwd=at)
    return output(at + '/ref')
def changed(edit):
    name, file, old, new = edit
    assert START[file].count(old) == 1, name
    return {file: START[file].replace(old, new)}
def case(level, mode, pause, part): # `part`: from how many instructions a file is split at -O3; with no pause, the server has not checked anything yet
    at, wrong, env = f'{W}/{level}{mode}{pause}-{part}', [], {**os.environ, **({'CWK_PART': part} if part else {})}
    os.mkdir(at); write(at)
    def build(): return subprocess.run([cwk, mode, '-j', '8', '-objdir', 'o', '-o', 'app', '--', level, '-std=c++17', '-w', *NAMES], capture_output=True, text=True, cwd=at, env=env)
    r = build(); assert not r.returncode, r.stderr
    n = 0
    for edit in EDITS:
        for what, changes, right in (edit[0], changed(edit), want[edit[0]]), (edit[0] + ', undone', {}, plain):
            time.sleep(pause); write(at, changes); r = build(); got = output(at + '/app'); n += 1; open(f'{at}/log.{n}', 'w').write(r.stderr)
            if r.returncode or got != right: wrong.append(f'WRONG {level} {mode} pause {pause} part {part}: {what}: exit {r.returncode}, {got.strip()} | {right.strip()} {r.stderr[-300:] if r.returncode else ""}, see {at}/log.{n}')
    subprocess.run([cwk, '-stop', '-objdir', 'o'], cwd=at)
    print(f'{level} {mode} pause {pause} part {part}: {len(wrong)} wrong', flush=True)
    return wrong
with ThreadPoolExecutor(16) as pool:
    plain = reference({}); want = dict(zip((e[0] for e in EDITS), pool.map(lambda e: reference(changed(e)), EDITS)))
    for name in want: assert (want[name] != plain) == (name != 'a comment'), name
    cases = [(level, mode, pause, part) for level, part in (('-O0', ''), ('-O3', ''), ('-O3', '40')) for mode, pause in (('-v', 0), ('-v', 1.2), ('-once', 0)) if level in os.environ.get('LEVELS', '-O0 -O3').split() and mode in os.environ.get('MODES', '-v -once').split()]
    wrong = [w for some in pool.map(lambda c: case(*c), cases) for w in some]
print('\n'.join(wrong + [f'{len(wrong)} wrong of {len(cases) * len(EDITS) * 2}']))
sys.exit(bool(wrong))
