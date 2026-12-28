// The places of a file whose code depends on the number of their line: __LINE__, and calls with a default argument such
// as std::source_location::current(). An edit that adds or removes a line changes the code of all that come after it.
#pragma once
#include <map>
#include <string>

#include "clang/AST/RecursiveASTVisitor.h"
#include "clang/Basic/SourceManager.h"

namespace lines {
struct Places {
  std::map<unsigned, bool> all; // by offset, and whether the compiler can compile the function around it on its own

  // The key says which text they belong to.
  std::string write(uint64_t key) const {
    if (all.empty()) return "";
    std::string s = std::to_string(key);
    for (auto &[at, alone] : all) s += (alone ? "\nf" : "\no") + std::to_string(at);
    return s;
  }
  bool read(llvm::StringRef s, uint64_t key) {
    all.clear();
    if (s.empty()) return true;
    auto [first, rest] = s.split('\n');
    uint64_t at;
    if (first.getAsInteger(10, at) || at != key) return false;
    for (llvm::StringRef line; !rest.empty();) {
      std::tie(line, rest) = rest.split('\n');
      if (line.empty() || line.drop_front().getAsInteger(10, at)) return false;
      all[at] = line[0] == 'f';
    }
    return true;
  }
};

// Finds the default arguments, those of instances of templates too.
struct Defaults : clang::RecursiveASTVisitor<Defaults> {
  clang::SourceManager &SM;
  const clang::FileID file;
  Places &places;
  int templates = 0;
  llvm::DenseMap<const clang::ParmVarDecl *, bool> known;
  Defaults(clang::SourceManager &SM, clang::FileID file, Places &places) : SM(SM), file(file), places(places) {}

  void note(clang::SourceLocation L) {
    if (auto [F, at] = SM.getDecomposedExpansionLoc(L); F == file) places.all.try_emplace(at, !templates);
  }
  bool depends(const clang::Stmt *S) {
    if (!S) return false;
    if (llvm::isa<clang::SourceLocExpr>(S)) return true;
    if (auto *A = llvm::dyn_cast<clang::CXXDefaultArgExpr>(S)) return depends(A->getParam());
    return llvm::any_of(S->children(), [&](const clang::Stmt *C) { return depends(C); });
  }
  bool depends(const clang::ParmVarDecl *P) {
    auto [it, fresh] = known.try_emplace(P, false);
    if (!fresh) return it->second;
    const bool found = P->hasUninstantiatedDefaultArg() ? depends(P->getUninstantiatedDefaultArg()) : !P->hasUnparsedDefaultArg() && depends(P->getDefaultArg());
    return known[P] = found;
  }

  bool shouldVisitTemplateInstantiations() const { return true; }
  bool VisitSourceLocExpr(clang::SourceLocExpr *E) { return note(E->getLocation()), true; }
  bool VisitCXXDefaultArgExpr(clang::CXXDefaultArgExpr *E) {
    if (depends(E->getParam())) note(E->getUsedLocation());
    return true;
  }
  bool VisitCXXDefaultInitExpr(clang::CXXDefaultInitExpr *E) {
    if (depends(E->getField()->getInClassInitializer())) note(E->getUsedLocation());
    return true;
  }
  // Only the calls count, and the constructors.
  bool TraverseParmVarDecl(clang::ParmVarDecl *) { return true; }
  bool TraverseFieldDecl(clang::FieldDecl *) { return true; }
  bool TraverseFunctionTemplateDecl(clang::FunctionTemplateDecl *D) { return inside(D, &RecursiveASTVisitor::TraverseFunctionTemplateDecl); }
  bool TraverseClassTemplateDecl(clang::ClassTemplateDecl *D) { return inside(D, &RecursiveASTVisitor::TraverseClassTemplateDecl); }
  template <class D, class M> bool inside(D *d, M traverse) {
    ++templates;
    const bool more = (this->*traverse)(d);
    return --templates, more;
  }
};
} // namespace lines
