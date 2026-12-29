# Errors in headers: the build after the edit has to report each one, and the build after the correction has to be right
# Usage: 50-errors-in-headers.py CWK. LEVELS selects some, DIR is the work folder, ALL=1 shows every build
import os, re, shutil, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor
cwk, clang = os.path.abspath(sys.argv[1]), os.environ.get('CLANG', '/root/llvm-rel/bin/clang++')
W = os.environ.get('DIR', '/root/w/t50'); os.environ['CWK_CACHE'] = ''
HEADER = '''#pragma once
#include <vector>
inline int used() { return 1; }
inline int unused() { return 1; }
struct Class {
  int method() const { return 1; }
  int unused_method() const { return 1; }
  std::vector<int> all;
};
template <class T> T pattern(T x) { return x * 1; }
template <class T> T unused_pattern(T x) { return x * 1; }
constexpr int constant = 1;
#define NUMBER 1
'''
FILES = {'head.h': HEADER, 'few.h': '#pragma once\ninline int few() { return 1; }\ninline int few_unused() { return 1; }\n', 'main.cc': '#include <cstdio>\n#include "few.h"\n' + ''.join(f'int f{i}();\n' for i in range(4)) + 'int main() { printf("%d %d\\n", f0() + f1() + f2() + f3(), few()); }\n',
 **{f'f{i}.cc': f'#include "head.h"\nint f{i}() {{ Class c; return used() + c.method() * 10 + pattern(1) * 100 + constant * 1000 + NUMBER * 10000; }}\n' for i in range(4)}, 'alone.cc': 'int alone() { return 1; }\n'}
# What is wrong: the header, the text before and after
ERRORS = [('a new function with a wrong body', 'head.h', '\n#define NUMBER', '\ninline int fresh() { return missing; }\n#define NUMBER'), ('a new function', 'head.h', '\n#define NUMBER', '\ninline int fresh( { }\n#define NUMBER'), ('a new variable', 'head.h', '\n#define NUMBER', '\nextern missing_type fresh;\n#define NUMBER'),
 ('a new member', 'head.h', '  std::vector<int> all;', '  std::vector<int> all;\n  missing_type fresh;'), ('a missing semicolon', 'head.h', '  std::vector<int> all;', '  std::vector<int> all'),
 ('the body of a function', 'head.h', 'used() { return 1; }\ninline int unused', 'used() { return missing; }\ninline int unused'), ('the body of an unused function', 'head.h', 'int unused() { return 1;', 'int unused() { return missing;'),
 ('the body of a method', 'head.h', 'int method() const { return 1;', 'int method() const { return missing;'), ('the body of an unused method', 'head.h', 'unused_method() const { return 1;', 'unused_method() const { return missing;'),
 ('the body of a template', 'head.h', 'T pattern(T x) { return x * 1;', 'T pattern(T x) { return x * missing;'), ('the body of an unused template', 'head.h', 'unused_pattern(T x) { return x * 1;', 'unused_pattern(T x) { return x * missing;'),
 ('a constant', 'head.h', 'constant = 1', 'constant = missing'), ('a macro', 'head.h', 'NUMBER 1', 'NUMBER missing'), ('an #include', 'head.h', '#include <vector>', '#include <vector>\n#include "missing.h"'), ('a brace', 'head.h', 'inline int used() { return 1; }', 'inline int used() { return 1; '),
 ('a header of one file, the function', 'few.h', 'few() { return 1;', 'few() { return missing;'), ('a header of one file, an unused function', 'few.h', 'few_unused() { return 1;', 'few_unused() { return missing;'), ('a header of one file, a declaration', 'few.h', '#pragma once\n', '#pragma once\nmissing_type fresh;\n')]
def run(which, level):
    what, header, good, bad = ERRORS[which]; D = f'{W}/{which}{level}'; shutil.rmtree(D, ignore_errors=True); os.makedirs(D); lines, wrong = [], 0
    for name, text in FILES.items(): open(f'{D}/{name}', 'w', newline='\n').write(text)
    sources = [f for f in FILES if f.endswith('.cc')]; command = [cwk, '-v', '-j', '4', '-objdir', 'o', '-o', 'app', '--', '-std=c++20', '-w', level, *sources]; assert FILES[header].count(good) == 1, what
    def build(step, want):
        nonlocal wrong
        t = time.time(); r = subprocess.run(command, cwd=D, capture_output=True, text=True, stdin=subprocess.DEVNULL); t = time.time() - t
        got = 'an error' if r.returncode else subprocess.run([f'{D}/app'], capture_output=True, text=True).stdout.strip()
        ok = got == want and (want != 'an error' or 'error: ' in r.stderr); wrong += not ok; n = re.findall(r'(\d+) of \d+ files compiled', r.stderr)
        lines.append(f'{"right" if ok else "WRONG"} {level} {what}, {step}: {got}' + ('' if ok else f', expected {want}') + f', {n[-1] if n else 0} files, {t:.2f} s')
        if not ok: open(f'{D}/wrong-{len(lines)}.log', 'w').write(r.stderr + r.stdout)
    def write(text): open(f'{D}/{header}', 'w', newline='\n').write(text)
    plain = FILES[header]; build('the first build', '44444 1'); time.sleep(1)
    write(plain.replace(good, bad)); check = subprocess.run([clang, '-std=c++20', '-w', '-fsyntax-only', *sources], cwd=D, capture_output=True, text=True); assert check.returncode, what
    build('with the error', 'an error'); build('again', 'an error'); time.sleep(.5); build('later', 'an error')
    subprocess.run([cwk, '-stop', '-objdir', 'o'], cwd=D, capture_output=True); build('without a server', 'an error')
    write(plain); build('corrected', '44444 1')
    new = plain.replace('used() { return 1; }\ninline int unused', 'used() { return 2; }\ninline int unused'); write(new); build('the next edit', '44448 1' if new != plain else '44444 1')
    # From nothing, Clang would stop. Here a function that nobody uses can wait until the next build
    subprocess.run([cwk, '-stop', '-objdir', 'o'], cwd=D, capture_output=True); shutil.rmtree(D + '/o'); write(plain.replace(good, bad))
    if 'unused' in what or 'wrong body' in what: subprocess.run(command, cwd=D, capture_output=True, stdin=subprocess.DEVNULL); time.sleep(1.5)
    build('from nothing', 'an error'); write(plain); build('corrected again', '44444 1')
    subprocess.run([cwk, '-stop', '-objdir', 'o'], cwd=D, capture_output=True)
    if not wrong: shutil.rmtree(D)
    return lines, wrong
jobs = [(k, l) for l in os.environ.get('LEVELS', '-O0 -O3').split() for k in range(len(ERRORS))]
with ThreadPoolExecutor(int(os.environ.get('J', '10'))) as pool: results = list(pool.map(lambda x: run(*x), jobs))
for lines, wrong in results:
    for l in lines if os.environ.get('ALL') else [l for l in lines if l.startswith('WRONG')]: print(l)
print(f'{sum(len(l) for l, _ in results)} builds, {sum(w for _, w in results)} wrong'); sys.exit(any(w for _, w in results))
