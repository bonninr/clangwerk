# Edits of headers that come with the options, as precompiled headers of CMake do: -include, -include-pch and -imacros
# Usage: 49-headers-of-options.py CWK. LEVELS and CASES select some, DIR is the work folder. Each program has to print what that of Clang does.
import os, re, shutil, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor
cwk, clang = os.path.abspath(sys.argv[1]), os.environ.get('CLANG', '/root/llvm-rel/bin/clang++')
W = os.environ.get('DIR', '/root/w/t49'); os.environ['CWK_CACHE'] = ''
DEEP = '''inline int deep() { return 1; }
struct Deep { int get() const { return 1; } int more() const; virtual int table() { return 1; } static constexpr int value = 1; };
inline int Deep::more() const { return 1; }
template <class T> T twice(T x) { return x * 1; }
inline int variable = 1;
#define NUMBER 1
'''
FILES = {
 'deep.h': '#pragma once\n' + DEEP,
 'pch.h': '#pragma once\n#include <vector>\n#include <string>\n#include <cstdio>\n#include "deep.h"\ninline int pch() { return 1; }\n',
 'open.h': '#ifndef TWICE\n#define TWICE\n#else\n#error "read twice"\n#endif\n#include <cstdio>\n#include "deep.h"\ninline int pch() { return 1; }\n',
 'macros.h': '#include "more-macros.h"\n#define SMALL 1\n', 'more-macros.h': '#define LARGE 1\n',
 'own.h': '#pragma once\ninline int own() { return 1; }\n',
 'main.cc': '#include "own.h"\n' + ''.join(f'int f{i}();\n' for i in range(5)) + 'int main() { printf("' + '%d ' * 6 + '\\n", ' + ', '.join(f'f{i}()' for i in range(5)) + ', own()); }\n',
}
BODY = 'Deep d; Deep *p = &d; std::vector<int> v(1, 1); return deep() * 1000000 + d.get() * 100000 + d.more() * 10000 + twice(v[0]) * 1000 + NUMBER * 100 + pch() * 10 + Deep::value + p->table() * 10000000 + variable * 100000000;'
EDITS = [('an inline function', 'deep.h', r'(int deep\(\) \{ return) (\d)'), ('a method', 'deep.h', r'(get\(\) const \{ return) (\d)'), ('a method outside of its class', 'deep.h', r'(Deep::more\(\) const \{ return) (\d)'),
 ('a template', 'deep.h', r'(x \*) (\d)'), ('a macro', 'deep.h', r'(NUMBER) (\d)'), ('a constant', 'deep.h', r'(value =) (\d)'), ('a virtual function', 'deep.h', r'(table\(\) \{ return) (\d)'),
 ('a variable', 'deep.h', r'(variable =) (\d)'), ('the header of the option', '@', r'(pch\(\) \{ return) (\d)'), ('a header of one file', 'own.h', r'(own\(\) \{ return) (\d)'), ('an inline function again', 'deep.h', r'(int deep\(\) \{ return) (\d)')]
NEW = ['-Xclang', '-include', '-Xclang', 'pch.h'] # the driver of Clang would take pch.h.pch, which has the old text
# name: the header, its options, what Clang alone gets, and edits of its own
CASES = {
 '-include': ('pch.h', ['-include', 'pch.h'], None, []),
 '-include with a path': ('pch.h', ['-include', '@W/pch.h'], None, []),
 '-include of a header without a guard': ('open.h', ['-include', 'open.h', '-include', 'vector'], None, []),
 'two of them': ('pch.h', ['-include', 'deep.h', '-include', 'pch.h'], None, []),
 'a precompiled header of CMake': ('pch.h', ['-Xclang', '-include-pch', '-Xclang', '@W/pch.h.pch', '-Xclang', '-include', '-Xclang', '@W/pch.h'], NEW, []),
 'a precompiled header alone': ('pch.h', ['-include-pch', 'pch.h.pch'], NEW, []),
 '-imacros': ('pch.h', ['-imacros', 'macros.h', '-include', 'pch.h'], None, [('a macro of -imacros', 'macros.h', r'(SMALL) (\d)'), ('a macro of a header in it', 'more-macros.h', r'(LARGE) (\d)')]),
}
known = {} # what the program of Clang prints with these headers
def expected(case, D, plain):
    key = (case, *(open(f'{D}/{name}').read() for name in FILES if name.endswith('.h')))
    if key not in known: # all files in one, as only the result counts
        c = subprocess.run([clang, '-std=c++20', '-w', '-O0', *plain, '-x', 'c++', '-', '-o', 'ref'], cwd=D, capture_output=True, text=True, input=''.join(f'#include "{f}"\n' for f in [*(f'f{i}.cc' for i in range(5)), 'main.cc']))
        known[key] = 'an error' if c.returncode else subprocess.run([D + '/ref'], capture_output=True, text=True).stdout.strip()
    return known[key]
