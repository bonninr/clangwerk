// What can a change to a header reach? This answers by name, without compiling anything.
//
// A header is a list of declarations. Each one declares some names and mentions others. When a
// declaration changes, the names it declares are dirty, and a file that mentions a dirty name must
// compile again. A declaration that mentions a dirty name passes it on, in one of two ways:
//
// - In its signature, its type or its value: the names it declares are dirty too.
// - In the body of a function: only the code of that function changes, not that of its callers, since
//   without optimization a call stays a call. The function is touched. The linker keeps the first copy of
//   such a function, so it is enough that the first copy is new. With optimization a caller may have the
//   body inside its own code, so a body counts as part of the signature.
//
// Names have no scope here, so two functions called `size` count as one: that only adds files. When a
// declaration is of a kind whose users need not mention it, such as a specialization, the answer is
// "everyone". The server also compiles the files left out, after it has answered, so a mistake here
// does not last.
#pragma once

#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

#include "clang/Basic/LangOptions.h"
#include "clang/Lex/Lexer.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/StringMap.h"

class NameIndex {
  template <class T> using vector = std::vector<T>;

public:
  using Id = unsigned;
  using Names = llvm::DenseSet<Id>;


  // The code of constructors and destructors has the name of the class, so it gets a mark.
  static constexpr Id structor = 1u << 31;
  static constexpr Id unknown = ~0u; // a linker name that does not show the name in the source

  struct Reach {
    Names dirty, touched;
    // The classes that a touched function is in, so that one of another class with the same name stays. None for any.
    std::unordered_map<Id, std::set<Id>> classes;
    bool vague = false; // an operator is touched, which the names cannot tell from other functions of its class
    bool moved = false; // a function that depends on the number of its line is on another one
    void touch(Id id, Id cls) {
      const bool fresh = touched.insert(id).second;
      if (auto it = classes.find(id); !cls) classes.erase(id);
      else if (fresh || it != classes.end()) classes[id].insert(cls);
    }
    void add(const Reach &more) {
      dirty.insert(more.dirty.begin(), more.dirty.end());
      for (Id id : more.touched)
        if (auto it = more.classes.find(id); it == more.classes.end()) touch(id, 0);
        else for (Id cls : it->second) touch(id, cls);
    }
    // Whether it reaches a function or variable, by the names in its linker name.
    bool contains(const std::vector<Id> &names) const {
      return std::any_of(names.begin(), names.end(), [&](Id id) {
        if (id == unknown) return !dirty.empty() || !touched.empty();
        if (dirty.contains(id & ~structor)) return true;
        if (!touched.contains(id)) return false;
        auto it = classes.find(id);
        return it == classes.end() || std::any_of(names.begin(), names.end(), [&](Id cls) { return it->second.count(cls); });
      });
    }
  };

  bool knows(const std::string &path) const { return headers.count(path); }
  void set_header(const std::string &path, const std::string &text) { headers[path] = parse(text); }
  void forget_header(const std::string &path) { headers.erase(path); }

  void set_file(unsigned file, const std::string &text) {
    auto &all = files[file];
    all.clear();
    for (auto &t : lex(text))
      if (words[t.id]) all.push_back(t.id);
    std::sort(all.begin(), all.end());
    all.erase(std::unique(all.begin(), all.end()), all.end());
  }

  // Templates in a library can call functions by names of its own choice, so users of a function with
  // such a name need not mention it. The standard library has its own list, called_by_std.
  void add_library(const std::string &text) {
    for (auto &t : lex(text))
      if (words[t.id]) library.insert(t.id);
  }

  // Whether a header or a file has this word.
  bool known(llvm::StringRef word) const { return ids.count(word); }
  size_t count() const { return ids.size(); }

  // The names in the linker name of a function or variable. C++ writes each one after its length. A name can end in a
  // digit, so a length can start at any digit. A name too many only adds files.
  void names_in(llvm::StringRef symbol, vector<Id> &out) const {
    if (!symbol.starts_with("_Z")) {
      auto it = ids.find(symbol);
      return out.push_back(it == ids.end() ? unknown : it->second);
    }
    for (size_t i = 0; i < symbol.size(); ++i) {
      if (!isdigit(symbol[i])) continue;
      llvm::StringRef rest = symbol.drop_front(i);
      unsigned n;
      if (rest.consumeInteger(10, n) || !n || n > rest.size()) continue;
      auto it = ids.find(rest.take_front(n));
      if (it == ids.end()) continue;
      out.push_back(it->second);
      auto is_structor = [&](size_t k) {
        return k + 1 < rest.size() && ((rest[k] == 'C' && (isdigit(rest[k + 1]) || rest[k + 1] == 'I')) || (rest[k] == 'D' && isdigit(rest[k + 1])));
      };
      bool found = is_structor(n);
      // Template arguments (I...E) and tags (B) come between the class and the constructor.
      if (char kind = n < rest.size() ? rest[n] : 0; kind == 'I' || kind == 'B')
        for (size_t k = n + 1; !found && k < rest.size(); ++k) found = (kind == 'B' || rest[k - 1] == 'E') && is_structor(k);
      if (found) out.push_back(it->second | structor);
    }
  }

