# profile.py BINARY SAMPLES [SAMPLES_USER]: where the samples of CWK_PROFILE fall.
import bisect, collections, re, struct, subprocess, sys
syms = []
for l in subprocess.run(['nm', '-C', '--defined-only', sys.argv[1]], capture_output=True, text=True).stdout.splitlines():
    m = re.match(r'([0-9a-f]+) [tTwWiuV] (.*)', l)
    if m: syms.append((int(m[1], 16), m[2]))
syms.sort(); addr = [a for a, _ in syms]
short = lambda s: re.sub(r'^(void|bool|int|static) ', '', re.sub(r'\(anonymous namespace\)::', '', s))
name = [re.sub(r'\(.*', '', short(s))[:84] for _, s in syms]
base = next(a for a, s in syms if s.startswith('run_clang'))
# Functions of the shared libraries, from their dynamic symbols
libs = []
def add_libraries(maps):
    seen = {}
    for l in open(maps):
        f = l.split()
        if len(f) < 6 or '.so' not in f[5]: continue
        lo, hi = (int(x, 16) for x in f[0].split('-'))
        if f[5] not in seen:
            t = sorted((int(m[1], 16), m[2]) for m in (re.match(r'([0-9a-f]+) [tTwWiuV] ([^@]*)', x) for x in subprocess.run(['nm', '-DC', '--defined-only', f[5]], capture_output=True, text=True).stdout.splitlines()) if m)
            seen[f[5]] = (lo - int(f[2], 16), t)
        libs.append((lo, hi, f[5].split('/')[-1].split('.so')[0], *seen[f[5]]))
def called(a, bias):
    for lo, hi, lib, start, t in libs:
        if lo <= a < hi:
            i = bisect.bisect_right(t, (a - start, chr(0x10ffff))) - 1
            return f'[{lib}] ' + (re.sub(r'\(.*', '', t[i][1])[:60] if i >= 0 else '?')
    i = bisect.bisect_right(addr, a - bias) - 1
    return name[i] if 0 <= i and a - bias < addr[-1] else '[unknown]'
kinds = [('C and C++ libraries', r'^\['), ('page copies, memcpy, memset', r'^_*mem(cpy|set|move|cmp|chr)|^_*str(len|cmp|n)'), ('allocation', r'malloc|_int_|cfree|^operator (new|delete)|realloc|BumpPtr'),
  ('hash tables', r'DenseMap|FoldingSet|StringMap|SmallPtrSet|hash'), ('machine code (TPDE)', r'tpde|fadec'),
  ('lexer, preprocessor', r'clang::(Lexer|Preprocessor|TokenLexer|HeaderSearch|MacroArgs|SourceManager)'), ('constant evaluation', r'Evaluat|ExprConstant|APInt|APValue'),
  ('LLVM IR generation', r'clang::CodeGen|IRBuilder|Mangle'), ('templates', r'Template|Instantiat|Deduc|Subst'), ('overloads, name lookup', r'Overload|Lookup|Conversion|Candidate'),
  ('LLVM backend, IR', r'^llvm::'), ('parser', r'clang::Parser'), ('semantic analysis, AST', r'clang::')]
stages = [('include tracking of cwk', r'write_deps|UsedHeaders'), ('machine code (TPDE)', r'tpde_llvm::LLVMCompiler|compile_to_elf'), ('machine code (LLVM)', r'emitBackendOutput'),
  ('templates used by a file or layer', r'PerformPendingInstantiations'), ('LLVM IR generation', r'BackendConsumer::Handle|CodeGenModule::|CodeGenerator|ModuleBuilder'),
  ('function bodies', r'ParseLexedMethodDefs|ParseFunctionDefinition|ParseFunctionStatementBody|ParseLexedMethodDef'), ('process start and end', r'exit|fork|StepHandler::finish'),
  ('declarations', r'Parser::Parse')]
def read(path):
    w = struct.unpack(f'<{(n := len(d := open(path, "rb").read()) // 8)}Q', d[:n * 8]); bias = w[0] - base; i, out = 1, [[], []]
    while i + 1 < n and w[i]:
        k = w[i]; out[w[i + 1] & 1].append([called(a, bias) for a in w[i + 2 + 2:i + 2 + k]]); i += k + 2  # without the handler's own frames
    return out
def leaf(c): return next((x for x in c if x and 'restore_rt' not in x and 'profile::take' not in x), '?')
def kind(c): f = leaf(c); return next((n for n, r in kinds if re.search(r, f)), 'other: ' + f[:40] if False else 'other')
def stage(c):
    for x in reversed(c):
        for n, r in stages[:-1]:
            if re.search(r, x): return n
    return 'declarations'
def table(title, count, n, other=None, on=None, top=16):
    print(f'-- {title}')
    for a, c in count.most_common(top): print(f'  {100*c/n:5.1f} %' + (f'   user only {100*other[a]/n:5.1f} %' if other else '') + f'  {a}')
add_libraries(sys.argv[2] + '.maps')
every = read(sys.argv[2]); libs.clear(); len(sys.argv) > 3 and add_libraries(sys.argv[3] + '.maps')
user = read(sys.argv[3]) if len(sys.argv) > 3 else None
for p, title in enumerate(['LAYERS (shared headers)', 'COMPILERS (files)']):
    s = every[p]; n = len(s) or 1; print(f'== {title}: {len(s)} samples' + (f', {len(user[p])} without the kernel' if user else ''))
    for t, f, top in [('stage', stage, 12), ('kind of work, innermost function', kind, 16), ('innermost function', leaf, 34)]:
        table(t, collections.Counter(map(f, s)), n, collections.Counter(map(f, user[p])) if user else None, top=top)
    inc = collections.Counter(x for c in s for x in set(c)); table('time inside, callees included', collections.Counter({a: c for a, c in inc.items() if c < .6 * n and re.search('Sema|CodeGen|Parser|tpde|cwk|write_deps|AST|Eval|emit|exit', a)}), n, top=45)
