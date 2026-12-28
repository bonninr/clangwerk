# On a machine that allows perf: counters, kernel functions and cache misses of a clean build of a third of RocksDB.
cd /srv/organs/clangwerk; F="$(cat fl.txt) --sysroot=$PWD/root"; cwk="./cwk -v -once -objdir op -o app -- $F -O0 -w $(cat src.txt)"; run="runuser -u $(id -un) -- $cwk"
sed -i '/^\/root\//d' src.txt; cwk="$(echo "$cwk" | sed 's# /root/[^ ]*##g')"; run="runuser -u $(id -un) -- $cwk"
rm -rf op; $cwk > first.log 2>&1; grep -E 'round|cwk: (shared|compile|build)|error' first.log | head -12
for e in cycles,instructions,branch-misses,page-faults cache-references,cache-misses,LLC-loads,LLC-load-misses dTLB-loads,dTLB-load-misses,dTLB-store-misses,iTLB-load-misses; do
  rm -rf op; sudo perf stat -e $e -- $run 2>&1 | grep -E '^ +[0-9<]'; done
for e in cycles cache-misses; do rm -rf op; sudo perf record -q -F 499 -e $e -o /srv/organs/clangwerk/$e.data -- $run > /dev/null 2>&1
  echo "== $e by object"; sudo perf report -i $e.data --stdio --sort dso 2>/dev/null | grep -E '^ +[0-9]' | head -8
  echo "== $e by function"; sudo perf report -i $e.data --stdio --sort dso,sym 2>/dev/null | grep -E '^ +[0-9]' | cut -c1-140 | head -70
  echo "== $e, kernel functions"; sudo perf report -i $e.data --stdio --sort sym --dsos '[kernel.kallsyms]' 2>/dev/null | grep -E '^ +[0-9]' | cut -c1-110 | head -30; sudo rm -f $e.data; done
rm -rf op; echo finished
