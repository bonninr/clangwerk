#!/bin/bash
# Builds programs for Windows with cwk and with a normal Clang, to be compared on Windows by run-programs.py
#
# Usage: windows-programs.sh OUT SQLITE
# SQLITE is a folder where 32-sqlite.sh ran. Environment: CWK, CLANG and CLANGXX (the normal Clang)
set -uo pipefail
here=$(cd "$(dirname "$0")" && pwd) bench=$(cd "$(dirname "$0")/../bench" && pwd) bad=0
mkdir -p "$1"; out=$(cd "$1" && pwd) sqlite=$(cd "$2" && pwd) dir=$(mktemp -d); cd "$dir" || exit 1
export CWK=${CWK:-cwk} CWK_CACHE= RECORD=$out CWK_FLAGS="--target=x86_64-w64-mingw32 -static"
cc="${CLANG:-clang} $CWK_FLAGS -fuse-ld=lld -pthread" cxx="${CLANGXX:-clang++} $CWK_FLAGS -fuse-ld=lld -pthread"
cxx+=" -D__GXX_TYPEINFO_EQUALITY_INLINE=0"; export REFERENCE=$cxx # Clang 19 and newer define it for MinGW, as GCC does. Ubuntu 24.04 has Clang 18.
say() { printf '\n== %s\n' "$*"; }
failed() { echo "::error title=Windows programs::$1"; bad=1; }
both() { # name, compiler, flags and files. NAME-edited is the next build of NAME.
  local name=$1 clang=$2 project=${1%-edited}; shift 2; mkdir -p "$out/$name"
  $clang "$@" -o "$out/$name/ref.exe" || failed "$name: the normal Clang fails"
  "$CWK" -objdir "o-$project" -o "$project.exe" -- $CWK_FLAGS "$@" && cp "$project.exe" "$out/$name/cwk.exe" || failed "$name: cwk fails"
}

