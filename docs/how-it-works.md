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

In a debug build, the new code of an edited function goes into a second object file, with a jump from the old code. A low-priority recompile of all dependent files starts after linking. It replaces these shortcuts, so the object files match a full build again. Until then, line numbers below the edit can be off. `-exact` recompiles everything before linking.

## Identical output

A fast build has the behaviour of a Clang build and other bytes. `-identical` makes a program with the same bytes, for a release or a comparison:

```sh
cwk -identical -o app -- -std=c++23 -O2 *.cc
```

Clang prints the commands that it would run for the whole program. Clangwerk contains the same compiler, gives it these commands on all threads and links with the last one. The next build compiles only the files that changed or that include a changed header.

Most of the compile time of a file goes into its headers. After an edit, a process therefore stays in memory that has read the headers of the edited file. The next edit continues in a copy of it and compiles only the text below the last `#include`. A second process waits closer to the place of the edit. Before a copy continues, it compares the text above that place and the time and size of every header with the disk. The file compiles from the start if anything differs. Processes wait for the four files with the latest edits and end after an hour. For the largest file of RocksDB they need 440 MB.

| Option | |
|---|---|
| `-identical` | Compares with the Clang in the package |
| `-identical=/usr/bin/clang++` | Compares with the Clang at that path and runs that Clang for each file |
| `-identical-later` | Builds fast and then compiles the identical objects at low priority |

After `-identical-later`, `-identical` compiles only the files that the background work has not reached. The two kinds of build keep their objects in different folders inside `cwk.o`.

RocksDB has 351 files. These are its times at `-O0` with 32 jobs on an EPYC 7B13:

| | Fast build | `-identical` | Clang |
|---|---:|---:|---:|
| Full build | 5.0 s | 42 s | 46 s |
| First edit of `db_impl_write.cc` | 0.15 s | 7.4 s | 8.0 s |
| Next edits | 0.15 s | 3.6 s | 8.0 s |
| No change | 0.02 s | 0.09 s | |

The GNU linker takes 1.9 s of each edit. The time for Clang is one compile of the file and the link.

Files compile again in each build if Clang writes more than the object for them. This applies to `--coverage`, `-gsplit-dwarf` and `-MMD`. With `-save-temps`, Clang does the whole build. Programs that contain `__DATE__` or `__TIME__` differ in each build with any compiler. In a program with C and C++ files, `clang` compiles the C files and their objects come last.

## Optimised builds

With `-O1` and above, LLVM optimises the code and generates the machine code. This takes most of the time of a build, so Clangwerk avoids repeating it:

- One file compiles each function that is too large for inlining. Smaller ones stay in every file that uses them until the inliner has run. Then one file keeps the copy that remains.
- Several processes share a large file. Each one optimises some of its functions and can inline the others. Clangwerk keeps the machine code of each part under a hash of its input. Parts without changes need no work.
- Each file keeps its code from before the optimiser. After an edit of a function body, Clang compiles that function alone and puts it into the kept code.
- The optimiser reports which functions it inlined and what it assumed about others. Clangwerk stores this next to each object file. After an edit, LLVM optimises only the changed function and the functions that contain or rely on it. Their machine code replaces the old one in the object file.
- An edited function body in a header goes to every file that inlines the function. The parsed headers stay in memory for the answer and load again after it.
- A file that compiles again can lack a function that other files need. Clangwerk then takes it from the last object file.

## Code generation

In a debug build, TPDE generates machine code in a single pass and handles most files. LLVM does the rest, including builds with `-g`, because TPDE writes no debug information. mold links the program.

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

The compiler is about 8,000 lines of C++ in ten files, plus the patches:

| File | Purpose |
|---|---|
| `src/cwk.cpp` | Server, layers and compilers |
| `src/names.h` | Which files a header change affects |
| `src/part.h` | Function-level compilation in debug builds |
| `src/stored.h` | Function-level compilation in optimised builds |
| `src/changed.h` | Which optimised functions an edit affects |
| `src/view.h` | Which shared headers a file includes |
| `src/lines.h` | Code that depends on its line number |
| `src/keep.h` | Functions taken from the last object file |
| `src/join.h` | Joins the parts of a file |
| `src/coff.h` | Object files of Windows programs |
| `src/memory.h` | Allocator |
| `patches/` | Five patches for Clang and LLVM, two for TPDE |
