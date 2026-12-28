# Builds and edits a shared library, and loads it in two programs
# Usage: 43-shared-library.py CWK. LEVELS=-O0 does some of it, DIR is the work folder.
import ctypes, os, shutil, subprocess, sys
cwk, W = os.path.abspath(sys.argv[1]), os.environ.get('DIR', '/root/w/t43')
os.environ['CWK_CACHE'] = ''; shutil.rmtree(W, ignore_errors=True); wrong = 0
def put(name, text): open(name, 'w', newline='\n').write(text)
def check(what, got, want):
    global wrong
    if got != want: wrong += 1; print(f'WRONG {what}: {got!r} instead of {want!r}')
def build(objdir, out, *args):
    r = subprocess.run([cwk, '-objdir', objdir, '-o', out, '--', *args], capture_output=True, text=True)
    if r.returncode: print(f'{objdir}: exit {r.returncode}: {(r.stdout + r.stderr)[-600:]}')
    return not r.returncode
def run(program): r = subprocess.run([program], capture_output=True, text=True); return r.stdout.strip() or f'exit {r.returncode} {r.stderr[-300:]}'
for level in os.environ.get('LEVELS', '-O0 -O1 -O2 -O3').split():
    os.makedirs(W + '/' + level); os.chdir(W + '/' + level)
    head = '#pragma once\n#include <string>\n#include <vector>\ninline int count = 40;\nstruct Shape { virtual ~Shape() = default; virtual std::string name() const { return "shape"; } };\ninline int grow(int x) { static int calls = 0; return x + ++calls * 0 + 1; }\nstd::string text(int n);\nShape *make();\nint total(const std::vector<int> &v);\n'
    put('lib.h', head)
    put('one.cpp', '#include "lib.h"\nstd::string text(int n) { std::string s; for (int k = 0; k < n; ++k) s += std::to_string(grow(k)); return s; }\n')
    put('two.cpp', '#include "lib.h"\nstruct Circle : Shape { std::string name() const override { return "circle"; } };\nShape *make() { return new Circle; }\nint total(const std::vector<int> &v) { int s = 0; for (int x : v) s += grow(x); return s; }\n')
    put('main.cpp', '#include <cstdio>\n#include <memory>\n#include "lib.h"\nint main() { std::unique_ptr<Shape> s(make()); count += 2; printf("%s %s %d %d\\n", text(4).c_str(), s->name().c_str(), total({1, 2, 3}), count); }\n')
    lib = ['o', 'libshape.so', level, '-std=c++17', '-fPIC', '-shared', 'one.cpp', 'two.cpp']
    if not build(*lib) or not build('m', 'app', level, '-std=c++17', 'main.cpp', './libshape.so'): wrong += 1; continue
    check(level, run('./app'), '1234 circle 9 42')
    text = open('two.cpp').read(); put('two.cpp', text.replace('"circle"', '"disc"').replace('s += grow(x)', 's += 2 * grow(x)')); build(*lib)
    check(level + ' after an edit', run('./app'), '1234 disc 18 42')
    put('lib.h', head.replace('* 0 + 1', '* 0 + 2')); build(*lib)
    check(level + ' after an edit of the header', run('./app'), '2345 disc 24 42')
    put('c.cpp', '#include <vector>\nstatic std::vector<int> all(5, 8);\nextern "C" int answer(int k) { return all.at(k) + 34; }\n')
    if build('c', './libc_like.so', level, '-fPIC', '-shared', 'c.cpp'): check(level + ' opened by another program', ctypes.CDLL(os.path.abspath('libc_like.so')).answer(2), 42)
    else: wrong += 1
    # An alias of a function is a function too. Constructors and destructors often are aliases.
    put('s.cpp', 'struct S { int n; S(); ~S(); };\nS::S() : n(3) {}\nS::~S() { n = 0; }\nextern "C" int f() { return 4; }\nextern "C" int g() __attribute__((alias("f")));\nint v = 7; extern int w __attribute__((alias("v")));\n')
    if build('s', './libs.so', level, '-fPIC', '-shared', 's.cpp'):
        table = subprocess.run(['readelf', '-W', '--dyn-syms', 'libs.so'], capture_output=True, text=True).stdout.split('\n')
        kinds = {f[7]: f[3] for f in map(str.split, table) if len(f) == 8 and f[6] not in ('UND', 'Ndx')}
        check(level + ' kinds of symbols', {n: kinds.get(n) for n in ('_ZN1SC1Ev', '_ZN1SD1Ev', 'f', 'g', 'v', 'w')}, dict(_ZN1SC1Ev='FUNC', _ZN1SD1Ev='FUNC', f='FUNC', g='FUNC', v='OBJECT', w='OBJECT'))
    else: wrong += 1
    for o in 'omcs': subprocess.run([cwk, '-stop', '-objdir', o], capture_output=True)
print(f'{wrong} wrong'); sys.exit(bool(wrong))
