// The code of a large file as Clang generates it, before optimization, kept for the next edit of the file.
//
// After an edit, Clang only has to generate the functions that changed. They replace the old ones in the kept code, and
// from there on everything is as if the whole file had been compiled: it is cut into the same parts, and the parts
// without a changed function have the objects of the last build.
//
// Everything here gives up, by returning false or nothing, as soon as something is out of the ordinary. The whole file
// is then compiled at once.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/Demangle/Demangle.h"
#include "llvm/Bitcode/BitcodeReader.h"
#include "llvm/Bitcode/BitcodeWriter.h"
#include "llvm/IR/InstIterator.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/Verifier.h"
#include "llvm/Support/raw_ostream.h"
#include "llvm/Transforms/Utils/ValueMapper.h"

namespace stored {
using namespace llvm;
using std::string;
using std::vector;

inline string bitcode(const Module &M) {
  string code;
  raw_string_ostream out(code);
  WriteBitcodeToFile(M, out);
  out.flush();
  return code;
}

// The kept code of one file. It has a context of its own, so that its types keep their names.
struct Code {
  std::unique_ptr<LLVMContext> context;
  string data;
  std::unique_ptr<Module> M;

  bool read(string all, LLVMContext &like) {
    data = std::move(all);
    if (data.empty()) return false;
    context = std::make_unique<LLVMContext>();
    context->setDiscardValueNames(like.shouldDiscardValueNames());
    context->setDefaultTargetCPU(like.getDefaultTargetCPU());
    context->setDefaultTargetFeatures(like.getDefaultTargetFeatures());
    auto got = getLazyBitcodeModule(MemoryBufferRef(data, "kept"), *context);
    if (!got) return consumeError(got.takeError()), false;
    M = std::move(*got);
    return true;
  }
  bool has(StringRef name) const {
    auto *G = M->getNamedValue(name);
    return G && !G->isDeclaration();
  }
};

// A function of a header that changed. Its class can be one of several, or not be known.
struct Touched {
  string name;
  bool structor = false; // the constructors and the destructor of this class
  vector<string> classes;

  static vector<Touched> read(StringRef text) {
    vector<Touched> all;
    for (StringRef l; !text.empty();) {
      std::tie(l, text) = text.split('\n');
      if (l.empty()) continue;
      SmallVector<StringRef, 4> words;
      l.split(words, '\t');
      Touched t;
      t.structor = words[0].consume_back("()"), t.name = words[0].str();
      for (size_t k = 1; k < words.size(); ++k) t.classes.push_back(words[k].str());
      all.push_back(std::move(t));
    }
    return all;
  }
  static bool has(StringRef symbol, StringRef word, bool structor) {
    const string part = std::to_string(word.size()) + word.str();
    for (size_t at = symbol.find(part); at != StringRef::npos; at = symbol.find(part, at + 1)) {
      if (!structor) return true;
      StringRef rest = symbol.drop_front(at + part.size());
      if (rest.size() > 1 && (rest[0] == 'C' || rest[0] == 'D') && (isDigit(rest[1]) || rest[1] == 'I')) return true;
      if (rest.starts_with("I") || rest.starts_with("B")) // template arguments or a tag come first
        for (size_t k = 1; k + 1 < rest.size(); ++k)
          if ((rest[k] == 'C' || rest[k] == 'D') && (isDigit(rest[k + 1]) || rest[k + 1] == 'I')) return true;
    }
    return false;
  }
  // Whether a linker name can be that of the function. One too many does no harm.
  bool matches(StringRef symbol) const {
    if (!symbol.starts_with("_Z")) return symbol == name;
    return has(symbol, name, structor) && (classes.empty() || any_of(classes, [&](auto &c) { return has(symbol, c, false); }));
  }
};

// The namespaces and classes around a function, and its own name, from its linker name. Template arguments are left out.
inline bool path_of(const string &symbol, vector<string> &path, string &base) {
  auto plain = [](StringRef s) {
    string all;
    int depth = 0;
    for (char c : s) {
      if (c == '<' || c == '[') ++depth;
      if (!depth) all += c;
      if (c == '>' || c == ']') --depth;
    }
    return all;
  };
  if (!StringRef(symbol).starts_with("_Z")) return base = symbol, true;
  ItaniumPartialDemangler D;
  if (D.partialDemangle(symbol.c_str()) || !D.isFunction()) return false;
  size_t n = 0;
  char *text = D.getFunctionBaseName(nullptr, &n);
  if (!text) return false;
  base = text, free(text);
  if (StringRef(base).starts_with("operator")) return false;
  base = plain(base);
  text = D.getFunctionDeclContextName(nullptr, &n);
  if (!text) return false;
  const string around = plain(text);
  free(text);
  SmallVector<StringRef, 8> parts;
  StringRef(around).split(parts, "::", -1, false);
  for (StringRef p : parts) path.push_back(p.str());
  return true;
}

// Whether something is part of a changed function: a static variable, a lambda, or what is generated for a lambda.
inline bool belongs(StringRef name, const StringMap<bool> &changed) {
  if (!name.starts_with("_Z")) return false;
  for (auto &c : changed) {
    StringRef f = c.first();
    if (name != f && name.contains("Z" + (f.consume_front("_Z") ? f.str() : std::to_string(f.size()) + f.str()) + "E")) return true;
  }
  return false;
}

// Puts the new code of the changed functions into the kept code.
struct Merge {
  Code &old;
  const StringMap<bool> &changed;  // the linker names of the changed functions
  const StringMap<string> &twins;  // functions that are the same as another one, which the old code may have
  const StringMap<bool> &needed;   // what only this file can define
  const char *why = nullptr;       // it does not work

