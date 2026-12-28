#!/bin/bash
# Programs of several files on macOS, each step against a full build by the Clang of the system
# Usage: 40-macos.sh [FLAGS...]. CWK is the compiler, CLANG the one to compare with, JOBS the threads of cwk.
cwk=${CWK:-cwk} clang=${CLANG:-clang++}; d=$(mktemp -d); cd "$d" || exit 1; bad=0 steps=0
export CWK_CACHE=
flags="-std=c++20 -O0 $*"
objects() { # compiles every file with the other compiler
  local f; rm -f ref ref.*.o
  for f in *.cc; do $clang $flags -w -c "$f" -o "ref.$f.o" & done; wait
  $clang $flags -o ref ref.*.o
}
result() { "./$1" 2>&1; echo "exit $?"; }
wrong() { echo "WRONG: $1"; bad=1; [ ! -f log ] || tail -${3:-15} log; [ -z "$2" ] || printf '%s\n' "$2" | head -20; }
build() { perl -MTime::HiRes=time -e '$t = time; $s = system @ARGV; printf STDERR "%.2f s\n", time - $t; exit($s >> 8)' "$cwk" -v ${JOBS:+-j $JOBS} "$@" > log 2>&1; }
same() { # name, more options of cwk
  local name=$1 want have; shift; steps=$((steps + 1))
  objects || { wrong "$name: the other compiler fails"; return; }
  build "$@" -objdir o -o app -- $flags *.cc || { wrong "$name: does not build"; return; }
  want=$(result ref); have=$(result app)
  [ "$want" = "$have" ] || { wrong "$name" "$(diff <(echo "$want") <(echo "$have"))"; return; }
  echo "right: $name, $(tail -1 log), $(sed -n 's/^cwk: \(.* files compiled\)$/\1/p' log | grep . || echo nothing compiled)"
}
expect() { steps=$((steps + 1)); if [ "$2" = "$3" ]; then echo "right: $1"; else wrong "$1: '$2' instead of '$3'"; fi; }
edit() { perl -0pi -e "$1" "$2"; } # program, file
settle() { sleep "${1:-3}"; } # what compiles after the answer

