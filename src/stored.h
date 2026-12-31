// The code of a large file as Clang generates it, before optimization, kept for the next edit of the file.
//
// After an edit, Clang only has to generate the functions that changed. They replace the old ones in the kept code, and
// from there on everything is as if the whole file had been compiled: it is cut into the same parts, and the parts
// without a changed function have the objects of the last build.
//
// Loading all of it takes longer than the few functions of an edit need. So most of it stays in its compact form, and an
// index tells which functions use what. The new functions go into a small file of their own, and the server puts them into
// the kept code after the answer.
//
// Everything here gives up, by returning false or nothing, as soon as something is out of the ordinary. The whole file
// is then compiled at once.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/MapVector.h"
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

// Which functions use what, for functions that stay in their compact form.
struct Index {
  vector<GlobalValue *> values;                   // functions, variables and aliases of the module, in its order
  DenseMap<const GlobalValue *, unsigned> number; // of each of them
  vector<unsigned> sizes;                         // instructions of each function
  // What each function uses, and by which functions each value is used. Both hold number * 2 + whether it is only read.
  vector<unsigned> uses_of, uses, users_of, users;

  static vector<GlobalValue *> all(Module &M) {
    vector<GlobalValue *> v;
    for (auto &F : M) v.push_back(&F);
    for (auto &V : M.globals()) v.push_back(&V);
    for (auto &A : M.aliases()) v.push_back(&A);
    return v;
  }
  // The functions that refer to it, but not through another variable. As in changed::Recorder::users.
  static MapVector<const Function *, bool> direct_users(const GlobalValue &G) {
    MapVector<const Function *, bool> all;
    SmallPtrSet<const Value *, 16> done;
    SmallVector<const Value *, 16> open{&G};
    while (!open.empty())
      for (const User *U : open.pop_back_val()->users()) {
        if (!done.insert(U).second) continue;
        if (auto *I = dyn_cast<Instruction>(U)) {
          auto [it, added] = all.insert({I->getFunction(), true});
          if (isa<GetElementPtrInst>(I)) open.push_back(I);
          else if (!isa<LoadInst>(I)) it->second = false;
        } else if (auto *F = dyn_cast<Function>(U)) all[F] = false;
        else if (!isa<GlobalValue>(U)) open.push_back(U);
      }
    return all;
  }

  // Nothing if the module has something that the index cannot tell.
  static string write(Module &M) {
    if (!M.ifunc_empty()) return "";
    const auto values = all(M);
    DenseMap<const Function *, unsigned> number;
    for (auto &F : M) {
      number[&F] = number.size();
      for (auto &B : F)
        if (B.hasAddressTaken()) return "";
    }
    vector<vector<unsigned>> uses(number.size());
    for (unsigned k = 0; k < values.size(); ++k)
      for (auto &[F, reads] : direct_users(*values[k])) uses[number[F]].push_back(k * 2 + reads);
    vector<unsigned> out = {unsigned(values.size()), unsigned(uses.size())};
    unsigned k = 0;
    for (auto &F : M) {
      out.push_back(F.getInstructionCount()), out.push_back(uses[k].size());
      out.insert(out.end(), uses[k].begin(), uses[k].end()), ++k;
    }
    return string(reinterpret_cast<const char *>(out.data()), out.size() * sizeof out[0]);
  }
  bool read(StringRef text, Module &M) {
    *this = Index();
    vector<unsigned> in(text.size() / sizeof(unsigned));
    if (in.size() < 2) return false;
    memcpy(in.data(), text.data(), in.size() * sizeof(unsigned));
    auto of = all(M);
    if (in[0] != of.size() || in[1] != M.size()) return false;
    size_t at = 2;
    uses_of.push_back(0), users_of.assign(of.size() + 1, 0);
    for (unsigned k = 0; k < in[1]; ++k) {
      if (at + 2 > in.size() || at + 2 + in[at + 1] > in.size()) return false;
      sizes.push_back(in[at]);
      for (unsigned n = in[at + 1], j = 0; j < n; ++j) {
        const unsigned u = in[at + 2 + j];
        if (u / 2 >= of.size()) return false;
        uses.push_back(u), ++users_of[u / 2 + 1];
      }
      at += 2 + in[at + 1], uses_of.push_back(uses.size());
    }
    if (at != in.size()) return false;
    for (size_t k = 1; k < users_of.size(); ++k) users_of[k] += users_of[k - 1];
    users.resize(uses.size());
    vector<unsigned> next(users_of.begin(), users_of.end() - 1);
    for (unsigned f = 0; f < in[1]; ++f)
      for (unsigned j = uses_of[f]; j < uses_of[f + 1]; ++j) users[next[uses[j] / 2]++] = f * 2 + (uses[j] & 1);
    number.reserve(of.size());
    for (unsigned k = 0; k < of.size(); ++k) number[of[k]] = k;
    values = std::move(of);
    return true;
  }

