# What an edited file can depend on besides its own text, with cwk -identical: each step has to give the object and the messages of Clang.
# Usage: 58-identical-cases.py CWK. Environment: CLANG (the one of this cwk), DIR (work folder)
import os, shutil, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor
cwk = os.path.abspath(sys.argv[1]); clang = os.environ.get('CLANG', '/root/llvm-rel/bin/clang++'); W = os.environ.get('DIR', '/root/w/t58'); shutil.rmtree(W, ignore_errors=True); os.makedirs(W)
H = '#include <vector>\n#include "a.h"\n'; A = {'a.h': '#pragma once\ninline int a() { return 1; }\n'}; F = 'int f(int x) { return x + a(); }\n'
long = ' ' * 40 + '// a comment that is longer than what is compared\n' + ' ' * 40
body = lambda n: ''.join(f'int g{k}(int x) {{ int y = x * {k}; return y; }}\n' for k in range(n))
# name: files at first, then steps, each a dict of files (None removes one)
CASES = {
 'body': ({**A, 'm.cc': H + F}, [{'m.cc': H + F.replace('x +', 'x -')}, {'m.cc': H + F}, {'m.cc': H + F * 1 + 'int z = 3;'}, {'m.cc': H}]),
 'header': ({**A, 'm.cc': H + F}, [{'m.cc': H + F + F.replace('f(', 'g(')}, {'a.h': A['a.h'].replace('1', '2')}, {'m.cc': H + F}]),
 'macro then parenthesis': ({**A, 'm.cc': H + '#define M(x) x\nint M = 1;\n' + body(9) + 'int k() { return M' + long + ' + 1; }\n' + body(0)}, [{'m.cc': H + '#define M(x) x\nint M = 1;\n' + body(9) + 'int k() { return M' + long + ' + 2; }\n'}, {'m.cc': H + '#define M(x) x\nint M = 1;\n' + body(9) + 'int k() { return M' + long + ' (7); }\n'}, {'m.cc': H + '#define M(x) x\nint M = 1;\n' + body(9) + 'int k() { return M' + long + ' + 3; }\n'}]),
 'word goes on': ({**A, 'm.cc': H + body(9) + 'int abc = 1, abcd = 2; int h() { return abc; }\n'}, [{'m.cc': H + body(9) + 'int abc = 1, abcd = 2; int h() { return abcd; }\n'}, {'m.cc': H + body(9) + 'int abc = 1, abcd = 2; int h() { return ab\\          \nc; }\n'}, {'m.cc': H + body(9) + 'int abc = 1, abcd = 2; int h() { return ab\\          \ncd; }\n'}]),
 'includes itself': ({**A, 'm.cc': '#ifndef TWICE\n#define TWICE\n#include "a.h"\n#include "m.cc"\nint one() { return t() + a(); }\n#else\ninline int t() { return 5; }\n#endif\n'}, [{'m.cc': '#ifndef TWICE\n#define TWICE\n#include "a.h"\n#include "m.cc"\nint one() { return t() + a(); }\n#else\ninline int t() { return 6; }\n#endif\n'}, {'m.cc': '#ifndef TWICE\n#define TWICE\n#include "a.h"\n#include "m.cc"\nint one() { return t() - a(); }\n#else\ninline int t() { return 77; }\n#endif\n'}]),
 'embed': ({**A, 'd.bin': 'abc', 'b.h': 'inline const unsigned char d[] = {\n#embed "d.bin"\n};\n', 'm.cc': '#include "a.h"\n#include "b.h"\nint f() { return d[0]; }\n'}, [{'d.bin': 'xyz'}, {'d.bin': 'qqqq', 'm.cc': '#include "a.h"\n#include "b.h"\nint f() { return d[1] + sizeof d; }\n'}]),
 'has_include': ({**A, 'o.h': '', 'b.h': '#if __has_include("o.h")\n#define O 1\n#else\n#define O 2\n#endif\n', 'm.cc': '#include "a.h"\n#include "b.h"\nint f() { return O; }\n'}, [{'o.h': None}, {'m.cc': '#include "a.h"\n#include "b.h"\nint f() { return O + 1; }\n'}, {'o.h': ''}, {'o.h': None, 'm.cc': '#include "a.h"\n#include "b.h"\nint f() { return O + 3; }\n'}]),
 'header in the way': ({**A, 'one/x.h': '#define X 1\n', 'two/x.h': '#define X 2\n', 'one/y.h': '', 'm.cc': '#include <x.h>\nint f() { return X; }\n'}, [{'one/x.h': None}, {'one/x.h': '#define X 3\n', 'm.cc': '#include <x.h>\nint f() { return X + 1; }\n'}, {'one/x.h': None, 'm.cc': '#include <x.h>\nint f() { return X + 2; }\n'}]),
 'lines': ({**A, 'm.cc': H + body(4) + 'int l() { return __LINE__; }\n'}, [{'m.cc': H + '\n\n' + body(4) + 'int l() { return __LINE__; }\n'}, {'m.cc': H + body(2) + '\n\n\n' + body(4)[len(body(2)):] + 'int l() { return __LINE__ + __COUNTER__; }\n'}]),
 'warnings': ({**A, 'w.h': 'inline int w(int x) { if (x = 1) return 2; return 0; }\n', 'm.cc': '#include "w.h"\nint f() { int unused; return w(1); }\n'}, [{'m.cc': '#include "w.h"\nint f() { int unused2; return w(2); }\n'}, {'m.cc': '#include "w.h"\nint f() { return w(2) }\n'}, {'m.cc': '#include "w.h"\nint f() { return w(3); }\n'}]),
 'open condition': ({**A, 'm.cc': '#if 1\n#include "a.h"\n#endif\n' + F}, [{'m.cc': '#if 1\n#include "a.h"\n#else\nint no;\n#endif\n' + F}, {'m.cc': '#if 1\n#include "a.h"\n' + F}, {'m.cc': '#if 1\n#include "a.h"\n#endif\n' + F + 'int e;\n'}]),
 'no line end': ({**A, 'm.cc': '#include "a.h"'}, [{'m.cc': '#include "a.h"\n' + F}, {'m.cc': '#include "a.h"'}, {'m.cc': '#include "a.h" // c\n' + F}]),
 'zero byte': ({**A, 'm.cc': H + F}, [{'m.cc': H + 'int q;\0\n' + F}, {'m.cc': H + F + ' '}]),
 'grows': ({**A, 'm.cc': H + F}, [{'m.cc': H + F + '// long\n' * 400000}, {'m.cc': H + F + ''.join(f'int v{k} = {k};\n' for k in range(3000))}, {'m.cc': H + F}]),
 'raw string': ({**A, 'm.cc': H + body(9) + 'const char *s = R"x(one ; { } two)x"; int e = sizeof(R"(a)");\n'}, [{'m.cc': H + body(9) + 'const char *s = R"x(one ; { } tw)y"o)x"; int e = sizeof(R"(a)");\n'}, {'m.cc': H + body(9) + 'const char *s = R"x(one ; { } 3)x"; int e = sizeof(R"(ab)");\n'}]),
 'templates': ({**A, 'm.cc': H + 'template <class T> int s(T x) { return sizeof(T) + x; }\n' + body(9) + 'int u() { return s(1) + s(2.0) + s(\'c\'); }\n'}, [{'m.cc': H + 'template <class T> int s(T x) { return sizeof(T) + x; }\n' + body(9) + 'int u() { return s(1.0f) + s(2.0) + s(1); }\n'}, {'m.cc': H + 'template <class T> int s(T x) { return sizeof(T) - x; }\ntemplate <> int s(char) { return 9; }\n' + body(9) + 'int u() { return s(1) + s(\'c\'); }\n'}]),
}
def run(job):
    number, (name, (files, steps)), level = job; D = f'{W}/{number}'; os.makedirs(D); wrong = []; waited = 0
    def put(files):
        for f, text in files.items():
            path = f'{D}/{f}'; os.makedirs(os.path.dirname(path), exist_ok=True)
            if text is None: os.unlink(path)
            else: open(path + '.tmp', 'w', newline='\n').write(text); os.replace(path + '.tmp', path)
    flags = [*level.split(), '-std=c++20', '-Wall', '-Wno-c23-extensions', '-Ione', '-Itwo', '-fPIC']; os.makedirs(D + '/one'); os.makedirs(D + '/two')
    for k, step in enumerate([files, *steps, {}]):
        put(step); time.sleep(0.02) # a file that changes while Clang starts is not recorded
        a = subprocess.run([cwk, '-v', '-identical', '-objdir', 'o', '-o', 'app.so', '--', *flags, '-shared', 'm.cc'], cwd=D, capture_output=True, text=True, stdin=subprocess.DEVNULL); b = subprocess.run([clang, *flags, '-c', 'm.cc', '-o', 'p.o'], cwd=D, capture_output=True, text=True, stdin=subprocess.DEVNULL)
        waited += ' 1 by a' in a.stderr; idle = not step and not b.returncode; mine = '\n'.join(l for l in a.stderr.split('\n') if not l.startswith('cwk: ')).strip(); objects = [n for n in os.listdir(D + '/o/identical') if n.endswith('.o')] if os.path.isdir(D + '/o/identical') else []
        ok = bool(a.returncode) == bool(b.returncode) and (idle or mine == b.stderr.strip()) and (b.returncode or (len(objects) == 1 and open(f'{D}/o/identical/{objects[0]}', 'rb').read() == open(D + '/p.o', 'rb').read()))
        if not ok: wrong.append(f'WRONG {name} {level}, step {k}: exit {a.returncode}, Clang {b.returncode}, {len(objects)} objects\n  {mine[:400]}\n  {b.stderr[:400]}')
        elif not b.returncode: os.unlink(D + '/p.o')
    return wrong, len(steps) + 2, waited
jobs = [(n, case, level) for n, (case, level) in enumerate((c, l) for c in CASES.items() for l in ('-O0', '-O0 -g', '-O2 -g', '-O3'))]
with ThreadPoolExecutor(12) as pool: results = list(pool.map(run, jobs))
for r in results: print(*r[0], sep='\n', end='\n' if r[0] else '')
print(f'{len(jobs)} cases, {sum(r[1] for r in results)} builds, {sum(r[2] for r in results)} by a compiler that waited, {sum(len(r[0]) for r in results)} wrong'); any(r[0] for r in results) or shutil.rmtree(W); sys.exit(any(r[0] for r in results))
