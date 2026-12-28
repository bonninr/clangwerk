# Where a build spends its time: busy threads over time, memory, page faults, and the hottest functions.
# One clean build for each measurement, so that they do not disturb each other.
export PATH=/root/bin:$PATH; cd /root/w; F="$(cat fl.txt)"; W=${W:-cwk}; mkdir -p pr
idle(){ until ! pgrep -f 'cw/src/build.sh|[f]tlc --cache|[c]wk -v' >/dev/null && [ "$(ps -eo stat | grep -c '^R')" -lt 4 ]; do sleep 1; done; }
cat > pr/watch.py <<'P'
import sys, time
def cpu():
    v = [int(x) for x in open('/proc/stat').readline().split()[1:9]]
    return sum(v) - v[3] - v[4], v[2]
def free():
    return int([l for l in open('/proc/meminfo') if l.startswith('MemAvailable')][0].split()[1])
t0, (b0, s0), m0, low = time.time(), cpu(), free(), 1 << 60
while time.time() - t0 < float(sys.argv[1]):
    time.sleep(.2); (b, s), m = cpu(), free(); low = min(low, m)
    print(f'{time.time()-t0:5.1f} s  busy threads {(b-b0)/20:5.1f}  of which kernel {(s-s0)/20:4.1f}  memory {(m0-m)/1e6:5.1f} GB', flush=True)
    b0, s0 = b, s
print(f'peak memory {(m0-low)/1e6:.1f} GB')
P
B="$W -v -once -objdir oq -o app.q -- $F -O0 -w $(cat src.txt)"
idle; rm -rf oq; python3 pr/watch.py 9 > pr/watch.txt & sleep .4; /usr/bin/time -v $B > pr/time.txt 2>&1; wait; cat pr/watch.txt; grep -E 'cwk: .* s$|round|Elapsed|Maximum|faults|context|User time|System time' pr/time.txt
for k in all user; do idle; rm -rf oq; CWK_PROFILE=$k $B > pr/$k.log 2>&1; mv oq/samples pr/$k.bin; mv oq/samples.maps pr/$k.bin.maps; grep -E 'round|cwk: build' pr/$k.log; done
python3 /root/cw/bench/profile.py $(command -v $W) pr/all.bin pr/user.bin; rm -rf oq
