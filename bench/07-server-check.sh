# Behaviour of the server on RocksDB: every kind of change, and the program's output each time.
export CWK_CACHE= PATH=/root/bin:$PATH; cd /root/w; F="$(cat fl.txt)"; R=/root/src/rocksdb; W=${W:-cwk}
B(){ timeout 60 $W -v -objdir os -o app.s -- $F -O0 -w $(cat src.txt) > s.log 2>&1; c=$?; echo "[$1] exit $c: $(grep -E 'files compiled|not shared|again,|ended|build  ' s.log | sort | uniq -c | sort -rn | head -9 | tr '\n' ';')"; }
want="found 39365 hash 22655efdb268e84b"; ok(){ [ "$(./app.s /tmp/db.s 100000 2>/dev/null)" = "$want" ] && echo "   output right" || echo "   OUTPUT WRONG"; }
$W -stop -objdir os; rm -rf os
E1=$R/db/compaction/compaction_job.cc; E2=$R/util/coding.cc; H1=$R/db/compaction/compaction_job.h; H2=$R/util/coding.h
for f in $E1 $E2 $H1 $H2; do cp -p $f /tmp/keep.$(basename $f); done
B first; ok; B "no change"
echo 'int cwk_new_function() { return 7; }' >> $E2; B "edit coding.cc"; ok; nm app.s | grep -c cwk_new_function
echo 'int broken( { }' >> $E1; B "syntax error"; grep -m2 error: s.log; cp /tmp/keep.compaction_job.cc $E1; B "fixed"; ok
grep -c compaction_job.h os/*.d | grep -v ':0' | wc -l; echo '// x' >> $H1; B "edit a header few files use"; ok
echo '// x' >> $H2; B "edit a shared header"; ok
for f in $E1 $E2 $H1 $H2; do cp -p /tmp/keep.$(basename $f) $f; done; B "all restored"; ok
grep -B1 -A3 -m3 'error' s.log | head; ps aux | grep -c "[/ ]$W -v -objdir os"; $W -stop -objdir os; sleep .3; ps aux | grep -c "[/ ]$W -v -objdir os"
