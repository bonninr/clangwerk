cd /root/src; R=/root/llvm-rel/bin
bash /root/cfg.sh lp -DLLVM_BUILD_INSTRUMENTED=IR -DLLVM_BUILD_RUNTIME=OFF -DLLVM_ENABLE_LTO=OFF > /root/log/lp.cfg 2>&1; tail -1 /root/log/lp.cfg
ninja -C lp clang > /root/log/lp.bld 2>&1; echo "instrumented rc $?"
# training: other projects only, never RocksDB
rm -rf /root/prof; mkdir -p /root/prof /root/tr; cd /root/src; ls -d abseil-cpp re2 yaml-cpp fmt json
{ ls abseil-cpp/absl/{strings,container,synchronization,status,time,flags}/*.cc | grep -vE 'test|benchmark|mock' | head -60; ls yaml-cpp/src/*.cpp fmt/src/{format,os}.cc re2/re2/*.cc; } > /root/tr/list; wc -l < /root/tr/list
export LLVM_PROFILE_FILE=/root/prof/%4m.profraw
C="lp/bin/clang++ -w -std=gnu++20 -Iabseil-cpp -Iyaml-cpp/include -Iyaml-cpp/src -Ifmt/include -Ire2 -Ijson/include -c -o /dev/null"
xargs -P32 -I{} sh -c "$C -O0 {} 2>/dev/null; echo \$?" < /root/tr/list | sort | uniq -c
printf '#include <nlohmann/json.hpp>\n#include <regex>\n#include <map>\n#include <iostream>\nint main(){auto j=nlohmann::json::parse("{}");std::regex r("a+");std::cout<<j.dump()<<std::regex_match("aa",r);}\n' > /root/tr/j.cc
printf '#include <vector>\n#include <string>\n#include <unordered_map>\n#include <memory>\n#include <functional>\n#include <algorithm>\n#include <chrono>\n#include <format>\n' > /root/tr/p.h
$C -O0 /root/tr/j.cc; lp/bin/clang++ -w -std=gnu++20 -x c++-header /root/tr/p.h -o /root/tr/p.pch
$R/llvm-profdata merge -o /root/prof/all.profdata /root/prof/*.profraw && ls -l /root/prof/all.profdata
bash /root/cfg.sh lo -DLLVM_PROFDATA_FILE=/root/prof/all.profdata -DLLVM_ENABLE_LTO=Thin -DLLVM_PARALLEL_LINK_JOBS=2 -DCMAKE_AR=$R/llvm-ar -DCMAKE_RANLIB=$R/llvm-ranlib > /root/log/lo.cfg 2>&1; tail -1 /root/log/lo.cfg
ninja -C lo clang llvm-config LLVMIRReader LLVMOrcJIT LLVMJITLink LLVMPasses LLVMMIRParser LLVMIRPrinter > /root/log/lo.bld 2>&1; echo "optimised rc $?"; tail -1 /root/log/lo.bld
