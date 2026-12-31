# Live updates (-live): a running program gets edits of many kinds and keeps its data.
# Usage: 66-live.py CWK [-backend llvm] [-- FLAGS]. Environment: DIR (work folder), ONLY (names of cases), N (edits of the case with threads)
import os, re, shutil, subprocess, sys, tempfile, time

cwk, rest = os.path.realpath(sys.argv[1]), sys.argv[2:]
at = rest.index('--') if '--' in rest else len(rest)
options, flags = rest[:at], rest[at + 1:]
root = os.path.realpath(os.environ.get('DIR') or tempfile.mkdtemp())
env = dict(os.environ, CWK_CACHE='')
wrong = steps = 0

# Each program answers a line of input with the result of ask().
MAIN = '''#include <cstdio>
#include <string>
std::string ask();
int main() { char line[100]; while (fgets(line, sizeof line, stdin)) { std::string s = ask(); puts(s.c_str()); fflush(stdout); } puts("end"); }
'''


class Case:
    def __init__(self, name, files, extra=()):
        self.name, self.dir = name, f'{root}/{name}'
        shutil.rmtree(self.dir, ignore_errors=True)
        os.makedirs(self.dir)
        self.files, self.extra = {}, list(extra)
        for f, text in {'main.cc': MAIN, **files}.items(): self.write(f, text)
        self.log, self.fails = '', False
        self.build()
        self.p = subprocess.Popen(['./app'], cwd=self.dir, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)

    def write(self, f, text):
        self.files[f] = text
        with open(f'{self.dir}/{f}.new', 'w') as o: o.write(text)
        os.rename(f'{self.dir}/{f}.new', f'{self.dir}/{f}')

    def build(self):
        sources = [f for f in self.files if f.endswith(('.cc', '.c'))]
        r = subprocess.run([cwk, '-live', *options, '-o', 'app', '--', '-w', '-std=c++20', '-pthread', *flags, *self.extra, *sources], cwd=self.dir, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=120)
        self.log = r.stdout
        if r.returncode and not self.fails: self.bad(f'the build fails: {self.log[:1500]}')
        return r.returncode

    def bad(self, why):
        global wrong
        wrong += 1
        print(f'WRONG {self.name}: {why}', flush=True)

    def answer(self):
        try:
            self.p.stdin.write('\n'), self.p.stdin.flush()
            return self.p.stdout.readline().rstrip('\n')
        except OSError: return ''

    def expect(self, want, restart=False):
        global steps
        steps += 1
        got = self.answer()
        if got != want: self.bad(f'{got!r} instead of {want!r}, exit {self.p.poll()}, cwk said {self.log!r}')
        if ('needs a restart' in self.log) != restart: self.bad(f'restart {"" if restart else "not "}expected, cwk said {self.log!r}')

    # Replaces text and shows that the process has it.
    def edit(self, f, old, new, want, restart=False):
        if old not in self.files[f]: raise SystemExit(f'{self.name}: no {old!r} in {f}')
        self.write(f, self.files[f].replace(old, new))
        self.build()
        self.expect(want, restart)

    def end(self):
        try: self.p.communicate('', timeout=10)
        except (subprocess.TimeoutExpired, ValueError): self.p.kill()
        if self.p.returncode: self.bad(f'the program ends with {self.p.returncode}')
        subprocess.run([cwk, '-live', *options, '-o', 'app', '-stop', '--', '-w', '-std=c++20', '-pthread', *flags, *self.extra, *[f for f in self.files if f.endswith(('.cc', '.c'))]], cwd=self.dir, env=env)


def body():
    c = Case('body', {'a.cc': '''#include <string>
#include <vector>
int calls = 0; std::vector<int> all;
static int step(int x) { static int before = 100; before += x; return before; }
std::string ask() { ++calls; all.push_back(calls); return std::to_string(calls) + " " + std::to_string(step(1)) + " " + std::to_string(all.size()); }
'''})
    c.expect('1 101 1')
    c.edit('a.cc', 'before += x;', 'before += 10 * x;', '2 111 2')
    c.edit('a.cc', '" " + std::to_string(all.size())', '" of " + std::to_string(all.size())', '3 121 of 3')
    time.sleep(1)  # the whole file has compiled now
    c.edit('a.cc', '10 * x', '100 * x', '4 221 of 4')
    c.edit('a.cc', '" of "', '" in "', '5 321 in 5')
    c.end()


