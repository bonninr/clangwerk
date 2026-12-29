// The order in which Clang would define the templates of a file, if it had read the headers for this file alone.
//
// At the end of a file, Clang instantiates what the file has used so far, in the order of the first uses, and after each
// function what this one needs. Functions get into the object in an order that follows from it. Shared headers were read
// in another order, so layers write down all uses (patches/0006): by the header that has them, or by the function or
// virtual table that Clang defines on its own. A compiler goes through them as Clang does and hands on the results.
#pragma once

namespace clang {
extern void (*DefinitionUsed)(Sema &S, SourceLocation Loc, Decl *D);
extern const CXXRecordDecl *DefiningVTable;
} // namespace clang

namespace order {
template <auto Member, class Name> struct Open { friend constexpr auto member(Name) { return Member; } };
struct ToEmit { friend constexpr auto member(ToEmit); };
template struct Open<&clang::CodeGen::CodeGenModule::DeferredDeclsToEmit, ToEmit>;

static const bool on = getenv("CWK_ORDER");
static bool finishing = false; // a layer instantiates what its headers use, which Clang does later

struct Use {
  const Decl *D;
  unsigned at;
  enum Kind { Plain, Instance, Later } kind = Plain; // the text asks for an instance here, or for one of a later template
};
struct OwnUse {
  SourceLocation at;
  const Decl *D;
  Use::Kind kind = Use::Plain;
};
static llvm::MapVector<const Decl *, Decl *> postponed; // instances of later templates

static std::vector<std::vector<Use>> by_header;
static llvm::DenseMap<const Decl *, std::vector<const Decl *>> inside; // of what Clang defines on its own
static std::vector<OwnUse> own;                                        // in the text of the file itself
static llvm::DenseSet<std::pair<const void *, const Decl *>> known;

static const FunctionDecl *function(const Decl *D) { return dyn_cast<FunctionDecl>(D); }
// Whether Clang defines the function at the end of the file unless the text asks for an instance. It does so at once if a
// constant or a type can depend on it, and with members that nobody wrote.
static bool can_wait(const FunctionDecl *F) {
  if (!F->isTemplateInstantiation() || F->isConstexpr() || F->isDefaulted() || F->getReturnType()->getContainedDeducedType()) return false;
  auto *P = F->getTemplateInstantiationPattern();
  return !P || !P->getReturnType()->getContainedDeducedType();
}
static bool is_late(const Decl *D) {
  if (auto *V = dyn_cast<VarDecl>(D)) return V->getTemplateSpecializationKind() == TSK_ImplicitInstantiation && !V->mightBeUsableInConstantExpressions(V->getASTContext());
  auto *F = function(D);
  return F && can_wait(F) && F->getTemplateSpecializationKind() != TSK_ExplicitInstantiationDefinition;
}
// Clang writes these down at each use until they are defined, all others at the first use only.
static bool is_repeated(const Decl *D) {
  auto *F = function(D);
  return is_late(D) && (!F || F->getTemplateSpecializationKind() == TSK_ExplicitInstantiationDeclaration);
}
// template void f<int>(); is defined where it stands. Uses before it change nothing.
static bool is_instance(const Decl *D) {
  auto *F = function(D);
  return F && F->getTemplateSpecializationKind() == TSK_ExplicitInstantiationDefinition;
}
// A static member of a template. Clang generates it only if the file uses it.
static bool is_member(const VarDecl *V) { return on && is_late(V); }
static std::vector<VarDecl *> members;

static bool in_local_class(const Decl *D) {
  auto *R = dyn_cast<CXXRecordDecl>(D->getDeclContext());
  return R && R->isLocalClass();
}
// Where the template is that Clang makes a function from, or null.
static const FunctionDecl *definition(const Decl *D) {
  auto *F = function(D);
  auto *P = F ? F->getTemplateInstantiationPattern() : nullptr;
  const FunctionDecl *Def = nullptr;
  return P && P->isDefined(Def) ? Def : nullptr;
}
// Clang tries again at each use if the text has only declared a constexpr function so far.
static bool has_definition(const Decl *D) {
  auto *F = function(D);
  return !F || !F->isConstexpr() || !F->getTemplateInstantiationPattern() || definition(D);
}
// The function that Clang is defining on its own: an instance, or a member that nobody wrote.
static const Decl *definer(Sema &S) {
  // Default values of parameters and members of templates are made at their first use, and later uses go through them in
  // another order.
  for (auto &c : llvm::reverse(S.CodeSynthesisContexts)) {
    using Context = Sema::CodeSynthesisContext;
    if (c.Kind == Context::DefaultFunctionArgumentInstantiation && isa_and_nonnull<ParmVarDecl>(c.Entity)) return c.Entity;
    // Those of a class in a function are made with the class.
    if (auto *F = dyn_cast_or_null<FieldDecl>(c.Entity); F && c.Kind == Context::TemplateInstantiation && !cast<CXXRecordDecl>(F->getParent())->isLocalClass()) return F;
    if (isa_and_nonnull<FunctionDecl>(c.Entity)) break;
  }
  for (DeclContext *C = S.CurContext; C; C = C->getParent()) {
    auto *F = dyn_cast<FunctionDecl>(C);
    if (!F) continue;
    auto *M = dyn_cast<CXXMethodDecl>(F);
    if (M && M->getParent()->isLambda() && !F->getPrimaryTemplate()) continue;
    if (F->isTemplateInstantiation() || (F->isDefaulted() && !F->isUserProvided()) || F->isImplicit()) return F->getCanonicalDecl();
  }
  // Or it needs a class, and this one uses something.
  for (auto &c : llvm::reverse(S.CodeSynthesisContexts))
    if (auto *F = dyn_cast_or_null<FunctionDecl>(c.Entity); F && c.Kind == Sema::CodeSynthesisContext::TemplateInstantiation && can_wait(F)) return F->getCanonicalDecl();
  return nullptr;
}
// The function in the text that uses something, or null.
static const FunctionDecl *writer(Sema &S) {
  const FunctionDecl *F = nullptr;
  for (DeclContext *C = S.CurContext; C; C = C->getParent())
    if (auto *N = dyn_cast<FunctionDecl>(C)) F = N;
  return F;
}

static string log_name(ASTContext &C, const Decl *D);
static void used(Sema &S, SourceLocation Loc, Decl *D) {
  if (auto *F = function(D); F && !F->isImplicitlyInstantiable() && !F->isDefaulted() && !F->isImplicit() && !F->isTemplateInstantiation()) return;
  if (!isa<ParmVarDecl>(D)) D = D->getCanonicalDecl();
  if (static const char *name = getenv("CWK_ORDER_USE"); name && log_name(S.Context, D) == name) {
    std::ofstream out("/root/w/uses.txt", std::ios::app);
    out << "file " << g.file << (finishing ? " at its end" : "") << " at " << Loc.printToString(S.getSourceManager());
    for (DeclContext *C = S.CurContext; C; C = C->getParent()) if (auto *N = dyn_cast<NamedDecl>(C)) out << " in " << N->getQualifiedNameAsString();
    for (auto &c : S.CodeSynthesisContexts) out << " / " << int(c.Kind) << " " << c.PointOfInstantiation.printToString(S.getSourceManager());
    out << "\n";
  }
  const Decl *by = definer(S);
  if (!by) by = DefiningVTable;
  if (by) {
    if (by != D && known.insert({by, D}).second) inside[by].push_back(D);
    return;
  }
  if (finishing) return;
  if (!S.CodeSynthesisContexts.empty()) Loc = S.CodeSynthesisContexts.front().PointOfInstantiation;
  auto &SM = S.getSourceManager();
  Loc = SM.getExpansionLoc(Loc);
  // Constructors use the default values of members, which stand elsewhere.
  if (auto *F = writer(S)) {
    const SourceLocation Start = SM.getExpansionLoc(F->getLocation());
    if (Start.isValid() && (SM.getFileID(Start) != SM.getFileID(Loc) || SM.getFileOffset(Loc) < SM.getFileOffset(Start))) Loc = Start;
  }
  if (g.file >= 0) {
    if (has_definition(D) ? known.insert({&own, D}).second : !known.contains({&own, D})) own.push_back({Loc, D});
    return;
  }
  const auto [text, at] = SM.getDecomposedLoc(Loc);
  auto it = view::shared.find(text);
  const unsigned header = it == view::shared.end() ? 0 : it->second;
  if (header >= by_header.size()) by_header.resize(header + 64);
  if (has_definition(D) ? known.insert({reinterpret_cast<const void *>(uintptr_t(header) * 2 + 1), D}).second : !known.contains({reinterpret_cast<const void *>(uintptr_t(header) * 2 + 1), D})) by_header[header].push_back({D, at});
}

// Clang has just defined D. This says where, if the text asked for it.
static llvm::DenseSet<const Decl *> later; // the text asked for them before the template had a body
static void defined(Decl *D) {
  if (!is_instance(D)) return;
  SourceLocation point;
  for (auto &c : g.ci->getSema().CodeSynthesisContexts)
    if (c.Entity && c.Entity->getCanonicalDecl() == D->getCanonicalDecl()) point = c.PointOfInstantiation;
  auto *Def = point.isValid() ? definition(D) : nullptr;
  if (!Def) point = function(D)->getPointOfInstantiation(); // it was already defined
  const auto kind = Def && g.ci->getSourceManager().isBeforeInTranslationUnit(point, Def->getLocation()) ? Use::Later : Use::Instance;
  if (kind == Use::Later) later.insert(D->getCanonicalDecl());
  auto &SM = g.ci->getSourceManager();
  const SourceLocation Loc = SM.getExpansionLoc(point);
  if (g.file >= 0) { // the later ones arrive at the end of the file
    auto place = kind == Use::Later ? std::find_if(own.begin(), own.end(), [&](auto &u) { return SM.isBeforeInTranslationUnit(Loc, u.at); }) : own.end();
    own.insert(place, {Loc, D->getCanonicalDecl(), kind});
    return;
  }
  const auto [text, at] = SM.getDecomposedLoc(Loc);
  auto it = view::shared.find(text);
  const unsigned header = it == view::shared.end() ? 0 : it->second;
  if (header >= by_header.size()) by_header.resize(header + 64);
  by_header[header].push_back({D->getCanonicalDecl(), at, kind});
}

// CWK_ORDER_LOG=folder: writes the order, to compare it with that of Clang.
static string log_name(ASTContext &C, const Decl *D) {
  if (auto *R = dyn_cast<CXXRecordDecl>(D)) {
    string text = "table ";
    llvm::raw_string_ostream out(text);
    R->getNameForDiagnostic(out, C.getPrintingPolicy(), true);
    return text;
  }
  if (isa<ParmVarDecl, FieldDecl>(D)) { // these have no name for the linker
    auto *N = cast<NamedDecl>(D);
    auto *F = dyn_cast<FunctionDecl>(D->getDeclContext());
    return "default " + (F ? log_name(C, F) : N->getQualifiedNameAsString()) + "/" + N->getNameAsString() + (F ? std::to_string(cast<ParmVarDecl>(D)->getFunctionScopeIndex()) : "");
  }
  ASTNameGenerator names(C);
  return names.getName(D);
}

// What Clang does at the end of the file, in order.
struct Replay {
  llvm::DenseSet<const Decl *> seen, defined, asked;
  view::Headers reached;
  std::deque<const Decl *> tables, waiting, local; // local: members of classes in functions
  std::vector<const Decl *> all, stack; // stack: for the log
  std::ofstream why;
  string text;

