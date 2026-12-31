// Live update: puts edited functions into the running program (-live).
//
// Every function of such a program starts with an instruction that does nothing and has room for a jump. After an edit, the
// server compares the new objects with those that the process was made from. Functions with other code go into the process
// (see live-agent.h) and the old ones get a jump to them. New code refers to the functions and variables that the process
// has, so all data stays, and a function keeps its address.
//
// The server does the work of a linker here: it copies the functions with the constants, new variables and exception
// tables that they need, and fills in the addresses. It looks at everything before anything changes. If the process has data that the new code would
// read in another way, the process stays as it is and has to start again: another layout of a class, another type or size
// of a variable. Each process is compared with what it has, so taking such an edit back is enough to go on.
//
// Included by cwk.cpp.
#pragma once

#include "live-agent.h"

namespace update {
using namespace llvm::ELF;
using llvm::StringRef;

// What an objdir has for one file at some time. The files are second names, which stay when the next build replaces them.
struct Version {
  vector<string> objects; // one, or two if only functions changed (part.h)
  vector<string> notes;   // layouts of classes and types of variables, later ones count
  bool operator==(const Version &) const = default;
};
using Versions = std::map<string, Version>; // by file: its number, or the path of an object from elsewhere
struct Build {
  vector<string> order; // as the linker got them
  Versions files;
};

// Ends the work for a process. cwk has no exceptions, so what the functions on the way hold is lost: strings and lists, but
// no objects, as objects_read has these.
static sigjmp_buf stop;
static string failure;
[[noreturn]] static void fail(const string &why) {
  failure = why;
  siglongjmp(stop, 1);
}

// ---------------------------------------------------------------------------------------------
// An object file

struct Object {
  string file, data; // file: see Versions
  vector<Elf64_Shdr> sections;
  llvm::ArrayRef<Elf64_Sym> symbols;
  llvm::ArrayRef<uint32_t> extended;
  const char *names = nullptr;
  vector<vector<Elf64_Rela>> references; // by section, in order
  llvm::StringMap<unsigned> defined;     // by the name in the source. Those of a local symbol end with a zero and an L
  vector<vector<unsigned>> in_section;   // the functions and variables of each section, in order
  struct Frame {
    unsigned section;
    uint64_t begin, end, common, common_end;
  };
  std::map<std::pair<unsigned, uint64_t>, Frame> frames; // by section and offset of the function

  StringRef raw(const Elf64_Sym &y) const { return names + y.st_name; }
  // part.h gives functions names of their own to tell the two objects of a file apart.
  static StringRef clean(StringRef name) {
    if (StringRef rest = name; rest.consume_front("cwk.old.") || rest.consume_front("cwk.new.")) return rest.split('.').second;
    return name;
  }
  StringRef name(unsigned i) const { return clean(raw(symbols[i])); }
  unsigned section(unsigned i) const { return symbols[i].st_shndx == SHN_XINDEX ? extended[i] : symbols[i].st_shndx; }
  bool is_defined(unsigned i) const { return symbols[i].st_shndx != SHN_UNDEF && symbols[i].st_shndx != SHN_ABS && symbols[i].st_shndx != SHN_COMMON; }
  bool is_code(unsigned s) const { return sections[s].sh_flags & SHF_EXECINSTR; }
  StringRef section_name(unsigned s) const { return data.data() + sections[reinterpret_cast<const Elf64_Ehdr *>(data.data())->e_shstrndx].sh_offset + sections[s].sh_name; }
  bool is_writable(unsigned s) const { return sections[s].sh_flags & SHF_WRITE && !section_name(s).starts_with(".data.rel.ro"); }
  StringRef bytes(unsigned s, uint64_t begin, uint64_t size) const {
    if (sections[s].sh_type == SHT_NOBITS) return {};
    return StringRef(data).substr(sections[s].sh_offset + begin, size);
  }
  llvm::ArrayRef<Elf64_Rela> references_in(unsigned s, uint64_t begin, uint64_t end) const {
    auto &all = references[s];
    auto less = [](const Elf64_Rela &r, uint64_t at) { return r.r_offset < at; };
    auto from = std::lower_bound(all.begin(), all.end(), begin, less), to = std::lower_bound(from, all.end(), end, less);
    return {&*all.begin() + (from - all.begin()), size_t(to - from)};
  }

  bool open(const string &path) {
    data = read_file(path);
    if (data.size() < sizeof(Elf64_Ehdr) || !StringRef(data).starts_with(ElfMagic)) return false;
    auto *head = reinterpret_cast<const Elf64_Ehdr *>(data.data());
    if (head->e_machine != EM_X86_64) return false;
    auto *all = reinterpret_cast<const Elf64_Shdr *>(data.data() + head->e_shoff);
    sections.assign(all, all + (head->e_shnum ? head->e_shnum : all[0].sh_size));
    references.resize(sections.size()), in_section.resize(sections.size());
    unsigned table = 0;
    for (unsigned s = 0; s < sections.size(); ++s) {
      auto &h = sections[s];
      if (h.sh_type == SHT_SYMTAB) table = s, symbols = {reinterpret_cast<const Elf64_Sym *>(data.data() + h.sh_offset), h.sh_size / sizeof(Elf64_Sym)};
      if (h.sh_type == SHT_SYMTAB_SHNDX) extended = {reinterpret_cast<const uint32_t *>(data.data() + h.sh_offset), h.sh_size / 4};
      if (h.sh_type != SHT_RELA || h.sh_info >= sections.size()) continue;
      auto *r = reinterpret_cast<const Elf64_Rela *>(data.data() + h.sh_offset);
      auto &to = references[h.sh_info];
      to.assign(r, r + h.sh_size / sizeof *r);
      auto before = [](auto &a, auto &b) { return a.r_offset < b.r_offset; };
      if (!std::is_sorted(to.begin(), to.end(), before)) std::stable_sort(to.begin(), to.end(), before);
    }
    if (!table) return false;
    names = data.data() + sections[sections[table].sh_link].sh_offset;
    for (unsigned i = 1; i < symbols.size(); ++i) {
      if (!is_defined(i) || symbols[i].getType() == STT_SECTION || symbols[i].getType() == STT_FILE || !symbols[i].st_name) continue;
      const unsigned s = section(i);
      if (s >= sections.size()) return false;
      if (symbols[i].getType() == STT_FUNC || symbols[i].getType() == STT_OBJECT || symbols[i].getType() == STT_TLS) in_section[s].push_back(i);
      if (raw(symbols[i]).starts_with("cwk.old.")) continue; // the second name of a local symbol
      defined.try_emplace(key(i), i);
    }
    for (auto &list : in_section) std::stable_sort(list.begin(), list.end(), [&](unsigned a, unsigned b) { return symbols[a].st_value < symbols[b].st_value; });
    read_frames();
    return true;
  }
  string key(unsigned i) const { return local_key(name(i), symbols[i].getBinding() == STB_LOCAL); }
  static string local_key(StringRef name, bool local) { return local ? name.str() + string("\0L", 2) : name.str(); }

