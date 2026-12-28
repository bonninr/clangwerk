# On the build box: a cwk for any x86-64 processor, packed with the headers and sources it needs, to run perf elsewhere.
set -e; D=/srv/organs/clangwerk; B=/root/llvm-rel/bin; S=/root/src; L=/root/llvm-rel; P=/root/pack; rm -rf $P; mkdir -p $P/root/usr/lib $P/llvm/lib/clang /root/bb
echo "library objects: $($B/llvm-ar p $L/lib/libLLVMSupport.a FoldingSet.cpp.o | head -c 4 | od -An -tx1)"   # 7f 45 4c 46 is ELF, 42 43 c0 de is bitcode
cmake -S $S/tpde -B $S/tpde/bb -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=$B/clang -DCMAKE_CXX_COMPILER=$B/clang++ -DLLVM_DIR=$L/lib/cmake/llvm -DTPDE_LINK_LLVM_STATIC=ON -DTPDE_ENABLE_LLVM_PLUGIN=OFF -DTPDE_TARGETS=x86_64 -DTPDE_INCLUDE_TESTS=OFF -DTPDE_CLANG=$B/clang -DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld -DCMAKE_AR=$B/llvm-ar -DCMAKE_RANLIB=$B/llvm-ranlib > /root/log/bb.cfg 2>&1
ninja -C $S/tpde/bb tpde_llvm tpde spdlog > /root/log/bb.bld 2>&1
# The two patched files go in as objects of their own, so the libraries' copies stay out.
I="$($L/bin/llvm-config --cxxflags) -O2 -fno-rtti -fno-exceptions -w -I$S/llvm/clang/include"
$B/clang++ $I -c $S/llvm/llvm/lib/Support/FoldingSet.cpp -o /root/bb/FoldingSet.o & $B/clang++ $I -I$S/llvm/clang/lib/Sema -c $S/llvm/clang/lib/Sema/Sema.cpp -o /root/bb/Sema.o & wait
MARCH=x86-64 CWK_CLANG=$D/llvm/bin/clang++ LDEXTRA="-flto=thin -Wl,--thinlto-cache-dir=/root/ltoc /root/bb/FoldingSet.o /root/bb/Sema.o $L/lib/libPolly.a $L/lib/libPollyISL.a -lz -lzstd" bash /root/cw/src/build.sh $L $S/tpde/bb $P/cwk 2>&1 | grep -E 'error|undefined|multiple' -A4 | head -30 || true
ls -la $P/cwk; rm -f $P/cwk.o
cp -r $L/lib/clang/* $P/llvm/lib/clang/; rm -rf $P/llvm/lib/clang/*/lib
cp -r /usr/include $P/root/usr/; cp -r /usr/lib/gcc $P/root/usr/lib/; find $P/root/usr/lib/gcc -type f \( -name '*.a' -o -name 'cc1*' -o -name 'lto*' -o -name '*.so*' \) -delete
tar -C /root/src --exclude=.git -cf - rocksdb | tar -C $P -xf -
cd /root/w; sed "s#/root/src/rocksdb#$D/rocksdb#g" fl.txt > $P/fl.txt; grep -v '^/root/w' src.txt | awk 'NR % 3 == 1' | sed "s#/root/src/rocksdb#$D/rocksdb#g" | grep -v '^/root/' > $P/src.txt; wc -l < $P/src.txt; grep -o '/root[^ ]*' $P/fl.txt | sort -u | head
cp /root/cw/bench/14-perf.sh $P/; du -sh $P; echo packed
