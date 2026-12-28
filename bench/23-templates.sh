# Which class templates the files instantiate, each for itself, and what it costs all together.
export PATH=/root/bin:$PATH; cd /root/w; F="$(cat fl.txt)"; W=${W:-cwk}; rm -rf ot
CWK_TEMPLATE_TIMES=1 $W -v -once -objdir ot -o app.t -- $F -O0 -w $(cat src.txt) 2>&1 | grep -E 'round: 3|build  ' | cut -c1-140
python3 - <<'P'
import glob, collections
t = collections.Counter(); n = collections.Counter()
for f in glob.glob('ot/*.templates'):
    for l in open(f, errors='replace'):
        x, name = l.rstrip('\n').split('\t', 1); t[name] += float(x); n[name] += 1
save = lambda k: t[k] * (n[k] - 1) / n[k]
print(f'{sum(t.values()):.1f} s in {sum(n.values())} instantiations of {len(t)} classes; more than once: {sum(map(save, t)):.1f} s')
order = sorted(t, key=lambda k: -save(k)); saved = once = 0
for i, k in enumerate(order, 1):
    saved += save(k); once += t[k] / n[k]
    if i in (10, 30, 100, 300, 1000, 3000, 10000): print(f'  the first {i}: save {saved:.1f} s, cost {once:.2f} s once')
for m in (3, 10, 30, 100): s = [k for k in t if n[k] >= m]; print(f'  in {m} files or more: {len(s)} classes, save {sum(map(save, s)):.1f} s, cost {sum(t[k] / n[k] for k in s):.2f} s once')
for k in order[:25]: print(f'{t[k]:6.2f} s {n[k]:4} files  {k[:130]}')
P
rm -rf ot app.t