def new():
    c = Case('new', {'a.cc': '''#include <string>
int calls = 0;
std::string ask() { ++calls; return std::to_string(calls); }
'''})
    c.expect('1')
    c.edit('a.cc', 'std::string ask() {', '''int more = 40; std::string name = "n" + std::to_string(calls + 5); static const char *const words[] = {"zero", "one", "two"};
static std::string help(int x) { static std::string s = name + "!"; ++more; return s + std::to_string(x + more) + words[x % 3]; }
std::string ask() {''', '2')
    c.edit('a.cc', 'return std::to_string(calls);', 'return help(calls) + std::to_string(calls);', 'n6!44zero3')
    c.edit('a.cc', 'return s + std::to', 'return "<" + s + std::to', '<n6!46one4')
    c.edit('a.cc', 'int calls = 0;', '#include <cmath>\n#include <map>\n#include <sstream>\nint calls = 0;', '<n6!48two5')
    c.edit('a.cc', 'return help(calls)', 'std::map<int, std::string> m; m[calls] = "map"; std::ostringstream o; o << std::cos(0.0 * calls) << m.begin()->second; return o.str() + help(calls)', '1map<n6!50zero6')
    c.end()


def exceptions():
    c = Case('exceptions', {'a.cc': '''#include <stdexcept>
#include <string>
struct Mark { int &n; ~Mark() { ++n; } };
int marks = 0; struct Own { int v; };
void thrower(int k) { Mark m{marks}; if (k > 0) throw std::runtime_error("old"); }
void between(int k) { Mark m{marks}; thrower(k); }
std::string ask() { try { between(1); } catch (std::exception &e) { return e.what() + std::to_string(marks); } catch (Own &o) { return "own" + std::to_string(o.v); } return "none"; }
'''})
    c.expect('old2')
    c.edit('a.cc', '"old"', '"new"', 'new4')
    c.edit('a.cc', 'thrower(k); }', 'thrower(k + 1); }', 'new6')
    c.edit('a.cc', 'e.what() +', 'std::string("caught ") + e.what() +', 'caught new8')
    c.edit('a.cc', 'throw std::runtime_error("new")', 'throw Own{k}', 'own2')
    c.end()


def header():
    c = Case('header', {'h.h': '''#pragma once
#include <string>
inline int twice(int x) { return 2 * x; }
template <class T> T add(T a, T b) { return a + b; }
struct Shape { virtual ~Shape() {} virtual int area() const { return 1; } int side = 3; int size() const { return side; } };
struct Square : Shape { int area() const override { return side * side; } };
inline int count() { static int n = 0; return ++n; }
''', 'a.cc': '''#include "h.h"
int other(); Shape *shape = new Square;
std::string ask() { return std::to_string(twice(5)) + " " + std::to_string(add(1, 2)) + " " + std::to_string(shape->area()) + " " + std::to_string(shape->size()) + " " + std::to_string(count()) + " " + std::to_string(other()); }
''', 'b.cc': '''#include "h.h"
int other() { return twice(7) + add(3, 4) + count(); }
'''})
    c.expect('10 3 9 3 1 23')
    c.edit('h.h', 'return 2 * x;', 'return 3 * x;', '15 3 9 3 3 32')
    c.edit('h.h', 'return a + b;', 'return a - b;', '15 -1 9 3 5 26')
    c.edit('h.h', 'return side * side;', 'return side * side * 10;', '15 -1 90 3 7 28')
    c.edit('h.h', 'return ++n;', 'return n += 10;', '15 -1 90 3 18 48')
    time.sleep(1)
    c.edit('h.h', 'return side; }', 'return side + 1; }', '15 -1 90 4 38 68')
    c.end()