say "Small programs"
cat > hello.cc <<'C'
#include <iostream>
int main() { std::cout << "hello from C++ " << __cplusplus << "\n"; }
C
cat > shape.h <<'C'
#pragma once
#include <memory>
#include <stdexcept>
#include <string>
struct Shape { virtual ~Shape() = default; virtual double area() const = 0; virtual std::string name() const { return "shape"; } };
struct Failure : std::runtime_error { int code; Failure(int c) : std::runtime_error("failure " + std::to_string(c)), code(c) {} };
std::unique_ptr<Shape> make(const std::string &kind, double size);
inline int &uses() { static int n = 0; return n; }
extern thread_local int per_thread;
C
cat > shape.cc <<'C'
#include "shape.h"
thread_local int per_thread = 40;
namespace {
struct Square : Shape { double s; Square(double s) : s(s) {} double area() const override { return s * s; } std::string name() const override { return "square"; } };
struct Circle : Shape { double r; Circle(double r) : r(r) {} double area() const override { return 3 * r * r; } };
}
std::unique_ptr<Shape> make(const std::string &kind, double size) {
  ++uses();
  if (kind == "square") return std::make_unique<Square>(size);
  if (kind == "circle") return std::make_unique<Circle>(size);
  throw Failure(int(size));
}
C
cat > features.cc <<'C'
#include "shape.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <future>
#include <iostream>
#include <map>
#include <mutex>
#include <numeric>
#include <ranges>
#include <regex>
#include <sstream>
#include <thread>
#include <typeinfo>
#include <variant>
#include <vector>
struct Last { ~Last() { std::puts("destroyed at the end"); } } last;
template <class... T> auto sum(T... t) { return (t + ...); }
int main(int argc, char **) {
  for (auto kind : {"square", "circle"}) { auto s = make(kind, 2.5); std::cout << s->name() << " " << s->area() << "\n"; }
  try { make("other", 7); } catch (const Failure &e) { std::cout << "caught " << e.what() << " " << e.code << "\n"; }
  try { std::vector<int>().at(3); } catch (const std::out_of_range &) { std::cout << "out of range\n"; }
  std::exception_ptr kept; try { throw 5; } catch (...) { kept = std::current_exception(); }
  try { std::rethrow_exception(kept); } catch (int i) { std::cout << "rethrown " << i << "\n"; }
  std::atomic<int> total = 0; std::mutex m; std::vector<std::thread> threads; std::map<int, int> seen;
  for (int i = 0; i < 8; ++i) threads.emplace_back([&, i] { per_thread += i; total += per_thread; std::lock_guard l(m); seen[i] = per_thread; });
  for (auto &t : threads) t.join();
  std::cout << total << " " << per_thread << " " << seen.size() << " " << seen[7] << "\n";
  std::cout << std::async(std::launch::async, [] { return sum(1, 2, 3.5); }).get() << "\n";
  std::cout << std::format("{:>8.3f}|{:<6}|{:#x}|{:%F}", 3.14159, "left", 255, std::chrono::sys_days(std::chrono::year(2024) / 2 / 29)) << "\n";
  auto even = std::views::iota(1, 20) | std::views::filter([](int i) { return i % 2 == 0; }) | std::views::transform([](int i) { return i * i; });
  std::cout << std::accumulate(even.begin(), even.end(), 0) << "\n";
  std::string text = "one 22 three 4444"; std::regex number("[0-9]+");
  for (std::sregex_iterator i(text.begin(), text.end(), number), end; i != end; ++i) std::cout << i->str() << ";";
  std::cout << "\n";
  std::variant<int, std::string> v = "text"; std::visit([](auto &x) { std::cout << x << "\n"; }, v);
  auto path = std::filesystem::temp_directory_path() / ("cwk-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  { std::ofstream(path) << "written " << uses(); }
  { std::ifstream in(path); std::string word; int n; in >> word >> n; std::cout << word << " " << n << " " << std::filesystem::file_size(path) << "\n"; }
  std::filesystem::remove(path);
  long double wide = 1.0L / 3; std::cout.precision(20); std::cout << wide << " " << sizeof(wide) << " " << sizeof(long) << "\n";
  std::unique_ptr<Shape> s = make("square", 1); std::cout << (dynamic_cast<Failure *>((std::exception *)nullptr) == nullptr) << " " << typeid(*s).name() << "\n";
  return argc + 41;
}
C
cat > part.c <<'C'
#include <stdlib.h>
#include <string.h>
struct item { int class; double value; char name[12]; };
static int count(void) { static int n; return ++n; }
struct item *items(int n) {
  struct item *p = calloc(n, sizeof *p);
  for (int i = 0; i < n; i++) { p[i] = (struct item){ .class = count(), .value = i / 4.0 }; strcpy(p[i].name, i % 2 ? "odd" : "even"); }
  return p;
}
C
cat > main.c <<'C'
#include <math.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
struct item { int class; double value; char name[12]; };
struct item *items(int);
static jmp_buf back;
static int compare(const void *a, const void *b) { return ((const struct item *)b)->class - ((const struct item *)a)->class; }
int main(void) {
  struct item *p = items(5); qsort(p, 5, sizeof *p, compare);
  for (int i = 0; i < 5; i++) printf("%d %.2f %s %.6f\n", p[i].class, p[i].value, p[i].name, sqrt(p[i].class));
  free(p); int n = setjmp(back); printf("setjmp %d\n", n); if (n < 2) longjmp(back, n + 1);
  return 3;
}
C
printf '#include <iostream>\nextern "C" { struct item { int c; double value; char name[12]; }; item *items(int); }\nint main() { std::cout << items(3)[2].name << " " << items(2)[1].c << "\\n"; }\n' > mixed.cc
both hello "$cxx" -std=c++20 hello.cc
both features "$cxx" -std=c++20 -femulated-tls features.cc shape.cc # std::async needs the thread_local of GCC, with any Clang
both c "$cc" -std=c11 main.c part.c
mkdir -p "$out/mixed" # Clang takes one -std= at a time
$cc -std=c11 -c part.c -o part.o && $cxx -std=c++20 mixed.cc part.o -o "$out/mixed/ref.exe" || failed "mixed: the normal Clang fails"
"$CWK" -objdir o-mixed -o "$out/mixed/cwk.exe" -- $CWK_FLAGS -std=c11 -std=c++20 mixed.cc part.c || failed "mixed: cwk fails"

say "SQLite"
F="-O0 -w -DSQLITE_ENABLE_FTS5 -DSQLITE_ENABLE_RTREE -DSQLITE_ENABLE_MATH_FUNCTIONS -DSQLITE_THREADSAFE=1"
cp "$sqlite"/{original.c,shell.c,sqlite3.h,sqlite3ext.h,test.sql} . && mv original.c sqlite3.c
both sqlite "$cc" $F sqlite3.c shell.c
sed -i 's/^\(SQLITE_API const char \*sqlite3_libversion(void){\) return sqlite3_version; }/\1 return "edited"; }/' sqlite3.c; echo 'SELECT sqlite_version();' >> test.sql
both sqlite-edited "$cc" $F sqlite3.c shell.c
for d in sqlite sqlite-edited; do cp test.sql "$out/$d/input"; echo :memory: > "$out/$d/arguments"; done

say "Limits of the MinGW libraries, only listed"
printf '#include <future>\n#include <memory>\n#include <cstdio>\nint main() { auto p = std::make_shared<int>(ASYNC); printf("%%d\\n", *p); }\n' > limit.cc # make_shared compares type_info
limit() { # name, flags
  local name=$1 log; shift
  if log=$("$CWK" -once -objdir o-limit -o limit.exe -- $CWK_FLAGS "$@" limit.cc 2>&1); then echo "$name: links"; else echo "$name: does not link, $(grep -m1 -oE '(duplicate|undefined) symbol: .*' <<< "$log")"; fi; rm -rf o-limit
}
limit "C++20, static" -std=c++20 -DASYNC=4
limit "C++23, static" -std=c++23 -DASYNC=4
limit "std::async" -std=c++20 '-DASYNC=std::async([]{return(4);}).get()'
limit "std::async with -femulated-tls" -std=c++20 -femulated-tls '-DASYNC=std::async([]{return(4);}).get()'

say "Tests from bench/"
CWK_FLAGS= CLANG=${CLANGXX:-clang++} bash "$bench/36-initialization-order.sh" | sed -n 's/^order right: //p' > order # what Linux prints
[ -s order ] || failed "36-initialization-order.sh for Linux"
export CWK_RUN="bash $here/record.sh"
NAME=order CLANG=$cxx bash "$bench/36-initialization-order.sh" || failed "36-initialization-order.sh"
mv order "$out/order-001/expected" # a normal Clang has the order wrong in programs for Windows, so its program is no reference
NAME=bodies CLANG=$cxx bash "$bench/33-late-bodies.sh" || failed "33-late-bodies.sh"
NAME=edit CWK_CASES=$dir/cases python3 "$bench/26-part-cases.py" "$CWK" || failed "26-part-cases.py"
find "$out" -name '*.exe' | wc -l; du -sh "$out"
exit $bad
