# Like schedule2.py, but the policy only knows what the server knows on a first build: the headers each file includes
# directly, how many files use each, and file sizes. Usage: schedule3.py COSTS SOURCES
import os, re, sys, itertools; sys.dont_write_bytecode = True
from collections import defaultdict
sys.argv, SRC = sys.argv[:2], sys.argv[2]
from schedule2 import cost, own, needs, files, system, speed, C, THREADS
R = '/root/src/rocksdb/'
def direct(path):
    out, depth = [], 0
    for l in open(SRC + '/' + path[len(R):], encoding='utf8', errors='replace'):
        l = l.lstrip()
        if not l.startswith('#'): continue
        l = l[1:].lstrip()
        if l.startswith('if'): depth += 1
        elif l.startswith('endif'): depth -= 1
        m = re.match(r'include\s*([<"])([^>"]+)[>"]', l)
        if m and not depth and re.search(r'(^|/)[^./]*(\.(h|hh|hpp))?$', m[2]):
            name = m[2]
            if m[1] == '<': item = '<' + name + '>'
            else: item = next((p for p in (os.path.dirname(path) + '/' + name, R + name, R + 'include/' + name) if p in cost), name)
            if item not in out: out.append(item)
    return out
incl = {f: direct(f) for f in files if f.startswith(R) and os.path.exists(SRC + '/' + f[len(R):])}
missing_src = [f for f in files if f not in incl]; [incl.setdefault(f, []) for f in missing_src]
count = defaultdict(int)
for f in files:
    for i in incl[f]: count[i] += 1
graph_needs = {}
def closure(item): # headers that an item brings, from the files that include it: what all of them have
    if item not in graph_needs:
        if item.startswith('<'): graph_needs[item] = {h for h in system if h.endswith('/' + item[1:-1])}
        else:
            users = [needs[f] for f in files if item in incl[f]]; s = set.intersection(*users) if users else set(); graph_needs[item] = s | {item}
    return graph_needs[item]
popular = sorted((i for i in count if count[i] >= len(files) // 70), key=lambda i: (i[0] != '<', -count[i]))
sizes = {f: os.path.getsize(SRC + '/' + f[len(R):]) if f not in missing_src else 1000 for f in files}
# The time of a file was measured with the popular headers read, so it includes the others.
known = set(system)
for i in popular: known |= closure(i)
extra = {f: C(needs[f] - known) for f in files}; own = {f: max(.01, own[f] - extra[f]) for f in files}
def groups(kind, n):
    std = [i for i in popular if i[0] == '<']; rest = [i for i in popular if i[0] != '<']
    if kind == 'equal': size = max(8, -(-len(popular) // n)); return [popular[k:k + size] for k in range(0, len(popular), size)]
    if kind == 'use': return [std] + [g for g in (rest[k * len(rest) // n:(k + 1) * len(rest) // n] for k in range(n)) if g]
    if kind == 'doubling': # few of the most used, then more and more
        out, k, size = [std], 0, n
        while k < len(rest): out.append(rest[k:k + size]); k += size; size *= 2
        return out
def simulate(kind, n, big, slack, during, trace=False):
    gs = groups(kind, n); have = [set()]
    for g in gs:
        s = set(have[-1])
        for i in g: s |= closure(i) if i[0] != '<' else system if i == popular[0] else closure(i)
        have.append(s)
    load = [C(have[k + 1] - have[k]) + .02 for k in range(len(gs))]; seen = [set()]
    for g in gs: seen.append(seen[-1] | set(g))
    pop = set(popular); left = [{f: sum(1 for i in incl[f] if i in pop and i not in s) for f in files} for s in seen]
    order = sorted(files, key=lambda f: -sizes[f]); rank = {f: k for k, f in enumerate(order)}
    todo = set(files); running = {}; t = .06; k = 0; loading = load[0]; started = 0; loaded_at = 0; twice = 0
    while todo or running:
        while todo:
            if len(running) + (loading is not None) >= (during if loading is not None else THREADS): break
            c = todo if loading is None else [f for f in todo if left[k][f] <= slack * len(incl[f]) or (k >= 1 and rank[f] < big)]
            if not c: break
            f = min(c, key=lambda f: rank[f]); todo.discard(f); m = C(needs[f] - have[k]); running[f] = m + own[f] + .004; twice += m
            started += loading is not None
        v = speed(len(running) + (loading is not None)); dt = min(list(running.values()) + ([loading] if loading is not None else [])) / v; t += dt
        for f in [f for f in running if running[f] - dt * v < 1e-9]: del running[f]
        for f in running: running[f] -= dt * v
        if loading is not None:
            loading -= dt * v
            if loading < 1e-9: k += 1; loading = load[k] if k < len(gs) else None; loaded_at = t
    return t, loaded_at, started, twice, [round(x, 2) for x in load]
if __name__ == '__main__':
    print(f'one thread each: {sum(own.values()):.1f} s in the files, {sum(extra.values()):.1f} s in headers that only a few of them use')
    print(f'{len(files)} files ({len(missing_src)} without source), {len(popular)} popular items')
    r = simulate('equal', 5, 0, -1, 1); print('now: %.2f s, headers done at %.2f; ' % r[:2], r[4])
    res = [(simulate(k, n, b, s, d), k, n, b, s, d) for (k, n), b, s, d in itertools.product([('equal', 5), ('equal', 10), ('use', 5), ('use', 10), ('use', 14), ('doubling', 4), ('doubling', 8)], (0, 8, 16, 32), (0, .1, .25, .5), (16, 32))]
    for r in sorted(res, key=lambda r: r[0][0])[:12]: print('  %.2f s, headers done at %.2f, %d started before, %.0f s read twice; ' % r[0][:4], 'groups %s %s, %s biggest at once, %s missing allowed, %s at once' % r[1:], r[0][4])
