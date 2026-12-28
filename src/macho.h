// The symbols of Mach-O objects, for macOS programs. cwk.cpp reads ELF objects itself.
#pragma once
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "llvm/Object/MachO.h"

namespace macho {
struct Symbol {
  llvm::StringRef name; // without the underscore that Mach-O puts before it
  bool local, defined;
  bool shared; // a function that several objects can have, of which the linker keeps one
};

template <class F> void each_symbol(llvm::StringRef data, F &&f) {
  using namespace llvm::MachO;
  auto file = llvm::object::ObjectFile::createMachOObjectFile(llvm::MemoryBufferRef(data, ""));
  if (!file) return llvm::consumeError(file.takeError());
  auto &o = **file;
  if (!o.is64Bit()) return;
  for (auto &s : o.symbols()) {
    nlist_64 y = o.getSymbol64TableEntry(s.getRawDataRefImpl());
    if (y.n_type & N_STAB) continue; // for debuggers
    auto name = s.getName();
    if (!name) {
      llvm::consumeError(name.takeError());
      continue;
    }
    bool external = y.n_type & N_EXT;
    if (!name->consume_front("_") && !external) continue; // a label, or what remove() has left
    bool defined = (y.n_type & N_TYPE) != N_UNDF || y.n_value; // with a size, it is common
    bool code = false;
    if ((y.n_type & N_TYPE) == N_SECT) {
      if (auto section = s.getSection()) code = *section != o.section_end() && (*section)->isText();
      else llvm::consumeError(section.takeError());
    }
    f(Symbol{*name, !external, defined, external && code && (y.n_desc & N_WEAK_DEF)});
  }
}

// Takes functions and variables out of an object, so that the linker uses the ones in another one. The old ones stay
// under a local name that nothing uses, with their unwind information. What used them in this object gets an undefined
// symbol. The new symbol table goes to the end of the file.
inline bool remove(std::string &data, const std::set<std::string> &names) {
  using namespace llvm::MachO;
  auto *header = reinterpret_cast<mach_header_64 *>(data.data());
  if (data.size() < sizeof *header || header->magic != MH_MAGIC_64) return false;
  symtab_command *table = nullptr;
  dysymtab_command *parts = nullptr;
  std::vector<section_64 *> sections;
  char *p = data.data() + sizeof *header;
  for (uint32_t n = 0; n < header->ncmds; ++n) {
    auto *c = reinterpret_cast<load_command *>(p);
    if (c->cmd == LC_SYMTAB) table = reinterpret_cast<symtab_command *>(c);
    if (c->cmd == LC_DYSYMTAB) parts = reinterpret_cast<dysymtab_command *>(c);
    if (c->cmd == LC_SEGMENT_64) {
      auto *segment = reinterpret_cast<segment_command_64 *>(c);
      for (uint32_t k = 0; k < segment->nsects; ++k) sections.push_back(reinterpret_cast<section_64 *>(segment + 1) + k);
    }
    p += c->cmdsize;
  }
  if (!table || !parts) return false;

  // The table has local symbols first, then the defined ones, then the undefined ones.
  std::vector<nlist_64> kinds[3];
  struct Place {
    int kind;
    size_t at;
    size_t index(const std::vector<nlist_64> *kinds) const { return (kind > 0 ? kinds[0].size() : 0) + (kind > 1 ? kinds[1].size() : 0) + at; }
  };
  std::vector<Place> old, used; // where the symbol is now, and the one for those that use it
  auto add = [&](int kind, const nlist_64 &y) { return kinds[kind].push_back(y), Place{kind, kinds[kind].size() - 1}; };
  auto *symbols = reinterpret_cast<const nlist_64 *>(data.data() + table->symoff);
  const char *text = data.data() + table->stroff;
  for (uint32_t n = 0; n < table->nsyms; ++n) {
    nlist_64 y = symbols[n];
    const char *name = text + y.n_strx;
    bool external = !(y.n_type & N_STAB) && y.n_type & N_EXT, defined = (y.n_type & N_TYPE) != N_UNDF;
    if (external && defined && names.count(*name == '_' ? name + 1 : name)) {
      nlist_64 undefined{y.n_strx, N_UNDF | N_EXT, 0, 0, 0};
      y.n_type &= ~(N_EXT | N_PEXT), y.n_desc &= ~(N_WEAK_DEF | N_WEAK_REF);
      ++y.n_strx; // the name without its first letter, which each_symbol leaves out
      old.push_back(add(0, y)), used.push_back(add(2, undefined));
    } else {
      old.push_back(add(!external ? 0 : defined ? 1 : 2, y)), used.push_back(old.back());
    }
  }

  for (section_64 *s : sections) {
    llvm::StringRef name(s->sectname, strnlen(s->sectname, sizeof s->sectname));
    bool about = s->flags & S_ATTR_DEBUG || name == "__eh_frame" || name == "__compact_unwind"; // it describes the old code
    auto *relocations = reinterpret_cast<any_relocation_info *>(data.data() + s->reloff);
    for (uint32_t k = 0; k < s->nreloc; ++k) {
      uint32_t &word = relocations[k].r_word1;
      if (!(word >> 27 & 1)) continue; // the number of a section
      word = (word & ~0xffffffu) | uint32_t((about ? old : used)[word & 0xffffff].index(kinds));
    }
  }
  auto *indirect = reinterpret_cast<uint32_t *>(data.data() + parts->indirectsymoff);
  for (uint32_t k = 0; k < parts->nindirectsyms; ++k)
    if (!(indirect[k] & (INDIRECT_SYMBOL_LOCAL | INDIRECT_SYMBOL_ABS))) indirect[k] = used[indirect[k]].index(kinds);

  size_t end = llvm::alignTo(data.size(), 8);
  parts->ilocalsym = 0, parts->nlocalsym = kinds[0].size();
  parts->iextdefsym = parts->nlocalsym, parts->nextdefsym = kinds[1].size();
  parts->iundefsym = parts->iextdefsym + parts->nextdefsym, parts->nundefsym = kinds[2].size();
  table->symoff = end, table->nsyms = parts->iundefsym + parts->nundefsym;
  data.resize(end);
  for (auto &kind : kinds) data.append(reinterpret_cast<const char *>(kind.data()), kind.size() * sizeof(nlist_64));
  return true;
}
} // namespace macho