  bool on() const { return !values.empty(); }
  unsigned size(const Function &F) const { return on() && F.isMaterializable() ? sizes[number.lookup(&F)] : F.getInstructionCount(); }
  // From here on its instructions show what it uses.
  static bool load(const Function &F) {
    if (!F.isMaterializable()) return true;
    if (auto e = const_cast<Function &>(F).materialize()) return consumeError(std::move(e)), false;
    return true;
  }
  template <class Visit> void each_use(const Function &F, Visit visit) const {
    if (!on() || !F.isMaterializable()) return;
    const unsigned f = number.lookup(&F);
    for (unsigned j = uses_of[f]; j < uses_of[f + 1]; ++j) visit(*values[uses[j] / 2]);
  }
  template <class Visit> void each_user(const GlobalValue &G, Visit visit) const {
    auto it = number.find(&G);
    if (it == number.end()) return;
    for (unsigned j = users_of[it->second]; j < users_of[it->second + 1]; ++j)
      if (auto *F = cast<Function>(values[users[j] / 2]); F->isMaterializable()) visit(*F, bool(users[j] & 1));
  }
  void replace(const GlobalValue *old, GlobalValue *G) {
    auto it = number.find(old);
    if (it == number.end()) return;
    const unsigned k = it->second;
    number.erase(it), number[G] = k, values[k] = G;
  }
};

inline void put(string &out, StringRef text) {
  const uint64_t size = text.size();
  out.append(reinterpret_cast<const char *>(&size), sizeof size), out += text;
}
inline bool get(StringRef &in, string &text) {
  uint64_t size;
  if (in.size() < sizeof size) return false;
  memcpy(&size, in.data(), sizeof size), in = in.drop_front(sizeof size);
  if (in.size() < size) return false;
  text = in.take_front(size).str(), in = in.drop_front(size);
  return true;
}

// What the file with the kept code has.
struct File {
  string code, index;
  uint64_t id = 0, text = 0; // of this code, and of the text that it was made from

  string write() const {
    string out;
    put(out, code), put(out, index);
    return out.append(reinterpret_cast<const char *>(&id), sizeof id).append(reinterpret_cast<const char *>(&text), sizeof text);
  }
  bool read(StringRef in) {
    if (!get(in, code) || !get(in, index) || in.size() != sizeof id + sizeof text) return false;
    memcpy(&id, in.data(), sizeof id), memcpy(&text, in.data() + sizeof id, sizeof text);
    return true;
  }
};

// The new functions of an edit, for the kept code that has the number `base`. What it has then has the number `id`.
struct Change {
  uint64_t base = 0, id = 0, text = 0;
  bool nameless = false; // local values have no names
  StringMap<bool> names, needed; // see Merge
  StringMap<string> twins;
  vector<string> wanted;
  string code;

  string write() const {
    string out, list;
    auto numbers = std::to_string(base) + " " + std::to_string(id) + " " + std::to_string(text) + " " + std::to_string(nameless);
    put(out, numbers);
    for (auto *all : {&names, &needed}) {
      list.clear();
      for (auto &n : *all) put(list, n.first());
      put(out, list);
    }
    list.clear();
    for (auto &t : twins) put(list, t.first()), put(list, t.second);
    put(out, list), list.clear();
    for (auto &w : wanted) put(list, w);
    put(out, list), put(out, code);
    return out;
  }
  bool read(StringRef in) {
    string numbers, one, two, list[4];
    if (!get(in, numbers) || !get(in, list[0]) || !get(in, list[1]) || !get(in, list[2]) || !get(in, list[3]) || !get(in, code) || !in.empty()) return false;
    unsigned long long b, i, t;
    int n;
    if (sscanf(numbers.c_str(), "%llu %llu %llu %d", &b, &i, &t, &n) != 4) return false;
    base = b, id = i, text = t, nameless = n;
    for (StringRef l = list[0]; get(l, one);) names[one] = true;
    for (StringRef l = list[1]; get(l, one);) needed[one] = true;
    for (StringRef l = list[2]; get(l, one) && get(l, two);) twins[one] = two;
    for (StringRef l = list[3]; get(l, one);) wanted.push_back(one);
    return true;
  }
};

