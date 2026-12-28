# Edits to headers: how many files compile before the answer, and whether the ones after it prove the choice right.
# No edit moves a line, so an object that changes after the answer means that a name rule missed something.
export CWK_CACHE= PATH=/root/bin:$PATH; cd /root/w; F="$(cat fl.txt)"; R=/root/src/rocksdb; W=${W:-cwk}; O=${O:-on}
B(){ local t=$(date +%s%N); timeout 60 $W -v -objdir $O -o app.$O -- $F -O0 -w $(cat src.txt) > $O.log 2>&1; c=$?
  echo "[$1] $(( ($(date +%s%N) - t) / 1000000 )) ms, exit $c: $(grep -oE '[0-9]+ of 351 files compiled|[0-9]+ files wait|(look for changes|shared headers|compile|link) +[0-9.]+ s$|again,.*' $O.log | sed "s#$R/##; s/  */ /g" | tr '\n' ';')"; }
want="found 39365 hash 22655efdb268e84b"; ok(){ [ "$(./app.$O /tmp/db.$O 100000 2>/dev/null | grep hash)" = "$want" ] && echo -n "   output right" || echo -n "   OUTPUT WRONG"; }
lines(){ [ -f $O/confirm.log ] || { echo 0; return; }; grep -vc cancelled $O/confirm.log 2>/dev/null || true; }
g(){ grep -E 'cwk: (dirty|touched|everyone)' $O.log | cut -c1-420 | sed 's/^/      /'; }
wait_for(){ for k in $(seq 150); do [ "$(lines)" -gt "$1" ] && break; sleep .1; done; }
E(){ # name, header, sed program. The header first gets a comment, so that it is in its last layer before the edit.
  local h=$R/$2 n; cp -p $h /tmp/h.$O; n=$(lines); sed -i '1 s/$/ \/\/ x/' $h; B x > /dev/null; grep -q 'wait until' $O.log && wait_for $n; sleep ${PAUSE:-1.5}
  n=$(lines); cp $h /tmp/i.$O; sed -i "$3" $h; cmp -s $h /tmp/i.$O && echo "NO EDIT MADE: $1"; rm -rf $O.old; mkdir $O.old; cp -l $O/*.o $O.old/; B "$1"; g; ok; rm -rf $O.snap; mkdir $O.snap; cp -l $O/*.o $O.snap/
  if grep -q 'wait until' $O.log; then wait_for $n; [ $(lines) -gt $n ] || echo -n " NO CONFIRMATION SEEN"; sleep .3; echo "; after the answer: $(grep -v cancelled $O/confirm.log | tail -1)"; /root/bin/objcheck $O.snap $O 351; echo "   control, before the edit:"; /root/bin/objcheck $O.old $O 351 | tail -3; else echo "; nothing left for later"; fi
  n=$(lines); cp -p /tmp/h.$O $h; touch $h; B x > /dev/null; grep -q 'wait until' $O.log && wait_for $n; sleep ${PAUSE:-1}; }
[ /root/bin/objcheck -nt /root/cw/bench/objcheck.cpp ] || /root/llvm-rel/bin/clang++ -std=c++20 -O2 -w -include algorithm -include atomic /root/cw/bench/objcheck.cpp -o /root/bin/objcheck
$W -stop -objdir $O; rm -rf $O; B first; ok; echo; sleep 5
T1(){ E "coding.h: new function" util/coding.h 's/^inline void PutFixed32(std::string\* dst, uint32_t value) {/inline int cwk_new(int a) { return a + 1; } &/'; }
T2(){ E "coding.h: body of PutFixed32" util/coding.h 's/^inline void PutFixed32(std::string\* dst, uint32_t value) {/& if (dst == nullptr) return;/'; }
T3(){ E "compaction_job.h: new member" db/compaction/compaction_job.h 's/^  LogBuffer\* log_buffer_;/& int cwk_member_ = 7;/'; }
T4(){ E "version_set.h: new method" db/version_set.h 's/^  uint64_t current_next_file_number() const {/  int cwk_method() const { return 7; } &/'; }
T5(){ E "version_set.h: body of a method" db/version_set.h 's/^  uint64_t current_next_file_number() const {/& if (this == nullptr) return 1;/'; }
T6(){ E "slice.h: body of starts_with" include/rocksdb/slice.h 's/bool starts_with(const Slice& x) const {/& if (this == nullptr) return true;/'; }
T7(){ E "options.h: comment" include/rocksdb/options.h '1 s/$/ comment/'; }
for t in ${TESTS:-1 2 3 4 5 6 7}; do T$t; done
$W -stop -objdir $O; git -C $R status --short | head -3
