#!/bin/bash
# Inline variables are ready before what comes after them in a file
# Usage: 36-initialization-order.sh. CWK is the compiler, CLANG the one to compare with.
# Environment: CWK_FLAGS (more flags), CWK_RUN (what runs the programs, such as an emulator)
set -e
cwk=${CWK:-cwk} clang=${CLANG:-clang++} dir=$(mktemp -d); trap 'rm -rf "$dir"' EXIT; cd "$dir"
cat > w.h <<'EOF'
#pragma once
#include <string>
#include <vector>
inline std::string word = std::string("w") + std::to_string(2);
struct Table { static inline std::vector<int> all{1, 2, 3}; };
inline std::string longer = word + "x" + std::to_string(Table::all.size());
EOF
{
  echo '#include "w.h"'; echo '#include <cstdio>'
  for i in $(seq 20); do echo "inline std::string v$i = $([ $i = 1 ] && echo longer || echo "v$((i - 1))") + \"$((i % 10))\";"; done
  echo 'int b(); static std::string mine = "a" + word + longer + v20;'
  echo 'int main() { printf("%s %d\n", mine.c_str(), b()); }'
} > a.cc
printf '#include "w.h"\nstatic std::string mine = "bb" + longer;\nstatic int size = mine.size() + Table::all.size();\nint b() { return size; }\n' > b.cc
$clang -std=c++17 a.cc b.cc -o ref; want=$($CWK_RUN ./ref); bad=0
for flags in ${LEVELS:--O0}; do
  for order in "a.cc b.cc" "b.cc a.cc"; do
    rm -rf o app; CWK_CACHE= $cwk -once -objdir o -o app -- $flags $CWK_FLAGS -std=c++17 $order
    [ "$($CWK_RUN ./app)" = "$want" ] || { echo "WRONG $flags $order: $(./app), expected $want"; bad=1; }
  done
done
[ $bad = 0 ] && echo "order right: $want"; exit $bad
