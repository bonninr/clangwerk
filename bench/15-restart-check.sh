# The saved state: a new server compiles only what changed since the last one. Also a file that does not fit the last layer.
export CWK_CACHE= PATH=/root/bin:$PATH; cd /root/w; F="$(cat fl.txt)"; R=/root/src/rocksdb; W=${W:-cwk}; D=$PWD/or
B(){ local t=$(date +%s%N); timeout 60 $W -v -objdir or -o app.r -- ${X:-} $F -O0 -w $(cat src.txt) > r.log 2>&1; c=$?; echo "[$1] $(( ($(date +%s%N) - t) / 1000000 )) ms, exit $c: $(grep -oE '[0-9]+ of 351 files compiled|again,.*|cwk: round.*layers.*' r.log | sed "s#$R/##; s/ in all processes.*layers/, layers/" | tr '\n' ';')"; }
want="found 39365 hash 22655efdb268e84b"; ok(){ [ "$(./app.r /tmp/db.r 100000 2>/dev/null | grep hash)" = "$want" ] && echo "   output right" || echo "   OUTPUT WRONG"; }
stop(){ $W -stop -objdir or; sleep .5; ls -la or/state | awk '{print "   state " $5 " bytes"}'; }
E1=$R/util/coding.cc; H=$R/util/coding.h; cp -p $E1 /tmp/r1; cp -p $H /tmp/r2
$W -stop -objdir or; rm -rf or; B first; ok; stop
B "restart, no change"; ok; stop
echo 'int cwk_restart() { return 7; }' >> $E1; B "restart, coding.cc changed"; nm app.r | grep -c cwk_restart; ok; cp -p /tmp/r1 $E1; stop
rm app.r; B "restart, coding.cc restored, program deleted"; nm app.r | grep -c cwk_restart; ok
rm app.r; B "program deleted, same server"; ok; stop
rm or/5.o or/6.o; B "restart, two objects deleted"; ok
echo '// x' >> $H; B "coding.h changed 1"; ok; echo '// y' >> $H; B "coding.h changed 2"; ok; cp -p /tmp/r2 $H; B "coding.h restored"; ok; stop
X=-DCWK_OTHER B "restart, other flags"; ok; $W -stop -objdir or; git -C $R status --short | head -3
