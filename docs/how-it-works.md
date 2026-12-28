# How Clangwerk works

A resident server, `cwk`, links Clang and TPDE as libraries.

## Layers

A layer is a forked Clang with some shared headers parsed. Each source file compiles in a fork of the last layer that suits it. Conflicting files fall back a layer.

Headers load in the order that unlocks the most source text, and files start in the meantime. A header edit rebuilds the layers from that header on.

## Sharing functions

Compilers claim inline and template functions in a shared table. The first claim generates the code, the rest emit a declaration (patch 0003).

Header function bodies stay as tokens until needed (patch 0004). Lookup ignores later declarations.

## Edits

| Edit | Compiled before linking |
|---|---|
| Comment, `touch` | Nothing |
| Function body | That function |
| Other source change | The file, split across idle threads |
| Header | Files that mention a changed name |

A changed function goes into a second object. The old code jumps to it. A full recompile of all dependents then runs at low priority. Until it finishes, line numbers below the edit can be stale. `-exact` waits for it.

## Code generation

TPDE, with LLVM as fallback and for `-g`.

## Memory

Code and data sit on 2 MB pages. A fork never reuses free blocks from its parent, and hash tables keep spare room for forks (patch 0002). Both cut page copies.

## Cache

`~/.cache/cwk` keeps hard links to the last good build. `CWK_CACHE=` disables it.

## Tried and dropped

| Idea | Reason |
|---|---|
| AVX2 lexer | Lexing is 2.4 % of compile time |
| Compiling reachable code only | 76 % of RocksDB is reachable |
| Splitting files in full builds | 3.4 s instead of 3.0 s |

## Source

| | |
|---|---|
| `src/cwk.cpp` | Server, layers, compilers |
| `src/names.h` | Header change tracking |
| `src/part.h` | Function-level compilation |
| `src/memory.h` | Allocator |
