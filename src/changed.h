// After an edit, optimizes only the functions whose machine code can differ, and leaves the others in the last object.
//
// A function depends on more than its own code. The optimizer puts other functions inside of it, and uses what it finds
// out about them. So it writes notes for each object: what is inside of what, and which functions and variables the code
// of others relies on. An edit reaches a function if one of these leads to it.
//
// Everything here gives up, by returning a reason, as soon as something is out of the ordinary. The whole file is
// optimized then.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "join.h"
#include "llvm/ADT/SetVector.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/ADT/StringSet.h"
#include "llvm/IR/DiagnosticHandler.h"
#include "llvm/IR/DiagnosticInfo.h"
#include "llvm/IR/InstIterator.h"
#include "llvm/IR/Module.h"
#include "llvm/Transforms/Utils/GlobalStatus.h"

namespace changed {
using namespace llvm;
using std::string;
using std::vector;

// The name in the source file. The parts of a file share what is local to it under a longer name (".cwk."), and new code
// has copies of local functions (".again.").
constexpr const char *shared_mark = ".cwk.", *copy_mark = ".again.";
inline StringRef base(StringRef name) { return name.substr(0, std::min(name.find(shared_mark), name.find(copy_mark))); }
inline bool is_copy(StringRef name) { return name.contains(copy_mark); }

// ---------------------------------------------------------------------------------------------
// Notes about an object

struct Notes {
  enum Flag : unsigned {
    Facts = 1,    // others use what the optimizer found out about this function, such as that it writes nothing
    Fitted = 2,   // a local function that fits only the calls in this object
    Constant = 4, // it returns the same value each time
    Known = 8,    // a local variable of which the optimizer knew every use
  };
  struct Entry {
    unsigned flags = 0;
    vector<unsigned> unused;          // arguments
    SetVector<unsigned> inside_of;    // functions, by number
  };
  StringMap<unsigned> numbers;
  vector<StringRef> names;
  vector<Entry> entries;

  unsigned number(StringRef name) {
    auto [it, fresh] = numbers.try_emplace(name, names.size());
    if (fresh) names.push_back(it->first()), entries.emplace_back();
    return it->second;
  }
  Entry &operator[](StringRef name) { return entries[number(name)]; }
  const Entry *find(StringRef name) const {
    auto it = numbers.find(name);
    return it == numbers.end() ? nullptr : &entries[it->second];
  }

  // One line for each name: flags, unused arguments, the numbers of the functions it is inside of, the name
  string text() const {
    string s;
    for (size_t k = 0; k < names.size(); ++k) {
      auto &e = entries[k];
      s += std::to_string(e.flags);
      for (unsigned a : e.unused) s += "," + std::to_string(a);
      s += ' ';
      for (unsigned f : e.inside_of) s += std::to_string(f) + ",";
      s += ' ', s += names[k], s += '\n';
    }
    return s;
  }
  // Adds the notes of another object, or of a part of this one. `skip` tells for which functions the inside is out of date.
  bool add(StringRef text, function_ref<bool(StringRef)> skip = [](StringRef) { return false; }) {
    struct Line { StringRef flags, inside; unsigned number; bool old; };
    vector<Line> lines;
    for (StringRef l; !text.empty();) {
      std::tie(l, text) = text.split('\n');
      auto [flags, rest] = l.split(' ');
      auto [inside, name] = rest.split(' ');
      if (name.empty()) return false;
      lines.push_back({flags, inside, number(name), skip(name)});
    }
    for (auto &l : lines) {
      auto &e = entries[l.number];
      SmallVector<StringRef, 8> words;
      l.flags.split(words, ',');
      unsigned n;
      if (words[0].getAsInteger(10, n)) return false;
      if (!l.old) {
        e.flags |= n;
        for (size_t k = 1; k < words.size(); ++k)
          if (words[k].getAsInteger(10, n)) return false;
          else if (!is_contained(e.unused, n)) e.unused.push_back(n);
      }
      for (StringRef rest = l.inside, w; !rest.empty();) {
        std::tie(w, rest) = rest.split(',');
        if (w.getAsInteger(10, n) || n >= lines.size()) return false;
        if (!lines[n].old) e.inside_of.insert(lines[n].number);
      }
    }
    return true;
  }
};

// Writes the notes while the optimizer works on a module.
struct Recorder {
  Notes notes;
  struct Start {
    FunctionType *type;
    unsigned convention;
    AttributeList attributes;
  };
  StringMap<Start> start;
  StringSet<> variables; // the local ones that are not constant
  bool inlining = false, on = false;

