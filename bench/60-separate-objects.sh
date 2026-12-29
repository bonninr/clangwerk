#!/bin/bash
# Objects from several calls with -objects have to link together, also when each call has cut its file into parts.
# Usage: 60-separate-objects.sh CWK [CLANG++]
set -u; cwk=$(realpath "$1"); clang=${2:-clang++}; dir=${DIR:-$(mktemp -d)}; mkdir -p "$dir"; cd "$dir" || exit 1; wrong=0 builds=0; export CWK_CACHE=
write() { printf '%s\n' '#define TEN(x) x x x x x x x x x x' 'int value();' 'static int x = value();' 'static int more(int n) { static int calls; return calls += n; }' \
  "int NAME() { TEN(TEN(TEN(TEN(value();)))) return x + more($1) - $1; }" > unit.cpp; }
printf '%s\n' '#include <cstdio>' 'int a();' 'int b();' 'int value() { return 7; }' 'int main() { std::printf("%d\n", a() + b()); }' > main.cpp
for level in -O0 -O1 -O3; do
  for how in -once ""; do
    rm -rf a b
    for step in 1 2 3; do
      write $step
      for f in a b; do
        mkdir -p $f; "$cwk" -objects $how -v -j 2 -objdir $f -o $f/list -- $level -DNAME=$f unit.cpp > $f.txt 2>&1 || { echo "WRONG $level $how step $step: $f does not compile"; wrong=$((wrong + 1)); }
      done
      builds=$((builds + 1)); rm -f app; "$clang" $level main.cpp @a/list @b/list -o app > link.txt 2>&1; got=$(./app 2>&1)
      [ "$got" = 14 ] || { echo "WRONG $level $how step $step: $got $(grep -m1 -i 'duplicate\|multiple\|error' link.txt)"; wrong=$((wrong + 1)); }
    done
    for f in a b; do "$cwk" -stop -objdir $f > /dev/null 2>&1; done
  done
done
echo "$builds programs, $wrong wrong"; [ $wrong = 0 ]