  Module *S = nullptr, *N = nullptr;
  ValueToValueMapTy map{};
  vector<GlobalValue *> todo; // definitions to take over
  vector<Function *> moved;

  bool fail(const char *reason) { return why = reason, false; }

  // Finds or makes what something in the new code stands for in the old code.
  bool place(GlobalValue *G) {
    if (map.count(G)) return true;
    const string name = G->getName().str();
    const bool unnamed = name.empty() || G->hasPrivateLinkage();
    GlobalValue *T = unnamed ? nullptr : S->getNamedValue(name);
    if (!T && !unnamed && G->isDeclaration())
      if (auto twin = twins.find(name); twin != twins.end() && old.has(twin->second)) return map[G] = S->getNamedValue(twin->second), true;
    const bool own = changed.count(name) || belongs(name, changed);
    if (!own && StringRef(name).contains("$_")) return fail("a lambda outside of the changed functions");
    const bool defined = T && !T->isDeclaration();
    if (G->isDeclaration() && !defined && needed.count(name)) return fail("a function that nobody used so far");
    if (defined && !own) return map[G] = T, true;
    if (defined && G->isDeclaration()) return isa<GlobalAlias>(T) ? (map[G] = T, true) : fail("a part of a changed function without new code");
    if (isa<GlobalAlias>(G) || isa<GlobalIFunc>(G)) {
      if (!defined || !isa<GlobalAlias>(T)) return fail("an alias");
      return map[G] = T, true;
    }
    if (defined && isa<GlobalAlias>(T)) return fail("no alias any more");
    if (auto *F = dyn_cast<Function>(G)) {
      if (T && !isa<Function>(T)) return fail("a function that was a variable");
      if (!T) {
        auto *D = Function::Create(F->getFunctionType(), F->isDeclaration() ? F->getLinkage() : GlobalValue::ExternalLinkage, F->getAddressSpace(), "", S);
        D->setAttributes(F->getAttributes()), D->setCallingConv(F->getCallingConv()), D->setUnnamedAddr(F->getUnnamedAddr());
        D->setVisibility(F->getVisibility()), D->setDSOLocal(F->isDSOLocal());
        D->setName(name), T = D;
      }
    } else {
      auto *V = cast<GlobalVariable>(G);
      // A static variable of a changed function is a new one. The code that uses the old one goes too.
      if (V->isDeclaration() && T) return map[G] = T, true;
      auto *D = new GlobalVariable(*S, V->getValueType(), V->isConstant(), V->isDeclaration() ? V->getLinkage() : GlobalValue::ExternalLinkage, nullptr, "", nullptr, V->getThreadLocalMode(), V->getAddressSpace());
      D->copyAttributesFrom(V);
      if (T) {
        D->takeName(T), T->replaceAllUsesWith(D);
        if (auto *X = dyn_cast<GlobalVariable>(T)) X->eraseFromParent();
        else return fail("a variable that was a function");
      } else {
        D->setName(name);
      }
      T = D;
    }
    map[G] = T;
    if (!G->isDeclaration()) todo.push_back(G);
    return true;
  }

