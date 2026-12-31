# Builds that start from a process with the headers of the C++ library give the program and the messages of all others
# Usage: 65-library.py CWK. Environment: CLANG (to compare with), DIR (work folder)
import glob, os, shutil, signal, subprocess, sys, tempfile, time
cwk, clang = os.path.abspath(sys.argv[1]), os.environ.get('CLANG', 'clang++')
W = os.path.realpath(os.environ.get('DIR') or tempfile.mkdtemp()); shutil.rmtree(W, ignore_errors=True); os.makedirs(W); os.chdir(W)
lib = tempfile.mkdtemp(prefix='cwk-library-') # a socket needs a short name
os.environ.update(CWK_CACHE='', CWK_LIBRARY=lib); wrong = checks = 0; last = ['']
def check(what, got, want):
    global wrong, checks
    checks += 1
    if got != want: wrong += 1; print(f'WRONG {what}: {got!r} instead of {want!r}\n{last[-1][:1500]}', flush=True)
def write(path, text): os.makedirs(os.path.dirname(path) or '.', exist_ok=True); open(path, 'w', newline='\n').write(text)
def run(cmd, **k): return subprocess.run(cmd, capture_output=True, text=True, timeout=120, **k)
def sockets(): return glob.glob(lib + '/*.s')
def wait_for(n, seconds=60):
    end = time.time() + seconds
    while time.time() < end and len(sockets()) != n: time.sleep(.05)
    return len(sockets())
def build(files, flags=('-std=c++17', '-O0'), once=True, cwd=None, env=None, extra=(), objdir='o'):
    r = run([cwk, '-v', *(['-once'] if once else []), '-objdir', objdir, '-o', 'app', *extra, '--', *flags, *files], cwd=cwd, env=env)
    last.append(r.stderr)
    r.first = 'layers 1:' in r.stderr and 'cwk: layer 1:' not in r.stderr # a layer was there from the beginning
    return r
def stop(objdir='o', cwd=None): run([cwk, '-stop', '-objdir', objdir], cwd=cwd)
def fresh(objdir='o'): stop(objdir); shutil.rmtree(objdir, ignore_errors=True)
def ours(): return [p for p in os.listdir('/proc') if p.isdigit() and W.encode() in (open(f'/proc/{p}/cmdline', 'rb').read() if os.path.exists(f'/proc/{p}/cmdline') else b'')]

write('a.cc', '#include <map>\n#include <string>\n#include <iostream>\n#include "h.h"\nint main() { std::map<std::string, int> m{{"b", 2}, {"a", 1}}; for (auto &x : m) std::cout << x.first << x.second << " "; std::cout << sum({1, 2, 3}) << std::endl; return 7; }\n')
write('h.h', '#pragma once\n#include <vector>\nint sum(std::vector<int> v);\n')
write('b.cc', '#include "h.h"\n#include <numeric>\nint sum(std::vector<int> v) { return std::accumulate(v.begin(), v.end(), 0); }\n')
want = ('a1 b2 6\n', 7)
def program(cwd='.'): r = run([cwd + '/app']); return r.stdout, r.returncode

r = build(['a.cc', 'b.cc'], once=False); check('first build', (r.returncode, program()), (0, want)); check('process after the first build', wait_for(1), 1); fresh()
for level in ('-O0', '-O2'):
    for once in (True, False):
        for k in range(3):
            fresh(); r = build(['a.cc', 'b.cc'], ('-std=c++17', level), once); check(f'{level} once {once} build {k}', (r.returncode, program()), (0, want))
            if level == '-O0': check(f'it starts from the process, once {once}', r.first, True)
            if not once and level == '-O2' and not k: check('one more for other options', wait_for(2), 2)
# Edits in such a server
fresh(); build(['a.cc', 'b.cc'], once=False)
for k in range(4):
    write('b.cc', open('b.cc').read().replace(f'0) + {k - 1}' if k else '0)', f'0) + {k}')); r = build(['a.cc', 'b.cc'], once=False); check(f'edit {k}', program(), (f'a1 b2 {6 + k}\n', 7))
