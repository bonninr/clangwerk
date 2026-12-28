#!/bin/bash
# train.sh CLANG++ PROFDATA DIR JOBS: records what a Clang does while it compiles files of other projects.
# None of them is a project that the measurements use.
set -euo pipefail
cxx=$1 profdata=$2 dir=$3 jobs=$4; mkdir -p "$dir/raw"; cd "$dir"
get() { [ -d "$2/.git" ] || { git init -q "$2"; git -C "$2" fetch -q --depth 1 "https://github.com/$1" "$3"; git -C "$2" checkout -q FETCH_HEAD; }; }
get fmtlib/fmt fmt 5869e31e9c7b5e5ada6f10c2b3e94a165ad7a951
get nlohmann/json json f19ae72ba9be6d51f0c360915228bfd52077f114
get google/re2 re2 f8d59480c652c6ced3de7de5a54f43769c6feb1a
get abseil/abseil-cpp abseil-cpp c8713eceb8a95713b52c067c735ef4dd8cdba460
get jbeder/yaml-cpp yaml-cpp fce6a3c2ead8ac4146e7f6345f8e34b63f989311
{ ls abseil-cpp/absl/{strings,container,synchronization,status,time,flags}/*.cc | grep -vE 'test|benchmark|mock' | head -60; ls yaml-cpp/src/*.cpp fmt/src/{format,os}.cc re2/re2/*.cc; } > list
printf '#include <nlohmann/json.hpp>\n#include <regex>\n#include <map>\n#include <iostream>\nint main(){auto j=nlohmann::json::parse("{}");std::regex r("a+");std::cout<<j.dump()<<std::regex_match("aa",r);}\n' > json.cc
echo json.cc >> list
printf '#include <vector>\n#include <string>\n#include <unordered_map>\n#include <memory>\n#include <functional>\n#include <algorithm>\n#include <chrono>\n#include <format>\n' > pch.h
export LLVM_PROFILE_FILE=$dir/raw/%4m.profraw
flags="-w -std=gnu++20 -Iabseil-cpp -Iyaml-cpp/include -Iyaml-cpp/src -Ifmt/include -Ire2 -Ijson/include"
xargs -P"$jobs" -I{} sh -c "$cxx $flags -O0 -c -o /dev/null {} 2> /dev/null || echo 'does not compile: {}'" < list
"$cxx" $flags -x c++-header pch.h -o pch.pch
"$profdata" merge -o all.profdata raw/*.profraw