def run(case, level):
    header, options, plain, more = CASES[case]; D = f'{W}/{abs(hash((case, tuple(level)))) % 10**9}'; shutil.rmtree(D, ignore_errors=True); os.makedirs(D); lines = []; wrong = 0
    options, plain = ([o.replace('@W', D) for o in all] for all in (options, plain or options)); flags = ['-std=c++20', '-w', *level]
    for name, text in FILES.items(): open(f'{D}/{name}', 'w', newline='\n').write(text)
    for i in range(5): open(f'{D}/f{i}.cc', 'w', newline='\n').write(f'int f{i}() {{ ' + (BODY.replace('NUMBER', 'NUMBER * SMALL * LARGE') if more else BODY) + ' }\n')
    sources = [f'f{i}.cc' for i in range(5)] + ['main.cc']
    if any('pch' in o and o.startswith('-inc') and o != '-include' for o in options): subprocess.run([clang, *flags, '-x', 'c++-header', 'pch.h', '-o', 'pch.h.pch'], cwd=D, check=True)
    def build(what, fails=False):
        nonlocal wrong
        r = subprocess.run([cwk, '-v', '-j', '4', '-objdir', 'o', '-o', 'app', '--', *flags, *options, *sources], cwd=D, capture_output=True, text=True, stdin=subprocess.DEVNULL)
        a, b = 'an error' if r.returncode else subprocess.run([f'{D}/app'], capture_output=True, text=True).stdout.strip(), expected(case, D, plain)
        ok = a == b and (b == 'an error') == fails; wrong += not ok; n = re.findall(r'(\d+) of \d+ files compiled', r.stderr)
        lines.append(f'{"right" if ok else "WRONG"} {" ".join(level)} {case}, {what}: {a}' + ('' if ok else f', Clang {b}') + f', {n[-1] if n else 0} files')
        if not ok: open(f'{D}/wrong-{len(lines)}.log', 'w').write(r.stderr + r.stdout)
    def edit(path, pattern):
        path = f'{D}/{header if path == "@" else path}'; text = open(path).read(); new, n = re.subn(pattern, lambda m: f'{m[1]} {int(m[2]) % 9 + 1}', text, count=1); assert n == 1, (path, pattern)
        open(path, 'w', newline='\n').write(new)
    build('the first build')
    for k, (what, path, pattern) in enumerate(EDITS + more + more): edit(path, pattern); build(what); time.sleep((0, .4, 1.2)[k % 3])
    # Without a server the next one has to find the edit
    subprocess.run([cwk, '-stop', '-objdir', 'o'], cwd=D, capture_output=True); edit('deep.h', EDITS[0][2]); build('an edit without a server'); edit('deep.h', EDITS[1][2]); build('the next edit')
    good = open(f'{D}/deep.h').read(); open(f'{D}/deep.h', 'w', newline='\n').write(good + 'int broken( { }\n'); build('an error', True); build('the same error', True)
    open(f'{D}/deep.h', 'w', newline='\n').write(good); build('without the error'); edit('deep.h', EDITS[0][2]); build('an edit after it')
    subprocess.run([cwk, '-stop', '-objdir', 'o'], cwd=D, capture_output=True)
    if not wrong: shutil.rmtree(D)
    return lines, wrong
levels = [l.split() for l in os.environ.get('LEVELS', '-O0,-O0 -g,-O3').split(',')]; some = os.environ.get('CASES'); jobs = [(c, l) for c in CASES if not some or some in c for l in levels]
with ThreadPoolExecutor(int(os.environ.get('J', '10'))) as pool: results = list(pool.map(lambda x: run(*x), jobs))
for lines, wrong in results:
    for l in lines if os.environ.get('ALL') else [l for l in lines if l.startswith('WRONG')]: print(l)
print(f'{sum(len(l) for l, _ in results)} builds, {sum(w for _, w in results)} wrong'); sys.exit(any(w for _, w in results))