write('h.h', '#pragma once\n#include <vector>\n#include <set>\nint sum(std::vector<int> v);\ninline int more() { return std::set<int>{1, 1, 2}.size(); }\n')
write('b.cc', '#include "h.h"\nint sum(std::vector<int> v) { return v.size() + more(); }\n'); build(['a.cc', 'b.cc'], once=False); check('a header with another library header', program(), ('a1 b2 5\n', 7))
# Another folder, environment and mask, and what the program does with its options
write('other/m.cc', '#include <iostream>\n#include "own.h"\nint main() { std::cout << OWN << __FILE__ << std::endl; }\n'); write('other/own.h', '#define OWN 5\n'); fresh()
r = build(['m.cc'], cwd='other'); check('another folder', (r.returncode, r.first, run(['other/app']).stdout), (0, True, f'5{W}/other/m.cc\n')); check('its objects', os.path.exists('other/o/0.o'), True)
os.umask(0o077); shutil.rmtree('other/o'); build(['m.cc'], cwd='other'); check('mask', oct(os.stat('other/o/0.o').st_mode & 0o77), '0o0'); os.umask(0o022)
# Errors come out on the stream of the caller
write('e.cc', '#include <vector>\nint main() { std::vector<int> v; v.nothing(); }\n'); r = build(['e.cc']); check('error', (r.returncode, "no member named 'nothing'" in r.stderr), (1, True))
write('u.cc', '#include <vector>\nint gone(); int main() { return gone(); }\n'); r = build(['u.cc']); check('link error', (r.returncode, 'gone' in r.stderr), (1, True))
# A name that the shared headers use for something else, a macro before a header, and headers that the file forgot
write('n.cc', '#include <cstdio>\nstruct vector { int map = 3; }; int string = 4; namespace std2 { int sort() { return 5; } } using namespace std2;\nint main() { vector v; std::printf("%d %d %d\\n", v.map, string, sort()); }\n')
r = build(['n.cc']); check('own names', (r.returncode, program()[0]), (0, '3 4 5\n'))
write('d.cc', '#define _GLIBCXX_DEBUG 1\n#include <vector>\n#include <cstdio>\nint main() { std::printf("%d\\n", int(sizeof(std::vector<int>::iterator) > sizeof(void *))); }\n')
r = build(['d.cc']); check('a macro before a header', (r.returncode, program()[0]), (0, '1\n'))
write('f.cc', 'int main() { std::string s; return s.size(); }\n'); r = build(['f.cc']); check('a forgotten header', (r.returncode, 'std' in r.stderr), (1, True))
# New files get the inodes of deleted ones, also those of headers in memory
for k in range(40):
    if os.path.exists('i.cc'): os.unlink('i.cc')
    write('i.cc', f'#include <cstdio>\nint main() {{ std::printf("%d", {k}); }}\n'); r = build(['i.cc'])
    if (r.returncode, program()[0]) != (0, str(k)): check(f'new file {k}', (r.returncode, program()[0]), (0, str(k)))
fresh('i')
for k in range(30):
    names = ['x.h', 'x.cc', 'y.h', 'y.cc']; names = names[k % 4:] + names[:k % 4]
    for n in names[k % 3:] + names[:k % 3]:
        if os.path.exists(n): os.unlink(n)
    for n in names: write(n, {'x.h': f'#pragma once\ninline int x() {{ int v = {k}; return v; }}\nint y();\n', 'y.h': f'#pragma once\ninline int z() {{ int v = {k * 2}; return v; }}\n',
        'x.cc': f'#include "x.h"\n#include "y.h"\n#include <cstdio>\nint main() {{ std::printf("%d %d %d", x(), y(), {k + 1}); }}\n', 'y.cc': f'#include "y.h"\n#include "x.h"\nint y() {{ return z() + x() + {k * 3}; }}\n'}[n])
    r = build(['x.cc', 'y.cc'], ('-std=c++17', '-O0' if k < 15 else '-O2'), once=False, objdir='i'); check(f'replaced files {k}', (r.returncode, program()[0]), (0, f'{k} {k * 6} {k + 1}'))
