# Acceptance of popular C++ projects by Clang, FTLC and cwk
# Usage: 29-popular.py fetch|test DIR NAMES.txt [OUT.json]
# NAMES.txt has one GitHub owner/name per line. It was written before the first run, and every result counts
# A project is skipped if it does not configure with CMake, or if Clang fails on 5 % of the files of its largest target
# Environment: CLANG, FTLC, CWK, JOBS, LEVEL (-O0), FTLC_FLAGS (paths of installed libraries)
import collections, concurrent.futures, json, os, re, shlex, shutil, subprocess, sys, time

stage, base, names = sys.argv[1], os.path.abspath(sys.argv[2]), open(sys.argv[3]).read().split()
LEVEL = os.environ.get('LEVEL', '-O0')
CLANG, FTLC, CWK = os.environ.get('CLANG', '/root/llvm-rel/bin/clang++'), os.environ.get('FTLC', 'ftlc'), os.environ.get('CWK', 'cwk')
JOBS, LIMIT = int(os.environ.get('JOBS', os.cpu_count())), 1000
os.makedirs(base, exist_ok=True)
where = lambda name: f'{base}/{name.replace("/", "__")}'


def run(cmd, seconds, **more):
    try:
        r = subprocess.run(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace', timeout=seconds, **more)
        return r.returncode, r.stdout
    except subprocess.TimeoutExpired: return 124, f'error: no result after {seconds} s'


def fetch(name):
    d = where(name); src, b = d + '/src', d + '/build'
    if os.path.exists(d + '/state'): return name, open(d + '/state').read()
    def end(state): os.makedirs(d, exist_ok=True); open(d + '/state', 'w').write(state); return name, state
    code, _ = run(['curl', '-sfIL', '--max-time', '15', f'https://raw.githubusercontent.com/{name}/HEAD/CMakeLists.txt'], 20)
    if code: return end('no CMakeLists.txt')
    code, text = run(['git', 'clone', '-q', '--depth', '1', '--recurse-submodules', '--shallow-submodules', f'https://github.com/{name}', src], 240, env={**os.environ, 'GIT_TERMINAL_PROMPT': '0'})
    if code: shutil.rmtree(src, ignore_errors=True); return end('clone: ' + text[-200:].strip())
    code, text = run(['cmake', '-S', src, '-B', b, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Debug', '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON', '-DCMAKE_CXX_SCAN_FOR_MODULES=OFF',
                      '-DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON', '-DCMAKE_C_COMPILER=' + CLANG[:-2], '-DCMAKE_CXX_COMPILER=' + CLANG], 240)
    if code or not os.path.exists(b + '/compile_commands.json'):
        reason = next((l for l in text.splitlines() if 'Could' in l or 'Error' in l), text[-200:]); return end('configure: ' + reason.strip()[:200])
    return end('ok')


def largest_target(name):
    """The flags that most C++ files share, and these files. Flags about warnings, output and optimisation are left out."""
    groups = collections.defaultdict(set)
    for e in json.load(open(where(name) + '/build/compile_commands.json')):
        f = os.path.normpath(os.path.join(e['directory'], e['file']))
        if not f.endswith(('.cc', '.cpp', '.cxx')) or not os.path.exists(f): continue
        words, flags, i = (e.get('arguments') or shlex.split(e['command']))[1:], [], 0
        while i < len(words):
            w = words[i]
            if w in ('-I', '-isystem', '-iquote', '-D', '-U', '-include'): flags += [w, words[i + 1]]; i += 1
            elif w in ('-o', '-MF', '-MT', '-MQ', '-Xclang'): i += 1
            elif w.startswith(('-I', '-D', '-U', '-std=', '-m', '-isystem')) or w in ('-pthread', '-fno-rtti', '-fno-exceptions'): flags.append(w)
            i += 1
        groups[tuple(flags)].add(f)
    if not groups: return [], []
    flags, files = max(groups.items(), key=lambda g: len(g[1])); flags = list(flags)
    if not any(f.startswith('-std=') for f in flags): flags.append('-std=gnu++17')  # the defaults of the compilers differ
    return flags, sorted(files)


def each(cmd, files, cwd):
    """The first error for every file that a compiler does not take."""
    def one(k):
        code, text = run([*cmd(k), files[k]], 120, cwd=cwd)
        if not code: return None
        text = re.sub(r'\x1b\[[0-9;]*m', '', text)
        return next((l for l in text.splitlines() if 'error' in l.lower()), f'exit {code}: ' + text[-150:]).strip()[:260]
    with concurrent.futures.ThreadPoolExecutor(JOBS) as pool: return {files[k]: r for k, r in enumerate(pool.map(one, range(len(files)))) if r}


def test(name):
    d = where(name); b = d + '/build'
    flags, files = largest_target(name)
    if not files: return {'skipped': 'no C++ files'}
    total = len(files); files = files[:LIMIT]
    refused = each(lambda k: [CLANG, *flags, LEVEL, '-w', '-fsyntax-only'], files, b)
    if len(refused) > len(files) * .05: return {'skipped': f'Clang compiles {len(files) - len(refused)} of {len(files)} files', 'why': next(iter(refused.values()))}
    files = [f for f in files if f not in refused]
    o = d + '/o'; shutil.rmtree(o, ignore_errors=True); os.mkdir(o)
    ftlc = each(lambda k: [FTLC, '-j', '1', '-c', LEVEL, '-w', *flags, *shlex.split(os.environ.get('FTLC_FLAGS', '')), '-o', f'{o}/{k}.f.o'], files, b)
    # Files of one target may not form a program, so the objects count and not the link.
    _, text = run([CWK, '-once', '-objdir', o + '/cwk', '-o', o + '/app', '--', *flags, LEVEL, '-w', *files], 300, cwd=b, env={**os.environ, 'CWK_CACHE': '', 'CWK_WHOLE': '1'})  # one object for each file
    missing = [f for k, f in enumerate(files) if not os.path.exists(f'{o}/cwk/{k}.o')]
    commit = run(['git', '-C', d + '/src', 'rev-parse', '--short', 'HEAD'], 20)[1].strip()
    shutil.rmtree(o, ignore_errors=True)
    return {'commit': commit, 'files': len(files), 'of': total, 'flags': flags, 'ftlc': ftlc, 'cwk': missing, 'cwk log': text[-1500:] if missing else ''}


if stage == 'fetch':
    with concurrent.futures.ThreadPoolExecutor(12) as pool:
        for name, state in pool.map(fetch, names): print(f'{name}: {state}', flush=True)
else:
    out = json.load(open(sys.argv[4])) if os.path.exists(sys.argv[4]) else {}
    for name in names:
        state = where(name) + '/state'
        if name in out or not os.path.exists(state) or open(state).read() != 'ok': continue
        try: r = out[name] = test(name)
        except Exception as e: r = out[name] = {'skipped': repr(e)[:200]}
        print(f'{name}: ' + (r['skipped'] if 'skipped' in r else f'{r["files"]} files, FTLC compiles {r["files"] - len(r["ftlc"])}, cwk {r["files"] - len(r["cwk"])}. {next(iter(r["ftlc"].values()), "")}'), flush=True)
        json.dump(out, open(sys.argv[4], 'w'), indent=1)
