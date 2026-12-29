// Compilers for -identical that run inside of this program, and copies of them that wait for the next edit.
//
// It is the compiler of Clang, with the options that Clang gives it. None of what cwk changes in Clang is on here.
//
// Most of the time goes into the headers. After the last #include at the start of an edited file, the process makes a
// copy of itself that waits. The next build asks the copy. It makes a copy again, which reads the rest of the file from
// the disk and goes on. Clang reads its text only as it needs it, so everything up to this point depends on nothing but
// the text before it. That text has to be the same as before, and all files that Clang has read or could find. The state
// of the process is then that of a new Clang at this place. A second copy waits closer to the last edit.
//
// The file has more room in memory than it needs, for text to come. Only places in the file are numbers in that room.
#pragma once

namespace identical::waiting {
template <auto Member, class Name> struct Open { friend constexpr auto member(Name) { return Member; } }; // to what has no function
struct BufferEnd { friend constexpr auto member(BufferEnd); };
struct LastLineFile { friend constexpr auto member(LastLineFile); };
template struct Open<&Lexer::BufferEnd, BufferEnd>;
template struct Open<&SourceManager::LastLineNoFileIDQuery, LastLineFile>;

constexpr size_t room = 16 << 20;
constexpr int refused = 77; // compile it in the plain way

struct Window : llvm::MemoryBuffer {
  Window(const char *begin, size_t size) { init(begin, begin + size, true); }
  BufferKind getBufferKind() const override { return MemoryBuffer_Malloc; }
};

static struct {
  const Step *step = nullptr;
  bool wanted = false, unusable = false; // whether to leave a copy. It cannot be used if the time is in it, or the file itself.
  vector<string> looked_for;             // files that the text only asked about
  char *text = nullptr;               // of the main file
  size_t size = 0, split = 0;         // split: where the last #include ends
  size_t edit = 0, last = 0;          // the first difference to the text of the copy, and where the copy waited
  int64_t start = 0;
  Lexer *lexer = nullptr;
  CodeGenerator *generator = nullptr;
  int client = -1, level = 0;
} state;

static string socket_of(const Step &s, int level) { return folder() + "/" + hex(s.key) + ".wait" + std::to_string(level); }

// The names of sockets are short, so this goes through the folder.
static bool name_socket(const string &path, sockaddr_un &a, int &dir) {
  dir = open(folder().c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC);
  a.sun_family = AF_UNIX;
  return dir >= 0 && snprintf(a.sun_path, sizeof a.sun_path, "/proc/self/fd/%d/%s", dir, path.c_str() + folder().size() + 1) < int(sizeof a.sun_path);
}

static SrcMgr::ContentCache &content(SourceManager &SM) { return const_cast<SrcMgr::ContentCache &>(SM.getSLocEntry(SM.getMainFileID()).getFile().getContentCache()); }

// The hash of the main file that DWARF 5 has. It is there before anything is read.
static llvm::MDString *checksum(llvm::DIFile::ChecksumKind &kind) {
  llvm::Module *M = state.generator ? state.generator->GetModule() : nullptr;
  auto *units = M ? M->getNamedMetadata("llvm.dbg.cu") : nullptr;
  auto *CU = units && units->getNumOperands() ? dyn_cast<llvm::DICompileUnit>(units->getOperand(0)) : nullptr;
  auto sum = CU && CU->getFile() ? CU->getFile()->getRawChecksum() : std::nullopt;
  if (!sum) return nullptr;
  kind = sum->Kind;
  return sum->Value;
}
static string digest(llvm::DIFile::ChecksumKind kind) {
  llvm::SmallString<64> text;
  auto data = llvm::arrayRefFromStringRef(llvm::StringRef(state.text, state.size));
  if (kind == llvm::DIFile::CSK_MD5) llvm::toHex(llvm::MD5::hash(data), true, text);
  else if (kind == llvm::DIFile::CSK_SHA1) llvm::toHex(llvm::SHA1::hash(data), true, text);
  else llvm::toHex(llvm::SHA256::hash(data), true, text);
  return text.str().str();
}

static void after_word(const Token &);

// In a copy of a compiler that waited: the rest of the file as it is now. False if this copy does not fit any more.
static bool go_on(const string &known) {
  Look look;
  if (!same(known, look, state.step->source)) return false;
  const string text = read_file(state.step->source);
  const size_t at = state.lexer->getCurrentBufferOffset(), size = text.size();
  if (size < at || size >= room - 1 || memcmp(text.data(), state.text, at) || text.find('\0') != string::npos || text.find("__TIMESTAMP__") != string::npos) return false;
  // After these, Clang has not looked at what follows.
  if (!at || !llvm::StringRef("\n;{}").contains(text[at - 1])) return false;
  llvm::DIFile::ChecksumKind kind;
  llvm::MDString *sum = checksum(kind);
  if (sum && sum->getString() != digest(kind)) return false;
  g.ci->getPreprocessor().setTokenWatcher(after_word);
  state.edit = std::mismatch(text.begin(), text.end(), state.text, state.text + state.size).first - text.begin();
  state.last = at;
  memcpy(state.text + at, text.data() + at, size - at), state.text[size] = 0, state.size = size;
  auto &SM = g.ci->getSourceManager();
  auto &C = content(SM);
  C.setBuffer(std::make_unique<Window>(state.text, size));
  C.SourceLineCache = {};
  SM.*member(LastLineFile{}) = FileID();
  state.lexer->*member(BufferEnd{}) = state.text + size;
  if (sum) { // under its new name in the table of strings too
    auto &strings = g.context->pImpl->MDStringCache;
    const string now = digest(kind);
    auto &entry = llvm::StringMapEntry<llvm::MDString>::GetStringMapEntryFromKeyData(sum->getString().data());
    strings.remove(&entry);
    memcpy(const_cast<char *>(sum->getString().data()), now.data(), now.size());
    strings.insert(&entry);
  }
  return true;
}

static void answer(int code) {
  llvm::errs().flush(), fflush(nullptr);
  if (state.client >= 0) send(state.client, &code, sizeof code), close(state.client);
}

// Leaves a copy of this process. Returns in this one, and in each copy that goes on with a new text.
static void stay(int level) {
  llvm::errs().flush();
  const string log = folder() + "/" + hex(state.step->key) + ".log", messages = read_file(log);
  fflush(nullptr);
  if (fork()) return;
  setsid(), signal(SIGCHLD, SIG_IGN), signal(SIGPIPE, SIG_IGN), signal(SIGIO, SIG_DFL);
  for (int fd = 3; fd < 1024; ++fd) close(fd);
  state.client = -1;
  if (int null = open("/dev/null", O_RDWR); null >= 0) dup2(null, 0), dup2(null, 1), dup2(null, 2), close(null);
  vector<string> files = state.looked_for;
  auto &SM = g.ci->getSourceManager();
  for (auto it = SM.fileinfo_begin(); it != SM.fileinfo_end(); ++it) files.push_back(it->first.getName().str());
  const string path = socket_of(*state.step, level), mine = path + "." + std::to_string(getpid()) + ".made";
  if (!write_record(mine, *state.step, files, state.start, 0, state.step->source)) _exit(0);
  sockaddr_un a{};
  int dir;
  int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  const string fresh = path + ".new" + std::to_string(getpid());
  if (s < 0 || !name_socket(fresh, a, dir) || bind(s, reinterpret_cast<sockaddr *>(&a), sizeof a) || listen(s, 4)) _exit(0);
  struct stat self{}, now{};
  stat(fresh.c_str(), &self);
  if (rename(fresh.c_str(), path.c_str())) _exit(0);
  close(dir);
  for (int seconds = 0;;) {
    pollfd p = {s, POLLIN, 0};
    const int n = poll(&p, 1, 2000);
    if (n == 0) { // another one has the name, an hour without work, or little memory
      seconds += 2;
      if (stat(path.c_str(), &now) || now.st_ino != self.st_ino || seconds >= 3600 || (seconds >= 120 && seconds % 20 == 0 && memory_is_short())) break;
      continue;
    }
    if (n < 0) continue;
    const int c = accept4(s, nullptr, nullptr, SOCK_CLOEXEC);
    if (c < 0) continue;
    seconds = 0;
    char idle;
    if (receive(c, &idle, 1) && fork() == 0) {
      signal(SIGCHLD, SIG_DFL), close(s);
      state.client = c, state.level = level, state.start = file_time();
      sched_param none{};
      sched_setscheduler(0, idle ? SCHED_IDLE : SCHED_OTHER, &none);
      start_process();
      // Whoever asked can end before this does. Then this has to end at once, or it would write an old object later.
      fcntl(c, F_SETOWN, getpid()), fcntl(c, F_SETFL, fcntl(c, F_GETFL) | O_ASYNC);
      if (pollfd left = {c, POLLIN | POLLRDHUP, 0}; poll(&left, 1, 0) > 0) _exit(0);
      if (!go_on(mine)) answer(refused), _exit(0);
      const int out = open(log.c_str(), O_CREAT | O_TRUNC | O_WRONLY | O_APPEND, 0644);
      if (out >= 0) dup2(out, 1), dup2(out, 2), close(out);
      if (!messages.empty() && ::write(2, messages.data(), messages.size())) {}
      return;
    }
    close(c);
  }
  if (!stat(path.c_str(), &now) && now.st_ino == self.st_ino) unlink(path.c_str());
  unlink(mine.c_str());
  _exit(0);
}

// Asks a compiler that waits. Returns its exit code, or `refused`.
static int ask(const Step &s) {
  for (int level : {2, 1}) {
    const string path = socket_of(s, level);
    if (access(path.c_str(), F_OK)) continue;
    sockaddr_un a{};
    int dir, code = refused;
    const int c = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    const char idle = sched_getscheduler(0) == SCHED_IDLE;
    if (name_socket(path, a, dir)) {
      if (connect(c, reinterpret_cast<sockaddr *>(&a), sizeof a)) unlink(path.c_str()); // it has ended
      else if (!send(c, &idle, 1) || !receive(c, &code, sizeof code)) code = refused;
    }
    close(c), close(dir);
    if (code != refused) return utimensat(AT_FDCWD, path.c_str(), nullptr, 0), code;
  }
  return refused;
}

// Copies wait only for the files that were edited last.
static void keep_few(const std::set<string> &now) {
  std::map<string, int64_t> used;
  std::error_code e;
  for (auto &entry : std::filesystem::directory_iterator(folder(), e))
    if (const string name = entry.path().filename(); entry.is_socket(e) && name.size() > 16 && !now.count(name.substr(0, 16))) used[name.substr(0, 16)] = std::max(used[name.substr(0, 16)], source_stamp(entry.path()).time);
  while (used.size() + now.size() > 4) {
    auto oldest = std::min_element(used.begin(), used.end(), [](auto &a, auto &b) { return a.second < b.second; });
    if (oldest == used.end()) break;
    for (int level : {1, 2}) unlink((folder() + "/" + oldest->first + ".wait" + std::to_string(level)).c_str());
    used.erase(oldest);
  }
}

struct Places : PPCallbacks {
  CompilerInstance &CI;
  bool stayed = false;
  explicit Places(CompilerInstance &CI) : CI(CI) {}
  void look() {
    if (stayed || !state.lexer || state.lexer->getCurrentBufferOffset() < state.split) return;
    stayed = true;
    if (state.wanted && !state.unusable && !CI.getDiagnostics().hasErrorOccurred()) stay(1);
  }
  void FileChanged(SourceLocation at, FileChangeReason why, SrcMgr::CharacteristicKind, FileID) override {
    auto &SM = CI.getSourceManager();
    if (const FileID file = SM.getFileID(SM.getExpansionLoc(at)); why == EnterFile && file != SM.getMainFileID() && SM.getFileEntryForID(file) == SM.getFileEntryForID(SM.getMainFileID())) state.unusable = true;
    auto *L = static_cast<Lexer *>(CI.getPreprocessor().getCurrentFileLexer());
    if (!L || L->getFileID() != CI.getSourceManager().getMainFileID()) return;
    state.lexer = L;
    if (why == ExitFile) look();
  }
  void FileSkipped(const FileEntryRef &, const Token &, SrcMgr::CharacteristicKind) override {
    if (auto *L = CI.getPreprocessor().getCurrentFileLexer(); L && L == state.lexer) look();
  }
  void EmbedDirective(SourceLocation, StringRef, bool, OptionalFileEntryRef, const LexEmbedParametersResult &) override { state.unusable = true; }
  void HasEmbed(SourceLocation, StringRef, bool, OptionalFileEntryRef) override { state.unusable = true; }
  void HasInclude(SourceLocation, StringRef, bool, OptionalFileEntryRef File, SrcMgr::CharacteristicKind) override {
    if (File) state.looked_for.push_back(File->getName().str());
  }
  void MacroExpands(const Token &Name, const MacroDefinition &, SourceRange, const MacroArgs *) override {
    if (auto *I = Name.getIdentifierInfo(); I && I->getName().starts_with("__") && (I->getName() == "__DATE__" || I->getName() == "__TIME__" || I->getName() == "__TIMESTAMP__")) state.unusable = true;
  }
};

// After a word of the main file: closer and closer to the edit, so that few copies are made. Before it goes on after a
// name, Clang can look far ahead, for the parenthesis of a macro. It does not do so after these.
static void after_word(const Token &word) {
  const size_t at = state.lexer->getCurrentBufferOffset();
  if (at >= state.edit) return g.ci->getPreprocessor().setTokenWatcher(nullptr);
  if (!word.isOneOf(tok::semi, tok::l_brace, tok::r_brace) || !at || !llvm::StringRef(";{}").contains(state.text[at - 1])) return;
  if (at > state.last + 200 && state.edit - at <= (state.edit - state.last) / 2 && !state.unusable && !g.ci->getDiagnostics().hasErrorOccurred()) state.last = at, stay(2);
}

struct Action : EmitObjAction {
  using EmitObjAction::EmitObjAction;
  bool BeginSourceFileAction(CompilerInstance &CI) override {
    if (state.text) content(CI.getSourceManager()).setBuffer(std::make_unique<Window>(state.text, state.size));
    if (state.wanted) CI.getPreprocessor().addPPCallbacks(std::make_unique<Places>(CI));
    return EmitObjAction::BeginSourceFileAction(CI);
  }
  std::unique_ptr<ASTConsumer> CreateASTConsumer(CompilerInstance &CI, StringRef File) override {
    auto first = EmitObjAction::CreateASTConsumer(CI, File);
    state.generator = getCodeGenerator();
    if (!first || !getenv("CWK_ORDER_LOG")) return first;
    vector<std::unique_ptr<ASTConsumer>> both; // see order.h
    both.push_back(std::make_unique<order::Log>(CI.getASTContext(), File.str(), state.generator)), both.push_back(std::move(first));
    return std::make_unique<MultiplexConsumer>(std::move(both));
  }
};

// Whether a compile with these options can run here.
static bool fits(const Step &s) {
  static const bool usual = !getenv("CWK_PLAIN"); // to compare
  static std::map<string, bool> own;
  auto [it, first] = own.try_emplace(s.args[0]);
  if (first) it->second = same_file(s.args[0], own_clang());
  if (!usual || !it->second) return false;
  bool object = false;
  for (size_t k = 2; k < s.args.size(); ++k) {
    llvm::StringRef a = s.args[k];
    object |= a == "-emit-obj";
    if (a == "-x" && s.args[k + 1] != "c" && s.args[k + 1] != "c++") return false;
    for (llvm::StringRef other : {"-load", "-plugin", "-add-plugin", "-fplugin", "-fpass-plugin", "-include-pch", "-fmodule", "-fcoverage-mapping", "-ftime", "-gembed-source", "-fopenmp-is", "-fcuda", "-foffload", "-print", "-analyze", "-fembed", "-mlink", "-fthinlto", "-verify", "-Rround", "-stats-file", "-fdepscan"})
      if (a.starts_with(other)) return false;
  }
  return object;
}

static void fatal(void *diags, const char *message, bool crash) {
  static_cast<DiagnosticsEngine *>(diags)->Report(diag::err_fe_error_backend) << message;
  answer(1), _exit(crash ? 70 : 1);
}

// The compiler of Clang, as in its cc1_main. Its output streams are those of this process.
[[noreturn]] static void compile(const Step &s, bool wait) {
  state.step = &s, state.start = file_time();
  llvm::InitializeAllTargetInfos(), llvm::InitializeAllTargets(), llvm::InitializeAllTargetMCs(), llvm::InitializeAllAsmPrinters(), llvm::InitializeAllAsmParsers();
  vector<const char *> args;
  for (size_t k = 2; k < s.args.size(); ++k) args.push_back(s.args[k].c_str());
  DiagnosticOptions options;
  auto *early = new TextDiagnosticBuffer;
  DiagnosticsEngine Diags(DiagnosticIDs::create(), options, early);
  auto inv = std::make_shared<CompilerInvocation>();
  const bool understood = CompilerInvocation::CreateFromArgs(*inv, args, Diags, s.args[0].c_str());
  auto &CI = *new CompilerInstance(inv);
  g.ci = &CI;
  CI.createVirtualFileSystem(llvm::vfs::getRealFileSystem(), early);
  CI.createDiagnostics();
  llvm::install_fatal_error_handler(fatal, &CI.getDiagnostics());
  early->FlushDiagnostics(CI.getDiagnostics());
  if (!understood) answer(1), _exit(1);
  if (auto &more = CI.getFrontendOpts().LLVMArgs; !more.empty()) {
    vector<const char *> list = {"clang (LLVM option parsing)"};
    for (auto &a : more) list.push_back(a.c_str());
    list.push_back(nullptr);
    llvm::cl::ParseCommandLineOptions(list.size() - 1, list.data(), "", nullptr, &CI.getVirtualFileSystem());
  }
  CI.createFileManager();
  // Clang maps large files into memory. An edit would change the text under a copy that waits.
  CI.setSourceManager(new SourceManager(CI.getDiagnostics(), CI.getFileManager(), wait));
  if (wait) {
    const string text = read_file(s.source);
    const unsigned leading = Lexer::ComputePreamble(text, CI.getLangOpts()).Size;
    for (size_t at = 0; at < leading;) { // the last #include there
      const size_t end = std::min(text.find('\n', at), text.size());
      llvm::StringRef line = llvm::StringRef(text).slice(at, end).ltrim();
      if (line.consume_front("#") && line.ltrim().starts_with("include")) state.split = end;
      at = end + 1;
    }
    auto file = CI.getFileManager().getOptionalFileRef(s.source, true);
    void *space = mmap(nullptr, room, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (state.split && file && space != MAP_FAILED && text.size() < room / 2 && uint8_t(text[0]) < 0x80 && text.find('\0') == string::npos && text.find("__TIMESTAMP__") == string::npos) {
      state.wanted = true, state.text = static_cast<char *>(space), state.size = text.size();
      memcpy(state.text, text.data(), text.size());
      CI.getSourceManager().overrideFileContents(*file, std::make_unique<Window>(state.text, room - 1));
    }
  }
  static llvm::SmallVector<char, 0> made;
  CI.setOutputStream(std::make_unique<llvm::raw_svector_ostream>(made));
  g.context = new llvm::LLVMContext;
  auto &act = *new Action(g.context);
  const bool ok = CI.ExecuteAction(act);
  llvm::remove_fatal_error_handler();
  int code = !ok;
  if (ok) {
    const string temporary = s.object + ".new";
    if (!write_file(temporary, made.data(), made.size()) || rename(temporary.c_str(), s.object.c_str())) perror(s.object.c_str()), code = 1;
  }
  answer(code), _exit(code);
}
} // namespace identical::waiting