// The kept code of one file. It has a context of its own, so that its types keep their names.
struct Code {
  std::unique_ptr<LLVMContext> context;
  string data;
  std::unique_ptr<Module> M;
  Index index;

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
  void drop() { index = Index(), M.reset(), context.reset(), data.clear(); } // in this order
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

// Whether something is part of a changed function: a static variable, a class, a lambda, or what a template makes of these.
inline bool belongs(StringRef name, const StringMap<bool> &changed) {
  if (!name.starts_with("_Z")) return false;
  bool inner = false; // Z is where the name of a function starts inside of another name
  for (size_t at = name.find('Z', 2); at != name.npos && at + 1 < name.size() && !inner; at = name.find('Z', at + 1)) inner = isDigit(name[at + 1]) || StringRef("NLKS").contains(name[at + 1]);
  if (!inner) return false;
  for (auto &c : changed) {
    StringRef f = c.first();
    if (name != f && name.contains("Z" + (f.consume_front("_Z") ? f.str() : std::to_string(f.size()) + f.str()) + "E")) return true;
  }
  // A long name has abbreviations for what it had before, so the function can look different in it.
  static StringMap<string> plain;
  const string text = demangle(name.str());
  for (auto &c : changed) {
    string &f = plain[c.first()];
    if (f.empty()) f = demangle(c.first().str()) + "::";
    for (size_t at = name != c.first() ? text.find(f) : text.npos; at != text.npos; at = text.find(f, at + 1))
      if (!at || !(isAlnum(text[at - 1]) || text[at - 1] == '_' || text[at - 1] == ':')) return true;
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
  SmallPtrSet<const GlobalValue *, 8> spare{}; // for other files: nothing used them before this change either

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
        D->takeName(T), T->replaceAllUsesWith(D), old.index.replace(T, D);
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
    if (!Index::load(*T)) return fail("the kept code");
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
        if (spare.contains(&V) || !V.use_empty() || V.getName().starts_with("llvm.") || !(V.isDeclaration() || V.hasLocalLinkage() || V.hasLinkOnceLinkage())) return;
        V.eraseFromParent(), more = true;
      };
      for (auto &V : make_early_inc_range(S->globals())) drop(V);
      for (auto &F : make_early_inc_range(*S)) drop(F);
    }
  }

  // `fresh` has the new functions. With an index, the others stay as they are and nothing is cleaned.
  bool run(StringRef fresh) {
    S = old.M.get();
    const bool all = !old.index.on();
    if (all)
      if (auto e = S->materializeAll()) return consumeError(std::move(e)), fail("the kept code");
    if (all)
      for (auto &F : *S)
        if (F.removeDeadConstantUsers(); !F.isDeclaration() && F.hasLinkOnceLinkage() && F.use_empty()) spare.insert(&F);
    auto got = parseBitcodeFile(MemoryBufferRef(fresh, "new"), *old.context);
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
    if (all) clean();
    if (all && getenv("CWK_VERIFY") && verifyModule(*S, &errs())) return fail("code that is not valid");
    return true;
  }
};

// Puts a change into the kept code. Returns the new file, or nothing if they do not fit.
inline string update(StringRef kept, StringRef edit) {
  File file;
  Change change;
  if (!file.read(kept) || !change.read(edit) || change.base != file.id) return "";
  LLVMContext like;
  like.setDiscardValueNames(change.nameless);
  Code code;
  if (!code.read(std::move(file.code), like)) return "";
  Merge merge{code, change.names, change.twins, change.needed, change.wanted};
  if (!merge.run(change.code)) return "";
  file.code = bitcode(*code.M), file.index = Index::write(*code.M), file.id = change.id, file.text = change.text;
  merge.values.clear(), code.drop();
  return file.write();
}
} // namespace stored
