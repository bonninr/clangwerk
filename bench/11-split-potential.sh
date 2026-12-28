# How much of a large file could be split between processes: time without function bodies, with them, and with code.
cd /root/w; F="$(cat fl.txt)"; R=/root/src/rocksdb; C=/root/src/lo/bin/clang++; mkdir -p sp
until ! pgrep -f 'cw/src/build.sh|10-ftlc|[f]tlc --cache|[c]wk -v' >/dev/null && [ "$(ps -eo stat | grep -c '^R')" -lt 4 ]; do sleep 1; done
P="-Xclang -fno-pch-timestamp"; $C $F -O0 -w $P -fpch-instantiate-templates -x c++-header pch5.h -o sp/p.pch || exit 1
m(){ for i in 1 2 3; do local t=$(date +%s%N); "$@" > sp/log 2>&1 || { head -3 sp/log; return; }; echo $(( ($(date +%s%N) - t) / 1000000 )); done | sort -n | sed -n 2p; }
echo ok > sp/e.cc; echo > sp/e.cc; echo "PCH alone $(m $C $F -O0 -w -include-pch sp/p.pch -fsyntax-only sp/e.cc) ms"
for f in db/db_impl/db_impl db/version_set table/block_based/block_based_table_reader db/compaction/compaction_job; do
  a="$C $F -O0 -w -include-pch sp/p.pch $R/$f.cc"
  echo "$f: no bodies $(m $a -fsyntax-only -Xclang -skip-function-bodies) ms, all bodies $(m $a -fsyntax-only) ms, with LLVM IR $(m $a -Xclang -emit-llvm-only -c -o /dev/null) ms, object by LLVM $(m $a -c -o sp/o.o) ms"
done
