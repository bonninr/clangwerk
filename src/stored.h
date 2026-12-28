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
#include "llvm/IR/Operator.h"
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
  void drop() { M.reset(), context.reset(), data.clear(); } // in this order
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
// Compares two functions of a module. A later edit often brings the code of a function that the last build already had. The
// new one comes with its own copy of each named type, so types count by their layout, and the old function takes the new ones.
struct Same {
  const SmallPtrSetImpl<const Value *> &changed; // variables with another initial value
  DenseMap<const Value *, unsigned> number{};    // arguments, blocks and instructions of both functions
  const Instruction *last[2] = {};               // compared last

  static bool type(const Type *a, const Type *b) {
    if (a == b) return true;
    if (auto *x = dyn_cast<ArrayType>(a)) {
      auto *y = dyn_cast<ArrayType>(b);
      return y && x->getNumElements() == y->getNumElements() && type(x->getElementType(), y->getElementType());
    }
    auto *x = dyn_cast<StructType>(a), *y = dyn_cast<StructType>(b);
    if (!x || !y || x->isOpaque() || y->isOpaque() || x->isPacked() != y->isPacked() || x->getNumElements() != y->getNumElements()) return false;
    return all_of(zip(x->elements(), y->elements()), [](auto both) { return type(std::get<0>(both), std::get<1>(both)); });
  }
  static AttributeList with_types(AttributeList a, const AttributeList &b, LLVMContext &C) {
    for (unsigned k = 0; a != b && k < std::min(a.getNumAttrSets(), b.getNumAttrSets()); ++k)
      for (int kind = Attribute::FirstTypeAttr; kind <= Attribute::LastTypeAttr; ++kind)
        if (const auto K = Attribute::AttrKind(kind); a.hasAttributeAtIndex(k, K) && b.hasAttributeAtIndex(k, K)) {
          Type *x = a.getAttributeAtIndex(k, K).getValueAsType(), *y = b.getAttributeAtIndex(k, K).getValueAsType();
          if (x && y && x != y && type(x, y)) a = a.replaceAttributeTypeAtIndex(C, k, K, y);
        }
    return a;
  }
  static void take_types(Instruction &I, const Instruction &J) {
    if (I.getOpcode() != J.getOpcode()) return;
    if (I.getType() != J.getType() && type(I.getType(), J.getType())) I.mutateType(J.getType());
    if (auto *A = dyn_cast<AllocaInst>(&I)) {
      if (auto *T = cast<AllocaInst>(J).getAllocatedType(); type(A->getAllocatedType(), T)) A->setAllocatedType(T);
    } else if (auto *G = dyn_cast<GetElementPtrInst>(&I)) {
      if (auto *T = cast<GetElementPtrInst>(J).getSourceElementType(); type(G->getSourceElementType(), T)) G->setSourceElementType(T);
    } else if (auto *C = dyn_cast<CallBase>(&I)) C->setAttributes(with_types(C->getAttributes(), cast<CallBase>(J).getAttributes(), I.getContext()));
  }

