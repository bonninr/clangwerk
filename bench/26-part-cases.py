# Function-level edits of a file with everything that ties functions of a file together: static functions and variables,
# unnamed namespaces, static variables in functions, lambdas, exceptions, virtual functions, constructors, threads.
# After each edit the program must print the same as one that is compiled whole. Usage: 26-part-cases.py CWK
# CWK_FLAGS: more compiler flags. CWK_RUN: what runs the programs, such as an emulator. CWK_CASES: the work directory.
import os, shlex, shutil, subprocess, sys, time
os.environ['CWK_CACHE'] = '' # builds from nothing are from nothing
cwk = os.path.abspath(sys.argv[1]); D = os.environ.get('CWK_CASES', '/root/w/cases')
flags, runner = shlex.split(os.environ.get('CWK_FLAGS', '')), shlex.split(os.environ.get('CWK_RUN', ''))
subprocess.run([cwk, '-stop', '-objdir', D + '/o'], capture_output=True); shutil.rmtree(D, ignore_errors=True); os.makedirs(D); os.chdir(D)
open('h.h', 'w', newline='\n').write('''#pragma once
#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#include <cstdio>
static const std::string kHeader = std::string("header-") + "constant";
static int header_count = 0;
inline int &shared_count() { static int n = 100; return n; }
struct Base { virtual ~Base(); virtual int f() const = 0; virtual std::string name() const { return "base"; } };
struct Other { int x = 3; virtual int g() { return x; } virtual ~Other() {} };
template <class T> T twice(T x) { return x + x; }
int from_b(int);
''')
open('b.cc', 'w', newline='\n').write('#include "h.h"\nint from_b(int x) { shared_count() += x; return x * 2; }\n')
A = '''#include "h.h"
namespace {
int counter = 5;
struct Hidden : std::runtime_error { using runtime_error::runtime_error; };
struct Impl : Base, Other { int v; Impl(int v) : v(v) {} int f() const override { return v; } int g() override { return v * 10; } };
int hidden(int x) { return x + counter; }
template <class T> std::string show(const T &x) { return "<" + std::to_string(x) + ">"; }
}
static std::vector<int> list = {3, 1, 2};
static thread_local int per_thread = 7;
thread_local std::string thread_name = "main";
static int helper(int x);
static auto global_lambda = [](int x) { static int calls = 0; return x + ++calls; };
Base::~Base() {}
struct Tracker { std::string s; Tracker(const char *t) : s(t) { printf("made %s\\n", t); } ~Tracker() { printf("gone %s\\n", s.c_str()); } };
static Tracker tracker("tracker");
class Machine {
public:
  Machine(int a, int b) : a_(a), b_{b} { total_ += a; }
  ~Machine() { printf("machine %d\\n", total_); }
  int run(int n) { int s = 0; for (int i = 0; i < n; ++i) s += step(i); return s; }
  static int total() { return total_; }
private:
  int step(int i) { return i * a_ + b_; }
  int a_, b_;
  static int total_;
};
int Machine::total_ = 1;
int unused_before(int x) { return x - 1; }
static int never_used(int x) { return x * 1000; }
static void thrower(int x) { if (x > 2) throw Hidden("hidden " + std::to_string(x)); }
static int catcher(int x) {
  try { thrower(x); } catch (const Hidden &e) { printf("caught %s\\n", e.what()); return 1; } catch (...) { return 2; }
  return 0;
}
static int counts() { static int n = 0; return ++n; }
static int helper(int x) { counter += x; return counter; }
static std::string sorted() {
  std::sort(list.begin(), list.end(), [](int a, int b) { return a < b; });
  std::string s; for (int i : list) s += std::to_string(i); return s;
}
static int thread_work() { int r = 0; std::thread t([&] { per_thread += 1; r = per_thread; thread_name = "worker"; }); t.join(); return r + per_thread; }
static int (*pointer)(int) = hidden;
static bool same_pointer() { return pointer == hidden; }
int main() {
  Machine m(2, 3);
  std::unique_ptr<Base> b(new Impl(4));
  printf("%d %d %s\\n", b->f(), dynamic_cast<Other *>(b.get())->g(), b->name().c_str());
  printf("%d %d %d\\n", helper(1), hidden(2), m.run(5));
  printf("%d %d\\n", catcher(1), catcher(3));
  printf("%s %s\\n", sorted().c_str(), show(5).c_str());
  printf("%d %d %d\\n", counts(), counts(), global_lambda(10));
  printf("%s %d %d %s\\n", kHeader.c_str(), ++header_count, thread_work(), thread_name.c_str());
  printf("%d %d %d\\n", from_b(4), shared_count(), twice(21));
  printf("%d %d %d\\n", same_pointer(), pointer(1), Machine::total());
}
'''
open('a.cc', 'w', newline='\n').write(A)
def build(o, *env):
    t = time.time(); r = subprocess.run([cwk, *(['-v'] if o == 'o' else ['-once']), '-objdir', o, '-o', 'app.' + o, '--', '-O0', '-std=c++20', '-w', *flags, 'a.cc', 'b.cc'], capture_output=True, text=True); return r.returncode, time.time() - t, r.stderr
