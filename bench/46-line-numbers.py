# Edits that move lines: the numbers that __LINE__ and std::source_location give have to be those of Clang
# Usage: 46-line-numbers.py CWK [LEVEL...]. Environment: CLANG, DIR, V=1 (messages of cwk)
import concurrent.futures, os, re, shutil, subprocess, sys, tempfile, time
cwk, levels = sys.argv[1], sys.argv[2:] or ['-O0', '-O3']; clang = os.environ.get('CLANG', 'clang++')
os.environ.update(CWK_CACHE='', CWK_KEEP_CODE='1')  # keeps the code of small files too
top = os.environ.get('DIR') or tempfile.mkdtemp(); shutil.rmtree(top, ignore_errors=True)

HEADER = '''#pragma once
#include <cstdio>
#include <source_location>
#include <vector>
#define HERE __LINE__
#define CHECK(x) ((x) ? 0 : __LINE__)
#define TAG(name) static int tag_##name = __LINE__;
using Place = std::source_location;
void show(const char *name, int value);
inline int own_line() { return __LINE__; }
inline int through_a_macro() { return HERE; }
inline int plain() { return 7; }
struct Note { int line; Note(Place p = Place::current()) : line(p.line()) {} };
struct Text { int line; template <class T> Text(const T &, Place p = Place::current()) : line(p.line()) {} };
inline int log(Text t) { return t.line; }
struct Thing {
  int member() const { return __LINE__; }
  template <class T> int general(T) const { return __LINE__; }
  int noted() const { Note n; return n.line; }
};
inline int calls_with_place(Place p = Place::current()) { return p.line(); }
inline int caller() { return calls_with_place(); }
'''
FILE = '''#include "h.h"
int first() { return 1; }
TAG(one)
static int hidden() { return __LINE__; }
int direct() { return __LINE__; }
int macro() { return HERE + CHECK(false); }
int plain_one() { return plain() + 1; }
int place() { return calls_with_place(); }
int converted() { return log("text"); }
int noted() { Note n; return n.line; }
template <class T> int general(T) { return __LINE__ + calls_with_place(); }
struct Local {
  int inside() { return __LINE__; }
  int other() { return calls_with_place() + 1; }
  int field = __LINE__;
};
int lambda() { auto f = [] { return __LINE__ + calls_with_place(); }; return f(); }
int twice() { return first() + plain_one(); }
/* a comment */
void all_X() {
  show("tag", tag_one); show("hidden", hidden()); show("direct", direct()); show("macro", macro()); show("plain", plain_one());
  show("place", place()); show("converted", converted()); show("noted", noted()); show("general", general(1) + general(2.0));
  show("local", Local().inside()); show("other", Local().other()); show("field", Local().field); show("lambda", lambda()); show("twice", twice());
  show("header line", own_line()); show("header macro", through_a_macro()); show("header member", Thing().member()); show("header general", Thing().general(1));
  show("header noted", Thing().noted()); show("header caller", caller());
}
'''
MAIN = '''#include "h.h"
namespace a { void all_a(); }
namespace b { void all_b(); }
void show(const char *name, int value) { printf("%s %d\\n", name, value); }
int main() { a::all_a(); b::all_b(); }
'''
def named(x): return FILE.replace('all_X', 'all_' + x).replace('#include "h.h"\n', f'#include "h.h"\nnamespace {x} {{ // the first line\n').rstrip('\n') + '\n}\n'
def insert(line, after=None):  # behind the line that has this text, or at the top
    def f(s):
        if after is None: return line + s
        assert s.count(after) == 1, after
        at = s.index('\n', s.index(after)) + 1
        return s[:at] + line + s[at:]
    return f
def replace(a, b):
    def f(s): assert s.count(a) == 1, a; return s.replace(a, b)
    return f
def both(*fs):
    def f(s):
        for g in fs: s = g(s)
        return s
    return f