  bool constant(const Constant *a, const Constant *b, unsigned depth = 0) const {
    if (depth > 8 || !type(a->getType(), b->getType())) return false;
    if (a == b && isa<ConstantData>(a)) return true;
    if (a == b && isa<GlobalValue>(a)) return !changed.contains(a);
    if (auto *V = dyn_cast<GlobalVariable>(a)) { // such as a string, which has no name that lasts
      auto *W = dyn_cast<GlobalVariable>(b);
      auto plain = [](const GlobalVariable &X) { return X.isConstant() && X.hasPrivateLinkage() && X.hasGlobalUnnamedAddr() && X.hasInitializer() && !X.hasSection() && !X.hasComdat(); };
      return W && plain(*V) && plain(*W) && type(V->getValueType(), W->getValueType()) && V->getAlign() == W->getAlign() && constant(V->getInitializer(), W->getInitializer(), depth + 1);
    }
    if (a->getValueID() != b->getValueID() || a->getNumOperands() != b->getNumOperands() || !(isa<ConstantExpr>(a) || isa<ConstantAggregate>(a))) return false;
    if (auto *X = dyn_cast<ConstantExpr>(a)) {
      if (X->getOpcode() != cast<ConstantExpr>(b)->getOpcode() || X->getRawSubclassOptionalData() != b->getRawSubclassOptionalData()) return false;
      if (auto *G = dyn_cast<GEPOperator>(a); a != b && G && (!type(G->getSourceElementType(), cast<GEPOperator>(b)->getSourceElementType()) || G->getInRange() || cast<GEPOperator>(b)->getInRange())) return false;
    }
    for (unsigned k = 0; k < a->getNumOperands(); ++k) {
      auto *x = dyn_cast<Constant>(a->getOperand(k)), *y = dyn_cast<Constant>(b->getOperand(k));
      if (!x || !y || !constant(x, y, depth + 1)) return false;
    }
    return true;
  }
  bool value(const Value *a, const Value *b) const {
    if (auto x = number.find(a); x != number.end()) {
      auto y = number.find(b);
      return y != number.end() && x->second == y->second;
    }
    auto *x = dyn_cast<Constant>(a), *y = dyn_cast<Constant>(b);
    return x && y ? constant(x, y) : a == b;
  }
  // Each loop has its own note, which begins with itself.
  static bool note(const MDNode *a, const MDNode *b) {
    if (a == b) return true;
    if (!a->isDistinct() || !b->isDistinct() || a->getNumOperands() != b->getNumOperands()) return false;
    for (unsigned k = 0; k < a->getNumOperands(); ++k)
      if (a->getOperand(k) != b->getOperand(k) && !(a->getOperand(k) == a && b->getOperand(k) == b)) return false;
    return true;
  }
  template <class T> static bool notes(const T &a, const T &b) {
    SmallVector<std::pair<unsigned, MDNode *>, 4> x, y;
    a.getAllMetadata(x), b.getAllMetadata(y);
    return x.size() == y.size() && all_of(zip(x, y), [](auto both) { return std::get<0>(both).first == std::get<1>(both).first && note(std::get<0>(both).second, std::get<1>(both).second); });
  }
  bool functions(Function &a, const Function &b) {
    a.setAttributes(with_types(a.getAttributes(), b.getAttributes(), a.getContext()));
    if (a.getFunctionType() != b.getFunctionType() || a.getAttributes() != b.getAttributes() || a.getCallingConv() != b.getCallingConv() || a.getLinkage() != b.getLinkage() ||
        a.getVisibility() != b.getVisibility() || a.isDSOLocal() != b.isDSOLocal() || a.getUnnamedAddr() != b.getUnnamedAddr() || a.getAlign() != b.getAlign() ||
        a.getSection() != b.getSection() || a.getComdat() != b.getComdat() || a.hasGC() || b.hasGC() || a.hasPrefixData() || b.hasPrefixData() || a.hasPrologueData() || b.hasPrologueData() ||
        a.hasPersonalityFn() != b.hasPersonalityFn() || (a.hasPersonalityFn() && a.getPersonalityFn() != b.getPersonalityFn()) || a.size() != b.size() || !notes(a, b)) return false;
    auto count = [&](const Function &F) {
      unsigned n = 0;
      for (auto &A : F.args()) number[&A] = n++;
      for (auto &B : F) {
        number[&B] = n++;
        for (auto &I : B) number[&I] = n++;
      }
      return n;
    };
    if (count(a) != count(b)) return false;
    for (auto [A, B] : zip(a, b)) {
      if (A.size() != B.size()) return false;
      for (auto [I, J] : zip(A, B)) {
        last[0] = &I, last[1] = &J;
        take_types(I, J);
        if (!I.isSameOperationAs(&J) || I.getRawSubclassOptionalData() != J.getRawSubclassOptionalData() || I.hasDbgRecords() || J.hasDbgRecords() || !notes(I, J)) return false;
        for (unsigned k = 0; k < I.getNumOperands(); ++k)
          if (!value(I.getOperand(k), J.getOperand(k))) return false;
        if (auto *P = dyn_cast<PHINode>(&I))
          for (unsigned k = 0; k < P->getNumIncomingValues(); ++k)
            if (!value(P->getIncomingBlock(k), cast<PHINode>(J).getIncomingBlock(k))) return false;
        if (I.isTerminator())
          for (unsigned k = 0; k < I.getNumSuccessors(); ++k)
            if (I.getNumSuccessors() != J.getNumSuccessors() || !value(I.getSuccessor(k), J.getSuccessor(k))) return false;
        if (auto *C = dyn_cast<CallBase>(&I); C && C->getFunctionType() != cast<CallBase>(J).getFunctionType()) return false;
        if (auto *C = dyn_cast<CallInst>(&I); C && C->getTailCallKind() != cast<CallInst>(J).getTailCallKind()) return false;
        if (auto *L = dyn_cast<LandingPadInst>(&I); L && L->isCleanup() != cast<LandingPadInst>(J).isCleanup()) return false;
      }
    }
    return true;
  }
};

