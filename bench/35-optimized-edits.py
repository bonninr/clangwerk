# RocksDB at -O3 (or LEVEL): the time from an edit to the new program, and whether the program is right
# Usage: 35-optimized-edits.py CWK [ROUNDS] [LEVEL]. Works on its own copy of the sources. ONLY=largest does some of the edits.
import os, re, shutil, statistics, subprocess, sys, time
os.environ['CWK_CACHE'] = ''
cwk, rounds, level = sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 2, sys.argv[3] if len(sys.argv) > 3 else '-O3'
name = os.path.basename(cwk) + level + os.environ.get('NAME', ''); W = '/root/w/e35-' + name; R = '/root/src/rocksdb-' + name
shutil.rmtree(W, ignore_errors=True); os.makedirs(W); shutil.rmtree(R, ignore_errors=True)
shutil.copytree('/root/src/rocksdb', R, symlinks=True, ignore=shutil.ignore_patterns('.git')); os.chdir(W)
flags, files = (re.sub(r'/root/src/rocksdb(?=/|\s|$)', R, open('/root/cmp/rocksdb/' + f).read()).split() for f in ('flags.txt', 'files.txt'))
EDITS = [ # what, file, pattern, new text
 ('source, small', 'util/coding.cc', r'\Z', 'int cwk_added_{n}() {{ return {n}; }}\n'),
 ('source, 3,000 lines', 'db/compaction/compaction_job.cc', r'(void CompactionJob::Prepare\([^{]*\{\n)', r'\1  static volatile int cwk_{n} = {n}; (void)cwk_{n};' '\n'),
 ('source, largest', 'db/db_impl/db_impl.cc', r'\Z', 'int cwk_added_{n}() {{ return {n}; }}\n'),
 ('header, comment', 'db/compaction/compaction_job.h', r'\Z', '// {n}\n'),
 ('header, inline method', 'db/compaction/compaction_job.h', r'(IOStatus io_status\(\) const \{)(?: static volatile int cwk_\d+ = \d+; \(void\)cwk_\d+;)? (?=return io_status_)', r'\1 static volatile int cwk_{n} = {n}; (void)cwk_{n}; '),
 ('header, new member', 'db/compaction/compaction_job.h', r'(\n  IOStatus io_status_;\n)', r'\1  int cwk_{n}_ = {n};' '\n'),
 ('header most files use', 'util/coding.h', r'(inline void PutVarint32Varint32\([^{]*\{\n)', r'\1  static volatile int cwk_{n} = {n}; (void)cwk_{n};' '\n'),
]
EDITS = [e for e in EDITS if re.search(os.environ.get('ONLY', ''), e[0])]
def build(out='app'):
    t = time.time(); r = subprocess.run([cwk, '-v', '-j', os.environ.get('J', '42'), '-objdir', 'o', '-o', out, '--', *flags, level, '-w', *files], capture_output=True, text=True); return r.returncode, time.time() - t, r.stderr
def result(): return subprocess.run(['bash', '/root/cmp/rocksdb/test.sh', W + '/app', '20000'], capture_output=True, text=True).stdout.split('found')[-1].strip()
def settled():
    for _ in range(200):
        time.sleep(.1)
        if not subprocess.run(f'pgrep -x {os.path.basename(cwk)} | xargs -r ps -o stat= -p | grep -c R', shell=True, capture_output=True, text=True).stdout.strip('0\n'): break
code, t, log = build(); want = result(); print(f'first build {t:.2f} s, exit {code}, {want}', flush=True); assert not code, log[-500:]
T, bad, n = {}, 0, 0
for r in range(rounds):
    for what, file, pattern, new in EDITS:
        settled(); n += 1; path = f'{R}/{file}'; text = open(path).read(); made, k = re.subn(pattern, new.format(n=n), text, count=1); assert k == 1, what
        open(path, 'w').write(made); code, t, log = build(); open(f'log.{n}', 'w').write(log)
        if code and 'STOP' in os.environ: # keep the objects as they are
            subprocess.run(['pkill', '-KILL', '-x', os.path.basename(cwk)]); print('stopped at', n, what); sys.exit(1)
        got = result(); compiled = re.findall(r'(\d+) of \d+ files compiled', log)
        if code or got != want:
            bad += 1; print('WRONG', what, code, got, log[-400:], flush=True)
        T.setdefault(what, []).append((t, int(compiled[-1]) if compiled else 0))
for what, v in T.items(): print(f'{what:24} median {statistics.median(x[0] for x in v):5.2f} s  files {v[0][1]:3}  ({" ".join("%.2f" % x[0] for x in v)})  rounds {len(re.findall("cwk: round", open(f"log.{list(T).index(what) + 1}").read()))}')
print(f'{bad} wrong'); subprocess.run([cwk, '-stop', '-objdir', 'o']); shutil.rmtree(R)
