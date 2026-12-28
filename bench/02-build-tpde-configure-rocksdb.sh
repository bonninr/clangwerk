cd /root/src; export CC=clang-23 CXX=clang++-23
( cmake -S tpde -B tpde/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DLLVM_DIR=/usr/lib/llvm-23/lib/cmake/llvm -DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=mold -DTPDE_INCLUDE_TESTS=OFF > /root/log/tpde.cfg 2>&1; time ninja -C tpde/build > /root/log/tpde.bld 2>&1; echo tpde rc $?; tail -3 /root/log/tpde.bld; find tpde/build -name '*plugin*.so' -o -name tpde-llc -type f ) &
( cmake -S rocksdb -B rb -G Ninja -DCMAKE_BUILD_TYPE=Release -DWITH_GFLAGS=OFF -DWITH_TESTS=OFF -DWITH_BENCHMARK_TOOLS=OFF -DWITH_TOOLS=OFF -DWITH_CORE_TOOLS=OFF -DWITH_LIBURING=OFF -DROCKSDB_BUILD_SHARED=OFF -DFAIL_ON_WARNINGS=OFF -DPORTABLE=haswell -DCMAKE_EXPORT_COMPILE_COMMANDS=ON > /root/log/rb.cfg 2>&1; tail -3 /root/log/rb.cfg; python3 - <<'P'
import json
d=json.load(open('/root/src/rb/compile_commands.json')); print(len(d)); print(d[0]['command'])
P
) &
wait
