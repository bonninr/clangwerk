// Takes a few functions out of an object and makes a small object with only them, for the linker.
//
// With optimization a file that compiles again may inline other functions than before. It then lacks some that other
// files rely on, although the code in its last object is still right. That is quicker than compiling another file.
//
// Only what the linker may drop from a file can move: weak functions, what they alone refer to, and their unwind
// information. Everything else, such as debug information, data that belongs to the file or code that runs at the start of
// the program, makes this fail.
#pragma once

#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/BinaryFormat/ELF.h"
#include "llvm/Support/MathExtras.h"

namespace keep {
using namespace llvm::ELF;
using std::string;
using std::vector;

struct Extract {
  const string &data;
  const std::set<string> &names;
  std::function<bool(llvm::StringRef)> elsewhere; // whether another object has this function

  const Elf64_Shdr *sections = nullptr;
  const Elf64_Sym *symbols = nullptr;
  const char *text = nullptr, *titles = nullptr;
  unsigned count = 0, symbol_count = 0, frames = 0;
  vector<unsigned> relocations;  // the section with those of each section
  vector<bool> chosen, grouped;
  vector<unsigned> todo;
  struct Record { // in .eh_frame
    unsigned at, size, common; // `common`: where its CIE is, or its own place if it is one
    unsigned section = 0;      // of the code it is about
    unsigned made = 0;
    bool used = false;
  };
  vector<Record> records;

  template <class T> const T *at(uint64_t offset, uint64_t n = 1) const {
    return offset <= data.size() && n <= (data.size() - offset) / sizeof(T) ? reinterpret_cast<const T *>(data.data() + offset) : nullptr;
  }
  llvm::StringRef name(const Elf64_Sym &y) const { return text + y.st_name; }
  llvm::StringRef title(unsigned k) const { return titles + sections[k].sh_name; }
  llvm::ArrayRef<Elf64_Rela> relocations_of(unsigned k) const {
    unsigned r = relocations[k];
    return r ? llvm::ArrayRef(at<Elf64_Rela>(sections[r].sh_offset), sections[r].sh_size / sizeof(Elf64_Rela)) : llvm::ArrayRef<Elf64_Rela>();
  }
  Record *record_at(unsigned offset) {
    for (auto &r : records)
      if (offset >= r.at && offset < r.at + r.size) return &r;
    return nullptr;
  }

  bool open() {
    auto *head = at<Elf64_Ehdr>(0);
    if (!head || memcmp(head->e_ident, ElfMagic, 4) || head->e_ident[EI_CLASS] != ELFCLASS64 || head->e_type != ET_REL || !head->e_shnum) return false;
    count = head->e_shnum;
    sections = at<Elf64_Shdr>(head->e_shoff, count);
    if (!sections || head->e_shstrndx >= count) return false;
    titles = data.data() + sections[head->e_shstrndx].sh_offset;
    relocations.assign(count, 0), chosen.assign(count, false), grouped.assign(count, false);
    for (unsigned k = 0; k < count; ++k) {
      auto &s = sections[k];
      if (s.sh_type != SHT_NOBITS && !at<char>(s.sh_offset, s.sh_size)) return false;
      if (s.sh_type == SHT_SYMTAB_SHNDX || s.sh_type == SHT_REL || title(k).starts_with(".debug")) return false;
      if (s.sh_type == SHT_SYMTAB) {
        symbols = at<Elf64_Sym>(s.sh_offset), symbol_count = s.sh_size / sizeof(Elf64_Sym);
        text = data.data() + sections[s.sh_link].sh_offset;
      }
      if (s.sh_type == SHT_RELA && s.sh_info < count) relocations[s.sh_info] = k;
      if (title(k) == ".eh_frame") {
        if (frames) return false;
        frames = k;
      }
      if (s.sh_type == SHT_GROUP)
        for (unsigned m = 1; m < s.sh_size / sizeof(Elf64_Word); ++m)
          if (unsigned member = at<Elf64_Word>(s.sh_offset)[m]; member < count) grouped[member] = true;
    }
    return symbols && read_frames();
  }

  bool read_frames() {
    if (!frames) return true;
    auto &s = sections[frames];
    for (unsigned p = 0; p + 4 <= s.sh_size;) {
      uint32_t size = *at<uint32_t>(s.sh_offset + p);
      if (!size) break;
      if (size == 0xffffffff || size < 4 || p + 4 + size > s.sh_size) return false;
      uint32_t back = *at<uint32_t>(s.sh_offset + p + 4);
      if (back > p + 4) return false;
      records.push_back({p, size + 4, back ? p + 4 - back : p});
      p += size + 4;
    }
    size_t k = 0; // both lists are in order
    for (auto &r : relocations_of(frames)) {
      while (k < records.size() && r.r_offset >= records[k].at + records[k].size) ++k;
      if (k == records.size() || r.r_offset < records[k].at || r.getSymbol() >= symbol_count) return false;
      if (r.r_offset == records[k].at + 8 && records[k].common != records[k].at) records[k].section = symbols[r.getSymbol()].st_shndx;
    }
    return true;
  }