  std::vector<unsigned> progress; // how far it has read each header
  SourceLocation place;           // and the file itself
  bool at_end = false;

  // Whether the file has the definition by now. The headers were read in another order.
  bool is_defined(const Decl *D) const {
    auto *Def = at_end ? nullptr : definition(D);
    if (!Def) return true;
    auto &SM = g.ci->getSourceManager();
    const SourceLocation Loc = SM.getExpansionLoc(Def->getLocation());
    const auto [text, at] = SM.getDecomposedLoc(Loc);
    if (auto it = view::shared.find(text); it != view::shared.end()) return it->second < progress.size() && progress[it->second] > at;
    return place.isValid() && SM.isBeforeInTranslationUnit(Loc, place);
  }
  void use(const Use &U) {
    if (U.kind == Use::Plain) use(U.D, true);
    else if (asked.insert(U.D), !seen.insert(U.D).second) return;
    else if (U.kind == Use::Instance) at_once(U.D);
    else waiting.push_back(U.D), seen.erase(U.D);
  }
  void at_once(const Decl *D) {
    auto others = std::exchange(local, {});
    each(D), local = std::move(others);
  }
  void use(const Decl *D, bool in_text = false) {
    if (is_instance(D) && can_wait(function(D))) {
      if (later.contains(D) && !asked.contains(D) && !seen.contains(D)) waiting.push_back(D); // Clang does not know yet
      return;
    }
    if (!seen.contains(D) && !isa<CXXRecordDecl>(D) && !is_late(D) && !is_defined(D)) return waiting.push_back(D);
    if (!seen.insert(D).second && (defined.contains(D) || isa<CXXRecordDecl>(D) || !is_repeated(D))) return;
    if (why.is_open()) {
      auto &C = g.ci->getASTContext();
      why << log_name(C, D) << " <-";
      for (auto *by : llvm::reverse(stack)) why << " in " << log_name(C, by);
      why << " | " << text << "\n";
    }
    if (isa<CXXRecordDecl>(D)) tables.push_back(D);
    else if (is_late(D)) (!in_text && in_local_class(D) ? local : waiting).push_back(D);
    else at_once(D);
  }
  void each(const Decl *D) {
    stack.push_back(D);
    if (auto it = inside.find(D); it != inside.end())
      for (const Decl *U : it->second) use(U);
    while (!local.empty()) define(take(local));
    stack.pop_back();
  }
  static const Decl *take(std::deque<const Decl *> &from) {
    const Decl *D = from.front();
    return from.pop_front(), D;
  }
  void define(const Decl *D) {
    if (!is_late(D) && !seen.insert(D).second) return; // defined since then
    if (is_late(D) && !defined.insert(D).second) return;
    auto a = std::exchange(tables, {}), b = std::exchange(waiting, {}), c = std::exchange(local, {});
    each(D), all.push_back(D), finish();
    tables = std::move(a), waiting = std::move(b), local = std::move(c);
  }
  void read(unsigned header) {
    if (!reached.add_alone(header)) return;
    static const std::vector<Use> none;
    if (why.is_open()) {
      text = "header " + std::to_string(header);
      for (auto &[file, number] : view::shared)
        if (number == header)
          if (auto f = g.ci->getSourceManager().getFileEntryRefForID(file)) text += " " + f->getName().str();
    }
    auto &uses = header < by_header.size() ? by_header[header] : none;
    auto next = uses.begin();
    if (header >= progress.size()) progress.resize(header + 256);
    if (header < view::includes.size())
      for (auto &i : view::includes[header]) {
        for (; next != uses.end() && next->at < i.at; ++next) progress[header] = next->at, use(*next);
        progress[header] = i.at, read(i.header);
      }
    if (why.is_open()) text = "after what header " + std::to_string(header) + " includes";
    for (; next != uses.end(); ++next) progress[header] = next->at, use(*next);
    progress[header] = ~0u;
  }
  void finish() {
    while (!tables.empty()) {
      const Decl *D = take(tables);
      each(D), all.push_back(D);
    }
    while (!waiting.empty()) define(take(waiting));
  }
  void run(SourceManager &SM) {
    read(0);
    auto arrival = view::arrivals.begin();
    for (auto &[at, D, kind] : own) {
      for (; arrival != view::arrivals.end() && SM.isBeforeInTranslationUnit(arrival->first, at); ++arrival) read(arrival->second);
      if (why.is_open()) text = "own " + at.printToString(SM);
      place = at, use(Use{D, 0, kind});
    }
    for (; arrival != view::arrivals.end(); ++arrival) read(arrival->second);
    at_end = true, finish();
  }
};

// Whether D has to wait until its turn at the end of the file, as Clang generates its code at once.
static bool postpone(Decl *D) {
  return on && g.file >= 0 && later.contains(D->getCanonicalDecl()) && (postponed[D->getCanonicalDecl()] = D);
}

static void log_list(CodeGenerator &G, StringRef source, const char *side) {
  if (!getenv("CWK_ORDER_LOG")) return;
  std::ofstream out(string(getenv("CWK_ORDER_LOG")) + "/" + llvm::sys::path::filename(source).str() + "." + side + ".list");
  for (auto &D : G.CGM().*member(ToEmit{})) out << G.CGM().getMangledName(D).str() << "\n";
}
struct Log : ASTConsumer {
  ASTContext &C;
  string source;
  CodeGenerator *G;
  std::ofstream why, out;
  Log(ASTContext &C, const string &source, CodeGenerator *G) : C(C), source(source), G(G), why(string(getenv("CWK_ORDER_LOG")) + "/" + llvm::sys::path::filename(source).str() + ".clang.why"), out(string(getenv("CWK_ORDER_LOG")) + "/" + llvm::sys::path::filename(source).str() + ".clang") {}
  void HandleTranslationUnit(ASTContext &) override { log_list(*G, source, "clang"); }
  bool HandleTopLevelDecl(DeclGroupRef all) override {
    for (auto *D : all)
      if (auto *F = function(D); F && F->isTemplateInstantiation() && (is_late(D) || is_instance(D))) out << log_name(C, D) << "\n";
    return true;
  }
  void HandleVTable(CXXRecordDecl *R) override { out << log_name(C, R) << "\n"; }
  void HandleCXXImplicitFunctionInstantiation(FunctionDecl *F) override { // where it was first used
    auto &S = g.ci->getSema();
    why << log_name(C, F) << " <-";
    for (DeclContext *D = S.CurContext; D; D = D->getParent())
      if (auto *N = dyn_cast<FunctionDecl>(D)) why << " in " << log_name(C, N);
    for (auto &c : llvm::reverse(S.CodeSynthesisContexts))
      if (auto *N = dyn_cast_or_null<NamedDecl>(c.Entity)) why << " / " << int(c.Kind) << " " << N->getQualifiedNameAsString() << " at " << c.PointOfInstantiation.printToString(S.getSourceManager());
    why << " | " << F->getPointOfInstantiation().printToString(S.getSourceManager()) << "\n";
  }
};

// Hands on the virtual tables, and puts the functions into the order that Clang would have them in.
template <class F, class E, class M> static void hand_on(CodeGenerator &G, llvm::ArrayRef<CXXRecordDecl *> tables, F &&table, E &&generate, M &&add_member) {
  auto &list = G.CGM().*member(ToEmit{});
  llvm::DenseMap<const Decl *, CXXRecordDecl *> left;
  for (auto *R : tables) left[R->getCanonicalDecl()] = R;
  Replay replay;
  if (getenv("CWK_ORDER_LOG")) replay.why.open(string(getenv("CWK_ORDER_LOG")) + "/" + llvm::sys::path::filename(g.files[g.file].path).str() + ".cwk.why");
  replay.run(g.ci->getSourceManager());
  if (getenv("CWK_ORDER_LOG")) {
    std::ofstream out(string(getenv("CWK_ORDER_LOG")) + "/" + llvm::sys::path::filename(g.files[g.file].path).str() + ".cwk");
    for (const Decl *D : replay.all) out << log_name(g.ci->getASTContext(), D) << "\n";
    std::ofstream list(string(getenv("CWK_ORDER_LOG")) + "/" + llvm::sys::path::filename(g.files[g.file].path).str() + ".cwk.own");
    for (auto &u : own) list << int(u.kind) << " " << u.at.printToString(g.ci->getSourceManager()) << " " << log_name(g.ci->getASTContext(), u.D) << "\n";
  }
  llvm::DenseSet<const Decl *> done, late(replay.all.begin(), replay.all.end());
  llvm::MapVector<const Decl *, llvm::SmallVector<GlobalDecl, 2>> waiting;
  std::vector<GlobalDecl> now;
  llvm::DenseMap<const Decl *, VarDecl *> unused;
  for (auto *V : members) unused[V->getCanonicalDecl()] = V;
  auto sort = [&] {
    for (auto &D : std::exchange(list, {})) {
      const Decl *C = D.getDecl()->getCanonicalDecl();
      if (late.contains(C) && !done.contains(C)) waiting[C].push_back(D);
      else now.push_back(D);
    }
  };
  sort();
  for (const Decl *D : replay.all) {
    if (auto it = postponed.find(D); it != postponed.end() && it->second) generate(std::exchange(it->second, nullptr)), sort();
    if (auto it = left.find(D); it != left.end()) table(it->second), left.erase(it), sort();
    done.insert(D);
    if (auto it = unused.find(D); it != unused.end()) add_member(it->second), unused.erase(it), sort();
    if (auto it = waiting.find(D); it != waiting.end()) now.insert(now.end(), it->second.begin(), it->second.end()), it->second.clear();
  }
  for (auto *V : members) // the text may still use these
    if (unused.contains(V->getCanonicalDecl()) && !V->getASTContext().DeclMustBeEmitted(V)) add_member(V), sort();
  size_t unknown = 0;
  for (auto *R : tables)
    if (left.contains(R->getCanonicalDecl())) table(R), sort(), ++unknown;
  for (auto &[C, D] : postponed)
    if (D) generate(D), sort(), ++unknown;
  list = std::move(now);
  log_list(G, g.files[g.file].path, "cwk");
  if (getenv("CWK_WHY")) fprintf(stderr, "cwk: %zu definitions in the order of Clang, %zu at an unknown place\n", replay.all.size(), unknown);
}
} // namespace order
