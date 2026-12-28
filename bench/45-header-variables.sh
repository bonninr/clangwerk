#!/bin/bash
# Variables of headers that start-up code sets: each file has to have those of the headers it includes, and no others
# Environment: CWK, CLANG, LEVELS, DIR
CWK=${CWK:-cwk}; clang=${CLANG:-clang++}; d=${DIR:-$(mktemp -d)}; export CWK_CACHE=; rm -rf "$d"; mkdir -p "$d" && cd "$d" || exit 1
cat > base.h <<'S'
#pragma once
#include <cstdio>
inline int made = 0;
struct Counter {
  const char *name;
  Counter(const char *name) : name(name) { printf("%s %d\n", name, ++made); }
  ~Counter() { printf("end %s\n", name); }
};
S
for h in a b c; do cat > $h.h <<S
#pragma once
#include "base.h"
#include <string>
static Counter own_$h("static $h");
namespace { Counter hidden_$h("hidden $h"); }
inline Counter one_$h("inline $h");
static const std::string text_$h = std::string(40, '$h') + std::to_string(made);
S
done
for i in $(seq 40); do
  { echo '#include "base.h"'; ((i % 2)) || echo '#include "a.h"'; ((i % 3)) || echo '#include "b.h"'; ((i % 5)) || echo '#include "c.h"'
    echo "int f$i() { return made + $i"; ((i % 5)) || echo '+ int(text_c.size())'; echo '; }'; } > "f$i.cc"
done
{ echo '#include <cstdio>'; seq -f 'int f%g();' 40; echo 'int main() { int r = 0;'; seq -f 'r += f%g();' 40; echo 'printf("%d\n", r); }'; } > main.cc
files="main.cc $(seq -f 'f%g.cc' 40)"; wrong=0
for level in ${LEVELS:--O0 -O3}; do
  for step in 'first build' 'header edit' 'taken back'; do
    [ "$step" = 'header edit' ] && sed -i 's/string(40, /string(41, /' b.h; [ "$step" = 'taken back' ] && sed -i 's/string(41, /string(40, /' b.h
    $clang -std=c++20 -w "$level" $files -o ref && ./ref > ref.txt; $CWK -objdir o -o app -- -std=c++20 -w "$level" $files && ./app > app.txt
    if cmp -s ref.txt app.txt; then echo "right $level $step"; else echo "WRONG $level $step: $(wc -l < app.txt) lines instead of $(wc -l < ref.txt)"; wrong=$((wrong + 1)); fi
    sleep 1
  done
  $CWK -stop -objdir o; rm -rf o app
done
echo "$wrong wrong"; exit $((wrong > 0))
