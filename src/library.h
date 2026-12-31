// A process that has read the headers of the C++ library, for the first build of a program.
//
// The library takes most of the time of a small build, and it is the same for every program with the same options. After
// the answer to a first build, a process in the background reads the library headers of that program, and those that most
// programs use if the options name no folders. It then waits at the end of its layer. The next command that needs a server gets a fork of this process
// instead: that fork is the server, and a fork of it goes on as layer 1.
//
// There is one for each set of options (key), at most `most` of them. It ends after an hour without use, or when a header
// has changed. The folder of CWK_CACHE has their sockets, and a list of the headers for each set. CWK_LIBRARY names another
// folder, and CWK_LIBRARY=0 does without. Included by cwk.cpp.
#pragma once

namespace library {
constexpr unsigned most = 3;
static const char *const usual[] = {"<algorithm>", "<array>", "<atomic>", "<chrono>", "<cmath>", "<cstdint>", "<cstdio>", "<cstdlib>", "<cstring>", "<fstream>",
                                    "<functional>", "<iomanip>", "<iostream>", "<limits>", "<list>", "<map>", "<memory>", "<mutex>", "<numeric>", "<optional>", "<queue>", "<random>", "<set>",
                                    "<sstream>", "<stdexcept>", "<string>", "<string_view>", "<thread>", "<tuple>", "<type_traits>", "<unordered_map>", "<unordered_set>", "<utility>", "<vector>"};

// `path`: of the socket, in the process that has the headers and while it reads them
static vector<string> items; // what it has read, one #include argument each. In the server too
static string edges;         // and who includes whom, as in objdir/layer
static int64_t began = 0;    // when it began to read
static vector<string> linker; // how the driver of Clang links a program without other libraries
static bool parked = false;  // this process comes from one that had them
static sigjmp_buf layer;     // where that one waited
static vector<std::pair<string, Stamp>> texts;

static string folder() {
  const char *own = getenv("CWK_LIBRARY"), *at = getenv("CWK_CACHE"), *cache = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
  if (own && *own) return string(own) == "0" ? "" : own;
  if (at ? !*at : !cache && !home) return "";
  return (at ? string(at) : cache ? cache + string("/cwk") : home + string("/.cache/cwk")) + "/library";
}

// What has to be the same: the options, this program, and what else changes the meaning of an #include. "" if the
// options themselves read a header, or if this is for a language or a system that does without.
static string key() {
  if (g.c || g.windows || g.counts || g.duplicates || getenv("CWK_PROFILE")) return "";
  const Stamp self = stamp("/proc/self/exe");
  string all = std::to_string(self.time) + " " + std::to_string(self.size);
  if (g.live) all += " live";
  bool here = false; // it depends on the current folder
  for (size_t i = 0; i < g.flags.size(); ++i) {
    llvm::StringRef f = g.flags[i];
    for (const char *reads : {"-include", "-imacros", "-fmodule", "-Xclang", "-x", "--config", "@", "-ivfsoverlay"})
      if (f.starts_with(reads)) return "";
    for (const char *folders : {"-I", "-iquote", "-isystem"})
      if (f.consume_front(folders)) f = f.empty() && i + 1 < g.flags.size() ? llvm::StringRef(g.flags[i + 1]) : f, here |= !f.starts_with("/"), f = "-w";
    const bool plain = llvm::any_of(std::initializer_list<const char *>{"-std=", "-O", "-W", "-w", "-m", "-D", "-U", "-pthread", "-fno-", "-fPIC", "-fpic", "/"}, [&](auto *p) { return f.starts_with(p); });
    here |= !plain;
    all += "\n" + g.flags[i];
    if (const string file = llvm::StringRef(g.flags[i]).split('=').second.str(); !plain && !file.empty()) all += " " + std::to_string(stamp(file).time);
  }
  if (here)
    if (char *cwd = getcwd(nullptr, 0)) all += string("\nin ") + cwd, free(cwd);
  for (const char *name : {"CPATH", "C_INCLUDE_PATH", "CPLUS_INCLUDE_PATH", "SDKROOT", "SOURCE_DATE_EPOCH", "CCC_OVERRIDE_OPTIONS", "GCC_EXEC_PREFIX", "COMPILER_PATH", "LD_LIBRARY_PATH"})
    if (const char *v = getenv(name)) all += string("\n") + name + "=" + v;
  for (char **e = environ; *e; ++e)
    if (llvm::StringRef v = *e; v.starts_with("CWK_") && !v.starts_with("CWK_CACHE=") && !v.starts_with("CWK_LIBRARY=")) all += "\n" + v.str();
  struct stat st;
  for (const char *space : {"/", "/proc/self/ns/mnt", "/proc/self/ns/pid", "/proc/self/ns/net", "/proc/self/ns/user"}) // containers may share the folder
    if (!stat(space, &st)) all += "\n" + std::to_string(st.st_dev) + " " + std::to_string(st.st_ino);
  char name[20];
  snprintf(name, sizeof name, "%016zx", size_t(llvm::xxh3_64bits(all)));
  return name;
}

static bool address(const string &path, sockaddr_un &a) {
  a = {}, a.sun_family = AF_UNIX;
  return path.size() < sizeof a.sun_path && memcpy(a.sun_path, path.c_str(), path.size() + 1);
}

// -------------------------------------------------------------- the command

// Hands the command over. Returns its exit code, or `restart` if there is no such process.
static int ask(int argc, char **argv) {
  const string at = folder(), name = at.empty() ? "" : key();
  sockaddr_un a;
  if (name.empty() || !address(at + "/" + name + ".s", a)) return restart;
  const int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (connect(s, reinterpret_cast<sockaddr *>(&a), sizeof a)) return close(s), restart;
  utimensat(AT_FDCWD, a.sun_path, nullptr, 0); // the ones that nobody uses end first
  string text;
  auto add = [&](const void *data, size_t n) { text.append(static_cast<const char *>(data), n); };
  auto word = [&](const char *w) { add(w, strlen(w) + 1); };
  cpu_set_t processors;
  CPU_ZERO(&processors);
  sched_getaffinity(0, sizeof processors, &processors);
  const mode_t mask = umask(0);
  umask(mask);
  add(&processors, sizeof processors), add(&mask, sizeof mask);
  char *cwd = getcwd(nullptr, 0);
  word(cwd ? cwd : "/"), free(cwd);
  word(std::to_string(argc).c_str());
  for (int i = 0; i < argc; ++i) word(argv[i]);
  for (char **e = environ; *e; ++e) word(*e);
  uint64_t size = text.size();
  iovec io{&size, sizeof size};
  int fds[3] = {0, 1, 2};
  for (int fd : fds)
    if (fcntl(fd, F_GETFD) < 0) return close(s), restart;
  alignas(cmsghdr) char control[CMSG_SPACE(sizeof fds)]{};
  msghdr m{};
  m.msg_iov = &io, m.msg_iovlen = 1, m.msg_control = control, m.msg_controllen = sizeof control;
  cmsghdr *h = CMSG_FIRSTHDR(&m);
  h->cmsg_level = SOL_SOCKET, h->cmsg_type = SCM_RIGHTS, h->cmsg_len = CMSG_LEN(sizeof fds);
  memcpy(CMSG_DATA(h), fds, sizeof fds);
  char accepted = 0;
  int code = restart;
  if (sendmsg(s, &m, MSG_NOSIGNAL) != sizeof size || ::send(s, text.data(), size, MSG_NOSIGNAL) != ssize_t(size) || !receive(s, &accepted, 1)) return close(s), restart;
  if (!receive(s, &code, sizeof code)) fprintf(stderr, "cwk: the server ended early\n"), code = 1;
  char rest;
  if (g.once) while (::read(s, &rest, 1) > 0) {} // until all its processes have ended
  return close(s), code;
}

// -------------------------------------------------------------- the server

// With -once, nothing goes on when the caller ends. Its end of the socket closes then.
static void end_with_caller() {
  if (!parked) return;
  const pid_t all = getpid();
  if (fork()) return;
  prctl(PR_SET_PDEATHSIG, SIGKILL);
  char none;
  while (::read(g.client, &none, 1) > 0) {}
  kill(-all, SIGKILL);
  _exit(0);
}

// Whether an item is from the library, and not from a folder that the options name.
static bool has(const string &item) {
  static const vector<string> dirs = include_dirs();
  return item[0] == '<' && std::none_of(dirs.begin(), dirs.end(), [&](auto &d) { return !access((d + "/" + item.substr(1, item.size() - 2)).c_str(), F_OK); });
}

// After an answer: starts the process if there is none that has what this program includes.
static void offer() {
  static bool done = false;
  if (std::exchange(done, true) || g.once || !g.forced.empty() || !g.precompiled.empty() || !g.first_read.empty()) return;
  const string at = folder(), name = at.empty() ? "" : key();
  sockaddr_un a;
  if (name.empty() || !address(at + "/" + name + ".s.new", a)) return;
  std::set<string> mine;
  for (auto &f : g.files)
    for (auto &item : f.items)
      if (has(item) && !g.dropped.count(item)) mine.insert(item);
  // Those that the headers of the program include. Their names follow from the folders of the ones above.
  std::set<string> dirs;
  auto of_system = [](const string &path) { return path.starts_with("/usr/") || path.find("/lib/clang/") != string::npos; };
  for (auto &item : mine)
    if (auto it = g.item_path.find(item); it != g.item_path.end())
      if (llvm::StringRef dir = it->second; dir.consume_back(llvm::StringRef(item).drop_front().drop_back()) && of_system(dir.str())) dirs.insert(dir.str());
  for (auto &[from, tos] : g.graph)
    if (!of_system(from) && !g.layers.empty())
      for (auto &to : tos) {
        auto dir = std::find_if(dirs.rbegin(), dirs.rend(), [&](auto &d) { return to.starts_with(d); }); // the longest
        if (dir == dirs.rend()) continue;
        if (const string item = "<" + to.substr(dir->size()) + ">"; has(item) && !g.dropped.count(item)) mine.insert(item);
      }
  if (parked && std::all_of(mine.begin(), mine.end(), [](auto &i) { return std::find(items.begin(), items.end(), i) != items.end(); })) return;
  std::error_code e;
  std::filesystem::create_directories(at, e), chmod(at.c_str(), 0700);
  string text;
  for (auto &item : mine) text += item + "\n";
  const string list = at + "/" + name + "." + std::to_string(getpid());
  if (!write_file(list, text.data(), text.size())) return;
  vector<string> cmd = {"/proc/self/exe", "-library", list, "-backend", g.tpde ? "tpde" : "llvm", "--"};
  if (g.live) cmd.insert(cmd.begin() + 1, "-live");
  cmd.insert(cmd.end(), g.flags.begin(), g.flags.end());
  if (const pid_t p = fork(); p > 0) return void(waitpid(p, nullptr, 0));
  setsid();
  if (fork()) _exit(0);
  for (int fd = 3; fd < 1024; ++fd) close(fd);
  vector<char *> argv;
  for (auto &s : cmd) argv.push_back(s.data());
  argv.push_back(nullptr);
  execv(argv[0], argv.data());
  _exit(1);
}

// In a server that comes from the parked process: layer 1 is there already. What it has does not have to load.
static void adopt() {
  Paths have(items.begin(), items.end());
  Layer l;
  l.items = items, l.popular = l.ready = true, l.began = began;
  l.pid = fork();
  if (l.pid == 0) {
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    into_background("/layers.log", O_APPEND);
    siglongjmp(layer, 1);
  }
  l.pidfd = open_pidfd(l.pid);
  write_file(g.objdir + "/layer", edges.data(), edges.size());
  read_notes(l);
  g.layers.push_back(l);
  // Other options for the linker may mean something else to the driver.
  if (!g.list_only && std::all_of(g.libraries.begin(), g.libraries.end(), [](auto &l) { return l[0] != '-' || (l[1] == 'l' && l.size() > 2); }) && !linker.empty()) {
    g.linker = linker;
    std::replace(g.linker.begin(), g.linker.end(), string("cwk-program.new"), new_program());
    g.linker.insert(std::find(g.linker.begin(), g.linker.end(), "") + 1, g.libraries.begin(), g.libraries.end());
  }
  for (auto &group : g.groups) std::erase_if(group.items, [&](auto &i) { return have.count(i); });
  std::erase_if(g.groups, [](auto &group) { return group.items.empty(); });
}

// -------------------------------------------------------------- the parked process

// Whether all headers are as they were, and no folder of the options has got one of them.
static bool fresh() {
  return std::all_of(texts.begin(), texts.end(), [](auto &t) { return source_stamp(t.first) == t.second; });
}

[[noreturn]] static void begin_server(int s, char *data, size_t n) {
  setsid();
  signal(SIGCHLD, SIG_DFL);
  start_process();
  const char *at = data, *end = data + n;
  cpu_set_t processors;
  mode_t mask;
  memcpy(&processors, at, sizeof processors), at += sizeof processors;
  memcpy(&mask, at, sizeof mask), at += sizeof mask;
  sched_setaffinity(0, sizeof processors, &processors), umask(mask);
  auto word = [&] {
    const char *w = at;
    return at += strlen(at) + 1, w;
  };
  if (chdir(word())) _exit(1);
  int argc = atoi(word());
  vector<char *> argv;
  for (int i = 0; i < argc; ++i) argv.push_back(const_cast<char *>(word()));
  argv.push_back(nullptr);
  clearenv();
  while (at < end) putenv(const_cast<char *>(word()));
  // What the options and the server had belongs to another program. What the layer has stays.
  auto *ci = g.ci;
  auto *context = g.context;
  const FileID items_file = g.items_file;
  Paths headers = std::move(g.headers);
  auto names = std::move(g.names);
  new (&g) std::remove_reference_t<decltype(g)>();
  g.ci = ci, g.context = context, g.items_file = items_file, g.headers = std::move(headers), g.names = std::move(names);
  g.layer = 1, g.collapsed = true, g.client = s;
  parked = true, path.clear();
  _exit(command(argc, argv.data()));
}

// Waits for commands. Returns in layer 1 of their servers.
static void park() {
  const string made = path + ".new";
  for (auto &h : g.headers) {
    if (h.find("/cwk-main.c") != string::npos) continue;
    const Stamp s = source_stamp(h);
    if (s.time >= began) _exit(1); // it can have either text
    texts.push_back({h, s});
  }
  // Clang knows files by their inodes, so no other file may get that of the one with the layers.
  fcntl(::open((g.objdir + "/cwk-main.cc").c_str(), O_RDONLY | O_CLOEXEC), F_DUPFD_CLOEXEC, 100);
  for (llvm::StringRef rest = g.edges, line; !rest.empty();)
    if (std::tie(line, rest) = rest.split('\n'); !line.contains("/cwk-main.c")) edges += line.str() + "\n";
  g.edges.clear(), g.headers.erase(g.objdir + "/cwk-main.cc");
  sockaddr_un a;
  const int listener = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  unlink(made.c_str());
  if (!address(made, a) || bind(listener, reinterpret_cast<sockaddr *>(&a), sizeof a) || listen(listener, 64) || rename(made.c_str(), path.c_str())) _exit(1);
  struct stat own, now;
  stat(path.c_str(), &own);
  collapse_memory();
  if (chdir("/")) _exit(1);
  signal(SIGCHLD, SIG_IGN), signal(SIGPIPE, SIG_IGN);
  if (sigsetjmp(layer, 0)) return;
  for (int minutes = 0;;) {
    pollfd p{listener, POLLIN, 0};
    const int n = poll(&p, 1, 60 * 1000);
    const bool mine = !stat(path.c_str(), &now) && now.st_ino == own.st_ino && now.st_dev == own.st_dev; // else another one has taken over
    if (n == 0 && (++minutes == 60 || !mine || memory_is_short())) {
      if (mine) unlink(path.c_str());
      _exit(0);
    }
    if (n <= 0) continue;
    const int s = accept4(listener, nullptr, nullptr, SOCK_CLOEXEC);
    if (s < 0) continue;
    minutes = 0;
    ucred who{};
    socklen_t size = sizeof who;
    if (getsockopt(s, SOL_SOCKET, SO_PEERCRED, &who, &size) || who.uid != getuid()) {
      close(s);
      continue;
    }
    if (!fresh()) unlink(path.c_str()), _exit(0);
    if (fork()) {
      close(s);
      continue;
    }
    close(listener);
    // The command, with its three streams
    uint64_t length = 0;
    iovec io{&length, sizeof length};
    int fds[3];
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof fds)];
    msghdr m{};
    m.msg_iov = &io, m.msg_iovlen = 1, m.msg_control = control, m.msg_controllen = sizeof control;
    if (recvmsg(s, &m, 0) != sizeof length || length > (64 << 20)) _exit(1);
    cmsghdr *h = CMSG_FIRSTHDR(&m);
    if (!h || h->cmsg_type != SCM_RIGHTS || h->cmsg_len != CMSG_LEN(sizeof fds)) _exit(1);
    memcpy(fds, CMSG_DATA(h), sizeof fds);
    for (int k = 0; k < 3; ++k) fds[k] = fcntl(fds[k], F_DUPFD, 10);
    for (int k = 0; k < 3; ++k) dup2(fds[k], k), close(fds[k]);
    for (int fd = 3; fd < 10; ++fd)
      if (fd != s) close(fd);
    char *data = static_cast<char *>(malloc(length + 1));
    if (!receive(s, data, length) || !send(s, "A", 1)) _exit(1);
    data[length] = 0;
    begin_server(s, data, length);
  }
}

