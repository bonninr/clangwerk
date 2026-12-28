// What cwk.cpp needs from the system. On Linux these are mostly the system calls themselves. On macOS, functions with
// the same names stand in for what is missing there.
#pragma once

#include <string>

#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#ifndef __APPLE__

#include <semaphore.h>
#include <sys/prctl.h>
#include <sys/syscall.h>

constexpr const char *own_program = "/proc/self/exe", *own_files = "/proc/self/fd";
static int open_pidfd(pid_t p) { return syscall(SYS_pidfd_open, p, 0); }
static void before_exec() {}
static void wait_for_end(int) { pause(); }
static void find_sdk() {}
static std::string environment() { return ""; }
static bool in_sdk(const std::string &) { return false; }

#else

#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include <dirent.h>
#include <fcntl.h>
#include <sys/event.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/time.h>

#ifndef CWK_OWN_MALLOC // memory.h shares the process with the allocator of the system here
#define CWK_SYSTEM_MALLOC
#endif

#define st_mtim st_mtimespec
#define st_atim st_atimespec

constexpr int MADV_HUGEPAGE = MADV_NORMAL; // the system decides
constexpr const char *own_files = "/dev/fd";
extern "C" int _NSGetExecutablePath(char *, uint32_t *); // its header has macros with names that LLVM uses too
static const std::string own_program = [] {
  char path[PATH_MAX];
  uint32_t size = sizeof path;
  char *real = _NSGetExecutablePath(path, &size) ? nullptr : realpath(path, nullptr);
  std::string s = real ? real : "cwk";
  free(real);
  return s;
}();

// Processes can only share semaphores that have a name. Here, bytes in a pipe count instead.
struct sem_t {
  int from, to;
};
static int sem_post(sem_t *s) { return ::write(s->to, "", 1) == 1 ? 0 : -1; }
static int sem_wait(sem_t *s) {
  char c;
  ssize_t n;
  while ((n = ::read(s->from, &c, 1)) < 0 && errno == EINTR) {}
  return n == 1 ? 0 : -1;
}
static int sem_init(sem_t *s, int, unsigned n) {
  if (pipe(&s->from)) return perror("cwk"), _exit(1), -1;
  while (n--) sem_post(s);
  return 0;
}

// A file that can be read once the process has ended, like a pidfd.
static int open_pidfd(pid_t p) {
  int q = kqueue();
  struct kevent e;
  EV_SET(&e, p, EVFILT_PROC, EV_ADD, NOTE_EXIT, 0, nullptr);
  if (!kevent(q, &e, 1, nullptr, 0, nullptr)) return q;
  EV_SET(&e, 1, EVFILT_USER, EV_ADD, 0, 0, nullptr); // it has ended already
  kevent(q, &e, 1, nullptr, 0, nullptr);
  EV_SET(&e, 1, EVFILT_USER, 0, NOTE_TRIGGER, 0, nullptr);
  kevent(q, &e, 1, nullptr, 0, nullptr);
  return q;
}

// A process does not end with its parent. Layers end when nothing is left that could send them a command.
constexpr int PR_SET_PDEATHSIG = 1;
static int prctl(int, int) { return 0; }
static void wait_for_end(int fd) {
  char c;
  while (::read(fd, &c, 1) > 0 || errno == EINTR) errno = 0;
  _exit(0);
}

// Sockets have no such option when they open. The files close in before_exec.
constexpr int SOCK_CLOEXEC = 0, MSG_CMSG_CLOEXEC = 0;
static int accept4(int s, sockaddr *a, socklen_t *n, int) { return accept(s, a, n); }

static void before_exec() {
  if (DIR *d = opendir(own_files)) {
    while (dirent *e = readdir(d))
      if (int fd = atoi(e->d_name); fd > 2) fcntl(fd, F_SETFD, FD_CLOEXEC);
    closedir(d);
  }
}

// Clang takes the folder of the system headers and libraries from this variable.
static void find_sdk() {
  if (getenv("SDKROOT")) return;
  FILE *f = popen("xcrun --sdk macosx --show-sdk-path 2> /dev/null", "r");
  char path[PATH_MAX];
  std::string s = f && fgets(path, sizeof path, f) ? path : "";
  if (f) pclose(f);
  while (!s.empty() && s.back() == '\n') s.pop_back();
  if (!s.empty()) setenv("SDKROOT", s.c_str(), 1), setenv("CWK_FOUND_SDK", "1", 1);
}

// The variables of the caller that change what Clang does with the same command.
static std::string environment() {
  std::string all;
  for (const char *name : {"SDKROOT", "DEVELOPER_DIR", "MACOSX_DEPLOYMENT_TARGET"})
    if (const char *value = getenv(name); value && !(name[0] == 'S' && getenv("CWK_FOUND_SDK"))) all += std::string(name) + "=" + value + "\n";
  return all;
}

static bool in_sdk(const std::string &path) { return path.find(".sdk/") != std::string::npos; }

// TPDE writes ELF only, so LLVM makes all objects.
namespace llvm {
class Module;
class Triple;
} // namespace llvm
namespace tpde_llvm {
struct LLVMCompiler {
  static LLVMCompiler *create(const llvm::Triple &) { return nullptr; }
  bool compile_to_elf(llvm::Module &, std::vector<uint8_t> &) { return false; }
};
} // namespace tpde_llvm
namespace spdlog {
namespace level {
enum { off };
}
static void set_level(int) {}
} // namespace spdlog

#endif
