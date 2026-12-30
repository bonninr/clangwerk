#!/bin/bash
# Both code generators give the program of Clang, also after edits and with C files, and LLVM is the only one with -backend llvm.
# Usage: 61-backends.sh CWK [CLANG++]. Environment: DIR (work folder)
cwk=$(realpath "$1") clang=${2:-clang++}; D=${DIR:-$(mktemp -d)}; mkdir -p "$D"; cd "$D" || exit 1; wrong=0 checks=0; export CWK_CACHE=
check() { checks=$((checks+1)); [ "$2" = "$3" ] || { echo "WRONG $1: $2 instead of $3"; wrong=$((wrong+1)); }; }
cat > h.h <<'X'
#pragma once
#include <map>
#include <string>
inline int count(const std::string &s) { std::map<char, int> m; for (char c : s) ++m[c]; return m.size(); }
extern "C" int twice(int);
int jump();
X
cat > jump.cc <<'X'
#include "h.h"
#include <csetjmp>
static jmp_buf b;
__attribute__((noinline)) int id(int x) { return x; }
[[noreturn]] void leave() { longjmp(b, 1); }
int other() { return id(10) + (id(11) + (id(12) + (id(13) + (id(14) + (id(15) + (id(16) + (id(17) + (id(18) + id(19))))))))); }
// Eight values are in flight when setjmp returns again
int jump() { return id(1) + (id(2) + (id(3) + (id(4) + (id(5) + (id(6) + (id(7) + (id(8) + (setjmp(b) ? 5 : (other(), leave(), 0))))))))); }
X
cat > main.cc <<'X'
#include "h.h"
#include <cstdio>
#ifdef __SSE2__
#include <emmintrin.h>
int mask() { return _mm_movemask_epi8(_mm_cmpgt_epi8(_mm_set_epi8(1, 0, 3, 0, 5, 0, 7, 0, 9, 0, 1, 1, 1, 0, 0, 0), _mm_setzero_si128())); }
#else
int mask() { return 0; }
#endif
int main() { printf("%d %d %d %d\n", count("backend"), twice(4), jump(), mask()); }
X
echo 'int twice(int x) { return 2 * x; }' > c.c
want() { "$clang" -O0 -c jump.cc main.cc && "${clang%++}" -O0 -c c.c && "$clang" jump.o main.o c.o -o ref && ./ref; }
for b in tpde llvm; do
  build() { "$cwk" -backend $b -objdir "o.$b" -o "app.$b" -- -O0 jump.cc main.cc c.c > "log.$b" 2>&1 && "./app.$b" || tail -3 "log.$b"; }
  check "$b, first build" "$(build)" "$(want)"
  # LLVM writes a section that TPDE does not
  n=$(for o in $(find "o.$b" -name '*.o'); do readelf -SW "$o"; done | grep -c addrsig)
  [ $b = llvm ] && check "LLVM writes the C++ objects" "$([ "$n" -ge 2 ] && echo yes || echo "$n objects")" yes
  sed -i 's/id(8)/id(80)/' jump.cc; check "$b, edit of a source" "$(build)" "$(want)"
  sed -i 's/return m.size()/return 10 * m.size()/' h.h; check "$b, edit of a header" "$(build)" "$(want)"
  sed -i 's/id(80)/id(8)/' jump.cc; sed -i 's/10 \* m/m/' h.h; check "$b, both taken back" "$(build)" "$(want)"
  "$cwk" -stop -backend $b -objdir "o.$b" -o "app.$b" -- -O0 jump.cc main.cc c.c > /dev/null 2>&1
done
# One folder for both, in turns
for b in tpde llvm tpde; do sed -i "s/id(1)/id(1)/" jump.cc; "$cwk" -once -backend $b -objdir both -o both.app -- -O0 jump.cc main.cc c.c > log 2>&1; check "one folder, $b" "$(./both.app)" "$(want)"; done
for l in -O2 -g; do "$cwk" -once -backend llvm -objdir "x$l" -o x.app -- $l jump.cc main.cc c.c > log 2>&1; check "llvm with $l" "$(./x.app)" "$(want)"; done
"$cwk" -backend gcc -- main.cc > log 2>&1; check "an unknown name" "$? $(cat log)" "2 cwk: -backend needs tpde or llvm"
echo "$checks checks, $wrong wrong"; [ $wrong = 0 ]
