# Edits to headers on an idle box: each header twice in a row, since the second edit finds it in the last layer.
export CWK_CACHE= PATH=/root/bin:$PATH; cd /root/w; F="$(cat fl.txt)"; R=/root/src/rocksdb; W=${W:-cwk-pgo}
until ! pgrep -f 'cw/src/build.sh|07-server' >/dev/null && [ "$(ps -eo stat | grep -c '^R')" -lt 4 ]; do sleep 1; done
ms(){ echo $(( ($(date +%s%N) - $1) / 1000000 )); }
B(){ local t=$(date +%s%N); timeout 60 $W -v -objdir op -o app.p -- $F -O0 -w $(cat src.txt) > p.log 2>&1; c=$?; echo "[$1] $(ms $t) ms, exit $c | $(grep -E ' s$' p.log | sed 's/cwk: *//; s/  */ /g' | tr '\n' ',') $(grep -oE '[0-9]+ of [0-9]+ files' p.log)"; [ -z "$MORE" ] || grep -E 'cwk: (round|  last|layer|again|not shared|a group)' p.log | sed "s#$R/##"; }
$W -stop -objdir op; rm -rf op; B "from nothing"; sleep 3
for h in ${H:-db/compaction/compaction_job.h util/coding.h include/rocksdb/slice.h db/version_set.h}; do
  cp -p $R/$h /tmp/k.h
  for i in 1 2; do echo "inline int cwk_h$i() { return $i; }" >> $R/$h; B "edit $h $i"; sleep 2; done
  cp -p /tmp/k.h $R/$h; B "restore $h"; sleep 2
done
./app.p /tmp/db.p 100000; $W -stop -objdir op; git -C $R status --short | head -3