  // How much belongs to a function or a variable. TPDE puts the jump tables of a function behind it.
  uint64_t size(unsigned i) const {
    const unsigned s = section(i);
    if (symbols[i].getType() != STT_FUNC || !is_code(s)) return symbols[i].st_size;
    auto next = std::upper_bound(in_section[s].begin(), in_section[s].end(), symbols[i].st_value, [&](uint64_t at, unsigned k) { return at < symbols[k].st_value; });
    return (next == in_section[s].end() ? sections[s].sh_size : symbols[*next].st_value) - symbols[i].st_value;
  }

  // The function or variable at a place, or 0.
  unsigned at(unsigned s, uint64_t offset) const {
    for (unsigned i : in_section[s])
      if (symbols[i].st_value <= offset && (offset < symbols[i].st_value + symbols[i].st_size || offset == symbols[i].st_value)) return i;
    return 0;
  }

  void read_frames() {
    for (unsigned s = 0; s < sections.size(); ++s) {
      if (sections[s].sh_type == SHT_NOBITS || section_name(s) != ".eh_frame") continue;
      const char *text = data.data() + sections[s].sh_offset;
      auto word = [&](uint64_t at) { return llvm::support::endian::read32le(text + at); };
      for (uint64_t at = 0; at + 8 <= sections[s].sh_size;) {
        const uint64_t size = word(at), id = at + 4, end = id + size;
        if (!size) { // an end inside of the section
          at += 4;
          continue;
        }
        if (size == 0xffffffff || end > sections[s].sh_size) break;
        if (const uint32_t back = word(id)) {
          const uint64_t common = id - back;
          for (auto &r : references_in(s, id + 4, id + 5)) {
            const auto &y = symbols[r.getSymbol()];
            frames[{section(r.getSymbol()), y.st_value + r.r_addend}] = {s, at, end, common, common + 4 + word(common)};
          }
        }
        at = end;
      }
    }
  }
};

static bool is_table(StringRef name) { return name.starts_with("_ZTV") || name.starts_with("_ZTI") || name.starts_with("_ZTS") || name.starts_with("_ZTT") || name.starts_with("_ZTC"); }
// Whether a local name means the same thing in the next object of the file. Others are numbered by the compiler.
static bool is_stable(StringRef name) {
  if (name.contains("$_")) return false;
  if (name.starts_with("_Z")) return true;
  if (name.starts_with("__cxx_global_") || name.starts_with("_GLOBAL_") || name.starts_with("GCC_except_table") || name.starts_with("__const.") || name.starts_with("switch.table") || name.starts_with("DW.ref")) return false;
  return !name.empty() && llvm::all_of(name, [](char c) { return llvm::isAlnum(c) || c == '_'; }); // C
}
static bool is_starter(StringRef name) { return name.starts_with("__cxx_global_var_init") || name.starts_with("__cxx_global_array_dtor"); }

// The objects of one file.
struct Source {
  vector<Object *> objects;
  struct Place {
    Object *object = nullptr;
    unsigned symbol = 0;
    explicit operator bool() const { return object; }
    const Elf64_Sym &operator*() const { return object->symbols[symbol]; }
    unsigned section() const { return object->section(symbol); }
  };
  // The object with the new functions comes last and counts first. The old one keeps the function with a jump to it.
  Place find(StringRef name, bool local) const {
    const string key = Object::local_key(name, local);
    for (auto it = objects.rbegin(); it != objects.rend(); ++it)
      if (auto found = (*it)->defined.find(key); found != (*it)->defined.end()) return {*it, found->second};
    return {};
  }
  Place find_new(StringRef name) const { // a changed function has a global name of its own there, also if it is local
    for (auto it = objects.rbegin(); it != objects.rend(); ++it)
      if (auto found = (*it)->defined.find(name); found != (*it)->defined.end() && (*it)->raw((*it)->symbols[found->second]).starts_with("cwk.new.")) return {*it, found->second};
    return {};
  }
};

// ---------------------------------------------------------------------------------------------
// The builds, and the files that they were made of

static vector<std::pair<std::pair<uint64_t, uint64_t>, Build>> builds; // by the file of the program, the last ones
static std::map<string, std::pair<Stamp, string>> stored;              // the second name of each file of objdir
static string folder() { return g.objdir + "/live"; }

static string store(const string &path) {
  struct stat st;
  if (stat(path.c_str(), &st)) return "";
  const Stamp now = stamp(path);
  auto &[was, name] = stored[path];
  if (!name.empty() && was == now && same_file(path, name)) return name;
  const string to = folder() + "/" + std::to_string(st.st_ino) + "." + std::to_string(now.time) + "." + std::to_string(st.st_size);
  if (access(to.c_str(), F_OK) && !put(path, to)) return "";
  was = now;
  return name = to;
}

static string agent_object() { return folder() + "/agent.o"; }
static string program_key() {
  llvm::SmallString<256> path;
  if (llvm::sys::fs::real_path(g.objdir, path)) path = g.objdir;
  return llvm::utohexstr(llvm::xxh3_64bits(path), /*LowerCase=*/true);
}
// The runtime for the program. It takes about 50 ms, once.
static bool make_agent() {
  mkdir(folder().c_str(), 0755);
  if (!access(agent_object().c_str(), F_OK)) return true;
  const string source = folder() + "/agent.c", made = agent_object() + ".new";
  if (!write_file(source, agent, sizeof agent - 1)) return false;
  vector<string> cmd = {own_clang(), "--driver-mode=gcc", "-c", "-O2", "-fPIC", "-w", "-DCWK_LIVE=\"" + program_key() + "\"", "-o", made};
  for (auto &f : target_flags()) cmd.push_back(f);
  cmd.push_back(source);
  return wait_ok(run(cmd)) && !rename(made.c_str(), agent_object().c_str());
}

static Build now_built() {
  Build b;
  auto add = [&](const string &file, vector<string> objects, vector<string> notes) {
    Version v;
    for (auto &o : objects) v.objects.push_back(store(o));
    for (auto &n : notes)
      if (string s = store(n); !s.empty()) v.notes.push_back(s);
    b.order.push_back(file), b.files[file] = v;
  };
  for (unsigned i = 0; i < g.files.size(); ++i)
    if (g.files[i].part == File::Made) add(std::to_string(i), {object(i, ".old.o"), object(i, ".part.o")}, {object(i, ".layout"), object(i, ".part.layout")});
    else add(std::to_string(i), {object(i)}, {object(i, ".layout")});
  if (!g.c_part.empty()) {
    std::ifstream list(c_objects());
    for (string l; std::getline(list, l);) add(l, {l}, {std::filesystem::path(l).replace_extension(".layout").string()});
  }
  return b;
}

// ---------------------------------------------------------------------------------------------
// A process

struct Known {
  uint64_t at = 0, size = 0;
  unsigned type = STT_NOTYPE;
};
struct Process {
  pid_t pid = 0;
  std::pair<uint64_t, uint64_t> program;
  Build made; // the program was made of these
  Versions has; // and has the code of these now
  llvm::StringMap<Known> symbols;                 // those that other files can use, also the ones that came with an update
  // What the linker made local: it does so with all that the program does not export. In the order of the files
  llvm::StringMap<vector<Known>> locals;
  struct Owner {
    string file;
    bool local;
  };
  llvm::StringMap<vector<Owner>> owners;          // and where these come from, for names that more than one file can have
  bool owners_known = false;
  std::map<string, llvm::StringMap<Known>> added; // local ones that came with an update, by file
  uint64_t bias = 0, begin = 0, end = 0, next = 0, limit = 0;
  uint64_t thread_size = 0; // of the variables that each thread has
  bool ready = false;
};
static std::map<pid_t, Process> processes;

struct Link { // to the thread in the process
  int s = -1;
  ~Link() { if (s >= 0) close(s); }
  bool open(pid_t pid) {
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    const int n = snprintf(a.sun_path + 1, sizeof a.sun_path - 1, "clangwerk-live-%s-%d", program_key().c_str(), pid);
    s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    timeval patience{3, 0}; // a stopped process does not answer
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof patience), setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &patience, sizeof patience);
    if (connect(s, reinterpret_cast<sockaddr *>(&a), offsetof(sockaddr_un, sun_path) + 1 + n)) return false;
    ucred who{};
    socklen_t size = sizeof who;
    return !getsockopt(s, SOL_SOCKET, SO_PEERCRED, &who, &size) && who.uid == getuid();
  }
  void ask(uint32_t what, const string &text, void *answer, size_t n) {
    struct { uint32_t what, zero; uint64_t size; } head{what, 0, text.size()};
    string all(reinterpret_cast<char *>(&head), sizeof head);
    all += text;
    for (size_t at = 0; at < all.size();) {
      const ssize_t k = send(s, all.data() + at, all.size() - at, MSG_NOSIGNAL);
      if (k <= 0) fail("it does not answer");
      at += k;
    }
    for (size_t at = 0; at < n;) {
      const ssize_t k = recv(s, static_cast<char *>(answer) + at, n - at, 0);
      if (k <= 0) fail("it does not answer");
      at += k;
    }
  }
};

