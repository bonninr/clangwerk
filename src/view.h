// What a file gets from the shared headers.
//
// Layers read headers for all files, so a compiler starts with the declarations of some that its file does not include.
// Clang must not find those by name (patches/0005), and only a file that includes a header may define its functions and
// variables. Both follow the #includes: those of the file, and those of each shared header when it was read.
#pragma once
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "clang/AST/ASTContext.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/DeclTemplate.h"
#include "clang/Basic/FileEntry.h"
#include "clang/Basic/SourceManager.h"
#include "clang/Lex/Lexer.h"
#include "llvm/ADT/DenseMap.h"

namespace view {
// A header is a number here. 0 stands for the options, which can include some too.
inline unsigned number(const clang::FileEntry *F) { return F ? F->getUID() + 1 : 0; }

struct Include {
  unsigned header, at; // and where it is in the text
};
static std::vector<std::vector<Include>> includes(1);        // by header, in the order of the text
static llvm::DenseMap<clang::FileID, unsigned> shared;       // the texts that layers have read
static std::vector<std::pair<unsigned, unsigned>> texts;     // the same in order: where each begins, and its header
static std::vector<unsigned> ends;                           // how many texts there are after each layer
struct Kept {
  clang::Decl *D;
  unsigned header, at;
};
static std::vector<Kept> kept;                               // definitions for the files that include this header
static std::vector<clang::CXXRecordDecl *> tables;           // classes whose virtual tables shared headers use

inline void add(unsigned from, unsigned to, unsigned at) {
  if (from >= includes.size()) includes.resize(from + 64);
  auto &all = includes[from];
  if (std::any_of(all.begin(), all.end(), [&](auto &i) { return i.header == to; })) return;
  all.insert(std::upper_bound(all.begin(), all.end(), at, [](unsigned at, auto &i) { return at < i.at; }), {to, at});
}

// A layer begins to read a text, perhaps that of a header.
inline void read(clang::SourceManager &SM, clang::FileID F, unsigned layer) {
  const unsigned header = number(SM.getFileEntryForID(F));
  if (header) shared[F] = header;
  texts.push_back({SM.getLocForStartOfFile(F).getRawEncoding(), header});
  if (ends.size() <= layer) ends.resize(layer + 1, texts.size() - 1);
  ends[layer] = texts.size();
}
// The first layer that has read this header, or 0.
inline unsigned layer_of(unsigned header) {
  auto it = std::find_if(texts.begin(), texts.end(), [&](auto &t) { return t.second == header; });
  if (it == texts.end()) return 0;
  return std::upper_bound(ends.begin(), ends.end(), unsigned(it - texts.begin())) - ends.begin();
}

struct Headers {
  std::vector<char> have;
  bool contains(unsigned h) const { return h < have.size() && have[h]; }
  bool add_alone(unsigned h) { // whether it is new
    if (h >= have.size()) have.resize(h + 256);
    return !std::exchange(have[h], 1);
  }
  void add(unsigned h) { // and all that it includes
    std::vector<unsigned> todo = {h};
    while (!todo.empty()) {
      h = todo.back(), todo.pop_back();
      if (!add_alone(h) || h >= includes.size()) continue;
      for (auto &i : includes[h]) todo.push_back(i.header);
    }
  }
};

// For a compiler
static clang::SourceManager *manager = nullptr;
static unsigned own = 0; // where its own text begins, behind all shared ones
static Headers seen;     // so far

static const bool exact = getenv("CWK_ORDER"); // see order.h
static llvm::DenseMap<unsigned, unsigned> counters; // how often each header uses __COUNTER__
// What the shared headers do with macros. In a file that includes others before them, a macro can be another one there.
struct MacroEvent {
  enum Kind : char { Define, Undefine, Test, Expand };
  unsigned at;
  Kind kind;
  const clang::IdentifierInfo *name;
  const clang::MacroInfo *info; // null if it was not defined
};
static std::vector<std::vector<MacroEvent>> events, checks; // for each header all of them, and those that matter
static llvm::DenseMap<unsigned, clang::FileID> read_as;
static llvm::DenseSet<unsigned> repeated; // headers without a guard
inline void note(clang::FileID from, unsigned at, MacroEvent::Kind kind, const clang::IdentifierInfo *name, const clang::MacroInfo *info) {
  static llvm::DenseSet<std::pair<std::pair<unsigned, const void *>, const void *>> expanded;
  auto it = shared.find(from);
  if (it == shared.end()) return;
  const unsigned header = it->second;
  if (read_as.insert({header, from}).first->second != from) repeated.insert(header);
  if (kind == MacroEvent::Expand && !expanded.insert({{header, name}, info}).second) return;
  if (header >= events.size()) events.resize(header + 64);
  events[header].push_back({at, kind, name, info});
}
// Whether two macros come to the same. Those that are empty, such as attributes that Clang does not have, do not count.
inline bool same_text(clang::Preprocessor &PP, const clang::MacroInfo *A, const clang::MacroInfo *B) {
  using namespace clang;
  if (A == B || A->isIdenticalTo(*B, PP, /*Syntactically=*/true)) return true;
  if (A->isFunctionLike() != B->isFunctionLike() || !std::equal(A->param_begin(), A->param_end(), B->param_begin(), B->param_end())) return false;
  auto rest = [&](const MacroInfo *I) {
    std::vector<std::string> out;
    auto all = I->tokens();
    for (size_t i = 0; i < all.size(); ++i) {
      auto *II = all[i].isAnnotation() || all[i].isLiteral() ? nullptr : all[i].getIdentifierInfo();
      auto *M = II ? PP.getMacroInfo(II) : nullptr;
      if (!M || M->isBuiltinMacro() || M->getNumTokens()) {
        out.push_back((all[i].hasLeadingSpace() ? " " : "") + PP.getSpelling(all[i]));
        continue;
      }
      if (!M->isFunctionLike() || i + 1 >= all.size() || all[i + 1].isNot(tok::l_paren)) continue;
      for (unsigned depth = 0; ++i < all.size();) {
        if (all[i].is(tok::l_paren)) ++depth;
        if (all[i].is(tok::r_paren) && !--depth) break;
      }
    }
    return out;
  };
  return rest(A) == rest(B);
}
// For a layer, at its end: finds the macros that can be other ones in a file.
inline void find_checks(clang::Preprocessor &PP) {
  struct About {
    int by = -1; // the header that defines it
    bool several = false, differs = false, loose = false, watched = false;
    const clang::MacroInfo *info = nullptr;
  };
  llvm::DenseMap<const clang::IdentifierInfo *, About> names;
  for (unsigned h = 0; h < events.size(); ++h)
    for (auto &e : events[h]) {
      if (e.kind != MacroEvent::Define && e.kind != MacroEvent::Undefine) continue;
      auto &a = names[e.name];
      a.loose |= repeated.contains(h);
      if (e.kind != MacroEvent::Define) continue;
      a.several |= a.by >= 0 && a.by != int(h);
      a.by = h;
      a.differs |= a.info && !same_text(PP, a.info, e.info);
      a.info = e.info;
    }
  auto matters = [&](unsigned h, const MacroEvent &e, const About &a) {
    if (a.loose || repeated.contains(h)) return false;
    return e.kind == MacroEvent::Test ? a.several || a.by != int(h) : e.kind == MacroEvent::Expand && a.differs;
  };
  for (unsigned h = 0; h < events.size(); ++h)
    for (auto &e : events[h])
      if (auto it = names.find(e.name); it != names.end() && matters(h, e, it->second)) it->second.watched = true;
  checks.assign(events.size(), {});
  for (unsigned h = 0; h < events.size(); ++h)
    for (auto &e : events[h])
      if (auto it = names.find(e.name); it != names.end() && it->second.watched && (e.kind == MacroEvent::Define || e.kind == MacroEvent::Undefine || matters(h, e, it->second)))
        checks[h].push_back(e);
}
// Whether the test is that of #ifndef A, #define A, #endif. Then A and all else in between are there in any case, from this
// header or from another one. If these define A in different ways, that shows where A is used.
static bool declares = false; // whether it was the other case below
inline bool provides(clang::Preprocessor &PP, unsigned header, const MacroEvent &e) {
  using namespace clang;
  auto it = read_as.find(header);
  auto text = it == read_as.end() ? std::nullopt : manager->getBufferOrNone(it->second);
  if (!text) return false;
  llvm::StringRef before = text->getBuffer().take_front(e.at);
  before = before.substr(before.rfind('\n') + 1);
  const bool negative = before.contains("ifndef") || before.contains('!');
  // #ifdef A, a declaration, #endif in a header of the system: one more declaration changes nothing.
  const bool more = !negative && e.info && before.trim(" #\t") == "ifdef" && manager->isInSystemHeader(manager->getLocForStartOfFile(it->second));
  if (!negative && !more) return false;
  Lexer lexer(it->second, *text, *manager, PP.getLangOpts());
  lexer.seek(e.at, /*IsAtStartOfLine=*/false);
  Token T;
  for (unsigned depth = 0;;) {
    if (lexer.LexFromRawLexer(T); T.is(tok::eof)) return false;
    if (more && T.is(tok::l_brace)) return false;
    if (!T.isAtStartOfLine() || T.isNot(tok::hash)) continue;
    if (lexer.LexFromRawLexer(T); T.is(tok::eof)) return false;
    const std::string word = PP.getSpelling(T);
    if (llvm::StringRef(word).starts_with("if")) ++depth;
    if (word == "endif" && !depth--) return declares = more;
    if (more && (word == "define" || word == "undef" || word == "include")) return false;
    if (llvm::StringRef(word).starts_with("el") && !depth) return false;
    if (word != "define") continue;
    lexer.LexFromRawLexer(T);
    if (PP.getSpelling(T) == e.name->getName()) return true;
  }
}
// For a compiler, when it gets to a header: how often this one and those that it includes use __COUNTER__, if they are new.
// The first macro that is another one in this file is `other`, in header `where`.
inline unsigned count_new(clang::Preprocessor &PP, unsigned header, const MacroEvent *&other, unsigned &where) {
  static Headers reached;
  static llvm::DenseMap<const clang::IdentifierInfo *, const clang::MacroInfo *> macros;
  if (!reached.add_alone(header)) return 0;
  unsigned sum = counters.lookup(header);
  static const std::vector<MacroEvent> none;
  auto &all = header < checks.size() ? checks[header] : none;
  auto next = all.begin();
  const clang::IdentifierInfo *skipped = nullptr; // the definition in an #ifndef that Clang would skip
  auto read = [&](unsigned end) {
    for (; next != all.end() && next->at < end; ++next) {
      if (next->kind == MacroEvent::Define && next->name == std::exchange(skipped, next->name == skipped ? nullptr : skipped)) continue;
      if (next->kind == MacroEvent::Define) macros[next->name] = next->info;
      if (next->kind == MacroEvent::Undefine) macros.erase(next->name);
      if (other || (next->kind != MacroEvent::Test && next->kind != MacroEvent::Expand)) continue;
      auto *info = macros.lookup(next->name);
      if (next->kind == MacroEvent::Test ? !info == !next->info : info && same_text(PP, info, next->info)) continue;
      if (next->kind == MacroEvent::Test && provides(PP, header, *next)) {
        if (info) skipped = next->name;
        else if (next->info && !std::exchange(declares, false)) macros[next->name] = next->info;
        continue;
      }
      other = &*next, where = header;
    }
  };
  if (header < includes.size())
    for (auto &i : includes[header]) read(i.at), sum += count_new(PP, i.header, other, where);
  read(~0u);
  return sum;
}

inline bool hides(clang::FileID F) {
  auto it = shared.find(F);
  return it != shared.end() && !seen.contains(it->second);
}
inline bool hides(clang::SourceLocation L) { // Clang asks this for most names, so it does not search all places
  if (L.isMacroID()) L = manager->getExpansionLoc(L);
  const unsigned at = L.getRawEncoding();
  if (at >= own || !at) return false;
  auto next = std::upper_bound(texts.begin(), texts.end(), std::pair(at, ~0u));
  if (next == texts.begin()) return false;
  const unsigned header = std::prev(next)->second;
  return header && !seen.contains(header);
}
inline void begin(clang::SourceManager &SM, clang::FileID file) {
  manager = &SM, own = SM.getLocForStartOfFile(file).getRawEncoding();
  seen.add(0);
}

// Whether a function is from a header that the file does not include, or an instance of a template with a class of such
// a header. If one is needed after all, its code sees everything.
inline bool foreign(const clang::TagDecl *D);
inline bool foreign(llvm::ArrayRef<clang::TemplateArgument> all) {
  return std::any_of(all.begin(), all.end(), [](auto &A) {
    using clang::TemplateArgument;
    if (A.getKind() == TemplateArgument::Pack) return foreign(A.getPackAsArray());
    if (A.getKind() == TemplateArgument::Declaration) return hides(A.getAsDecl()->getLocation());
    if (A.getKind() != TemplateArgument::Type) return false;
    const clang::Type *T = A.getAsType()->getBaseElementTypeUnsafe();
    while (!T->getPointeeType().isNull()) T = T->getPointeeType()->getBaseElementTypeUnsafe();
    return foreign(T->getAsTagDecl());
  });
}
inline bool foreign(const clang::TagDecl *D) {
  if (!D) return false;
  if (const clang::TagDecl *full = D->getDefinition()) D = full;
  if (hides(D->getLocation())) return true;
  for (const clang::DeclContext *C = D; !C->isFileContext(); C = C->getParent())
    if (auto *S = llvm::dyn_cast<clang::ClassTemplateSpecializationDecl>(C); S && foreign(S->getTemplateArgs().asArray())) return true;
  return false;
}
inline bool foreign(const clang::FunctionDecl *F) {
  if (hides(F->getLocation())) return true;
  if (auto *A = F->getTemplateSpecializationArgs(); A && foreign(A->asArray())) return true;
  auto *R = llvm::dyn_cast<clang::CXXRecordDecl>(F->getDeclContext());
  return R && foreign(R);
}

// A variable that start-up code sets.
inline bool computed(const clang::VarDecl *V) {
  using namespace clang;
  return V->isThisDeclarationADefinition() == VarDecl::Definition && V->isFileVarDecl() && !V->isInvalidDecl() && !V->isTemplated() &&
         ((V->hasInit() && !V->hasConstantInitialization()) || V->needsDestruction(V->getASTContext()));
}
// A function of template class X<int>; or the like. It belongs to the header that has this line.
inline bool explicit_instance(const clang::Decl *D) {
  auto *F = llvm::dyn_cast<clang::FunctionDecl>(D);
  return F && F->getTemplateSpecializationKind() == clang::TSK_ExplicitInstantiationDefinition && F->getPointOfInstantiation().isValid();
}
// The last definition that is kept back and has code of its own. If this code uses a function that the text has only
// declared so far, the definition of the function has to follow in the same way.
static clang::SourceLocation last_code;
inline bool follows(const clang::FunctionDecl *F) {
  auto *P = exact && last_code.isValid() && !llvm::isa<clang::CXXMethodDecl>(F) && F->doesThisDeclarationHaveABody() ? F->getPreviousDecl() : nullptr;
  return P && F->getASTContext().getSourceManager().isBeforeInTranslationUnit(P->getLocation(), last_code);
}
// Whether a declaration is or contains something that Clang puts into an object even if nothing there uses it.
inline bool has_one(clang::Decl *D) {
  using namespace clang;
  if (auto *V = dyn_cast<VarDecl>(D))
    return computed(V) || (V->isThisDeclarationADefinition() == VarDecl::Definition && V->isFileVarDecl() && !V->isInvalidDecl() && V->getASTContext().DeclMustBeEmitted(V));
  if (auto *F = dyn_cast<FunctionDecl>(D); F && follows(F)) return true;
  if (auto *F = dyn_cast<FunctionDecl>(D))
    return F->doesThisDeclarationHaveABody() && (!F->isInlined() || F->hasAttrs() || explicit_instance(F) || (exact && F->isOutOfLine() && isa<CXXMethodDecl>(F))) && !F->isInvalidDecl() && F->getASTContext().DeclMustBeEmitted(F);
  if (isa<FileScopeAsmDecl>(D)) return true;
  if (auto *R = dyn_cast<CXXRecordDecl>(D)) {
    if (!R->isThisDeclarationADefinition() || R->isDependentContext()) return false;
    for (auto *d : R->decls())
      if (auto *V = dyn_cast<VarDecl>(d); V ? computed(V) : isa<CXXRecordDecl>(d) && has_one(d)) return true;
    return false;
  }
  if (!isa<NamespaceDecl, LinkageSpecDecl, ExportDecl>(D)) return false;
  for (auto *d : cast<DeclContext>(D)->decls())
    if (has_one(d)) return true;
  return false;
}

// For a layer: keeps back what has such a definition, and hands on the rest.
template <class F> bool keep(clang::SourceManager &SM, clang::Decl *D, F &&hand_on) {
  using namespace clang;
  if (!has_one(D)) return hand_on(D);
  if (isa<NamespaceDecl, LinkageSpecDecl, ExportDecl>(D)) {
    for (auto *d : cast<DeclContext>(D)->decls())
      if (!keep(SM, d, hand_on)) return false;
    return true;
  }
  const auto [text, at] = SM.getDecomposedExpansionLoc(explicit_instance(D) ? cast<FunctionDecl>(D)->getPointOfInstantiation() : D->getLocation());
  auto it = shared.find(text);
  if (it == shared.end()) return hand_on(D);
  kept.push_back({D, it->second, at});
  if (auto *function = dyn_cast<FunctionDecl>(D); !function || !function->isInlined()) last_code = D->getLocation();
  return true;
}

static std::vector<std::pair<clang::SourceLocation, unsigned>> arrivals; // what the file includes, and where

// For a compiler: hands on the definitions of what the file includes before this place, or anywhere if it is invalid.
// The layers may have read the headers in another order. Start-up code runs in that of the file.
template <class F> void release(clang::SourceManager &SM, clang::SourceLocation place, F &&hand_on) {
  static Headers reached;
  static size_t arrived = 0;
  static llvm::DenseMap<unsigned, std::vector<Kept>> by_header;
  auto visit = [&](auto &self, unsigned header) -> void {
    if (!reached.add_alone(header)) return;
    std::vector<Kept> own;
    if (auto it = by_header.find(header); it != by_header.end()) own = std::move(it->second), by_header.erase(it);
    auto next = own.begin();
    if (header < includes.size())
      for (auto &i : includes[header]) {
        for (; next != own.end() && next->at < i.at; ++next) hand_on(next->D);
        self(self, i.header);
      }
    for (; next != own.end(); ++next) hand_on(next->D);
  };
  for (auto &k : std::exchange(kept, {})) by_header[k.header].push_back(k);
  if (by_header.empty()) return;
  visit(visit, 0);
  for (; arrived < arrivals.size(); ++arrived) {
    auto &[at, header] = arrivals[arrived];
    if (place.isValid() && !SM.isBeforeInTranslationUnit(at, SM.getExpansionLoc(place))) break;
    visit(visit, header);
  }
}

// Finds out which #includes are inside of braces. A header is something else there: its functions are in a namespace, or
// they have the linkage of C.
enum Place : char { Outside, InLinkage, Inside };
class Braces {
  struct Text {
    unsigned at = 0;       // read so far
    Place outer = Outside; // where the file itself is included
    std::string open;      // for each brace: C or + for that of extern "C" { or extern "C++" {, { for all others
    std::vector<std::pair<unsigned, unsigned>> skipped; // by an #if
  };
  clang::SourceManager &SM;
  const clang::LangOptions &options;
  llvm::DenseMap<clang::FileID, Text> texts;

public:
  Braces(clang::SourceManager &SM, const clang::LangOptions &options) : SM(SM), options(options) {}
  void skip(clang::SourceRange R) {
    auto [F, begin] = SM.getDecomposedLoc(R.getBegin());
    texts[F].skipped.push_back({begin, SM.getFileOffset(R.getEnd())});
  }
  // The places in a file have to come in order.
  Place place(clang::SourceLocation L) {
    using namespace clang;
    auto [F, end] = SM.getDecomposedLoc(L);
    if (auto it = texts.find(F); it == texts.end() || !it->second.at) {
      SourceLocation up = SM.getIncludeLoc(F);
      Place outer = up.isValid() ? place(SM.getExpansionLoc(up)) : Outside;
      texts[F].outer = outer;
    }
    Text &t = texts[F];
    llvm::StringRef part = SM.getBufferData(F).slice(t.at, end);
    const unsigned from = std::exchange(t.at, std::max(t.at, end));
    if (part.contains('{') || part.contains('}')) {
      const std::string text = part.str();
      Lexer lexer(SourceLocation(), options, text.data(), text.data(), text.data() + text.size());
      bool directive = false;
      char kind = '{';
      for (Token T;;) {
        lexer.LexFromRawLexer(T);
        if (T.is(tok::eof)) break;
        if (T.isAtStartOfLine()) directive = T.is(tok::hash);
        const unsigned at = from + (lexer.getBufferLocation() - text.data()) - T.getLength();
        if (directive || std::any_of(t.skipped.begin(), t.skipped.end(), [&](auto &s) { return s.first <= at && at < s.second; })) continue;
        if (T.is(tok::l_brace)) t.open.push_back(kind);
        if (T.is(tok::r_brace) && !t.open.empty()) t.open.pop_back();
        kind = '{';
        if (T.is(tok::string_literal)) kind = llvm::StringRef(T.getLiteralData(), T.getLength()) == "\"C++\"" ? '+' : 'C';
      }
    }
    if (t.open.find('{') != std::string::npos) return Inside;
    if (t.open.empty() || t.outer == Inside) return t.outer;
    return t.open.back() == 'C' ? InLinkage : Outside;
  }
};
static llvm::DenseMap<unsigned, Place> places; // where each shared header was first included
} // namespace view
