#!/bin/bash
# prepare.sh DIR: fetches the runtime of Android (ART) and what it needs, 750 MB, and writes the files that the build system of Android would generate
# Needs Clang 23 with its libc++ in $LLVM, and the headers of OpenSSL, zstd and libcap
set -euo pipefail; : "${LLVM:?the folder of Clang}"; here=$(dirname "$(realpath "$0")"); mkdir -p "$1"; D=$(realpath "$1"); A=$D/sources; G=$D/generated; mkdir -p $A $G; TAG=android-17.0.0_r2
get() { [ -d $A/$1/.git ] || git clone -q --depth 1 -b $TAG https://android.googlesource.com/platform/$1 $A/$1 2> $D/$(echo $1 | tr / _).log || { cat $D/$(echo $1 | tr / _).log; return 1; }; }
export -f get; export A D TAG; printf '%s\n' art libnativehelper system/{core,libbase,libprocinfo,libziparchive,logging,unwinding} external/{cpu_features,dlmalloc,fmtlib,googletest,lz4,lzma,oj-libjdwp,tinyxml2,vixl,zlib} | xargs -P 6 -I{} bash -c 'get {}'
cd $A; rm -f $G/dirs.txt; python3 -I $here/generate.py $A $G > $G/generate.log
# Changes for the C library of the host, which is newer than the one Android builds with
sed -i 's/^#if !defined(__BIONIC__) \&\& !defined(__APPLE__) \&\& !defined(ANDROID_HOST_MUSL)$/#if 0/' art/libartbase/base/strlcpy.h
grep -q 'include <signal.h>' art/runtime/runtime_common.h || sed -i '0,/^#include/s//#include <signal.h>\n#include/' art/runtime/runtime_common.h
python3 -I - $A $G <<'P'
import re, sys
A, G = sys.argv[1], sys.argv[2] + '/'
def flags(src, out, ns):
    text = '\n'.join(l for l in open(src) if not l.lstrip().startswith('#')); names = re.findall(r'flag\s*\{[^}]*?name:\s*"(\w+)"', text, re.S)
    macro = '_'.join(['COM_ANDROID_ART', 'FLAGS'])
    open(G + out, 'w').write('#pragma once\n#ifdef __cplusplus\n' + f'namespace {ns} {{\n' + ''.join(f'inline constexpr bool {n}() {{ return false; }}\n' for n in names) + '}\n' + ''.join(f'inline constexpr bool {ns.replace("::", "_")}_{n}() {{ return false; }}\n' for n in names) + '#endif\n' + f'#ifndef {macro}\n#define {macro}(FLAG) {macro}_##FLAG\n#endif\n' + ''.join(f'#define {macro}_{n.upper()} false\n' for n in names)); print(out, len(names))
flags(A + '/art/build/flags/art-flags.aconfig', 'com_android_art_flags.h', 'com::android::art::flags')
flags(A + '/art/build/flags/art-rw-flags.aconfig', 'com_android_art_rw_flags.h', 'com::android::art::rw::flags')
open(G + 'com_android_libcore.h', 'w').write('#pragma once\nnamespace com::android::libcore { inline constexpr bool v_apis() { return false; } }\n')
open(G + 'rustc_demangle.h', 'w').write('#pragma once\n#include <stddef.h>\n#ifdef __cplusplus\nextern "C" {\n#endif\nchar *rustc_demangle(const char *, char *, size_t *, int *);\n#ifdef __cplusplus\n}\n#endif\n')
open(G + 'rustc_demangle.c', 'w').write('#include "rustc_demangle.h"\nchar *rustc_demangle(const char *name, char *out, size_t *size, int *status) { if (status) *status = -2; return NULL; } // there is no Rust code to name\n')
P
D="$(cat $G/defs.txt | grep -v '^-fno-exceptions\|^-DBUILDING_LIBART$' | tr '\n' ' ')"
D="$D -DBUILDING_LIBART -DNDEBUG -DART_DEFAULT_GC_TYPE_IS_CMC -DART_USE_READ_BARRIER=1 -DART_READ_BARRIER_TYPE_IS_BAKER=1 -DART_USE_GENERATIONAL_GC=1 -DART_USE_TLAB=1 -DART_STACK_OVERFLOW_GAP_arm=8192 -DART_STACK_OVERFLOW_GAP_arm64=8192 -DART_STACK_OVERFLOW_GAP_riscv64=8192 -DART_STACK_OVERFLOW_GAP_x86=8192 -DART_STACK_OVERFLOW_GAP_x86_64=8192 -DART_PAGE_SIZE_AGNOSTIC=1 -DUSE_D8_DESUGAR=1 -DART_FRAME_SIZE_LIMIT=1744 -DART_BASE_ADDRESS=0x60000000 -DART_BASE_ADDRESS_MIN_DELTA=(-0x1000000) -DART_BASE_ADDRESS_MAX_DELTA=0x1000000 -DART_CLANG_PATH=\"clang\" -D_GNU_SOURCE -fno-exceptions"
cat > $G/signal.h <<'X'
// The host libraries of Android are from a time when these were constants
#include_next <signal.h>
#undef MINSIGSTKSZ
#define MINSIGSTKSZ 2048
#undef SIGSTKSZ
#define SIGSTKSZ 8192
#ifndef SYS_SECCOMP
#define SYS_SECCOMP 1
#endif
X
printf '\nexternal/dlmalloc\nsystem/core/libutils/include\nsystem/core/libutils/binder/include\nsystem/libprocinfo/include\nsystem/core/libsystem/include\nsystem/unwinding/libunwindstack\n' >> $G/dirs.txt
I=""; while read d; do [ -d "$d" ] && I="$I -I$(realpath $d)"; done < $G/dirs.txt
echo "-nostdinc++ -cxx-isystem $LLVM/include/x86_64-unknown-linux-gnu/c++/v1 -cxx-isystem $LLVM/include/c++/v1 -Wno-invalid-constexpr $D $I" > $G/flags.txt
$LLVM/bin/clang++ -std=gnu++23 $(cat $G/flags.txt) -O3 -w -S art/tools/cpp-define-generator/asm_defines.cc -o $G/asm_defines.s && python3 -I art/tools/cpp-define-generator/make_header.py $G/asm_defines.s > $G/asm_defines.h; wc -l $G/asm_defines.h
