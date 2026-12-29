# Programs with --coverage: every function, branch and line has to have the count that Clang gives, after a full build and after edits
# Usage: 53-coverage.py CWK. Environment: CLANG (with the profile runtime), LLVM_COV, LEVELS, DIR (work folder)
import os, re, shutil, subprocess, sys
cwk, clang, cov = os.path.abspath(sys.argv[1]), os.environ.get('CLANG', 'clang++'), os.environ.get('LLVM_COV', 'llvm-cov')
W = os.environ.get('DIR', '/root/w/t53'); os.environ['CWK_CACHE'] = ''; levels = os.environ.get('LEVELS', '-O0,-O0 -g,-O3,-O3 -g').split(',')
FILES = {'both.h': '#pragma once\ninline int both(int x) {\n  if (x > 2)\n    return x + 1;\n  return x;\n}\n',
 'a.cc': '#include "both.h"\nint b(int);\nstatic int own(int x) {\n  int n = 0;\n  for (int i = 0; i < x; ++i)\n    n += both(i);\n  return n;\n}\nint main(int argc, char **) {\n  if (argc == 1)\n    return own(5) + b(4) == 0;\n  return 1;\n}\n',
 'b.cc': '#include "both.h"\nint b(int x) {\n  int n = 0;\n  while (x-- > 0)\n    n += both(x) * 2;\n  return n;\n}\n'}
EDITS = [('the first build', None), ('nothing changed', None), ('an edit of a function', ('b.cc', 'both(x) * 2', 'both(x) > 3 ? 7 : 2')), ('an edit of a static function', ('a.cc', 'i < x;', 'i < x + 3;')),
 ('an edit of a header', ('both.h', 'x > 2', 'x > 0')), ('a new line', ('b.cc', '  int n = 0;\n', '  int n = 0;\n  n += x;\n')), ('back', ('b.cc', '  n += x;\n', ''))]
builds = wrong = 0
for level in levels:
    D = f'{W}/{level.replace(" ", "")}'; shutil.rmtree(D, ignore_errors=True); os.makedirs(D + '/clang'); os.makedirs(D + '/cwk'); flags = [*level.split(), '--coverage']
    def write(name, text):
        for d in ('clang', 'cwk'): open(f'{D}/{d}/{name}', 'w', newline='\n').write(text)
    for name, text in FILES.items(): write(name, text)
    def counts(d, command): # the program runs once
        for f in os.listdir(f'{D}/{d}'):
            if f.endswith(('.gcda', '.gcov')) or (d == 'clang' and f.endswith('.gcno')): os.remove(f'{D}/{d}/{f}')
        c = subprocess.run(command, cwd=f'{D}/{d}', capture_output=True, text=True, stdin=subprocess.DEVNULL)
        if c.returncode: return 'an error: ' + c.stderr[-300:]
        r = subprocess.run(['./app'], cwd=f'{D}/{d}', capture_output=True, text=True); text = f'exit {r.returncode}, {r.stderr[-300:]}\n'
        for name in ('app-a.gcno', 'app-b.gcno'):
            subprocess.run([cov, 'gcov', '-b', '-c', name], cwd=f'{D}/{d}', capture_output=True)
            for f in sorted(f for f in os.listdir(f'{D}/{d}') if f.endswith('.gcov')):
                text += f'{name} {f}\n' + re.sub(r'(?m)^ *-: +0:.*\n', '', open(f'{D}/{d}/{f}').read()); os.remove(f'{D}/{d}/{f}')
        return text
    for what, edit in EDITS:
        if edit: t = open(f'{D}/cwk/{edit[0]}').read(); assert edit[1] in t; write(edit[0], t.replace(edit[1], edit[2], 1))
        b = counts('clang', [clang, *flags, '-o', 'app', 'a.cc', 'b.cc']); a = counts('cwk', [cwk, '-objdir', 'o', '-o', 'app', '--', *flags, 'a.cc', 'b.cc']); builds += 1
        assert 'main called 1 ' in b, b
        if a != b:
            wrong += 1; x, y = a.splitlines(), b.splitlines(); k = next((k for k in range(min(len(x), len(y))) if x[k] != y[k]), min(len(x), len(y)))
            print(f'WRONG {level} {what}: {x[k] if k < len(x) else "the end"!r}, Clang {y[k] if k < len(y) else "the end"!r}')
    subprocess.run([cwk, '-stop', '-objdir', 'o'], cwd=D + '/cwk', capture_output=True)
print(f'{builds} builds, {wrong} wrong'); sys.exit(wrong > 0)