static std::pair<uint64_t, uint64_t> identity(const string &path) {
  struct stat st;
  return stat(path.c_str(), &st) ? std::pair<uint64_t, uint64_t>() : std::pair<uint64_t, uint64_t>(st.st_dev, st.st_ino);
}
static std::pair<uint64_t, uint64_t> program_of(pid_t pid) { return identity("/proc/" + std::to_string(pid) + "/exe"); }

// The processes with the runtime. The list of the kernel can miss one while others come and go, so those that are known stay.
static vector<pid_t> running() {
  std::erase_if(processes, [](auto &p) { return p.second.program != program_of(p.first); });
  vector<pid_t> all;
  for (auto &p : processes) all.push_back(p.first);
  const string text = read_file("/proc/net/unix"), mark = "@clangwerk-live-" + program_key() + "-";
  for (size_t at = 0; (at = text.find(mark, at)) != string::npos;) {
    at += mark.size();
    if (const pid_t p = atoi(text.c_str() + at); p > 0 && std::find(all.begin(), all.end(), p) == all.end()) all.push_back(p);
  }
  return all;
}

// Only this server knows what a running program was made of, so it stays as long as that one runs.
static bool is_used() { return !running().empty(); }

// Reads the names in the program, from the file that the process runs.
static void get_to_know(Process &p, Link &link) {
  const string path = "/proc/" + std::to_string(p.pid) + "/exe";
  const auto id = p.program = program_of(p.pid);
  auto it = std::find_if(builds.rbegin(), builds.rend(), [&](auto &b) { return b.first == id; });
  if (it == builds.rend()) fail("it comes from an older build");
  p.made = it->second, p.has = p.made.files;
  struct { uint64_t bias, begin, end, region, size; } answer;
  link.ask(1, "", &answer, sizeof answer);
  if (!answer.size) fail("there is no room for code near the program");
  p.bias = answer.bias, p.begin = answer.begin, p.end = answer.end, p.next = answer.region, p.limit = answer.region + answer.size;
  const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  struct stat st;
  if (fd < 0 || fstat(fd, &st)) fail("its program is not readable");
  auto *data = static_cast<const char *>(mmap(nullptr, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0));
  close(fd);
  if (data == MAP_FAILED) fail("its program is not readable");
  auto *head = reinterpret_cast<const Elf64_Ehdr *>(data);
  auto *parts = reinterpret_cast<const Elf64_Phdr *>(data + head->e_phoff);
  for (unsigned k = 0; k < head->e_phnum; ++k)
    if (parts[k].p_type == PT_TLS) p.thread_size = llvm::alignTo(parts[k].p_memsz, std::max<uint64_t>(parts[k].p_align, 1));
  auto *sections = reinterpret_cast<const Elf64_Shdr *>(data + head->e_shoff);
  for (unsigned s = 0; s < head->e_shnum; ++s) {
    if (sections[s].sh_type != SHT_SYMTAB) continue;
    auto *y = reinterpret_cast<const Elf64_Sym *>(data + sections[s].sh_offset);
    const char *names = data + sections[sections[s].sh_link].sh_offset;
    for (uint64_t k = 1; k < sections[s].sh_size / sizeof *y; ++k) {
      const unsigned type = y[k].getType();
      if (y[k].st_shndx == SHN_UNDEF || !y[k].st_name || type == STT_FILE || type == STT_SECTION) continue;
      const StringRef name = names + y[k].st_name;
      if (name.starts_with("cwk.")) continue;
      const Known known{y[k].st_value + (type == STT_TLS || y[k].st_shndx == SHN_ABS ? 0 : p.bias), y[k].st_size, type};
      if (y[k].getBinding() == STB_LOCAL) p.locals[name].push_back(known);
      else p.symbols[name] = known;
    }
  }
  munmap(const_cast<char *>(data), st.st_size);
  if (p.symbols.empty() && p.locals.empty()) fail("its program has no symbols (-s)");
  p.ready = true;
}

