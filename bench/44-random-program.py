# Random edits of a made-up program. After each one, its output has to be that of a full build by another Clang
# Usage: 44-random-program.py SEED COUNT [FILES HEADERS]
# Environment: CWK, CLANG, FLAGS, PAUSE (1: always waits for what compiles after the answer), STOP=1 (leaves the first wrong program as it is)
import concurrent.futures, hashlib, os, random, re, shlex, shutil, subprocess, sys, tempfile, time

seed, count = int(sys.argv[1]), int(sys.argv[2])
FILES, HEADERS = (int(a) for a in sys.argv[3:5]) if len(sys.argv) > 4 else (14, 8)
CWK, CLANG, FLAGS = os.environ.get('CWK', 'cwk'), os.environ.get('CLANG', 'clang++'), ['-std=c++20', '-O0', '-w', *shlex.split(os.environ.get('FLAGS', ''))]
os.environ['CWK_CACHE'] = ''
rnd = random.Random(seed); d = tempfile.mkdtemp(); os.chdir(d); os.mkdir('ref')
number = lambda: rnd.randrange(2, 90)
STANDARD = ['<string>', '<vector>', '<map>', '<functional>', '<memory>', '<algorithm>']


class Header:
    def __init__(self, i):
        self.i, self.up = i, sorted(rnd.sample(range(i), min(i, rnd.randrange(0, 4))))
        self.n = {k: number() for k in ('fa', 'fb', 'ga', 'gb', 'ta', 'tb', 'ca', 'cb', 'cc', 'da', 'v', 'sa', 'sb')}
        self.fields, self.methods, self.notes, self.wide, self.off = 0, 0, 0, False, True
        self.lib = rnd.sample(STANDARD, 2)

    def text(self):
        i, n = self.i, self.n; low = [f'f{j}(x / 2)' for j in self.up] or ['x']
        base = f'C{self.up[0]}' if self.up else f'C{i}'
        return '\n'.join(['#pragma once', '#include <vector>', *(f'#include {l}' for l in self.lib), *(f'#include "h{j}.h"' for j in self.up), '// a note' * self.notes,
            f'inline unsigned f{i}(unsigned x) {{ static unsigned calls = 0; ++calls; return x * {n["fa"]} + {n["fb"]} + calls + {" + ".join(low)}; }}',
            f'inline {"unsigned long" if self.wide else "unsigned"} g{i}(unsigned x) {{ return [=] {{ return f{i}(x) ^ {n["ga"]}u; }}() + {n["gb"]}; }}',
            f'template <class T> T t{i}(T x) {{ std::vector<T> v(3, x); for (auto &e : v) e += {n["ta"]}; return v[0] + v[2] * T({n["tb"]}); }}',
            f'struct C{i} {{\n{"//" * self.off}unsigned hidden = 5;\nunsigned a = {n["ca"]}; ' + ''.join(f'unsigned more{k} = {k + 1}; ' for k in range(self.fields)) + f'virtual ~C{i}() = default; '
            + ''.join(f'virtual unsigned extra{k}() {{ return {k}; }} ' for k in range(self.methods))
            + f'virtual unsigned get(unsigned x) const {{ return a * x + {n["cb"]} + sizeof(*this); }} unsigned plain(unsigned x) {{ return get(x) + t{i}<unsigned>(x); }} }};',
            f'struct D{i} : {base} {{ std::vector<unsigned> own{{1, 2, {n["da"]}}}; unsigned get(unsigned x) const override {{ return {base}::get(x) + own[2]; }} }};' if self.up else
            f'struct D{i} : C{i} {{ unsigned get(unsigned x) const override {{ return x + {n["da"]}; }} }};',
            # What comes before a variable in every file is ready before it. More than that is not certain, so the calls that f counts are not in it
            f'extern "C" inline __attribute__((noinline)) unsigned c{i}(unsigned x) {{ return x + {n["cc"]}; }}',
            f'inline unsigned start{i}(unsigned x) {{ return x * 7; }}', f'inline unsigned v{i} = ' + ' + '.join([f'start{i}({n["v"]})'] + [f'v{j}' for j in self.up]) + ';',
            f'template <class T> struct S{i} {{ static T value; static T up() {{ return value += {n["sa"]}; }} }};', f'template <class T> T S{i}<T>::value = start{i}({n["sb"]});', ''])

    def edit(self):
        kind = rnd.choice(['number'] * 8 + ['field', 'method', 'note', 'include', 'wide', 'comment'])
        if kind == 'number': k = rnd.choice(sorted(self.n)); self.n[k] = number(); return f'{k} in h{self.i}'
        if kind == 'field': self.fields = (self.fields + 1) % 3
        if kind == 'method': self.methods = (self.methods + 1) % 3
        if kind == 'note': self.notes ^= 1
        if kind == 'wide': self.wide ^= True
        if kind == 'comment': self.off ^= True
        if kind == 'include' and self.i: self.up = sorted(rnd.sample(range(self.i), min(self.i, rnd.randrange(1, 4))))
        return f'{kind} in h{self.i}'


