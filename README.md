<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/img/logo-dark.svg">
    <img src="docs/img/logo-light.svg" alt="Clangwerk" width="560">
  </picture>
</p>

### Ultra fast compiling for Clang.

[![Clang 23.1.8](https://img.shields.io/badge/Clang-23.1.8-262D3A?logo=llvm&logoColor=white)](https://github.com/llvm/llvm-project)
[![C++](https://img.shields.io/badge/C%2B%2B-98%20to%2026-00599C?logo=cplusplus&logoColor=white)](https://clang.llvm.org/cxx_status.html)
[![platform](https://img.shields.io/badge/Linux-x86--64-555?logo=linux&logoColor=white)](docs/platforms.md)

---

Clangwerk is a debug-build compiler for C++. It keeps Clang in memory between
builds, generates each function once per program, and after an edit compiles
the functions that changed. In RocksDB, 351 files, an edited function runs
**0.14 s** after the call.

- **Language:** Clang 23's own parser, checks and messages
- **Standard library:** the system's libstdc++, unchanged
- **Changes to Clang:** four patches, 254 added lines
- **System:** x86-64 Linux; Windows through WSL2

## Performance

RocksDB 10.10.1, debug build, from the call to the linked program.
Ryzen 9 5950X, 32 threads.

| | Clang 23 | FTLC 0.4.28 | Clangwerk |
|---|---:|---:|---:|
| Edit in a function body | TODO | 2.09 s | **0.14 to 0.34 s** |
| Other edits of a large source file | TODO | 2.09 s | **0.39 to 0.58 s** |
| New function in a header with 218 users | TODO | 2.09 s | **0.03 s** |
| Build after `make clean` | TODO | 2.05 s | **0.24 s** |
| Build from nothing | TODO | 2.05 s | 3.0 s |

TODO other projects

[RESULTS.md](RESULTS.md) has the method, the CPU times and the steps in
between. `bench/28-projects.py` repeats the comparison.

## Quick start

```sh
sudo apt install git cmake ninja-build mold python3 g++      # Ubuntu 24.04
git clone https://github.com/bonninr/clangwerk && cd clangwerk
./build.sh --pgo --prefix ~/.local
```

`build.sh` downloads the upstream sources of LLVM and TPDE, applies the
patches and installs `cwk`. [docs/platforms.md](docs/platforms.md) covers other
distributions, Windows and macOS.

```sh
cwk -o app -- -std=c++20 -Iinclude src/*.cpp -lpthread && ./app
```

The same command after each edit builds the changes.

| Option | Effect |
|---|---|
| `-o FILE` | Name of the program |
| `-objdir DIR` | Folder for objects, `cwk.o` by default |
| `-j N` | Number of threads, all by default |
| `-exact` | Compiles every dependent file before the answer |
| `-fresh` | Ignores earlier builds |
| `-once` | One build, then the server ends |
| `-v` | Times and files of each step |
| `-stop` | Ends the server |

## Compatibility

- **C++ support:** Clang 23.1.8, C++98 to C++26
- **Standard library:** the system's libstdc++

## Techniques

**Explored by FTLC, also in Clangwerk**
- **Whole program:** one server knows all files, their headers and their functions
- **Headers:** one reading per header for all files
- **Library functions:** compilation on first use
- **Threads inside a file:** several compilers for the functions of one large file
- **Memory:** own allocator on 2 MB pages
- **Object code:** direct output, no assembler

**Components**
- **[Clang](https://github.com/llvm/llvm-project):** reads C++
- **[TPDE](https://github.com/tpde2/tpde):** writes machine code in a single pass
- **[mold](https://github.com/rui314/mold):** links the program

**Added after profiling Clang**
- **Forked compilers:** each file starts from a copy-on-write copy of a Clang that has the shared headers in memory
- **Function ownership:** a table in shared memory names one file per function; RocksDB's files ask for 218,913 inline and template functions, 66,025 of them different
- **Function bodies on demand:** Clang stores header functions as tokens and parses the ones that a file emits
- **Function-level edits:** new code for the changed functions, and a jump from the old code to the new
- **Background confirmation:** a whole compile after the answer, so that the objects equal those of a build from nothing
- **Change tracking by name:** a header edit compiles the files that mention what changed
- **Fork-aware allocator:** a third fewer page faults
- **Content check:** a changed time stamp with the same content causes no work

[docs/how-it-works.md](docs/how-it-works.md) describes each one.

## Tests

- **Same code:** 76,313 shared and 14,505 local functions and variables of RocksDB, equal to those of a build with one copy per file
- **Function edits:** random edits in all source files, and 55 edits of a file with static variables, lambdas, exceptions, threads and virtual functions
- **Header edits:** random edits, also while the files of the last edit still compile
- **Self-build:** `cwk` compiles its own source; the resulting `cwk` builds RocksDB

## Limits

- **Optimisation:** `-O0` only; use Clang for release builds
- **Flags:** one set for all files of a call
- **Sources:** C++ files; C files go in as objects or libraries
- **CPU time, build from nothing:** TODO CPU-seconds for RocksDB, 4.0 with FTLC
- **Targets:** x86-64 Linux; arm64 Linux and Windows are in development
- **Unused header functions:** an error in one that no file calls goes to `layers.log`; the build continues
- **Static variables in headers:** a file may initialise its own copy from a shared header that it does not include

## Licence

TODO

`patches/` changes LLVM and has LLVM's licence, Apache 2.0 with LLVM
exceptions.
