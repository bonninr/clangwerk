# Builds of something that was built before: after "make clean", on another branch and back, and with new time stamps only.
export PATH=/root/bin:$PATH CWK_CACHE=/root/w/cache27; W=${W:-cwk-pgo}; cd /root/w; F="$(cat fl.txt)"; R=/root/src/rocksdb; rm -rf o27 app.27 $CWK_CACHE
B(){ local n=$1; shift; local t0=$(date +%s%N); $W -v "$@" -objdir o27 -o app.27 -- $F -O0 -w $(cat src.txt) > 27.log 2>&1; c=$?; echo "[$n] $((($(date +%s%N)-t0)/1000000)) ms, exit $c, $(grep -oE '[0-9]+ of [0-9]+ files compiled|starts from the last build' 27.log | tr '\n' ' ')"; ./app.27 /tmp/db.27 20000 | grep -q 'found 7808 hash c2350bed7d49ce83' || echo WRONG; }
B "from nothing"; sleep 6; du -sh --apparent-size $CWK_CACHE o27 | tr '\n' ' '; du -shc $CWK_CACHE o27 | tail -1
rm -f o27/*.o; B "objects deleted"; rm -f o27/*.o app.27; B "objects and program deleted"; rm -rf o27 app.27; B "everything deleted"; sleep 2
$W -stop -objdir o27; rm -rf o27 app.27; B "everything deleted, no server"; sleep 6; B "again"
touch $R/include/rocksdb/slice.h $R/db/db_impl/db_impl.cc; B "touched"
cp $R/util/coding.cc /tmp/k27; sed -i 's/^void PutVarint/\n&/;s/^char\* EncodeVarint32(.*{$/& int cwk_x = 1; (void)cwk_x;/' $R/util/coding.cc; B "edit"; sleep 2; cp /tmp/k27 $R/util/coding.cc; B "back"; sleep 2; rm -rf o27 app.27; B "everything deleted after an edit"; sleep 1
B "-fresh" -fresh; git -C $R status --short; $W -stop -objdir o27; rm -rf o27 app.27 $CWK_CACHE