static std::map<string, std::unique_ptr<Object>> objects_read;
static Object *read(const string &file, const string &path) {
  auto &o = objects_read[path];
  if (!o) {
    o = std::make_unique<Object>();
    o->file = file;
    if (!o->open(path)) o.reset(), fail("an object is not readable");
  }
  return o.get();
}
static Source source(const string &file, const Version &v) {
  Source s;
  for (auto &path : v.objects) s.objects.push_back(read(file, path));
  return s;
}

// Reads which files have each name that is not unique by itself.
static void find_owners(Process &p) {
  if (std::exchange(p.owners_known, true)) return;
  auto add = [&](const string &file, const Object &o) {
    for (unsigned i = 1; i < o.symbols.size(); ++i) {
      const auto &y = o.symbols[i];
      const bool local = y.getBinding() == STB_LOCAL;
      if (!o.is_defined(i) || !y.st_name || y.getType() == STT_SECTION || y.getType() == STT_FILE) continue;
      const StringRef name = o.raw(y);
      if ((!local && name.starts_with("_Z")) || !p.locals.count(name)) continue;
      auto &all = p.owners[name];
      if (local || std::none_of(all.begin(), all.end(), [](auto &x) { return !x.local; })) all.push_back({file, local});
    }
  };
  add("", *read("", agent_object())); // the first one for the linker
  for (auto &f : p.made.order)
    for (auto *o : source(f, p.made.files[f]).objects) add(f, *o);
}

// A function or variable of the process, by its name in a file.
static const Known *find_known(Process &p, const string &file, StringRef name, bool local) {
  if (local) {
    if (auto it = p.added.find(file); it != p.added.end())
      if (auto known = it->second.find(name); known != it->second.end()) return &known->second;
    auto version = p.made.files.find(file);
    if (version == p.made.files.end() || !source(file, version->second).find(name, true)) return nullptr;
  } else if (auto it = p.symbols.find(name); it != p.symbols.end()) {
    return &it->second;
  }
  auto it = p.locals.find(name);
  if (it == p.locals.end()) return nullptr;
  auto &all = it->second;
  if (all.size() == 1 && name.starts_with("_Z")) return &all[0];
  find_owners(p);
  auto &owners = p.owners[name];
  if (owners.empty() && all.size() == 1 && !local) return &all[0]; // from a library
  if (owners.size() > all.size()) fail("several files have " + llvm::demangle(name.str()));
  for (size_t k = owners.size(); k-- > 0;) // the last one: a changed function has its static variables in the second object
    if (owners[k].local == local && (!local || owners[k].file == file)) return &all[k];
  return nullptr;
}

// ---------------------------------------------------------------------------------------------
// What changed

// The content of a part of an object, with names in place of addresses.
struct Reader {
  std::map<std::tuple<const Object *, unsigned, uint64_t>, uint64_t> done;

  uint64_t content(const Object &o, unsigned s, uint64_t begin, uint64_t size, int depth = 0) {
    auto [it, fresh] = done.try_emplace({&o, s, begin}, 0);
    if (!fresh) return it->second;
    string all = o.bytes(s, begin, size).str();
    if (o.sections[s].sh_type == SHT_NOBITS) all = "empty";
    all += " " + std::to_string(size);
    for (auto &r : o.references_in(s, begin, begin + size)) all += "\n" + std::to_string(r.r_offset - begin) + " " + std::to_string(r.getType()) + " " + target(o, r, depth);
    return done[{&o, s, begin}] = llvm::xxh3_64bits(all);
  }
  uint64_t content(const Source::Place &p) { return content(*p.object, p.section(), (*p).st_value, p.object->size(p.symbol)); }

  string target(const Object &o, const Elf64_Rela &r, int depth) {
    const unsigned i = r.getSymbol();
    const string more = " " + std::to_string(r.r_addend);
    if (!i) return more;
    if (!o.is_defined(i)) return o.name(i).str() + more;
    const unsigned s = o.section(i);
    const bool section = o.symbols[i].getType() == STT_SECTION, local = o.symbols[i].getBinding() == STB_LOCAL;
    const StringRef name = section ? "" : o.name(i);
    if (!section && (!local || is_stable(name))) {
      if (o.is_code(s) || o.is_writable(s) || is_table(name) || depth > 4) return name.str() + more;
      return name.str() + more + " " + std::to_string(content(o, s, o.symbols[i].st_value, o.size(i), depth + 1)); // a constant
    }
    if (o.is_code(s)) return "code" + (section || name.starts_with(".L") || depth > 4 ? more : more + " " + std::to_string(content(o, s, o.symbols[i].st_value, o.size(i), depth + 1)));
    if (depth > 4) return "data" + more;
    if (section || !o.symbols[i].st_size) return "data" + more + " " + std::to_string(content(o, s, 0, o.sections[s].sh_size, depth + 1));
    return "data" + more + " " + std::to_string(content(o, s, o.symbols[i].st_value, o.size(i), depth + 1));
  }
};

// Each line has a mark, a hash and a name, see write_layout.
static std::map<string, string> read_notes(const Version &v) {
  std::map<string, string> all;
  for (auto &path : v.notes) {
    const string text = read_file(path);
    for (StringRef rest = text, line; !rest.empty();) {
      std::tie(line, rest) = rest.split('\n');
      auto [hash, name] = line.split(' ');
      if (!name.empty()) all[name.str()] = hash.str();
    }
  }
  return all;
}
static void compare_layouts(const Version &was, const Version &is, const Versions &all) {
  if (was.notes == is.notes) return;
  const auto before = read_notes(was), after = read_notes(is);
  for (auto &[name, hash] : after)
    if (auto it = before.find(name); it != before.end() && it->second != hash) {
      auto [kind, what] = StringRef(name).split(' ');
      // A program can have two classes with one name. Shared headers can show a file the one that it does not use.
      if (kind != "variable" && llvm::any_of(all, [&](auto &f) { auto notes = read_notes(f.second); auto other = notes.find(name); return other != notes.end() && other->second == hash; })) continue;
      if (kind == "class") fail(what.str() + " has another layout");
      if (kind == "value") fail(what.str() + " has another value");
      fail(llvm::demangle(what.str()) + " has another type");
    }
}

