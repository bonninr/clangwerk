// Compiling only the functions of a file whose bodies changed.
//
// The object of the last whole compile stays. The new code of a changed function goes into a second, small object
// under a new name, and the old code of the function starts with a jump to it. Everything else in the program keeps
// referring to the old place, so addresses, variables and start-up code stay what they are. The server compiles the
// whole file again after the answer, and then the object is again exactly what the compiler makes of the file.
//
// Everything here gives up, by returning false or nothing, as soon as something is out of the ordinary. The whole
// file is then compiled at once.
#pragma once

#include <algorithm>
#include <array>
#include <cstring>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "clang/Basic/LangOptions.h"
#include "clang/Lex/Lexer.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/BinaryFormat/ELF.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/Module.h"
#include "llvm/Support/Endian.h"

namespace part {
using std::string;
using std::vector;

// A place where two versions of a text differ, as offsets into both.
struct Hunk {
  unsigned begin, end;         // in the new text
  unsigned old_begin, old_end; // in the old text
};

// What a function definition consists of after its parameters: the initializers of a constructor, and the body.
struct Range {
  unsigned begin, open, close; // the colon or the opening brace, the opening and the closing brace
};

inline vector<std::pair<clang::tok::TokenKind, llvm::StringRef>> tokens(llvm::StringRef text, const clang::LangOptions &options) {
  string copy = text.str(); // the lexer wants a zero at the end
  clang::Lexer lexer(clang::SourceLocation(), options, copy.c_str(), copy.c_str(), copy.c_str() + copy.size());
  vector<std::pair<clang::tok::TokenKind, llvm::StringRef>> all;
  for (clang::Token t;;) {
    lexer.LexFromRawLexer(t);
    if (t.is(clang::tok::eof)) return all;
    size_t end = lexer.getBufferLocation() - copy.c_str();
    all.push_back({t.getKind(), text.slice(end - t.getLength(), end)});
  }
}

// The differences between two texts, line by line. Those that only touch comments and space are left out, and go to `all`
// with the others. Nothing if a preprocessor line changed, or if the end of a comment did.
inline std::optional<vector<Hunk>> compare(llvm::StringRef was, llvm::StringRef is, const clang::LangOptions &options, vector<Hunk> *all = nullptr) {
  auto lines = [](llvm::StringRef text) {
    vector<llvm::StringRef> all;
    while (!text.empty()) {
      size_t n = std::min(text.find('\n'), text.size() - 1) + 1;
      all.push_back(text.take_front(n));
      text = text.drop_front(n);
    }
    return all;
  };
  vector<llvm::StringRef> a = lines(was), b = lines(is);
  size_t first = 0, last = 0;
  while (first < a.size() && first < b.size() && a[first] == b[first]) ++first;
  while (last < a.size() - first && last < b.size() - first && a[a.size() - 1 - last] == b[b.size() - 1 - last]) ++last;
  size_t n = a.size() - first - last, m = b.size() - first - last;
  vector<std::array<size_t, 4>> parts; // lines of b, lines of a
  if (n * m == 0 || n * m > 4000000) {
    if (n + m) parts.push_back({first, first + m, first, first + n});
  } else {
    // The longest common subsequence, from the end, so that it can be read from the start.
    vector<unsigned> length((n + 1) * (m + 1));
    auto at = [&](size_t i, size_t j) -> unsigned & { return length[i * (m + 1) + j]; };
    for (size_t i = n; i-- > 0;)
      for (size_t j = m; j-- > 0;)
        at(i, j) = a[first + i] == b[first + j] ? at(i + 1, j + 1) + 1 : std::max(at(i + 1, j), at(i, j + 1));
    for (size_t i = 0, j = 0; i < n || j < m;) {
      if (i < n && j < m && a[first + i] == b[first + j]) {
        ++i, ++j;
        continue;
      }
      size_t i0 = i, j0 = j;
      while ((i < n || j < m) && !(i < n && j < m && a[first + i] == b[first + j]))
        if (j == m || (i < n && at(i + 1, j) >= at(i, j + 1))) ++i;
        else ++j;
      parts.push_back({first + j0, first + j, first + i0, first + i});
    }
  }
  // As many lines as before: probably each one changed, perhaps in different functions.
  for (size_t k = 0; k < parts.size(); ++k)
    if (auto [b0, b1, a0, a1] = parts[k]; b1 - b0 == a1 - a0 && b1 - b0 > 1) {
      parts[k] = {b0, b0 + 1, a0, a0 + 1};
      parts.insert(parts.begin() + k + 1, {b0 + 1, b1, a0 + 1, a1});
    }
  auto offset = [](llvm::StringRef text, const vector<llvm::StringRef> &l, size_t i) -> unsigned { return i < l.size() ? l[i].data() - text.data() : text.size(); };
  vector<Hunk> hunks;
  for (auto [b0, b1, a0, a1] : parts) {
    Hunk h{offset(is, b, b0), offset(is, b, b1), offset(was, a, a0), offset(was, a, a1)};
    llvm::StringRef before = is.take_front(h.begin).rtrim("\r\n"), now = is.slice(h.begin, h.end), then = was.slice(h.old_begin, h.old_end);
    if (before.ends_with("\\") || now.rtrim("\r\n").ends_with("\\") || then.rtrim("\r\n").ends_with("\\")) return std::nullopt;
    auto open = [](llvm::StringRef text) { // a comment that goes on
      const size_t last = text.rfind("/*");
      return last != text.npos && text.find("*/", last + 2) == text.npos;
    };
    if (open(now) || open(then)) return std::nullopt;
    Hunk trimmed = h;
    while (trimmed.begin < trimmed.end && trimmed.old_begin < trimmed.old_end && is[trimmed.begin] == was[trimmed.old_begin]) ++trimmed.begin, ++trimmed.old_begin;
    while (trimmed.begin < trimmed.end && trimmed.old_begin < trimmed.old_end && is[trimmed.end - 1] == was[trimmed.old_end - 1]) --trimmed.end, --trimmed.old_end;
    if (all) all->push_back(trimmed);
    auto x = tokens(now, options), y = tokens(then, options);
    if (x == y) continue;
    for (auto &words : {x, y})
      for (auto &[kind, text] : words)
        if (kind == clang::tok::hash || kind == clang::tok::hashhash) return std::nullopt;
    if (now.contains("R\"") || then.contains("R\"") || now.contains("*/") || then.contains("*/") || now.contains("/*") || then.contains("/*")) return std::nullopt;
    hunks.push_back(trimmed);
  }
  return hunks;
}

// Where an offset of the new text, outside of all differences, is in the old one.
inline unsigned old_offset(const vector<Hunk> &hunks, unsigned at) {
  for (size_t i = hunks.size(); i-- > 0;)
    if (hunks[i].end <= at) return at - hunks[i].end + hunks[i].old_end;
  return at;
}

// The other way round. Nothing if it is inside of a difference.
inline std::optional<unsigned> new_offset(const vector<Hunk> &hunks, unsigned at) {
  for (size_t i = hunks.size(); i-- > 0;)
    if (hunks[i].old_end <= at) return at - hunks[i].old_end + hunks[i].end;
    else if (hunks[i].old_begin <= at) return std::nullopt;
  return at;
}

// Reads on from the end of the parameters of a function to the end of its body. The text ends with a zero.
inline std::optional<Range> definition(llvm::StringRef text, unsigned from, const clang::LangOptions &options) {
  using namespace clang;
  Lexer lexer(SourceLocation(), options, text.data(), text.data() + from, text.data() + text.size());
  Token t;
  unsigned at = 0;
  auto next = [&] {
    lexer.LexFromRawLexer(t);
    at = lexer.getBufferLocation() - text.data() - t.getLength();
    return !t.isOneOf(tok::eof, tok::semi, tok::equal, tok::hash);
  };
  auto closing = [&](tok::TokenKind open, tok::TokenKind close) { // from an opening to its closing token
    for (int depth = 1; depth;) {
      lexer.LexFromRawLexer(t);
      at = lexer.getBufferLocation() - text.data() - t.getLength();
      if (t.is(tok::eof)) return false;
      depth += t.is(open), depth -= t.is(close);
    }
    return true;
  };
  Range r{};
  bool initializers = false, name = false; // name: what follows an opening brace belongs to an initializer
  while (next()) {
    if (t.is(tok::l_paren)) {
      if (!closing(tok::l_paren, tok::r_paren)) return std::nullopt;
      name = false;
    } else if (t.is(tok::l_brace) && name) {
      if (!closing(tok::l_brace, tok::r_brace)) return std::nullopt;
      name = false;
    } else if (t.is(tok::l_brace)) {
      r.open = at;
      if (!initializers) r.begin = at;
      if (!closing(tok::l_brace, tok::r_brace)) return std::nullopt;
      r.close = at;
      return r;
    } else if (t.is(tok::colon) && !initializers) {
      initializers = true, r.begin = at;
    } else if (initializers && t.isOneOf(tok::raw_identifier, tok::greater)) {
      name = true;
    } else if (t.is(tok::raw_identifier) && t.getRawIdentifier() == "try") {
      return std::nullopt;
    }
  }
  return std::nullopt;
}

// An object file that gets more symbols and references. New content goes to the end of the file.
class Object {
  string data;
  size_t count = 0, symbols = 0, extended = 0; // sections: how many, the symbol table, its table of large section numbers
  string more_symbols, more_names, more_extended;
  std::unordered_map<size_t, string> more_references; // by the section that they are in
  std::unordered_map<size_t, size_t> references;      // the section with the references of a section

