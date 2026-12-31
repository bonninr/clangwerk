# 47-shared-once.py CWK: headers that a file can share, although they look different at first
# Each program is built with Clang and with Clangwerk, from nothing and after an edit of each file. All have to print the
# same, and no file may compile twice. JOBS has the job counts: with fewer than files, these start while headers still load.
import glob, os, re, shutil, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
cwk = sys.argv[1] if len(sys.argv) > 1 else 'cwk'; clang = os.environ.get('CLANG', 'clang++'); top = os.environ.get('DIR') or tempfile.mkdtemp(); levels = os.environ.get('LEVELS', '-O0 -O3').split()
os.environ.update(CWK_CACHE='', CWK_PASS_TIMES='1', CWK_KEEP_ALL='1') # the objects need all functions, and each compiler leaves a file with its times
USERS = '\n'.join('extern int f%d();' % i for i in range(8)) + '\nint main() { int r = 0; ' + ' '.join('r = r * 7 + f%d();' % i for i in range(8)) + ' printf("%d\\n", r); }\n'
CASES = {
    # A member template has its body in one file only, and others use the copy there
    'template in another file': {
        'a.h': '#pragma once\n#include <cstdio>\nstruct Stack { int n = 3; template <int k> int protect(int x = 1); template <int k> void install(); };\n',
        'big.cc': '#include "a.h"\n#include <string>\n#include <map>\ntemplate <int k> int Stack::protect(int x) { std::map<std::string, int> m; m["a"] = x * k + n; return m["a"]; }\ntemplate <int k> void Stack::install() { n += protect<k>(5); }\nvoid setup(Stack &s) { s.install<0>(); s.install<1>(); }\n',
        **{f'f{i}.cc': f'#include "a.h"\nvoid setup(Stack &);\nint f{i}() {{ Stack s; setup(s); return s.protect<{i % 2}>() + {i}; }}\n' for i in range(8)},
        'main.cc': '#include "a.h"\n' + USERS},
    # A class with two base classes, whose table of virtual functions is in the file that compiles last. Others have used
    # its functions by then
    'functions of two base classes': {
        'c.h': '''#pragma once
#include <cstdio>
#include <iostream>
#include <sstream>
struct A { virtual ~A() {} virtual int f(int x) { return x; } long pad[3]; };
struct B { virtual ~B() {} virtual int g(int x) = 0; virtual int h(int x) = 0; virtual int k(int x) = 0; };
struct Log { std::ostringstream s; ~Log() { std::cout << s.str() << "\\n"; } };
struct C final : A, B {
  C(); ~C();
  int f(int x) override;
''' + ''.join(f'  int {n}(int x) override {{ Log l; ' + ' '.join(f'l.s << "part {i} of a long text " << x * {i} << n;' for i in range(14)) + ' return n; }\n' for n in 'gh') + '''  int k(int x) override;
  int n = 0;
};
inline int C::k(int x) { Log l; for (int i = 0; i < x; ++i) l.s << i * n << " "; n += x; return n; }
''',
        **{f'f{i}.cc': f'#include "c.h"\nint other(B &b);\nint f{i}() {{ C c; return c.k({i}) + c.g({i}) + c.h(1) + other(c); }}\n' + '// a longer file compiles first\n' * 60 for i in range(8)},
        'main.cc': '#include "c.h"\n' + USERS + '// a longer file compiles first\n' * 60,
        'c.cc': '#include "c.h"\nC::C() {}\nC::~C() {}\nint C::f(int x) { return x + k(x); }\nint other(B &b) { return b.k(1) + b.h(2) + b.g(3); }\n'},
    # What a header includes inside of extern "C++" { } is the same as outside, even if that is inside of extern "C" { }
    'C++ inside of C': {
        'part.h': '#pragma once\ntemplate <class T> T twice(T x) { return x + x; }\ninline int part(int x) { return twice(x) + 1; }\n',
        'maths.h': '#pragma once\n#ifdef __cplusplus\nextern "C++" {\n#endif\n#include "part.h"\ninline int maths(int x) { return part(x) * 3; }\n#ifdef __cplusplus\n}\n#endif\n',
        **{f'f{i}.cc': ('#include "part.h"\n' if i % 2 else 'extern "C" {\n#include "maths.h"\n}\n') + f'#include <cstdio>\n#include <vector>\nint f{i}() {{ std::vector<int> v({i + 1}, {i}); return int(v.size()) + {"part" if i % 2 else "maths"}({i}); }}\n' for i in range(8)},
        'main.cc': '#include <cstdio>\n' + USERS},
    # A header defines a macro only if it is not there yet, and a header that some files include defines it in the same way
    'a macro defined twice': {
        'system.h': '#pragma once\n#define LIMIT_AT 0x100 /* from the system */\n#define ACCESS 4\ninline int system_limit() { return LIMIT_AT; }\n',
        'map.h': '#pragma once\n#ifndef LIMIT_AT\n#define LIMIT_AT 0x100\n#endif\n#ifndef OTHER\n#define OTHER LIMIT_AT\n#endif\ninline int map_limit() { return LIMIT_AT + OTHER; }\n',
        **{f'f{i}.cc': ('#include "system.h"\n' if i % 3 == 0 else '') + '#include <cstdio>\n#include <string>\n#include "map.h"\n' + ('#define ACCESS 4\n' if i % 3 == 1 else '') + f'int f{i}() {{ return map_limit() + LIMIT_AT + int(std::string({i}, 0).size())' + (' + ACCESS' if i % 3 < 2 else '') + '; }\n' for i in range(8)},
        'main.cc': '#include <cstdio>\n' + USERS},
    # The same with another value: such a file must not see the one of the header
    'a macro with another value': {
        'system.h': '#pragma once\n#define LIMIT_AT 0x100\ninline int system_limit() { return LIMIT_AT; }\n',
        'map.h': '#ifndef LIMIT_AT\n#define LIMIT_AT 0x200\n#endif\nstatic inline int map_limit() { return LIMIT_AT; }\n',
        'none.h': '#ifndef LIMIT_AT\n#define LIMIT_AT 0x100\n#define ALSO 1\n#endif\n#ifdef ALSO\nstatic inline int also() { return 1; }\n#else\nstatic inline int also() { return 2; }\n#endif\n',
        **{f'f{i}.cc': ('#include "system.h"\n' if i % 3 == 0 else '') + f'#include <cstdio>\n#include <string>\n#include "{"none" if i % 2 else "map"}.h"\nint f{i}() {{ return {"also" if i % 2 else "map_limit"}() + LIMIT_AT; }}\n' for i in range(8)},
        'main.cc': '#include <cstdio>\n' + USERS},
    # Such a line in a header puts all functions of the class into each file that includes it, and into no other
    'an explicit instance': {
        'vec.h': '#pragma once\nstruct Vec { int x; Vec(int x) : x(x) {} Vec(const Vec &) = default; Vec &operator=(const Vec &) = default; Vec plus(const Vec &o) const { return Vec(x + o.x); } };\n',
        'gram.h': '#pragma once\n#include "vec.h"\n#include <vector>\ntemplate <class T> struct Gram { std::vector<T> all; void add(int x) { all.push_back(T(x)); } int solve() { T sum(0); for (auto &v : all) sum = sum.plus(v); return sum.x; } int unused() { return solve() + int(all.size()); } };\ntemplate struct Gram<Vec>;\n',
        **{f'f{i}.cc': '#include <vector>\n#include <cstdio>\n' + ('#include "gram.h"\n' if i % 2 else '') + f'int f{i}() {{ ' + (f'Gram<Vec> g; g.add({i}); g.add(4); return g.solve();' if i % 2 else f'std::vector<int> v({i + 1}, {i}); return v.back() + int(v.size());') + ' }\n' for i in range(8)},
        'main.cc': '#include <cstdio>\n' + USERS},
}
ONLY_IN = {'an explicit instance': (' Gram<Vec>::unused()', 4)} # at most so many files have this function
MAY_REPEAT = {'a macro with another value'}
ONE_BY_ONE = {'functions of two base classes'}
def check(level, name, jobs):
    files = CASES[name]; d = os.path.join(top, re.sub(r'\W+', '-', name) + level + '-' + jobs); shutil.rmtree(d, ignore_errors=True); os.makedirs(d); wrong = checks = 0
    for f, text in files.items(): open(os.path.join(d, f), 'w', newline='\n').write(text)
    sources = [f for f in files if f.endswith('.cc')]; options = ['-std=c++20', '-w', level]
    run = lambda *a: subprocess.run(a, cwd=d, capture_output=True, text=True)
    for step in ['first build', *sources, 'again']:
        if step in files: open(os.path.join(d, step), 'a', newline='\n').write(f'int added_{step[:-3]}() {{ return {len(step)}; }}\n')
        for f in sources if step == 'first build' else [step] if step in files else []: run(clang, *options, '-c', f)
        r = run(clang, *[f[:-3] + '.o' for f in sources], '-o', 'ref'); want = run('./ref').stdout if not r.returncode else r.stderr
        if step == 'again': shutil.rmtree(os.path.join(d, 'o'), ignore_errors=True)
        r = run(cwk, '-v', '-objdir', 'o', '-o', 'app', '-j', '1' if name in ONE_BY_ONE else jobs, '--', *options, *sources); got = run('./app').stdout if not r.returncode else r.stderr[-700:]
        twice = re.findall(r'cwk: again.*|now comes from.*', r.stderr) if name not in MAY_REPEAT else []; checks += 1
        started = len(glob.glob(os.path.join(d, 'o', 'times.*'))) if step == 'first build' else 0
        if started > len(sources): twice.append(f'{started} compilers for {len(sources)} files')
        if name in ONLY_IN and not r.returncode:
            text, most = ONLY_IN[name]; have = sorted(os.path.basename(o) for o in glob.glob(os.path.join(d, 'o', '*.o')) if '.old.' not in o and '.was.' not in o and text in run('nm', '-C', '--defined-only', o).stdout)
            if not 0 < len({o.split('.')[0] for o in have}) <= most: # a file can have a complete object and that of an edit
                twice.append(f'{len(have)} objects have{text}: {" ".join(have)}')
        if got != want or r.returncode or twice: wrong += 1; print(f'WRONG {level} {name}, {jobs} jobs, {step}: {got.strip()[-600:]} instead of {want.strip()[-200:]}', *twice[:2], sep='\n   ', flush=True)
    run(cwk, '-stop', '-objdir', 'o'); return checks, wrong
with ThreadPoolExecutor(8) as pool: all = [f.result() for f in [pool.submit(check, level, name, jobs) for level in levels for name in CASES for jobs in (['1'] if name in ONE_BY_ONE else os.environ.get('JOBS', '4 32').split())]]
print(f'{sum(c for c, _ in all)} checks, {sum(w for _, w in all)} wrong'); sys.exit(any(w for _, w in all))
