# Times of Clang, FTLC and cwk for whole projects: from nothing, and from an edit to the linked program.
# Usage: 28-projects.py OUT.json PROJECT_DIR...
#
# A project directory has flags.txt, files.txt, libs.txt and test.sh (which runs the program it is given and prints the
# same each time). Clang gets what a good build system does for it: all threads, only the files that depend on the
# change, and mold as the linker. Every program is tested. Edits are the same for all compilers and are undone after.
# CLANG, FTLC and CWK say where the compilers are, RUNS how often to measure (3), ONLY which of them to use.
import concurrent.futures, json, os, re, shutil, statistics, subprocess, sys, time

out_file, dirs = sys.argv[1], [os.path.abspath(d) for d in sys.argv[2:]]
CLANG, FTLC, CWK = os.environ.get('CLANG', '/root/llvm-rel/bin/clang++'), os.environ.get('FTLC', 'ftlc'), os.environ.get('CWK', 'cwk')
RUNS, JOBS = int(os.environ.get('RUNS', '3')), os.cpu_count()
ONLY = os.environ.get('ONLY', 'clang,ftlc,cwk').split(',')
os.environ['CWK_CACHE'] = ''  # builds from nothing are from nothing
FUNCTION = re.compile(r'^(?!\s|if|for|while|switch|else|do|return|catch|namespace|class|struct|enum|#|//|\}|template|TEST|extern|static inline|constexpr|inline).*\w\(.*\)( const)?( noexcept)? \{$')


def run(cmd, **more):
    t = time.time()
    r = subprocess.run(cmd, capture_output=True, text=True, **more)
    return r.returncode == 0, time.time() - t, r.stdout + r.stderr


class Project:
    def __init__(self, path):
        read = lambda name: open(f'{path}/{name}').read().split() if os.path.exists(f'{path}/{name}') else []
        self.path, self.name = path, os.path.basename(path)
        self.flags, self.files, self.libs = read('flags.txt'), read('files.txt'), read('libs.txt')

    def test(self, program):
        ok, _, text = run(['bash', f'{self.path}/test.sh', program], timeout=120)
        return text if ok else f'failed: {text[-200:]}'


class Clang:
    name = 'clang'

    def __init__(self, p):
        self.p, self.dir, self.app = p, f'{p.path}/o.clang', f'{p.path}/app.clang'

    def clean(self):
        shutil.rmtree(self.dir, ignore_errors=True)
        os.mkdir(self.dir)
        self.deps = {}

    def one(self, i):
        o = f'{self.dir}/{i}.o'
        ok, _, text = run([CLANG, *self.p.flags, '-O0', '-w', '-MMD', '-MF', o + '.d', '-c', '-o', o, self.p.files[i]])
        if ok: self.deps[i] = set(re.sub(r'\\\n', ' ', open(o + '.d').read()).split(':', 1)[1].split())
        return ok, text

    def build(self, changed=None):
        todo = [i for i in range(len(self.p.files)) if changed is None or changed in self.deps[i]]
        t = time.time()
        with concurrent.futures.ThreadPoolExecutor(JOBS) as pool: results = list(pool.map(self.one, todo))
        bad = [text for ok, text in results if not ok]
        if bad: return False, time.time() - t, bad[0]
        ok, _, text = run([CLANG, '-fuse-ld=mold', '-pthread', '-o', self.app, *[f'{self.dir}/{i}.o' for i in range(len(self.p.files))], *self.p.libs])
        return ok, time.time() - t, text

    def stop(self): shutil.rmtree(self.dir, ignore_errors=True)


class Ftlc:
    name = 'ftlc'

    def __init__(self, p): self.p, self.app = p, f'{p.path}/app.ftlc'
    def clean(self): pass
    def build(self, changed=None): return run([FTLC, '-O0', '-w', *self.p.flags, *self.p.files, *self.p.libs, '-o', self.app])
    def stop(self): pass


class Cwk:
    name = 'cwk'

    def __init__(self, p): self.p, self.dir, self.app = p, f'{p.path}/o.cwk', f'{p.path}/app.cwk'
    def stop(self):
        subprocess.run([CWK, '-stop', '-objdir', self.dir], capture_output=True)
        shutil.rmtree(self.dir, ignore_errors=True)
    def clean(self): self.stop()
    def build(self, changed=None):
        return run([CWK, '-objdir', self.dir, '-o', self.app, '--', *self.p.flags, '-O0', '-w', *self.p.files, *self.p.libs])