  llvm::ELF::Elf64_Shdr *sections() { return reinterpret_cast<llvm::ELF::Elf64_Shdr *>(data.data() + reinterpret_cast<llvm::ELF::Elf64_Ehdr *>(data.data())->e_shoff); }
  llvm::ELF::Elf64_Sym *symbol(size_t i) { return reinterpret_cast<llvm::ELF::Elf64_Sym *>(data.data() + sections()[symbols].sh_offset) + i; }
  size_t section_of(size_t i) {
    unsigned n = symbol(i)->st_shndx;
    return n == llvm::ELF::SHN_XINDEX && extended ? reinterpret_cast<uint32_t *>(data.data() + sections()[extended].sh_offset)[i] : n;
  }
  size_t symbol_count() { return sections()[symbols].sh_size / sizeof(llvm::ELF::Elf64_Sym); }

  size_t add(llvm::ELF::Elf64_Sym y, const string &name, uint32_t section) {
    y.st_name = sections()[sections()[symbols].sh_link].sh_size + more_names.size();
    more_names.append(name.c_str(), name.size() + 1);
    more_symbols.append(reinterpret_cast<char *>(&y), sizeof y);
    more_extended.append(reinterpret_cast<char *>(&section), sizeof section);
    return symbol_count() + more_symbols.size() / sizeof y - 1;
  }
  void append(size_t section, const string &more) {
    if (more.empty()) return;
    auto old = sections()[section];
    data.resize(llvm::alignTo(data.size(), 16));
    size_t at = data.size();
    data.reserve(at + old.sh_size + more.size());
    data.append(data, old.sh_offset, old.sh_size);
    data += more;
    sections()[section].sh_offset = at, sections()[section].sh_size = old.sh_size + more.size();
  }

public:
  struct Symbol {
    size_t index;
    bool local, repeated; // repeated: several local symbols have this name
  };
  llvm::StringMap<Symbol> defined;

