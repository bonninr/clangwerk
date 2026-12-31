// The part of a live update that runs in the program (see live.h). cwk compiles this text once for each object folder and
// links it into programs built with -live.
//
// A thread waits on a socket for the server. The server sends finished machine code for addresses that this thread has
// reserved near the program. Each function of the program starts with one instruction of 5 bytes that does nothing, at an
// address that is a multiple of 16. A single store of 8 bytes turns it into a jump to the new code, so the other
// threads go on: each of them runs either the old function or the new one, and never a half of a jump.
#pragma once

namespace update {
static const char agent[] = R"--(
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <link.h>
#include <pthread.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <unistd.h>

enum { hello = 1, symbols = 2, update = 3 };
struct Head { uint32_t what, zero; uint64_t size; };
struct Program { uint64_t bias, begin, end, region, size; };
struct Update { uint64_t code, code_size, constants, constants_size, data, data_size, frames, starts, jumps; };

static int listener = -1;
static struct Program program;

static int find(struct dl_phdr_info *info, size_t size, void *unused) {
  program.bias = info->dlpi_addr, program.begin = ~(uint64_t)0;
  for (int i = 0; i < info->dlpi_phnum; ++i) {
    const ElfW(Phdr) *p = &info->dlpi_phdr[i];
    if (p->p_type != PT_LOAD) continue;
    const uint64_t from = info->dlpi_addr + p->p_vaddr, to = from + p->p_memsz;
    if (from < program.begin) program.begin = from;
    if (to > program.end) program.end = to;
  }
  return 1; /* the program itself comes first */
}

/* Room for new code from where 32 bits reach all of the program. */
static void reserve(void) {
  const uint64_t size = 256 << 20, step = 64 << 20, page = 4095;
  for (int k = 1; k < 24 && !program.size; ++k) {
    const uint64_t below = (program.begin & ~page) - size - k * step, above = ((program.end + page) & ~page) + k * step;
    const uint64_t at = program.begin > size + k * step + step ? below : above;
    if (!program.bias && at + size > 0x7fff0000) break;
    void *p = mmap((void *)at, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) continue;
    const uint64_t is = (uint64_t)p, low = is < program.begin ? is : program.begin, high = is + size > program.end ? is + size : program.end;
    if (high - low < 0x7fff0000 && (program.bias || high < 0x7fff0000)) program.region = is, program.size = size;
    else munmap(p, size);
  }
}

static int get(int s, void *to, size_t n) {
  for (char *at = to; n;) {
    const ssize_t k = read(s, at, n);
    if (k < 0 && errno == EINTR) continue;
    if (k <= 0) return 0;
    at += k, n -= k;
  }
  return 1;
}
static int put(int s, const void *from, size_t n) {
  for (const char *at = from; n;) {
    const ssize_t k = send(s, at, n, MSG_NOSIGNAL);
    if (k < 0 && errno == EINTR) continue;
    if (k <= 0) return 0;
    at += k, n -= k;
  }
  return 1;
}

static int allow(uint64_t at, uint64_t size, int what) { return !size || !mprotect((void *)at, (size + 4095) & ~4095ull, what); }

/* The return value goes to the server: 0, or what went wrong. */
static uint64_t apply(const char *text) {
  struct Update u;
  memcpy(&u, text, sizeof u), text += sizeof u;
  const char *code = text, *constants = code + u.code_size, *data = constants + u.constants_size;
  const uint64_t *starts = (const uint64_t *)(data + u.data_size), *jumps = starts + u.starts;
  for (uint64_t k = 0; k < u.jumps; ++k) { /* before anything changes */
    const unsigned char *at = (const unsigned char *)jumps[2 * k];
    if (jumps[2 * k] % 8 || !((at[0] == 0x0f && at[1] == 0x1f && at[2] == 0x44) || at[0] == 0xe9)) return 1 + k;
  }
  if (!allow(u.code, u.code_size, PROT_READ | PROT_WRITE) || !allow(u.constants, u.constants_size, PROT_READ | PROT_WRITE) || !allow(u.data, u.data_size, PROT_READ | PROT_WRITE)) return ~0ull;
  memcpy((void *)u.code, code, u.code_size), memcpy((void *)u.constants, constants, u.constants_size), memcpy((void *)u.data, data, u.data_size);
  if (!allow(u.code, u.code_size, PROT_READ | PROT_EXEC) || !allow(u.constants, u.constants_size, PROT_READ)) return ~0ull;
  if (u.frames) { /* so that exceptions pass through the new code */
    void (*sections)(uintptr_t) = (void (*)(uintptr_t))dlsym(RTLD_DEFAULT, "__unw_add_dynamic_eh_frame_section");
    void (*add)(void *) = (void (*)(void *))dlsym(RTLD_DEFAULT, "__register_frame");
    if (sections) sections(u.frames);
    else if (add) add((void *)u.frames);
  }
  for (uint64_t k = 0; k < u.starts; ++k) ((void (*)(void))starts[k])(); /* new variables */
  for (uint64_t k = 0; k < u.jumps; ++k)
    if (!allow(jumps[2 * k] & ~4095ull, 4096, PROT_READ | PROT_WRITE | PROT_EXEC)) return ~0ull;
  syscall(SYS_membarrier, 1 << 6, 0, 0); /* registers for the next one */
  for (uint64_t k = 0; k < u.jumps; ++k) {
    uint64_t *at = (uint64_t *)jumps[2 * k], now = __atomic_load_n(at, __ATOMIC_RELAXED);
    const uint32_t distance = (uint32_t)(jumps[2 * k + 1] - jumps[2 * k] - 5);
    __atomic_store_n(at, (now & 0xffffff0000000000ull) | (uint64_t)distance << 8 | 0xe9, __ATOMIC_RELEASE);
  }
  syscall(SYS_membarrier, 1 << 5, 0, 0); /* all threads read their instructions again */
  for (uint64_t k = 0; k < u.jumps; ++k) allow(jumps[2 * k] & ~4095ull, 4096, PROT_READ | PROT_EXEC);
  return 0;
}

static void answer(int s) {
  struct Head h;
  while (get(s, &h, sizeof h)) {
    char *text = h.size ? mmap(0, h.size + 1, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) : 0;
    if (text == MAP_FAILED || (h.size && !get(s, text, h.size))) return;
    int ok = 0;
    if (h.what == hello) {
      if (!program.size) reserve();
      ok = put(s, &program, sizeof program);
    } else if (h.what == symbols && h.size) {
      ok = 1;
      for (const char *name = text; ok && name < text + h.size; name += strlen(name) + 1) {
        const uint64_t at = (uint64_t)dlsym(RTLD_DEFAULT, name);
        ok = put(s, &at, sizeof at);
      }
    } else if (h.what == update && h.size >= sizeof(struct Update)) {
      const uint64_t result = apply(text);
      ok = put(s, &result, sizeof result);
    }
    if (text) munmap(text, h.size + 1);
    if (!ok) return;
  }
}

static void *wait_for_server(void *unused) {
  for (;;) {
    const int s = accept4(listener, 0, 0, SOCK_CLOEXEC);
    if (s < 0) {
      if (errno == EINTR || errno == ECONNABORTED) continue;
      return 0;
    }
    struct ucred who;
    socklen_t size = sizeof who;
    if (!getsockopt(s, SOL_SOCKET, SO_PEERCRED, &who, &size) && who.uid == getuid()) answer(s);
    close(s);
  }
}

/* A copy made by fork has no thread that could answer. */
static void in_copy(void) { close(listener), listener = -1; }

__attribute__((constructor)) static void start(void) {
  struct sockaddr_un a = {.sun_family = AF_UNIX};
  const char *wanted = getenv("CWK_LIVE");
  if (wanted && !strcmp(wanted, "0")) return;
  const int n = snprintf(a.sun_path + 1, sizeof a.sun_path - 1, "clangwerk-live-%s-%d", CWK_LIVE, (int)getpid());
  dl_iterate_phdr(find, 0);
  listener = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (listener < 0) return;
  sigset_t all, before;
  pthread_t t;
  if (bind(listener, (struct sockaddr *)&a, offsetof(struct sockaddr_un, sun_path) + 1 + n) || listen(listener, 4)) return in_copy();
  pthread_atfork(0, 0, in_copy);
  sigfillset(&all); /* signals are for the threads of the program */
  pthread_sigmask(SIG_SETMASK, &all, &before);
  if (pthread_create(&t, 0, wait_for_server, 0)) in_copy();
  else pthread_detach(t);
  pthread_sigmask(SIG_SETMASK, &before, 0);
}
)--";
} // namespace update