  // Takes the new text of a header. Returns false for "everyone".
  bool change(const std::string &path, const std::string &text, Reach &r) {
    auto it = headers.find(path);
    why = "its names are not known";
    if (it == headers.end()) return false;
    Header now = parse(text);
    Header &old = it->second;
    const Names numbers = line_words();
    for (auto *h : {&old, &now})
      for (auto &d : h->declarations) d.number = depends_on_line(d, numbers) ? d.lines : 0;
    bool clear = now.conditions == old.conditions;
    why = clear ? "" : "its conditions";
    vector<const Declaration *> gone, fresh;
    compare(old.declarations, now.declarations, gone, fresh);
    // A missing semicolon, for example, or members in another order
    if (clear && gone.empty() && fresh.empty() && old.words != now.words) clear = false, why = "a change outside of its declarations";
    // A function of which only the body changed
    for (auto *&a : gone)
      for (auto *&b : fresh)
        if (a && b && a->same_signature(*b)) {
          if (a->number != b->number && a->text == b->text) r.moved = true;
          if (!touch(*a, r)) clear = false, why = show(*a);
          a = b = nullptr;
        }
    for (auto *list : {&gone, &fresh})
      for (auto *d : *list)
        if (d && (d->check || d->everyone || !mark(*d, false, r.dirty, nullptr))) clear = false, why = show(*d);
    replaced.push_back(std::move(old));
    old = std::move(now);
    return clear;
  }

  // Adds everything that depends on the dirty names. Returns false for "everyone". `apart` tells of a header that it
  // compiles without the changed ones, so the same names in it are other ones.
  template <class Apart> bool spread(Reach &r, Apart apart) {
    struct Mention {
      Id id;
      unsigned at; // the position in the declaration
      const Declaration *in;
      const std::string *header; // none for an old version
    };
    vector<Mention> all;
    auto collect = [&](const Header &h, const std::string *path) {
      for (auto &d : h.declarations)
        if (!d.check && !d.inert)
          for (unsigned k = 0; k < d.text.size(); ++k)
            if (words[d.text[k]]) all.push_back({d.text[k], k, &d, path});
    };
    for (auto &h : headers) collect(h.second, &h.first);
    for (auto &h : replaced) collect(h, nullptr);
    vector<unsigned> begin(words.size() + 1);
    for (auto &m : all) ++begin[m.id + 1];
    for (size_t i = 1; i < begin.size(); ++i) begin[i] += begin[i - 1];
    vector<const Mention *> by(all.size());
    vector<unsigned> next(begin.begin(), begin.end() - 1);
    for (auto &m : all) by[next[m.id]++] = &m;

    bool clear = true;
    vector<Id> todo(r.dirty.begin(), r.dirty.end());
    llvm::DenseMap<Id, Id> from; // for each dirty name, the one that made it dirty
    while (clear && !todo.empty()) {
      Id id = todo.back();
      todo.pop_back();
      for (unsigned k = begin[id]; clear && k < begin[id + 1]; ++k) {
        const Declaration &d = *by[k]->in;
        if (!d.open && by[k]->header && apart(*by[k]->header)) continue;
        unsigned at = by[k]->at;
        size_t before = todo.size();
        if (at >= d.signature) clear = touch(d, r);
        else if (!d.open && macros.count(id) && std::find(d.declares.begin(), d.declares.end(), id) != d.declares.end()) clear = false; // struct S BODY;
        else clear = !d.everyone && mark(d, points(d, at), r.dirty, &todo);
        for (size_t n = before; n < todo.size(); ++n) from[todo[n]] = id;
        if (!clear) why = show(d) + " <- " + trail(from, id);
      }
    }
    replaced.clear();
    return clear;
  }

  // The touched functions in words, for stored::Touched.
  std::string list(const Reach &r) const {
    std::string s;
    for (Id id : r.touched) {
      s += spelling[id & ~structor].str() + (id & structor ? "()" : "");
      if (auto it = r.classes.find(id); it != r.classes.end())
        for (Id cls : it->second) s += "\t" + spelling[cls].str();
      s += "\n";
    }
    return s;
  }

  std::string why; // the reason for the last "everyone"
  bool asserts = true; // whether assert() does something

  std::string describe(const Names &names, size_t most = 12) const {
    std::string s = std::to_string(names.size());
    for (Id id : names) {
      if (!most--) return s + " ...";
      s += " " + spelling[id & ~structor].str() + (id & structor ? "()" : "");
    }
    return s;
  }

  bool mentions(unsigned file, const Names &dirty) const { // true if the file is unknown
    auto it = files.find(file);
    return it == files.end() || std::any_of(it->second.begin(), it->second.end(), [&](Id id) { return dirty.contains(id); });
  }

private:
  struct Declaration;
  std::string show(const Declaration &d) const;
  std::string trail(const llvm::DenseMap<unsigned, unsigned> &from, unsigned id) const {
    std::string s = spelling[id].str();
    for (auto it = from.find(id); it != from.end(); it = from.find(it->second)) s += " <- " + spelling[it->second].str();
    return s;
  }
  using Kind = clang::tok::TokenKind;

  struct Token {
    Id id;
    Kind kind;
    unsigned number = 0; // of its line
    bool line = false;  // the first one of a line
    bool space = false; // after a space
  };
  using Tokens = vector<Token>;

