# How Clangwerk works

The first `cwk` call starts a server. It tracks files and dependencies, while forked Clang processes do the compiling.

## Layers

Parsing headers dominates a debug build, so Clangwerk parses the shared ones once. A layer is a Clang process that holds some of these headers. Forking it and parsing more headers gives the next layer. Every source file compiles in a fork of the last layer that suits it, so no precompiled header has to be written or loaded.

Source files start while later headers still load. When a header changes, the layers before it stay.

## Deduplication

Most inline and template functions appear in many files. The first compiler to need one claims it in a shared table and generates the code, and the others emit a declaration (patch 0003). Function bodies in shared headers stay unparsed until then (patch 0004).

Patch 0001 closes a related gap in Clang, where every user of a precompiled header instantiates the virtual functions of its templates again.

## Edits

After an edit, the server compares the new text with the last build and compiles as little as possible before linking:

| Edit | Compiled |
|---|---|
| Comment or `touch` | Nothing |
| Function body | That function |
| Other change in a source file | The file, on several threads if large |
| Header | Files that mention a changed name |

An edited function goes into a second object, with a jump from the old code to the new. After linking, a low-priority recompile of all dependent files replaces these shortcuts, so the objects end up the same as after a full build. Line numbers below the edit can be off until then. `-exact` recompiles first and links afterwards.

## Code generation

TPDE generates machine code in one pass. LLVM takes over for code that TPDE does not support, and for `-g`, since TPDE writes no debug information. mold links the program.

## Memory

To limit page copies, forked processes never reuse memory blocks from their parent, and Clang hash tables get spare room before a fork (patch 0002). Code and data use 2 MB pages, which also makes the fork cheaper.

## Cache

`~/.cache/cwk` keeps the last good build as hard links, so a rebuild after `make clean` or a server restart is nearly free. Set `CWK_CACHE=` to disable it.

## Tried and dropped

| Idea | Reason |
|---|---|
| AVX2 in the lexer | Lexing takes 2.4 % of the time |
| Compiling only reachable functions | 76 % of the RocksDB code is reachable |
| Splitting large files in full builds | 13 % slower, since all threads are busy already |

## Source

| File | Purpose |
|---|---|
| `src/cwk.cpp` | Server, layers and compilers |
| `src/names.h` | Which files a header change affects |
| `src/part.h` | Function-level compilation |
| `src/memory.h` | Allocator |
