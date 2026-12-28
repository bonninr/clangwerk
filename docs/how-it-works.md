# How Clangwerk works

Clangwerk is one program, `cwk`. It contains Clang and TPDE as libraries, starts a server on the first call, and stays ready for the next one. `src/cwk.cpp` holds the server and the compiler processes, `src/names.h` finds out whom a header change reaches, `src/part.h` handles single functions, and `src/memory.h` is the memory allocator. `patches/` has four small patches for Clang.

## Processes instead of precompiled headers

- **Layers**: a layer is a live Clang process that has read some shared headers. The next layer is a `fork()` of it that has read more. Memory is shared copy-on-write, so nothing is written to disk and read back.
- **Compilers**: each source file compiles in a `fork()` of a layer. It finds the shared headers already parsed, and the operating system copies only the pages that it changes. Files stay isolated from each other.
- **Order**: headers load in the order that unlocks the most work first, and files start while later headers still load.
- **After a header edit**: only the layers from that header on are replaced.
- **Safety**: a file that does not go with the shared headers steps back a layer, in the end to none. Then it compiles as with plain Clang.

## Each piece of code once per program

- **Shared functions**: an inline or template function lands in every file that uses it: 218,913 copies of 66,025 functions in RocksDB. The compilers share a table in memory. The first one to need a function claims it and generates it, and the others only declare it (patch 0003).
- **Templates on demand**: the bodies of template functions are instantiated when code generation asks for them, by the one file that emits them.
- **Bodies on demand**: inline and template function bodies in shared headers stay as tokens until some file emits them (patch 0004). Name lookup then sees only what was declared before that place, as the language asks.

## Edits

- **Function bodies**: `cwk` compares the text of the file with the text of the last object. If only bodies of functions differ, it compiles those functions and nothing else. The old code of each one becomes a jump to the new one.
- **Anything else in a large file**: idle threads share it. Each takes a part of the functions, first come, first served, and the linker joins the results.
- **Headers**: an index of names tells which files can notice a change. Those compile before the answer.
- **Confirmation**: right after the answer, a whole compile runs in the background with low priority and replaces the quick result. The objects are then the same as in a build from nothing. With `-exact`, everything compiles before the answer.

## Code and linking

- **TPDE** writes the machine code in one pass. A file that TPDE hands back goes through LLVM's own code generator.
- **mold** links.
- **Clang on huge pages**: the compiler's own code and data use 2 MB pages, which makes `fork()` and memory access cheaper.
- **Allocator**: memory that belongs to a parent process is never touched again, so that a compiler copies fewer pages. That removed a third of the page faults.

## Rebuilds of something built before

The last good build stays as a second name for the same files in `~/.cache/cwk`. After `make clean` or in a new session, `cwk` starts from there and compares contents, not only times. `-fresh` turns this off for one build, `CWK_CACHE=` for all.

## What was found by profiling and left out

- **AVX2 in the lexer**: lexing is 2.4 % of a file.
- **Compiling only what `main` reaches**: 76 % of the code of RocksDB is reachable, so it saves little.
- **Splitting large files in a build from nothing**: all threads are busy already, and the split adds work (3.0 s to 3.4 s). It is used for edits only.
