# How Clangwerk works

Clangwerk keeps parsed headers in memory, compiles each function once per program and limits an edit to the code it affects. The first `cwk` call starts a server that tracks files and dependencies. Forked Clang processes do the compiling.

## Layers

Parsing headers takes most of a debug build, so Clangwerk parses shared headers once and keeps the result in live processes called layers. The first layer holds a few headers. Each later one is a fork of the layer before it with more headers parsed. A source file compiles in a fork of the last layer that suits it, and copy-on-write memory makes that fork cheap.

Source files start while later headers are still loading. After a header edit, the layers before that header stay in use.

## Shared functions

Many files use the same inline and template functions, and Clang normally compiles a copy in each of them. In Clangwerk, the first compiler to need a function claims it in a shared table and generates the code. The others emit a declaration (patch 0003). Clang also leaves function bodies in shared headers unparsed until a file needs their code (patch 0004).

Patch 0001 closes a related gap in Clang, where every user of a precompiled header instantiates the virtual functions of its templates again.

## Edits

After an edit, the server compares the new text with the last build and compiles as little as it can before linking:

| Edit | Compiled |
|---|---|
| Comment or `touch` | Nothing |
| Function body | That function |
| Other change in a source file | The file, on several threads if large |
| Header | Files that mention a changed name |

The new code of an edited function goes into a second object file, with a jump from the old code. A low-priority recompile of all dependent files starts after linking. It replaces these shortcuts, so the object files match a full build again. Until then, line numbers below the edit can be off. `-exact` recompiles everything before linking.

## Code generation

TPDE generates machine code in a single pass and handles most files. LLVM does the rest, including builds with `-g`, because TPDE writes no debug information. mold links the program.

## Memory

A fork is cheap until its process writes to inherited pages. The allocator therefore gives a new process fresh memory, and Clang hash tables get spare room before a fork (patch 0002). Code and data sit on 2 MB pages.

## Cache

Clangwerk keeps hard links to the last good build in `~/.cache/cwk`. A rebuild after `make clean` or a server restart starts from there. Set `CWK_CACHE=` to turn this off.

## Tried and dropped

Measurements on RocksDB ruled out these ideas:

| Idea | Result |
|---|---|
| AVX2 in the lexer | Lexing takes only 2.4 % of the time |
| Compiling only reachable functions | 76 % of the code is reachable |
| Splitting large files in full builds | 13 % slower, since all threads are already busy |

## Source

The compiler is about 4,500 lines of C++ in six files, plus the patches:

| File | Purpose |
|---|---|
| `src/cwk.cpp` | Server, layers and compilers |
| `src/names.h` | Which files a header change affects |
| `src/part.h` | Function-level compilation |
| `src/start_up.h` | Header variables that start-up code sets |
| `src/memory.h` | Allocator |
| `patches/` | Four patches for Clang and LLVM, one for TPDE |
