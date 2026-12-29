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
static clang::Preprocessor *names = nullptr;
static unsigned own = 0; // where its own text begins, behind all shared ones
static Headers seen;     // so far

static const bool exact = getenv("CWK_ORDER"); // see order.h
static llvm::DenseMap<unsigned, unsigned> counters; // how often each header uses __COUNTER__
// #ifdef A in a header. The macro is that of another one, or not defined.
struct Test {
  unsigned at;
  const clang::IdentifierInfo *name;
  int from; // the header, or -1
};
static std::vector<std::vector<Test>> tests;
// For a compiler, when it gets to a header: how often this one and those that it includes use __COUNTER__, if they are new.
// The first test that has another result in this file is `other`, in header `where`.
inline unsigned count_new(unsigned header, const Test *&other, unsigned &where) {
  static Headers reached;
  if (!reached.add_alone(header)) return 0;
  unsigned sum = counters.lookup(header);
  static const std::vector<Test> none;
  auto &all = header < tests.size() ? tests[header] : none;
  auto next = all.begin();
  auto check = [&](unsigned end) {
    for (; next != all.end() && next->at < end; ++next) {
      bool same = next->from < 0 || reached.contains(next->from);
      if (next->from < 0)
        for (auto *D = names->getLocalMacroDirectiveHistory(next->name); D && same; D = D->getPrevious())
          if (auto it = shared.find(manager->getFileID(D->getLocation())); it != shared.end() && it->second != header && D->getMacroInfo() && !D->getMacroInfo()->isUsedForHeaderGuard())
            same = !reached.contains(it->second);
      if (!same && !other) other = &*next, where = header;
    }
  };
  if (header < includes.size())
    for (auto &i : includes[header]) check(i.at), sum += count_new(i.header, other, where);
  check(~0u);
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
// Whether a declaration is or contains something that Clang puts into an object even if nothing there uses it.
inline bool has_one(clang::Decl *D) {
  using namespace clang;
  if (auto *V = dyn_cast<VarDecl>(D))
    return computed(V) || (V->isThisDeclarationADefinition() == VarDecl::Definition && V->isFileVarDecl() && !V->isInvalidDecl() && V->getASTContext().DeclMustBeEmitted(V));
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
