# Compares the objects of cwk with those of plain Clang, file by file, for the projects that 29-popular.py fetched
# Usage: 59-same-objects.py DIR NAMES.txt LEVEL... (a level such as "-O2 -g" in quotes)
# Environment: KEEP (keeps the objects in DIR/kept), CLANG, CWK, CWK_MODE (options of cwk, default -identical), J (threads, 32), ONLY (part of a name)
import collections, concurrent.futures, os, re, shutil, subprocess, sys

base, names, levels = os.path.abspath(sys.argv[1]), open(sys.argv[2]).read().split(), sys.argv[3:] or ['-O0']
CLANG, CWK, J = os.environ.get('CLANG', '/root/llvm-rel/bin/clang++'), os.environ.get('CWK', 'cwk'), int(os.environ.get('J', '32'))
MODE, LIMIT = os.environ.get('CWK_MODE', '-identical').split(), 1000
source = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '29-popular.py')).read()
argv, sys.argv = sys.argv, ['29', 'none', base, sys.argv[2]]
exec(source.split("if stage == 'fetch':")[0].replace("['29', 'none'", '['))  # largest_target and run
sys.argv = argv


def parts(path):
    out = subprocess.run(['readelf', '-SW', path], capture_output=True, text=True).stdout; data = open(path, 'rb').read(); r = []
    for m in re.finditer(r'\[\s*\d+\] (\S+)\s+(\S+)\s+\S+ (\S+) (\S+)', out):
        if m[2] == 'PROGBITS': r.append((m[1], data[int(m[3], 16):int(m[3], 16) + int(m[4], 16)]))
    return r


def difference(mine, theirs):
    if not os.path.exists(mine): return 'no object'
    if open(mine, 'rb').read() == open(theirs, 'rb').read(): return ''
    a, b = parts(mine), parts(theirs); A, B = collections.Counter(a), collections.Counter(b)
    if a == b: return 'same sections and order'
    if A == B: return 'same sections in another order'
    d = [n for n, _ in (B - A)] + [n for n, _ in (A - B)]
    return ('other code: ' if any(n.startswith('.text') for n in d) else 'same code, other ') + ' '.join(sorted(set(d))[:4])[:160]


def compare(name, level, plain, flags, files, b, o):
    os.makedirs(o + '/p')
    def one(k): return run([CLANG, *flags, *level.split(), '-w', '-c', '-o', f'{o}/p/{k}.o', files[k]], 200, cwd=b)[0] == 0
    good = [f for f, ok in zip(files, plain.map(one, range(len(files)))) if ok]
    if len(good) < len(files): return f'{len(files) - len(good)} of {len(files)} files are not for Clang', good
    code, text = run([CWK, *MODE, '-j', str(J), '-objdir', o + '/c', '-o', o + '/app', '--', *flags, *level.split(), '-w', *files], 300, cwd=b, env={**os.environ, 'CWK_CACHE': ''})
    found = [(f, difference(f'{o}/c/{k}.o', f'{o}/p/{k}.o')) for k, f in enumerate(files)]
    other = [(os.path.basename(f), d) for f, d in found if d]
    return f'{len(files) - len(other)} of {len(files)} are the same file' + ''.join(f'\n    WRONG {f}: {d}' for f, d in other[:6]) + (f'\n    {text[-300:]}' if any(d == 'no object' for _, d in other) else ''), good


wrong = 0
with concurrent.futures.ThreadPoolExecutor(J) as plain:
    for name in names:
        state = where(name) + '/state'
        if os.environ.get('ONLY', '') not in name or not os.path.exists(state) or open(state).read() != 'ok': continue
        flags, files = largest_target(name); files = files[:LIMIT]
        for level in levels:
            o = f'{where(name)}/same{os.getpid()}'
            for attempt in range(2):
                shutil.rmtree(o, ignore_errors=True); before = len(files)
                text, files = compare(name, level, plain, flags, files, where(name) + '/build', o)
                if len(files) == before or not files: break
            wrong += text.count('WRONG'); print(f'{name} {level}: {text}', flush=True)
            if not os.environ.get('KEEP'): shutil.rmtree(o, ignore_errors=True)
            else: shutil.rmtree(f'{base}/kept/{name.split("/")[1]}{level.replace(" ", "")}', ignore_errors=True), shutil.move(o, f'{base}/kept/{name.split("/")[1]}{level.replace(" ", "")}'), open(f'{base}/kept/{name.split("/")[1]}{level.replace(" ", "")}/files', 'w').write('\n'.join(files))
print(f'{wrong} projects or files with differences shown')
