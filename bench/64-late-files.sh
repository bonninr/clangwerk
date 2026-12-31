#!/bin/bash
# A build ends although more files than threads start again without the shared headers, while all others still wait to begin.
# Usage: 64-late-files.sh CWK. Environment: DIR (work folder)
cwk=$(realpath "$1"); D=${DIR:-$(mktemp -d)}; mkdir -p "$D"; cd "$D" || exit 1; export CWK_CACHE=; wrong=0
printf '#include <cassert>\n#include <map>\n#include <string>\n#include <vector>\n' > p.h
main="int main() { int s = 0;"; long=$(printf '// %0.s-' $(seq 1 3000)) # large files start first
for i in $(seq 1 12); do
  printf '#include "p.h"\nint a%d() { std::vector<int> v(%d); std::map<std::string, int> q; q["a"] = 1; assert(!v.empty()); return v.size() + q.size(); }\n' "$i" "$i" > "a$i.cc"
  { printf 'namespace n%d { int assert(int x) { return x + %d; } }\nint b%d() { return n%d::assert(1); }\n' "$i" "$i" "$i" "$i"; echo "$long"; } > "b$i.cc"
  main="int a$i(); int b$i(); $main s += a$i() + b$i();"
done
echo "$main return s; }" > m.cc
for level in -O0 -O2; do for j in 1 2 4; do
  rm -rf o x; timeout 60 "$cwk" -v -once -j $j -objdir o -o x -- $level -w ./*.cc > log 2>&1; code=$?; [ -x x ] && ./x; got=$?
  [ $code = 0 ] && [ $got = 180 ] || { echo "WRONG $level -j $j: exit $code, the program gives $got instead of 180"; wrong=$((wrong+1)); }
  [ "$level" = -O0 ] || [ "$(grep -c again log)" -ge 12 ] || { echo "WRONG $level -j $j: the files did not start again, so this tests nothing"; wrong=$((wrong+1)); }
done; done
echo "$wrong wrong"; [ $wrong = 0 ]