// ---------------------------------------------------------------------------------------------
// New code for a process

struct Linker {
  Process &p;
  Link &link;
  const Build &build;
  std::map<string, Source> sources; // those that changed, by file
  Reader reader;

  enum Kind : unsigned char { Code, Constants, Data };
  struct Piece {
    const Object *object;
    unsigned section;
    uint64_t begin, size, at; // at: in the text of its kind
    Kind kind;
  };
  struct Target {
    enum : unsigned char { Address, InPiece, Outside, Thread } kind = Address;
    uint64_t value = 0; // an address, or an offset in the piece
    int piece = -1;
    string name; // a function or variable of a shared library
    auto operator<=>(const Target &) const = default;
  };
  struct Reference {
    Kind kind;
    uint64_t at;
    unsigned type;
    int64_t addend;
    Target target;
  };
  string text[3];
  vector<Piece> pieces;
  std::map<std::tuple<const Object *, unsigned, uint64_t>, int> placed;
  vector<Reference> references;
  vector<int> todo; // pieces whose references are still to be read
  std::map<string, uint64_t> outside; // addresses in shared libraries
  std::set<string> wanted;
  std::map<uint64_t, int> jumps;      // from a function of the process to a piece
  vector<int> starts;                 // functions that set new variables
  struct New {
    string file, name;
    int piece;
    uint64_t offset;
    Known known;
    bool local;
  };
  vector<New> fresh;
  std::map<string, size_t> fresh_names; // by file for local ones
  std::set<string> new_variables;       // of each file, for their starters
  std::set<string> same_lambdas;        // files with as many lambdas as before, so that their numbers mean the same
  vector<string> kept;                  // variables that keep their value though the source has another one
  unsigned changed = 0;
  uint64_t base[3]{};

  static string own(const string &file, StringRef name, bool local) { return local ? file + "\n" + name.str() : name.str(); }

  int place(const Object &o, unsigned s, uint64_t begin, uint64_t size) {
    auto [it, fresh] = placed.try_emplace({&o, s, begin}, int(pieces.size()));
    if (!fresh) return it->second;
    if (!(o.sections[s].sh_flags & SHF_ALLOC)) fail("code refers to a section that is not in memory");
    if (o.sections[s].sh_flags & SHF_TLS) fail("a new variable of each thread");
    const Kind kind = o.is_code(s) ? Code : o.is_writable(s) ? Data : Constants;
    string &t = text[kind];
    const uint64_t align = std::max<uint64_t>({o.sections[s].sh_addralign, kind == Code ? 16u : 8u});
    t.resize(llvm::alignTo(t.size(), align) + begin % align); // a part of a section keeps its alignment
    pieces.push_back({&o, s, begin, size, t.size(), kind});
    if (const StringRef b = o.bytes(s, begin, size); !b.empty()) t += b;
    else t.resize(t.size() + size);
    todo.push_back(pieces.size() - 1);
    return pieces.size() - 1;
  }
  int place(const Source::Place &y) { return place(*y.object, y.section(), (*y).st_value, y.object->size(y.symbol)); }
  int place_section(const Object &o, unsigned s) { return place(o, s, 0, o.sections[s].sh_size); }

  const Known *known(const string &file, StringRef name, bool local) { return find_known(p, file, name, local); }
  static Target to(const Known &k) { return {k.type == STT_TLS ? Target::Thread : Target::Address, k.at}; }

  // Something new that has a name gets into the process once.
  Target add(const string &file, StringRef name, bool local, const Source::Place &y) {
    const string id = own(file, name, local);
    if (auto it = fresh_names.find(id); it != fresh_names.end()) return {Target::InPiece, fresh[it->second].offset, fresh[it->second].piece};
    const unsigned s = y.section();
    const int piece = place(y);
    fresh_names[id] = fresh.size();
    fresh.push_back({file, name.str(), piece, 0, {0, (*y).st_size, (*y).getType()}, local});
    if (y.object->is_writable(s) && !is_table(name)) new_variables.insert(y.object->file + "\n" + name.str());
    return {Target::InPiece, 0, piece};
  }

  // A function or variable by its name, for code of `file`. `here` is its definition in that code's object, if there is one.
  Target named(const string &file, StringRef name, bool local, bool weak, Source::Place here) {
    const Known *k = known(file, name, local);
    if (here && !k && !local && known(file, name, true)) k = known(file, name, true), local = true; // part.h made it visible
    if (k) {
      if (!here || (*here).getType() == STT_FUNC || is_table(name)) return to(*k);
      if (auto it = fresh_names.find(own(file, name, local)); it != fresh_names.end()) return {Target::InPiece, 0, fresh[it->second].piece}; // a constant with another value
      if (k->type == STT_TLS || here.object->is_writable(here.section()))
        if (k->size != (*here).st_size) fail(llvm::demangle(name.str()) + " has another size");
      return to(*k);
    }
    if (here) return add(file, name, local, here);
    for (auto &[f, s] : sources) // another file has it now
      if (auto y = s.find(name, false)) return add(f, name, false, y);
    for (auto &f : build.order)
      if (!sources.count(f)) {
        const Source s = source(f, build.files.at(f));
        if (auto y = s.find(name, false)) return add(f, name, false, y);
      }
    if (wanted.insert(name.str()).second) {
      uint64_t at = 0;
      link.ask(2, name.str() + string(1, 0), &at, sizeof at);
      outside[name.str()] = at;
    }
    if (outside[name.str()]) return {Target::Outside, 0, -1, name.str()};
    if (weak) return {};
    fail(llvm::demangle(name.str()) + " is not in the program");
  }

