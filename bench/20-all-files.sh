# Every file compiles from the last layer, with all shared headers, and the program must stay the same.
export CWK_CACHE= PATH=/root/bin:$PATH; cd /root/w; W=${W:-cwk}; O=oa; R=/root/src/rocksdb-all # its own sources
rm -rf $R; cp -r /root/src/rocksdb $R; sed "s#/root/src/rocksdb\b#$R#g" src.txt > src.$O; F="$(sed "s#/root/src/rocksdb\b#$R#g" fl.txt)"
B(){ rm -f app.$O.log; $W -v -objdir $O -o app.$O -- $F -O0 -w $(cat src.$O) > a.log 2>&1; echo "exit $?: $(grep -E 'files compiled|build  |round: 351' a.log | sed 's/cwk: *//' | tr '\n' ';' | cut -c1-200)"; grep -m3 -E 'error' a.log | cut -c1-200; }
$W -stop -objdir $O; rm -rf $O $O.old; B; for k in $(seq 60); do grep -q '^cwk: layer 8' a.log $O/layers.log 2>/dev/null && break; sleep .1; done; sleep 2
mkdir $O.old; cp -l $O/*.o $O.old/
for f in $(cat src.$O); do printf '\n// x\n' >> $f; done; B; grep -c 'again, with' a.log; /root/bin/objcheck $O.old $O 351 | cut -c1-200; OBJCHECK_ALL=1 /root/bin/objcheck $O.old $O 351 | python3 /root/cw/bench/objsame.py $O.old $O 351 | cut -c1-600; ./app.$O /tmp/db.a 100000 | grep hash
$W -stop -objdir $O; rm -rf $O $O.old app.$O $R src.$O
