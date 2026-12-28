# Edits of RocksDB with plain Clang, compiled as Ninja would: the files that depend on the change, then the link
# Usage: 40-clang-edits.py LEVEL ROUNDS. Same edits as 35-optimized-edits.py. Environment: CLANG, J (jobs)
import os, re, shutil, statistics, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor
level, rounds = sys.argv[1], int(sys.argv[2]); clang, J = os.environ.get('CLANG', '/root/llvm-rel/bin/clang++'), int(os.environ.get('J', '42'))
R = '/root/src/rocksdb-clang-edits' + level; W = '/root/w/clang-edits' + level
for d in R, W: shutil.rmtree(d, ignore_errors=True)
shutil.copytree('/root/src/rocksdb', R, symlinks=True, ignore=shutil.ignore_patterns('.git')); os.makedirs(W); os.chdir(W)
flags, files = (re.sub(r'/root/src/rocksdb(?=/|\s|$)', R, open('/root/cmp/rocksdb/' + f).read()).split() for f in ('flags.txt', 'files.txt'))
link = [f for f in flags if f.startswith('-l') or f.endswith(('.a', '.so'))]; flags = [f for f in flags if f not in link]
libraries = [f for f in files if not f.endswith(('.cc', '.cpp', '.c'))]; files = [f for f in files if f not in libraries]
size = {f: os.path.getsize(f) for f in files}; number = {f: i for i, f in enumerate(files)}
def one(f):
    r = subprocess.run([clang, *flags, level, '-w', '-MD', '-c', f, '-o', f'{number[f]}.o'], capture_output=True, text=True)
    assert not r.returncode, r.stderr[:500]
def build(some):
    t = time.time()
    with ThreadPoolExecutor(J) as pool: list(pool.map(one, sorted(some, key=lambda f: -size[f])))
    r = subprocess.run([clang, '-fuse-ld=mold', '-o', 'app', *(f'{i}.o' for i in range(len(files))), *libraries, *link], capture_output=True, text=True)
    assert not r.returncode, r.stderr[:500]
    return time.time() - t
print(f'full build {build(files):.2f} s', flush=True)
EDITS = [('source, small', 'util/coding.cc'), ('source, 3,000 lines', 'db/compaction/compaction_job.cc'), ('source, largest', 'db/db_impl/db_impl.cc'),
         ('header, inline method', 'db/compaction/compaction_job.h'), ('header most files use', 'util/coding.h')]
for what, path in EDITS:
    p = f'{R}/{path}'; needs = [f for f in files if f == p or p in open(f'{number[f]}.d').read().replace('\\\n', ' ').split()]
    times = []
    for n in range(rounds):
        open(p, 'a').write(f'// {n}\n'); times.append(build(needs))
    print(f'{what:24} median {statistics.median(times):5.2f} s  files {len(needs):3}  ({" ".join("%.2f" % t for t in times)})', flush=True)
