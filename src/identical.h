// -identical: the program that plain Clang makes, byte for byte.
//
// Clang says which commands it would run for the whole program (-###). Those that compile a file run here, side by side,
// and only for files that changed. The command that links is that of Clang too. Only the names of the objects differ, as
// Clang makes up new ones for each build. If there is any other command among them, Clang does the whole build itself.
//
// Next to each object is a record of the files that it was made from. It is absent while the object is being written.
// With -identical-later, the fast build comes first, and then the objects are made with the time that nobody else needs.
//
// Clang takes a while to say its commands for many files. They are kept, and the next build asks only about one file. If
// that answer is the same, the others are too, as Clang treats all files in the same way.
#pragma once

namespace identical {
struct Step {
  vector<string> args;
  string object, record, source;
  uint64_t key = 0;
  bool own = false; // the compiler of cwk can do it, see waiting.h
  bool always = false; // it writes more than the object, or does not say all that it reads
  int64_t took = 0;
};
struct Plan {
  vector<Step> files;
  vector<string> link;
  std::map<string, string> copies; // what a file writes under a name of its own, by the name that Clang uses for all
};

static string folder() { return g.objdir + "/identical"; }

static bool fits(const Step &s);

static string hex(uint64_t n) {
  char text[20];
  snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(n));
  return text;
}

// The commands of Clang, or false if they are not just one for each file and one that links.
static bool commands(vector<string> cmd, unsigned files, bool links, Plan &plan, const string &log, bool again = false) {
  for (auto &a : cmd)
    if (a.find('\n') != string::npos) return false;
  cmd.insert(cmd.begin() + 1, "-###");
  if (!again && !wait_ok(run(cmd, log))) return false;
  const string text = read_file(log);
  vector<vector<string>> all;
  for (llvm::StringRef rest = text, line; !rest.empty();) {
    std::tie(line, rest) = rest.split('\n');
    if (line.starts_with(" \"")) all.push_back(arguments(line));
  }
  if (all.size() != files + links) return false;
  if (links) {
    if (all.back().size() < 2 || all.back()[1].starts_with("-cc1")) return false;
    plan.link = all.back(), all.pop_back();
  }
  for (auto &args : all) {
    Step s;
    auto out = std::find(args.begin(), args.end(), "-o");
    if (args.size() < 4 || args[1] != "-cc1" || args.end() - out < 2) return false;
    if (std::none_of(args.begin(), args.end(), [](auto &a) { return a == "-emit-obj" || a == "-emit-llvm-bc"; })) return false;
    const string made = out[1];
    for (size_t k = 0; k + 1 < args.size(); ++k) // the object can say what the command was, which is without the question
      if (args[k] == "-record-command-line" || args[k] == "-dwarf-debug-flags")
        if (size_t at = args[k + 1].find(" -###"); at != string::npos) args[k + 1].erase(at, 5);
    if (links && std::count(plan.link.begin(), plan.link.end(), made) != 1) return false;
    s.source = args.back();
    // What it reads: a list with the headers of the system too.
    bool listed = false, system = false;
    for (size_t k = 0; k < args.size(); ++k) {
      llvm::StringRef a = args[k];
      if (a == "-sys-header-deps") system = true;
      if (a == "-dependency-file") listed = true;
      for (llvm::StringRef more : {"-coverage-notes-file", "-coverage-data-file", "-split-dwarf-output", "-opt-record-file", "-ftime-trace", "-stack-usage-file", "-serialize-diagnostic-file", "-diagnostic-log-file", "-header-include-file", "-fmodules"})
        if (a.starts_with(more)) s.always = true;
    }
    if (listed && !system) s.always = true;
    s.args = args, s.own = !s.always && fits(s);
    const Stamp clang = stamp(args[0]), self = s.own ? stamp("/proc/self/exe") : Stamp{};
    const char *epoch = getenv("SOURCE_DATE_EPOCH");
    string whole = std::to_string(clang.time) + " " + std::to_string(clang.size) + " " + std::to_string(self.time) + " " + std::to_string(self.size) + " " + (epoch ? epoch : "");
    for (size_t k = 0; k < args.size(); ++k) // -dumpdir has the name of the program, for what else Clang writes
      whole += "\n" + (args[k] == made || (k && !s.always && args[k - 1] == "-dumpdir") ? "" : args[k]);
    s.key = std::max<uint64_t>(1, llvm::xxh3_64bits(whole));
    const string name = folder() + "/" + hex(s.key);
    s.object = name + ".o", s.record = name + ".made";
    for (auto &a : args)
      for (size_t at = 0; (at = a.find(made, at)) != string::npos; at += s.object.size()) a.replace(at, made.size(), s.object);
    if (listed) {
      auto file = std::find(args.begin(), args.end(), "-dependency-file") + 1;
      if (file == args.end()) return false;
      plan.copies[*file] = name + ".d", *file = name + ".d"; // each file writes the same one, and the last one stays
    } else args.insert(args.end() - 1, {"-sys-header-deps", "-dependency-file", name + ".d", "-MT", "x"});
    if (links) std::replace(plan.link.begin(), plan.link.end(), made, s.object);
    s.args = args;
    plan.files.push_back(s);
  }
  return true;
}