  struct Declaration {
    vector<Id> text;
    vector<Id> declares;
    Id scope = 0, cls = 0;
    Id field = 0;          // a member variable
    unsigned signature = 0; // the length of the text without the body
    unsigned place = 0;    // how many #if, #else and so on come before it
    uint64_t lines = 0;    // which lines it is on
    uint64_t number = 0;   // the same if its code depends on them, set by change()
    bool everyone = false; // its users need not mention it
    bool function = false;
    bool check = false; // a static_assert, which nothing depends on
    bool inert = false; // a friend or a forward declaration, which passes nothing on
    bool open = false;  // a template or a macro: its names can mean something that only the file with its use knows
    bool same_signature(const Declaration &o) const {
      return function && o.function && signature == o.signature && signature < text.size() && o.signature < o.text.size() &&
             scope == o.scope && place == o.place && std::equal(text.begin(), text.begin() + signature, o.text.begin());
    }
    bool operator==(const Declaration &o) const { return scope == o.scope && place == o.place && number == o.number && text == o.text; }
  };

  struct Header {
    vector<Declaration> declarations;
    vector<Id> conditions; // the text of all directives except #define
    uint64_t words = 0;    // of all its text without comments
  };

  llvm::StringMap<Id> ids;
  vector<llvm::StringRef> spelling;
  vector<char> words; // whether the name is an identifier and not a keyword
  std::unordered_map<std::string, Header> headers;
  std::unordered_map<unsigned, vector<Id>> files;
  vector<Header> replaced; // the old versions, until the next spread
  Names library, virtuals;
  // Macros can build a name with ##, so that a file that uses the name does not show it.
  vector<vector<Id>> pastes;                       // for each a ## b in a macro, its parts, 0 for a parameter
  Names classes, aliases;                          // names of classes, and names that stand for something else
  Names pasting;                                   // the macros with ## in them
  std::unordered_map<Id, vector<Id>> macros;       // the names in each macro
  std::unordered_map<Id, Names> arguments;         // the names given to each macro that is in capitals
  Names pasted_arguments;                          // those given to a macro that leads to ##
  size_t macros_seen = 0;
  Names labelled;                                  // functions whose linker name does not have their name

  Id intern(llvm::StringRef s, bool identifier = false) {
    if (spelling.empty()) spelling.push_back(""), words.push_back(0);
    auto [it, fresh] = ids.try_emplace(s, spelling.size());
    if (fresh) spelling.push_back(it->first()), words.push_back(identifier && !keyword(s));
    return it->second;
  }

  static bool keyword(llvm::StringRef s) {
    static const llvm::StringSet<> all = {
        "alignas", "alignof", "asm", "auto", "bool", "break", "case", "catch", "char", "class", "const", "consteval",
        "constexpr", "constinit", "const_cast", "continue", "decltype", "default", "delete", "do", "double",
        "dynamic_cast", "else", "enum", "explicit", "export", "extern", "false", "final", "float", "for", "friend",
        "goto", "if", "inline", "int", "long", "mutable", "namespace", "new", "noexcept", "nullptr", "operator",
        "override", "private", "protected", "public", "register", "reinterpret_cast", "requires", "return", "short",
        "signed", "sizeof", "static", "static_assert", "static_cast", "struct", "switch", "template", "this",
        "thread_local", "throw", "true", "try", "typedef", "typeid", "typename", "union", "unsigned", "using",
        "virtual", "void", "volatile", "while", "std", "string", "size_t", "ssize_t", "uint8_t", "uint16_t",
        "uint32_t", "uint64_t", "int8_t", "int16_t", "int32_t", "int64_t"};
    return all.contains(s);
  }

  Tokens lex(const std::string &text) {
    clang::LangOptions L;
    L.CPlusPlus = L.CPlusPlus11 = L.CPlusPlus14 = L.CPlusPlus17 = L.CPlusPlus20 = L.LineComment = L.RawStringLiterals = 1;
    clang::Lexer lexer(clang::SourceLocation(), L, text.data(), text.data(), text.data() + text.size());
    Tokens out;
    clang::Token t;
    const char *seen = text.data();
    unsigned number = 1;
    for (;;) {
      lexer.LexFromRawLexer(t);
      if (t.is(clang::tok::eof)) break;
      const char *end = lexer.getBufferLocation();
      bool name = t.is(clang::tok::raw_identifier);
      number += std::count(seen, end, '\n'), seen = end;
      out.push_back({intern(llvm::StringRef(end - t.getLength(), t.getLength()), name), t.getKind(), number, t.isAtStartOfLine(), t.hasLeadingSpace()});
    }
    for (size_t i = 0; i + 1 < out.size(); ++i) {
      if (!words[out[i].id] || out[i + 1].kind != clang::tok::l_paren || !capitals(spelling[out[i].id])) continue;
      Names &given = arguments[out[i].id];
      int depth = 0;
      for (size_t k = i + 1; k < out.size(); ++k) {
        depth += (out[k].kind == clang::tok::l_paren) - (out[k].kind == clang::tok::r_paren);
        if (depth == 0) break;
        if (words[out[k].id] || out[k].kind == clang::tok::numeric_constant) given.insert(out[k].id);
      }
    }
    return out;
  }

