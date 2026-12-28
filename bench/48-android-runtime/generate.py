# generate.py SOURCES GENERATED: the generated files of ART, and the flags and files of one program, dex2oat with the runtime and the compiler
import os, re, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.realpath(__file__))); import bp
R, G = map(os.path.realpath, sys.argv[1:3]); os.makedirs(G, exist_ok=True); os.chdir(R)
M = bp.load(R, ['art', 'system', 'external', 'libnativehelper'])
MODULES = ['dex2oat', 'libart-dex2oat', 'libart-compiler', 'libart-runtime', 'libdexfile', 'libartbase', 'libprofile', 'libelffile', 'libart-disassembler', 'libsigchain', 'libnativebridge', 'libnativeloader', 'libartpalette', 'libbase', 'liblog', 'libziparchive', 'libunwindstack', 'libprocinfo', 'libtinyxml2', 'fmtlib', 'libvixl', 'libcpu_features', 'libcpu_features-utils', 'libcpu_features-hwcaps', 'libodrstatslog', 'liblz4', 'liblzma', 'libz', 'libdexfile_support']
def rel(p): return os.path.normpath(os.path.relpath(os.path.join(p) if p.startswith('/') else os.path.join(R, p), R))
files, asm, flags, dirs, missing = [], [], [], ['art', G], set()
for n in MODULES:
    r = bp.merge(M, n)
    if n not in M: missing.add(n); continue
    drop = {rel(x) for x in r['exclude_srcs']}; own = []
    for s in r['srcs']:
        for f in ([rel(str(x)) for x in __import__('glob').glob(s, recursive=True)] if '*' in s else [rel(s)] if not s.startswith(':') else []):
            if f not in drop and f not in own: own.append(f)
    for g in r['generated_sources'] + [s[1:] for s in r['srcs'] if s.startswith(':')]:
        m = M.get(g)
        if m and 'generate_operator_out' in str(m.get('cmd')):
            out = f'{G}/{g}.cc'; text = subprocess.run([sys.executable, '-I', 'art/tools/generate_operator_out.py', re.search(r'\) (art/\S+)', m['cmd'])[1], *[rel(os.path.join(m['_dir'], x)) for x in m['srcs']]], capture_output=True, text=True); assert not text.returncode, text.stderr[-400:]
            open(out, 'w').write(text.stdout); own.append(out)
        elif m and 'gen_mterp' in str(m.get('cmd')):
            out = f'{G}/{m["out"][0]}'; src = [rel(str(x)) for s in m['srcs'] for x in __import__('glob').glob(os.path.join(m['_dir'], s))]
            t = subprocess.run([sys.executable, '-I', 'art/runtime/interpreter/mterp/gen_mterp.py', out, *src], capture_output=True, text=True); print('mterp', t.returncode, t.stderr[-200:], len(src)); own.append(out)
        else: missing.add(g)
    for f in r['cflags'] + r['cppflags']:
        if f.startswith(('-D', '-m', '-fno-', '-fvis')) and f not in flags: flags.append(f)
    for k, d, x in r['local_include_dirs'] + r['export_include_dirs']:
        if (p := rel(os.path.join(d, x))) not in dirs: dirs.append(p)
    for k, d, x in r['include_dirs']:
        if x not in dirs: dirs.append(x)
    for h in r['header_libs'] + r['static_libs'] + r['shared_libs'] + r['whole_static_libs']:
        hm = bp.merge(M, h.split('#')[0])
        for k, d, x in hm['export_include_dirs']:
            if (p := rel(os.path.join(d, x))) not in dirs: dirs.append(p)
        if h.split('#')[0] not in M: missing.add(h)
    for f in own: (asm if f.endswith(('.S', '.s')) else files).append(f)
    print(f'{n}: {len(own)}')
seen = set(); files = [f for f in files if not (f in seen or seen.add(f))]
print(len(files), 'files,', len(asm), 'assembler; missing', sorted(missing)); print(flags); print(dirs)
open(G + '/files.txt', 'w').write('\n'.join(files)); open(G + '/asm.txt', 'w').write('\n'.join(asm)); open(G + '/dirs.txt', 'w').write('\n'.join(dirs)); open(G + '/defs.txt', 'w').write('\n'.join(flags))