  bool read(string text) {
    using namespace llvm::ELF;
    data = std::move(text);
    if (data.size() < sizeof(Elf64_Ehdr) || !llvm::StringRef(data).starts_with(ElfMagic)) return false;
    count = reinterpret_cast<Elf64_Ehdr *>(data.data())->e_shnum;
    if (!count) count = sections()[0].sh_size;
    for (size_t i = 0; i < count; ++i) {
      auto &s = sections()[i];
      if (s.sh_type == SHT_SYMTAB) symbols = i;
      if (s.sh_type == SHT_SYMTAB_SHNDX) extended = i;
      if (s.sh_type == SHT_RELA) references[s.sh_info] = i;
    }
    if (!symbols) return false;
    const char *names = data.data() + sections()[sections()[symbols].sh_link].sh_offset;
    for (size_t i = 1, n = symbol_count(); i < n; ++i) {
      auto *y = symbol(i);
      if (y->st_shndx == SHN_UNDEF || y->getType() == STT_SECTION || y->getType() == STT_FILE || !y->st_name) continue;
      bool local = y->getBinding() == STB_LOCAL;
      auto [it, fresh] = defined.try_emplace(names + y->st_name, Symbol{i, local, false});
      if (!fresh && it->second.local) it->second = {i, local, local};
    }
    return true;
  }