def layout():
    c = Case('layout', {'a.cc': '''#include <string>
enum Kind { Red, Green };
struct Ball { int x = 1, y = 2; Kind kind = Green; };
Ball *ball = new Ball; long total = 5;
std::string ask() { ball->x++; return std::to_string(ball->x) + std::to_string(ball->y) + std::to_string(ball->kind) + std::to_string(total); }
'''})
    c.expect('2215')
    c.edit('a.cc', 'int x = 1, y = 2;', 'int x = 1, z = 7, y = 2;', '3215', True)
    c.edit('a.cc', 'int x = 1, z = 7, y = 2;', 'int y = 2, x = 1;', '4215', True)
    c.edit('a.cc', 'int y = 2, x = 1;', 'int x = 1, y = 2;', '5215')
    c.edit('a.cc', 'enum Kind { Red, Green };', 'enum Kind { Blue, Red, Green };', '6215', True)
    c.edit('a.cc', 'enum Kind { Blue, Red, Green };', 'enum Kind { Red, Green, Blue };', '7215')
    c.edit('a.cc', 'long total = 5;', 'double total = 5;', '8215', True)
    c.edit('a.cc', 'double total = 5;', 'long total = 6;', '9215')
    c.edit('a.cc', 'ball->x++;', 'ball->x += 11; total++;', '20216')
    c.end()


def names():  # the same local names in two files, constants, function pointers
    one = '''#include <string>
static int value = %d; static const int table[] = {1, 2, 3}; namespace { int hidden = %d; int get() { return ++hidden; } }
static int help() { return ++value; }
int f%d() { return help() * 1000 + get() + table[1]; }
'''
    c = Case('names', {'a.cc': one % (10, 100, 1), 'b.cc': one % (20, 200, 2), 'c.cc': '''#include <string>
int f1(); int f2(); int (*kept)() = f1; bool same();
std::string ask() { return std::to_string(f1()) + " " + std::to_string(f2()) + (kept == f1 && same() ? " same" : " other"); }
''', 'd.cc': 'int f1(); extern int (*kept)(); bool same() { return kept == f1; }\n'})
    c.expect('11103 21203 same')
    c.edit('b.cc', 'return help() * 1000', 'return help() * 10000', '12104 220204 same')
    c.edit('a.cc', '{1, 2, 3}', '{1, 5, 3}', '13108 230205 same')
    c.edit('a.cc', 'return ++value;', 'return value += 2;', '15109 240206 same')
    c.edit('d.cc', 'return kept == f1;', 'return f1 == kept;', '17110 250207 same')
    c.edit('a.cc', '+ table[1]', '+ table[1] * 0 + table[0]', '19107 260208 same')
    c.end()


def lambdas():
    c = Case('lambdas', {'a.cc': '''#include <functional>
#include <string>
int n = 0;
static std::function<int()> make(int k) { return [k] { return k + n; }; }
std::function<int()> kept = make(100);
std::string ask() { ++n; auto f = [](int x) { return x * 2; }; return std::to_string(kept()) + " " + std::to_string(f(n)); }
'''})
    c.expect('101 2')
    c.edit('a.cc', 'return x * 2;', 'return x * 3;', '102 6')
    c.edit('a.cc', 'return k + n;', 'return k + n + 1000;', '1103 9')
    c.edit('a.cc', 'auto f = [](int x)', 'auto g = [](int y) { return y + 7; }; auto f = [&](int x)', '1104 12')
    c.edit('a.cc', 'std::to_string(f(n))', 'std::to_string(f(g(n)))', '1105 36')
    c.end()