  static bool capitals(llvm::StringRef s) {
    return std::none_of(s.begin(), s.end(), [](char c) { return c >= 'a' && c <= 'z'; });
  }

  bool is(const Token &t, const char *s) const { return spelling[t.id] == s; }
  bool word(const Token &t) const { return words[t.id]; }

  // -------------------------------------------------------------------------------------------
  // From tokens to declarations

  struct Parser {
    NameIndex &x;
    Tokens t;
    Header out;
    unsigned place = 0;
    mutable std::unordered_map<Id, bool> templates; // by scope

    bool directive(size_t i) const { return t[i].kind == clang::tok::hash && t[i].line; }

    // Reads a directive and returns the index after it.
    size_t read_directive(size_t i) {
      size_t end = i + 1;
      while (end < t.size() && !t[end].line) ++end;
      if (i + 2 < end && x.is(t[i + 1], "define")) {
        Declaration d;
        for (size_t k = i + 1; k < end; ++k) d.text.push_back(t[k].id);
        d.place = place;
        d.declares = {t[i + 2].id};
        d.open = true;
        d.everyone = !x.word(t[i + 2]);
        d.signature = d.text.size();
        out.declarations.push_back(d);
        for (size_t k = i + 3; k < end; ++k)
          if (x.word(t[k])) x.macros[t[i + 2].id].push_back(t[k].id);
        read_pastes(i + 3, end, t[i + 2].id);
      } else {
        for (size_t k = i; k < end; ++k) out.conditions.push_back(t[k].id);
        ++place;
      }
      return end;
    }

    void read_pastes(size_t i, size_t end, Id macro) {
      Names parameters;
      if (i < end && t[i].kind == clang::tok::l_paren && !t[i].space)
        for (; i < end && t[i].kind != clang::tok::r_paren; ++i) parameters.insert(t[i].id);
      for (; i + 2 < end; ++i) {
        if (t[i + 1].kind != clang::tok::hashhash) continue;
        vector<Id> parts;
        for (;; i += 2) {
          parts.push_back(parameters.contains(t[i].id) || !x.word(t[i]) ? 0 : t[i].id);
          if (i + 2 >= end || t[i + 1].kind != clang::tok::hashhash) break;
        }
        x.pastes.push_back(parts);
        x.pasting.insert(macro);
      }
    }

    // Reads declarations up to the closing brace, and returns the index after it.
    size_t level(size_t i, Id cls, Id scope) {
      using namespace clang::tok;
      Tokens cur;
      auto flush = [&] {
        plain_class(cur);
        if (!cur.empty()) add(cur, cls, scope);
        cur.clear();
      };
      while (i < t.size()) {
        if (directive(i)) {
          i = read_directive(i);
          continue;
        }
        Kind k = t[i].kind;
        if (k == r_brace) return flush(), i + 1;
        if (k == colon && cur.size() == 1 && (x.is(cur[0], "public") || x.is(cur[0], "private") || x.is(cur[0], "protected"))) {
          Declaration d;
          d.text = {cur[0].id}, d.declares = {cls}, d.scope = scope, d.cls = cls, d.place = place, d.everyone = !cls, d.signature = 1;
          out.declarations.push_back(d);
          cur.clear(), ++i;
          continue;
        }
        if (k == semi) {
          flush(), ++i;
          continue;
        }
        if (cur.size() == 1 && t[i].line && cur[0].line && (t[i].kind == raw_identifier || k == l_square) && alone(x.spelling[cur[0].id])) { // NAMESPACE_BEGIN
          Declaration d = make(cur, cls, scope);
          d.everyone = true;
          out.declarations.push_back(d);
          cur.clear();
        }
        if (k != l_brace) {
          cur.push_back(t[i++]);
          continue;
        }
        plain_class(cur);
        size_t h = after_template(cur);
        auto starts = [&](const char *s) { return h < cur.size() && x.is(cur[h], s); };
        bool space = starts("namespace") || (starts("inline") && h + 1 < cur.size() && x.is(cur[h + 1], "namespace")) ||
                     (starts("extern") && cur.size() == h + 2);
        if (space) {
          i = level(i + 1, 0, inner(scope, cur));
          cur.clear();
          continue;
        }
        if ((starts("class") || starts("struct") || starts("union")) && !has(cur, h, equal)) {
          Id name = class_name(cur, h);
          bool special = specialized(cur, h, name);
          Declaration d = make(cur, name ? name : cls, scope);
          d.declares = {name ? name : cls};
          if (name) x.classes.insert(name);
          d.everyone = special || !d.declares[0];
          out.declarations.push_back(d);
          // Members of an anonymous class belong to the class around it. Those of a specialization
          // belong to a name that its users need not mention.
          Id inside = special ? 0 : name ? name : cls;
          size_t first = out.declarations.size();
          i = level(i + 1, inside, inner(scope, cur));
          if (!inside)
            for (size_t n = first; n < out.declarations.size(); ++n) out.declarations[n].everyone = true;
          cur.clear();
          while (i < t.size() && t[i].kind != semi) cur.push_back(t[i++]);
          if (!cur.empty()) {
            Declaration v = make(cur, cls, scope);
            v.everyone = true;
            out.declarations.push_back(v);
          }
          cur.clear(), ++i;
          continue;
        }
        // A function body, an initializer or an enumeration
        bool value = assigns(cur, h) || starts("enum") || starts("typedef") || starts("using");
        bool initializers = has(cur, h, colon);
        for (int depth = 0; i < t.size();) {
          if (directive(i)) {
            for (size_t n = i; n < t.size() && (n == i || !t[n].line); ++n)
              if (x.word(t[n])) cur.push_back(t[n]);
            i = read_directive(i);
            continue;
          }
          depth += (t[i].kind == l_brace) - (t[i].kind == r_brace);
          cur.push_back(t[i++]);
          if (depth == 0) break;
        }
        Kind next = i < t.size() && !directive(i) ? t[i].kind : eof;
        if (value || next == semi || next == comma || next == equal || next == l_paren || next == r_paren ||
            (initializers && next == l_brace))
          continue;
        flush();
      }
      flush();
      return i;
    }

