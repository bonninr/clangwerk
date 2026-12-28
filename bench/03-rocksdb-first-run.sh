mkdir -p /root/w && cd /root/w
cat > app.cc <<'C'
#include <cstdio>
#include <string>
#include <chrono>
#include "rocksdb/db.h"
#include "rocksdb/options.h"
using namespace rocksdb;
static unsigned long long s=88172645463325252ull; static unsigned long long rn(){s^=s<<13;s^=s>>7;s^=s<<17;return s;}
int main(int c,char**v){ int N=c>2?atoi(v[2]):1000; std::string p=v[1]; Options o; o.create_if_missing=true; o.compression=kNoCompression; o.max_background_jobs=2;
 DestroyDB(p,o); std::unique_ptr<DB> db; auto st=DB::Open(o,p,&db); if(!st.ok()){printf("open %s\n",st.ToString().c_str());return 1;}
 auto T=[]{return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();}; double t0=T();
 WriteOptions w; w.disableWAL=true; char k[32]; for(int i=0;i<N;i++){snprintf(k,32,"%016llu",rn()%(N*2ull));st=db->Put(w,k,std::string(100,'a'+i%26)); if(!st.ok()){puts(st.ToString().c_str());return 2;}}
 db->Flush(FlushOptions()); db->CompactRange(CompactRangeOptions(),nullptr,nullptr); double t1=T();
 unsigned long long h=0,f=0; std::string x; for(int i=0;i<N;i++){snprintf(k,32,"%016llu",rn()%(N*2ull)); if(db->Get(ReadOptions(),k,&x).ok()){f++;h=h*31+x[0];}} double t2=T();
 {std::unique_ptr<Iterator> it(db->NewIterator(ReadOptions())); for(it->SeekToFirst();it->Valid();it->Next())h=h*31+it->key()[15]+it->value()[5];} double t3=T();
 printf("found %llu hash %llx\n",f,h); fprintf(stderr,"write %.3f read %.3f scan %.3f\n",t1-t0,t2-t1,t3-t2); }
C
python3 - <<'P'
import json,shlex
d=json.load(open('/root/src/rb/compile_commands.json'))
a=shlex.split(d[0]['command']); base=[x for x in a if x.startswith('-D')]+['-I/root/src/rocksdb','-I/root/src/rocksdb/include']
src=[x['file'] for x in d if '/third-party/' not in x['file']]+['/root/w/app.cc']
print(len(src),[x['file'] for x in d if '/third-party/' in x['file']], [s for s in src if not s.endswith('.cc')][:5], set(tuple(sorted(x for x in shlex.split(e['command']) if x.startswith('-D')))!=tuple(sorted(b for b in base if b.startswith('-D'))) for e in d))
open('src.txt','w').write('\n'.join(src)+'\n'); open('fl.txt','w').write(' '.join(base+['-std=gnu++20','-march=haswell','-pthread','-DNDEBUG']))
P
F="$(cat fl.txt)"; T="/usr/bin/time -f %es_wall_%Uuser_%Ssys_%MKB"
for O in -O3 -O0; do for i in 1 2 3; do $T ftlc 2>/dev/null; $T /root/bin/ftlc $O -w $F $(cat src.txt) -o app.ftlc$O > ftlc$O.log 2>&1; echo "ftlc $O rc $? $(tail -1 ftlc$O.log)"; done; grep -E 'error' ftlc$O.log | head -5; done
# clang drivers: xargs -P32
cat > cl.sh <<'S'
#!/bin/bash
# cl.sh tag flags... ; compile all, link with mold
t=$1; shift; mkdir -p o.$t; F="$(cat fl.txt)"
nl -ba -w1 -s' ' src.txt | xargs -P32 -L1 bash -c 'clang++-23 -w '"$F $*"' -c $1 -o o.'$t'/$0.o' 2>&1 | grep -v '^$' > err.$t
clang++-23 -fuse-ld=mold -pthread -o app.$t o.$t/*.o
S
chmod +x cl.sh; P=/root/src/tpde/build/tpde-llvm/tpde-plugin.so
$T ./cl.sh O0 -O0; $T ./cl.sh tpde -O0 -fpass-plugin=$P; wc -l err.tpde; head -3 err.tpde
$T ./cl.sh O3 -O3; wc -l err.O3
ls -l app.*
