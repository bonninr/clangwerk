# An edit inside each kind of function in a header has to be in the program that the build makes
# Usage: 37-every-kind-of-function.py CWK [LEVEL]. LEVEL can be several flags, as in -O3+-g. DIR is the work folder, CLANG the compiler to compare with.
import os, shutil, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor
os.environ.update(CWK_CACHE=''); os.environ.setdefault('CWK_VERIFY', '1'); os.environ.setdefault('CWK_KEEP_CODE', '1') # keeps the code of small files too
cwk, level, W = os.path.abspath(sys.argv[1]), sys.argv[2] if len(sys.argv) > 2 else '-O0', os.environ.get('DIR', '/root/w/t37')
clang = os.environ.get('CLANG', '/root/llvm-rel/bin/clang++')
shutil.rmtree(W, ignore_errors=True); os.makedirs(W)
CASES = { # what: header, where the edit changes 1111 to 2222, and an expression that uses it
 'function': ('inline int f() { return 1111; }', 'f()'),
 'function template': ('template <class T> T f(T x) { return x + 1111; }', 'f(1)'),
 'method': ('struct S { int f() { return 1111; } };', 'S().f()'),
 'method outside of its class': ('struct S { int f(); };\ninline int S::f() { return 1111; }', 'S().f()'),
 'method outside of its class with a namesake': ('struct R { int f(); };\ninline int R::f() { return 5; }\nstruct S { int f(); };\ninline int S::f() { return 1111; }', 'S().f() + R().f()'),
 'method outside of its class by another name': ('struct S { int f(); };\nusing T = S;\ninline int T::f() { return 1111; }', 'S().f()'),
 'method outside of its class by a macro': ('#define T S\nstruct S { int f(); };\ninline int T::f() { return 1111; }', 'S().f()'),
 'template in a function of the header': ('template <class T> T g(T x) { return x + 1111; }\ninline int f() { return g(1) + g(2L); }', 'f()'),
 'constructor with more than one step': ('struct S { int a, b; S() : a(1), b(a + 1111) { a = b; } ~S() { a = 0; } };', 'S().a'),
 'method of a class after a macro': ('#define NS_BEGIN namespace n {\n#define NS_END }\nNS_BEGIN\nstruct S { int f() { return 1111; } };\nstruct R { int f(); };\ninline int R::f() { return 5; }\nNS_END', 'n::S().f() + n::R().f()'),
 'method outside of a class after a macro': ('#define NS_BEGIN namespace n {\n#define NS_END }\nNS_BEGIN\nstruct S { int f(); };\nNS_END\nNS_BEGIN\ninline int S::f() { return 1111; }\nNS_END', 'n::S().f()'),
 'constant after a macro': ('#define NS_BEGIN namespace n {\n#define NS_END }\nNS_BEGIN\nconstexpr int a = 1111;\nNS_END', 'n::a'),
 'function after a macro': ('#define SHARED inline __attribute__((always_inline))\nSHARED\nint f() { return 1111; }', 'f()'),
 'method of a class in a macro': ('#define ALIGNED(a) a __attribute__((aligned(16)))\nALIGNED(struct) S;\nALIGNED(struct) S { int f() { return 1111; } };\nstruct R { int f() { return 5; } };', 'S().f() + R().f()'),
 'member of a class in a macro': ('#define ALIGNED(a) a __attribute__((aligned(16)))\nALIGNED(class) S { public: int a = 1111; };', 'S().a'),
 'method of a template': ('template <class T> struct S { int f() { return 1111; } };', 'S<int>().f()'),
 'method of a template outside': ('template <class T> struct S { int f(); };\ntemplate <class T> int S<T>::f() { return 1111; }', 'S<int>().f()'),
 'method of a class with a digit': ('struct Vec3 { int length() const { return 1111; } };', 'Vec3().length()'),
 'constructor of a class with a digit': ('struct Vec3 { int a; Vec3() { a = 1111; } };', 'Vec3().a'),
 'method of a class with many digits': ('struct Int128 { int f10() const { return 1111; } };', 'Int128().f10()'),
 'method of a template with a number': ('template <int N> struct Vec { int length() const { return 1111; } };', 'Vec<3>().length() + Vec<12>().length()'),
 'function in a versioned namespace': ('namespace v1 { inline int f() { return 1111; } }', 'v1::f()'),
 'static method': ('struct S { static int f() { return 1111; } };', 'S::f()'),
 'constructor': ('struct S { int a; S() { a = 1111; } };', 'S().a'),
 'constructor initializer': ('struct S { int a; S() : a(1111) {} };', 'S().a'),
 'constructor of a template': ('template <class T> struct S { int a; S() { a = 1111; } };', 'S<int>().a'),
 'constructor of a template outside': ('template <class T> struct S { int a; S(); };\ntemplate <class T> S<T>::S() { a = 1111; }', 'S<int>().a'),
 'constructor template': ('struct S { int a; template <class T> S(T) { a = 1111; } };', 'S(1).a'),
 'inherited constructor': ('struct B { int a; B(int) { a = 1111; } };\nstruct S : B { using B::B; };', 'S(1).a'),
 'inherited constructor of a template': ('template <class T> struct B { int a; B(T) { a = 1111; } };\nstruct S : B<int> { using B<int>::B; };', 'S(1).a'),
 'copy constructor': ('struct S { int a = 0; S() {} S(const S &) { a = 1111; } };', '([] { S s; S t(s); return t.a; }())'),
 'destructor': ('inline int gone = 0;\nstruct S { ~S() { gone = 1111; } };', '([] { gone = 0; { S s; } return gone; }())'),
 'destructor of a template': ('inline int gone = 0;\ntemplate <class T> struct S { ~S() { gone = 1111; } };', '([] { gone = 0; { S<int> s; } return gone; }())'),
 'virtual destructor of a template': ('inline int gone = 0;\nstruct B { virtual ~B() {} };\ntemplate <int N> struct S : B { ~S() { gone = 1111; } };', '([] { gone = 0; B *b = new S<3>; delete b; return gone; }())'),
 'virtual method': ('struct B { virtual int f() { return 0; } };\nstruct S : B { int f() override { return 1111; } };', '([] { S s; B *b = &s; return b->f(); }())'),
 'virtual method of a template': ('struct B { virtual int f() { return 0; } };\ntemplate <class T> struct S : B { int f() override { return 1111; } };', '([] { S<int> s; B *b = &s; return b->f(); }())'),
 'method of a nested class': ('struct O { struct S { int f() { return 1111; } }; };', 'O::S().f()'),
 'constructor of a nested class of a template': ('template <class T> struct O { struct S { int a; S() { a = 1111; } }; };', 'O<int>::S().a'),
 'constructor with an ABI tag': ('struct __attribute__((abi_tag("x"))) S { int a; S() { a = 1111; } };', 'S().a'),
 'operator': ('struct S { int a; int operator+(int b) const { return a + b + 1111; } };', 'S{1} + 2'),
 'free operator': ('struct S { int a; };\ninline int operator+(S a, S b) { return a.a + b.a + 1111; }', 'S{1} + S{2}'),
 'free operator with an alias': ('template <int N> struct V { int a; };\nusing S = V<3>;\ninline int operator+(S a, S b) { return a.a + b.a + 1111; }', 'S{1} + S{2}'),
 'free operator with a typedef': ('struct Long { int a; };\ntypedef Long S;\ninline int operator-(const S &a, const S &b) { return a.a - b.a + 1111; }', 'S{1} - S{2}'),
 'free operator with a macro': ('struct S { int a; };\n#define ARG const S &\ninline int operator-(ARG a, ARG b) { return a.a - b.a + 1111; }', 'S{1} - S{2}'),
 'free operator with a standard type': ('#include <string>\nenum E { e };\ninline int operator*(const std::string &a, E) { return a.size() + 1111; }', 'std::string("abc") * e'),
 'operator template': ('template <int N> struct V { int a; };\ntemplate <int N> int operator+(V<N> a, V<N> b) { return a.a + b.a + 1111; }', 'V<3>{1} + V<3>{2}'),
 'friend operator': ('struct S { int a; friend int operator+(S a, S b) { return a.a + b.a + 1111; } };', 'S{1} + S{2}'),
 'friend function': ('struct S { int a; friend int f(S a) { return a.a + 1111; } };', 'f(S{1})'),
 'conversion': ('struct S { operator int() const { return 1111; } };', 'int(S())'),
 'conversion of a template': ('template <class T> struct S { operator T() const { return 1111; } };', 'int(S<int>())'),
 'call operator': ('struct S { int operator()(int x) const { return x + 1111; } };', 'S()(1)'),
 'literal': ('inline int operator""_k(unsigned long long x) { return int(x) + 1111; }', '3_k'),
 'function with C linkage': ('extern "C" { inline int cf() { return 1111; } }', 'cf()'),
 'function with another symbol': ('inline int f() __asm__("other_symbol");\ninline int f() { return 1111; }', 'f()'),
 'function in a namespace': ('namespace n { inline namespace v1 { inline int f() { return 1111; } } }', 'n::f()'),
 'static function': ('static int f() { return 1111; }', 'f()'),
 'function in an unnamed namespace': ('namespace { int f() { return 1111; } }', 'f()'),
 'function from a macro': ('#define MAKE(name) inline int name##_get() { return 1111; }\nMAKE(f)', 'f_get()'),
 'function of a macro argument': ('#define FN(name) inline int name()\nFN(f) { return 1111; }', 'f()'),
 'method after an assignment operator': ('#define FORCE inline __attribute__((always_inline))\nstruct S { FORCE S &operator=(const S &) { return *this; } FORCE int f() const { return 1111; } };\nstruct T { virtual S g(const S &s) const { return s; } };', 'S().f()'),
 'assignment operator': ('struct S { int a = 0; S &operator=(int x) { a = x + 1111; return *this; } int f() const { return a; } };', '(S() = 1).f()'),
 'function after one with a default argument': ('inline int g(int a = 1) { return a; }\ninline int f() { return 1111; }', 'f() + g()'),
 'function with a default argument': ('inline int f(int a = 1) { return a + 1111; }\ninline int g() { return 2; }', 'f() + g()'),
 'method after a constructor with a default argument': ('struct S { int a, b; S(int x = 1) : a(x), b{2} {} int f() const { return 1111 + a + b; } };', 'S().f()'),
 'constructor with a default argument': ('struct S { int a, b; S(int x = 1) : a(x + 1111), b{2} {} int f() const { return a + b; } };', 'S().f()'),
 'function inside its callers': ('#define FORCE inline __attribute__((always_inline))\nFORCE int f() { return 1111; }', 'f()'),
 'method inside its callers by its declaration': ('#define FORCE inline __attribute__((always_inline))\nstruct S { FORCE int f() const; };\ninline int S::f() const { return 1111; }', 'S().f()'),
 'function inside its callers two times': ('#define FORCE inline __attribute__((always_inline))\nFORCE int f() { return 1111; }\nFORCE int g() { return f(); }\ninline int h() { return g(); }', 'h() + g()'),
 'method inside its callers with a namesake': ('#define FORCE inline __attribute__((always_inline))\nstruct S { FORCE int f() const; };\ninline int S::f() const { return 1111; }\nstruct R { int f() const { return 5; } };', 'S().f() + R().f()'),
 'static variable inside the callers': ('#define FORCE inline __attribute__((always_inline))\nstruct S { FORCE int f() const; };\ninline int S::f() const { static int a = 1111; return a; }', 'S().f()'),
 'function inside a flat function': ('inline int f() { return 1111; }\n__attribute__((flatten)) inline int g() { return f(); }', 'g() + f()'),
 'function inside one statement': ('inline int f() { return 1111; }\ninline int g() { [[clang::always_inline]] return f(); }', 'g() + f()'),
 'method with a namesake in another class': ('struct R { int f() { return 5; } };\nstruct S { int f() { return 1111; } };', 'S().f() + R().f()'),
 'method of a class with a name from a macro': ('#define NAME S\nstruct R { int f() { return 5; } };\nstruct NAME { int f() { return 1111; } };', 'S().f() + R().f()'),
 'method of a class without a name': ('typedef struct { int f() { return 1111; } } S;\nstruct R { int f() { return 5; } };', 'S().f() + R().f()'),
 'method of a base class': ('struct B { int f() { return 1111; } };\nstruct S : B {};\nstruct R { int f() { return 5; } };', 'S().f() + R().f()'),
 'methods of two classes from one macro': ('#define BODY { int f() { return 1111; } }\nstruct S BODY;\nstruct R BODY;', 'S().f() + R().f()'),
 'constexpr function': ('constexpr int f() { return 1111; }', '([] { constexpr int k = f(); return k; }())'),
 'constexpr method in an array size': ('struct S { static constexpr int f() { return 1111; } };\nstruct A { char a[S::f()]; };', 'int(sizeof(A))'),
 'deduced return type': ('inline auto f() { return 1111; }', 'f()'),
 'lambda in a function': ('inline int f() { auto l = [](int x) { return x + 1111; }; return l(1); }', 'f()'),
 'lambda variable': ('inline auto l = [](int x) { return x + 1111; };', 'l(1)'),
 'static variable in a function': ('inline int f() { static int a = 1111; return a; }', 'f()'),
 'computed static variable in a function': ('inline int id(int x) { return x; }\ninline int f() { static int a = id(1111); return a; }', 'f()'),
 'inline variable': ('inline int a = 1111;', 'a'),
 'constant': ('constexpr int a = 1111;', 'a'),
 'static member': ('struct S { static inline int a = 1111; };', 'S::a'),
 'static member of a template': ('template <class T> struct S { static int a; };\ntemplate <class T> int S<T>::a = 1111;', 'S<int>::a'),
 'variable template': ('template <class T> inline T a = 1111;', 'a<int>'),
 'default argument': ('inline int f(int x = 1111) { return x; }', 'f()'),
 'default member value': ('struct S { int a = 1111; };', 'S().a'),
 'default member value of a template': ('template <class T> struct S { int a = 1111; };', 'S<int>().a'),
 'enumerator': ('enum E { e = 1111 };', 'int(e)'),
 'macro': ('#define M 1111', 'M'),
 'specialization': ('template <class T> int f() { return 0; }\ntemplate <> inline int f<int>() { return 1111; }', 'f<int>()'),
 'method of a specialization': ('template <class T> struct S { int f() { return 0; } };\ntemplate <> struct S<int> { int f() { return 1111; } };', 'S<int>().f()'),
 'partial specialization': ('template <class T> struct S { S() {} int a = 0; };\ntemplate <class T> struct S<T *> { int a; S() { a = 1111; } };', 'S<int *>().a'),
 'function that a template finds': ('struct S {};\ntemplate <class T> int g(T t) { return f(t); }\ninline int f(S) { return 1111; }', 'g(S())'),
 'begin and end': ('struct S { int a[3] = {1, 2, 3}; int *begin() { return a; } int *end() { return a + (1111 == 2222 ? 1 : 3); } };', '([] { int n = 0; for (int x : S()) n += x; return n; }())'),
 'hash': ('#include <unordered_map>\ninline int calls = 0;\nstruct K { int a; bool operator==(const K &o) const { return a == o.a; } };\ntemplate <> struct std::hash<K> { size_t operator()(const K &) const { calls = 1111; return 1; } };', '([] { std::unordered_map<K, int> m; m[K{1}] = 2; return calls; }())'),
 'comparison that the library calls': ('#include <algorithm>\n#include <vector>\nstruct K { int a; };\ninline bool operator<(const K &a, const K &b) { return 1111 == 2222 ? a.a < b.a : b.a < a.a; }', '([] { std::vector<K> v{{1}, {3}, {2}}; std::sort(v.begin(), v.end()); return v[0].a; }())'),
 'method behind a macro and an alias': ('struct Long { int f() { return 1111; } };\nusing S = Long;\n#define CALL S().f()', 'CALL'),
 'chain of functions': ('inline int f() { return 1111; }\ninline int g() { return f(); }\ninline int h() { return g(); }', 'h()'),
 'C: static function': ('static inline int f(void) { return 1111; }', 'f()'),
 'C: static function in a chain': ('static int f(void) { return 1111; }\nstatic inline int g(void) { return f(); }', 'g()'),
 'C: macro': ('#define M 1111', 'M'),
 'C: static function with a switch': ('static inline int f(int x) { switch (x) { case 1: return 1111; default: return 0; } }', 'f(1)'),
}
def case(item):
    k, (what, (header, use)) = item; c = what.startswith('C: '); end, flags = ('c', []) if c else ('cc', ['-std=c++20']); at = f'{W}/{k}'; os.makedirs(at); new = header.replace('1111 == 2222', '2222 == 2222') if '1111 == 2222' in header else header.replace('1111', '2222')
    def write(name, text): open(f'{at}/{name}', 'w', newline='\n').write(text)
    def set_header(text): write('h.h', '#pragma once\n' + ('#include <stdio.h>\n' if c else '#include <cstdio>\n#include <cstddef>\n#include <functional>\n') + text + '\n')
    def run(cmd): return subprocess.run(cmd, cwd=at, capture_output=True, text=True)
    for n in 'ab': write(f'{n}.{end}', f'#include "h.h"\nint from_{n}({"void" * c}) {{ return {use}; }}\n')
    write(f'c.{end}', '#include "h.h"\nint from_c(' + 'void' * c + ') { return 0; }\n')
    write(f'main.{end}', '#include <stdio.h>\nint from_a(' + 'void' * c + '); int from_b(' + 'void' * c + '); int from_c(' + 'void' * c + ');\nint main(' + 'void' * c + ') { printf("%d %d %d\\n", from_a(), from_b(), from_c()); }\n')
    files, wrong, right = [f'{n}.{end}' for n in ('a', 'b', 'c', 'main')], [], []
    for text in (header, new):
        set_header(text); r = run([clang.replace('++', '') if c else clang, *flags, '-w', *files, '-o', 'ref']); right.append(run(['./ref']).stdout)
        if r.returncode: return f'BAD CASE {what}: ' + r.stderr[:300]
    if right[0] == right[1]: return f'BAD CASE {what}: the edit changes nothing'
    for turn in range(5): # the old text, the new, the old after the check of the server, the new, and the old at once
        set_header((header, new)[turn % 2])
        r = run([cwk, '-v', '-j', '8', '-objdir', 'o', '-o', 'app', '--', *level.split('+'), *flags, '-w', *files]); got = run(['./app']).stdout if not r.returncode else r.stderr[-200:]
        write(f'log.{turn + 1}', r.stderr)
        if got != right[turn % 2]: wrong.append(f'build {turn + 1}: {got.strip()} instead of {right[turn % 2].strip()}')
        if turn < 3: time.sleep(1.5)
    run([cwk, '-stop', '-objdir', 'o'])
    return f'WRONG {what}: ' + ', '.join(wrong) if wrong else ''
with ThreadPoolExecutor(int(os.environ.get('J', 12))) as pool: wrong = [w for w in pool.map(case, enumerate(CASES.items())) if w]
print('\n'.join(wrong + [f'{len(wrong)} of {len(CASES)} kinds wrong at {level}'])); sys.exit(bool(wrong))