  // Takes the section, unless it belongs to the file as a whole.
  bool choose(unsigned k) {
    if (k >= count) return false;
    if (chosen[k]) return true;
    auto &s = sections[k];
    bool constant = s.sh_type == SHT_PROGBITS && (s.sh_flags & SHF_ALLOC) && !(s.sh_flags & (SHF_WRITE | SHF_EXECINSTR));
    if (!constant && (!grouped[k] || (s.sh_type != SHT_PROGBITS && s.sh_type != SHT_NOBITS))) return false;
    if ((s.sh_flags & SHF_LINK_ORDER) || k == frames) return false;
    chosen[k] = true;
    todo.push_back(k);
    return true;
  }
  bool follow(const Elf64_Rela &r) {
    if (r.getSymbol() >= symbol_count) return false;
    auto &y = symbols[r.getSymbol()];
    if (y.st_shndx == SHN_UNDEF) return true;
    if (y.st_shndx >= SHN_LORESERVE) return false;
    if (y.getBinding() == STB_LOCAL) return choose(y.st_shndx);
    if (!names.count(name(y).str()) && elsewhere(name(y))) return true;
    return y.getBinding() == STB_WEAK && choose(y.st_shndx);
  }
  bool run(string &out) {
    if (!open()) return false;
    std::set<llvm::StringRef> found;
    for (unsigned k = 0; k < symbol_count; ++k) {
      auto &y = symbols[k];
      if (y.st_shndx == SHN_UNDEF || y.getBinding() != STB_WEAK || !names.count(name(y).str())) continue;
      if (!grouped[y.st_shndx < count ? y.st_shndx : 0] || !choose(y.st_shndx)) return false;
      found.insert(name(y));
    }
    if (found.size() != names.size()) return false;
    auto frame_relocations = relocations_of(frames);
    while (!todo.empty()) {
      unsigned k = todo.back();
      todo.pop_back();
      for (auto &r : relocations_of(k))
        if (!follow(r)) return false;
      for (auto &r : records) {
        if (r.section != k || r.used) continue;
        Record *common = record_at(r.common);
        if (!common) return false;
        for (Record *each : {&r, common})
          if (!std::exchange(each->used, true))
            for (auto &x : frame_relocations)
              if (x.r_offset >= each->at && x.r_offset < each->at + each->size && !follow(x)) return false;
      }
    }
    return write(out);
  }