def run(o): r = subprocess.run([*runner, './app.' + o], capture_output=True, text=True); return r.returncode, r.stdout
E = [ # name, old text, new text
 ('static function', 'counter += x; return counter;', 'counter += x * 2; header_count += 10; return counter;'),
 ('constructor body', '{ total_ += a; }', '{ total_ += a * 7; counter += 1; }'),
 ('constructor initializers', ': a_(a), b_{b} {', ': a_(a + 1), b_{b * 2} {'),
 ('destructor', 'printf("machine %d\\n", total_)', 'printf("machine! %d\\n", total_ + counter)'),
 ('private method in class', 'return i * a_ + b_;', 'return i * a_ - b_ + hidden(0);'),
 ('virtual function', 'return v * 10;', 'return v * 20 + x;'),
 ('throws a hidden type', 'throw Hidden("hidden "', 'throw Hidden("very hidden "'),
 ('catches a hidden type', 'return 1; } catch (...)', 'return 11; } catch (...)'),
 ('static variable, new type', 'static int n = 0; return ++n;', 'static double n = 0.5; n += 1; return int(n * 10);'),
 ('lambda in a function', 'return a < b;', 'return a > b;'),
 ('second lambda', 'std::string s; for (int i : list)', 'auto f = [](int x) { return x + 1; }; std::string s; for (int i : list) i = f(i),'),
 ('thread', 'per_thread += 1; r', 'per_thread += 5; r'),
 ('thread_local with a constructor', 'thread_name = "worker"', 'thread_name = "worker " + thread_name'),
 ('main', 'Machine m(2, 3);', 'Machine m(2, 3); static int k = 4; printf("k %d\\n", ++k); header_count += k;'),
 ('calls a function that nobody used', 'return pointer == hidden;', 'return pointer == hidden && never_used(1) == 1000;'),
 ('calls a function of another object', 'return x - 1;', 'return from_b(x) - 1;'),
 ('new template instance', 'return "<" + std::to_string(x) + ">";', 'return "[" + std::to_string(x) + "]";'),
 ('instance of a template with a new type', 'printf("%s %s\\n", sorted()', 'printf("%s %f\\n", show(2.5).c_str(), twice(1.25)); printf("%s %s\\n", sorted()'),
 ('uses a new class of the library', 'counter += x; return counter;', 'std::map<std::string, std::function<int()>> m; m["a"] = [&] { return x; }; counter += m["a"](); return counter;'),
 ('several functions', 'return x + counter;', 'return x - counter;', 'return v; }', 'return v + 1; }', 'int s = 0; for', 'int s = 9; for'),
 ('new lines', 'int s = 0; for', '\n\n  // text\n  int s = 1;\n  for'),
 ('a brace on an edited line', 'if (x > 2) throw', 'if (x > 0) throw'),
 ('a block around code', '++calls;', '++calls;'),
 ('signature', 'static int catcher(int x) {', 'static int catcher(long x) {'),
 ('a new function', 'static int counts()', 'static int more() { return 5; }\nstatic int counts()'),
 ('global variable', 'int counter = 5;', 'int counter = 6;'),
 ('body moved to the next function', 'return x + counter; }\ntemplate', 'return x + counter; }\nint hidden2(int x) { return 1; }\ntemplate'),
 ('comment', '// nothing', '// nothing'),
 ('goto', 'int s = 0; for', 'int s = 0; void *p = &&end; if (n > 99) goto *p; end: for'),
 ('abort in new code', 'int unused_before(int x) {', 'int unused_before(int x) { if (x == 12345) abort();'),
]
code, t, log = build('o'); assert not code, log; first = run('o'); time.sleep(3); bad = parts = 0
def edit(name, text):
    global bad, parts
    open('a.cc', 'w', newline='\n').write(text); code, t, log = build('o'); mine = run('o'); wc, _, wlog = build('whole'); right = run('whole'); part = 'whole file' not in log and 'do not link' not in log and not code; parts += part
    why = next((l.split('whole file: ')[1] for l in log.splitlines() if 'whole file: ' in l), next((l for l in log.splitlines() if 'undefined' in l or 'duplicate' in l), ''))
    ok = code == wc and (code or mine == right); bad += not ok; print(f'{"right" if ok else "WRONG"} {"part " if part else "whole"} {t:.2f} s {name} {why[:140]}', flush=True)
    if not ok: print(code, wc, log[-600:] if code != wc else '\n'.join(f'  {a}  |  {b}' for a, b in zip(mine[1].splitlines() + [str(mine[0])], right[1].splitlines() + [str(right[0])]) if a != b))
for name, *changes in E:
    text = A
    for old, new in zip(changes[::2], changes[1::2]):
        assert old in text or old == new, (name, old); text = text.replace(old, new, 1)
    edit(name, text)
    if hash(name) % 2: time.sleep(.6) # sometimes the background compile finishes
edit('back', A); T = A # and one after the other, each on top of the last
for name, *changes in E:
    U = T
    for old, new in zip(changes[::2], changes[1::2]): U = U.replace(old, new, 1)
    if U != T: T = U; edit('+ ' + name, T)
subprocess.run([cwk, '-stop', '-objdir', 'o']); print(f'{bad} wrong, {parts} as parts')
