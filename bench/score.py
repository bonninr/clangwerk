# One table for each version: what is right, how fast it is, and how far each time is from the goal
# On the test machine: score.py run CWK NAME [checks|edits|builds ...]    all three by default, results in /root/w/scores/NAME.tsv
#                      FTLC=/root/bin/ftlc FTLC_NAME=FTLC-0.5.0 score.py run CWK NAME turns      all three compilers in turns, results in turns-NAME.tsv
#                      score.py table LEDGER NAME FTLC CLANG          the same for the README, in Markdown
#                      score.py run ftlc 'FTLC 0.5.0' edits builds       the same with FTLC, or with clang 'Clang 23.1.8'
# Anywhere:            score.py show LEDGER NAME [OLD]                    NAME next to OLD and FTLC, the largest gap first
# The ledger has a line for each measurement: version, kind (check or time), name, value, all values.
import collections, os, re, shutil, statistics, subprocess, sys, time
GOAL, SLOWER = 2.0, 1.10 # times faster than FTLC, and what counts as slower than the last version
B, OUT = os.path.dirname(os.path.abspath(__file__)), '/root/w/scores'

def run(cwk, name, parts):
    import fcntl
    busy = open('/root/w/busy', 'w'); fcntl.flock(busy, fcntl.LOCK_EX) # one build or measurement at a time
    os.makedirs(OUT, exist_ok=True); lines = []; other = os.path.basename(cwk) in ('ftlc', 'clang'); who = {'ftlc': 'FTLC', 'clang': 'Clang'}.get(os.path.basename(cwk), 'Clangwerk'); cwk = os.path.abspath('/root/bin/cwk' if other else cwk); W = f'{OUT}/{name}'; os.makedirs(W, exist_ok=True)
    def note(kind, what, value, rest=''):
        lines.append(f'{name}\t{kind}\t{what}\t{value}\t{rest}'); print(*lines[-1].split('\t')[1:], flush=True); open(f'{OUT}/{name}.tsv', 'a').write(lines[-1] + '\n')
    def start(script, *args, **env):
        return subprocess.Popen([sys.executable if script.endswith('.py') else 'bash', f'{B}/{script}', *args], text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, cwd=W,
                                env={**os.environ, 'CWK_CACHE': '', 'CWK': cwk, 'CLANG': '/root/llvm-rel/bin/clang++', **env})
    def wrong(text, code): # how many cases are wrong
        m = re.findall(r'^(\d+) (?:of \d+ kinds )?wrong', text, re.M)
        return int(m[-1]) if m else len(re.findall('WRONG', text)) or int(code != 0)
    if 'checks' in parts:
        for group in ([('header edits -O3', '37-every-kind-of-function.py', (cwk, '-O3'), dict(J='16')), ('source edits -O3', '39-edits-in-a-file.py', (cwk,), dict(LEVELS='-O3', J='12')), ('random edits -O3', '34-inlined-edits.py', (cwk,), dict(LEVELS='-O3', MODES='-v'))],
                      [('header edits -O0', '37-every-kind-of-function.py', (cwk, '-O0'), dict(J='14')), ('source edits -O0', '39-edits-in-a-file.py', (cwk,), dict(LEVELS='-O0', J='10')), ('late bodies -O3', '33-late-bodies.sh', (), dict(LEVEL='-O3')),
                       ('late bodies -O0', '33-late-bodies.sh', (), dict(LEVEL='-O0')), ('C -O3', '31-c.sh', (), dict(LEVEL='-O3')), ('initialization order', '36-initialization-order.sh', (), {})]):
            started = [(what, start(script, *args, DIR=f'{W}/{k}-{script[:2]}', CWK_VERIFY='1', **env)) for k, (what, script, args, env) in enumerate(group)]
            for what, p in started:
                text = p.communicate()[0]; open(f'{W}/{what.replace(" ", "-")}.log', 'w').write(text); note('check', what, wrong(text, p.returncode), text.strip().splitlines()[-1][:80] if text.strip() else '')
    def times(prefix, text):
        for m in re.finditer(r'^(.+?) +(?:(Clangwerk|FTLC|Clang) +)?median +([\d.]+) s .*?\(([\d. ]+)\)', text, re.M):
            if m[2] in (None, who): note('time', f'{prefix}{m[1].strip()}', m[3], m[4])
        for l in re.findall(r'^.*(?:fails|WRONG).*$', text, re.M): note('check', f'{prefix}{l[:60]}', 1)
    def timed(script, *args, **env):
        p = start(script, *args, J='42', **env)
        try: text = p.communicate(timeout=300 if script[:2] in ('35', '40') or 'turns' in parts else 120)[0] # an edit that hangs is an error, not a slow row
        except subprocess.TimeoutExpired: p.kill(); subprocess.run(['pkill', '-KILL', '-x', os.path.basename(cwk)[:15]]); text = f'WRONG: {script} {" ".join(args)} hangs'
        open(f'{W}/{script[:2]}{"".join(args).replace("/", "_")}-{len(lines)}.log', 'w').write(text); return text
    def rocksdb(level): # full builds from nothing
        flags, files = (open(f'/root/cmp/rocksdb/{f}.txt').read().split() for f in ('flags', 'files')); all = []
        for turn in range(3):
            if not other: subprocess.run([cwk, '-stop', '-objdir', 'or'], cwd=W, capture_output=True); shutil.rmtree(f'{W}/or', ignore_errors=True)
            t = time.time(); r = subprocess.run(['/root/bin/ftlc', *flags, level, '-w', *files, '-o', 'appr'] if other else [cwk, '-j', '42', '-objdir', 'or', '-o', 'appr', '--', *flags, level, '-w', *files], cwd=W, capture_output=True)
            all.append(time.time() - t); time.sleep(.5)
            if r.returncode: note('check', f'rocksdb {level} does not build', 1, (r.stderr or b'').decode(errors='replace')[-200:].replace('\n', ' '))
        if not other: subprocess.run([cwk, '-stop', '-objdir', 'or'], cwd=W, capture_output=True); shutil.rmtree(f'{W}/or', ignore_errors=True)
        return f'{statistics.median(all):.2f}', ' '.join(f'{t:.2f}' for t in all)
    if 'turns' in parts: # all three compilers in one run, as the speed of a rented machine changes. FTLC and FTLC_NAME: its program and its name in the ledger
        names = {'Clangwerk': name, 'FTLC': os.environ['FTLC_NAME'], 'Clang': 'Clang-23.1.8'}
        for project, level in ('jolt', '-O3'), ('bullet', '-O3'), ('jolt', '-O0'), ('bullet', '-O0'):
            for m in re.finditer(r'^(.+?) +(Clangwerk|FTLC|Clang) +median +([\d.]+) s .*?\(([\d. ]+)\)', timed('38-same-files.py', project, '3', level, EDITORS='Clang Clangwerk FTLC'), re.M):
                what = f'{project} {level} ' + ('' if m[1].startswith('full') else 'edit, ') + m[1].strip()
                print(names[m[2]], what, m[3], m[4], flush=True); open(f'{OUT}/turns-{name}.tsv', 'a').write(f'{names[m[2]]}\ttime\t{what}\t{m[3]}\t{m[4]}\n')
    if 'edits' in parts:
        for project, level in ('jolt', '-O3'), ('bullet', '-O3'), ('jolt', '-O0'), ('bullet', '-O0'):
            times(f'{project} {level} edit, ', timed('38-same-files.py', project, '3', level, SKIP='full', EDITORS=who))
        if not other: times('rocksdb -O3 edit, ', timed('35-optimized-edits.py', cwk, '3', '-O3'))
        elif who == 'Clang': times('rocksdb -O3 edit, ', timed('40-clang-edits.py', '-O3', '3'))
        else: # it compiles everything again after each edit
            t = rocksdb('-O3')
            for what in re.findall(r"^ \('([^']+)', '", open(f'{B}/35-optimized-edits.py').read(), re.M): note('time', f'rocksdb -O3 edit, {what}', *t)
    if 'builds' in parts:
        for project, level in ('jolt', '-O3'), ('bullet', '-O3'), ('jolt', '-O0'), ('bullet', '-O0'):
            times(f'{project} {level} ', re.sub(rf'(?m)^(?!full build +{who}|.*fails).*$', '', timed('38-same-files.py', project, '1' if who == 'Clang' else '3', level, SKIP='' if who == 'Clang' else 'clang', ONLY='none')))
        if who != 'Clang': note('time', 'rocksdb -O3 full build', *rocksdb('-O3'))
        if not other: note('time', 'rocksdb -O0 full build', *rocksdb('-O0'))
    if not other: subprocess.run(['pkill', '-KILL', '-x', os.path.basename(cwk)[:15]])