  static bool exact(const Function &F) { return !F.isDeclaration() && (F.hasLocalLinkage() || F.hasExternalLinkage()); }

  void begin(const Module &M) {
    on = true;
    for (auto &F : M)
      if (exact(F)) start[F.getName()] = {F.getFunctionType(), F.getCallingConv(), F.getAttributes()};
    for (auto &V : M.globals())
      if (V.hasLocalLinkage() && !V.isConstant()) variables.insert(V.getName());
  }
  // Before a pass that looks at the uses of everything local
  void look(const Module &M) {
    for (auto &F : M)
      if (F.hasLocalLinkage() && !F.isDeclaration() && !F.hasAddressTaken()) notes[base(F.getName())].flags |= Notes::Fitted;
    for (auto &V : M.globals()) {
      if (!V.hasLocalLinkage() || !variables.contains(V.getName())) continue;
      GlobalStatus status;
      if (V.isConstant() || !GlobalStatus::analyzeGlobal(&V, status)) notes[base(V.getName())].flags |= Notes::Known;
    }
  }
  static AttributeSet plain(LLVMContext &C, AttributeSet all) {
    AttrBuilder b(C);
    for (Attribute a : all)
      if (!a.isStringAttribute()) b.addAttribute(a);
    return AttributeSet::get(C, b);
  }
  void end(const Module &M) {
    look(M);
    auto &C = M.getContext();
    for (auto &F : M) {
      if (!exact(F)) continue;
      const string name = base(F.getName()).str();
      auto it = start.find(F.getName());
      if (it == start.end()) continue; // made by the optimizer
      auto &was = it->second;
      if (was.type != F.getFunctionType() || was.convention != F.getCallingConv()) {
        notes[name].flags |= Notes::Fitted | Notes::Facts;
        continue;
      }
      bool same = true;
      const AttributeList is = F.getAttributes();
      same &= plain(C, was.attributes.getFnAttrs()) == plain(C, is.getFnAttrs());
      same &= plain(C, was.attributes.getRetAttrs()) == plain(C, is.getRetAttrs());
      for (unsigned k = 0; k < F.arg_size(); ++k) same &= plain(C, was.attributes.getParamAttrs(k)) == plain(C, is.getParamAttrs(k));
      if (!same) notes[name].flags |= Notes::Facts;
      for (auto &A : F.args())
        if (A.use_empty()) notes[name].unused.push_back(A.getArgNo());
      if (F.getReturnType()->isVoidTy()) continue;
      const Value *result = nullptr;
      bool one = true;
      for (auto &B : F)
        if (auto *R = dyn_cast<ReturnInst>(B.getTerminator())) one &= isa<Constant>(R->getReturnValue()) && (!result || result == R->getReturnValue()), result = R->getReturnValue();
      if (one) notes[name].flags |= Notes::Constant;
    }
  }
};

// LLVM reports each function that it puts into another one.
struct Watch : DiagnosticHandler {
  Recorder &recorder;
  Watch(Recorder &r) : recorder(r) {}
  bool isAnyRemarkEnabled(StringRef) const override { return recorder.inlining; }
  bool isAnyRemarkEnabled() const override { return recorder.inlining; }
  bool isPassedOptRemarkEnabled(StringRef) const override { return recorder.inlining; }
  bool handleDiagnostics(const DiagnosticInfo &DI) override {
    if (!recorder.inlining) return false;
    auto *R = dyn_cast<DiagnosticInfoOptimizationBase>(&DI);
    if (!R) return false;
    if (!isa<OptimizationRemark>(R)) return true;
    StringRef inside, around;
    for (auto &a : R->getArgs()) {
      if (a.Key == "Callee" && inside.empty()) inside = a.Val;
      if (a.Key == "Caller" && around.empty()) around = a.Val;
    }
    if (!inside.empty() && !around.empty()) {
      const unsigned f = recorder.notes.number(base(around));
      recorder.notes[base(inside)].inside_of.insert(f);
    }
    return true;
  }
};

// ---------------------------------------------------------------------------------------------
// What the last object has

struct Object {
  struct Symbol {
    uint64_t size = 0;
    bool local = false, writable = false;
  };
  StringMap<Symbol> symbols; // by the name in the source file
  StringSet<> copies;

