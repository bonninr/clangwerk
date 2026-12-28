# Builds the cwk in /root/cw/src with cwk itself, unoptimised, to /root/bin/cwk-dev. TOOL is the cwk that does the work.
# Its server stays, so that the next call only compiles what changed.
# SRC, OUT, DIR (work directory), LB (build of Clang), TB (build of TPDE), LLVM and TPDE (sources) can be other places.
export PATH=/root/bin:$PATH; TOOL=${TOOL:-cwk-tool}; S=${DIR:-/root/w/dev} OUT=${OUT:-/root/bin/cwk-dev} SRC=${SRC:-/root/cw/src}; mkdir -p $S; cd $S
for f in $SRC/*.cpp $SRC/*.h; do cmp -s $f ${f##*/} || cp $f .; done
lb=${LB:-/root/src/lb} tpde=${TPDE:-/root/src/tpde} llvm=${LLVM:-/root/src/llvm}; mapfile -t libs < <(find ${TB:-$tpde/bs} -name '*.a')
FL=($($lb/bin/llvm-config --cxxflags) -std=c++20 -O0 -march=x86-64-v3 -fno-rtti -w -DSPDLOG_COMPILED_LIB -DSPDLOG_NO_EXCEPTIONS -DSPDLOG_USE_STD_FORMAT "-DCWK_CLANG=\"$lb/bin/clang++\""
  -I$llvm/clang/include -I$lb/tools/clang/include -I$tpde/tpde-llvm/include -I$tpde/deps/spdlog/include)
t0=$(date +%s%N); $TOOL -v -objdir o -o $OUT -- "${FL[@]}" cwk.cpp $lb/lib/libclang*.a "${libs[@]}" $lb/lib/libLLVM*.a -ldl -lm -lrt > log 2>&1; c=$?
echo "${OUT##*/}: $((($(date +%s%N)-t0)/1000000)) ms, exit $c | $(grep -E 'round|whole' log | cut -c1-120 | tr '\n' ';')"; [ $c = 0 ] || { grep -E 'error|undefined' -A4 log | head -${LINES_OF_ERRORS:-40}; exit $c; }
