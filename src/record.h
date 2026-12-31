// For the program that records a profile (build.sh --pgo). The compilers of cwk are forks that end with _exit, so without
// this neither what they counted would be written, nor would a fork leave out what its parent has counted before.
#pragma once

#include <unistd.h>

extern "C" int __llvm_profile_write_file(void);
extern "C" void __llvm_profile_reset_counters(void);

namespace record {
[[noreturn]] inline void leave(int code) {
  __llvm_profile_write_file();
  _exit(code);
}
// A layer ends with a signal, so it writes before its first forks and then now and again.
inline pid_t split() {
  static unsigned forks = 0;
  if (forks++ % 64 == 0) __llvm_profile_write_file(), __llvm_profile_reset_counters();
  const pid_t child = fork();
  if (child == 0) __llvm_profile_reset_counters(), forks = 0;
  return child;
}
} // namespace record
#define _exit record::leave
#define fork record::split