EDITS = [
    ('a comment at the top', 'a.cc', insert('// one\n')), ('another one', 'a.cc', insert('// two\n')), ('both gone', 'a.cc', replace('// two\n// one\n', '')),
    ('an empty line in the middle', 'a.cc', insert('\n', 'int macro()')), ('a line less', 'a.cc', replace('// the first line\n', '')),
    ('a line in a function', 'a.cc', replace('int first() { return 1; }', 'int first() {\n  return 2;\n}')),
    ('a comment and code below', 'a.cc', both(insert('// three\n'), replace('return first() + plain_one();', 'return first() - plain_one();'))),
    ('code and a comment below', 'a.cc', both(replace('return 2;', 'return 3;'), insert('// four\n', 'int place()'))),
    ('a line up and one down', 'a.cc', both(replace('// three\n', ''), insert('\n\n', 'int converted()'))),
    ('a comment around a function', 'a.cc', replace('  return 3;\n', '  /* no more\n  return 3;\n  */ return 9;\n')),
    ('a comment that a later one ends', 'a.cc', replace('int twice() { return first() - plain_one(); }', 'int twice() {\n  int r = 1;\n  r = 2;\n  /* old */ return r;\n}')),
    ('its beginning', 'a.cc', replace('  int r = 1;\n', '  int r = 1;\n  /*\n')),
    ('a comment that goes on', 'a.cc', replace('  /*\n', '  // go on \\\n')),
    ('no longer', 'a.cc', replace('  // go on \\\n', '  // go on\n')),
    ('a new function', 'a.cc', insert('int fresh() { return __LINE__; }\n', 'int macro()')),
    ('a comment at the top of the header', 'h.h', insert('// one\n')), ('another one there', 'h.h', insert('// two\n')),
    ('a line in the header', 'h.h', insert('\n', 'inline int through_a_macro()')), ('a body in the header', 'h.h', replace('return 7;', '\n  return 8;\n')),
    ('gone from the header', 'h.h', replace('// two\n// one\n', '')), ('both files', 'h.h', insert('// h\n')),
]
def run(level):
    d = f'{top}/{level}'; os.makedirs(d); wrong = []; text = {'h.h': HEADER, 'main.cc': MAIN, 'a.cc': named('a'), 'b.cc': named('b')}
    def write():
        for n, s in text.items():
            if not os.path.exists(f'{d}/{n}') or open(f'{d}/{n}').read() != s: open(f'{d}/{n}', 'w', newline='\n').write(s)
    command = [cwk, '-v', '-objdir', 'o', '-o', 'app', '--', '-std=c++20', '-w', level, 'main.cc', 'a.cc', 'b.cc']
    for name, file, change in [('from nothing', 'a.cc', lambda s: s)] + EDITS:
        text[file] = change(text[file])
        if name == 'both files': text['a.cc'] = insert('// a\n')(text['a.cc'])
        write()
        subprocess.run([clang, '-std=c++20', '-w', level, 'main.cc', 'a.cc', 'b.cc', '-o', 'ref'], cwd=d, check=True); right = subprocess.run(['./ref'], cwd=d, capture_output=True, text=True).stdout
        r = subprocess.run(command, cwd=d, capture_output=True, text=True); out = subprocess.run(['./app'], cwd=d, capture_output=True, text=True).stdout
        if r.returncode or out != right:
            bad = [f'{a} instead of {b}' for a, b in zip(out.splitlines(), right.splitlines()) if a != b]; wrong.append(name); print(f'WRONG {level} {name}: ' + (', '.join(bad)[:300] or r.stderr[-300:]), flush=True)
        if os.environ.get('V'): print(f'{level} {name}:\n' + '\n'.join(l for l in r.stderr.splitlines() if 'whole' in l or 'again' in l or 'files compiled' in l), flush=True)
        time.sleep(1.2)
    subprocess.run([cwk, '-stop', '-objdir', 'o'], cwd=d, capture_output=True)
    return level, len(EDITS) + 1, wrong
with concurrent.futures.ThreadPoolExecutor(len(levels)) as pool: results = list(pool.map(run, levels))
for level, n, wrong in results: print(f'{level}: {len(wrong)} of {n} wrong')
sys.exit(any(w for _, _, w in results))