// The files of the first rule in a list of make.
static vector<string> listed_files(const string &list) {
  const string text = read_file(list);
  vector<string> files;
  string name;
  for (size_t at = std::min(text.size(), text.find(": ")) + 2; at <= text.size(); ++at) {
    const char c = at < text.size() ? text[at] : '\n', next = at + 1 < text.size() ? text[at + 1] : 0;
    const bool goes_on = c == '\\' && next == '\n';
    if ((c == '\\' && (next == ' ' || next == '#')) || (c == '$' && next == '$')) name += next, ++at;
    else if (c != ' ' && c != '\n' && !goes_on) name += c;
    else if (!name.empty()) files.push_back(std::exchange(name, ""));
    if (goes_on) ++at;
    else if (c == '\n') break;
  }
  return files;
}

// The names in a folder that an #include or a __has_include could find.
static uint64_t names_in(const string &dir, int64_t since, bool &fresh) {
  vector<string> names;
  std::error_code e;
  static const std::set<string> others = {".o", ".d", ".a", ".so", ".cc", ".cpp", ".cxx", ".c", ".gcno", ".gcda", ".dwo", ".tmp", ".swp", ".log", ".txt", ".md", ".json", ".py", ".sh"};
  const string out = std::filesystem::absolute(g.out, e).lexically_normal(), objects = std::filesystem::absolute(g.objdir, e).lexically_normal();
  for (auto &entry : std::filesystem::directory_iterator(dir, e)) {
    const string name = entry.path().filename(), path = std::filesystem::absolute(entry.path(), e).lexically_normal();
    if (name[0] == '.' || name[0] == '#' || name.back() == '~' || others.count(entry.path().extension()) || path == out || path == objects) continue;
    names.push_back(name);
    if (source_stamp(path).time >= since) fresh = true;
  }
  std::sort(names.begin(), names.end());
  string all;
  for (auto &n : names) all += n + "/";
  return std::max<uint64_t>(1, llvm::xxh3_64bits(all));
}

// The time as files get it. A file that changes after this has this time or a later one.
static int64_t file_time() {
  timespec t;
  clock_gettime(CLOCK_REALTIME_COARSE, &t);
  return t.tv_sec * 1000000000ll + t.tv_nsec;
}

struct Look { // each file and folder once in a build
  llvm::StringMap<Stamp> stamps;
  llvm::StringMap<uint64_t> names;
  const Stamp &at(llvm::StringRef path) {
    auto [it, first] = stamps.try_emplace(path);
    if (first) it->second = source_stamp(path.str());
    return it->second;
  }
  uint64_t in(llvm::StringRef dir) {
    auto [it, first] = names.try_emplace(dir);
    bool fresh = false;
    if (first) it->second = names_in(dir.str(), INT64_MAX, fresh);
    return it->second;
  }
};

