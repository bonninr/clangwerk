# Builds cwk with cwk, unoptimised, and then a program with the result. The time of each edit of cwk.cpp is the time
# until the new cwk is linked. PROOF=1 also compares the objects of the program with those of the usual cwk.
export CWK_CACHE= PATH=/root/bin:$PATH; W=${W:-cwk-pgo}; S=/root/w/self; rm -rf $S; mkdir -p $S; cp /root/cw/src/*.cpp /root/cw/src/*.h $S; cd $S
lb=/root/src/lb tpde=/root/src/tpde; mapfile -t libs < <(find $tpde/${TB:-bs} -name '*.a')
FL=($($lb/bin/llvm-config --cxxflags) -std=c++20 -O0 -march=x86-64-v3 -fno-rtti -w -DSPDLOG_COMPILED_LIB -DSPDLOG_NO_EXCEPTIONS -DSPDLOG_USE_STD_FORMAT "-DCWK_CLANG=\"$lb/bin/clang++\""
  -I/root/src/llvm/clang/include -I$lb/tools/clang/include -I$tpde/tpde-llvm/include -I$tpde/deps/spdlog/include)
B(){ local t0=$(date +%s%N); $W -v -objdir o -o self -- "${FL[@]}" cwk.cpp $lb/lib/libclang*.a "${libs[@]}" $lb/lib/libLLVM*.a -ldl -lm -lrt > log 2>&1; c=$?; echo "[$1] $((($(date +%s%N)-t0)/1000000)) ms, exit $c | $(grep -E 'round|link  |build  ' log | tr -s ' ' | tr '\n' ';' | cut -c1-200)"; [ $c = 0 ] || grep -E 'error|undefined' log | head -8 | cut -c1-250; return $c; }
B "from nothing" || exit 1; sleep 3
for i in 1 2 3; do sed -i "s|^static bool loading() {.*|static bool loading() { static volatile int cwk_e$i; return !g.layers.empty() \&\& !g.layers.back().ready; }|" cwk.cpp; B "edit $i"; nm self | grep -c "cwk_e$i"; done
$W -stop -objdir o; ls -la self | awk '{print $5}'; cd /root/w; F="$(cat fl.txt)"; rm -rf os2 os3
/usr/bin/time -f 'RocksDB with it: %e s' $S/self -once -objdir os2 -o app.s2 -- $F -O0 -w $(cat src.txt) 2>&1 | tail -3; ./app.s2 /tmp/db.s 100000
[ -n "$PROOF" ] && { CWK_COMPARABLE=1 $S/self -once -objdir os2 -o app.s2 -- $F -O0 -w $(cat src.txt); CWK_COMPARABLE=1 $W -once -objdir os3 -o app.s3 -- $F -O0 -w $(cat src.txt); OBJCHECK_ALL=1 objcheck os2 os3 351 | tee self.txt | tail -1; python3 /root/cw/bench/objsame.py os2 os3 351 < self.txt | cut -c1-300 | head; }
rm -rf os2 os3 app.s2 app.s3
