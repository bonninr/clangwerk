# Reads Android.bp files. sources(module, target) gives the flags and files of a module with its defaults
import os, re, sys
TOKEN = re.compile(r'\s+|//[^\n]*|/\*.*?\*/|"((?:[^"\\]|\\.)*)"|`([^`]*)`|(\+=|[\w.\-]+|[{}\[\]():,=+@])', re.S)
class Reader:
    def __init__(self, path):
        text = open(path, encoding='utf8').read(); at = 0; self.t = []; self.i = 0; self.vars = {}; self.modules = []; self.dir = os.path.dirname(path)
        while at < len(text):
            m = TOKEN.match(text, at); assert m, (path, text[at:at + 60]); at = m.end()
            if m[1] is not None or m[2] is not None: self.t.append(('s', m[1] if m[1] is not None else m[2]))
            elif m[3]: self.t.append(('w', m[3]))
        while self.i < len(self.t):
            name = self.next()
            if self.peek() in ('=', '+='): op = self.next(); v = self.value(); self.vars[name] = self.vars[name] + v if op == '+=' else v
            else: body = self.map('}' if self.peek() == '{' else ')'); body['_kind'] = name; body['_dir'] = self.dir; self.modules.append(body)
    def peek(self): return self.t[self.i][1] if self.i < len(self.t) and self.t[self.i][0] == 'w' else None
    def next(self): self.i += 1; return self.t[self.i - 1][1]
    def eat(self, w): assert self.peek() == w, (self.dir, self.t[self.i - 3:self.i + 3], w); self.i += 1
    def map(self, close):
        self.i += 1; m = {}
        while self.peek() != close:
            k = self.next(); assert self.peek() in (':', '='), (self.dir, k, self.t[self.i]); self.i += 1; m[k] = self.value()
            if self.peek() == ',': self.i += 1
        self.i += 1; return m
    def value(self):
        v = self.single()
        while self.peek() == '+':
            self.i += 1; w = self.single(); v = {**v, **w} if isinstance(v, dict) else v + w if type(v) is type(w) else v
        return v
    def single(self):
        kind, w = self.t[self.i]
        if kind == 's': self.i += 1; return w
        if w == '{': return self.map('}')
        if w == '[':
            self.i += 1; out = []
            while self.peek() != ']':
                out.append(self.value())
                if self.peek() == ',': self.i += 1
            self.i += 1; return out
        self.i += 1
        if w == 'select': # the default case
            depth = 0; default = []
            while True:
                if self.peek() == '(' : depth += 1
                if self.peek() == ')':
                    depth -= 1
                    if not depth: self.i += 1; return default
                if self.t[self.i] == ('w', 'default') and self.t[self.i + 1][1] == ':': self.i += 2; default = self.value(); continue
                self.i += 1
        if w in ('true', 'false'): return w == 'true'
        return self.vars.get(w, w if re.fullmatch(r'-?\d+', w) else [])
def load(root, dirs):
    M = {}
    for d in dirs:
        for base, sub, files in os.walk(os.path.join(root, d)):
            if 'Android.bp' in files:
                try:
                    for m in Reader(os.path.join(base, 'Android.bp')).modules:
                        if 'name' in m: M.setdefault(m['name'], m)
                except Exception as e: print('skipped', base, str(e)[:150], file=sys.stderr)
    return M
CONDITIONS = {'target': ('host', 'linux', 'linux_glibc', 'linux_x86_64', 'linux_glibc_x86_64', 'host_linux', 'not_windows'), 'arch': ('x86_64',), 'multilib': ('lib64',), 'codegen': ('x86_64', 'arm64', 'arm', 'x86', 'riscv64')}
KEYS = ('srcs', 'exclude_srcs', 'cflags', 'cppflags', 'local_include_dirs', 'export_include_dirs', 'include_dirs', 'static_libs', 'shared_libs', 'header_libs', 'whole_static_libs', 'generated_headers', 'generated_sources', 'runtime_libs')
def merge(M, name, seen=None):
    out = {k: [] for k in KEYS}; m = M.get(name)
    if not m: return out
    def take(p, d):
        for k in KEYS:
            v = p.get(k, [])
            if isinstance(v, list): out[k] += [os.path.join(d, x) if k.endswith('srcs') and not x.startswith(':') else (k, d, x) if k.endswith('_dirs') else x for x in v]
        for c, names in CONDITIONS.items():
            for n in names:
                if isinstance(p.get(c, {}).get(n) if isinstance(p.get(c), dict) else None, dict): take(p[c][n], d)
    for d in m.get('defaults', []):
        for k, v in merge(M, d).items(): out[k] += v
    take(m, m['_dir']); return out