  bool read(const string &data) {
    joining::Part p{data};
    if (!p.open()) return false;
    for (unsigned k = 1; k < p.symbol_count; ++k) {
      auto &y = p.symbols[k];
      if (y.st_shndx == ELF::SHN_UNDEF || y.st_shndx >= p.count) continue;
      if (y.getType() != ELF::STT_FUNC && y.getType() != ELF::STT_OBJECT && y.getType() != ELF::STT_TLS && y.getType() != ELF::STT_GNU_IFUNC) continue;
      StringRef name = p.text + y.st_name;
      if (is_copy(name)) copies.insert(base(name));
      else symbols[base(name)] = {y.st_size, y.getBinding() == ELF::STB_LOCAL, bool(p.sections[y.st_shndx].sh_flags & ELF::SHF_WRITE)};
    }
    return true;
  }
  const Symbol *find(StringRef name) const {
    auto it = symbols.find(name);
    return it == symbols.end() ? nullptr : &it->second;
  }
};

// ---------------------------------------------------------------------------------------------
// Which functions to compile

struct Plan {
  Module &M;
  const Notes &notes;
  const Object &old;
  const string suffix; // for what is local to the file
  const char *why = nullptr;

  StringSet<> reached; // functions, by name, whose machine code can differ
  vector<string> todo;
  SetVector<Function *> again; // those of them that this file defines
  SmallPtrSet<const GlobalValue *, 32> copies; // local things that the new code has for itself
  SmallPtrSet<const GlobalValue *, 32> seen, bare; // bare: only declared
  StringSet<> gone;                            // functions of the old object that would be out of date
  SmallPtrSet<const Function *, 16> startup;

  bool fail(const char *reason) { return why = reason, false; }
  static bool mine(const GlobalValue &G) { return !G.isDeclaration() && !G.hasLinkOnceLinkage() && !G.hasAvailableExternallyLinkage(); }
  static bool plain_constant(const GlobalVariable &V) { return V.isConstant() && V.hasGlobalUnnamedAddr(); }

  void reach(StringRef name) {
    if (reached.insert(name).second) todo.push_back(name.str());
  }
  // Every function that refers to something, also through constants and other variables.
  void reach_users(const Value &G) {
    SmallPtrSet<const Value *, 16> done;
    SmallVector<const Value *, 16> values{&G};
    while (!values.empty())
      for (const User *U : values.pop_back_val()->users()) {
        if (!done.insert(U).second) continue;
        if (auto *I = dyn_cast<Instruction>(U)) reach(I->getFunction()->getName());
        else if (auto *F = dyn_cast<Function>(U)) reach(F->getName());
        else if (auto *V = dyn_cast<GlobalValue>(U); !V || !V->getName().starts_with("llvm.")) values.push_back(U);
      }
  }
  // Whether code in the old object uses more of this function than its type, in a way that the new code may not fit.
  bool relied_on(const Function &F, const Notes::Entry *e) const {
    if (!Recorder::exact(F)) return false;
    if (F.hasLocalLinkage() && !old.find(F.getName())) return true;
    if (old.copies.contains(F.getName())) return true;
    if (!e) return false;
    if (e->flags & (Notes::Facts | Notes::Constant) || (F.hasLocalLinkage() && e->flags & Notes::Fitted)) return true;
    return any_of(e->unused, [&](unsigned k) { return k >= F.arg_size() || !F.getArg(k)->use_empty(); });
  }
  bool spread() {
    while (!todo.empty()) {
      const string name = std::move(todo.back());
      todo.pop_back();
      auto *e = notes.find(name);
      if (e)
        for (unsigned f : e->inside_of) reach(notes.names[f]);
      auto *G = M.getNamedValue(name);
      if (auto *A = dyn_cast_or_null<GlobalAlias>(G)) G = dyn_cast<GlobalValue>(A->getAliaseeObject());
      auto *F = dyn_cast_or_null<Function>(G);
      if (!F || !mine(*F)) {
        if (old.find(name)) gone.insert(name);
        // The optimizer can make variants of a function, with a longer name.
        if (size_t dot = StringRef(name).find('.', 1); !F && dot != string::npos)
          if (auto *O = M.getFunction(StringRef(name).substr(0, dot)); O && !O->isDeclaration()) reach(O->getName()), reach_users(*O);
        continue;
      }
      if (relied_on(*F, e)) reach_users(*F);
    }
    return true;
  }

