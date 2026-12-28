# Edits headers while the files of the edit before still compile in the background. In the end everything is as it was,
# so the objects must be, too. Usage: 21-fast-edits.py CWK SEED COUNT
import os, random, re, shutil, subprocess, sys, time
os.environ['CWK_CACHE'] = '' # builds from nothing are from nothing
cwk, seed, count = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]); os.chdir('/root/w')
NAME = f'{seed}{os.environ.get("NAME", "")}' # so that several can run
R, O = f'/root/w/rf{NAME}/', f'of{NAME}'; ORIGINAL = '/root/src/rocksdb/'
shutil.rmtree(R, ignore_errors=True); shutil.copytree(ORIGINAL, R, ignore=shutil.ignore_patterns('.git'))
flags = open('fl.txt').read().replace(ORIGINAL, R).replace(ORIGINAL[:-1], R[:-1]).split(); files = open('src.txt').read().replace(ORIGINAL, R).split()
def build():
    if os.path.exists(f'app.{O}'): os.remove(f'app.{O}')
    t = time.time(); r = subprocess.run([cwk, '-v', '-objdir', O, '-o', f'app.{O}', '--', *flags, '-O0', '-w', *files], capture_output=True, text=True)
    return r.returncode, time.time() - t, r.stderr
def log(): return open(O + '/confirm.log').read().splitlines() if os.path.exists(O + '/confirm.log') else []
def done(): return sum('cancelled' not in l and 'more to compile' not in l for l in log())
def idle(l): # call it right after a build
    n = done()
    if 'files wait' not in l: return True
    for _ in range(600):
        if done() > n: return True
        time.sleep(.1)
    return False
def compare(name, a, b): # by instruction: with CWK_COMPARABLE=1 nothing may differ
    r = subprocess.run(['/root/bin/objcheck', a, b, str(len(files))], capture_output=True, text=True, env={**os.environ, 'OBJCHECK_ALL': '1'}).stdout
    same = subprocess.run([sys.executable, os.path.dirname(os.path.abspath(__file__)) + '/objsame.py', a, b, str(len(files))], input=r, capture_output=True, text=True)
    print(name + ':\n' + '\n'.join(l for l in r.splitlines() if 'gone' in l or 'shared and' in l) + '\n' + (same.stdout + same.stderr)[:1500], flush=True)
def snap(name):
    shutil.rmtree(name, ignore_errors=True); os.mkdir(name)
    for i in range(len(files)): shutil.copy(f'{O}/{i}.o', f'{name}/{i}.o')
subprocess.run([cwk, '-stop', '-objdir', O]); shutil.rmtree(O, ignore_errors=True); random.seed(seed)
code, t, _ = build(); print(f'first build {t:.1f} s, exit {code}', flush=True); time.sleep(5)
EDITS = [('util/fastrange.h', 43), ('include/rocksdb/metadata.h', 99), ('util/coding.h', 130), ('db/version_set.h', 0), ('include/rocksdb/slice.h', 0)]
BODY = re.compile(r'^\s+(?!if|for|while|switch|else|do|return|catch).*\w\(.*\)( const)?( noexcept)? \{$')
def edit(path, line, on):
    lines = open(ORIGINAL + path).read().split('\n'); i = line - 1 if line else [k for k, l in enumerate(lines) if BODY.match(l)][3]
    lines[i] += ' // x' if not on else ' { volatile int cwk_v = 1; (void)cwk_v; }'; open(R + path, 'w', newline='\n').write('\n'.join(lines))
for e in EDITS: edit(*e, False)
code, _, l = build(); print('comments: exit', code, 'idle' if idle(l) else 'NOT IDLE'); time.sleep(1)
snap('first' + O)
def run(): return subprocess.run([f'./app.{O}', f'/root/w/db{NAME}', '20000'], capture_output=True, text=True)
def found(r): return re.findall(r'found .*', r.stdout) # the other line has times
right = found(run()); print('the program says', right)
def trace(n, path, on, l): # every copy of ToStringView, and whether it has the inserted statement
    name = '_ZNK7rocksdb5Slice12ToStringViewEv'; found = []
    for i in range(len(files)):
        if name.encode() not in open(f'{O}/{i}.o', 'rb').read(): continue
        if not re.search(r' [TWV] ' + name + '$', subprocess.run(['nm', f'{O}/{i}.o'], capture_output=True, text=True).stdout, re.M): continue
        d = subprocess.run(['/root/llvm-rel/bin/llvm-objdump', '-d', '--no-show-raw-insn', '--disassemble-symbols=' + name, f'{O}/{i}.o'], capture_output=True, text=True).stdout
        found.append(f'{i}:{"edited" if "$0x1, -" in d else "plain"}')
    print(n, path, 'on' if on else 'off', '| slice', 'on' if globals()['on'][4] else 'off', '| copies', *found, '|', ' '.join(re.findall(r'\d+ of \d+ files compiled|\d+ files wait|layer \d+ .*changed', l)), '| log', log()[-1:], flush=True)
def keep_bad(n): # its objects and program
    b = f'bad{NAME}.{n}'; shutil.rmtree(b, ignore_errors=True); os.mkdir(b); [os.link(f'{O}/{f}', f'{b}/{f}') for f in os.listdir(O) if f.endswith(('.o', '.log', '.text', 'state'))]
    if os.path.exists(f'app.{O}'): shutil.copy(f'app.{O}', b + '/app')
on = [False] * len(EDITS); bad = 0; times = []; again = 0
for n in range(count):
    k = random.randrange(len(EDITS)); on[k] = not on[k]; edit(*EDITS[k], on[k]); code, t, l = build(); times.append(t)
    ran = run() if not code else None
    if code or ran.returncode or found(ran) != right: bad += 1; print(f'BAD edit {n}: {EDITS[k][0]}, exit {code}, program {ran and ran.returncode}: {ran and (ran.stdout + ran.stderr)[-300:]}\n' + l[-600:], flush=True); keep_bad(n)
    if os.environ.get('TRACE'): trace(n, EDITS[k][0], on[k], l)
    again += 'undefined symbol' in l; time.sleep(random.choice([0, .3, .8, 1.5, 2.5]))
for e in EDITS: edit(*e, False)
code, _, l = build(); snap('answer' + O); print(f'{count} edits, {bad} bad, {again} linked twice, median {sorted(times)[count // 2]:.2f} s, longest {max(times):.2f} s; cancelled {sum("cancelled" in l for l in log())}; last build exit {code},', 'idle' if idle(l) else 'NOT IDLE'); time.sleep(1)
compare('answer of the last build, against the confirmed one', 'answer' + O, O); compare('first build, against the confirmed one', 'first' + O, O)
print('LINK FAILED' if any('LINK FAILED' in l for l in log()) else '')
if os.environ.get('TRACE'): trace(-1, 'end', False, '')
for path, line in EDITS: print('  edited:', path, [l.strip() for l in open(ORIGINAL + path).read().split('\n')][line - 1] if line else [l.strip() for l in open(ORIGINAL + path).read().split('\n') if BODY.match(l)][3])
if os.environ.get('KEEP'): subprocess.run([cwk, '-stop', '-objdir', O]); sys.exit()
subprocess.run([cwk, '-stop', '-objdir', O]); [shutil.rmtree(x, ignore_errors=True) for x in ('first' + O, 'answer' + O, O, R, f'/root/w/db{NAME}')]; os.remove(f'app.{O}')
