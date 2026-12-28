# Random edits to random headers. After each one: is the program that cwk links at once the same as the one after it has
# compiled every file that depends on the header? Usage: 17-random-edits.py CWK SEED COUNT [SECONDS]
import os, random, re, shutil, subprocess, sys, time
os.environ['CWK_CACHE'] = '' # builds from nothing are from nothing
cwk, seed, count = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]); limit = time.time() + float(sys.argv[4]) if len(sys.argv) > 4 else 1e18
W = '/root/w'; os.chdir(W); O = f'or{seed}'; R = f'/root/src/rocksdb-seed{seed}/' # its own sources, so that several can run
shutil.rmtree(R, ignore_errors=True); shutil.copytree('/root/src/rocksdb', R, symlinks=True, ignore=shutil.ignore_patterns('.git'))
flags, files = (re.sub(r'/root/src/rocksdb(?=/|\s|$)', R[:-1], open(f).read()).split() for f in ('fl.txt', 'src.txt'))
def build(*extra):
    t = time.time(); r = subprocess.run([cwk, '-v', *extra, '-objdir', O, '-o', f'app.{O}', '--', *flags, '-O0', '-w', *files], capture_output=True, text=True)
    return r.returncode, time.time() - t, r.stderr
def confirmed(): return sum('cancelled' not in l and 'more to compile' not in l for l in open(O + '/confirm.log')) if os.path.exists(O + '/confirm.log') else 0
def settle(log, before):
    if 'wait until' not in log: return
    for _ in range(300):
        if confirmed() > before: return time.sleep(.2)
        time.sleep(.1)
    global stuck; stuck += 1; print('  no confirmation seen', flush=True)
stuck = 0
def link_failed(): return 'LINK FAILED' in open(O + '/confirm.log').read() if os.path.exists(O + '/confirm.log') else False
def snap(name):
    shutil.rmtree(name, ignore_errors=True); os.mkdir(name)
    for i in range(len(files)): os.link(f'{O}/{i}.o', f'{name}/{i}.o')
def check(a):
    r = subprocess.run(['/root/bin/objcheck', a, O, str(len(files))] + ([a + '.front'] if a.startswith('new') else []), capture_output=True, text=True); return r.returncode, r.stdout
subprocess.run([cwk, '-stop', '-objdir', O]); shutil.rmtree(O, ignore_errors=True)
code, t, log = build(); print(f'first build {t:.1f} s, exit {code}', flush=True)
deps = [l.split(' ', 4)[4] for l in open(O + '/state').read().splitlines() if l.startswith('P ')] if os.path.exists(O + '/state') else []
for _ in range(50):
    if deps: break
    time.sleep(.2); deps = [l.split(' ', 4)[4] for l in open(O + '/state').read().splitlines() if l.startswith('P ')] if os.path.exists(O + '/state') else []
headers = sorted(p for p in deps if p.startswith(R) and p.endswith('.h') and 'gtest' not in p and 'third-party' not in p)
time.sleep(5); random.seed(seed); done = wrong = small = failed = 0; rows = []
FUNCTION = re.compile(r'^\s+(?!if|for|while|switch|else|do|return|catch|namespace|class|struct|enum|#|//|\}).*\w\(.*\)( const)?( noexcept)?( override)?( :.*)? \{$')
MEMBER = re.compile(r'^  (?!return|using|typedef|friend|static|delete|goto|break|throw)[A-Za-z_][\w:<>*&, ]* \w+_( = [^;(]+)?;$')
only = os.environ.get('ONLY', '').split(',') if os.environ.get('ONLY') else None # path:line:kind,...
while done < count and time.time() < limit and only != []:
    if only: path, line, kind = only.pop(0).split(':'); h = R + path
    else: h = random.choice(headers)
    text = open(h).read(); lines = text.split('\n'); kind = kind if only is not None else random.choice(['body', 'member', 'method'])
    spots = [i for i, l in enumerate(lines) if (FUNCTION if kind == 'body' else MEMBER).match(l)]
    if not spots: continue
    i = int(line) - 1 if only is not None else random.choice(spots); add = {'body': ' { volatile int cwk_v = 1; (void)cwk_v; }', 'member': ' int cwk_member = 3;', 'method': ' int cwk_method() const { return 3; }'}[kind]
    # First a comment, so that the header is in its last layer. The order of headers can change code without changing
    # what it does: Clang leaves out an exception guard if it has already seen that the called function cannot throw.
    before = confirmed(); open(h, 'w', newline='\n').write('\n'.join(lines[:i] + [lines[i] + ' // x'] + lines[i + 1:])); _, _, log = build(); settle(log, before); time.sleep(1.5)
    snap('old' + O); before = confirmed(); lines[i] += add; stat = os.stat(h); open(h, 'w', newline='\n').write('\n'.join(lines))
    try:
        code, t, log = build(); n = re.search(r'(\d+) of \d+ files compiled', log); n = int(n[1]) if n else 0; later = re.search(r'(\d+) files wait', log); later = int(later[1]) if later else 0
        where = f'{h[len(R):]}:{i + 1} {lines[i].strip()[:90]}'
        if code: failed += 1; print(f'-- does not compile: {kind} {where}', flush=True)
        else:
            snap('new' + O); open('new' + O + '.front', 'w').write((re.search(r'linked first:(.*)', log) or ['', ''])[1]); settle(log, before); bad, out = check('new' + O); changed, _ = check('old' + O); bad = bad or link_failed(); done += 1; wrong += bad; small += n < 32; rows.append((kind, n, n + later, t))
            why = re.search(r'everyone: (.*)', log)
            print(f'{"WRONG" if bad else "right"} {kind:6} {n:3} of {n + later:3} files, {t:5.2f} s, {"changes" if changed else "does not change"} the program: {where}' + (f'\n        everyone: {why[1][:230]}' if why and n > 32 else '') + ('\n' + out if bad else ''), flush=True)
    finally:
        open(h, 'w', newline='\n').write(text); before = confirmed(); _, _, log = build(); settle(log, before); time.sleep(1)
subprocess.run([cwk, '-stop', '-objdir', O]); [shutil.rmtree(x, ignore_errors=True) for x in ('old' + O, 'new' + O, O, R)]
med = lambda v: sorted(v)[len(v) // 2] if v else None
print(f'{done} edits, {wrong} wrong, {failed} did not compile, {small} with under 32 files, {stuck} without confirmation')
for k in ('body', 'method', 'member'):
    r = [x for x in rows if x[0] == k]; r and print(f'  {k}: {len(r)} edits, median {med([x[1] for x in r])} of {med([x[2] for x in r])} files, median {med([x[3] for x in r]):.2f} s, longest {max(x[3] for x in r):.2f} s')
