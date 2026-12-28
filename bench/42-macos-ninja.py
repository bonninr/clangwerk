# The tests of the Ninja project on macOS, built by cwk and by the Clang of the system with Ninja as its build tool
# Usage: 42-macos-ninja.py DIR [RUNS]. DIR has the sources of Ninja and GoogleTest, which are fetched if they are not there
# Environment: CWK, CLANG
import glob, os, re, shutil, statistics, subprocess, sys, time

base, runs = os.path.abspath(sys.argv[1]), int(sys.argv[2]) if len(sys.argv) > 2 else 5
CWK, CLANG = os.environ.get('CWK', 'cwk'), os.environ.get('CLANG', 'clang++')
os.environ['CWK_CACHE'] = ''  # builds from nothing are from nothing
os.makedirs(base, exist_ok=True); os.chdir(base)
for name, url, tag in (('ninja', 'https://github.com/ninja-build/ninja', 'v1.13.2'), ('googletest', 'https://github.com/google/googletest', 'v1.17.0')):
    if not os.path.exists(name): subprocess.run(['git', '-c', 'advice.detachedHead=false', 'clone', '-q', '--depth', '1', '--branch', tag, url], check=True)

left_out = re.compile(r'win32|perftest|bench|\.in\.cc|/browse\.cc|/ninja\.cc|includes_normalize|msvc_helper|getopt|minidump|status_test')
files = sorted(f for f in glob.glob('ninja/src/*.cc') if not left_out.search(f)) + ['googletest/googletest/src/gtest-all.cc']
flags = ['-std=c++17', '-O0', '-w', '-Ininja/src', '-Igoogletest/googletest/include', '-Igoogletest/googletest']


def run(cmd):
    t = time.time(); r = subprocess.run(cmd, capture_output=True, text=True); return time.time() - t, r.returncode, r.stdout + r.stderr


class Clang:
    name, app = 'clang++ with ninja', './app.clang'

    def __init__(self):
        objects = [f'o.clang/{i}.o' for i in range(len(files))]
        with open('build.ninja', 'w') as f:
            f.write(f'rule cc\n  command = {CLANG} {" ".join(flags)} -MMD -MF $out.d -c $in -o $out\n  depfile = $out.d\n  deps = gcc\nrule link\n  command = {CLANG} -o $out $in\n')
            f.write(''.join(f'build {o}: cc {s}\n' for o, s in zip(objects, files)) + f'build app.clang: link {" ".join(objects)}\n')

    def clean(self):
        for f in ('o.clang', '.ninja_deps', '.ninja_log', 'app.clang'): shutil.rmtree(f, ignore_errors=True); os.path.exists(f) and os.remove(f)

    def build(self): return run(['ninja'])
    def settle(self): pass


class Cwk:
    name, app = 'cwk', './app.cwk'
    def stop(self): run([CWK, '-stop', '-objdir', 'o.cwk'])
    def clean(self): self.stop(); shutil.rmtree('o.cwk', ignore_errors=True)
    def build(self): return run([CWK, '-v', '-objdir', 'o.cwk', '-o', 'app.cwk', '--', *flags, *files])
    def settle(self): time.sleep(4)  # what compiles after the answer


def test(app):
    _, code, text = run([app]); return code, re.findall(r'\[  PASSED  \] (\d+) tests', text), [l for l in text.splitlines() if 'FAILED' in l]


edits = [  # name, file, before, after. Each one changes and then restores the text
    ('function in a source', 'ninja/src/graph.cc', 'bool Node::Stat(DiskInterface* disk_interface, string* err) {', ' volatile int more = 1; (void)more;'),
    ('function in a header', 'ninja/src/graph.h', 'bool dirty() const {', ' volatile int more = 1; (void)more;'),
    ('member in a header', 'ninja/src/graph.h', 'struct Edge {', ' int more_ = 3;'),
]
bad = 0; print(f'{len(files)} files, {os.cpu_count()} threads, {runs} runs')
for tool in (Clang(), Cwk()):
    rows = {}
    def build(what):
        global bad
        t, code, text = tool.build(); rows.setdefault(what, []).append(t)
        if code: bad = 1; print(f'WRONG: {tool.name}, {what} does not build: {text[-1500:]}')
        return text
    for _ in range(runs):
        tool.clean(); text = build('full build')
    if tool.name == 'cwk': print(text)
    result = test(tool.app); print(f'{tool.name}: exit {result[0]}, {result[1]} tests passed, {result[2]}'); bad |= result[0] != 0
    tool.settle()
    for what, path, before, after in edits:
        original = open(path).read()
        if before not in original: print(f'no such text in {path}: {before}'); bad = 1; continue
        for k in range(runs):
            open(path, 'w').write(original.replace(before, before + after.replace('1', str(k + 1)).replace('3', str(k + 3)), 1)); text = build(what)
            now = test(tool.app)
            if now != result: bad = 1; print(f'WRONG: {tool.name}, {what}: {now}')
            tool.settle()
        if tool.name == 'cwk': print(text)
        open(path, 'w').write(original); tool.build(); tool.settle()
    for _ in range(runs): build('nothing changed')
    for what, times in rows.items(): print(f'{tool.name:20} {what:22} {statistics.median(times):7.2f} s   ({min(times):.2f} to {max(times):.2f})')
    if tool.name == 'cwk': tool.stop()
sys.exit(bad)
