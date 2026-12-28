// Variables of shared headers that start-up code sets, for macOS programs. Every file sees all shared headers, but only
// a file that includes a header may have its variables. The object of another file would keep the old value after an
// edit. So a layer keeps them back, and a compiler hands them on at the place where the file includes their header.
#pragma once
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "clang/AST/ASTContext.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/DeclTemplate.h"
#include "clang/Basic/SourceManager.h"

namespace start_up {
static bool on = false;
static std::map<std::string, std::set<std::string>> includes; // of the shared headers. "" has what the options include
static std::vector<std::pair<clang::Decl *, std::string>> kept; // with the header
static std::vector<std::pair<clang::SourceLocation, std::string>> arrivals; // what the file includes
static size_t arrived = 0;
static std::set<std::string> reached; // the headers that lead from these

inline std::string path(clang::SourceManager &SM, clang::SourceLocation L) {
  auto E = SM.getFileEntryRefForID(SM.getFileID(SM.getExpansionLoc(L)));
  return E ? E->getFileEntry().tryGetRealPathName().str() : "";
}

// Whether a declaration is or contains such a variable.
inline bool has_one(clang::Decl *D) {
  using namespace clang;
  if (auto *V = dyn_cast<VarDecl>(D))
    return V->isThisDeclarationADefinition() == VarDecl::Definition && V->isFileVarDecl() && !V->isInvalidDecl() && !V->isTemplated() &&
           ((V->hasInit() && !V->hasConstantInitialization()) || V->needsDestruction(V->getASTContext()));
  if (auto *R = dyn_cast<CXXRecordDecl>(D); R && (!R->isThisDeclarationADefinition() || R->isDependentContext())) return false;
  if (!isa<NamespaceDecl, LinkageSpecDecl, ExportDecl, CXXRecordDecl>(D)) return false;
  for (auto *d : cast<DeclContext>(D)->decls())
    if (has_one(d)) return true;
  return false;
}

// For a layer: keeps back what has such a variable, and hands on the rest.
template <class F> bool keep(clang::SourceManager &SM, clang::Decl *D, F &&hand_on) {
  using namespace clang;
  if (!has_one(D)) return hand_on(D);
  if (isa<NamespaceDecl, LinkageSpecDecl, ExportDecl>(D)) {
    for (auto *d : cast<DeclContext>(D)->decls())
      if (!keep(SM, d, hand_on)) return false;
    return true;
  }
  std::string header = path(SM, D->getLocation());
  if (header.empty()) return hand_on(D);
  kept.push_back({D, header});
  return true;
}

// For a compiler: hands on the variables of what the file includes before this place, or anywhere if it is invalid.
template <class F> void release(clang::SourceManager &SM, clang::SourceLocation place, F &&hand_on) {
  bool more = false;
  auto reach = [&](auto &self, const std::string &header) -> void {
    if (!reached.insert(header).second) return;
    more = true;
    if (auto it = includes.find(header); it != includes.end())
      for (auto &to : it->second) self(self, to);
  };
  if (reached.empty()) reach(reach, "");
  for (; arrived < arrivals.size(); ++arrived) {
    auto &[at, header] = arrivals[arrived];
    if (place.isValid() && !SM.isBeforeInTranslationUnit(at, SM.getExpansionLoc(place))) break;
    reach(reach, header);
  }
  if (!more || kept.empty()) return;
  auto all = std::exchange(kept, {});
  for (auto &[D, header] : all)
    if (reached.count(header)) hand_on(D);
    else kept.push_back({D, header});
}
} // namespace start_up
