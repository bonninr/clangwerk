// The symbols of COFF objects, for Windows programs. cwk.cpp reads ELF objects itself.
#pragma once
#include <map>
#include <set>
#include <string>
#include <vector>

#include "llvm/Object/COFF.h"

namespace coff {
using llvm::object::coff_aux_section_definition;
using llvm::object::coff_section;
using llvm::object::COFFObjectFile;
using llvm::object::COFFSymbolRef;

struct Symbol {
  llvm::StringRef name;
  bool local, defined;
  bool shared; // a function that several objects can have, of which the linker keeps one
  int section;
  COFFSymbolRef raw;
};

inline std::unique_ptr<COFFObjectFile> open(llvm::StringRef data) {
  auto file = COFFObjectFile::create(llvm::MemoryBufferRef(data, ""));
  if (!file) return llvm::consumeError(file.takeError()), nullptr;
  return std::move(*file);
}

template <class F> void each_symbol(const COFFObjectFile &o, F &&f) {
  using namespace llvm::COFF;
  std::set<int> any; // sections of which the linker keeps one of each name
  for (uint32_t i = 0, aux = 0; i < o.getNumberOfSymbols(); i += 1 + aux) {
    auto s = o.getSymbol(i);
    if (!s) return llvm::consumeError(s.takeError());
    aux = s->getNumberOfAuxSymbols();
    int section = s->getSectionNumber();
    if (s->isSectionDefinition() && aux) { // comes before the symbols of the section
      auto *d = reinterpret_cast<const coff_aux_section_definition *>(static_cast<const char *>(s->getRawPtr()) + o.getSymbolTableEntrySize());
      if (d->Selection == IMAGE_COMDAT_SELECT_ANY) any.insert(section);
    }
    auto name = o.getSymbolName(*s);
    if (!name) {
      llvm::consumeError(name.takeError());
      continue;
    }
    bool external = s->isExternal() || s->isWeakExternal();
    bool defined = section > 0 || s->isCommon();
    bool shared = s->isExternal() && s->getComplexType() == IMAGE_SYM_DTYPE_FUNCTION && any.count(section);
    f(Symbol{*name, !external, defined, shared, section, *s});
  }
}

// Takes the definitions of these functions out of an object, so that the linker uses those in another one. Their code
// stays as bytes that nothing uses, as with ELF. Their unwind information goes, as it would now describe the other
// copy. False if it cannot be done, and then the data is as before.
inline bool remove(std::string &data, const std::set<std::string> &names) {
  using namespace llvm::COFF;
  auto o = open(data);
  if (!o) return false;
  std::set<int> gone; // sections
  each_symbol(*o, [&](const Symbol &y) {
    if (y.shared && names.count(y.name.str())) gone.insert(y.section);
  });
  std::vector<COFFSymbolRef> symbols;
  bool stays = false; // another name for such a section, which would become a definition that no other may have
  each_symbol(*o, [&](const Symbol &y) {
    if (y.local || !gone.count(y.section)) return;
    stays |= !names.count(y.name.str());
    symbols.push_back(y.raw);
  });
  if (stays) return false;
  // The reader points into the data.
  auto writable = [](const void *p) { return const_cast<char *>(static_cast<const char *>(p)); };
  auto header = [&](int n) -> coff_section * {
    auto s = o->getSection(n);
    if (!s) return llvm::consumeError(s.takeError()), nullptr;
    return reinterpret_cast<coff_section *>(writable(*s));
  };
  auto name = [&](const coff_section *s) {
    auto n = o->getSectionName(s);
    if (!n) return llvm::consumeError(n.takeError()), std::string();
    return n->str();
  };
  // For MinGW, the unwind information of .text$f is in .pdata$f and .xdata$f.
  std::set<std::string> unwind;
  for (int n : gone) {
    std::string s = name(header(n));
    if (size_t at = s.find('$'); at != std::string::npos) unwind.insert(".pdata" + s.substr(at)), unwind.insert(".xdata" + s.substr(at));
  }
  for (int n = 1; n <= int(o->getNumberOfSections()); ++n)
    if (coff_section *s = header(n); s && unwind.count(name(s)))
      s->Characteristics = s->Characteristics & ~IMAGE_SCN_LNK_COMDAT, s->SizeOfRawData = 0, s->NumberOfRelocations = 0;
  for (int n : gone) header(n)->Characteristics = header(n)->Characteristics & ~IMAGE_SCN_LNK_COMDAT;
  for (COFFSymbolRef y : symbols) {
    char *p = writable(y.getRawPtr());
    if (o->getSymbolTableEntrySize() == sizeof(llvm::object::coff_symbol16)) {
      auto *s = reinterpret_cast<llvm::object::coff_symbol16 *>(p);
      s->SectionNumber = 0, s->Value = 0, s->Type = 0;
    } else {
      auto *s = reinterpret_cast<llvm::object::coff_symbol32 *>(p);
      s->SectionNumber = 0, s->Value = 0, s->Type = 0;
    }
  }
  return true;
}
} // namespace coff
