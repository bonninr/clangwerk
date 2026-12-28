# What each header and each file costs, for bench/schedule.py: objdir/header-times, file-times, state; and each file on its own.
export PATH=/root/bin:$PATH CWK_HEADER_TIMES=1; cd /root/w; F="$(cat fl.txt)"; W=${W:-cwk}; O=ot
$W -stop -objdir $O; rm -rf $O; $W -v -objdir $O -o app.$O -- $F -O0 -w $(cat src.txt) 2>&1 | grep -E 'layer |build|round'
for k in $(seq 100); do [ -s $O/state ] && [ "$(cut -f1 $O/header-times | sort -un | tail -1)" -ge 8 ] && break; sleep .1; done; sleep 1; $W -stop -objdir $O
tail -n 2 $O/header-times; wc -l $O/header-times $O/file-times $O/state; tar czf /root/w/costs.tgz -C $O header-times file-times state; rm -rf $O app.$O