  Target resolve(const Object &o, const Elf64_Rela &r, int64_t &addend) {
    const unsigned i = r.getSymbol();
    if (!i) return {};
    const auto &y = o.symbols[i];
    const StringRef raw = o.raw(y);
    if (!o.is_defined(i)) {
      if (y.st_shndx == SHN_COMMON) fail("a common variable");
      return named(o.file, o.name(i), raw.starts_with("cwk.old.") && known(o.file, o.name(i), true), y.getBinding() == STB_WEAK, find_in_file(o, i));
    }
    const unsigned s = o.section(i);
    const bool section = y.getType() == STT_SECTION, local = y.getBinding() == STB_LOCAL;
    if (!section && raw.starts_with("cwk.new.")) return named(o.file, o.name(i), known(o.file, o.name(i), true), false, {const_cast<Object *>(&o), i});
    if (!section && (!local || is_stable(raw) || (raw.contains("$_") && same_lambdas.count(o.file) && y.getType() == STT_FUNC))) return named(o.file, o.name(i), local, false, {const_cast<Object *>(&o), i});
    if (!section && !raw.starts_with(".L") && o.is_code(s) && y.getType() == STT_FUNC) return {Target::InPiece, 0, place(o, s, y.st_value, o.size(i))}; // a lambda
    if (o.is_code(s)) { // a place in a function, such as a target of a jump table
      const uint64_t offset = y.st_value + (section ? addend : 0);
      const unsigned f = o.at(s, offset);
      if (!f) fail("code without a name");
      if (section) addend = 0;
      return {Target::InPiece, offset - o.symbols[f].st_value, place(o, s, o.symbols[f].st_value, o.size(f))};
    }
    if (!section && y.st_size) return {Target::InPiece, 0, place(o, s, y.st_value, y.st_size)};
    if (o.is_writable(s) && !o.in_section[s].empty()) fail("a reference to a variable without its name");
    return {Target::InPiece, y.st_value, place_section(o, s)};
  }
  // The definition of a name that another object of the same file has.
  Source::Place find_in_file(const Object &o, unsigned i) {
    auto it = sources.find(o.file);
    if (it == sources.end()) return {};
    const StringRef name = o.name(i);
    if (auto y = it->second.find(name, o.raw(o.symbols[i]).starts_with("cwk.old."))) return y;
    return {};
  }

  void follow() {
    while (!todo.empty()) {
      const Piece q = pieces[todo.back()];
      todo.pop_back();
      uint64_t skip = 0;
      for (auto &r : q.object->references_in(q.section, q.begin, q.begin + q.size)) {
        if (r.getType() == R_X86_64_NONE) continue;
        int64_t addend = r.r_addend;
        if (r.r_offset < skip) continue;
        const Target t = resolve(*q.object, r, addend);
        if (r.getType() == R_X86_64_TLSGD && t.kind == Target::Thread) { // the linker of a program does the same with this call
          const uint64_t at = q.at + r.r_offset - q.begin - 4;
          memcpy(text[q.kind].data() + at, "\x64\x48\x8b\x04\x25\0\0\0\0\x48\x8d\x80\0\0\0\0", 16); // mov %fs:0, %rax; lea at(%rax), %rax
          references.push_back({q.kind, at + 12, R_X86_64_TPOFF32, 0, t});
          skip = r.r_offset + 12;
          continue;
        }
        references.push_back({q.kind, q.at + r.r_offset - q.begin, r.getType(), addend, t});
      }
    }
  }

  // The tables that say how to leave a function when an exception passes. They follow the pieces that they are about.
  uint64_t frames_at = 0;
  bool frames() {
    std::map<std::pair<const Object *, uint64_t>, uint64_t> common;
    string &t = text[Constants];
    t.resize(llvm::alignTo(t.size(), 8));
    frames_at = t.size();
    bool any = false;
    auto copy = [&](const Object &o, unsigned s, uint64_t begin, uint64_t end, int function) {
      const uint64_t at = t.size();
      t += o.bytes(s, begin, end - begin);
      for (auto &r : o.references_in(s, begin, end)) {
        int64_t addend = r.r_addend;
        const bool first = function >= 0 && r.r_offset == begin + 8;
        const Target target = first ? Target{Target::InPiece, 0, function} : resolve(o, r, addend);
        references.push_back({Constants, at + r.r_offset - begin, r.getType(), first ? 0 : addend, target});
      }
      return at;
    };
    // Tables of exceptions are pieces too, and must not come between these. So they are placed first.
    const size_t count = pieces.size();
    for (size_t k = 0; k < count; ++k) {
      const Piece q = pieces[k];
      auto it = q.kind == Code ? q.object->frames.find({q.section, q.begin}) : q.object->frames.end();
      if (it == q.object->frames.end()) continue;
      for (auto [begin, end] : {std::pair(it->second.begin + 12, it->second.end), std::pair(it->second.common, it->second.common_end)})
        for (auto &r : q.object->references_in(it->second.section, begin, end)) {
          int64_t addend = r.r_addend;
          resolve(*q.object, r, addend);
        }
    }
    follow();
    if (pieces.size() != count) return frames(); // these can have functions
    t.resize(llvm::alignTo(t.size(), 8));
    frames_at = t.size();
    for (size_t k = 0; k < count; ++k) {
      const Piece q = pieces[k];
      auto it = q.kind == Code ? q.object->frames.find({q.section, q.begin}) : q.object->frames.end();
      if (it == q.object->frames.end()) continue;
      const auto &f = it->second;
      auto [c, fresh] = common.try_emplace({q.object, f.common}, 0);
      if (fresh) c->second = copy(*q.object, f.section, f.common, f.common_end, -1);
      const uint64_t at = copy(*q.object, f.section, f.begin, f.end, k);
      llvm::support::endian::write32le(t.data() + at + 4, at + 4 - c->second);
      any = true;
    }
    t.append(4, 0);
    return any;
  }

  void check_entry(const Source::Place &y) {
    const StringRef b = y.object->bytes(y.section(), (*y).st_value, 5);
    if ((*y).st_value % 16 || !(b.starts_with("\x0f\x1f\x44") || b.starts_with("\xe9"))) fail(llvm::demangle(y.object->name(y.symbol).str()) + " has no room for a jump");
  }

  // The function that a lambda is in, for one with a global name.
  static string function_of(StringRef lambda) {
    size_t at = lambda.find("EUl");
    if (at == lambda.npos) at = lambda.find("ENKUl");
    return at == lambda.npos ? "" : lambda.substr(0, at).str();
  }
  // How many lambdas and local classes each function has. If that changed, their numbers mean others now.
  static std::map<string, unsigned> numbered(const Source &s) {
    std::map<string, unsigned> all;
    for (auto &o : s.objects)
      for (auto &d : o->defined)
        if (StringRef n = d.first(); n.contains("$_")) ++all["$_"];
        else if (const string f = function_of(n); !f.empty()) ++all[f];
    return all;
  }

