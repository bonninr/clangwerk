// objcheck A B N [FRONT]: do the objects A/0.o ... A/(N-1).o make the same program as those in B?
// Compares, for each function or variable, the copy that the linker keeps: the first one. References count by
// the name of their target, or by its text for a string, since numbering and order may differ.
#include <elf.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
using namespace std;
struct Item { string key; size_t hash; bool local; };
static mutex guard; static set<string> referenced[2]; // by relocations, on each side
static string plain(string s) { // without a number at the end, as in .str.12
  size_t n = s.size();
  while (n && isdigit(s[n - 1])) --n;
  return n && n < s.size() && s[n - 1] == '.' ? s.substr(0, n - 1) : s;
}
static vector<Item> read(const string &path, int which) {
  ifstream f(path, ios::binary); stringstream ss; ss << f.rdbuf(); string d = ss.str(); vector<Item> out;
  if (d.size() < sizeof(Elf64_Ehdr)) return out;
  auto *h = (Elf64_Ehdr *)d.data(); auto *s = (Elf64_Shdr *)(d.data() + h->e_shoff); const char *names = d.data() + s[h->e_shstrndx].sh_offset;
  Elf64_Sym *y = nullptr; size_t ny = 0; const char *str = nullptr; map<unsigned, vector<Elf64_Rela>> relocations;
  for (int i = 0; i < h->e_shnum; ++i) {
    if (s[i].sh_type == SHT_SYMTAB) y = (Elf64_Sym *)(d.data() + s[i].sh_offset), ny = s[i].sh_size / sizeof *y, str = d.data() + s[s[i].sh_link].sh_offset;
    if (s[i].sh_type == SHT_RELA) { auto *r = (Elf64_Rela *)(d.data() + s[i].sh_offset); auto &v = relocations[s[i].sh_info]; v.assign(r, r + s[i].sh_size / sizeof *r); }
  }
  set<string> refer;
  for (auto &r : relocations) for (auto &x : r.second) if (auto &t = y[ELF64_R_SYM(x.r_info)]; ELF64_ST_BIND(t.st_info) != STB_LOCAL) refer.insert(str + t.st_name);
  { lock_guard<mutex> lock(guard); referenced[which].insert(refer.begin(), refer.end()); }
  for (auto &r : relocations) sort(r.second.begin(), r.second.end(), [](auto &a, auto &b) { return a.r_offset < b.r_offset; });
  for (size_t k = 0; k < ny; ++k) {
    auto &a = y[k]; int type = ELF64_ST_TYPE(a.st_info);
    if (a.st_shndx == SHN_UNDEF || a.st_shndx >= SHN_LORESERVE || (type != STT_FUNC && type != STT_OBJECT)) continue;
    auto &sec = s[a.st_shndx]; string body = sec.sh_type == SHT_NOBITS ? string(8, 'b') + to_string(a.st_size) : d.substr(sec.sh_offset + a.st_value, a.st_size), refs;
    auto &rs = relocations[a.st_shndx];
    for (auto r = lower_bound(rs.begin(), rs.end(), a.st_value, [](auto &x, uint64_t v) { return x.r_offset < v; }); r != rs.end() && r->r_offset < a.st_value + a.st_size; ++r) {
      auto &t = y[ELF64_R_SYM(r->r_info)]; int kind = ELF64_R_TYPE(r->r_info); bool pc = kind == R_X86_64_PC32 || kind == R_X86_64_PLT32 || kind == R_X86_64_GOTPCREL || kind == R_X86_64_GOTPCRELX || kind == R_X86_64_REX_GOTPCRELX;
      // The linker turns a load from the table of addresses into a direct one: mov becomes lea.
      if ((kind == R_X86_64_GOTPCRELX || kind == R_X86_64_REX_GOTPCRELX) && r->r_offset >= a.st_value + 2)
        if (char &op = body[r->r_offset - a.st_value - 2]; op == char(0x8b)) op = char(0x8d), kind = R_X86_64_PC32;
      if (kind == R_X86_64_PLT32) kind = R_X86_64_PC32;
      refs += to_string(r->r_offset - a.st_value) + ":" + to_string(kind) + ":"; int64_t add = r->r_addend;
      if (t.st_shndx != SHN_UNDEF && t.st_shndx < SHN_LORESERVE && ELF64_ST_BIND(t.st_info) == STB_LOCAL) {
        auto &q = s[t.st_shndx]; uint64_t at = t.st_value + add + (pc ? 4 : 0);
        if (ELF64_ST_TYPE(t.st_info) == STT_FUNC || (*(str + t.st_name) && strncmp(str + t.st_name, ".L", 2) && !(q.sh_flags & SHF_STRINGS))) refs += plain(str + t.st_name) + "+" + to_string(add);
        else if ((q.sh_flags & SHF_STRINGS) && at < q.sh_size) refs += string("\"") + (d.data() + q.sh_offset + at);
        else refs += names + q.sh_name;
      } else refs += string(str + t.st_name) + "+" + to_string(add);
      refs += ";"; uint64_t o = r->r_offset - a.st_value;
      for (int b = 0; b < (kind == R_X86_64_64 ? 8 : 4) && o + b < body.size() && sec.sh_type != SHT_NOBITS; ++b) body[o + b] = 0;
    }
    bool local = ELF64_ST_BIND(a.st_info) == STB_LOCAL; string n = str + a.st_name;
    if (n.empty() || !n.compare(0, 2, ".L") || !n.compare(0, 4, ".str")) continue;
    out.push_back({local ? plain(n) : n, hash<string>()(body + "|" + refs), local});
  }
  return out;
}
int main(int c, char **v) {
  int n = atoi(v[3]); vector<vector<Item>> side[2] = {vector<vector<Item>>(n), vector<vector<Item>>(n)}; vector<thread> ts; atomic<int> next{0};
  for (int t = 0; t < 32; ++t) ts.emplace_back([&] { for (int k; (k = next++) < 2 * n;) side[k % 2][k / 2] = read(string(v[1 + k % 2]) + "/" + to_string(k / 2) + ".o", k % 2); });
  for (auto &t : ts) t.join();
  vector<int> order[2]; // side A may have been linked with some objects first
  if (c > 4) { ifstream f(v[4]); for (int i; f >> i;) order[0].push_back(i); }
  for (int k = 0; k < 2; ++k) for (int i = 0; i < n; ++i) if (find(order[k].begin(), order[k].end(), i) == order[k].end()) order[k].push_back(i);
  map<string, pair<size_t, int>> kept[2]; multimap<string, size_t> locals[2];
  for (int k = 0; k < 2; ++k) for (int i : order[k]) for (auto &x : side[k][i]) if (x.local) locals[k].insert({to_string(i) + " " + x.key, x.hash}); else kept[k].try_emplace(x.key, x.hash, i);
  int differ = 0, only = 0, shown = 0, dropped = 0, startup = 0;
  auto show = [&](const char *what, const string &key, int file) { static bool all = getenv("OBJCHECK_ALL"); if (shown++ < 8 || all) printf("  %s %s (object %d)\n", what, key.substr(0, all ? 100000 : 150).c_str(), file); };
  for (auto &[key, a] : kept[0]) { auto b = kept[1].find(key); if (b == kept[1].end()) { if (referenced[1].count(key)) ++only, show("gone", key, a.second); else ++dropped; } else if (b->second.first != a.first) ++differ, show("differs", key, a.second); }
  for (auto &[key, b] : kept[1]) if (!kept[0].count(key)) { if (referenced[0].count(key)) ++only, show("new", key, b.second); else ++dropped; }
  map<string, vector<size_t>> l[2]; int ldiffer = 0;
  for (int k = 0; k < 2; ++k) { for (auto &[key, x] : locals[k]) l[k][key].push_back(x); for (auto &e : l[k]) sort(e.second.begin(), e.second.end()); }
  // A local function that nothing in its file calls may be missing on side B, but not one that runs at the start.
  int unused = 0;
  for (auto &[key, a] : l[0]) {
    auto &b = l[1][key]; string name = key.substr(key.find(' ') + 1);
    if (b == a) continue;
    // A file also initializes its own copy of static variables from shared headers that it does not include,
    // so this code depends on which headers were read. The number of functions may differ, but some must be there.
    bool start = name.find("_GLOBAL__sub_I") == 0 || name.find("__cxx_global") == 0;
    if (start && (!b.empty() || name.find("_array_dtor") != string::npos)) { ++startup; continue; }
    if (!start && includes(a.begin(), a.end(), b.begin(), b.end())) unused += a.size() - b.size(); else ++ldiffer, show("local differs", key, atoi(key.c_str()));
  }
  for (auto &[key, b] : l[1]) if (!b.empty() && !l[0].count(key)) ++ldiffer, show("local is new", key, atoi(key.c_str()));
  printf("  %zu shared and %zu local definitions: %d differ, %d on one side only, %d local differ, %d unused local ones left out, %d unused shared ones on one side, %d with other start-up code\n", kept[0].size(), l[0].size(), differ, only, ldiffer, unused, dropped, startup);
  return differ + only + ldiffer != 0;
}
