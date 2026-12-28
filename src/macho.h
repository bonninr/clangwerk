// The symbols of Mach-O objects, for macOS programs. cwk.cpp reads ELF objects itself.
#pragma once
#include <set>
#include <string>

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
    name->consume_front("_");
    bool external = y.n_type & N_EXT, defined = (y.n_type & N_TYPE) != N_UNDF || y.n_value; // with a size, it is common
    bool code = false;
    if ((y.n_type & N_TYPE) == N_SECT) {
      if (auto section = s.getSection()) code = *section != o.section_end() && (*section)->isText();
      else llvm::consumeError(section.takeError());
    }
    f(Symbol{*name, !external, defined, external && code && (y.n_desc & N_WEAK_DEF)});
  }
}

// Takes functions out of an object. Not done yet, so the file compiles again instead.
inline bool remove(std::string &, const std::set<std::string> &) { return false; }
} // namespace macho
