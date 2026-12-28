#!/bin/bash
# Builds cwk for macOS on Apple silicon
#
# Usage: ./macos.sh [--prefix DIR] [--work DIR] [-j N] [--only clang|cwk]
#
# --prefix  Install folder (~/.local)
# --work    Build folder, 4 GB (./work-macos)
# --only    One of the two steps
#
# Needs the command line tools of Xcode, CMake and Ninja
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); prefix=$HOME/.local work=$here/work-macos jobs=$(sysctl -n hw.ncpu) only=
while [ $# -gt 0 ]; do
  case $1 in
    --prefix) prefix=$2; shift 2 ;;
    --work) work=$2; shift 2 ;;
    -j) jobs=$2; shift 2 ;;
    --only) only=$2; shift 2 ;;
    *) sed -n 2,10p "$0"; exit 2 ;;
  esac
done
say() { printf '\n== %s\n' "$*"; }
[ "$(uname -s) $(uname -m)" = "Darwin arm64" ] || { echo "this script is for macOS on Apple silicon. See docs/platforms.md for other systems."; exit 1; }
for t in git cmake ninja python3 xcrun; do command -v $t > /dev/null || { echo "missing: $t"; exit 1; }; done
llvm_tag=$(sed -n 's/^llvm_tag=//p' "$here/build.sh")
mkdir -p "$work" "$prefix/bin"; work=$(cd "$work" && pwd) prefix=$(cd "$prefix" && pwd); llvm=$work/llvm-project b=$work/clang
CC=${CC:-/usr/bin/clang} CXX=${CXX:-/usr/bin/clang++} # these find the SDK by themselves

if [ "$only" != cwk ]; then
  say "Sources"
  if [ ! -d "$llvm/.git" ]; then
    git clone -q --depth 1 --branch "$llvm_tag" --filter=blob:none --sparse https://github.com/llvm/llvm-project "$llvm"
    git -C "$llvm" sparse-checkout set llvm clang cmake third-party libc
  fi
  sum=$(cat "$here"/patches/*.patch "$here"/patches/macos/*.patch | shasum -a 256 | cut -d' ' -f1)
  if [ "$(cat "$work/patched" 2> /dev/null)" != "$sum" ]; then
    git -C "$llvm" checkout -q -- .
    for p in "$here"/patches/*.patch "$here"/patches/macos/*.patch; do git -C "$llvm" apply "$p"; echo "applied ${p##*/}"; done
    echo "$sum" > "$work/patched"
  fi

  say "Clang"
  cmake -S "$llvm/llvm" -B "$b" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER="$CC" -DCMAKE_CXX_COMPILER="$CXX" -DLLVM_ENABLE_PROJECTS=clang \
    -DLLVM_TARGETS_TO_BUILD=AArch64 -DLLVM_ENABLE_ASSERTIONS=OFF -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF -DLLVM_INCLUDE_EXAMPLES=OFF \
    -DLLVM_INCLUDE_DOCS=OFF -DCLANG_INCLUDE_DOCS=OFF -DCLANG_INCLUDE_TESTS=OFF -DCLANG_ENABLE_STATIC_ANALYZER=OFF -DLLVM_ENABLE_LIBXML2=OFF \
    -DLLVM_ENABLE_ZLIB=OFF -DLLVM_ENABLE_ZSTD=OFF -DLLVM_ENABLE_LIBEDIT=OFF -DLLVM_ENABLE_Z3_SOLVER=OFF ${CMAKE_MORE:-} > "$b.log" 2>&1 || { tail -20 "$b.log"; exit 1; }
  ninja -C "$b" -j "$jobs" clang clang-resource-headers llvm-config LLVMPasses >> "$b.log" 2>&1 || { grep -A5 -m3 -E 'error|FAILED' "$b.log" || tail -20 "$b.log"; exit 1; }
fi
[ "$only" != clang ] || exit 0

say "cwk"
own=$prefix/lib/cwk
mkdir -p "$own/bin" "$own/lib"
cp -L "$b/bin/clang" "$own/bin/clang.new" && mv "$own/bin/clang.new" "$own/bin/clang" && ln -sf clang "$own/bin/clang++"
rm -rf "$own/lib/clang" && cp -R "$b/lib/clang" "$own/lib/"
"$CXX" $("$b/bin/llvm-config" --cxxflags) -std=c++20 -O2 -fno-rtti -w -DCWK_CLANG="\"$own/bin/clang++\"" ${CWK_MORE:-} \
  -I"$llvm/clang/include" -I"$b/tools/clang/include" -c "$here/src/cwk.cpp" -o "$work/cwk.o"
"$CXX" -o "$work/cwk" "$work/cwk.o" "$b"/lib/libclang*.a "$b"/lib/libLLVM*.a
install -m 755 "$work/cwk" "$prefix/bin/cwk"

say "Test"
cd "$(mktemp -d)"
printf '#include <iostream>\nint hello();\nint main() { return hello(); }\n' > a.cc
printf '#include <iostream>\nint hello() { std::cout << "cwk works\\n"; return 0; }\n' > b.cc
"$prefix/bin/cwk" -once -o hello -- a.cc b.cc && ./hello && echo "installed: $prefix/bin/cwk"