def edits_for(p, deps):
    """The edits: name, file, function that changes the text of the file for run k."""
    size = {f: os.path.getsize(f) for f in p.files}
    def spot(f):
        lines = open(f, errors='surrogateescape').read().split('\n')
        spots = [i for i, l in enumerate(lines) if FUNCTION.match(l) and i + 1 < len(lines) and not lines[i + 1].startswith('#')]
        return spots[len(spots) // 2] if spots else None
    with_functions = sorted((f for f in p.files if spot(f) is not None), key=size.get)
    big, middle = with_functions[-1], with_functions[len(with_functions) // 2]
    def body(f):
        i = spot(f)
        def change(text, k):
            lines = text.split('\n')
            lines[i] += f' volatile int edit = {k}; (void)edit;'
            return '\n'.join(lines)
        return change
    def add(text, k): return text + f'\nint added_function_{k}() {{ return {k}; }}\n'
    # The project header that most files depend on, and one that a tenth of them do.
    root = os.path.commonpath([os.path.dirname(f) for f in p.files])
    users = {}
    for d in deps.values():
        for h in d:
            if h.startswith(root) and h.endswith(('.h', '.hpp', '.hh')): users[h] = users.get(h, 0) + 1
    def guarded(h): return re.search(r'^#\s*(pragma once|endif)', open(h, errors='surrogateescape').read(), re.M)
    ranked = sorted((h for h in users if guarded(h)), key=lambda h: (users[h], h))
    widest = ranked[-1]; tenth = min(ranked, key=lambda h: (abs(users[h] - len(p.files) / 10), h))
    def declare(text, k):
        at = text.rindex('#endif') if not re.search(r'^#\s*pragma once', text, re.M) else len(text)
        return text[:at] + f'\ninline int added_inline_{k}() {{ return {k}; }}\n' + text[at:]
    return [('function body, largest file', big, body(big), 1), ('function body, middle file', middle, body(middle), 1),
            ('new function, largest file', big, add, 1),
            ('new inline function in a header', tenth, declare, users[tenth]), ('new inline function in the most used header', widest, declare, users[widest])]


results = {}
for path in dirs:
    p = Project(path); print(f'== {p.name}: {len(p.files)} files', flush=True); r = results[p.name] = {'files': len(p.files), 'times': {}}
    tools = [c(p) for c in (Clang, Ftlc, Cwk)]
    expected, deps = None, None
    for tool in tools:
        if tool.name not in ONLY and tool.name != 'clang': continue
        times = []
        for _ in range(RUNS):
            tool.clean(); ok, t, text = tool.build()
            if not ok: break
            times.append(t)
        if not ok:
            reason = next((l for l in text.splitlines() if 'error' in l.lower()), text[-200:]).strip()[:300]
            r['times'][tool.name] = {'error': reason}; print(f'{tool.name:6} does not build it: {reason}', flush=True); tool.stop(); continue
        answer = p.test(tool.app); expected = expected or answer; deps = deps or tool.deps
        mine = r['times'][tool.name] = {'from nothing': times, 'right': answer == expected}
        print(f'{tool.name:6} from nothing {statistics.median(times):6.2f} s ({", ".join("%.2f" % t for t in times)}), program {"right" if answer == expected else "WRONG"}', flush=True)
        if tool.name == 'cwk': time.sleep(5)
        for name, file, change, n in edits_for(p, deps):
            text = open(file, errors='surrogateescape', newline='').read(); times = []; right = True
            try:
                for k in range(1, RUNS + 1):
                    open(file, 'w', errors='surrogateescape', newline='').write(change(text, k))
                    ok, t, log = tool.build(file)
                    if not ok: print('   ', log[-400:]); break
                    times.append(t); right &= p.test(tool.app) == expected
                    if tool.name == 'cwk': time.sleep(1.5)
            finally: open(file, 'w', errors='surrogateescape', newline='').write(text)
            back, _, _ = tool.build(file); right &= back and p.test(tool.app) == expected
            if tool.name == 'cwk': time.sleep(2)
            mine[name] = {'times': times, 'right': right, 'file': os.path.relpath(file, os.path.dirname(p.files[0])), 'users': n}
            print(f'{tool.name:6} {name}: {statistics.median(times) if times else float("nan"):.2f} s, {"right" if right and ok else "WRONG"} ({os.path.basename(file)}, {n} files depend on it)', flush=True)
        tool.stop()
    json.dump(results, open(out_file, 'w'), indent=1)
