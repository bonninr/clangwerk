# Edits of every kind of function in a source file, at each level
# Usage: 39-edits-in-a-file.py CWK [KIND...]. LEVELS=-O3 does one level, DIR is the work folder
# '##' in the text stands for new functions, '%%' for calls of them, '~~' for a new overload
# After each edit the program has to print what the same text prints when Clang compiles it
import concurrent.futures, os, platform, re, shutil, subprocess, sys, time
os.environ.update(CWK_CACHE='', CWK_KEEP_CODE='1'); os.environ.setdefault('CWK_VERIFY', '1') # keeps the code of small files too
cwk, only, W = sys.argv[1], sys.argv[2:], os.environ.get('DIR', '/root/w/t39')
CLANG, LEVELS = os.environ.get('CLANG', '/root/llvm-rel/bin/clang++'), os.environ.get('LEVELS', '-O0 -O3').split()
# Text of the file, and what main adds up. An edit changes 1111 to 2222 and back, and @@ to more and more lines
K = {
 'function': ('int f() { @@ return 1111; }', 'f()'),
 # What the optimizer knew about a function or a variable is wrong after the edit
 'function that gets an effect': ('int n; __attribute__((noinline)) int f(int a) { @@ if (1111 == 2222) n += 7; return 3; }\n__attribute__((noinline)) int g() { f(1); return n; }', 'g()'),
 'function with one result': ('int n; __attribute__((noinline)) int f(int a) { @@ n += a; return 1111; }\n__attribute__((noinline)) int g() { return f(1) * 2; }', 'g()'),
 'parameter that gets a use': ('int n; __attribute__((noinline)) int f(int a) { @@ if (1111 == 2222) return a; return n; }\n__attribute__((noinline)) int g(int x) { return f(x * 3); }', 'g(5)'),
 'function that starts to throw': ('int n; __attribute__((noinline)) int f(int a) { @@ if (1111 == 2222) throw 1; return a; }\n__attribute__((noinline)) int g() { try { return f(4); } catch (int) { return 77; } }', 'g()'),
 'one more value for a static function': ('int n; static __attribute__((noinline)) int f(int a) { n += a; return n; }\n__attribute__((noinline)) int g() { return f(1); }\n__attribute__((noinline)) int h() { @@ return f(1111 / 1000); }', '(g(), h())'),
 'static function with a changed caller': ('int n; static __attribute__((noinline)) int f(int a, int b) { n += a; return n; }\n__attribute__((noinline)) int g() { return f(1, 7); }\n__attribute__((noinline)) int h(int k) { @@ return f(k, 1111); }', '(g(), h(3))'),
 'static variable that gets a value': ('static int v = 3; __attribute__((noinline)) int g() { return v; }\n__attribute__((noinline)) int f() { @@ if (1111 == 2222) v = 9; return 1; }', '(f(), g())'),
 'static variable that nobody read': ('static int v; __attribute__((noinline)) void g(int a) { v = a; }\n__attribute__((noinline)) int f() { @@ return 1111 == 2222 ? v : 1; }', '(g(8), f())'),
 'static variable with two values': ('static int v; __attribute__((noinline)) int g() { return v ? 5 : 3; }\n__attribute__((noinline)) int f(int a) { @@ v = a ? 1111 : 0; return v; }', '(f(1), g()) + f(1)'),
 'address of a static function': ('static int a(int x) { @@ return x + 1111; }\n__attribute__((noinline)) int (*get())(int) { return a; }\n__attribute__((noinline)) int f(int (*p)(int)) { return p == a ? a(1) : 0; }', 'f(get())'),
 'table of static functions': ('static int a() { @@ return 1111; }\nstatic int b() { return 3; }\nstatic int (*const table[])() = {a, b};\n__attribute__((noinline)) int g(int i) { return table[i](); }\n__attribute__((noinline)) int h() { return table[0](); }', 'g(0) + g(1) + h()'),
 'function with a jump table': ('int n; __attribute__((noinline)) int s(int a) { n += a; return n; }\n__attribute__((noinline)) int f(int a) { @@ switch (a) { case 0: return s(1111); case 1: return s(5) + 1; case 2: return s(6) * 3; case 3: return s(7) - 2; case 4: return s(8) * 7; case 5: return s(9) ^ 5; } return 0; }\n__attribute__((noinline)) int g(int a) { switch (a) { case 0: return s(1); case 1: return s(5) + 4; case 2: return s(6) * 9; case 3: return s(7) - 5; case 4: return s(8) * 8; case 5: return s(9) ^ 4; } return f(a - 6); }', 'f(0) + f(4) + g(3) + g(6)'),
 'constant that has an address': ('extern const int k; static const int t[] = {1, 2, 1111}; __attribute__((noinline)) const int *g() { return t; }\n__attribute__((noinline)) int f(int a) { @@ return g() == t ? t[a] + 1111 : 0; }', 'f(2)'),
 'static function': ('static int f() { @@ return 1111; }', 'f() + f()'),
 'static function with a parameter': ('static int f(int a, int b) { @@ return a * 1111 + b; }\nint g(int a) { return f(a, 1) + f(a, 1); }', 'g(2)'),
 'function that another one inlines': ('int f() { @@ return 1111; }\nint g() { return f() + 1; }', 'g() + f()'),
 'function in an anonymous namespace': ('namespace { int f() { @@ return 1111; } }', 'f()'),
 'method': ('struct S { int v = 3; int f(); };\nint S::f() { @@ return v + 1111; }', 'S().f()'),
 'method in its class': ('struct S { int v = 3; int f() { @@ return v + 1111; } };', 'S().f()'),
 'method of an anonymous class': ('namespace { struct S { int v = 3; int f(); }; }\nint S::f() { @@ return v + 1111; }', 'S().f()'),
 'virtual method': ('struct B { virtual int f() { return 1; } virtual ~B() {} };\nstruct S : B { int f() override; };\nint S::f() { @@ return 1111; }\nB *make() { return new S; }', 'make()->f()'),
 'virtual method in its class': ('struct B { virtual int f() { return 1; } virtual ~B() {} };\nstruct S : B { int f() override { @@ return 1111; } };\nB *make() { return new S; }', 'make()->f()'),
 'constructor': ('struct S { int v; S(); };\nS::S() : v(5) { @@ v += 1111; }', 'S().v'),
 'constructor with a list': ('struct S { int v; std::string s; S(int a); };\nS::S(int a) : v(a + 1111), s("x") { @@ }', 'S(1).v + int(S(2).s.size())'),
 'constructor in its class': ('struct S { int v; S() : v(5) { @@ v += 1111; } };', 'S().v'),
 'constructor with a virtual base': ('struct B { int b = 1; virtual ~B() {} };\nstruct S : virtual B { int v; S(); };\nS::S() { @@ v = 1111; }\nstruct T : S {};', 'S().v + T().v'),
 'destructor': ('int gone;\nstruct S { ~S(); };\nS::~S() { @@ gone += 1111; }\nint g() { { S s; } return gone; }', 'g()'),
 'virtual destructor': ('int gone;\nstruct B { virtual ~B() {} };\nstruct S : B { ~S(); };\nS::~S() { @@ gone += 1111; }\nint g() { B *b = new S; delete b; return gone; }', 'g()'),
 'operator': ('struct S { int v = 1; S operator+(const S &o) const; };\nS S::operator+(const S &o) const { @@ S r; r.v = v + o.v + 1111; return r; }', '(S() + S()).v'),
 'conversion': ('struct S { operator int() const; };\nS::operator int() const { @@ return 1111; }', 'int(S())'),
 'static variable inside': ('int f() { static int n = 1111; @@ return n++; }', 'f() + f()'),
 'static variable with start-up code': ('int start() { return 7; }\nint f() { static int n = start() + 1111; @@ return n++; }', 'f() + f()'),
 'static object inside': ('int f() { static std::string s(1111, \'x\'); @@ s += "y"; return int(s.size()); }', 'f() + f()'),
 'static variable of an inline function': ('inline int f() { static int n = 1111; @@ return n++; }\nint g() { return f(); }', 'f() + g()'),
 'variable of the file': ('static int n = 5;\nvoid set(int a) { n = a; }\nint f() { @@ return n += 1111; }', '(set(3), f()) + f() + n'),
 'variable that only starts to be written': ('static int n = 5;\nint get() { return n; }\nint f() { @@ if (1111 == 2222) n = 9; return get(); }', 'f() + get()'),
 'variable of each thread': ('static thread_local int n = 5;\nint f() { @@ return n += 1111; }', 'f() + f()'),
 'text': ('const char *f() { @@ return "a 1111"; }\nconst char *g() { return "b"; }', 'atoi(f() + 2) + int(strlen(g()))'),
 'constant table': ('int f(int i) { static const int t[] = {1, 1111, 3}; @@ return t[i]; }', 'f(1) + f(2)'),
 'lambda': ('int f(int a) { auto l = [a](int b) { return a * 1111 + b; }; @@ return l(1) + l(2); }', 'f(2)'),
 'lambda, another added before': ('int f(int a) { auto k = [a] { return a; }; auto l = [a](int b) { return a * 1111 + b; }; @@ return l(1) + k(); }\nint g(int a) { auto l = [a] { return a + 5; }; return l(); }', 'f(2) + g(1)'),
 'lambda in a std::function': ('int f(int a) { std::function<int(int)> l = [a](int b) { return a * 1111 + b; }; @@ return l(1) + l(2); }\nint g() { std::function<int()> l = [] { return 4; }; return l(); }', 'f(2) + g()'),
 'lambda in an algorithm': ('int f() { std::vector<int> v{3, 1, 2}; std::sort(v.begin(), v.end(), [](int a, int b) { return 1111 == 2222 ? a > b : a < b; }); @@ return v[0]; }', 'f()'),
 'lambda with any argument': ('int f() { auto l = [](auto a) { return int(a) + 1111; }; @@ return l(1) + l(2.5); }', 'f()'),
 'lambda in a method of a class': ('struct S { int f(int a) { auto l = [a](int b) { return a * 1111 + b; }; @@ return l(1); } };\nint g() { return S().f(3); }', 'S().f(2) + g()'),
 'lambda of the file': ('static auto l = [](int a) { return a + 1; };\nint f() { @@ return l(1111); }', 'f()'),
 'class inside': ('int f() { struct L { int v = 1111; int get() const { return v; } }; @@ return L().get(); }', 'f()'),
 'class inside that an algorithm takes': ('namespace lib { struct Key { int a; }; int f(std::vector<Key> &v, Key *k) { struct Order { int pad[1111 / 1000 * 4] = {}; int sign = 1111 == 2222 ? -1 : 1; bool operator()(const Key &x, const Key &y) const { return sign * x.a < sign * y.a; } }; @@ std::sort(v.begin(), v.end(), Order()); return v[0].a + k->a; } }\nint g() { std::vector<lib::Key> v; for (int i = 0; i < 40; ++i) v.push_back({i * 7 % 41}); lib::Key k{1000}; return lib::f(v, &k); }', 'g()'),
 'lambda with types of a namespace': ('namespace lib { struct Key { int a; }; struct Job { int n = 1; int f(std::vector<Key> &v, Key *k); }; int Job::f(std::vector<Key> &v, Key *k) { std::function<int(Key &, Key *)> l = [&](Key &x, Key *y) { return x.a * 1111 + y->a + n; }; @@ return l(v[0], k); } }\nint g() { std::vector<lib::Key> v(3); lib::Key k{7}; v[0].a = 2; return lib::Job().f(v, &k); }', 'g()'),
 'class with virtual methods inside': ('struct B { virtual int f() = 0; virtual ~B() {} };\nint f() { struct L : B { int f() override { return 1111; } }; @@ std::unique_ptr<B> b(new L); return b->f(); }', 'f()'),
 'call of a function that nobody used': ('static int h() { return 8; }\nint f() { @@ if (1111 == 2222) return h(); return 1; }', 'f()'),
 'call of a method that nobody used': ('struct S { int h() { return 8; } };\nint f() { @@ return 1111 == 2222 ? S().h() : 1; }', 'f()'),
 'template that is new': ('template <int N> int t() { return N + 1; }\nint f() { @@ return t<1111>(); }', 'f()'),
 'template of the library that is new': ('int f() { @@ std::map<int, int> m; m[1111] = 1; return m.begin()->first; }', 'f()'),
 'template in the file': ('template <class T> T t(T a) { @@ return a + 1111; }', 't(1) + int(t(2.0))'),
 'constexpr function': ('constexpr int f() { return 1111; }\nint a[f()];', 'int(sizeof a / sizeof *a) + f()'),
 'function with auto': ('auto f() { @@ return 1111; }\nint g() { return f(); }', 'f() + g()'),
 'function with auto, another type': ('auto f() { @@ if constexpr (1111 == 2222) return 2.5; else return 7; }\nint g() { return int(sizeof f()); }', 'g()'),
 'recursion': ('int f(int n) { @@ return n ? f(n - 1) + 1 : 1111; }', 'f(5)'),
 'recursion of two': ('int g(int n);\nint f(int n) { @@ return n ? g(n - 1) + 1 : 1111; }\nint g(int n) { return n ? f(n - 1) + 2 : 3; }', 'f(4) + f(5)'),
 'exception': ('int f(int a) { @@ try { if (a) throw std::runtime_error("1111"); } catch (const std::exception &e) { return atoi(e.what()); } return 0; }', 'f(1)'),
 'exception that is new': ('int f(int a) { @@ if (1111 == 2222 && a) throw 5; return 1; }\nint g() { try { return f(1); } catch (int i) { return i; } }', 'g()'),
 'type information': ('struct B { virtual ~B() {} };\nstruct S : B {};\nint f(B *b) { @@ return dynamic_cast<S *>(b) ? 1111 : 0; }', 'f(new S) + f(new B)'),
 'switch': ('int f(int a) { @@ switch (a) { case 0: return 5; case 1: return 1111; case 2: return 9; case 3: return 12; case 4: return 7; case 5: return 77; } return 0; }', 'f(1) + f(5)'),
 'computed goto': ('int f(int a) { static void *t[] = {&&x, &&y}; @@ goto *t[a]; x: return 1; y: return 1111; }', 'f(1)'),
 'inline assembler': ('int f(int a) { @@ int r; asm("movl %1, %0" : "=r"(r) : "r"(a + 1111)); return r; }', 'f(1)'),
 'another linker name': ('int f() asm("other_name");\nint f() { @@ return 1111; }', 'f()'),
 'C function': ('extern "C" int f() { @@ return 1111; }', 'f()'),
 'section': ('__attribute__((section("mine"))) int f() { @@ return 1111; }', 'f()'),
 'noinline': ('__attribute__((noinline)) int f() { @@ return 1111; }', 'f()'),
 'always_inline': ('__attribute__((always_inline)) inline int f() { @@ return 1111; }\nint g() { return f(); }', 'f() + g()'),
 'function that ends the program': ('[[noreturn]] void stop(int);\nint f(int a) { @@ if (a == 5) stop(1111); return 1111; }\nvoid stop(int) { exit(3); }', 'f(1)'),
 'variable number of arguments': ('int f(int n, ...) { @@ va_list l; va_start(l, n); int s = 1111; while (n--) s += va_arg(l, int); va_end(l); return s; }', 'f(2, 3, 4)'),
 'structure as a value': ('struct V { double a, b, c; };\nV f(V v) { @@ v.a += 1111; return v; }', 'int(f({1, 2, 3}).a)'),
 'coroutine': ('struct G { struct promise_type { int v; G get_return_object() { return {std::coroutine_handle<promise_type>::from_promise(*this)}; } std::suspend_never initial_suspend() { return {}; } std::suspend_always final_suspend() noexcept { return {}; } void return_value(int a) { v = a; } void unhandled_exception() {} }; std::coroutine_handle<promise_type> h; };\nG f() { @@ co_return 1111; }', 'f().h.promise().v'),
 'two functions at once': ('int f() { @@ return 1111; }\nstatic int h(int a) { return a + 1111; }\nint g() { return f() + h(2); }', 'g()'),
 'new function': ('int f() { return 5; }\n##', 'f()'),
 'new function that another one calls': ('##int gap;\nint f() { return 5 %%; }', 'f()'),
 'new static function': ('@S#int gap;\nint f() { return 5 %%; }', 'f()'),
 'new function in a namespace': ('namespace n {\n##int gap;\nint f() { return 5 %%; }\n}', 'n::f()'),
 'new overload': ('int v(long a) { return 1; }\n~~int f() { return v(3); }', 'f()'),
 'new function with a name that is known': ('int f() { return 5; }\n@N#', 'f()'),
 'vector code': ('int f(const int *p, int n) { @@ int s = 0; for (int i = 0; i < n; ++i) s += p[i] * 1111; return s; }\nint g() { int a[64]; for (int i = 0; i < 64; ++i) a[i] = i; return f(a, 64); }', 'g()'),
}
HEAD = ''.join(f'#include <{h}>\n' for h in 'algorithm coroutine cstdarg cstdio cstdlib cstring functional map memory stdexcept string vector'.split())

