# Sources, headers and precompiled headers that other files replace: with the time and size of the old ones, made of another header, or gone
# Usage: 54-replaced-files.py CWK. Environment: CLANG (the one of this cwk, as others write other precompiled headers), LEVELS, DIR (work folder)
import os, shutil, subprocess, sys
cwk, clang = os.path.abspath(sys.argv[1]), os.environ.get('CLANG', '/root/llvm-rel/bin/clang++'); W = os.environ.get('DIR', '/root/w/t54'); os.environ['CWK_CACHE'] = ''
FILES = {'deep.h': '#pragma once\n#define NUMBER 1\ninline int deep() { return 1; }\n', 'one.h': '#pragma once\n#include <cstdio>\n#include "deep.h"\ninline int from() { return 100 + deep(); }\n',
 'two.h': '#pragma once\n#include <cstdio>\n#include "deep.h"\ninline int from() { return 200 + deep(); }\n', 'more.h': 'inline int more() { return 1; }\n',
 'b.cc': 'int b() { return from() + NUMBER; }\n', 'a.cc': 'int b();\nint main() { printf("%d %d\\n", from() + NUMBER, b()); }\n'}
CASES = {'-include': ['-include', 'one.h'], '-include-pch': ['-include-pch', 'x.pch'], 'the options of CMake': ['-Xclang', '-include-pch', '-Xclang', '@/x.pch', '-Xclang', '-include', '-Xclang', '@/one.h'],
 '-include-pch and -include': ['-include-pch', 'x.pch', '-include', 'more.h']}
builds = wrong = 0
for level in os.environ.get('LEVELS', '-O0,-O0 -g,-O3').split(','):
    for case, options in CASES.items():
        D = f'{W}/{abs(hash((case, level))) % 10**9}'; shutil.rmtree(D, ignore_errors=True); os.makedirs(D); pch = 'pch' in ' '.join(options); before = wrong
        flags = ['-std=c++20', '-w', *level.split(), *(o.replace('@', D) for o in options)]
        def write(name, text): open(f'{D}/{name}', 'w', newline='\n').write(text)
        def replace(name, old, new): # as cp -p does
            t = open(f'{D}/{name}').read(); s = os.stat(f'{D}/{name}'); assert old in t and len(old) == len(new); write('new', t.replace(old, new)); os.utime(f'{D}/new', ns=(s.st_atime_ns, s.st_mtime_ns)); os.replace(f'{D}/new', f'{D}/{name}')
        def precompile(header='one.h'):
            if pch: subprocess.run([clang, *flags[:2], *level.split(), '-x', 'c++-header', header, '-o', 'new.pch'], cwd=D, check=True); os.replace(f'{D}/new.pch', f'{D}/x.pch')
        def out(command, app):
            r = subprocess.run(command, cwd=D, capture_output=True, text=True, stdin=subprocess.DEVNULL)
            return 'an error' if r.returncode else subprocess.run([f'{D}/{app}'], capture_output=True, text=True).stdout.strip()
        def build(what):
            global builds, wrong
            a, b = out([cwk, '-objdir', 'o', '-o', 'app', '--', *flags, 'a.cc', 'b.cc'], 'app'), out([clang, *flags, '-o', 'ref', 'a.cc', 'b.cc'], 'ref'); builds += 1
            if a != b: wrong += 1; print(f'WRONG {level} {case}, {what}: {a}, Clang {b}')
        for name, text in FILES.items(): write(name, text)
        if 'more.h' in options: replace('b.cc', 'NUMBER', 'more()')
        precompile(); build('the first build')
        replace('deep.h', 'NUMBER 1', 'NUMBER 4'); precompile(); build('a macro in a header with its old time')
        replace('deep.h', 'return 1', 'return 7'); precompile(); build('a function in a header with its old time')
        replace('b.cc', 'from() +', 'from() *'); build('a source with its old time')
        precompile(); build('the same precompiled header again')
        if pch:
            os.remove(f'{D}/x.pch'); build('no precompiled header'); build('no precompiled header again'); r = subprocess.run([cwk, '-objdir', 'o', '-o', 'app', '--', *flags, 'a.cc', 'b.cc'], cwd=D, capture_output=True, text=True); builds += 1
            if 'x.pch' not in r.stderr: wrong += 1; print(f'WRONG {level} {case}: the message does not name the file: {r.stderr}')
            precompile(); build('the precompiled header is back')
            if case != 'the options of CMake': precompile('two.h'); build('a precompiled header of another one'); replace('two.h', '200', '300'); precompile('two.h'); build('an edit of that one')
            subprocess.run([cwk, '-stop', '-objdir', 'o'], cwd=D, capture_output=True)
            if case != 'the options of CMake': precompile('one.h'); build('the first one again, a new server')
        subprocess.run([cwk, '-stop', '-objdir', 'o'], cwd=D, capture_output=True)
        if wrong == before: shutil.rmtree(D)
print(f'{builds} builds, {wrong} wrong'); sys.exit(wrong > 0)