// Whether all in a record is as it was. `took` is how long it took to make. The time and size of `except` do not matter.
static bool same(const string &record, Look &look, llvm::StringRef except = "", int64_t *took = nullptr) {
  const string text = read_file(record);
  llvm::StringRef rest = text, line;
  int64_t none;
  std::tie(line, rest) = rest.split('\n');
  if (!line.consume_front("made ") || line.getAsInteger(10, took ? *took : none)) return false;
  while (!rest.empty()) {
    std::tie(line, rest) = rest.split('\n');
    if (line == "end") return true;
    const bool folder = line.consume_front("folder ");
    int64_t time, size;
    if ((!folder && !line.consume_front("file ")) || line.consumeInteger(10, time) || !line.consume_front(" ") || line.consumeInteger(10, size) || !line.consume_front(" ")) return false;
    if (!except.empty() && line == except) continue;
    const Stamp &now = look.at(line);
    if (now.time == time && (folder || now.size == size)) continue;
    if (!folder || now.time < 0 || time < 0 || look.in(line) != uint64_t(size)) return false;
  }
  return false; // not complete
}
static bool is_current(Step &s, Look &look) { return same(s.record, look, "", &s.took) && !s.always && !access(s.object.c_str(), R_OK); }

// Folders where a new file could take the place of one that was read.
static std::set<string> folders(const Step &s, const vector<string> &files) {
  std::set<string> dirs, below;
  vector<string> roots;
  for (size_t k = 0; k < s.args.size(); ++k)
    for (llvm::StringRef option : {"-I", "-iquote", "-isystem", "-internal-isystem", "-internal-externc-isystem", "-idirafter", "-c-isystem", "-cxx-isystem", "-iwithprefix"})
      if (llvm::StringRef a = s.args[k]; a.consume_front(option) && (a.empty() || option == "-I")) roots.push_back(a.empty() && k + 1 < s.args.size() ? s.args[k + 1] : a.str());
  auto parent = [](const string &path) { size_t slash = path.rfind('/'); return slash == string::npos ? string(".") : path.substr(0, slash); };
  std::set<string> own;
  for (auto &f : files) own.insert(parent(f));
  for (auto &dir : own)
    for (auto &root : roots)
      if (dir.size() > root.size() + 1 && llvm::StringRef(dir).starts_with(root + "/"))
        for (string rest = dir.substr(root.size() + 1); below.insert(rest).second && rest.find('/') != string::npos;) rest = parent(rest);
  dirs.insert(roots.begin(), roots.end()), dirs.insert(own.begin(), own.end());
  for (auto &rest : below)
    for (auto &root : vector<string>(dirs.begin(), dirs.end()))
      if (string dir = root + "/" + rest; !access(dir.c_str(), X_OK)) dirs.insert(dir);
  return dirs;
}

// Only what did not change since the compiler started says what the object was made from.
// `except` can have changed.
static bool write_record(const string &record, const Step &s, vector<string> files, int64_t start, int64_t took, const string &except = "") {
  if (files.empty()) return false;
  static const std::set<string> names = {"-o", "-MT", "-MQ", "-main-file-name", "-dumpdir", "-dependency-file", "-record-command-line", "-dwarf-debug-flags"}; // nothing that it reads
  for (size_t k = 1; k < s.args.size(); ++k) { // a precompiled header, a profile
    if (names.count(s.args[k - 1])) continue;
    const string &a = s.args[k], value = a.starts_with('-') ? llvm::StringRef(a).split('=').second.str() : a;
    if (std::error_code e; !llvm::StringRef(value).starts_with(folder() + "/") && std::filesystem::is_regular_file(value, e)) files.push_back(value);
  }
  string text = "made " + std::to_string(took) + "\n";
  for (auto &f : files) {
    if (!except.empty() && f == except) continue;
    const Stamp now = source_stamp(f);
    if (now.time < 0 || now.time >= start) return false;
    text += "file " + std::to_string(now.time) + " " + std::to_string(now.size) + " " + f + "\n";
  }
  for (auto &dir : folders(s, files)) {
    const Stamp now = source_stamp(dir);
    bool fresh = false;
    const uint64_t names = now.time < 0 ? 0 : names_in(dir, now.time >= start ? start : INT64_MAX, fresh);
    if (fresh) return false;
    // Changed since the start, or perhaps right now: the names have to be compared next time.
    text += "folder " + std::to_string(now.time >= start ? 0 : now.time) + " " + std::to_string(int64_t(names)) + " " + dir + "\n";
  }
  text += "end\n";
  return write_file(record + ".new", text.data(), text.size()) && !rename((record + ".new").c_str(), record.c_str());
}
} // namespace identical