  bool has(llvm::StringRef name) const { return defined.count(name); }
  bool has_local(llvm::StringRef name) const {
    auto it = defined.find(name);
    return it != defined.end() && it->second.local;
  }
  bool has_global(llvm::StringRef name) const { return has(name) && !has_local(name); }
  bool repeats(llvm::StringRef name) const {
    auto it = defined.find(name);
    return it != defined.end() && it->second.repeated;
  }

  // Gives a local symbol a second name that other objects can use.
  void publish(llvm::StringRef name, const string &as) {
    size_t i = defined.find(name)->second.index;
    auto y = *symbol(i);
    y.setBinding(llvm::ELF::STB_GLOBAL);
    y.st_other = llvm::ELF::STV_HIDDEN;
    add(y, as, y.st_shndx == llvm::ELF::SHN_XINDEX ? section_of(i) : 0);
  }

  // Has a function start with a jump to another one, which is in another object. x86-64 and arm64.
  bool redirect(llvm::StringRef name, const string &to) {
    using namespace llvm::ELF;
    size_t i = defined.find(name)->second.index, section = section_of(i);
    auto y = *symbol(i);
    auto r = references.find(section);
    if (y.getType() != STT_FUNC || section >= count || r == references.end()) return false;
    auto &s = sections()[section];
    if (!(s.sh_flags & SHF_EXECINSTR) || y.st_value + y.st_size > s.sh_size) return false;
    char *start = data.data() + s.sh_offset + y.st_value;
    bool arm = reinterpret_cast<Elf64_Ehdr *>(data.data())->e_machine == EM_AARCH64;
    // An arm64 function may start with a landing pad for indirect calls (bti c, paciasp, pacibsp), which stays. paciasp
    // and pacibsp also sign the return address, which the new code does itself, so a plain "bti c" takes their place.
    size_t pad = 0;
    if (arm && y.st_size >= 4) {
      uint32_t first = llvm::support::endian::read32le(start);
      if (first == 0xd503245f || first == 0xd50324df || first == 0xd503233f || first == 0xd503237f) pad = 4;
    }
    size_t length = arm ? pad + 4 : 5;
    if (y.st_size < length) return false;
    memcpy(start, !arm ? "\xe9\0\0\0\0" : pad ? "\x5f\x24\x03\xd5\0\0\0\x14" : "\0\0\0\x14", length); // jmp, or b
    auto *all = reinterpret_cast<Elf64_Rela *>(data.data() + sections()[r->second].sh_offset);
    for (size_t k = 0; k < sections()[r->second].sh_size / sizeof *all; ++k)
      if (all[k].r_offset >= y.st_value && all[k].r_offset < y.st_value + length) all[k].r_info = 0, all[k].r_addend = 0;
    Elf64_Sym target{};
    target.setBindingAndType(STB_GLOBAL, STT_NOTYPE);
    Elf64_Rela jump{};
    jump.r_offset = y.st_value + (arm ? pad : 1), jump.r_addend = arm ? 0 : -4;
    jump.setSymbolAndType(add(target, to, 0), arm ? R_AARCH64_JUMP26 : R_X86_64_PLT32);
    more_references[r->second].append(reinterpret_cast<char *>(&jump), sizeof jump);
    return true;
  }