// cwk -library LIST: reads the headers in this list and in that of the last such process, and parks.
[[noreturn]] static void read_all(const string &list) {
  const string name = list.substr(0, list.rfind('.')), known = name + ".items";
  auto lines = [](const string &path, vector<string> &all) {
    const string text = read_file(path);
    for (llvm::StringRef rest = text, line; !rest.empty();)
      if (std::tie(line, rest) = rest.split('\n'); !line.empty() && std::find(all.begin(), all.end(), line) == all.end()) all.push_back(line.str());
  };
  vector<string> asked, all;
  lines(list, asked), unlink(list.c_str());
  const int lock = ::open((name + ".lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
  flock lonely{};
  lonely.l_type = F_WRLCK;
  if (lock < 0 || fcntl(lock, F_SETLK, &lonely)) _exit(0); // another one is at it
  path = name + ".s";
  lines(known, all);
  sockaddr_un a;
  const int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  const bool there = address(path, a) && !connect(s, reinterpret_cast<sockaddr *>(&a), sizeof a);
  close(s);
  const size_t had = all.size();
  for (auto &item : asked)
    if (std::find(all.begin(), all.end(), item) == all.end()) all.push_back(item);
  if (there && all.size() == had) _exit(0);
  const vector<string> own = all;
  const bool one_project = !include_dirs().empty(); // then its own list is enough, and each header more costs a little in every file
  for (const char *item : usual)
    if (!one_project && std::find(all.begin(), all.end(), item) == all.end() && has(item)) all.push_back(item);
  // At most so many processes: the ones that nobody has used for the longest time end.
  vector<std::pair<std::filesystem::file_time_type, string>> others;
  std::error_code e;
  for (auto &f : std::filesystem::directory_iterator(name.substr(0, name.rfind('/')), e))
    if (const string p = f.path().string(); p.ends_with(".s") && p != path) others.push_back({f.last_write_time(e), p});
  std::sort(others.begin(), others.end());
  for (size_t k = 0; k + most - 1 < others.size(); ++k) unlink(others[k].second.c_str());

  g.objdir = name + ".d", mkdir(g.objdir.c_str(), 0700);
  into_background("/layers.log", O_TRUNC);
  g.out = "cwk-program";
  if (!getenv("CWK_DRIVER")) ask_driver(), linker = std::exchange(g.linker, {});
  g.shared = static_cast<Shared *>(mmap(nullptr, sizeof(Shared) + max_units, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0));
  for (int fails = 0; !all.empty() && fails < 20; ++fails) {
    int ends[2];
    if (pipe2(ends, O_CLOEXEC)) _exit(1);
    items = all;
    string text;
    for (auto &i : all) text += "#include " + i + "\n";
    text += ";\n";
    write_file(g.objdir + "/items", text.data(), text.size());
    if (fork() == 0) {
      close(ends[0]);
      for (auto &p : g.pipes) p[1] = ends[1];
      began = clock_ns();
      run_clang();
    }
    close(ends[1]);
    char c = 0;
    int bad = -1;
    receive(ends[0], &c, 1);
    if (c == 'F') receive(ends[0], &bad, sizeof bad);
    close(ends[0]);
    if (c == 'R') {
      string text;
      for (auto &i : own)
        if (std::find(all.begin(), all.end(), i) != all.end()) text += i + "\n";
      write_file(known, text.data(), text.size());
      break;
    }
    if (bad >= 0 && bad < int(all.size())) all.erase(all.begin() + bad);
    else if (all.size() > own.size()) all = own;
    else break;
  }
  std::filesystem::remove_all(g.objdir, e);
  _exit(0);
}
} // namespace library
