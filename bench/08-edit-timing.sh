# timing on an idle box: clean build and edits, cwk-pgo against FTLC
export CWK_CACHE= PATH=/root/bin:$PATH; cd /root/w; F="$(cat fl.txt)"; R=/root/src/rocksdb; W=${W:-cwk-pgo}
until [ "$(ps -eo stat | grep -c "^R")" -lt 4 ]; do sleep 1; done
B(){ local t0=$(date +%s%N) t1; $W -v -objdir op -o app.p -- $F -O0 -w $(cat src.txt) > p.log 2>&1; c=$?; t1=$(date +%s%N); echo "[$1] $(( (t1-t0)/1000000 )) ms, exit $c | $(grep -E ' s$' p.log | sed 's/cwk: *//; s/  */ /g' | tr '\n' ',') $(grep -oE '[0-9]+ files with plain|[0-9]+ of [0-9]+ files' p.log | tr '\n' ' ')"; }
for i in ${CLEAN:-1 2 3}; do $W -stop -objdir op; rm -rf op; B "from nothing"; done; ./app.p /tmp/db.p 100000
for f in util/coding cache/lru_cache db/memtable options/options_helper db/compaction/compaction_job table/block_based/block_based_table_reader db/version_set db/db_impl/db_impl; do s=$R/$f.cc; cp -p $s /tmp/k.cc; for i in 1 2 3; do echo "int cwk_edit_$i() { return $i; }" >> $s; B "edit $f"; [ "$(nm app.p | grep -c "cwk_edit_$i")" = 1 ] || echo "EDIT MISSING"; done; cp -p /tmp/k.cc $s; done
B "restore all"; ./app.p /tmp/db.p 100000