  // Whether the initializer or the body refers to something that is local to the file.
  static bool uses_local(const User &U, SmallPtrSetImpl<const Value *> &done) {
    for (const Use &X : U.operands()) {
      auto *C = dyn_cast<Constant>(X.get());
      if (!C || isa<ConstantData>(C) || !done.insert(C).second) continue;
      if (auto *G = dyn_cast<GlobalValue>(C)) {
        if (!G->hasLocalLinkage()) continue;
        auto *V = dyn_cast<GlobalVariable>(G);
        if (!V || !plain_constant(*V) || (V->hasInitializer() && uses_local(*V, done))) return true;
      } else if (uses_local(*C, done)) return true;
    }
    return false;
  }
  static bool uses_local(const GlobalValue &G) {
    SmallPtrSet<const Value *, 16> done;
    if (auto *V = dyn_cast<GlobalVariable>(&G)) return V->hasInitializer() && uses_local(*V, done);
    if (auto *F = dyn_cast<Function>(&G))
      for (auto &I : instructions(*F))
        if (uses_local(I, done)) return true;
    return false;
  }

  // Looks at everything that the new code can use. Returns whether that reached more functions.
  bool settle(bool &more) {
    again.clear(), copies.clear(), seen.clear(), bare.clear();
    SmallVector<const GlobalValue *, 32> open;
    for (auto &F : M) {
      if (!mine(F)) continue;
      const bool there = old.find(F.getName());
      if (!(reached.contains(F.getName()) || (!there && !F.hasLocalLinkage()))) continue;
      if (startup.count(&F)) return fail("code that runs at the start");
      if (F.hasLocalLinkage() && !there) continue; // only if something uses it
      again.insert(&F), seen.insert(&F), open.push_back(&F);
    }
    auto visit = [&](const GlobalValue *G) {
      if (G->isDeclaration() || G->getName().starts_with("llvm.") || !seen.insert(G).second) return true;
      if (isa<GlobalIFunc>(G)) return fail("an indirect function");
      if (auto *A = dyn_cast<GlobalAlias>(G)) {
        if (A->hasLocalLinkage()) return fail("a local alias");
        return true;
      }
      if (G->hasLinkOnceLinkage() || G->hasAvailableExternallyLinkage()) return open.push_back(G), true;
      auto *there = old.find(G->getName());
      if (auto *F = dyn_cast<Function>(G)) {
        auto *e = notes.find(F->getName());
        if (F->hasLocalLinkage() && (!there || old.copies.contains(F->getName()) || (e && e->flags & Notes::Fitted))) {
          if (startup.count(F)) return fail("code that runs at the start");
          return copies.insert(F), open.push_back(F), true;
        }
        if (uses_local(*F)) bare.insert(F);
        else open.push_back(F);
        return true;
      }
      auto *V = cast<GlobalVariable>(G);
      if (!V->hasLocalLinkage()) {
        if (uses_local(*V)) bare.insert(V);
        return true;
      }
      if (plain_constant(*V) || (V->isConstant() && !there)) return copies.insert(V), open.push_back(V), true;
      if (V->isConstant()) {
        if (uses_local(*V)) bare.insert(V);
        return true;
      }
      auto *e = notes.find(V->getName());
      if (!there || (e && e->flags & Notes::Known)) {
        reach_users(*V);
        if (!todo.empty()) more = true;
      }
      if (!there) return copies.insert(V), open.push_back(V), true;
      if (!there->writable || there->size != M.getDataLayout().getTypeAllocSize(V->getValueType())) return fail("a variable that has changed");
      return bare.insert(V), true;
    };
    SmallPtrSet<const Constant *, 32> constants;
    while (!open.empty()) {
      SmallVector<const User *, 16> users;
      const GlobalValue *G = open.pop_back_val();
      auto look = [&](const User &U) {
        users.push_back(&U);
        while (!users.empty())
          for (const Use &X : users.pop_back_val()->operands()) {
            auto *C = dyn_cast<Constant>(X.get());
            if (!C || isa<ConstantData>(C)) continue;
            if (auto *O = dyn_cast<GlobalValue>(C)) {
              if (!visit(O)) return false;
            } else if (constants.insert(C).second) users.push_back(C);
          }
        return true;
      };
      if (!look(*G)) return false;
      if (auto *F = dyn_cast<Function>(G))
        for (auto &I : instructions(*F))
          if (!look(I)) return false;
    }
    return true;
  }

