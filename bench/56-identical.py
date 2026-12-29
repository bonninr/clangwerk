# cwk -identical has to make the same bytes as Clang does with one command, and compile only what changed.
# Usage: 56-identical.py CWK. Environment: CLANG (default: the one of this cwk), GIVE=1 to name it with -identical=, DIR (work folder), J (cases at a time)
import hashlib, os, re, shlex, shutil, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor
cwk, clang, W = os.path.abspath(sys.argv[1]), os.environ.get('CLANG', '/root/llvm-rel/bin/clang++'), os.environ.get('DIR', '/root/w/t56')
option = '-identical' + (f'={clang}' if os.environ.get('GIVE') else ''); clang_c = [clang, '--driver-mode=gcc']
# The options, whether files may be skipped (not if they write more than the object), and the kind of files
KINDS = [('-O0', 1, 'cxx'), ('-O0 -g', 1, 'cxx'), ('-O3', 1, 'cxx'), ('-O2 -g -march=native', 1, 'cxx'), ('-O2 -flto=thin -fuse-ld=lld', 1, 'cxx'), ('-O1 -g -gsplit-dwarf', 0, 'cxx'), ('-O0 --coverage', 0, 'cxx'), ('-O0 -MD', 1, 'cxx'),
         ('-O0 -MMD', 0, 'cxx'), ('-O0 -save-temps', None, 'cxx'), ('-O1 -frecord-command-line', 1, 'cxx'), ("-O2 '-DTEXT=\"a $b \\\\c\"' -DN='(1 + 2)'", 1, 'cxx'), ('-O0 -include one/first.h', 1, 'cxx'), ('-O2 -fPIC -shared', 1, 'cxx'),
         ('-O0 -g', 1, 'c'), ('-O3', 1, 'c'), ('-O0', 1, 'both'), ('-O2 -g', 1, 'both')]
