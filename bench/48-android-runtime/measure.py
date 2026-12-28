# measure.py DIR LEVEL [clang] [cwk]: dex2oat, the compiler of the Android runtime, from nothing and after edits: time, and the most memory of all processes together. First run prepare.sh DIR
# Memory is the anonymous and shared memory of the whole container, so pages that several processes share count once. The page cache is left out
import os, re, shutil, signal, subprocess, sys, threading, time
D, level, who = os.path.realpath(sys.argv[1]), sys.argv[2], sys.argv[3:] or ['clang', 'cwk']; R, G, W = D + '/sources', D + '/generated', D + '/out'; os.environ['CWK_CACHE'] = ''; J = os.environ.get('J', str(os.cpu_count()))
LLVM, CWK = os.environ['LLVM'], os.environ.get('CWK', 'cwk'); CLANG = LLVM + '/bin/clang'; os.makedirs(W, exist_ok=True); os.chdir(R)
flags = open(G + '/flags.txt').read().split() + ['-w', '-Wno-invalid-constexpr', '-fPIE', level]; files = open(G + '/files.txt').read().split() + [G + '/rustc_demangle.c']
LIBS = ['-nostdlib++', f'-L{LLVM}/lib/x86_64-unknown-linux-gnu', '-lc++', '-lc++abi', '-lcrypto', '-lzstd', '-lcap', '-ldl', '-lpthread']; std = lambda f: ['-std=gnu17'] if f.endswith('.c') else ['-std=gnu++23']
asm = []
for s in open(G + '/asm.txt').read().split():
    o = f'{W}/{os.path.basename(s)}.o'; asm.append(o); r = subprocess.run([CLANG, *flags, '-c', s, '-o', o], capture_output=True, text=True)
    if r.returncode: print('assembler', s, r.stderr[:600])
def memory():
    t = open('/sys/fs/cgroup/memory.stat').read(); return sum(int(re.search(rf'^{k} (\d+)', t, re.M)[1]) for k in ('anon', 'shmem')) / 2 ** 30
class Watch:
    def __enter__(self):
        self.base = memory(); self.peak = 0; self.on = True; self.t = threading.Thread(target=self.run); self.t.start(); self.began = time.time(); return self
    def run(self):
        while self.on: self.peak = max(self.peak, memory()); time.sleep(.02)
    def __exit__(self, *a): self.time = time.time() - self.began; self.on = False; self.t.join()
obj = lambda f: f'{W}/clang/' + f.replace('/', '_') + '.o'
def clang(edited=None):
    os.makedirs(W + '/clang', exist_ok=True)
    some = users[edited] if edited else files
    r = subprocess.run(['xargs', '-P', J, '-L1', CLANG], input='\n'.join(' '.join([*(f"'{x}'" if '"' in x or '(' in x else x for x in std(f) + flags), '-MD', '-c', f, '-o', obj(f)]) for f in some), text=True, capture_output=True)
    if r.returncode: return len(some), r
    return len(some), subprocess.run([CLANG + '++', '-fuse-ld=mold', '-o', W + '/dex2oat-clang', *map(obj, files), *asm, *LIBS], capture_output=True, text=True)
def cwk(edited=None):
    r = subprocess.run([CWK, '-v', '-j', J, '-objdir', W + '/cwk', '-o', W + '/dex2oat-cwk', '--', '-std=gnu17', '-std=gnu++23', *flags, *files, *asm, *LIBS], capture_output=True, text=True); open(f'{W}/log{level}', 'a').write(f'== {edited}\n' + r.stderr)
    n = re.findall(r'(\d+) of \d+ files compiled', r.stderr); return int(n[-1]) if n else 0, r