  // `edited` has the functions with new code.
  bool run(const vector<string> &edited) {
    if (!M.getModuleInlineAsm().empty()) return fail("assembler code");
    if (!M.ifunc_empty()) return fail("an indirect function");
    for (const char *name : {"llvm.global_ctors", "llvm.global_dtors"})
      if (auto *V = M.getNamedGlobal(name); V && V->hasInitializer())
        if (auto *all = dyn_cast<ConstantArray>(V->getInitializer()))
          for (auto &entry : all->operands())
            if (auto *F = dyn_cast<Function>(cast<ConstantStruct>(entry)->getOperand(1)->stripPointerCasts())) startup.insert(F);
    for (auto &F : M) {
      if (F.isPresplitCoroutine()) return fail("a coroutine");
      if (F.getName().starts_with("\1")) return fail("a function with a name for the assembler");
    }
    for (auto &name : edited) reach(name);
    for (bool more = true; more;) {
      more = false;
      if (!spread() || !settle(more)) return false;
    }
    return true;
  }

  // Leaves only these functions in the module.
  void reduce(size_t most) {
    static unsigned number = 0;
    for (const char *name : {"llvm.global_ctors", "llvm.global_dtors", "llvm.used", "llvm.compiler.used"})
      if (auto *V = M.getNamedGlobal(name)) V->eraseFromParent();
    for (auto &A : make_early_inc_range(M.aliases())) {
      if (A.hasLinkOnceLinkage()) continue;
      if (auto *F = dyn_cast<Function>(A.getAliaseeObject()); F && again.contains(F)) continue;
      GlobalValue *D;
      if (auto *T = dyn_cast<FunctionType>(A.getValueType())) D = Function::Create(T, GlobalValue::ExternalLinkage, A.getAddressSpace(), "", &M);
      else D = new GlobalVariable(M, A.getValueType(), false, GlobalValue::ExternalLinkage, nullptr, "", nullptr, A.getThreadLocalMode(), A.getAddressSpace());
      D->setVisibility(A.getVisibility()), D->setDSOLocal(A.isDSOLocal());
      D->takeName(&A), A.replaceAllUsesWith(D), A.eraseFromParent();
    }
    auto open_up = [&](GlobalValue &G) {
      G.setName(G.getName() + suffix), G.setLinkage(GlobalValue::ExternalLinkage), G.setVisibility(GlobalValue::HiddenVisibility);
    };
    for (auto &F : M) {
      if (!mine(F)) continue;
      const bool local = F.hasLocalLinkage(), compiled = again.contains(&F);
      if (copies.count(&F)) {
        F.setName(F.getName() + copy_mark + Twine(++number)), F.setComdat(nullptr);
        continue;
      }
      if (local) open_up(F);
      if (compiled) continue;
      if (!seen.count(&F) || bare.count(&F) || (F.getInstructionCount() > most && !F.hasFnAttribute(Attribute::AlwaysInline))) F.deleteBody();
      else F.setLinkage(GlobalValue::AvailableExternallyLinkage);
      F.setComdat(nullptr);
    }
    for (auto &V : M.globals()) {
      if (!mine(V) || V.getName().starts_with("llvm.") || copies.count(&V)) continue;
      if (V.hasLocalLinkage()) {
        if (!seen.count(&V)) {
          if (plain_constant(V)) continue; // the optimizer drops it
        }
        open_up(V);
      }
      if (!seen.count(&V) || bare.count(&V)) V.setInitializer(nullptr), V.setLinkage(GlobalValue::ExternalLinkage);
      else V.setLinkage(GlobalValue::AvailableExternallyLinkage);
      V.setComdat(nullptr);
    }
  }
};
} // namespace changed