  string &write() {
    if (extended) append(extended, more_extended);
    append(sections()[symbols].sh_link, more_names);
    append(symbols, more_symbols);
    for (auto &[section, more] : more_references) append(section, more);
    return data;
  }
};

// Changes the module with the new code of the changed functions so that it goes with the old object, and that object
// so that it goes with the module. `changed` has the linker names of the functions, `id` tells files apart.
struct Fit {
  llvm::Module &M;
  Object &old;
  const string id;
  llvm::StringMap<bool> &changed;
  const llvm::StringMap<string> &twins; // functions that are the same as another one, which the old object may have
  const char *why = nullptr; // it does not work
  llvm::StringMap<bool> published;

  // The name of something in the old object that is not visible outside.
  string outside(llvm::StringRef name) {
    string as = "cwk.old." + id + "." + name.str();
    if (old.repeats(name)) why = "a name that is there twice";
    if (name.contains("$_")) why = "a lambda outside of the changed functions";
    if (!why && published.try_emplace(name, true).second) old.publish(name, as);
    return as;
  }
  static bool inside(llvm::StringRef name) { return name.starts_with("_ZL") || name.contains("_GLOBAL__N_"); }

  static bool in_function(llvm::StringRef name) { return name.starts_with("_ZZ") || name.starts_with("_ZGVZ"); }
  // Whether a static variable belongs to a changed function.
  bool belongs(llvm::StringRef name) {
    if (!in_function(name)) return false;
    return std::any_of(changed.begin(), changed.end(), [&](auto &c) {
      llvm::StringRef function = c.first();
      return name.contains("Z" + (function.consume_front("_Z") ? function.str() : std::to_string(function.size()) + function.str()) + "E");
    });
  }

  // The functions that initialize a variable at the start of the program.
  static void initializers(llvm::Value *V, llvm::SmallPtrSetImpl<llvm::Function *> &all, llvm::SmallPtrSetImpl<llvm::Value *> &seen) {
    for (llvm::User *U : V->users()) {
      if (!seen.insert(U).second) continue;
      if (auto *I = llvm::dyn_cast<llvm::Instruction>(U)) {
        if (I->getFunction()->getName().starts_with("__cxx_global_var_init")) all.insert(I->getFunction());
      } else if (llvm::isa<llvm::Constant>(U) && !llvm::isa<llvm::GlobalValue>(U)) {
        initializers(U, all, seen);
      }
    }
  }

  void functions() {
    for (auto &A : llvm::make_early_inc_range(M.aliases())) { // a constructor that is the same as another one
      string name = A.getName().str();
      if (!old.has(name)) continue;
      auto *type = llvm::dyn_cast<llvm::FunctionType>(A.getValueType());
      if (!type) return void(why = "an alias");
      A.setName("");
      auto *D = llvm::Function::Create(type, llvm::GlobalValue::ExternalLinkage, name, M);
      A.replaceAllUsesWith(D);
      A.eraseFromParent();
    }
    for (auto &F : llvm::make_early_inc_range(M.functions())) {
      string name = F.getName().str();
      if (F.isDeclaration()) continue;
      if (!changed.count(name)) {
        if (F.hasExternalLinkage() && old.has_global(name)) F.deleteBody(), F.setComdat(nullptr);
        continue;
      }
      changed[name] = true;
      if (!old.has(name)) continue; // nobody used it so far
      for (auto &B : F)
        if (B.hasAddressTaken()) return void(why = "a computed goto");
      if (old.repeats(name)) return void(why = "a function that is there twice");
      auto *D = llvm::Function::Create(F.getFunctionType(), llvm::GlobalValue::ExternalLinkage, "", M);
      D->copyAttributesFrom(&F);
      if (D->hasPersonalityFn()) D->setPersonalityFn(nullptr);
      F.replaceAllUsesWith(D);
      string made = "cwk.new." + id + "." + name;
      F.setName(made);
      F.setLinkage(llvm::GlobalValue::ExternalLinkage);
      F.setVisibility(llvm::GlobalValue::HiddenVisibility);
      F.setComdat(nullptr);
      D->setName(name);
      if (D->use_empty()) D->eraseFromParent();
      if (!old.redirect(name, made)) return void(why = "a function without references");
    }
  }