def show(ledger, name, old=None):
    all = collections.defaultdict(dict)
    for l in open(ledger):
        v, kind, what, value, rest = (l.rstrip('\n') + '\t').split('\t')[:5]; all[v][kind, what] = float(value)
    ftlc = [v for v in all if v.startswith('FTLC')][-1]; now, before = all[name], all.get(old, {})
    bad = {k[1]: v for k, v in now.items() if k[0] == 'check' and v}
    print(f'{name}: {sum(k[0] == "check" for k in now)} checks, ' + ('all right' if not bad else f'WRONG: {bad}'))
    rows = []
    for (kind, what), t in now.items():
        if kind != 'time': continue
        other, last = all[ftlc].get((kind, what)), before.get((kind, what)); rows.append((other / t if other else 99, what, t, other, last))
    slower = 0
    print(f'{"":46} {ftlc:>12} {name:>8} {"faster":>7} {"over goal":>10} {old or "":>8}')
    for ratio, what, t, other, last in sorted(rows):
        worse = last and t > last * SLOWER and t - last > .05; slower += bool(worse)
        gap = f'{t - other / GOAL:.2f} s' if other and ratio < GOAL else ''
        print(f'{what:46} {f"{other:.2f} s" if other else "-":>12} {f"{t:.2f} s":>8} {f"{ratio:.1f}x" if other else "":>7} {gap:>10} {f"{last:.2f} s" if last else "":>8}{"  SLOWER" if worse else ""}')
    met = sum(r[0] >= GOAL for r in rows); print(f'{met} of {len(rows)} at {GOAL:.0f}x. {"REJECTED" if bad or slower else "Accepted"}: {len(bad)} checks wrong, {slower} times slower than before')

def table(ledger, *names):
    all = collections.defaultdict(dict)
    for l in open(ledger):
        v, kind, what, value = l.rstrip('\n').split('\t')[:4]
        if kind == 'time': all[v][what] = float(value)
    name, ftlc, clang = names
    for what in all[name]:
        row = [all[v].get(what) for v in (clang, ftlc, name)]; best = min(x for x in row if x)
        print(f'| {what} | ' + ' | '.join('–' if x is None else f'**{x:.2f} s**' if x == best else f'{x:.2f} s' for x in row) + ' |')

if sys.argv[1] == 'table': table(*sys.argv[2:])
elif sys.argv[1] == 'run': run(sys.argv[2], sys.argv[3], sys.argv[4:] or ['checks', 'edits', 'builds'])
else: show(*sys.argv[2:])
