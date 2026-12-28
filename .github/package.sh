#!/bin/bash
# Makes a package of an installation by build.sh, with the linker and the licences
#
# Usage: package.sh PREFIX SOURCES OUT_FOLDER    SOURCES is the work folder of build.sh
# PACKAGE_CPU is the processor in the name, else that of this machine
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd) prefix=$(cd "$1" && pwd) work=$(cd "$2" && pwd); mkdir -p "$3"; out=$(cd "$3" && pwd)
version=$("$prefix/bin/cwk" -version | cut -d' ' -f2) cpu=$(uname -m); name=clangwerk-$version-${PACKAGE_CPU:-$cpu}-linux
mold=mold-3.1.0-$cpu-linux
case $cpu in
  x86_64) sum=9254744b9abdc64614d3a1fdd9b651344f5e41d2519e1a17dc41ff65a37bd76d ;;
  aarch64) sum=0d909d590c4e4bdba49722cf7a6c5afabc1475823d27e5af677eb58bb8f4118e ;;
esac
top=$(mktemp -d); dir=$top/$name; mkdir -p "$dir/bin" "$dir/lib/cwk/bin" "$dir/share/licenses/clangwerk"
curl -fsSL -o "$top/mold.tar.gz" "https://github.com/rui314/mold/releases/download/v3.1.0/$mold.tar.gz"
echo "$sum  $top/mold.tar.gz" | sha256sum -c -
tar -C "$top" -xzf "$top/mold.tar.gz"

cp "$prefix/bin/cwk" "$dir/bin/"
cp "$prefix/lib/cwk/bin/clang" "$dir/lib/cwk/bin/" && ln -s clang "$dir/lib/cwk/bin/clang++"
cp -r "$prefix/lib/cwk/lib" "$dir/lib/cwk/"
cp "$top/$mold/bin/mold" "$dir/lib/cwk/bin/ld.mold" # Clang looks for its linker next to itself first
strip "$dir/bin/cwk" "$dir/lib/cwk/bin/clang"
licences=$dir/share/licenses/clangwerk
cp "$here/LICENSE" "$licences/"; cp "$work/llvm-project/LICENSE.TXT" "$licences/LLVM.txt"
cp -r "$work/tpde/LICENSES" "$licences/TPDE"
for d in spdlog fadec disarm; do cp "$work/tpde/deps/$d/LICENSE" "$licences/$d.txt"; done
find "$top/$mold" -name 'LICENSE*' -exec cp {} "$licences/mold.txt" \; -quit
cp "$here/README.md" "$dir/"
tar -C "$top" --owner=0 --group=0 --sort=name -c "$name" | xz -T0 -6 > "$out/$name.tar.xz"
mv "$dir/lib/cwk/bin/ld.mold" "$work/ld.mold.packed"; mold_program=$work/ld.mold.packed
rm -rf "$top"; cd "$out" && sha256sum "$name.tar.xz" > "$name.tar.xz.sha256" && ls -l "$name"*
needs() { objdump -T "$prefix/bin/cwk" "$prefix/lib/cwk/bin/clang" "$@" | grep -o "$v[0-9.]*" | sort -Vu | tail -1; }
v=GLIBC_ needs "$mold_program"; v=GLIBCXX_ needs
