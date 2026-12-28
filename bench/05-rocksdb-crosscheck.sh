cd /root/w; echo /root/src/rocksdb/utilities/backup/backup_engine.cc >> src.txt; wc -l < src.txt; cp src.txt src.clang
F="$(cat fl.txt)"; P=/root/src/tpde/build/tpde-llvm/tpde-plugin.so; T="/usr/bin/time -f %es_wall_%Uuser_%Ssys_%MKB"; uptime
echo "-- single file, idle box"; f=/root/src/rocksdb/db/compaction/compaction_job.cc; g=/root/src/rocksdb/util/coding.cc
for s in $f $g; do echo "$(basename $s)"; for o in "-O0" "-O0 -march=haswell" "-O0 -Wall" "-O0 -fpass-plugin=$P" "-O0 -fpass-plugin=$P -include-pch p-fpch-instantiate-templates.pch"; do echo "  [$o] $($T clang++-23 -w $F $o -c $s -o /tmp/x.o 2>&1 | tail -1)"; done; done
clang++-23 -w $F -O0 -ftime-trace -c $f -o /tmp/tt.o; python3 - <<'P'
import json
e=json.load(open('/tmp/tt.json'))['traceEvents']
print({x['name'][6:]:round(x['dur']/1e6,2) for x in e if x['name'].startswith('Total ') and x['dur']>5e4})
P
echo "-- full, same flags and same list"
for i in 1 2; do rm -rf o.O0b; $T ./cl.sh O0b -O0; done; ls o.O0b | wc -l; grep -c error: err.O0b
for i in 1 2 3; do rm -rf o.pt; $T ./cl.sh pt -O0 -fpass-plugin=$P -include-pch p-fpch-instantiate-templates.pch; done; ls o.pt | wc -l; grep -c error: err.pt
for a in O0b pt ftlc-O0; do ls -l app.$a | awk '{print $5,$9}'; for i in 1 2; do ./app.$a /tmp/db.$a 300000; done; done; uptime