fresh('i')
# Many at once
dirs = [f'many{k}' for k in range(8)]
for d in dirs: write(d + '/a.cc', f'#include <iostream>\n#include <map>\nint main() {{ std::map<int, int> m{{{{1, {d[4:]}}}}}; std::cout << m[1] << std::endl; }}\n')
all = [subprocess.Popen([cwk, *(['-once'] if k % 2 else []), '-j', '2', '-objdir', 'o', '-o', 'app', '--', '-std=c++17', '-O0', 'a.cc'], cwd=d, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL) for k, d in enumerate(dirs)]
check('eight at once', [p.wait(120) for p in all], [0] * 8); check('their programs', [run([d + '/app']).stdout for d in dirs], [f'{k}\n' for k in range(8)])
for d in dirs: stop(cwd=d)
# With -once, all ends with the caller
write('slow.cc', '#include <map>\n#include <string>\n' + ''.join(f'long g{k}(std::map<std::string, std::map<int, long>> &m) {{ m["{k}"][{k}] += m.size(); m.erase("{k + 1}"); return m.begin()->second.size() + {k}; }}\n' for k in range(1500)) + 'int main() { std::map<std::string, std::map<int, long>> m; return g1(m) & 1; }\n')
p = subprocess.Popen([cwk, '-once', '-objdir', 'k', '-o', 'app', '--', '-std=c++17', '-O2', W + '/slow.cc'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL); time.sleep(.25); early = p.poll(); p.send_signal(signal.SIGKILL); p.wait(); time.sleep(.5)
busy = [q for q in os.listdir('/proc') if q.isdigit() and os.path.exists(f'/proc/{q}/cwd') and os.readlink(f'/proc/{q}/cwd') == W and int(q) != os.getpid() and b'cwk' in open(f'/proc/{q}/cmdline', 'rb').read()]
check('it was still at work', early, None); check('nothing goes on after a stopped caller', busy, [])
# Headers of an option folder that change, and one that takes the place of a library header
fresh(); flags = ('-std=c++17', '-O0', '-isystem', W + '/sys'); write('sys/lib.h', '#pragma once\n#include <string>\ninline int lib() { return 1; }\n'); write('s.cc', '#include <vector>\n#include <lib.h>\n#include <cstdio>\nint main() { std::printf("%d\\n", lib()); }\n')
before = len(sockets()); build(['s.cc'], flags, False); check('a third', wait_for(before + 1), before + 1); check('lib 1', program()[0], '1\n')
write('sys/lib.h', '#pragma once\n#include <string>\ninline int lib() { return 2; }\n'); fresh(); r = build(['s.cc'], flags); check('lib 2', (r.first, program()[0]), (True, '2\n'))
write('sys/vector', '#pragma once\n#include_next <vector>\n#define OWN_VECTOR 1\n'); write('s.cc', '#include <vector>\n#include <cstdio>\nint main() { std::printf("%d\\n", OWN_VECTOR); }\n'); r = build(['s.cc'], flags); check('a new header in front of one of the library', (r.returncode, program()[0]), (0, '1\n'))
# At most three, and none with 0
for k in range(4): fresh(); build(['a.cc', 'b.cc'], ('-std=c++17', '-O0', f'-DK={k}'), False); time.sleep(1.2)
check('at most three', wait_for(3), 3)
for s in sockets(): os.unlink(s)
fresh(); env = {**os.environ, 'CWK_LIBRARY': '0'}; build(['a.cc', 'b.cc'], once=False, env=env); time.sleep(1.5); check('none with CWK_LIBRARY=0', len(sockets()), 0); fresh()
shutil.rmtree(lib, ignore_errors=True); print(f'{checks} checks, {wrong} wrong'); sys.exit(wrong > 0)