cat > state.h <<'C'
#pragma once
#include <map>
#include <string>
#include <vector>
inline std::vector<std::string> &events() { static std::vector<std::string> all; return all; }
inline std::string word = std::string("w") + std::to_string(2);
inline std::map<std::string, int> table{{"one", 1}, {"two", 2}, {word, 3}};
inline int next_number() { static int n = 0; return ++n; }
template <class T> struct Count { static int n; static int up() { return ++n; } };
template <class T> int Count<T>::n = 10;
template <class T> T twice(T x) { return x + x; }
template <class T> struct Pair { T a, b; Pair(T a, T b) : a(a), b(b) {} Pair(T a) : Pair(a, a + 1) {} ~Pair() { a = 0; } T sum() const { return a + b; } }; // one constructor calls the other
// Only a friend can make a Step, as with the iterators of a standard library. The first body here comes before the class Row.
template <class T> class Step {
  T *at; explicit Step(T *p) : at(p) {}
  template <class U> friend class Row;
  template <class U> friend Step<U> step_to(U *p);
public:
  T &operator*() const { return *at; }
};
template <class T> Step<T> step_to(T *p) { return Step<T>(p); }
inline int early(int n) { char c = 'a'; return *step_to(&c) + n; }
template <class T> class Row { T all[3] = {1, 2, 3}; public: Step<T> begin() { return Step<T>(all + 1); } };
inline int late(int n) { Row<int> r; return *r.begin() + n; }
struct Logger { std::string name; Logger(std::string s) : name(std::move(s)) { events().push_back("begin " + name); } ~Logger(); };
C
cat > start.h <<'C'
#pragma once
#include "state.h"
// Two of the files include this one, so there are two notes. The linker sees a file without it first.
inline int seed() { return 30; }
inline int seeded = seed() + 1;
struct Kept { static inline std::vector<int> all{1, 2, 3}; };
namespace notes { static Logger note("note " + std::to_string(seeded)); }
C
printf 'int alone() { return 0; }\n' > alone.cc
cat > shape.h <<'C'
#pragma once
#include <memory>
#include <stdexcept>
#include <string>
struct Shape { virtual ~Shape() = default; virtual double area() const = 0; virtual std::string name() const { return "shape"; } };
struct Named : virtual Shape { std::string given; Named(std::string s) : given(std::move(s)) {} std::string name() const override { return given; } };
struct Square : Named { double side; Square(double s) : Named("square"), side(s) {} double area() const override { return side * side; } };
struct Circle : Shape { double r; Circle(double r) : r(r) {} double area() const override; };
struct Failure : std::runtime_error { int code; Failure(const std::string &s, int c) : std::runtime_error(s), code(c) {} };
inline int half(int n) { if (n % 2) throw Failure("odd: " + std::to_string(n), n); return n / 2; }
std::unique_ptr<Shape> make(const std::string &kind, double size);
void fail(int kind);
C
cat > main.cc <<'C'
#include <cstdio>
#include <iostream>
#include "shape.h"
#include "state.h"
int work(); std::string text(); int numbers(); void more();
static Logger first("main");
Logger::~Logger() { std::printf("end %s\n", name.c_str()); }
int main() {
  for (auto &e : events()) std::cout << e << "\n";
  for (auto kind : {"square", "circle", "triangle"})
    try { auto s = make(kind, 2); std::cout << s->name() << " " << s->area() << " " << (dynamic_cast<Named *>(s.get()) != nullptr) << "\n"; }
    catch (const std::exception &e) { std::cout << "error: " << e.what() << "\n"; }
  for (int k = 0; k < 4; ++k)
    try { fail(k); std::cout << "no error\n"; }
    catch (const Failure &f) { std::cout << "failure " << f.code << " " << f.what() << "\n"; }
    catch (int n) { std::cout << "int " << n << "\n"; }
    catch (...) { std::cout << "something\n"; }
  more();
  std::cout << next_number() << " " << numbers() << " " << next_number() << " " << Pair<int>(3).sum() << " " << Count<int>::up() << " " << Count<char>::up() << "\n";
  std::cout << twice(21) << twice(std::string("ab")) << " " << table.size() << table[word] << " " << work() << "\n" << text() << std::endl;
  return 7;
}
C
cat > shapes.cc <<'C'
#include "shape.h"
#include "state.h"
#include <numbers>
static Logger here("shapes");
double Circle::area() const { return std::numbers::pi * r * r; }
std::unique_ptr<Shape> make(const std::string &kind, double size) {
  if (kind == "square") return std::make_unique<Square>(size);
  if (kind == "circle") return std::make_unique<Circle>(size);
  throw std::invalid_argument("no such shape: " + kind);
}
C
cat > errors.cc <<'C'
#include "shape.h"
#include "state.h"
struct Guard { int n; ~Guard() { events().push_back("guard " + std::to_string(n)); } };
void fail(int kind) { Guard g{kind}; if (kind == 1) half(7); if (kind == 2) throw 5; if (kind == 3) throw "text"; half(4); }
C
cat > work.cc <<'C'
#include <atomic>
#include <mutex>
#include <numeric>
#include <thread>
#include "start.h"
#include "state.h"
static thread_local int mine = 1;
int work() {
  std::atomic<int> sum = 0; std::mutex m; std::vector<std::thread> all; std::vector<int> seen;
  for (int t = 0; t < 8; ++t) all.emplace_back([&, t] { for (int k = 0; k < 1000; ++k) sum += ++mine; std::lock_guard l(m); seen.push_back(twice(t)); });
  for (auto &t : all) t.join();
  return sum + mine + Pair<int>(4).sum() + std::accumulate(seen.begin(), seen.end(), 0);
}
C
cat > text.cc <<'C'
#include <algorithm>
#include <functional>
#include <optional>
#include <regex>
#include <sstream>
#include <variant>
#include "start.h"
#include "state.h"
static int from_start = seeded + Kept::all.back();
std::string text() {
  std::ostringstream out; std::vector<std::string> v = {"pear", "fig", "apple"};
  std::sort(v.begin(), v.end(), [](auto &a, auto &b) { return a.size() < b.size(); });
  for (auto &s : v) out << s << ",";
  std::variant<int, std::string> x = "v"; std::optional<double> y = 1.5; std::function<int(int)> f = [&](int n) { return n ? n + f(n - 1) : 0; };
  out << std::get<std::string>(x) << *y << f(10) << std::regex_replace(std::string("a-b-c"), std::regex("-"), "+");
  out << " " << from_start << " " << seeded;
  return out.str();
}
C
cat > numbers.cc <<'C'
#include "state.h"
#include <iostream>
int numbers() { Count<int>::up(); if (Pair<int>(5).sum() != 11) return 1; return next_number() * 100 + next_number(); }
void more() { for (auto &e : events()) if (e[0] == 'g') std::cout << e << "\n"; std::cout << early(1) << " " << late(1) << "\n"; }
C