    // ALIGNED(class) Vector {...} reads as class alignas(ALIGNED) Vector {...}.
    void plain_class(Tokens &c) {
      using namespace clang::tok;
      const size_t h = after_template(c);
      if (h + 4 >= c.size() || !x.word(c[h]) || c[h + 1].kind != l_paren || c[h + 3].kind != r_paren || !x.word(c[h + 4])) return;
      if (!x.is(c[h + 2], "class") && !x.is(c[h + 2], "struct")) return;
      Token align = c[h + 2];
      align.id = x.intern("alignas");
      const Tokens now = {c[h + 2], align, c[h + 1], c[h], c[h + 3]};
      c.erase(c.begin() + h, c.begin() + h + 4);
      c.insert(c.begin() + h, now.begin(), now.end());
    }

    // Whether a word on a line of its own looks like a macro that is complete without a semicolon.
    static bool alone(llvm::StringRef s) {
      return s.size() > 2 && !s.contains("INLINE") && llvm::all_of(s, [](char c) { return isupper(c) || isdigit(c) || c == '_'; });
    }

    static bool has(const Tokens &c, size_t from, Kind k) {
      return std::any_of(c.begin() + std::min(from, c.size()), c.end(), [&](auto &t) { return t.kind == k; });
    }

    // Whether these tokens set something to a value, unlike `operator=` and default arguments.
    bool assigns(const Tokens &c, size_t from) const {
      using namespace clang::tok;
      int depth = 0;
      for (size_t k = from; k < c.size(); ++k) {
        depth += (c[k].kind == l_paren) - (c[k].kind == r_paren);
        if (depth == 0 && c[k].kind == equal && !(k > from && x.is(c[k - 1], "operator"))) return true;
      }
      return false;
    }

    Id inner(Id scope, const Tokens &head) {
      std::string s = x.spelling[scope].str() + "::";
      for (auto &t : head) s += x.spelling[t.id].str() + " ";
      return x.intern(s);
    }

    // The index after `template <...>`, however many there are.
    size_t after_template(const Tokens &c) const {
      size_t i = 0;
      while (i + 1 < c.size() && x.is(c[i], "template") && c[i + 1].kind == clang::tok::less) {
        int angle = 0, round = 0;
        for (++i; i < c.size(); ++i) {
          round += (c[i].kind == clang::tok::l_paren) - (c[i].kind == clang::tok::r_paren);
          if (round == 0) angle += (c[i].kind == clang::tok::less) - (c[i].kind == clang::tok::greater) - 2 * (c[i].kind == clang::tok::greatergreater);
          if (angle <= 0) break;
        }
        ++i;
      }
      return i;
    }

    // The index after `alignas(...)`, `[[...]]` or `__attribute__((...))` at i, or i.
    size_t after_attribute(const Tokens &c, size_t i) const {
      using namespace clang::tok;
      if (i >= c.size()) return i;
      size_t k = i;
      if (x.is(c[i], "alignas") || x.is(c[i], "__attribute__") || x.is(c[i], "__declspec")) ++k;
      else if (c[i].kind != l_square || i + 1 >= c.size() || c[i + 1].kind != l_square) return i;
      for (int depth = 0; k < c.size(); ++k) {
        depth += (c[k].kind == l_paren || c[k].kind == l_square) - (c[k].kind == r_paren || c[k].kind == r_square);
        if (depth == 0) return k + 1;
      }
      return i;
    }

    Id class_name(const Tokens &c, size_t h) const {
      Id name = 0;
      for (size_t i = h + 1; i < c.size() && c[i].kind != clang::tok::colon && c[i].kind != clang::tok::less;) {
        if (size_t k = after_attribute(c, i); k != i) {
          i = k;
          continue;
        }
        if (x.word(c[i])) name = c[i].id;
        ++i;
      }
      return name;
    }

    bool specialized(const Tokens &c, size_t h, Id name) const {
      for (size_t i = h; i + 1 < c.size() && c[i].kind != clang::tok::colon; ++i)
        if (c[i].id == name && c[i + 1].kind == clang::tok::less) return true;
      return false;
    }