BUILD = {'clang': clang, 'cwk': cwk}; bench = lambda n: subprocess.run([W + '/dex2oat-' + n, '--help'], capture_output=True, text=True, env={'LD_LIBRARY_PATH': LLVM + '/lib/x86_64-unknown-linux-gnu', 'ANDROID_ROOT': '/tmp', 'ANDROID_ART_ROOT': '/tmp', 'ANDROID_DATA': '/tmp', 'ANDROID_I18N_ROOT': '/tmp', 'ANDROID_TZDATA_ROOT': '/tmp'})
def show(n, what, w, count, r):
    print(f'{n:6} {level} {what:28} {w.time:7.2f} s  {w.peak - w.base:6.2f} GB more, {w.peak:6.2f} GB in all  {count} files' + (f'  exit {r.returncode}: {(r.stderr + r.stdout)[-1500:]}' if r.returncode else ''), flush=True)
EDITS = [('source file', 'art/compiler/optimizing/instruction_simplifier.cc', r'(void InstructionSimplifierVisitor::VisitSelect\(HSelect\* select\) \{)'), ('header of the compiler', 'art/compiler/optimizing/nodes.h', r'(void RemoveInstruction\(HInstruction\* instruction[^)]*\) \{|bool IsLoopHeader\(\) const \{|bool IsEntryBlock\(\) const \{)'), ('header of all files', 'art/libartbase/base/bit_utils.h', r'(constexpr int CLZ\(T x\) \{|inline JAVASTYLE_CTZ[^{]*\{|constexpr T RoundUp\([^)]*\) \{)')]
print(f'{len(files)} files, {len(asm)} assembler, {level}', flush=True)
if 'cwk' in who: open(f'{W}/log{level}', 'w').close()
subprocess.run([CWK, '-stop', '-objdir', W + '/cwk'], capture_output=True); time.sleep(3); idle = memory()
for n in who:
    shutil.rmtree(f'{W}/{n}', ignore_errors=True); time.sleep(1)
    with Watch() as w: count, r = BUILD[n]()
    show(n, 'from nothing', w, count, r)
    if r.returncode: who = [x for x in who if x != n]; continue
    out = bench(n); print(f'{n} program: exit {out.returncode}, {len(out.stdout + out.stderr)} bytes, {abs(hash(out.stdout + out.stderr)) % 10 ** 6}', flush=True)
    if n == 'clang' and os.environ.get('EDITS', '1') == '1': shutil.rmtree(W + '/clang.base', ignore_errors=True); subprocess.run(['cp', '-al', W + '/clang', W + '/clang.base']) # what Clang writes replaces a file, so these stay
    time.sleep(6); print(f'{n} keeps {memory() - idle:.2f} GB between builds', flush=True)
# What Ninja would find in its log at once: the files to compile after an edit. Not part of the times
users = {}
if 'clang' in who:
    real = {}; known = lambda x: real.setdefault(x, None) or real.__setitem__(x, os.path.realpath(x)) or real[x]
    lists = {f: {known(x) for x in open(obj(f)[:-1] + 'd').read().replace('\\\n', ' ').split()[1:]} for f in files}
    users = {path: [f for f in files if os.path.realpath(path) in lists[f]] for _, path, _ in EDITS}
k = 0
for what, path, new in EDITS if os.environ.get('EDITS', '1') == '1' else []:
    old = open(path, newline='').read()
    for turn in range(3):
        k += 1; text, c = re.subn(new, lambda m: m[1] + (f' if (__builtin_expect(__LINE__ == {k + 100000}, 0)) __builtin_trap();' if 'constexpr' in m[1] else f' static volatile int cwk_{k} = {k}; (void)cwk_{k};'), old, count=1); assert c == 1, path
        open(path, 'w', newline='').write(text)
        for n in who:
            if n == 'clang' and turn: continue
            with Watch() as w: count, r = BUILD[n](path)
            show(n, what, w, count, r)
        time.sleep(4)
    open(path, 'w', newline='').write(old)
    if 'cwk' in who: BUILD['cwk'](path)
    if 'clang' in who: shutil.rmtree(W + '/clang'); subprocess.run(['cp', '-al', W + '/clang.base', W + '/clang'])
    time.sleep(4)
if 'cwk' in who: print(f'cwk keeps {memory() - idle:.2f} GB after the edits'); subprocess.run([CWK, '-stop', '-objdir', W + '/cwk'], capture_output=True); print('after the edits:', {n: len(bench(n).stdout) for n in who})
