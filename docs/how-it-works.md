# How Clangwerk works

A resident server, `cwk`, links Clang and TPDE as libraries.

## Layers

Chain of forked Clang processes, each with more shared headers parsed. Source files compile in forks of the last suitable layer and fall back on conflict.

Header order maximises unlocked source text. Compilation overlaps header loading. Header edits invalidate later layers only.

## Deduplication

Shared claim table for inline and template functions, consulted before codegen (patch 0003).

Lazy body parsing for headers, with lookup fixed at the point of definition (patch 0004).

## Edits

| Edit | Compiled before linking |
|---|---|
| Comment, `touch` | Nothing |
| Function body | That function |
| Other source change | The file, split across idle threads |
| Header | Files that mention a changed name |

Function edits emit a second object and patch a jump into the old code. A low-priority full recompile follows. Line numbers below the edit can be stale until then. `-exact` waits for it.

## Code generation

TPDE, with LLVM as fallback and for `-g`.

## Memory

2 MB pages for code and data. Forks never reuse inherited free blocks. Hash tables get spare capacity before forking (patch 0002).

## Cache

Hard links to the last good build in `~/.cache/cwk`. Disabled by `CWK_CACHE=`.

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