    Declaration make(const Tokens &c, Id cls, Id scope) const {
      Declaration d;
      for (auto &t : c) d.text.push_back(t.id), d.lines = d.lines * 1099511628211u + t.number;
      d.cls = cls, d.scope = scope, d.place = place, d.signature = d.text.size();
      auto [in, fresh] = templates.try_emplace(scope, false);
      if (fresh) in->second = x.spelling[scope].contains("template");
      d.open = in->second;
      for (size_t k = 0; k < c.size() && !d.open; ++k) {
        size_t n = k + 1 + (k + 1 < c.size() && x.is(c[k + 1], "const"));
        d.open = x.is(c[k], "template") || ((c[k].kind == clang::tok::l_paren || c[k].kind == clang::tok::comma) && n < c.size() && x.is(c[n], "auto"));
      }
      return d;
    }

    void add(const Tokens &c, Id cls, Id scope) {
      Declaration d = make(c, cls, scope);
      classify(d, c);
      std::erase(d.declares, 0u);
      if (d.declares.empty() && !d.check) d.everyone = true;
      out.declarations.push_back(d);
    }

    // Finds what a declaration declares. The class itself counts where its layout, its virtual table or
    // its construction may change.
    void classify(Declaration &d, const Tokens &c) {
      using namespace clang::tok;
      size_t h = after_template(c);
      bool templated = h > 0;
      for (size_t k; (k = after_attribute(c, h)) != h;) h = k;
      auto at = [&](size_t i, const char *s) { return i < c.size() && x.is(c[i], s); };
      auto anywhere = [&](const char *s) { return std::any_of(c.begin() + std::min(h, c.size()), c.end(), [&](auto &t) { return x.is(t, s); }); };
      auto everyone = [&] { d.everyone = true; };

      if (at(h, "static_assert")) return void(d.check = true);
      if (templated && h >= 3 && c[1].kind == less && c[2].kind == greater) return everyone();                // template <>
      if (at(h, "template") || (at(h, "extern") && at(h + 1, "template")) || at(h, "requires")) return everyone(); // explicit instantiation
      d.inert = at(h, "friend") || (c.size() == h + 2 && (at(h, "class") || at(h, "struct") || at(h, "union")) && x.word(c[h + 1]));
      if (at(h, "friend")) return d.cls ? void(d.declares = {d.cls}) : everyone();
      if (at(h, "using") && h + 1 < c.size()) x.aliases.insert(c[h + 1].id);
      if (at(h, "typedef")) x.aliases.insert(c.back().id);
      if (at(h, "using")) {
        if (at(h + 1, "namespace") || h + 1 >= c.size()) return everyone();
        if (h + 2 < c.size() && x.word(c[h + 1]) && !has(c, h, coloncolon)) return void(d.declares = {c[h + 1].id});
        if (has(c, h, equal)) return x.word(c[h + 1]) ? void(d.declares = {c[h + 1].id}) : everyone();
        return x.word(c.back()) ? void(d.declares = {c.back().id, d.cls}) : everyone();
      }
      if (at(h, "typedef")) {
        for (size_t i = h; i + 3 < c.size(); ++i) // typedef void (*name)(...)
          if (c[i].kind == l_paren && c[i + 1].kind == star && x.word(c[i + 2]) && c[i + 3].kind == r_paren) return void(d.declares = {c[i + 2].id});
        return x.word(c.back()) ? void(d.declares = {c.back().id}) : everyone();
      }
      if (at(h, "enum")) {
        for (size_t i = h; i < c.size(); ++i)
          if (x.word(c[i])) d.declares.push_back(c[i].id);
        return;
      }

      // Look for `name (`, outside of <>, [] and before any value or body.
      int depth = 0;
      size_t stop = c.size();
      Id last = 0;
      for (size_t i = h; i < c.size(); ++i) {
        if (size_t k = after_attribute(c, i); k != i) {
          i = k - 1;
          continue;
        }
        Kind k = c[i].kind;
        if (at(i, "operator")) d.signature = body(c, h, i);
        if (at(i, "operator")) return d.cls ? void(d.declares = {d.cls}) : everyone();
        if (depth == 0 && k == l_paren) {
          if (i > h && (at(i - 1, "decltype") || at(i - 1, "explicit") || at(i - 1, "noexcept"))) {
            depth += 1;
            continue;
          }
          if (i == h || !x.word(c[i - 1])) return d.cls ? void(d.declares = {d.cls}) : everyone(); // a function pointer
          Id name = c[i - 1].id;
          d.function = true;
          d.signature = body(c, h, i);
          if (d.cls && (name == d.cls || (i > h + 1 && c[i - 2].kind == tilde))) return void(d.declares = {d.cls});
          if (i == h + 1) return everyone(); // a macro
          d.declares = {name};
          for (size_t k = i; k < c.size() && c[k].kind != l_brace; ++k)
            if (at(k, "asm") || at(k, "__asm__") || at(k, "__asm")) x.labelled.insert(name);
          if (i > h + 2 && c[i - 2].kind == coloncolon) d.declares.push_back(x.word(c[i - 3]) ? c[i - 3].id : 0);
          if (anywhere("virtual")) x.virtuals.insert(name);
          if (d.cls && (anywhere("virtual") || anywhere("override") || anywhere("final"))) d.declares.push_back(d.cls);
          return;
        }
        if (depth == 0 && (k == equal || k == l_brace || k == colon)) {
          stop = i;
          break;
        }
        if (depth == 0 && k == comma) return d.cls ? void(d.declares = {d.cls}) : everyone();
        if (depth == 0 && k == l_square) {
          stop = i;
          break;
        }
        if (depth == 0 && x.word(c[i])) last = c[i].id;
        depth += (k == less) + (k == l_paren) + (k == l_square) - (k == greater) - 2 * (k == greatergreater) - (k == r_paren) - (k == r_square);
        if (depth < 0) return d.cls ? void(d.declares = {d.cls}) : everyone();
      }
      (void)stop;
      if (!last || depth != 0) return d.cls ? void(d.declares = {d.cls}) : everyone();
      d.declares = {last};
      if (d.cls && !anywhere("static")) d.declares.push_back(d.cls), d.field = last;
      // Every file has its own code to initialize a variable, under a name that says nothing.
      if (!d.cls && (at(h, "inline") || at(h, "static")) && !anywhere("constexpr") && !anywhere("const") && stop < c.size()) d.everyone = true;
    }

