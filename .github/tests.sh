#!/bin/bash
# Runs the tests that need no prepared project
#
# Usage: tests.sh [NAME...]
# Environment: CWK (the compiler), CLANG and CLANGXX (the ones to compare with), DIR (work folder)
set -uo pipefail
bench=$(cd "$(dirname "$0")/../bench" && pwd); export CWK=${CWK:-cwk}; clang=${CLANG:-clang} clangxx=${CLANGXX:-clang++} dir=${DIR:-$(mktemp -d)} bad=0
summary=${GITHUB_STEP_SUMMARY:-/dev/null}; mkdir -p "$dir"; [ $# -gt 0 ] || set -- hello order bodies c edits headers sqlite
hello() {
  mkdir -p "$dir/hello" && cd "$dir/hello" || return 1
  printf '#include <format>\n#include <iostream>\nint hello();\nint main() { std::cout << std::format("{:>5}", 42) << "\\n"; return hello(); }\n' > a.cc
  printf '#include <iostream>\nint hello() { std::cout << "cwk works\\n"; return 0; }\n' > b.cc
  "$CWK" -once -o hello -- -std=c++20 a.cc b.cc && ./hello
}
order() { CLANG=$clangxx bash "$bench/36-initialization-order.sh"; }
variables() { CLANG=$clangxx DIR=$dir/variables bash "$bench/45-header-variables.sh"; }
once() { CLANG=$clangxx DIR=$dir/once python3 "$bench/47-shared-once.py" "$CWK"; }
options() { CLANG=$clangxx DIR=$dir/options J=$(nproc) python3 "$bench/49-headers-of-options.py" "$CWK"; }
errors() { CLANG=$clangxx DIR=$dir/errors python3 "$bench/50-errors-in-headers.py" "$CWK"; }
new() { DIR=$dir/new J=$(nproc) python3 "$bench/51-new-headers.py" "$CWK"; }
moments() { DIR=$dir/moments python3 "$bench/52-edit-while-reading.py" "$CWK"; }
replaced() { CLANG=$clangxx DIR=$dir/replaced python3 "$bench/54-replaced-files.py" "$CWK"; }
own() { CLANG=$clangxx DIR=$dir/own J=$(nproc) python3 "$bench/55-own-names.py" "$CWK"; }
reached() { CLANG=$clangxx DIR=$dir/reached python3 "$bench/62-reached.py" "$CWK"; }
separate() { DIR=$dir/separate bash "$bench/60-separate-objects.sh" "$CWK" "$clangxx"; }
vectors() { DIR=$dir/vectors bash "$bench/63-vectors.sh" "$CWK" "$clangxx"; }
late() { DIR=$dir/late bash "$bench/64-late-files.sh" "$CWK"; }
library() { CLANG=$clangxx DIR=$dir/library python3 "$bench/65-library.py" "$CWK"; }
live() { [ "$(uname -m)" = x86_64 ] || { echo 'x86-64 only'; return 0; }; DIR=$dir/live python3 "$bench/66-live.py" "$CWK"; }
bodies() { CLANG=$clangxx bash "$bench/33-late-bodies.sh"; }
c() { CLANG=$clangxx bash "$bench/31-c.sh"; }
edits() { CWK_CASES=$dir/cases python3 "$bench/26-part-cases.py" "$CWK"; }
headers() { DIR=$dir/headers J=$(nproc) CLANG=$clangxx python3 "$bench/37-every-kind-of-function.py" "$CWK"; }
sqlite() { CLANG=$clang bash "$bench/32-sqlite.sh" "$dir/sqlite"; }
echo "Compared with $("$clangxx" --version | head -1)" | tee -a "$summary"
printf '\n| Test | | Last line |\n|---|---|---|\n' >> "$summary"
for t in "$@"; do
  echo "::group::$t"; ("$t") 2>&1 | tee "$dir/$t.log"; code=${PIPESTATUS[0]}; echo "::endgroup::"
  if [ "$code" = 0 ]; then result=passes; else result="**fails**" bad=1; echo "::error title=$t::exit $code"; grep -a WRONG "$dir/$t.log" | head -40; fi
  echo "$t: exit $code"; echo "| $t | $result | $(tail -1 "$dir/$t.log" | tr '|' ' ') |" >> "$summary"
done
exit $bad