def run(job):
    number, (options, skips, kind) = job; D = f'{W}/{number}'; shutil.rmtree(D, ignore_errors=True); os.makedirs(D + '/one/deep'); os.makedirs(D + '/two/deep'); os.makedirs(D + '/dir with space'); lines = []; builds = wrong = 0
    x = {'cxx': ('cc', 'cc'), 'c': ('c', 'c'), 'both': ('cc', 'c')}[kind]; a, b, c = f'a.{x[0]}', f'dir with space/b.{x[1]}', f'c.{x[0]}'; extern = 'extern "C" ' if kind == 'both' else ''
    def write(name, text): open(f'{D}/{name}', 'w', newline='\n').write(text)
    def edit(name, old, new): text = open(f'{D}/{name}').read(); assert old in text; write(name, text.replace(old, new, 1))
    write('one/first.h', '#pragma once\n#define FIRST 1\n'); write('two/deep/value.h', '#pragma once\nstatic inline int value(int x) { return x + 10; }\n'); write('one/deep/other.h', '\n')
    write('shared.h', '#pragma once\n#include <deep/value.h>\n#if __has_include("maybe.h")\n#include "maybe.h"\n#else\n#define MAYBE 0\n#endif\nstruct S { int a; long b; };\n#ifdef __cplusplus\nextern "C"\n#endif\nint b(int);\n')
    write(a, '#include "shared.h"\n#include <stdio.h>\n#ifndef TEXT\n#define TEXT "none"\n#endif\n#ifndef N\n#define N 0\n#endif\nint c(int);\nint main() { printf("%d %d %d %s %d %s\\n", b(1), c(2), value(3), TEXT, N, __FILE__); return 0; }\n')
    write(b, '#include "../shared.h"\nint b(int x) { return value(x) + (int)sizeof(struct S) + MAYBE; }\n')
    write(c, ('#include <string>\n#include <vector>\nint c(int x) { std::vector<std::string> v(x, "abc"); return v.size() + v[0].size(); }\n' if x[0] == 'cc' else '#include <string.h>\nint c(int x) { char t[9]; memset(t, x, 9); return t[3]; }\n'))
    files = [a, b, c]; flags = ['-Ione', '-I', 'two', *shlex.split(options)]
    def made(): return {n: hashlib.md5(open(f'{D}/{n}', 'rb').read()).hexdigest() for n in sorted(os.listdir(D)) if not n.startswith('cwk-main') and (n.startswith('app') or n.endswith(('.d', '.dwo', '.gcno', '.o', '.ii', '.bc', '.s')))}
    def clear(): [os.unlink(f'{D}/{n}') for n in made()]
    def call(command): return subprocess.run(command, cwd=D, capture_output=True, text=True, stdin=subprocess.DEVNULL)
    def reference():
        if kind == 'both':
            cxx = [f for f in files if f.endswith('.cc')]; plain = [f for f in files if f.endswith('.c')]
            r = [call([clang, *flags, '-c', f, '-o', f'/tmp/r{number}.{os.getpid()}.{files.index(f)}.o']) for f in cxx] + [call([*clang_c, *flags, '-c', f, '-o', f'/tmp/r{number}.{os.getpid()}.{files.index(f)}.o']) for f in plain]
            r.append(call([clang, *flags, *[f'/tmp/r{number}.{os.getpid()}.{files.index(f)}.o' for f in cxx + plain], '-o', 'app'])); return max(p.returncode for p in r)
        return call([*([clang] if kind == 'cxx' else clang_c), *flags, *files, '-o', 'app']).returncode
    def build(what, compiled=None, more=(), out='app'):
        nonlocal builds, wrong
        clear(); r = call([cwk, option, *more, '-v', '-objdir', 'o', '-o', out, '--', *flags, *files])
        if out != 'app' and not r.returncode: os.rename(f'{D}/{out}', f'{D}/app')
        mine = made(); clear(); code = reference(); plain = made(); builds += 1
        n = re.search(r'identical: (\d+) of', r.stderr); n = int(n[1]) if n else None
        expected = compiled if skips else len(files) if skips == 0 else None
        if bool(code) != bool(r.returncode) or (not code and mine != plain) or (not code and not plain) or (not code and compiled is not None and n != expected):
            wrong += 1; lines.append(f'WRONG {options} ({kind}), {what}: exit {r.returncode}, Clang {code}; {n} compiled, not {expected}; other bytes: {[k for k in {**mine, **plain} if mine.get(k) != plain.get(k)]} {r.stderr[-300:] if r.returncode and not code else ""}')
        return code
    def wait(since): # until every object has its record, and one is new. The process only gets the time that nobody else needs
        for _ in range(400):
            time.sleep(.05); times = [os.stat(f'{D}/o/identical/{n}').st_mtime for n in os.listdir(f'{D}/o/identical') if n.endswith('.made')]
            if len(times) >= len(files) and max(times) > since: return time.sleep(.05)
    if build('the first build', 3): return builds, wrong, [f'(no {options}: this Clang does not link it)'] + lines
    time.sleep(.02); build('nothing changed', 0); build('everything again', 3, ['-fresh'])
    if skips and 'coverage' not in options and '-MD' not in options and '-frecord' not in options: build('another name for the program', 0, out='app2')
    edit(a, 'value(3)', 'value(4)'); build('an edit of a file', 1)
    edit('two/deep/value.h', '10', '20'); build('an edit of a header', 2)
    old = os.stat(f'{D}/{b}'); edit(b, 'return', 'return 1 +'); os.utime(f'{D}/{b}', ns=(old.st_atime_ns, old.st_mtime_ns)); build('an edit that keeps the time', 1)
    write('one/deep/value.h', '#pragma once\nstatic inline int value(int x) { return x * 3; }\n'); build('a header in front of another'); os.unlink(f'{D}/one/deep/value.h'); build('without it again')
    write('maybe.h', '#define MAYBE 100\n'); build('a header that __has_include asks for'); os.unlink(f'{D}/maybe.h'); build('without that one')
    time.sleep(.02); build('nothing changed again', 0)
    edit(a, 'return 0;', 'return 0'); build('an error'); edit(a, 'return 0', 'return 0;'); build('without the error', 1)
    if kind != 'both': files.append(f'd.{x[0]}'); write(files[-1], 'int d(void) { return 4; }\n'); named = '-frecord' in options; build('one more file', None if named else 1); files.pop(); build('one file less', None if named else 0) # that option puts all names into each object
    flags.append('-DMORE'); build('another option', 3); flags.pop()
    if '-shared' not in options and '-save-temps' not in options: # the fast build in between
        fast = [cwk, '-objdir', 'o', '-o', 'app', '--', *flags, *files]; edit(a, 'value(4)', 'value(5)'); r = call(fast); build('after a fast build')
        edited = time.time(); edit(a, 'value(5)', 'value(6)'); r = call([cwk, option.replace('identical', 'identical-later'), *fast[1:]]); said = call(['./app']).stdout.replace(D + '/', ''); wait(edited); build('made in the background', 0)
        if said != call(['./app']).stdout: wrong += 1; lines.append(f'WRONG {options} ({kind}): the fast program says {said}, exit {r.returncode} {r.stderr[-300:]}')
        for n in range(4): edit(c, 'int c(int x) {', f'int c(int x) {{ x += {n};'); call([cwk, option.replace('identical', 'identical-later'), *fast[1:]])
        build('edits while it works in the background'); call([cwk, '-stop', '-objdir', 'o'])
    if not wrong: shutil.rmtree(D)
    return builds, wrong, lines
with ThreadPoolExecutor(int(os.environ.get('J', '8'))) as pool: results = list(pool.map(run, enumerate(KINDS)))
for _, _, lines in results:
    for l in lines: print(l)
print(f'{sum(r[0] for r in results)} builds, {sum(r[1] for r in results)} wrong'); sys.exit(any(r[1] for r in results))