  void compare(const string &file, const Version &was, const Version &is) {
    compare_layouts(was, is, p.has);
    const Source before = source(file, was), &after = sources[file];
    const auto counts = numbered(before), counts_now = numbered(after);
    auto same = [&](const string &f) {
      auto a = counts.find(f), b = counts_now.find(f);
      return (a == counts.end()) == (b == counts_now.end()) && (a == counts.end() || a->second == b->second);
    };
    if (same("$_")) same_lambdas.insert(file);
    std::set<string> seen;
    for (auto o = after.objects.rbegin(); o != after.objects.rend(); ++o)
      for (auto &d : (*o)->defined) {
        const unsigned i = d.second;
        const auto &y = (*o)->symbols[i];
        const StringRef name = (*o)->name(i), raw = (*o)->raw(y);
        const bool made = raw.starts_with("cwk.new.");
        const bool local = made ? after.objects.front()->defined.count(Object::local_key(name, true)) : y.getBinding() == STB_LOCAL;
        if (y.getType() != STT_FUNC && y.getType() != STT_OBJECT) continue;
        if (local && !is_stable(name) && !(name.contains("$_") && y.getType() == STT_FUNC && same_lambdas.count(file))) continue;
        if (!seen.insert(own(file, name, local)).second) continue; // the object with the new functions has it
        Source::Place now{*o, i}, then = before.find_new(name);
        if (!then) then = before.find(name, local);
        if (y.getType() == STT_OBJECT) {
          if (!then && (*o)->is_writable(now.section()) && !is_table(name) && !name.starts_with("_ZGV") && !name.starts_with("_ZZ") && !known(file, name, local)) add(file, name, local, now); // its start-up code runs now
          if (!then || is_table(name) || name.starts_with("_ZGV") || reader.content(then) == reader.content(now) || !known(file, name, local)) continue;
          if ((*o)->is_writable(now.section())) {
            if ((*then).st_size == y.st_size) kept.push_back(llvm::demangle(name.str()));
          } else if (local) {
            fresh_names[own(file, name, true)] = fresh.size(); // a constant with another value gets a new place
            fresh.push_back({file, name.str(), place(now), 0, {0, y.st_size, y.getType()}, true});
          } else {
            fail(llvm::demangle(name.str()) + " has another value"); // files that did not change use the old place
          }
          continue;
        }
        const Known *k = known(file, name, local);
        if (!k || (then && reader.content(then) == reader.content(now))) continue;
        if (const string f = function_of(name); !f.empty() && !same(f)) continue; // the objects that exist keep the old code
        if (jumps.count(k->at)) continue; // another file has it too
        if (name.starts_with("_ZT")) continue; // made by the compiler for a class or a variable, whose layout is the same
        check_entry(now);
        jumps[k->at] = place(now), ++changed;
      }
  }

  // Start-up code that sets variables which came with this update.
  void find_starts() {
    for (bool more = true; std::exchange(more, false);)
      for (auto &[file, s] : sources) {
        std::set<uint64_t> before, now;
        std::set<string> disturbed; // variables whose own start-up code is another one now
        for (auto &o : s.objects)
          for (auto &d : o->defined)
            if (is_starter(d.first())) now.insert(reader.content({o, d.second}));
        if (auto was = p.has.find(file); was != p.has.end())
          for (auto &o : source(file, was->second).objects)
            for (auto &d : o->defined)
              if (is_starter(d.first())) {
                const Source::Place y{o, d.second};
                before.insert(reader.content(y));
                if (now.count(reader.content(y))) continue;
                for (auto &r : o->references_in(y.section(), (*y).st_value, (*y).st_value + (*y).st_size))
                  if (const unsigned i = r.getSymbol(); o->is_defined(i) && o->is_writable(o->section(i))) disturbed.insert(o->name(i).str());
              }
        for (auto &o : s.objects) {
          vector<unsigned> all;
          for (auto &d : o->defined)
            if (StringRef(d.first()).starts_with("__cxx_global_var_init")) all.push_back(d.second);
          std::sort(all.begin(), all.end(), [&](unsigned a, unsigned b) { return std::pair(o->section(a), o->symbols[a].st_value) < std::pair(o->section(b), o->symbols[b].st_value); });
          for (unsigned i : all) {
            const auto &y = o->symbols[i];
            if (placed.count({o, o->section(i), y.st_value}) || before.count(reader.content({o, i}))) continue;
            const bool sets = llvm::any_of(o->references_in(o->section(i), y.st_value, y.st_value + y.st_size), [&](auto &r) { return new_variables.count(file + "\n" + o->name(r.getSymbol()).str()); });
            if (!sets) continue;
            for (auto &r : o->references_in(o->section(i), y.st_value, y.st_value + y.st_size))
              if (const string name = o->name(r.getSymbol()).str(); disturbed.count(name)) fail("the start-up code of " + llvm::demangle(name) + " changed");
            starts.push_back(place(*o, o->section(i), y.st_value, o->size(i)));
            follow(), more = true;
          }
        }
      }
  }