echo "== First build and edits, with a server"
same "first build"
same "nothing changed"
expect "nothing compiled" "$(grep -c 'files compiled' log)" 0
edit 's/\* 100/* 1000/' numbers.cc; same "a source edited"
edit 's/size\(\) < b.size\(\)/size() > b.size()/' text.cc; same "another one"
settle; same "after what compiles behind the answer"
edit 's/return \+\+n; \}\ntemplate/return n += 3; }\ntemplate/' state.h; same "an inline function in a header"
edit 's/x \+ x/x + x + x/' state.h; same "a template in a header, at once"
settle; same "the same after a while"
edit 's/n = 10/n = 20/' state.h; same "a static member of a template"
settle
edit 's/struct Named : virtual Shape \{ /struct Named : virtual Shape { long more = 9; /; s/return given;/return given + std::to_string(more);/' shape.h; same "a new member in a class"
edit 's/virtual double area/virtual int sides() const { return 0; } virtual double area/' shape.h; same "a new virtual function"
settle
edit 's/std::to_string\(2\)/std::to_string(3)/' state.h; same "the initializer of an inline variable"
edit 's/seed\(\) \+ 1/seed() + 2/' start.h; same "the same with a first file that does not include it"
settle
edit 's/return 30/return 40/' start.h; same "a function that an initializer calls"
edit 's/2, 3\}/2, 4}/; s/"note "/"a note "/' start.h; same "a static member and a static variable in a header"
settle; same "the same after a while"
echo "// a comment" >> state.h; same "a comment in a header"
touch shape.h main.cc; same "files written again"
edit 's/return 7;/return 9;/' main.cc; printf '#pragma once\ninline int extra() { static int k = 5; return k--; }\n' > extra.h
edit 's/#include "state.h"/#include "state.h"\n#include "extra.h"/; s/return 9;/return extra();/' main.cc; edit 's/#include "state.h"/#include "state.h"\n#include "extra.h"/; s/return sum/return extra() + sum/' work.cc; same "a new header"

echo "== Errors"
edit 's/half\(4\); \}/half(4) }/' errors.cc
build -objdir o -o app -- $flags *.cc; expect "an error in a source stops the build" "$? $(grep -q 'errors.cc:4:.*error: expected' log && echo 1)" "1 1"
edit 's/half\(4\) \}/half(4); }/' errors.cc; same "corrected"
edit 's/return n \/ 2;/return n \/ 2/' shape.h
build -objdir o -o app -- $flags *.cc; expect "an error in a header stops the build" "$? $(grep -q 'shape.h:10:.*error: expected' log && echo 1)" "1 1"
edit 's/return n \/ 2 \}/return n \/ 2; }/' shape.h; same "corrected"
edit 's/^void more/int unused(); void more/m; s/return next_number\(\)/return unused() + next_number()/' numbers.cc
build -objdir o -o app -- $flags *.cc; expect "a missing function stops the link" "$? $(grep -q 'unused()' log && echo 1)" "1 1"
edit 's/unused\(\) \+ //' numbers.cc; same "corrected"

echo "== Servers"
"$cwk" -stop -objdir o -- main.cc; settle 1; expect "the server ended" "$(pgrep -f "$cwk" | wc -l | tr -d ' ')" 0
edit 's/return 9;/return 8;/; s/"no error/"no  error/' main.cc; same "a new server compiles what changed"
settle; pkill -9 -o -f "$cwk"; settle 1; expect "all processes end with the server" "$(pgrep -f "$cwk" | wc -l | tr -d ' ')" 0
edit 's/no  error/no   error/' main.cc; same "after that, another new server"
"$cwk" -stop -objdir o -- main.cc; rm -rf o; same "from nothing"
"$cwk" -stop -objdir o -- main.cc; rm -rf o; JOBS=2 same "from nothing with two threads"
"$cwk" -stop -objdir o -- main.cc; rm -rf o; JOBS=12 same "from nothing with twelve"
"$cwk" -stop -objdir o -- main.cc
rm -rf o; same "one call without a server" -once
rm -rf o; CWK_DUPLICATES=1 same "every file with its own copies" -once
flags="$flags -Wl,-dead_strip"; rm -rf o; same "the linker drops what is not used" -once
flags="-std=c++20 -O0 -g $*"; rm -rf o; same "with debug information" -once
cat > frame.cc <<'C'
#include <CoreFoundation/CoreFoundation.h>
#include <cstdio>
static struct Frame { Frame() { CFStringRef s = CFStringCreateWithCString(nullptr, "framework", kCFStringEncodingUTF8); std::printf("%ld letters\n", long(CFStringGetLength(s))); CFRelease(s); } } frame;
C
flags="-std=c++20 -O0 $* -framework CoreFoundation"; rm -rf o; same "with a framework of the system" -once
rm frame.cc
expect "no server is left" "$(pgrep -f "$cwk" | wc -l | tr -d ' ')" 0
cd /; [ $bad = 1 ] && echo "files in $d" || rm -rf "$d"
echo "$steps steps, $([ $bad = 0 ] && echo all right || echo SOME WRONG)"; exit $bad
