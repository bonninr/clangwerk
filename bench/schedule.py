# Simulates cold builds from the costs that 19-costs.sh measured. Usage: schedule.py DIR [CORES] [SPEED]
# A layer is a process that has read some headers. A file starts from any layer and reads the rest itself.
import heapq, sys
from collections import defaultdict
D = sys.argv[1]; P = int(sys.argv[2]) if len(sys.argv) > 2 else 32; SPEED = float(sys.argv[3]) if len(sys.argv) > 3 else 1
FORK = .012 # a layer's fork, with its page tables
cost = defaultdict(float); order = []; finish = []
for l in open(D + '/header-times'):
    layer, t, p = l.rstrip('\n').split('\t'); t = float(t) / SPEED
    if p == 'templates': finish.append((int(layer), t)); continue
    if not p.startswith('/') or p.endswith('cwk-main.cc') or p.endswith('/items'): cost['base'] += t; continue
    if p not in cost: order.append(p)
    cost[p] += t
own = {}
for l in open(D + '/file-times'):
    layer, u, k, w, p = l.rstrip('\n').split('\t'); own[p] = (float(u) + float(k)) / SPEED
paths = []; needs = {}
for l in open(D + '/state'):
    if l.startswith('P '): paths.append(l.rstrip('\n').split(' ', 3)[3])
    elif l.startswith('F '):
        deps = {paths[int(i)] for i in l.split()[2:]}; f = [p for p in deps if p in own]
        if f: needs[f[0]] = {p for p in deps if p in cost and p != f[0]}
files = sorted(needs)
C = lambda s: sum(cost[h] for h in s)
use = defaultdict(int)
for f in files:
    for h in needs[f]: use[h] += 1
print(f'{len(files)} files, {len(cost)} headers; all headers {C(cost):.2f} s, templates {[round(t, 2) for _, t in finish]}; files after headers {sum(own.values()):.1f} CPU-s')
alone = sorted(((C(needs[f]) + own[f], C(needs[f]), own[f], f.split("/rocksdb/")[-1]) for f in files), reverse=True)
print(f'every file alone: {sum(a[0] for a in alone):.0f} CPU-s; longest: ' + '; '.join(f'{a[3]} {a[1]:.2f}+{a[2]:.2f}' for a in alone[:4]))
top = sorted(cost.items(), key=lambda x: -x[1])[:12]; print('costly headers: ' + ', '.join(f'{p.split("/")[-1]} {t:.3f} ({use[p]})' for p, t in top))

def run(layers, name):
    """layers: list of (parent, set of headers). Each starts when its parent is ready. Files are placed greedily."""
    ready = []; have = []
    for parent, extra in layers:
        base = have[parent] if parent >= 0 else set(); new = extra - base
        have.append(base | new); ready.append((ready[parent] + FORK if parent >= 0 else 0) + C(new) + (.05 if new else 0))
    # Time by which each file can be done at best, over the layers; then list scheduling, the longest first.
    remaining = {f: [(C(needs[f] - have[l]) + own[f] + FORK, l) for l in range(len(layers))] for f in files}
    events = sorted((r, i) for i, r in enumerate(ready)); layer_end = {i: r for r, i in events}
    free = [0.0] * P; heapq.heapify(free)
    # layers occupy a core while they load
    busy = sorted((ready[p] if p >= 0 else 0, ready[i]) for i, (p, _) in enumerate(layers))
    best = None
    for horizon in [x * .1 for x in range(8, 120)]:
        # feasible if every file, started from its cheapest layer that lets it end in time, fits in the area
        load = sum(b - a for a, b in busy); ok = True; latest = []
        for f in files:
            c = [(d, l) for d, l in remaining[f] if ready[l] + d <= horizon]
            if not c: ok = False; break
            d, l = min(c); load += d; latest.append((ready[l], d))
        if not ok or load > P * horizon: continue
        # check by list scheduling: by the time each must start
        cores = [0.0] * P; heapq.heapify(cores); end = 0; pending = sorted(latest, key=lambda x: (horizon - x[1])); t = 0
        late = sorted(latest, key=lambda x: x[0]); q = []; k = 0; nbusy = [(a, b) for a, b in busy]
        for a, b in nbusy: heapq.heappop(cores); heapq.heappush(cores, b) if a == 0 else heapq.heappush(cores, 0.0)
        while k < len(late) or q:
            c = heapq.heappop(cores)
            if not q and k < len(late): c = max(c, late[k][0])
            while k < len(late) and late[k][0] <= c: heapq.heappush(q, -late[k][1]); k += 1
            d = -heapq.heappop(q); heapq.heappush(cores, c + d); end = max(end, c + d)
        if best is None or end < best[0]: best = (end, load, horizon)
    print(f'{name:42} {len(layers):2} layers, last ready {max(ready):.2f} s: done at {best[0]:.2f} s, {best[1]:.0f} CPU-s' if best else f'{name}: none')
    return best

system = {h for h in cost if not '/rocksdb/' in h}; popular = [h for h in order if use[h] >= len(files) / 70]
allh = set(order); pop = set(popular) | system
run([(-1, set()), (0, pop)], 'now: all popular headers, then the files')
def chain(sets):
    out = [(-1, set())]
    for s in sets: out.append((len(out) - 1, s))
    return out
rank = sorted(allh, key=lambda h: (h not in system, -use[h]))
for n in (4, 8, 12, 20):
    k = max(1, len(rank) // n); run(chain([set(rank[i:i + k]) for i in range(0, len(rank), k)]), f'chain by use, {n} steps')

def tree(target, depth_cost, most):
    """Splits the files in two while a group's headers take longer than the target; each group shares what most of its files need."""
    layers = [(-1, set())]
    def grow(parent, have, group, at):
        n = len(group); count = defaultdict(int)
        for f in group:
            for h in needs[f] - have: count[h] += 1
        share = {h for h, c in count.items() if c >= max(2, n * depth_cost)}
        # stop at the target
        me, now_have, t = parent, have, at
        if share: layers.append((parent, share)); me = len(layers) - 1; now_have = have | share; t = at + C(share)
        rest = sum(C(needs[f] - now_have) for f in group)
        if n < 8 or len(layers) >= most or rest < .3 or t > target: return
        # two seeds: the file with the largest rest, and the one that differs most from it
        a = max(group, key=lambda f: C(needs[f] - now_have)); A = needs[a] - now_have
        b = max(group, key=lambda f: C((needs[f] - now_have) ^ A)); B = needs[b] - now_have
        one = [f for f in group if C((needs[f] - now_have) ^ A) <= C((needs[f] - now_have) ^ B)]; two = [f for f in group if f not in set(one)]
        if not two: return
        grow(me, now_have, one, t); grow(me, now_have, two, t)
    grow(0, set(), files, 0); return layers
for share in (.3, .5, .7, .9):
    for most in (8, 16, 32): run(tree(9, share, most), f'tree, shared by {share:.0%}, up to {most}')