class File:
    def __init__(self, s): self.s, self.up, self.n, self.notes = s, sorted(rnd.sample(range(HEADERS), min(HEADERS, rnd.randrange(1, 4)))), number(), 0; self.uses = self.some(); self.off = True

    def some(self):
        forms = ['f{j}(x)', 'c{j}(x)', 'g{j}(x)', 't{j}<unsigned>(x)', 't{j}<unsigned long>(x)', 'D{j}().plain(x)', 'static_cast<const C{j} &>(C{j}()).get(x)', 'v{j}', 'S{j}<unsigned>::up()', 'D{j}().get(x)']
        return [rnd.choice(forms).format(j=rnd.choice(self.up)) for _ in range(rnd.randrange(3, 9))]

    def text(self):
        return '\n'.join([f'#include "h{j}.h"' for j in self.up] + ['#include <cstdio>', '// a note' * self.notes, f'static unsigned mine = v{self.up[0]} + {self.n};',
            f'static unsigned base = {self.n + 1};', f'struct Set{self.s} {{ Set{self.s}(unsigned n) {{ base = n; }} }};', '//' * self.off + f'static Set{self.s} set({self.n});',
            f'static unsigned help(unsigned x) {{ return x ^ {self.n} ^ base; }}', f'unsigned run{self.s}(unsigned x) {{', '  unsigned r = mine;', *(f'  r = r * 31 + {u};' for u in self.uses), '  return help(r);', '}', ''])

    def edit(self):
        kind = rnd.choice(['number', 'uses', 'uses', 'include', 'note', 'comment'])
        if kind == 'number': self.n = number()
        if kind == 'uses': self.uses = self.some()
        if kind == 'include': self.up = sorted(rnd.sample(range(HEADERS), min(HEADERS, rnd.randrange(1, 4)))); self.uses = self.some()
        if kind == 'note': self.notes ^= 1
        if kind == 'comment': self.off ^= True
        return f'{kind} in s{self.s}'


def write(name, text):
    if not os.path.exists(name) or open(name).read() != text: open(name, 'w', newline='\n').write(text)

def write_all():
    for h in headers: write(f'h{h.i}.h', h.text())
    for f in files: write(f's{f.s}.cc', f.text())

def reached(up):
    todo, all = list(up), set()
    while todo:
        j = todo.pop()
        if j not in all: all.add(j); todo += headers[j].up
    return all

made = {}
def reference():
    def one(name, up):
        key = hashlib.sha1('\0'.join([open(name).read(), *(headers[j].text() for j in sorted(reached(up)))]).encode()).hexdigest()
        if made.get(name) == key: return
        subprocess.run([CLANG, *FLAGS, '-c', name, '-o', f'ref/{name}.o'], check=True); made[name] = key
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool: list(pool.map(lambda a: one(*a), [('main.cc', [])] + [(f's{f.s}.cc', f.up) for f in files]))
    subprocess.run([CLANG, *FLAGS, '-o', 'ref/app', *(f'ref/{n}.o' for n in sources)], check=True)

def output(app):
    r = subprocess.run([app], capture_output=True, text=True); return f'{r.returncode}\n{r.stdout}'

headers, files = [Header(i) for i in range(HEADERS)], [File(s) for s in range(FILES)]
write('main.cc', '#include <cstdio>\n' + ''.join(f'unsigned run{s}(unsigned);\n' for s in range(FILES)) + 'int main() {\n' + ''.join(f'  printf("{s} %u\\n", run{s}({s}));\n' for s in range(FILES)) + '}\n')
sources = ['main.cc'] + [f's{s}.cc' for s in range(FILES)]
command = [CWK, '-v', '-objdir', 'o', '-o', 'app', '--', *FLAGS, *sources]
wrong = 0; times = []; compiled = []
for step in range(count + 1):
    what = 'first build' if not step else ', '.join((rnd.choice(headers) if rnd.random() < .7 else rnd.choice(files)).edit() for _ in range(rnd.choice([1, 1, 1, 2])))
    write_all(); reference(); t = time.time(); r = subprocess.run(command, capture_output=True, text=True); t = time.time() - t
    n = re.search(r'(\d+) of \d+ files compiled', r.stderr); n = int(n[1]) if n else 0; later = re.search(r'(\d+) files wait', r.stderr); later = int(later[1]) if later else 0
    want = output('ref/app'); got = output('./app') if not r.returncode else ''; ok = got == want
    if ok and rnd.random() < float(os.environ.get('PAUSE', '.4')): # the program after what compiles later has to be right too
        for _ in range(6): time.sleep(.5); ok &= output('./app') == want
        what += ', and later'
    wrong += not ok; times.append(t); compiled.append(n)
    print(f'{"right" if ok else "WRONG"} {step:3} {n:2} files, {later:2} later, {t:5.2f} s: {what}', flush=True)
    if not ok:
        if os.environ.get('STOP'): subprocess.run(['pkill', '-KILL', '-x', os.path.basename(CWK)[:15]]); print('\n'.join(f'  {a} instead of {b}' for a, b in zip(got.split('\n'), want.split('\n')) if a != b)); print(r.stderr[-6000:], d, 'has it as it is now', flush=True); os._exit(1)
        print(r.stderr[-3000:]); print('\n'.join(f'  {a} instead of {b}' for a, b in zip(output('./app').split('\n'), want.split('\n')) if a != b))
        subprocess.run([CWK, '-stop', '-objdir', 'o']); shutil.rmtree('o', ignore_errors=True) # a clean start for the next step
log = open('o/confirm.log').read() if os.path.exists('o/confirm.log') else ''
subprocess.run([CWK, '-stop', '-objdir', 'o']); os.chdir('/'); shutil.rmtree(d, ignore_errors=True)
failed = log.count('LINK FAILED')
print(f'seed {seed}: {count} edits, {wrong} wrong, {failed} failed links after the answer, median {sorted(times[1:])[len(times) // 2 - 1]:.2f} s with {sorted(compiled[1:])[len(times) // 2 - 1]} files')
sys.exit(1 if wrong or failed else 0)
