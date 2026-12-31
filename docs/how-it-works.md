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

## Optimised builds

With `-O1` and above, LLVM optimises the code and generates the machine code. This takes most of the time of a build, so Clangwerk avoids repeating it:

- A full build compiles only functions that the program can reach. After parsing, each compiler lists what the functions of its file use. Clangwerk follows these lists from `main`, from start-up code and from functions that a library can call. The compilers then leave out the rest. After linking, a low-priority compile of the complete files prepares later edits.
- One file compiles each function that is too large for inlining. Smaller ones stay in every file that uses them until the inliner has run. Then one file keeps the copy that remains.
- Several processes share a large file. Each one optimises some of its functions and can inline the others. Clangwerk keeps the machine code of each part under a hash of its input. Parts without changes need no work.
- Each file keeps its code from before the optimiser. After an edit of a function body, Clang compiles that function alone and puts it into the kept code.
- The optimiser reports which functions it inlined and what it assumed about others. Clangwerk stores this next to each object file. After an edit, LLVM optimises only the changed function and the functions that contain or rely on it. Their machine code replaces the old one in the object file.
- An edited function body in a header goes to every file that inlines the function. The parsed headers stay in memory for the answer and load again after it.
- A file that compiles again can lack a function that other files need. Clangwerk then takes it from the last object file.

Shared libraries, `-rdynamic` and builds that link other object files or static libraries keep all functions. `-keep-all` does this for any build. A function that the program looks up by name with `dlsym` needs one of these options.

## Code generation

In a debug build, TPDE generates machine code in a single pass and handles most files. LLVM does the rest, including builds with `-g`, because TPDE writes no debug information. With `-backend llvm`, LLVM generates the code of all files. A change of this option starts a full build. mold links the program.

## Memory

A fork is cheap until its process writes to inherited pages. The allocator therefore gives a new process fresh memory, and Clang hash tables get spare room before a fork (patch 0002). Code and data sit on 2 MB pages.

## Cache

Clangwerk keeps hard links to the last good build in `~/.cache/cwk`. A rebuild after `make clean` or a server restart starts from there. Set `CWK_CACHE=` to turn this off.

## Library process

The headers of the C++ library take most of the time of a small build. After the first build of a program, a background process reads these headers once and waits. The next first build with the same options starts as a fork of that process, also in another folder. Up to three such processes exist, one for each set of options. Each one ends after an hour without use, or when one of its headers changes. `CWK_LIBRARY=0` turns this off, and `CWK_LIBRARY=DIR` chooses the folder for the sockets. The default folder is `~/.cache/cwk/library`.

## Live update

With `-live`, each function starts with an empty instruction of five bytes (TPDE patch 0006). A small runtime in the program waits on a socket for new code.

After an edit, `cwk` compares each function of the changed files with the one that the process has. It writes the changed functions into free memory near the program and resolves their references. Existing functions and variables keep their addresses, so pointers to them stay valid. A single write then turns the empty instruction of each old function into a jump to the new one, and no thread has to stop. This happens before the linker runs.

New global variables get their memory and their start-up code in the same step. Exceptions pass through new functions, because the runtime registers their unwind tables.

For each file, `cwk` also notes the layout of its classes, the values of its enumerators and the types of its variables. If one of these changes, it asks for a restart. The comparison is always with the code in the process, so undoing the edit is enough to go on.

`cwk` identifies the build of a process by its program file. It keeps hard links to the object files of each build that still runs.

## Tried and dropped

Measurements on RocksDB ruled out these ideas:

| Idea | Result |
|---|---|
| AVX2 in the lexer | Lexing takes only 2.4 % of the time |
| Splitting large files in full builds | 13 % slower, since all threads are already busy |

## Source

The compiler is about 11,700 lines of C++ in fifteen files, plus the patches:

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
| `src/library.h` | Library process |
| `src/live.h` | Live update |
| `src/live-agent.h` | Runtime in the program for live update |
| `src/memory.h` | Allocator |
| `patches/` | Five patches for Clang and LLVM, six for TPDE |
