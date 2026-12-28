# Edits of function bodies in source files. cwk compiles only those functions at first (src/part.h). Is the program right
# at once, and the same as a build from nothing after the confirmation? Usage: 25-parts.py CWK SEED COUNT [FILE...]
import os, random, re, shutil, subprocess, sys, time
os.environ['CWK_CACHE'] = '' # builds from nothing are from nothing
cwk, seed, count, only = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4:]
W = '/root/w'; os.chdir(W); O = f'op{seed}'; R = f'/root/src/rocksdb-part{seed}/'
os.environ['CWK_COMPARABLE'] = '1' # the same back end for all functions
subprocess.run([cwk, '-stop', '-objdir', O]); shutil.rmtree(O, ignore_errors=True); shutil.rmtree(R, ignore_errors=True)
shutil.copytree('/root/src/rocksdb', R, symlinks=True, ignore=shutil.ignore_patterns('.git'))
flags, files = (re.sub(r'/root/src/rocksdb(?=/|\s|$)', R[:-1], open(f).read()).split() for f in ('fl.txt', 'src.txt'))
def build():
    t = time.time(); r = subprocess.run([cwk, '-v', '-objdir', O, '-o', f'app.{O}', '--', *flags, '-O0', '-w', *files], capture_output=True, text=True)
    return r.returncode, time.time() - t, r.stderr
def confirmed(): return sum('cancelled' not in l and 'more to compile' not in l for l in open(O + '/confirm.log')) if os.path.exists(O + '/confirm.log') else 0
def settle(before):
    for _ in range(200):
        if confirmed() > before: return time.sleep(.1)
        time.sleep(.05)
    print('   no confirmation', flush=True)
def run():
    r = subprocess.run([f'./app.{O}', f'/tmp/db.{O}', '20000'], capture_output=True, text=True, timeout=60)
    m = re.search(r'found \d+ hash \w+', r.stdout + r.stderr); return m[0] if m else f'exit {r.returncode}', (r.stdout + r.stderr).count('cwk-edit')
code, t, log = build(); print(f'first build {t:.1f} s, exit {code}, {run()[0]}', flush=True); right = run()[0]; time.sleep(5); random.seed(seed)
FUNCTION = re.compile(r'^\s*(?!\s|if|for|while|switch|else|do|return|catch|namespace|class|struct|enum|#|//|\}|template|TEST|extern).*\w\(.*\)( const)?( noexcept)?( override)? \{$')
times = {'part': [], 'whole': [], 'comments': []}; bad = 0; why = {}
for n in range(count):
    f = R + random.choice(only) if only else random.choice(files); text = open(f).read(); lines = text.split('\n')
    spots = [i for i, l in enumerate(lines) if FUNCTION.match(l)]
    if not spots: continue
    i = random.choice(spots); lines[i] += ' static int cwk_n = 0; if (cwk_n++ == 0) fprintf(stderr, "cwk-edit\\n");' if 'cstdio' in text or 'stdio.h' in text or 'port/port.h' in text else ' volatile int cwk_v = 1; (void)cwk_v;'
    if n % 4 == 3: lines[i + 1:i + 1] = ['  // several', '  // lines']
    [os.unlink(f'{O}/{files.index(f)}.{x}.o') for x in ('part', 'old') if os.path.exists(f'{O}/{files.index(f)}.{x}.o')]; before = confirmed(); open(f, 'w', newline='\n').write('\n'.join(lines)); code, t, log = build(); answer, seen = run() if not code else ('did not compile', 0)
    kind = 'whole' if 'again, the whole file' in log or not os.path.exists(f'{O}/{files.index(f)}.part.o') or 'do not link' in log or code else 'part'; times[kind].append(t); reason = re.search(r'cwk: the whole file: (.*)|(do not link)', log); reason = (reason[1] or reason[2]) if reason else ''
    if kind == 'whole' and not reason: reason = 'unknown: ' + ' '.join(l for l in log.splitlines() if not l.startswith('cwk:   last'))[:300]
    if reason: why[reason] = why.get(reason, 0) + 1
    wrong = not code and answer != right; bad += wrong
    print(f'{"WRONG" if wrong else "right" if not code else "error"} {kind:5} {t:5.2f} s {f[len(R):]}:{i + 1} {lines[i][:60]} {"ran " if seen else ""}{reason} {answer if wrong or code else ""}', flush=True)
    if code: print('\n'.join([l for l in log.splitlines() if 'error' in l][:4]), flush=True)
    settle(before) if not code else 0
    if not code and (a := run()[0]) != right: bad += 1; print('   WRONG after the confirmation:', a, flush=True)
    # back: the same way, before and after it is confirmed
    [os.unlink(f'{O}/{files.index(f)}.{x}.o') for x in ('part', 'old') if os.path.exists(f'{O}/{files.index(f)}.{x}.o')]; before = confirmed(); open(f, 'w', newline='\n').write(text); code, t, log = build(); a = run()[0]
    if code or a != right: bad += 1; print('   WRONG after going back:', code, a, log[-300:], flush=True)
    settle(before)
print('LINK FAILED' if 'LINK FAILED' in open(O + '/confirm.log').read() else 'all confirmed'); med = lambda v: f'{len(v)}, median {sorted(v)[len(v) // 2]:.2f} s, longest {max(v):.2f} s' if v else '0'
print(f'{bad} wrong; part: {med(times["part"])}; whole: {med(times["whole"])}; {why}')
# Is every object the same as from nothing?
subprocess.run([cwk, '-stop', '-objdir', O]); subprocess.run([cwk, '-once', '-objdir', O + 'n', '-o', f'app.{O}', '--', *flags, '-O0', '-w', *files], capture_output=True)
r = subprocess.run(f'OBJCHECK_ALL=1 /root/bin/objcheck {O} {O}n {len(files)} | python3 /root/cw/bench/objsame.py {O} {O}n {len(files)}', shell=True, capture_output=True, text=True); print(r.stdout[:700])
[shutil.rmtree(x, ignore_errors=True) for x in (O, O + 'n', R)]
