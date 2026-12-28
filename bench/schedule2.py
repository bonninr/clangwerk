# Simulates online policies for a cold build: which file to start, on which layer, while headers still load.
# Counts that two threads share a core. Usage: schedule2.py DIR
import sys, itertools
from collections import defaultdict
D = sys.argv[1]; CORES, THREADS, GAIN = 16, 32, 1.28 # a full core does 1.28 times the work of one thread
def speed(n): return 1.0 if n <= CORES else (CORES + (min(n, THREADS) - CORES) * (GAIN - 1)) / n
FULL = speed(THREADS)
cost = defaultdict(float); size = {}
for l in open(D + '/header-times'):
    layer, t, p = l.rstrip('\n').split('\t')
    if p.startswith('/') and not p.endswith('cwk-main.cc') and not p.endswith('/items'): cost[p] += float(t)
own = {}
for l in open(D + '/file-times'):
    layer, u, k, w, p = l.rstrip('\n').split('\t'); own[p] = (float(u) + float(k)) * FULL
paths = []; needs = {}; size = {}
for l in open(D + '/state'):
    if l.startswith('P '): _, _, s, p = l.rstrip('\n').split(' ', 3); paths.append(p); size[p] = int(s)
    elif l.startswith('F '):
        deps = {paths[int(i)] for i in l.split()[2:]}; f = [p for p in deps if p in own]
        if f: needs[f[0]] = {p for p in deps if p in cost and p != f[0]}
files = sorted(needs); C = lambda s: sum(cost[h] for h in s); system = {h for h in cost if '/rocksdb/' not in h}
use = defaultdict(int)
for f in files:
    for h in needs[f]: use[h] += 1
popular = [h for h in cost if use[h] >= len(files) / 70]
# What the server can guess before it has read anything: time by size
kh = C(needs[max(files, key=lambda f: len(needs[f]))]) / sum(size[h] for h in needs[max(files, key=lambda f: len(needs[f]))]); kf = sum(own.values()) / sum(size[f] for f in files)
guess_h = {h: size.get(h, 0) * kh for h in cost}; guess_f = {f: .03 + size[f] * kf * .75 for f in files}

def by_use(): return sorted(popular, key=lambda h: (h not in system, -use[h]))
def by_file(w):
    have = {h for h in popular if h in system}; out = sorted(have, key=lambda h: -use[h]); todo = set(files); pop = set(popular)
    while todo: # next: the file that needs the least for its work
        f = min(todo, key=lambda f: C((needs[f] & pop) - have) / own[f] ** w); new = (needs[f] & pop) - have
        out += sorted(new, key=lambda h: -use[h]); have |= new; todo = {f for f in todo if (needs[f] & pop) - have}
    return out
cache = {}
def prepare(on, steps, guess):
    key = on, steps, guess
    if key in cache: return cache[key]
    order = orders[on]; total = C(order); layers = []; cur = []; acc = 0
    for h in order:
        cur.append(h); acc += cost[h]
        if acc >= total / steps: layers.append(cur); cur = []; acc = 0
    if cur: layers.append(cur)
    at = {h: i for i, l in enumerate(layers) for h in l} # the first layer to have it is at + 1
    def table(c):
        out = [dict.fromkeys(files, 0.0) for _ in range(len(layers) + 1)]
        for f in files:
            for h in needs[f]:
                for k in range(at.get(h, len(layers)) + 1): out[k][f] += c[h]
        return out
    real = table(cost); cache[key] = layers, (table(guess_h) if guess else real), real
    return cache[key]
def simulate(on, steps, during, theta, guess, big):
    layers, miss, true = prepare(on, steps, guess); cf = guess_f if guess else own; ch = guess_h if guess else cost
    left_at = [sum(ch[h] for l in layers[k:] for h in l) for k in range(len(layers) + 1)]; most = max(cf.values())
    real = lambda f, k: true[k][f] + own[f] + .004
    todo = set(files); running = {}; t = .06; k = 0; loading = C(layers[0]) + .02; waste = 0; started = []; loaded_at = 0
    while todo or running:
        while todo:
            n = len(running) + (loading is not None)
            if n >= (during if loading is not None else THREADS): break
            c = list(todo)
            if loading is not None:
                c = [f for f in todo if miss[k][f] <= theta * cf[f]]
                left = left_at[k]
                c += [f for f in todo if miss[k][f] + cf[f] > big * (left + most)]
                if not c: break
            f = max(c, key=lambda f: miss[k][f] + cf[f]); todo.discard(f); running[f] = real(f, k); waste += true[k][f]; started.append((t, k))
        v = speed(len(running) + (loading is not None))
        dt = min([r for r in running.values()] + ([loading] if loading is not None else [])) / v; t += dt
        for f in [f for f in running if running[f] - dt * v < 1e-9]: del running[f]
        for f in running: running[f] -= dt * v
        if loading is not None:
            loading -= dt * v
            if loading < 1e-9: k += 1; loading = C(layers[k]) + .02 if k < len(layers) else None; loaded_at = t
    return t, waste, loaded_at, sum(1 for s, l in started if s < loaded_at)
orders = {'use': by_use()}
def one(a): return simulate(a[0], a[1], a[2], a[3], a[5], a[4]), a
if __name__ == '__main__':
    from multiprocessing import Pool
    print(f'{len(files)} files, one thread each at full speed: {sum(own.values()):.1f} s after headers; popular headers {C(popular):.2f} s; longest file {max(C(needs[f]) + own[f] for f in files):.2f} s', flush=True)
    print('now: %.2f s, headers done at %.2f' % simulate('use', 1, 1, 0, False, 9)[0:3:2], flush=True)
    grid = list(itertools.product(('use',), (5, 10, 14), (12, 16, 24, 32), (.3, 1, 3, 99), (.6, .9), (False, True)))
    grid.sort(key=lambda a: a[1])
    with Pool(4) as pool: res = pool.map(one, grid, 8)
    for guess in (False, True):
        print('with guesses by size:' if guess else 'with the real costs:')
        for r, a in sorted((x for x in res if x[1][5] == guess), key=lambda x: x[0][0])[:8]:
            print('  %.2f s, %.0f s read twice, headers done at %.2f, %d files started before;' % r, 'order %s, %d steps, %d at once, theta %s, big %s' % a[:5])
