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

Clangwerk is a C++ compiler for fast debug builds. It keeps Clang in memory, generates each function once per program and recompiles only what changes. In RocksDB, a project of 351 files, a function edit reaches the linked program in **0.14 to 0.34 s**.

- **Front end:** Clang 23.1.8 with four small patches
- **Standard library:** system libstdc++
- **Platform:** x86-64 Linux

## Performance

RocksDB 10.10.1, debug build, Ryzen 9 5950X with 32 threads. Times run from the call to the linked program.

| | Clang 23 | FTLC 0.4.28 | Clangwerk |
|---|---:|---:|---:|
| Function edit | TODO | 2.09 s | **0.14 to 0.34 s** |
| Other edit, large source file | TODO | 2.09 s | **0.39 to 0.58 s** |
| New function in a header, 218 dependent files | TODO | 2.09 s | **0.03 s** |
| Rebuild after `make clean` | TODO | 2.05 s | **0.24 s** |
| First build | TODO | 2.05 s | 3.0 s |

TODO other projects

Method and further figures are in [RESULTS.md](RESULTS.md).

## Quick start

```sh
sudo apt install git cmake ninja-build mold python3 g++      # Ubuntu 24.04
git clone https://github.com/bonninr/clangwerk && cd clangwerk
./build.sh --pgo --prefix ~/.local
```

The script builds from upstream LLVM and TPDE sources. Other systems are in [docs/platforms.md](docs/platforms.md).

```sh
cwk -o app -- -std=c++20 -Iinclude src/*.cpp -lpthread && ./app
```

Run the same command after each edit.

| Option | Effect |
|---|---|
| `-o FILE` | Program name |
| `-objdir DIR` | Object folder, default `cwk.o` |
| `-j N` | Threads, default all |
| `-exact` | Full recompile of dependent files before linking |
| `-fresh` | No reuse of earlier builds |
| `-once` | Single build without a resident server |
| `-v` | Timing of each step |
| `-stop` | Server shutdown |

## Compatibility

Clangwerk uses the Clang front end and the system standard library.

## Techniques

**Explored by FTLC**
- **Whole program:** one server for all files
- **Headers:** one parse per program
- **Library functions:** compiled on first use
- **Large files:** split across idle threads
- **Memory:** custom allocator on 2 MB pages
- **Object code:** written directly, no assembler

**Components**
- **[Clang](https://github.com/llvm/llvm-project):** C++ front end
- **[TPDE](https://github.com/tpde2/tpde):** single-pass code generator
- **[mold](https://github.com/rui314/mold):** linker

**Added after profiling**
- **Forked compilers:** copy-on-write Clang processes with the headers already parsed
- **Function ownership:** one file generates each shared function, 66,025 in RocksDB from 218,913 requests
- **Lazy bodies:** header functions stay unparsed until a file needs them
- **Function patching:** the old code jumps to the new code
- **Background check:** a full recompile follows each quick result
- **Name tracking:** files that mention a header change compile first, the rest in the background
- **Fork-aware allocator:** a third fewer page faults
- **Content hashes:** a new time stamp alone triggers no work

[docs/how-it-works.md](docs/how-it-works.md) explains each technique.

## Tests

- **First build:** 90,818 functions and variables of RocksDB match a build without sharing
- **Edits:** random function and header changes, also during background work
- **C++ cases:** 55 edits with static variables, lambdas, exceptions, threads and virtual functions
- **Self-build:** a Clangwerk compiled by Clangwerk builds RocksDB

## Limits

- **Optimisation:** `-O0` only
- **Flags:** one set per program
- **Sources:** C++ only
- **CPU time, first build of RocksDB:** TODO s, FTLC 4.0 s
- **Unused header functions:** errors appear in `layers.log` only
- **Static variables in shared headers:** some files may initialise an extra copy

arm64 Linux and Windows targets are in development.

## Licence

TODO

`patches/` changes LLVM under the LLVM licence, Apache 2.0 with LLVM exceptions.