struct Merge {
  Code &old;
  const StringMap<bool> &changed;  // the linker names of the changed functions
  const StringMap<string> &twins;  // functions that are the same as another one, which the old code may have
  const StringMap<bool> &needed;   // what only this file can define
  const vector<string> &wanted;    // what it has to have for others
  const char *why = nullptr;       // it does not work

  Module *S = nullptr, *N = nullptr;
  ValueToValueMapTy map{};
  vector<GlobalValue *> todo; // definitions to take over
  vector<Function *> moved;
  vector<string> edited; // the names of those with other code than before
  DenseMap<Function *, Function *> before{};
  DenseMap<Value *, Constant *> values{}; // the last ones of variables
  SmallPtrSet<const Value *, 8> altered{};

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
        if (auto *X = dyn_cast<GlobalVariable>(T); X && X->hasInitializer() && isa<ConstantData>(X->getInitializer()) && X->getAlign() == D->getAlign() && X->isConstant() == D->isConstant()) values[D] = X->getInitializer();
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
      if (values.lookup(T) != T->getInitializer()) altered.insert(T);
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
    if (!T->isDeclaration()) {
      auto *W = Function::Create(T->getFunctionType(), T->getLinkage(), T->getAddressSpace(), "", S);
      W->copyAttributesFrom(T), W->setComdat(T->getComdat());
      SmallVector<std::pair<unsigned, MDNode *>, 4> all;
      T->getAllMetadata(all);
      for (auto &[kind, note] : all) W->setMetadata(kind, note);
      for (unsigned k = 0; k < T->arg_size(); ++k) T->getArg(k)->replaceAllUsesWith(W->getArg(k));
      W->splice(W->begin(), T);
      T->deleteBody(), before[T] = W;
    }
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
        if (G && !G->isDeclaration() && (G->hasExternalLinkage() || is_contained(wanted, c.first())) && ++found && !place(G)) return false;
        continue;
      }
      if (isa<GlobalAlias>(S->getNamedValue(c.first()))) continue;
      if (!G || G->isDeclaration()) return fail("a changed function without new code");
      ++found;
      if (!place(G)) return false;
    }
    if (!found && wanted.empty()) return fail("no function to replace");
    while (!todo.empty()) {
      GlobalValue *G = todo.back();
      todo.pop_back();
      if (!take(G)) return false;
    }
    for (auto *F : moved) RemapFunction(*F, map, RF_IgnoreMissingLocals);
    for (auto *F : moved)
      if (Same same{altered}; !before.count(F) || !same.functions(*before[F], *F)) {
        edited.push_back(F->getName().str());
        if (!getenv("CWK_WHY")) continue;
        errs() << "cwk: other code: " << F->getName() << (before.count(F) ? "\n" : ", which is new\n");
        for (auto *I : same.last)
          if (I) errs() << *I << "\n";
      }
    for (auto &[F, W] : before) W->eraseFromParent();
    map.clear();
    hold.reset();
    clean();
    if (getenv("CWK_VERIFY") && verifyModule(*S, &errs())) return fail("code that is not valid");
    return true;
  }
};
} // namespace stored
