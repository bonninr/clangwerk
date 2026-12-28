cd /root/w; tail -4 src.txt; sed -n 1041p /root/src/rocksdb/utilities/backup/backup_engine.cc
T="/usr/bin/time -f %es_wall_%Uuser_%Ssys_%MKB"
cp src.txt src.all; python3 - <<'P'
import re
s=open('src.all').read().split(); k=[]
for f in s:
    t=open(f).read()
    if f!='/root/w/app.cc' and re.search(r'^int main\(',t,re.M): print('drop main',f); continue
    if f.endswith('backup_engine.cc'): continue
    k.append(f)
open('src.txt','w').write('\n'.join(k)+'\n'); print(len(k))
P
sed -i 's/-march=haswell //' fl.txt; F="$(cat fl.txt)"
for O in -O3 -O0; do for i in 1 2 3; do $T /root/bin/ftlc $O -w $F $(cat src.txt) -o app.ftlc$O > ftlc$O.log 2>&1; echo "ftlc $O rc $? $(tail -1 ftlc$O.log)"; done; grep error ftlc$O.log|head -3; done
# headers directly included, by share of files
python3 - <<'P'
import re,collections,os
s=open('src.txt').read().split(); c=collections.Counter()
for f in s:
    for h in set(re.findall(r'^#include\s+([<"][^>"]+[>"])',open(f).read(),re.M)): c[h]+=1
top=[(h,n) for h,n in c.most_common() if n>=18]
print(len(top),top[:12])
R='/root/src/rocksdb/'
own=[h for h,_ in top if h[0]=='"' and (os.path.exists(R+h[1:-1]) or os.path.exists(R+'include/'+h[1:-1])) and 'test' not in h]
std=[h for h,_ in top if h[0]=='<' and not h.endswith('.h>')]
open('pch.h','w').write(''.join('#include %s\n'%h for h in std+own)); print(len(std),len(own))
P
P=/root/src/tpde/build/tpde-llvm/tpde-plugin.so
for v in "" "-fpch-instantiate-templates"; do $T clang++-23 -w $F -O0 $v -x c++-header pch.h -o p$v.pch; ls -l p$v.pch | awk '{print $5}'; done
rm -rf o.pt; $T ./cl.sh pt -O0 -fpass-plugin=$P -include-pch p-fpch-instantiate-templates.pch; grep -c 'error:' err.pt; grep 'error:' err.pt | head -5; grep -c 'Failed to compile function' err.pt
for a in ftlc-O0 ftlc-O3 pt; do [ -x app.$a ] && { ls -l app.$a | awk '{print $5,$9}'; ./app.$a /tmp/db.$a 1000; }; done