def threads():
    c = Case('threads', {'a.cc': '''#include <atomic>
#include <string>
#include <thread>
#include <vector>
std::atomic<long> calls{0}, errors{0}; thread_local int own = 5; std::atomic<bool> stop{false};
int work(int x) { return x + 1000; }
int middle(int x) { int r = work(x); own++; return r; }
struct Pool { std::vector<std::thread> t; Pool() { for (int i = 0; i < 4; ++i) t.emplace_back([] { while (!stop) { int r = middle(1); if (r <= 1000 || r > 9001) ++errors; ++calls; } }); } ~Pool() { stop = true; for (auto &x : t) x.join(); } } pool;
std::string ask() { static long before = 0; long now = calls; bool moved = now > before; before = now; return std::to_string(work(0)) + (moved ? " moves " : " stands ") + std::to_string(errors) + (own == 5 ? " own" : " changed"); }
'''})
    time.sleep(.1)
    c.expect('1000 moves 0 own')
    for k in range(int(os.environ.get('N', 60))):
        c.edit('a.cc', f'return x + {1000 + k};', f'return x + {1001 + k};', f'{1001 + k} moves 0 own')
        if c.p.poll() is not None: break
        time.sleep((k % 7) * .02)
    c.edit('a.cc', 'own++; return r;', 'own++; ++own; return r;', f'{1000 + int(os.environ.get("N", 60))} moves 0 own')
    c.end()


def c_files():
    c = Case('c', {'c.c': '''#include <stdio.h>
static int n = 0; static int next(void) { return ++n; }
int from_c(char *to) { return sprintf(to, "c%d", next()); }
''', 'a.cc': '''#include <string>
extern "C" int from_c(char *to);
std::string ask() { char b[100]; from_c(b); return b; }
'''})
    c.expect('c1')
    c.edit('c.c', '"c%d"', '"C%d"', 'C2')
    c.edit('c.c', 'return ++n;', 'return n += 5;', 'C7')
    c.edit('a.cc', 'return b;', 'return std::string(b) + "+";', 'C12+')
    c.end()


def switches():
    cases = ' '.join(f'case {i}: return "{chr(97 + i) * 3}";' for i in range(12))
    c = Case('switches', {'a.cc': f'''#include <string>
int n = 0;
const char *word(int k) {{ switch (k) {{ {cases} default: return "none"; }} }}
double scale(double x) {{ return x * 1.5 + 0.25; }}
std::string ask() {{ return std::string(word(n++ % 13)) + std::to_string(scale(n)); }}
'''})
    c.expect('aaa1.750000')
    c.edit('a.cc', 'return "none";', 'return "nothing";', 'bbb3.250000')
    c.edit('a.cc', '"ccc"', '"three"', 'three4.750000')
    c.edit('a.cc', 'x * 1.5 + 0.25', 'x * 2.5 + 0.125', 'ddd10.125000')
    c.end()


def files():  # a function that no file of the program had, and one from another file
    c = Case('files', {'a.cc': '''#include <string>
int unused(int); int n = 0;
std::string ask() { return std::to_string(++n); }
''', 'b.cc': 'int kept = 7;\nint unused(int x) { return x * kept++; }\n'})
    c.expect('1')
    c.edit('a.cc', 'std::to_string(++n)', 'std::to_string(unused(++n))', '14')
    c.edit('b.cc', 'int unused(int x) {', 'int fresh(int x) { return x + kept; }\nint unused(int x) {', '24')
    c.edit('a.cc', 'int unused(int);', 'int unused(int); int fresh(int);', '36')
    c.edit('a.cc', 'unused(++n)', 'fresh(++n)', '15')
    c.end()


def errors():  # an edit that does not compile leaves the process alone
    c = Case('errors', {'a.cc': '#include <string>\nint n = 0;\nstd::string ask() { return std::to_string(++n); }\n'})
    c.expect('1')
    c.write('a.cc', c.files['a.cc'].replace('++n)', '++n'))
    c.fails = True
    if not c.build(): c.bad('the error is not reported')
    c.fails = False
    c.log = ''
    c.expect('2')
    c.edit('a.cc', 'std::to_string(++n', 'std::to_string(10 * ++n)', '30')
    c.end()


all_cases = {k: v for k, v in globals().items() if k in ('body', 'new', 'exceptions', 'header', 'layout', 'names', 'lambdas', 'threads', 'c_files', 'switches', 'files', 'errors')}
from concurrent.futures import ThreadPoolExecutor
chosen = os.environ.get('ONLY', ' '.join(all_cases)).split()
with ThreadPoolExecutor(4) as pool: list(pool.map(lambda k: all_cases[k](), chosen))
print(f'{steps} steps, {wrong} wrong')
sys.exit(wrong != 0)
