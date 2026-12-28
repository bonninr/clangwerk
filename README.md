<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/img/logo-dark.svg">
    <img src="docs/img/logo-light.svg" alt="Clangwerk" width="560">
  </picture>
</p>

<p align="center"><b>Ultra fast compiling for Clang.</b><br>Edit a function in a 351-file C++ project and run the new program <b>0.14 seconds</b> later.</p>

Clangwerk turns Clang into a compiler that keeps up with you. It keeps Clang alive between builds, generates each piece of code once for the whole program, and after an edit compiles only what changed, down to a single function. The language and the standard library stay those of Clang and your system.

| RocksDB, 351 files, debug build | Clang 23 | FTLC 0.4.28 | Clangwerk |
|---|---|---|---|
| Edit the body of a function | TODO | 2.09 s | **0.14-0.34 s** |
| Any other edit of a large source file | TODO | 2.09 s | **0.39-0.58 s** |
| New function in a header that 218 files use | TODO | 2.09 s | **0.03 s** |
| Build after `make clean` | TODO | 2.05 s | **0.24 s** |
| Build from nothing | TODO | 2.05 s | 3.0 s |

<sub>From the call to the linked program, on a Ryzen 9 5950X with 32 threads. [How it was measured](#measurements).</sub>

## Quick start

```sh
sudo apt install git cmake ninja-build mold python3 g++      # Ubuntu 24.04
git clone https://github.com/bonninr/clangwerk && cd clangwerk
./build.sh --pgo --prefix ~/.local
```

Give `cwk` your compiler flags and all source files. Call it again after each edit.

```sh
cwk -o app -- -std=c++20 -Iinclude src/*.cpp -lpthread && ./app
```

The first call starts a server that waits for the next one. `cwk -stop` ends it. Guides for each system are in [docs/platforms.md](docs/platforms.md).

## Clang's C++

Clang's own parser and semantic analysis read every line, and the standard library is the one that your system ships, unchanged. Close to two decades of work on Clang, and more on libstdc++, come along for free: language support, error messages, and code that already builds with Clang.

The speed comes from not doing the same work twice.

## How it gets there

### Ideas that FTLC explored too

| Technique | In FTLC | In Clangwerk |
|---|---|---|
| The whole program is one job | One process compiles all files together | One server knows all files. Each file still compiles on its own |
| Each header is read once | Results are kept with the macros they depended on | Files start from a live Clang that has read the shared headers |
| Library functions wait until they are used | Bodies of its own library | Bodies of every inline and template function in shared headers |
| Large files on several threads | Inside one process | Several processes share the functions of a file |
| Memory in large blocks and huge pages | Own allocator | Own allocator, made for processes that fork |
| No assembler | Writes the program itself | TPDE writes object files, mold links them |

### What it is made of

- **[Clang 23](https://github.com/llvm/llvm-project)** reads C++. Four small patches, 254 added lines, let it put work off until it is needed.
- **[TPDE](https://github.com/tpde2/tpde)** generates machine code in a single pass. LLVM takes over where TPDE does not reach.
- **[mold](https://github.com/rui314/mold)** links.

### What profiling added

- **Forked compilers**: a precompiled header without the file. Each compiler is a copy-on-write `fork()` of a Clang that has already read the headers.
- **One owner for each function**: 351 files ask for 218,913 inline and template functions, and 66,025 of them are different. A table in shared memory lets the first file that needs one generate it for all.
- **Bodies on demand**: function bodies in headers stay unread until some file emits them.
- **Function-level edits**: only the functions that changed compile. The old code jumps to the new code, and a whole compile confirms the result in the background.
- **Changes tracked by name**: a header edit recompiles the files that can notice it, not every file that includes it.
- **Idle threads split large files** during an edit.
- **Memory that suits forking**: a compiler never writes to pages of its parent, which removes a third of the page faults.

[docs/how-it-works.md](docs/how-it-works.md) explains each one.

## Measurements

TODO table of projects

| | Clang | FTLC | Clangwerk |
|---|---|---|---|
| CPU time, RocksDB from nothing | TODO | 4.0 s | TODO |
| Optimised builds | yes | yes | debug only |
| Targets | all of LLVM's | x86-64, arm64, WebAssembly; Linux, macOS, Windows | x86-64 Linux |

- **Same edits, same machine, same flags** for all three. Clang gets 32 threads, dependency tracking and mold. `bench/28-projects.py` repeats everything.
- **Every program is run** after every build, and its output is compared.
- More figures and findings: [RESULTS.md](RESULTS.md).

## Is the program right?

- **Same code**: with each function generated once, the 76,313 shared and 14,505 local functions and variables of RocksDB match a build in which every file makes its own. 0 differ.
- **Edits**: random edits of functions and headers, awkward C++ (static variables, lambdas, exceptions, threads, virtual functions), and edits that arrive while the last ones still compile. The scripts are in `bench/`.
- **It builds itself**: `cwk` compiles its own source, and the result builds RocksDB.

## Limits

- Debug builds (`-O0`). For a release, use Clang with the same flags.
- All files of one call share the same flags. C++ sources only.
- `-g` is not tested yet.
- Until the background compile ends, a second or two, line numbers in functions that did not change can be those from before the edit.

## Next

- arm64 Linux and Windows programs as targets
- Debug information
- Reading `compile_commands.json`, with flags per file

## Licence

TODO

Clang and LLVM, TPDE and mold are projects of their own authors. The files in `patches/` change LLVM and are under its licence, Apache 2.0 with LLVM exceptions.
