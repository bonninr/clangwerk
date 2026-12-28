// Joins the objects of the parts of a file into one, as `ld -r` does.
//
// The parts come from the same module, so little can differ between them. Sections stay as they are, one after the other.
// Two parts can have the same function in a group, and then the first one counts. Anything unusual makes this fail.
//
// After an edit, the last part can be the last object of the file. It then loses the functions that have new code, and what
// referred to them refers to the new ones.
#pragma once

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include "llvm/ADT/StringMap.h"
#include "llvm/ADT/StringSet.h"
#include "llvm/BinaryFormat/ELF.h"
#include "llvm/Support/MathExtras.h"

namespace joining {
using namespace llvm::ELF;
using std::string;
using std::vector;

// The name in the source file. The parts of a file share what is local to it under a longer name (".cwk."), and new code
// has copies of local functions (".again.").
constexpr const char *shared_mark = ".cwk.", *copy_mark = ".again.";
inline llvm::StringRef base(llvm::StringRef name) { return name.substr(0, std::min(name.find(shared_mark), name.find(copy_mark))); }
inline bool is_copy(llvm::StringRef name) { return name.contains(copy_mark); }

struct Part {
  const string &data;
  const Elf64_Shdr *sections = nullptr;
  const Elf64_Sym *symbols = nullptr;
  const char *text = nullptr, *titles = nullptr;
  unsigned count = 0, symbol_count = 0, table = 0;
  vector<unsigned> section, symbol; // their new numbers, 0 for those that are left out

  template <class T> const T *at(uint64_t offset, uint64_t n = 1) const {
    return offset <= data.size() && n <= (data.size() - offset) / sizeof(T) ? reinterpret_cast<const T *>(data.data() + offset) : nullptr;
  }
  template <class T> const T *in(unsigned k) const { return reinterpret_cast<const T *>(data.data() + sections[k].sh_offset); }
  llvm::StringRef title(unsigned k) const { return titles + sections[k].sh_name; }
  bool left_out(const Elf64_Sym &y) const { return y.st_shndx != SHN_UNDEF && y.st_shndx < SHN_LORESERVE && !section[y.st_shndx]; }