  void variables() {
    llvm::SmallPtrSet<llvm::Function *, 32> done; // initializers of variables that the old object has
    for (auto &V : llvm::make_early_inc_range(M.globals())) {
      string name = V.getName().str();
      if (name == "llvm.used" || name == "llvm.compiler.used") {
        V.eraseFromParent();
        continue;
      }
      if (V.isDeclaration() || !V.hasName() || V.hasPrivateLinkage() || llvm::StringRef(name).starts_with("llvm.")) continue;
      if (belongs(name)) {
        V.setComdat(nullptr);
        V.setLinkage(llvm::GlobalValue::InternalLinkage);
        V.setVisibility(llvm::GlobalValue::DefaultVisibility);
        continue;
      }
      // Lambdas have numbers that depend on what else is compiled. What describes one of a changed function is new.
      bool local = V.hasLocalLinkage();
      if (local && !in_function(name) && llvm::StringRef(name).contains("$_")) continue;
      if (local ? !old.has_local(name) : !V.hasExternalLinkage() || !old.has_global(name)) continue;
      if (V.isThreadLocal()) return void(why = "a variable of each thread");
      llvm::SmallPtrSet<llvm::Value *, 32> seen;
      initializers(&V, done, seen);
      V.setInitializer(nullptr);
      V.setComdat(nullptr);
      V.setLinkage(llvm::GlobalValue::ExternalLinkage);
      if (local) V.setName(outside(name));
      if (V.use_empty()) V.eraseFromParent();
    }
    for (auto *F : done) {
      for (auto *U : llvm::make_early_inc_range(F->users())) {
        auto *C = llvm::dyn_cast<llvm::CallInst>(U);
        if (!C) return void(why = "start-up code");
        C->eraseFromParent();
      }
      F->eraseFromParent();
    }
  }

  void declarations() {
    auto one = [&](llvm::GlobalValue &G) {
      string name = G.getName().str();
      if (!G.isDeclaration() || G.use_empty() || llvm::StringRef(name).starts_with("llvm.") || llvm::StringRef(name).starts_with("cwk.")) return;
      if (auto twin = twins.find(name); twin != twins.end() && !old.has(name) && old.has(twin->second)) {
        name = twin->second;
        if (auto *other = M.getNamedValue(name)) return G.replaceAllUsesWith(other);
        G.setName(name);
      }
      if (old.has_local(name)) G.setName(outside(name));
      else if (inside(name) && !old.has(name)) why = "a function that nobody used so far";
    };
    for (auto &F : M.functions()) one(F);
    for (auto &V : M.globals()) one(V);
  }

  bool run() {
    functions();
    if (!why) variables();
    if (!why) declarations();
    return !why;
  }
};

// Several compilers can compile one large file together, each a share of its functions. This changes the module of one of
// them so that it goes with the others. What only this file sees gets a name that is visible outside but belongs to the
// file, and what more than one share has becomes weak, so that the linker takes one. The first share has the variables
// that start-up code sets.
struct Share {
  llvm::Module &M;
  const bool first;
  const string id;                         // tells files apart
  const llvm::StringMap<bool> &own;        // the linker names of the functions of this share
  const llvm::StringMap<string> &twins;    // see Fit
  const llvm::StringMap<bool> &hidden;     // names from this file that only it sees
  const llvm::StringMap<bool> &computed;   // variables that start-up code sets
  const char *why = nullptr;
  vector<llvm::GlobalValue *> replaced;

  string outside(llvm::StringRef name) const { return name.str() + ".cwk" + id; }
  // Such a name depends on what else the compiler has seen.
  static bool numbered(llvm::StringRef name) {
    size_t dot = name.rfind('.');
    return name.contains("$_") || (dot != name.npos && dot + 1 < name.size() && name.find_first_not_of("0123456789", dot + 1) == name.npos);
  }
  // Whether something is inside a function of this share.
  bool belongs(llvm::StringRef name) const {
    for (size_t at = name.find('Z', 2); at != name.npos; at = name.find('Z', at + 1)) {
      for (size_t end = name.find('E', at); end != name.npos; end = name.find('E', end + 1)) {
        llvm::StringRef function = name.slice(at + 1, end);
        if (own.count(("_Z" + function).str()) || own.count(function.ltrim("0123456789"))) return true;
      }
    }
    return false;
  }

