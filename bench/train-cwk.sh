#!/bin/bash
# The second part of the training: cwk itself, with full builds and edits of the projects that train.sh has loaded
# Usage: train-cwk.sh CWK DIR JOBS   (the profiles go to DIR/raw-cwk)
set -euo pipefail
cwk=$1 dir=$2 jobs=$3; cd "$dir"; mkdir -p raw-cwk
export LLVM_PROFILE_FILE=$dir/raw-cwk/%4m.profraw CWK_CACHE=
flags="-shared -fPIC -w -std=gnu++20 -Iabseil-cpp -Iyaml-cpp/include -Iyaml-cpp/src -Ifmt/include -Ire2 -Ijson/include"
edited="yaml-cpp/src/emitter.cpp re2/re2/parse.cc abseil-cpp/absl/strings/str_cat.cc yaml-cpp/include/yaml-cpp/node/impl.h"
restore() { for f in $edited; do [ ! -f "$f.orig" ] || mv "$f.orig" "$f"; done; }
trap restore EXIT
for level in -O0 -O3; do
  rm -rf cwk-objects
  build() { "$cwk" -j "$jobs" -objdir cwk-objects -o cwk-out.so -- $flags $level $(cat list) > cwk.log 2>&1 || { tail -5 cwk.log; exit 1; }; }
  build
  for f in $edited; do # a new statement at the begin of the first few functions, one after the other
    cp "$f" "$f.orig"
    for n in 1 2 3; do
      python3 - "$f" $n <<'P'
import re, sys
path, n = sys.argv[1], int(sys.argv[2])
text = open(path + '.orig', newline='').read()
places = [m.end() for m in re.finditer(r'^[A-Za-z][^;{}#=]*\)(?: const)? \{\n', text, re.M)]
at = places[min(n, len(places) - 1)]
open(path, 'w', newline='').write(text[:at] + '  { volatile int cwk_edit = %d; (void)cwk_edit; }\n' % n + text[at:])
P
      build
    done
    mv "$f.orig" "$f"
  done
  "$cwk" -stop -objdir cwk-objects > /dev/null 2>&1 || true
done
rm -rf cwk-objects cwk-out.so
