#!/bin/bash
# Use the same Clang that built cwk. Exercise an explicit PCH and CMake's
# -Xclang forwarding, reusing one object directory across replacements.
set -euo pipefail
cw=$(realpath "$(command -v "${CWK:-cwk}")")
clang=$(realpath -s "$(command -v "${CLANG:-clang++}")")
work=$(mktemp -d)
cd "$work"
trap 'timeout 5 "$cw" -stop -objdir obj || :; rm -rf "$work"' EXIT
export CWK_CACHE="$work/cache"
echo '#include "nested.hpp"' > prefix.hpp
printf '#include <cstdio>\nint main() { std::puts(VAL); }\n' > main.cpp
for style in direct cmake; do
  args=(-include-pch prefix.pch)
  if [[ $style = cmake ]]; then args=(-Xclang -include-pch -Xclang "$work/prefix.pch"); fi
  build=(timeout 20 "$cw" -objdir obj -o app -- -std=c++20 -O0 "${args[@]}" main.cpp)
  for value in first other third; do
    echo "#define VAL \"$value\"" > nested.hpp
    # Only the PCH identity should give the change away, not header timestamps.
    if [[ $value = first ]]; then cp -p nested.hpp original; else touch -r original nested.hpp; fi
    "$clang" -std=c++20 -O0 -x c++-header prefix.hpp -o new.pch
    if [[ $value = other ]]; then touch -r prefix.pch new.pch; fi
    if [[ $value = third ]]; then cat new.pch > prefix.pch; else mv new.pch prefix.pch; fi
    "${build[@]}"
    got=$(./app)
    if [[ $got != "$value" ]]; then echo "$style: expected $value, got $got" >&2; exit 1; fi
    before=$(stat -c '%i %y' obj/0.o obj/cwk.sock)
    "${build[@]}"
    test "$(stat -c '%i %y' obj/0.o obj/cwk.sock)" = "$before"
  done
  rm prefix.pch
  if "${build[@]}" 2>missing.log; then echo 'accepted a missing PCH' >&2; exit 1; fi
  grep -q 'prefix.pch' missing.log
done
echo 'Nested PCH replacement, no-op reuse and missing-file checks passed.'
