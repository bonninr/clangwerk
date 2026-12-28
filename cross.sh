#!/bin/bash
# Builds cwk for arm64 Linux on an x86-64 machine that has run build.sh (without --pgo), and needs the arm64 cross
# compiler of GCC 13 or newer, its sysroot, and qemu-aarch64-static, which runs what the build itself has to run.
#
#   ./cross.sh [--host-work DIR] [--work DIR] [--prefix DIR] [--at DIR] [-j N]
#
# --host-work  the work directory of build.sh. Default: ./work
# --work       builds, 3 GB. Default: ./work-arm64
# --prefix     gets bin/cwk and lib/cwk, to copy to the arm64 machine. Default: ./work-arm64/out
# --at         where the content of --prefix will be on that machine. Default: /usr/local
# The arm64 machine needs mold, in PATH or as lib/cwk/bin/ld.mold, and the headers and libraries of GCC.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); from=$here/work work=$here/work-arm64 prefix= at=/usr/local jobs=$(nproc)
while [ $# -gt 0 ]; do
  case $1 in
    --host-work) from=$2; shift 2 ;;
    --work) work=$2; shift 2 ;;
    --prefix) prefix=$2; shift 2 ;;
    --at) at=$2; shift 2 ;;
    -j) jobs=$2; shift 2 ;;
    *) sed -n 2,11p "$0"; exit 2 ;;
  esac
done
say() { printf '\n== %s\n' "$*"; }
triple=aarch64-linux-gnu sysroot=${SYSROOT:-/usr/aarch64-linux-gnu}
CC=${CC:-$(command -v $triple-gcc-14 || echo $triple-gcc)} CXX=${CXX:-$(command -v $triple-g++-14 || echo $triple-g++)}
for t in "$CC" "$CXX" qemu-aarch64-static cmake ninja mold; do command -v "$t" > /dev/null || { echo "missing: $t"; exit 1; }; done
from=$(cd "$from" && pwd); llvm=$from/llvm-project tpde=$from/tpde
[ -x "$from/clang/bin/clang-tblgen" ] || { echo "no build in $from: run ./build.sh --work $from first"; exit 1; }
mkdir -p "$work" "${prefix:=$work/out}"; work=$(cd "$work" && pwd) prefix=$(cd "$prefix" && pwd)
march=${MARCH:-armv8.1-a} # what TPDE's code needs too
emulator="qemu-aarch64-static;-L;$sysroot"
cross=(-DCMAKE_BUILD_TYPE=Release -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=aarch64 -DCMAKE_C_COMPILER="$CC" -DCMAKE_CXX_COMPILER="$CXX"
  -DCMAKE_C_FLAGS=-march=$march -DCMAKE_CXX_FLAGS=-march=$march -DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=mold -DCMAKE_CROSSCOMPILING_EMULATOR="$emulator")

say "Clang"
cmake -S "$llvm/llvm" -B "$work/clang" -G Ninja "${cross[@]}" -DLLVM_ENABLE_PROJECTS=clang -DLLVM_HOST_TRIPLE=$triple -DLLVM_NATIVE_TOOL_DIR="$from/clang/bin" \
  -DLLVM_TARGETS_TO_BUILD="X86;AArch64" -DLLVM_ENABLE_ASSERTIONS=OFF -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF -DLLVM_INCLUDE_EXAMPLES=OFF \
  -DLLVM_INCLUDE_DOCS=OFF -DCLANG_INCLUDE_DOCS=OFF -DCLANG_INCLUDE_TESTS=OFF -DCLANG_ENABLE_STATIC_ANALYZER=OFF -DLLVM_ENABLE_LIBXML2=OFF \
  -DLLVM_ENABLE_ZLIB=OFF -DLLVM_ENABLE_ZSTD=OFF -DLLVM_ENABLE_LIBEDIT=OFF -DLLVM_ENABLE_Z3_SOLVER=OFF -DLLVM_PARALLEL_LINK_JOBS=4 > "$work/clang.log" 2>&1 ||
  { tail -20 "$work/clang.log"; exit 1; }
build() { # build directory, targets
  local b=$work/$1; shift
  ninja -C "$b" -j "$jobs" "$@" >> "$b.log" 2>&1 || { grep -A5 -m3 -E 'error|FAILED' "$b.log" || tail -20 "$b.log"; exit 1; }
}
build clang clang clang-resource-headers llvm-config LLVMIRReader LLVMOrcJIT LLVMJITLink LLVMPasses LLVMMIRParser LLVMIRPrinter

say "TPDE"
cmake -S "$tpde" -B "$work/tpde-build" -G Ninja "${cross[@]}" -DLLVM_DIR="$work/clang/lib/cmake/llvm" -DTPDE_CLANG="$from/clang/bin/clang" \
  -DTPDE_ENABLE_ASSERTIONS=OFF -DTPDE_ENABLE_LLVM_PLUGIN=OFF -DTPDE_INCLUDE_TESTS=OFF -DTPDE_LINK_LLVM_STATIC=ON > "$work/tpde-build.log" 2>&1 ||
  { tail -20 "$work/tpde-build.log"; exit 1; }
build tpde-build tpde_llvm tpde spdlog

say "cwk"
own=$prefix/lib/cwk
mkdir -p "$prefix/bin" "$own/bin" "$own/lib"
$triple-strip -o "$own/bin/clang" "$(readlink -f "$work/clang/bin/clang")" && ln -sf clang "$own/bin/clang++"
rm -rf "$own/lib/clang" && cp -r "$work/clang/lib/clang" "$own/lib/"
LLVM_SRC=$llvm TPDE_SRC=$tpde CXX=$CXX LINKER=mold MARCH=$march CWK_CLANG=$at/lib/cwk/bin/clang++ \
  LLVM_CONFIG="qemu-aarch64-static -L $sysroot $work/clang/bin/llvm-config" bash "$here/src/build.sh" "$work/clang" "$work/tpde-build" "$work/cwk"
$triple-strip -o "$prefix/bin/cwk" "$work/cwk"
echo "for arm64, to be put in $at: $prefix"