    // Where the body of a function begins. The callers of some functions depend on the body as well.
    unsigned body(const Tokens &c, size_t h, size_t open) const {
      using namespace clang::tok;
      for (size_t i = 0; i < open; ++i) {
        llvm::StringRef s = x.spelling[c[i].id];
        if (s == "constexpr" || s == "consteval" || s == "auto")
          return c.size();
      }
      int depth = 0;
      for (size_t i = open; i < c.size(); ++i) {
        depth += (c[i].kind == l_paren) - (c[i].kind == r_paren);
        if (depth == 0 && i > open && (c[i].kind == l_brace || c[i].kind == colon || x.is(c[i], "try"))) return i;
      }
      return c.size();
    }
  };

  Header parse(const std::string &text) {
    Parser p{*this, lex(text), {}};
    intern("");
    for (size_t i = 0; i < p.t.size();) i = p.level(i, 0, 0);
    for (auto &t : p.t) p.out.words = (p.out.words ^ t.id) * 0x9e3779b97f4a7c15 + 1;
    return std::move(p.out);
  }

  // -------------------------------------------------------------------------------------------
  // Changes

  // The words that stand for the number of a line, with the macros that lead to one.
  Names line_words() const {
    Names all;
    auto add = [&](llvm::StringRef word) {
      auto it = ids.find(word);
      return it != ids.end() && all.insert(it->second).second;
    };
    add("__LINE__");
    if (asserts) add("assert");
    const bool calls = add("__builtin_LINE") | add("source_location");
    auto mentions = [&](Id id) { return all.contains(id); };
    for (bool more = !all.empty(); more;) {
      more = false;
      for (auto &[macro, names] : macros)
        if (!all.contains(macro) && std::any_of(names.begin(), names.end(), mentions)) more = all.insert(macro).second;
    }
    // The functions that take the place of their call, with their classes, and other names for any of these
    for (bool more = calls; more;) {
      more = false;
      for (auto &h : headers)
        for (auto &d : h.second.declarations)
          if ((d.function || (!d.declares.empty() && aliases.contains(d.declares[0]))) && std::any_of(d.text.begin(), d.text.begin() + d.signature, [&](Id id) { return mentions(id) && !macros.count(id); })) {
            for (Id id : d.declares) more |= all.insert(id).second;
            if (d.cls) more |= all.insert(d.cls).second;
          }
    }
    all.erase(0);
    return all;
  }
  // Only the body of a function counts. What needs everyone waits until after the answer.
  bool depends_on_line(const Declaration &d, const Names &numbers) const {
    if (d.check || d.everyone || d.inert || (d.open && !d.function) || (d.function && d.signature == d.text.size())) return false;
    return std::any_of(d.text.begin() + (d.function ? d.signature : 0), d.text.end(), [&](Id id) { return numbers.contains(id); });
  }

  // Collects the declarations that are not in both lists in the same order.
  static void compare(const vector<Declaration> &a, const vector<Declaration> &b, vector<const Declaration *> &gone,
                      vector<const Declaration *> &fresh) {
    size_t i = 0, m = a.size(), n = b.size();
    while (i < m && i < n && a[i] == b[i]) ++i;
    while (m > i && n > i && a[m - 1] == b[n - 1]) --m, --n;
    size_t rows = m - i, columns = n - i;
    if (rows * columns > 4000000) {
      for (size_t k = i; k < m; ++k) gone.push_back(&a[k]);
      for (size_t k = i; k < n; ++k) fresh.push_back(&b[k]);
      return;
    }
    // The longest common subsequence
    vector<unsigned> best((rows + 1) * (columns + 1));
    auto at = [&](size_t r, size_t c) -> unsigned & { return best[r * (columns + 1) + c]; };
    for (size_t r = rows; r-- > 0;)
      for (size_t c = columns; c-- > 0;)
        at(r, c) = a[i + r] == b[i + c] ? at(r + 1, c + 1) + 1 : std::max(at(r + 1, c), at(r, c + 1));
    for (size_t r = 0, c = 0; r < rows || c < columns;) {
      if (r < rows && c < columns && a[i + r] == b[i + c]) ++r, ++c;
      else if (c == columns || (r < rows && at(r + 1, c) >= at(r, c + 1))) gone.push_back(&a[i + r++]);
      else fresh.push_back(&b[i + c++]);
    }
  }