  bool place_all(const User *U) {
    SmallVector<const Constant *, 16> constants;
    SmallPtrSet<const Constant *, 16> seen;
    auto add = [&](const Value *V) {
      if (auto *C = dyn_cast_or_null<Constant>(V); C && !isa<ConstantData>(C) && seen.insert(C).second) constants.push_back(C);
    };
    for (const Use &X : U->operands()) add(X);
    while (!constants.empty()) {
      const Constant *C = constants.pop_back_val();
      if (isa<BlockAddress>(C)) return fail("a computed goto");
      if (auto *G = dyn_cast<GlobalValue>(C)) {
        if (!place(const_cast<GlobalValue *>(G))) return false;
      } else {
        for (const Use &X : C->operands()) add(X);
      }
    }
    return true;
  }

  void same_group(GlobalObject *T, const GlobalObject *G) {
    T->setLinkage(G->getLinkage()), T->setVisibility(G->getVisibility()), T->setDSOLocal(G->isDSOLocal());
    Comdat *C = nullptr;
    if (auto *old_one = G->getComdat()) C = S->getOrInsertComdat(old_one->getName()), C->setSelectionKind(old_one->getSelectionKind());
    T->setComdat(C);
  }

  bool take(GlobalValue *G) {
    if (auto *V = dyn_cast<GlobalVariable>(G)) {
      // Start-up code may have to set it.
      if (!V->isConstant() && !belongs(V->getName(), changed)) return fail("a variable that nobody used so far");
      if (!place_all(V)) return false;
      auto *T = cast<GlobalVariable>(static_cast<Value *>(map[V]));
      T->setInitializer(MapValue(V->getInitializer(), map));
      same_group(T, V);
      return true;
    }
    auto *F = cast<Function>(G), *T = cast<Function>(static_cast<Value *>(map[F]));
    if (T->getFunctionType() != F->getFunctionType()) return fail("a function of another type");
    for (auto &B : *F)
      if (B.hasAddressTaken()) return fail("a computed goto");
    if (!place_all(F)) return false;
    for (auto &I : instructions(*F))
      if (!place_all(&I)) return false;
    if (!T->isDeclaration()) T->deleteBody();
    T->clearMetadata();
    SmallVector<std::pair<unsigned, MDNode *>, 4> notes;
    F->getAllMetadata(notes);
    for (auto &[kind, note] : notes) T->setMetadata(kind, note);
    T->copyAttributesFrom(F);
    same_group(T, F);
    for (unsigned k = 0; k < F->arg_size(); ++k) F->getArg(k)->replaceAllUsesWith(T->getArg(k));
    T->splice(T->begin(), F);
    F->setPersonalityFn(nullptr);
    moved.push_back(T);
    return true;
  }

  // What nothing uses any more would stay for ever.
  void clean() {
    for (bool more = true; more;) {
      more = false;
      auto drop = [&](GlobalValue &V) {
        V.removeDeadConstantUsers();
        if (!V.use_empty() || V.getName().starts_with("llvm.") || !(V.isDeclaration() || V.hasLocalLinkage() || V.hasLinkOnceLinkage())) return;
        V.eraseFromParent(), more = true;
      };
      for (auto &V : make_early_inc_range(S->globals())) drop(V);
      for (auto &F : make_early_inc_range(*S)) drop(F);
    }
  }

  // `fresh` has the new functions. It belongs to another context.
  bool run(const Module &fresh) {
    S = old.M.get();
    if (auto e = S->materializeAll()) return consumeError(std::move(e)), fail("the kept code");
    auto got = parseBitcodeFile(MemoryBufferRef(bitcode(fresh), "new"), *old.context);
    if (!got) return consumeError(got.takeError()), fail("the new code");
    std::unique_ptr<Module> hold = std::move(*got);
    N = hold.get();
    size_t found = 0;
    for (auto &c : changed) {
      auto *G = N->getNamedValue(c.first());
      if (!old.has(c.first())) { // it is new, or nobody used it so far
        if (G && !G->isDeclaration() && G->hasExternalLinkage() && ++found && !place(G)) return false;
        continue;
      }
      if (isa<GlobalAlias>(S->getNamedValue(c.first()))) continue;
      if (!G || G->isDeclaration()) return fail("a changed function without new code");
      ++found;
      if (!place(G)) return false;
    }
    if (!found) return fail("no function to replace");
    while (!todo.empty()) {
      GlobalValue *G = todo.back();
      todo.pop_back();
      if (!take(G)) return false;
    }
    for (auto *F : moved) RemapFunction(*F, map, RF_IgnoreMissingLocals);
    map.clear();
    hold.reset();
    clean();
    if (getenv("CWK_VERIFY") && verifyModule(*S, &errs())) return fail("code that is not valid");
    return true;
  }
};
} // namespace stored
