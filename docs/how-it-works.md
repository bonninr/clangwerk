# How Clangwerk works

`cwk` contains Clang and TPDE as libraries. The first call starts a server that handles all later calls.

| File | Content |
|---|---|
| `src/cwk.cpp` | Server and compilers |
| `src/names.h` | Reach of a header change |
| `src/part.h` | Function-level compilation |
| `src/memory.h` | Allocator |
| `patches/` | Four patches for Clang and LLVM |

## Processes

- **Server:** tracks files, dependencies and symbols
- **Layer:** a live Clang process with parsed headers, forked from the previous layer
- **Compiler:** a fork of a layer that compiles one file

Processes share memory until one of them writes to it. A file that conflicts with the shared headers falls back to an earlier layer.

Headers load in the order that unlocks the most source text. Files start compiling while later headers load. A header edit replaces only the layers from that header on.

## Functions

**Ownership.** Many files need the same inline or template function. The first compiler to need it claims it in a shared table and generates it. The others only declare it. This is patch 0003.

**Lazy bodies.** Clang keeps header functions as tokens and parses a body when a file needs its code. Name lookup still sees only the declarations before that point. This is patch 0004.

## Edits

| Edit | Work before linking |
|---|---|
| Comment or time stamp | None |
| Function body | Changed functions |
| Other source change | One file, split across idle threads |
| Header | Files that mention a changed name |

**Function patching.** The new code goes into a small second object. The old code starts with a jump to it.

**Background check.** A full recompile of all dependent files follows at low priority and replaces the quick objects. Line numbers after an edit may be out of date until then. `-exact` runs this step first.

## Code generation

TPDE generates code in a single pass. The LLVM code generator handles unsupported modules and builds with `-g`. mold links the program.

## Memory

- **Large pages:** 2 MB pages for code and data
- **Allocator:** a new process avoids the free blocks of its parent, so fewer pages need a copy
- **Hash tables:** layers leave spare room for their forks, patch 0002

## Build cache

The last good build stays in `~/.cache/cwk` as hard links. A new server starts from it and compares file contents. `-fresh` skips the cache once. An empty `CWK_CACHE` disables it.

## Rejected ideas

| Idea | Finding |
|---|---|
| AVX2 lexer | Lexing takes 2.4 % of a file |
| Reachable code only | `main` reaches 76 % of the RocksDB code |
| Split files in a first build | 3.4 s against 3.0 s |