def text(kind, turn):
    code, sum_ = K[kind]
    if platform.machine() == 'aarch64': code = code.replace('movl %1, %0', 'mov %w0, %w1')
    code = code.replace('@@', ''.join(f'\n  puts("line {n}");' for n in range(turn)) + ('\n ' if turn else ''))
    new = lambda before, name: ''.join(f'{before}int {name}_{n}(int a) {{ static int k = {n}; auto l = [a] {{ return a + 1000; }}; return l() + k++; }}\n' for n in range(turn))
    code = code.replace('##', new('', 'added')).replace('@S#', new('static ', 'added')).replace('@N#', 'int shared(const char *a) { return 6; }\n' * (turn > 0))
    code = code.replace('%%', ''.join(f' + added_{n}({n})' for n in range(turn))).replace('~~', 'int v(int a) { return 2; }\n' * (turn > 0))
    if turn % 2: code = re.sub(r'\b1111\b', '2222', code)
    return HEAD + '#include "all.h"\n' + code + f'\nint main() {{ printf("%d %d\\n", {sum_}, other()); }}\n'
def case(kind, level):
    d = f'{W}/{level}/' + re.sub(r'\W', '_', kind); shutil.rmtree(d, ignore_errors=True); os.makedirs(d); os.chdir('/')
    write = lambda p, t: open(f'{d}/{p}', 'w', newline='\n').write(t)
    write('all.h', '#pragma once\nint other();\ninline int shared(int a) { return a * 3; }\n')
    write('b.cpp', HEAD + '#include "all.h"\nint other() { std::vector<int> v(4, shared(2)); return int(v.size()) + v[0]; }\n')
    flags = ['-std=c++20', '-w', *level.split('+'), 'a.cpp', 'b.cpp', '-lpthread']
    run = lambda c: subprocess.run(c, cwd=d, capture_output=True, text=True, errors='replace', timeout=60)
    wrong, how = [], []
    try:
        for turn in range(5):
            write('a.cpp', text(kind, turn))
            r = run([cwk, '-v', '-objdir', 'o', '-o', 'app', '--', *flags]); log = r.stderr
            how.append('kept' if 'new functions in the kept code' in log or 'kept, a part' in log else (re.findall(r'cwk: the whole file: (.*)', log) or ['whole'])[0])
            c = run([CLANG, *flags, '-o', 'ref'])
            if c.returncode: return kind, level, ['Clang: ' + c.stderr[:300]], how
            a, b = run(['./app']) if not r.returncode else None, run(['./ref'])
            if a is None or (a.stdout, a.returncode) != (b.stdout, b.returncode): wrong.append(f'build {turn} ({how[-1]}): {log[-300:] if a is None else a.stdout[-40:]!r} instead of {b.stdout[-40:]!r}')
            if turn == 2: time.sleep(1.5) # the server checks what it has built
    except subprocess.TimeoutExpired as e: wrong.append(f'no result: {e.cmd[0]}')
    run([cwk, '-stop', '-objdir', 'o'])
    return kind, level, wrong, how
kinds = [k for k in K if not only or k in only]; bad = kept = n = 0
with concurrent.futures.ThreadPoolExecutor(int(os.environ.get('J', '12'))) as pool:
    for kind, level, wrong, how in pool.map(lambda x: case(*x), [(k, l) for l in LEVELS for k in kinds]):
        n += 1; bad += bool(wrong); kept += 'kept' in how
        if wrong or os.environ.get('SHOW'): print(('WRONG ' if wrong else '') + f'{level} {kind}: {"; ".join(wrong)} | {", ".join(how[1:])}')
print(f'{bad} wrong of {n} kinds of functions, {kept} took over single functions'); sys.exit(bad > 0)