#include "waiting.h"

namespace identical {
static bool fits(const Step &s) { return waiting::fits(s); }

static volatile sig_atomic_t enough = 0; // no more files: a build in the foreground waits

static bool in_background = false;

static bool compile(Plan &plan, unsigned jobs, unsigned &compiled, unsigned &waited) {
  auto *asked = static_cast<std::atomic<unsigned> *>(mmap(nullptr, sizeof(std::atomic<unsigned>), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0));
  Look look;
  vector<Step *> left;
  for (auto &s : plan.files)
    if (!is_current(s, look)) left.push_back(&s);
  compiled = left.size();
  std::stable_sort(left.begin(), left.end(), [&](auto *a, auto *b) { return std::pair(a->took, look.at(a->source).size) > std::pair(b->took, look.at(b->source).size); });
  const bool colours = isatty(2), wait = left.size() <= 2; // an edit
  if (in_background && !wait) { // for good, and a copy that waits would inherit it
    sched_param none{};
    sched_setscheduler(0, SCHED_IDLE, &none);
  }
  if (std::any_of(left.begin(), left.end(), [](auto *s) { return s->own; }) && !wait) use_large_pages_for_code();
  if (wait && !left.empty()) {
    std::set<string> now;
    for (auto *s : left) now.insert(hex(s->key));
    waiting::keep_few(now);
  }
  std::map<pid_t, Step *> running;
  std::set<const Step *> failed;
  for (size_t next = 0; next < left.size() || !running.empty();) {
    if (enough) next = left.size();
    while (next < left.size() && running.size() < jobs) {
      Step &s = *left[next++];
      unlink(s.record.c_str());
      vector<string> cmd = s.args;
      if (colours) cmd.insert(cmd.begin() + 2, "-fcolor-diagnostics");
      fflush(nullptr);
      const pid_t p = fork();
      if (p < 0) return perror("cwk"), false;
      if (!p) {
        const int64_t start = file_time();
        const double began = now();
        const string name = folder() + "/" + hex(s.key), log = name + ".log";
        int code = s.own ? waiting::ask(s) : waiting::refused;
        if (code != waiting::refused && asked != MAP_FAILED) ++*asked;
        if (code == waiting::refused && s.own) {
          const pid_t p = fork();
          if (!p) {
            if (int out = open(log.c_str(), O_CREAT | O_TRUNC | O_WRONLY | O_APPEND, 0644); out >= 0) dup2(out, 1), dup2(out, 2), close(out);
            start_process();
            s.args = cmd;
            waiting::compile(s, wait);
          }
          code = !wait_ok(p);
        } else if (code == waiting::refused) code = !wait_ok(run(cmd, log));
        if (!code) write_record(s.record, s, listed_files(name + ".d"), start, int64_t((now() - began) * 1e6));
        _exit(code);
      }
      running[p] = &s;
    }
    int status = 0;
    const pid_t p = running.empty() ? 0 : waitpid(-1, &status, 0);
    if (p < 0 && errno != EINTR) return perror("cwk"), false;
    auto it = running.find(p);
    if (it == running.end()) continue;
    if (!WIFEXITED(status) || WEXITSTATUS(status)) failed.insert(it->second);
    running.erase(it);
  }
  waited = asked != MAP_FAILED ? unsigned(*asked) : 0;
  for (auto &s : plan.files) // in the order of the files, as Clang has them
    if (std::find(left.begin(), left.end(), &s) != left.end())
      fputs(read_file(folder() + "/" + hex(s.key) + ".log").c_str(), stderr);
  return failed.empty() && !enough;
}

static int file = -1; // the lock, open for as long as this process works here
static void let_go() { close(std::exchange(file, -1)); }
// One process at a time. Another build in the background ends: at once, or after the files that it has begun.
static void take_over(bool at_once) {
  if (file < 0) file = open((folder() + "/lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0644);
  struct flock lock{};
  lock.l_type = F_WRLCK, lock.l_whence = SEEK_SET;
  while (file >= 0 && fcntl(file, F_SETLK, &lock) && (errno == EACCES || errno == EAGAIN)) {
    struct flock other = lock;
    if (!fcntl(file, F_GETLK, &other) && other.l_type != F_UNLCK && other.l_pid > 0 && getpgid(other.l_pid) == other.l_pid && getsid(other.l_pid) == other.l_pid)
      kill(at_once ? -other.l_pid : other.l_pid, at_once ? SIGKILL : SIGTERM);
    usleep(at_once ? 200 : 2000);
  }
}

// Links, if anything that the linker read last time is not the same. The linker makes the list.
static bool link_program(const Plan &plan) {
  const string record = folder() + "/linked", list = record + ".d", log = record + ".log";
  Step s;
  string command;
  for (auto &a : plan.link) command += a + "\n";
  s.object = g.out, s.key = llvm::xxh3_64bits(command);
  const string mine = record + "." + hex(s.key);
  Look look;
  if (same(record, look) && !access(mine.c_str(), F_OK)) return true;
  unlink(record.c_str());
  std::error_code e;
  for (auto &entry : std::filesystem::directory_iterator(folder(), e))
    if (llvm::StringRef(entry.path().filename().string()).starts_with("linked.")) unlink(entry.path().c_str());
  vector<string> cmd = plan.link;
  cmd.push_back("--dependency-file=" + list);
  const int64_t start = file_time();
  if (!wait_ok(run(cmd, log, true))) return wait_ok(run(plan.link)); // for its own messages, or it has no such option
  fputs(read_file(log).c_str(), stderr);
  string text = "made 0\n";
  auto add = [&](const string &path, bool made) {
    const Stamp now = source_stamp(path);
    text += "file " + std::to_string(now.time) + " " + std::to_string(now.size) + " " + path + "\n";
    return now.time >= 0 && (made || now.time < start);
  };
  vector<string> files = listed_files(list);
  bool known = !files.empty() && add(g.out, true) && add(plan.link[0], false);
  for (auto &f : files) known = known && add(f, false);
  for (size_t k = 0; k < plan.link.size(); ++k) // where a library could appear
    if (llvm::StringRef a = plan.link[k]; a.consume_front("-L")) {
      const string dir = a.empty() && k + 1 < plan.link.size() ? plan.link[k + 1] : a.str();
      const Stamp now = source_stamp(dir);
      text += "file " + std::to_string(now.time) + " " + std::to_string(now.size) + " " + dir + "\n";
      known = known && now.time < start;
    }
  text += "end\n";
  if (known) write_file(mine, "", 0), write_file(record, text.data(), text.size());
  return true;
}

static int build(const vector<string> &cxx, const vector<string> &c, unsigned cxx_files, unsigned c_files, const string &clang, bool link, bool fresh, unsigned jobs) {
  const double began = now();
  std::error_code e;
  std::filesystem::create_directories(folder(), e);
  take_over(false);
  vector<string> first = {clang}, second = {clang, "--driver-mode=gcc", "-c"};
  if (!cxx_files) first.push_back("--driver-mode=gcc");
  auto &main = cxx_files ? cxx : c;
  first.insert(first.end(), main.begin(), main.end()), first.insert(first.end(), {"-o", g.out});
  second.insert(second.end(), c.begin(), c.end());
  Plan plan;
  const bool both = cxx_files && c_files;
  const string said = folder() + "/commands", kept = said + ".for";
  // About one file: its command and the one that links.
  auto one_file = [&](vector<string> cmd, bool links, const char *name) {
    unsigned n = 0;
    std::erase_if(cmd, [&](llvm::StringRef a) { return !a.starts_with("-") && (a.ends_with(".cc") || a.ends_with(".cpp") || a.ends_with(".cxx") || a.ends_with(".c")) && n++; });
    Plan one;
    if (!commands(cmd, 1, links, one, said + name)) return string();
    string text = hex(one.files[0].key);
    for (auto &a : one.link) text += "\n" + a;
    return text;
  };
  string all = std::filesystem::current_path(e).string();
  for (auto &a : first) all += "\n" + a;
  for (auto &a : second) all += "\n" + a;
  if (const string a = one_file(first, true, ".1"), b = both ? one_file(second, false, ".2") : ""; a.empty() || (both && b.empty())) all.clear();
  else all += "\n" + a + "\n" + b;
  all = hex(llvm::xxh3_64bits(all));
  const bool again = read_file(kept) == all;
  if (!again) unlink(kept.c_str());
  if (!commands(first, cxx_files ? cxx_files : c_files, true, plan, said, again) || (both && !commands(second, c_files, false, plan, said + ".c", again))) {
    if (both) return fprintf(stderr, "cwk: -identical takes C and C++ files together only with flags that make one object for each file\n"), 1;
    if (g.verbose) fprintf(stderr, "cwk: Clang does the whole build\n");
    return !link || wait_ok(run(first)) ? 0 : 1;
  }
  if (!again) write_file(kept, all.data(), all.size());
  if (both) { // after the objects of C++
    auto last = std::find(plan.link.begin(), plan.link.end(), plan.files[cxx_files - 1].object) + 1;
    vector<string> more;
    for (unsigned k = cxx_files; k < plan.files.size(); ++k) more.push_back(plan.files[k].object);
    plan.link.insert(last, more.begin(), more.end());
  }
  std::set<string> used;
  for (auto &s : plan.files) used.insert(hex(s.key));
  for (auto &entry : std::filesystem::directory_iterator(folder(), e)) {
    const string name = entry.path().filename();
    const bool of_file = name.size() > 16 && name[16] == '.';
    if (of_file && (!used.count(name.substr(0, 16)) || (fresh && (entry.path().extension() == ".made" || entry.is_socket(e))))) unlink(entry.path().c_str());
  }
  if (fresh) unlink((folder() + "/linked").c_str());
  const double known = now();
  unsigned compiled = 0, waited = 0;
  if (!compile(plan, jobs, compiled, waited)) return 1;
  for (auto &[name, from] : plan.copies) std::filesystem::copy_file(from, name, std::filesystem::copy_options::overwrite_existing, e);
  const double middle = now();
  if (link && !link_program(plan)) return 1;
  if (g.verbose) fprintf(stderr, "cwk: identical: %u of %zu files compiled, %u by a compiler that waited, in %.3f s, linked in %.3f s, %.3f s until Clang said how\n", compiled, plan.files.size(), waited, middle - known, now() - middle, known - began);
  return 0;
}

// The process that makes the objects after a fast build. The caller does not wait for it.
static void start_later(const auto &work) {
  fflush(nullptr);
  if (fork()) return;
  setsid();
  for (int fd = 3; fd < 1024; ++fd) close(fd);
  int in = open("/dev/null", O_RDWR), log = open((folder() + "/later").c_str(), O_CREAT | O_TRUNC | O_WRONLY, 0644);
  dup2(in, 0), dup2(in, 1), dup2(log < 0 ? in : log, 2);
  in_background = true;
  signal(SIGTERM, [](int) { enough = 1; });
  _exit(work());
}
} // namespace identical