  // Whether the type at this position is only pointed to, so that its size does not matter here.
  bool points(const Declaration &d, unsigned at) const {
    if (!d.field) return false;
    for (unsigned k = 0; k < at; ++k)
      if (spelling[d.text[k]] == "<") return false; // such as unique_ptr<T>, which deletes a T
    unsigned k = at + 1;
    while (k < d.text.size() && spelling[d.text[k]] == "const") ++k;
    return k < d.text.size() && (spelling[d.text[k]] == "*" || spelling[d.text[k]] == "&");
  }

  // The code of this function changes, but nothing that its callers depend on. Returns false for "everyone".
  bool touch(const Declaration &d, Reach &r) {
    if (d.function && std::any_of(d.declares.begin(), d.declares.end(), [&](Id id) { return labelled.contains(id); })) return false;
    if (d.function && !d.everyone && !(d.declares.size() == 1 && d.declares[0] == d.cls)) {
      // `float Vec3::Dot(...)` is a function of that class, unless the name stands for another one.
      const Id around = d.cls || d.declares.size() < 2 ? d.cls : d.declares[1];
      r.touch(d.declares[0], d.cls || (classes.contains(around) && !aliases.contains(around) && !macros.count(around)) ? around : 0);
    } else if (d.function && d.cls && !d.everyone) {
      r.touch(d.cls | structor, 0);
    } else { // an operator: its symbol has the names of its class or of its parameters
      r.vague = true;
      if (d.cls) r.touch(d.cls, 0);
      for (unsigned k = 0; !d.cls && k < d.signature; ++k)
        if (words[d.text[k]]) r.touch(d.text[k], 0);
    }
    return true;
  }

  // Makes what a declaration declares dirty. Returns false for "everyone".
  bool mark(const Declaration &d, bool only_field, Names &dirty, vector<Id> *todo) {
    auto add = [&](Id id) {
      if (id && dirty.insert(id).second && todo) todo->push_back(id);
    };
    for (Id id : d.declares) {
      if (only_field && id != d.field) continue;
      add(id);
      if (pasted(id)) return false;
      if (!d.function) continue;
      if (library.contains(id) || called_by_std(spelling[id])) {
        if (!d.cls) return false;
        add(d.cls);
      }
      if (d.cls && virtuals.contains(id)) add(d.cls); // it may override without saying so
    }
    return true;
  }

  // Functions that the standard library or the language call on types of others.
  static bool called_by_std(llvm::StringRef s) {
    static const llvm::StringSet<> all = {
        "begin", "end", "cbegin", "cend", "rbegin", "rend", "size", "data", "empty", "swap", "get", "allocate", "deallocate",
        "construct", "destroy", "max_size", "rebind", "select_on_container_copy_construction", "lock", "unlock", "try_lock",
        "lock_shared", "unlock_shared", "try_lock_shared", "await_ready", "await_suspend", "await_resume", "get_return_object",
        "initial_suspend", "final_suspend", "return_void", "return_value", "yield_value", "unhandled_exception",
        "await_transform", "eq", "lt", "compare", "length", "find", "assign", "copy", "move", "to_char_type", "to_int_type",
        "eq_int_type", "eof", "not_eof", "now", "min", "max", "to_string", "push_back", "insert", "clear", "hash_value",
        "parse", "format", "to_address", "pointer_to", "iter_move", "iter_swap", "what"};
    return all.contains(s);
  }

  // Collects what can reach a ## through macros that call each other. Calls of macros in
  // small letters are not known here, as they look like calls of functions.
  void follow_macros() {
    if (macros_seen == macros.size() + arguments.size()) return;
    macros_seen = macros.size() + arguments.size();
    Names leads = pasting;
    for (bool more = true; more;) {
      more = false;
      for (auto &m : macros)
        if (!leads.contains(m.first) && std::any_of(m.second.begin(), m.second.end(), [&](Id id) { return leads.contains(id); }))
          leads.insert(m.first), more = true;
    }
    pasted_arguments.clear();
    for (Id m : leads)
      if (auto it = arguments.find(m); it != arguments.end()) pasted_arguments.insert(it->second.begin(), it->second.end());
  }

  // Whether a macro may build this name, so that its users do not show it.
  bool pasted(Id id) {
    follow_macros();
    for (auto &parts : pastes)
      if (made_of(spelling[id], parts, 0)) return true;
    return false;
  }
  bool argument(llvm::StringRef s) const {
    auto it = ids.find(s);
    return it != ids.end() && pasted_arguments.contains(it->second);
  }
  bool made_of(llvm::StringRef s, const vector<Id> &parts, size_t k) const {
    if (k == parts.size()) return s.empty();
    if (parts[k]) return s.consume_front(spelling[parts[k]]) && made_of(s, parts, k + 1);
    if (k + 1 == parts.size()) return !s.empty() && argument(s);
    for (size_t n = 1; n < s.size(); ++n)
      if (argument(s.take_front(n)) && made_of(s.drop_front(n), parts, k + 1)) return true;
    return false;
  }
};

inline std::string NameIndex::show(const Declaration &d) const {
  std::string s;
  for (size_t i = 0; i < d.text.size() && i < 16; ++i) s += (i ? " " : "") + spelling[d.text[i]].str();
  return s;
}