  bool open() {
    auto *head = at<Elf64_Ehdr>(0);
    if (!head || memcmp(head->e_ident, ElfMagic, 4) || head->e_type != ET_REL) return false;
    count = head->e_shnum, sections = at<Elf64_Shdr>(head->e_shoff, count);
    if (!count || !sections || head->e_shstrndx >= count) return false;
    titles = data.data() + sections[head->e_shstrndx].sh_offset;
    section.assign(count, 0);
    for (unsigned k = 0; k < count; ++k) {
      auto &s = sections[k];
      if ((s.sh_type != SHT_NOBITS && !at<char>(s.sh_offset, s.sh_size)) || s.sh_type == SHT_SYMTAB_SHNDX || s.sh_type == SHT_REL) return false;
      if (s.sh_type == SHT_SYMTAB) table = k, symbols = in<Elf64_Sym>(k), symbol_count = s.sh_size / sizeof(Elf64_Sym), text = in<char>(s.sh_link);
    }
    symbol.assign(symbol_count, 0);
    return symbols;
  }
};

// Leaves out the unwind information of functions that are left out. The entries refer to a common one by the distance to it.
inline bool clean_frames(const Part &p, string &data, vector<Elf64_Rela> &relocations) {
  string old = std::move(data);
  auto word = [&](size_t at) { uint32_t v; memcpy(&v, old.data() + at, 4); return v; };
  vector<Elf64_Rela> kept;
  std::vector<std::pair<size_t, size_t>> commons; // old and new places
  data.clear();
  size_t r = 0;
  for (size_t at = 0; at + 4 <= old.size();) {
    uint32_t size = word(at);
    if (!size) break;
    if (size == 0xffffffff || size < 4 || at + 4 + size > old.size()) return false;
    size_t first = r, made = data.size(), end = at + 4 + size;
    bool use = true;
    uint32_t back = word(at + 4);
    for (; r < relocations.size() && relocations[r].r_offset < end; ++r)
      if (back && relocations[r].r_offset == at + 8) use = !p.left_out(p.symbols[relocations[r].getSymbol()]);
    if (use) {
      data.append(old, at, size + 4);
      if (!back) commons.push_back({at, made});
      else {
        auto c = std::find_if(commons.begin(), commons.end(), [&](auto &c) { return c.first == at + 4 - back; });
        if (c == commons.end()) return false;
        uint32_t now = made + 4 - c->second;
        memcpy(data.data() + made + 4, &now, 4);
      }
      for (size_t n = first; n < r; ++n) kept.push_back(relocations[n]), kept.back().r_offset += made - at;
    }
    at = end;
  }
  relocations = kept;
  return true;
}

// Finds the sections of the last object that have to go: those of the functions in `replaced`, and the tables that only they
// use. `was` gets the name of the function in each section.
inline bool leave_out(const Part &p, const llvm::StringSet<> &replaced, vector<bool> &out, vector<string> &was) {
  vector<bool> stays(p.count), data(p.count);
  was.resize(p.count);
  for (unsigned k = 1; k < p.symbol_count; ++k) {
    auto &y = p.symbols[k];
    if ((y.getType() == STT_OBJECT || y.getType() == STT_TLS) && y.st_shndx != SHN_UNDEF && y.st_shndx < p.count && y.getBinding() != STB_LOCAL) data[y.st_shndx] = true;
    if (y.getType() != STT_FUNC || y.st_shndx == SHN_UNDEF || y.st_shndx >= p.count) continue;
    llvm::StringRef name = p.text + y.st_name;
    if (is_copy(name) || !replaced.contains(base(name))) {
      stays[y.st_shndx] = true;
      continue;
    }
    if (y.st_value) return false;
    was[y.st_shndx] = base(name).str(), out[y.st_shndx] = true;
  }
  for (unsigned k = 1; k < p.count; ++k)
    if (stays[k] && out[k]) return false;
  for (unsigned k = 1; k < p.count; ++k) {
    if (p.sections[k].sh_type != SHT_GROUP) continue;
    auto *words = p.in<Elf64_Word>(k);
    const size_t n = p.sections[k].sh_size / sizeof *words;
    bool goes = false;
    for (size_t m = 1; m < n; ++m) goes |= words[m] < p.count && out[words[m]];
    if (!goes) continue;
    out[k] = true;
    for (size_t m = 1; m < n; ++m)
      if (words[m] < p.count) {
        if (stays[words[m]] || data[words[m]] || p.title(words[m]).starts_with(".init_array")) return false;
        out[words[m]] = true;
      }
  }
  for (bool more = true; more;) {
    more = false;
    for (unsigned k = 1; k < p.count; ++k) {
      auto &s = p.sections[k];
      if (s.sh_type != SHT_RELA || s.sh_info >= p.count || out[s.sh_info] || p.title(s.sh_info) == ".eh_frame" || !(p.sections[s.sh_info].sh_flags & SHF_ALLOC)) continue;
      auto *r = p.in<Elf64_Rela>(k);
      for (size_t n = s.sh_size / sizeof *r; n--; ++r) {
        if (r->getSymbol() >= p.symbol_count) return false;
        auto &y = p.symbols[r->getSymbol()];
        if (y.getBinding() != STB_LOCAL || y.st_shndx == SHN_UNDEF || y.st_shndx >= p.count || !out[y.st_shndx]) continue;
        if (!was[y.st_shndx].empty() && r->r_addend <= 0 && r->r_addend >= -8) continue; // the start of the function
        llvm::StringRef title = p.title(s.sh_info);
        if (!title.starts_with(".rodata") && !title.starts_with(".data.rel.ro") && !title.starts_with(".gcc_except_table")) return false;
        out[s.sh_info] = more = true; // such as a jump table
        break;
      }
    }
  }
  return true;
}

// Leaves out what only replaced functions used, such as copies of local functions. The linker would still look for everything
// that this old code refers to.
inline void leave_out_unused(const vector<Part> &parts, vector<bool> &out) {
  const Part &p = parts.back();
  llvm::StringSet<> wanted;
  for (auto &q : parts)
    for (unsigned k = 1; &q != &p && k < q.symbol_count; ++k)
      if (llvm::StringRef name = q.text + q.symbols[k].st_name; q.symbols[k].st_shndx == SHN_UNDEF && name.contains(shared_mark)) wanted.insert(base(name));
  vector<bool> can_go(p.count), live(p.count);
  for (unsigned k = 1; k < p.count; ++k) {
    auto &s = p.sections[k];
    auto title = p.title(k);
    can_go[k] = s.sh_flags & SHF_ALLOC && !(s.sh_flags & SHF_GROUP) && (s.sh_type == SHT_PROGBITS || s.sh_type == SHT_NOBITS) &&
                (title.starts_with(".text.") || title.starts_with(".rodata") || title.starts_with(".data.") || title.starts_with(".bss.") || (title.starts_with(".gcc_except_table") && s.sh_flags & SHF_LINK_ORDER));
  }
  for (unsigned k = 1; k < p.symbol_count; ++k) {
    auto &y = p.symbols[k];
    if (y.st_shndx == SHN_UNDEF || y.st_shndx >= p.count || y.getType() == STT_SECTION || y.getType() == STT_FILE) continue;
    if (llvm::StringRef name = p.text + y.st_name; y.getBinding() != STB_LOCAL || (!is_copy(name) && wanted.contains(base(name)))) can_go[y.st_shndx] = false;
  }
  vector<unsigned> todo;
  auto mark = [&](unsigned k) {
    if (!out[k] && !live[k]) live[k] = true, todo.push_back(k);
  };
  vector<vector<unsigned>> about(p.count); // for each section, its relocations and the sections that go with it
  for (unsigned k = 1; k < p.count; ++k) {
    auto &s = p.sections[k];
    if (s.sh_type == SHT_RELA && s.sh_info < p.count) about[s.sh_info].push_back(k);
    if (s.sh_flags & SHF_LINK_ORDER && s.sh_link < p.count && can_go[k]) about[s.sh_link].push_back(k);
    if (!can_go[k] && s.sh_type != SHT_RELA) mark(k);
  }
  while (!todo.empty()) {
    const unsigned k = todo.back();
    todo.pop_back();
    for (unsigned a : about[k]) {
      if (p.sections[a].sh_type != SHT_RELA) {
        mark(a);
        continue;
      }
      if (p.title(k) == ".eh_frame") continue; // every function is in it
      auto *r = p.in<Elf64_Rela>(a);
      for (size_t n = p.sections[a].sh_size / sizeof *r; n--; ++r)
        if (r->getSymbol() < p.symbol_count)
          if (auto &y = p.symbols[r->getSymbol()]; y.st_shndx != SHN_UNDEF && y.st_shndx < p.count) mark(y.st_shndx);
    }
  }
  for (unsigned k = 1; k < p.count; ++k)
    if (can_go[k] && !live[k]) out[k] = true;
}

inline bool objects(const vector<string> &files, string &out, const llvm::StringSet<> *replaced = nullptr) {
  struct Made {
    Elf64_Shdr head;
    string data;
  };
  vector<Made> made(1);
  vector<Part> parts;
  vector<Elf64_Sym> locals(1), globals;
  llvm::StringMap<unsigned> known; // global symbols by name
  llvm::StringMap<bool> groups;
  string text(1, '\0'), titles(1, '\0');
  for (auto &f : files) parts.push_back({f});
  for (auto &p : parts)
    if (!p.open()) return false;
  // Which sections stay, and their numbers. The unwind information of all parts goes into one section.
  unsigned frames = 0, frame_relocations = 0;
  vector<string> was; // by section of the last object
  const Part *last = replaced ? &parts.back() : nullptr;
  for (auto &p : parts) {
    vector<bool> out(p.count);
    if (&p == last && !leave_out(p, *replaced, out, was)) return false;
    if (&p == last) leave_out_unused(parts, out);
    for (unsigned k = 1; k < p.count; ++k) {
      auto &s = p.sections[k];
      if (s.sh_type != SHT_GROUP) continue;
      auto *words = p.in<Elf64_Word>(k);
      if (out[k]) continue;
      if (s.sh_info >= p.symbol_count || !(words[0] & GRP_COMDAT) || p.symbols[s.sh_info].getType() == STT_SECTION) return false;
      if (groups.try_emplace(p.text + p.symbols[s.sh_info].st_name).second) continue;
      out[k] = true;
      for (unsigned m = 1; m < s.sh_size / sizeof *words; ++m)
        if (words[m] < p.count) out[words[m]] = true;
    }
    for (unsigned k = 1; k < p.count; ++k) {
      auto &s = p.sections[k];
      if (out[k] || s.sh_type == SHT_NULL || s.sh_type == SHT_SYMTAB || s.sh_type == SHT_STRTAB || s.sh_type == SHT_LLVM_ADDRSIG || s.sh_type == SHT_LLVM_CALL_GRAPH_PROFILE) continue;
      if (s.sh_type == SHT_RELA && (s.sh_info >= p.count || out[s.sh_info] || p.sections[s.sh_info].sh_type == SHT_LLVM_CALL_GRAPH_PROFILE)) continue;
      if (&p != &parts[0] && (p.title(k) == ".note.GNU-stack" || p.title(k) == ".comment" || p.title(k) == ".note.gnu.property")) continue;
      const bool unwind = p.title(k) == ".eh_frame", about = s.sh_type == SHT_RELA && p.title(s.sh_info) == ".eh_frame";
      if (unwind && frames) { p.section[k] = frames; continue; }
      if (about && frame_relocations) { p.section[k] = frame_relocations; continue; }
      if (unwind) frames = made.size();
      if (about) frame_relocations = made.size();
      p.section[k] = made.size();
      made.push_back({s, {}});
    }
  }
  if (made.size() + 3 >= SHN_LORESERVE) return false;
  // Symbols: the local ones of all parts, then one global symbol for each name
  auto moved = [&](const Part &p, Elf64_Sym y, size_t names) {
    if (y.st_name) y.st_name += names;
    if (y.st_shndx != SHN_UNDEF && y.st_shndx < SHN_LORESERVE) y.st_shndx = p.section[y.st_shndx];
    return y;
  };
  vector<size_t> names;
  llvm::StringMap<unsigned> old, fresh; // local symbols of the last object, and functions with new code
  for (auto &p : parts) {
    names.push_back(text.size());
    text.append(p.text, p.sections[p.sections[p.table].sh_link].sh_size);
    for (unsigned k = 1; k < p.symbol_count; ++k)
      if (auto &y = p.symbols[k]; y.getBinding() == STB_LOCAL && !p.left_out(y)) {
        llvm::StringRef name = p.text + y.st_name;
        if (&p == last && y.st_shndx != SHN_UNDEF && (y.getType() == STT_FUNC || y.getType() == STT_OBJECT || y.getType() == STT_TLS) && !is_copy(name)) old[base(name)] = locals.size();
        p.symbol[k] = locals.size(), locals.push_back(moved(p, y, names.back()));
      }
  }
  for (size_t n = 0; n < parts.size(); ++n) {
    auto &p = parts[n];
    for (unsigned k = 1; k < p.symbol_count; ++k) {
      Elf64_Sym y = p.symbols[k];
      if (y.getBinding() == STB_LOCAL) continue;
      if (p.left_out(y)) y.st_shndx = SHN_UNDEF, y.st_value = y.st_size = 0, y.setBindingAndType(y.getBinding(), STT_NOTYPE);
      llvm::StringRef name = p.text + y.st_name;
      if (last && &p != last && y.st_shndx == SHN_UNDEF && name.contains(shared_mark))
        if (auto o = old.find(base(name)); o != old.end()) {
          p.symbol[k] = o->second;
          continue;
        }
      auto [it, added] = known.try_emplace(name, globals.size());
      p.symbol[k] = locals.size() + it->second;
      if (last && &p != last && y.st_shndx != SHN_UNDEF && y.getType() == STT_FUNC && !is_copy(name)) fresh[base(name)] = p.symbol[k];
      if (added) {
        globals.push_back(moved(p, y, names[n]));
        continue;
      }
      auto &z = globals[it->second];
      unsigned a = z.st_other & 3, b = y.st_other & 3, visible = !a || !b ? a | b : std::min(a, b);
      bool here = y.st_shndx != SHN_UNDEF, there = z.st_shndx != SHN_UNDEF;
      if (here && there && y.getBinding() == STB_GLOBAL && z.getBinding() == STB_GLOBAL) return false;
      if (here && (!there || (y.getBinding() == STB_GLOBAL && z.getBinding() != STB_GLOBAL))) z = moved(p, y, names[n]);
      else if (!here && !there && y.getBinding() == STB_GLOBAL) z.setBindingAndType(STB_GLOBAL, z.getType());
      z.st_other = (z.st_other & ~3) | visible;
    }
  }
  if (last) {
    auto &p = parts.back();
    for (unsigned k = 1; k < p.symbol_count; ++k)
      if (auto &y = p.symbols[k]; y.getBinding() == STB_LOCAL && p.left_out(y))
        if (auto f = fresh.find(was[y.st_shndx]); f != fresh.end() && !was[y.st_shndx].empty()) p.symbol[k] = f->second;
    for (auto &y : globals) // something local that no part has
      if (y.st_shndx == SHN_UNDEF && llvm::StringRef(text.data() + y.st_name).contains(shared_mark)) return false;
  }
  // Contents
  const unsigned symtab = made.size();
  for (auto &p : parts) {
    size_t title = titles.size();
    titles.append(p.titles, p.sections[p.at<Elf64_Ehdr>(0)->e_shstrndx].sh_size);
    for (unsigned k = 1; k < p.count; ++k) {
      if (!p.section[k]) continue;
      auto &m = made[p.section[k]];
      auto &s = p.sections[k];
      if (m.data.empty()) m.head.sh_name = title + s.sh_name;
      if (s.sh_type == SHT_RELA || p.section[k] == frames) continue; // below
      if (s.sh_type != SHT_NOBITS) m.data.assign(p.in<char>(k), s.sh_size);
      if (s.sh_flags & SHF_LINK_ORDER) {
        if (s.sh_link >= p.count || !p.section[s.sh_link]) return false;
        m.head.sh_link = p.section[s.sh_link];
      }
      if (s.sh_type != SHT_GROUP) continue;
      m.head.sh_link = symtab, m.head.sh_info = p.symbol[s.sh_info];
      auto *words = reinterpret_cast<Elf64_Word *>(m.data.data());
      size_t n = 1;
      for (size_t w = 1; w < s.sh_size / sizeof *words; ++w)
        if (words[w] < p.count && p.section[words[w]]) words[n++] = p.section[words[w]];
      m.data.resize(n * sizeof *words);
    }
    for (unsigned k = 1; k < p.count; ++k) {
      auto &s = p.sections[k];
      if (s.sh_type != SHT_RELA || !p.section[k]) continue;
      if (!p.section[s.sh_info]) return false;
      auto &m = made[p.section[k]];
      m.head.sh_link = symtab, m.head.sh_info = p.section[s.sh_info];
      vector<Elf64_Rela> all(p.in<Elf64_Rela>(k), p.in<Elf64_Rela>(k) + s.sh_size / sizeof(Elf64_Rela));
      if (p.section[s.sh_info] == frames) {
        string records(p.in<char>(s.sh_info), p.sections[s.sh_info].sh_size), &before = made[frames].data;
        if (!clean_frames(p, records, all)) return false;
        for (auto &r : all) r.r_offset += before.size();
        before += records;
      }
      for (auto &r : all) {
        unsigned y = r.getSymbol();
        if (y >= p.symbol_count || (y && !p.symbol[y])) return false;
        r.setSymbolAndType(p.symbol[y], r.getType());
      }
      m.data.append(reinterpret_cast<const char *>(all.data()), all.size() * sizeof all[0]);
    }
  }
  auto table = [&](const char *name, unsigned type, string data, unsigned link, unsigned info, unsigned size, unsigned align) {
    Elf64_Shdr s{};
    s.sh_name = titles.size(), s.sh_type = type, s.sh_link = link, s.sh_info = info, s.sh_entsize = size, s.sh_addralign = align;
    titles += name, titles += '\0';
    made.push_back({s, std::move(data)});
  };
  string all(reinterpret_cast<const char *>(locals.data()), locals.size() * sizeof locals[0]);
  all.append(reinterpret_cast<const char *>(globals.data()), globals.size() * sizeof(Elf64_Sym));
  table(".symtab", SHT_SYMTAB, all, symtab + 1, locals.size(), sizeof(Elf64_Sym), 8);
  table(".strtab", SHT_STRTAB, text, 0, 0, 0, 1);
  table(".shstrtab", SHT_STRTAB, "", 0, 0, 0, 1);
  made.back().data = titles;
  // The file
  Elf64_Ehdr head = *parts[0].at<Elf64_Ehdr>(0);
  out.assign(sizeof head, '\0');
  for (size_t k = 1; k < made.size(); ++k) {
    auto &m = made[k];
    out.resize(llvm::alignTo(out.size(), std::max<uint64_t>(1, m.head.sh_addralign)));
    m.head.sh_offset = out.size();
    if (m.head.sh_type != SHT_NOBITS) m.head.sh_size = m.data.size();
    out += m.data;
  }
  out.resize(llvm::alignTo(out.size(), 8));
  head.e_shoff = out.size(), head.e_shnum = made.size(), head.e_shstrndx = made.size() - 1;
  memcpy(out.data(), &head, sizeof head);
  for (auto &m : made) out.append(reinterpret_cast<const char *>(&m.head), sizeof m.head);
  return true;
}
} // namespace joining