  bool write(string &out) {
    out.assign(sizeof(Elf64_Ehdr), 0);
    vector<Elf64_Shdr> made(1);
    memset(&made[0], 0, sizeof made[0]);
    string made_titles(1, 0), made_text(1, 0);
    auto add = [&](Elf64_Shdr s, llvm::StringRef title, llvm::StringRef content) {
      out.resize(llvm::alignTo(out.size(), std::max<uint64_t>(8, s.sh_addralign)));
      s.sh_name = made_titles.size(), s.sh_offset = out.size();
      if (s.sh_type != SHT_NOBITS) s.sh_size = content.size(), out += content;
      made_titles += title, made_titles += '\0';
      made.push_back(s);
      return unsigned(made.size() - 1);
    };
    auto bytes = [](const auto &v) { return llvm::StringRef(reinterpret_cast<const char *>(v.data()), v.size() * sizeof v[0]); };
    std::map<unsigned, unsigned> place; // old section to new
    for (unsigned k = 0; k < count; ++k) {
      if (!chosen[k]) continue;
      Elf64_Shdr s = sections[k];
      s.sh_flags &= ~uint64_t(SHF_GROUP), s.sh_link = s.sh_info = 0;
      place[k] = add(s, title(k), s.sh_type == SHT_NOBITS ? llvm::StringRef() : llvm::StringRef(data.data() + s.sh_offset, s.sh_size));
    }
    // The unwind information, without the records of other functions
    string frame;
    for (auto &r : records) {
      if (!r.used) continue;
      r.made = frame.size();
      frame.append(data, sections[frames].sh_offset + r.at, r.size);
      if (r.common == r.at) continue;
      uint32_t back = r.made + 4 - record_at(r.common)->made;
      memcpy(&frame[r.made + 4], &back, 4);
    }
    unsigned frame_place = 0;
    if (!frame.empty()) {
      Elf64_Shdr s = sections[frames];
      s.sh_flags &= ~uint64_t(SHF_GROUP), s.sh_link = s.sh_info = 0;
      frame_place = add(s, ".eh_frame", frame);
    }
    // Symbols, the local ones first
    vector<Elf64_Sym> list(1);
    memset(&list[0], 0, sizeof list[0]);
    vector<unsigned> number(symbol_count);
    unsigned locals = 0;
    vector<bool> needed(symbol_count);
    auto need = [&](const Elf64_Rela &r) { needed[r.getSymbol()] = true; };
    for (auto &p : place)
      for (auto &r : relocations_of(p.first)) need(r);
    for (auto &r : relocations_of(frames))
      if (auto *in = record_at(r.r_offset); in && in->used) need(r);
    for (bool local : {true, false}) {
      for (unsigned k = 1; k < symbol_count; ++k) {
        Elf64_Sym y = symbols[k];
        if ((y.getBinding() == STB_LOCAL) != local) continue;
        auto p = y.st_shndx < SHN_LORESERVE ? place.find(y.st_shndx) : place.end();
        bool here = y.st_shndx != SHN_UNDEF && p != place.end() && y.getBinding() != STB_GLOBAL; // a constant that others know stays in its file
        if (!here && !needed[k]) continue;
        if (!here && local) return false;
        if (here) y.st_shndx = p->second;
        else if (y.st_shndx != SHN_UNDEF) y.st_shndx = SHN_UNDEF, y.st_value = y.st_size = 0, y.setBindingAndType(STB_GLOBAL, STT_NOTYPE); // it stays where it is
        llvm::StringRef n = name(y);
        y.st_name = n.empty() ? 0 : made_text.size();
        if (!n.empty()) made_text += n, made_text += '\0';
        number[k] = list.size();
        list.push_back(y);
      }
      if (local) locals = list.size();
    }
    // Relocations
    vector<std::pair<unsigned, vector<Elf64_Rela>>> changed;
    auto renumbered = [&](Elf64_Rela r) { return r.setSymbolAndType(number[r.getSymbol()], r.getType()), r; };
    for (auto &[k, to] : place) {
      if (!relocations[k]) continue;
      changed.push_back({to, {}});
      for (auto &r : relocations_of(k)) changed.back().second.push_back(renumbered(r));
    }
    if (frame_place) {
      changed.push_back({frame_place, {}});
      for (auto &r : relocations_of(frames))
        if (auto *in = record_at(r.r_offset); in && in->used) {
          Elf64_Rela x = renumbered(r);
          x.r_offset = r.r_offset - in->at + in->made;
          changed.back().second.push_back(x);
        }
    }
    const unsigned symbols_at = made.size() + changed.size();
    for (auto &[to, all] : changed) {
      Elf64_Shdr s{};
      s.sh_type = SHT_RELA, s.sh_flags = SHF_INFO_LINK, s.sh_link = symbols_at, s.sh_info = to, s.sh_addralign = 8, s.sh_entsize = sizeof(Elf64_Rela);
      add(s, (".rela" + llvm::StringRef(made_titles.data() + made[to].sh_name)).str(), bytes(all));
    }
    Elf64_Shdr s{};
    s.sh_type = SHT_SYMTAB, s.sh_link = symbols_at + 1, s.sh_info = locals, s.sh_addralign = 8, s.sh_entsize = sizeof(Elf64_Sym);
    add(s, ".symtab", bytes(list));
    s = {}, s.sh_type = SHT_STRTAB, s.sh_addralign = 1;
    add(s, ".strtab", made_text);
    s = {}, s.sh_type = SHT_PROGBITS, s.sh_addralign = 1;
    add(s, ".note.GNU-stack", "");
    s = {}, s.sh_type = SHT_STRTAB, s.sh_addralign = 1, s.sh_name = made_titles.size();
    made_titles += ".shstrtab", made_titles += '\0';
    s.sh_offset = out.size(), s.sh_size = made_titles.size(), out += made_titles;
    made.push_back(s);
    if (made.size() >= SHN_LORESERVE) return false;
    out.resize(llvm::alignTo(out.size(), 8));
    Elf64_Ehdr head = *at<Elf64_Ehdr>(0);
    head.e_shoff = out.size(), head.e_shnum = made.size(), head.e_shstrndx = made.size() - 1;
    memcpy(out.data(), &head, sizeof head);
    out += bytes(made);
    return true;
  }
};

// Makes an object with the functions of these names. Returns false if that is not possible.
inline bool extract(const string &data, const std::set<string> &names, std::function<bool(llvm::StringRef)> elsewhere, string &out) {
  return Extract{data, names, std::move(elsewhere)}.run(out);
}
} // namespace keep