  // Fills in the addresses.
  uint64_t address(const Target &t) { return t.kind == Target::InPiece ? base[pieces[t.piece].kind] + pieces[t.piece].at + t.value : t.kind == Target::Outside ? outside[t.name] : t.value; }
  void finish() {
    // Addresses that 32 bits cannot reach, or that code reads from memory
    std::map<Target, uint64_t> slots, ways;
    auto far = [](const Reference &r) { return r.target.kind == Target::Outside && (r.type == R_X86_64_PLT32 || r.type == R_X86_64_PC32); };
    auto indirect = [](unsigned type) { return type == R_X86_64_GOTPCREL || type == R_X86_64_GOTPCRELX || type == R_X86_64_REX_GOTPCRELX || type == R_X86_64_GOTTPOFF; };
    text[Data].resize(llvm::alignTo(text[Data].size(), 8)), text[Code].resize(llvm::alignTo(text[Code].size(), 16));
    for (auto &r : references) {
      if ((far(r) || indirect(r.type)) && slots.try_emplace(r.target, text[Data].size()).second) text[Data].append(8, 0);
      if (far(r) && ways.try_emplace(r.target, text[Code].size()).second) text[Code].append("\xff\x25\0\0\0\0\x66\x90", 8); // jmp *slot(%rip)
    }
    uint64_t at = p.next;
    for (Kind k : {Code, Constants, Data}) base[k] = at, at = llvm::alignTo(at + text[k].size(), 4096);
    if (at > p.limit) fail("the room for new code is full");
    auto write = [&](Kind kind, uint64_t where, uint64_t value, unsigned size, bool is_signed) {
      if (size == 4 && (is_signed ? int64_t(value) != int32_t(value) : value >> 32)) fail("an address is too far away");
      memcpy(text[kind].data() + where, &value, size);
    };
    auto of_thread = [&](const Target &t) { return t.kind == Target::Thread ? t.value - p.thread_size : (fail("a variable of each thread in a library"), 0); };
    for (auto &[t, slot] : slots) write(Data, slot, t.kind == Target::Thread ? of_thread(t) : address(t), 8, false);
    for (auto &[t, way] : ways) write(Code, way + 2, base[Data] + slots[t] - (base[Code] + way + 6), 4, true);
    for (auto &r : references) {
      const uint64_t place = base[r.kind] + r.at;
      if (indirect(r.type)) {
        write(r.kind, r.at, base[Data] + slots[r.target] + r.addend - place, 4, true);
        continue;
      }
      if (r.type == R_X86_64_TPOFF32) {
        write(r.kind, r.at, of_thread(r.target) + r.addend, 4, true);
        continue;
      }
      if (r.target.kind == Target::Thread) fail("a kind of reference to a variable of each thread");
      const uint64_t s = far(r) ? base[Code] + ways[r.target] : address(r.target), value = s + r.addend;
      switch (r.type) {
      case R_X86_64_64: write(r.kind, r.at, value, 8, false); break;
      case R_X86_64_PC64: write(r.kind, r.at, value - place, 8, false); break;
      case R_X86_64_32: write(r.kind, r.at, value, 4, false); break;
      case R_X86_64_32S: write(r.kind, r.at, value, 4, true); break;
      case R_X86_64_PC32:
      case R_X86_64_PLT32: write(r.kind, r.at, !s && r.target.kind == Target::Address ? 0 : value - place, 4, true); break;
      default: fail("a relocation of type " + std::to_string(r.type));
      }
    }
  }

  // Returns whether there was anything to do.
  bool run() {
    for (auto &[file, v] : build.files)
      if (auto was = p.has.find(file); was == p.has.end() || !(was->second == v)) sources[file] = source(file, v);
    if (sources.empty()) return false;
    for (auto &entry : sources) {
      auto was = p.has.find(entry.first);
      if (was == p.has.end()) fail("there is a new file");
      compare(entry.first, was->second, build.files.at(entry.first));
    }
    follow(), find_starts();
    if (!pieces.empty()) {
      const bool any = frames();
      finish();
      vector<uint64_t> head = {base[Code], text[Code].size(), base[Constants], text[Constants].size(), base[Data], text[Data].size(), any ? base[Constants] + frames_at : 0, starts.size(), jumps.size()};
      string message;
      auto add = [&](uint64_t v) { message.append(reinterpret_cast<char *>(&v), sizeof v); };
      for (uint64_t v : head) add(v);
      for (auto &t : text) message += t;
      auto where = [&](int piece) { return base[pieces[piece].kind] + pieces[piece].at; };
      for (int s : starts) add(where(s));
      for (auto [from, piece] : jumps) add(from), add(where(piece));
      uint64_t result = 0;
      link.ask(3, message, &result, sizeof result);
      if (result == ~0ull) fail("the system does not allow new code");
      if (result) fail("a function has no room for a jump");
      p.next = llvm::alignTo(base[Data] + text[Data].size(), 4096);
      for (auto &f : fresh) {
        f.known.at = where(f.piece) + f.offset;
        if (f.local) p.added[f.file][f.name] = f.known;
        else p.symbols[f.name] = f.known;
      }
    }
    p.has = build.files;
    return true;
  }
};

// Brings all running copies of the program up to date.
static void run(const Build &build) {
  const auto pids = running();
  for (pid_t pid : pids) {
    const double t = now();
    auto [it, fresh] = processes.try_emplace(pid);
    Process &p = it->second;
    p.pid = pid;
    if (p.ready && p.has == build.files) continue;
    Link link;
    Linker linker{p, link, build};
    if (!link.open(pid)) {
      if (p.ready) fprintf(stderr, "cwk: process %d does not answer\n", pid); // it gets the update with the next build
      else processes.erase(it);
      continue;
    }
    if (!sigsetjmp(stop, 0)) {
      if (!p.ready) get_to_know(p, link);
      if (!linker.run() || (!linker.changed && linker.kept.empty())) continue;
      if (linker.changed) fprintf(stderr, "cwk: %u function%s updated in process %d (%.1f ms)\n", linker.changed, linker.changed == 1 ? "" : "s", pid, (now() - t) * 1e3);
      for (auto &name : linker.kept) fprintf(stderr, "cwk: %s keeps its value in process %d\n", name.c_str(), pid);
    } else {
      fprintf(stderr, "cwk: process %d needs a restart: %s\n", pid, failure.c_str());
      if (!p.ready) processes.erase(it);
    }
  }
  objects_read.clear();
}

// Remembers what the program was made of, for the processes that will run it.
static void linked(const Build &build) {
  const auto id = identity(g.out);
  std::erase_if(builds, [&](auto &b) { return b.first == id; });
  builds.push_back({id, build});
  std::set<std::pair<uint64_t, uint64_t>> used;
  for (pid_t p : running()) used.insert(program_of(p));
  for (size_t k = 0; builds.size() > 4 && k + 4 < builds.size();)
    if (used.count(builds[k].first)) ++k;
    else builds.erase(builds.begin() + k);
  // Second names that no build needs any more
  std::set<string> needed;
  auto keep = [&](const Versions &files) {
    for (auto &[file, v] : files) needed.insert(v.objects.begin(), v.objects.end()), needed.insert(v.notes.begin(), v.notes.end());
  };
  for (auto &b : builds) keep(b.second.files);
  for (auto &[pid, p] : processes) keep(p.has), keep(p.made.files);
  std::error_code e;
  for (auto &f : std::filesystem::directory_iterator(folder(), e))
    if (const string path = f.path().string(); !needed.count(path) && !StringRef(path).contains("/agent.")) unlink(path.c_str());
}
} // namespace update