  // Start-up code that sets a variable of the first share. Variables that any file may have come with a guard.
  void startup() {
    for (auto &F : llvm::make_early_inc_range(M.functions())) {
      if (!F.getName().starts_with("__cxx_global_var_init")) continue;
      bool guarded = false;
      for (auto &B : F)
        for (auto &I : B)
          for (llvm::Value *V : I.operands())
            if (auto *G = llvm::dyn_cast<llvm::GlobalVariable>(V)) guarded |= G->getName().starts_with("_ZGV") && !G->getName().starts_with("_ZGVZ");
      if (guarded) continue;
      for (auto *U : llvm::make_early_inc_range(F.users())) {
        auto *C = llvm::dyn_cast<llvm::CallInst>(U);
        if (!C) return void(why = "start-up code");
        C->eraseFromParent();
      }
      F.eraseFromParent();
    }
    for (auto &V : llvm::make_early_inc_range(M.globals())) {
      if (V.isDeclaration() || !computed.count(V.getName()) || (!V.hasLocalLinkage() && !V.hasExternalLinkage())) continue;
      if (V.isThreadLocal()) return void(why = "a variable of each thread");
      if (numbered(V.getName())) return void(why = "a variable without a name of its own");
      string name = V.getName().str();
      bool local = V.hasLocalLinkage();
      V.setInitializer(nullptr);
      V.setComdat(nullptr);
      V.setLinkage(llvm::GlobalValue::ExternalLinkage);
      if (local) V.setName(outside(name)), V.setVisibility(llvm::GlobalValue::HiddenVisibility);
      if (V.use_empty()) V.eraseFromParent();
    }
  }

  void one(llvm::GlobalValue &G) {
    string name = G.getName().str();
    llvm::StringRef n = name;
    if (name.empty() || n.starts_with("llvm.") || G.hasPrivateLinkage()) return;
    if (G.isDeclaration()) {
      if (G.use_empty() || n.contains(".cwk")) return;
      bool internal = hidden.count(name) || n.contains("_GLOBAL__N_");
      if (auto twin = twins.find(name); twin != twins.end()) name = twin->second;
      if (internal && numbered(name)) return void(why = "a function without a name of its own");
      if (internal) name = outside(name), G.setVisibility(llvm::GlobalValue::HiddenVisibility);
      if (name == n) return;
      if (auto *other = M.getNamedValue(name)) return G.replaceAllUsesWith(other);
      return G.setName(name);
    }
    auto weaken = [&] {
      G.setLinkage(llvm::GlobalValue::WeakODRLinkage);
    };
    if (G.hasLocalLinkage()) {
      if (!n.starts_with("_Z") || numbered(n)) {
        auto *V = llvm::dyn_cast<llvm::GlobalVariable>(&G);
        if (!first && V && (!V->isConstant() || n.starts_with("_ZTI")) && !belongs(n)) why = "a variable without a name of its own";
        return;
      }
      if (auto *other = M.getNamedValue(outside(n))) { // so far it was only declared
        if (!other->isDeclaration()) return void(why = "a name that is there twice");
        other->replaceAllUsesWith(&G);
        other->setName("");
        replaced.push_back(other);
      }
      G.setName(outside(n));
      if (auto *O = llvm::dyn_cast<llvm::GlobalObject>(&G)) O->setComdat(nullptr);
      weaken();
      G.setVisibility(llvm::GlobalValue::HiddenVisibility);
    } else if (G.hasExternalLinkage() && !own.count(name) && !computed.count(name)) {
      weaken();
    }
  }

  bool run() {
    for (const char *name : {"llvm.used", "llvm.compiler.used"})
      if (auto *V = M.getNamedGlobal(name)) V->eraseFromParent();
    if (!first) startup();
    for (auto &A : llvm::make_early_inc_range(M.aliases())) if (!why) one(A);
    for (auto &F : llvm::make_early_inc_range(M.functions())) if (!why) one(F);
    for (auto &V : llvm::make_early_inc_range(M.globals())) if (!why) one(V);
    for (auto *G : replaced) G->eraseFromParent();
    return !why;
  }
};
} // namespace part
