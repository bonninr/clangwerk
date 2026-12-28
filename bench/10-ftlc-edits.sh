# FTLC with its cache on, for the same edits as 08 and 09. Each file is edited three times.
export PATH=/root/bin:$PATH FTLC_CACHE_DIR=/root/w/fc; cd /root/w; F="$(cat fl.txt)"; R=/root/src/rocksdb
until ! pgrep -f 'cw/src/build.sh|[c]wk -v|[c]wk-pgo -v' >/dev/null && [ "$(ps -eo stat | grep -c '^R')" -lt 4 ]; do sleep 1; done
b(){ local t=$(date +%s%N); ftlc --cache -O0 -w $F $(cat src.ftlc) -o app.fe > fe.log 2>&1; c=$?; echo -n "$(( ($(date +%s%N) - t) / 1000000 )) ms (exit $c)  "; }
echo "no change $(b)$(b)$(b)"
for f in util/coding.cc db/version_set.cc db/db_impl/db_impl.cc db/version_set.h util/coding.h; do
  cp -p $R/$f /tmp/f.keep; echo -n "$f "
  for i in 1 2 3; do echo "inline int cwk_f$i() { return $i; }" >> $R/$f; b; done; echo; cp -p /tmp/f.keep $R/$f
done; git -C $R status --short | head -3
