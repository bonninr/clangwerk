# Two builds of cwk, or one with two settings, in turns on an idle box. A and B are commands, such as "env X=1 cwk".
export CWK_CACHE= PATH=/root/bin:$PATH; cd /root/w; F="$(cat fl.txt)"; R=/root/src/rocksdb
run(){ rm -rf oc app.c; $1 -v -once -objdir oc -o app.c -- $F -O0 -w $(cat src.txt) > c.log 2>&1 || { echo "$2: BUILD FAILED"; grep -m3 error c.log | cut -c1-200; }; python3 - "$2" <<'P'
import re, sys
s = open('/root/w/c.log').read(); f = lambda p: (re.search(p, s) or ['', '-'])[1]
r = re.search(r'round: (?:351|350) files, ([\d.]+) s.*user ([\d.]+), kernel ([\d.]+), (\d+) faults', s)
print(f'{sys.argv[1]:10} last popular layer after {sum(float(x) for x in re.findall(r"layer [1-5]: .* ([0-9.]+) s", s)):.2f} s, build {f(r"cwk: build +([0-9.]+)")} s; user {r[2]}, kernel {r[3]} CPU-s, {int(r[4])//351} page faults a file')
P
}
for i in $(seq ${N:-3}); do until [ "$(ps -eo stat | grep -c '^R')" -lt 4 ]; do sleep .5; done; run "$A" A; run "$B" B; [ -z "$C" ] || run "$C" C; [ -z "$D" ] || run "$D" D; ./app.c /tmp/db.c 100000 | grep hash; done; rm -rf oc
