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

Clang for the edit-build-run loop. In RocksDB (351 files), a function edit rebuilds and links in **0.14 to 0.34 s**.

Debug builds only, x86-64 Linux. Clang 23.1.8 with four small patches, TPDE for code generation, mold for linking.

## Performance

RocksDB 10.10.1 at `-O0`, Ryzen 9 5950X, 32 threads, linking included.

| | Clang 23 | FTLC 0.4.28 | Clangwerk |
|---|---:|---:|---:|
| Function edit | TODO | 2.09 s | **0.14 to 0.34 s** |
| Other edit, large source file | TODO | 2.09 s | **0.39 to 0.58 s** |
| New function in a header, 218 dependent files | TODO | 2.09 s | **0.03 s** |
| Rebuild after `make clean` | TODO | 2.05 s | **0.24 s** |
| Full build | TODO | 2.05 s | 3.0 s |
| CPU time, full build | TODO | 4.0 s | TODO |

TODO other projects

More in [RESULTS.md](RESULTS.md).

## Quick start

```sh
sudo apt install git cmake ninja-build mold python3 g++      # Ubuntu 24.04
git clone https://github.com/bonninr/clangwerk && cd clangwerk
./build.sh --pgo --prefix ~/.local
```

This builds LLVM and TPDE from upstream sources. [Other systems](docs/platforms.md)

```sh
cwk -o app -- -std=c++20 -Iinclude src/*.cpp -lpthread && ./app
```

Same command for every rebuild.

| Option | |
|---|---|
| `-o FILE` | Output binary |
| `-objdir DIR` | Object directory, default `cwk.o` |
| `-j N` | Jobs, default all threads |
| `-exact` | Recompile all dependents before linking |
| `-fresh` | Ignore previous builds |
| `-once` | No resident server |
| `-v` | Timings |
| `-stop` | Stop the server |

## Compatibility

Real Clang front end, stock libstdc++.

## How it works

Ideas also found in FTLC:

- Whole-program compilation in one job
- Headers parsed once
- Library functions compiled on first use
- Large files split between threads
- Bump allocation on huge pages
- Object files without an assembler

Added after profiling Clang:

- `fork()` from a live Clang with the headers parsed, no PCH
- Each inline or template function compiled once: 66,025 in RocksDB, down from 218,913
- Header function bodies parsed on demand
- Function-level recompilation, old code patched with a jump to the new
- Full recompile in the background after each quick one
- Header edits tracked by name, so most dependents can wait
- Allocator tuned for copy-on-write, a third fewer page faults
- Content hashes, so `touch` triggers no rebuild

[Details](docs/how-it-works.md)

Built with [Clang](https://github.com/llvm/llvm-project), [TPDE](https://github.com/tpde2/tpde) and [mold](https://github.com/rui314/mold).

## Tests

- All 90,818 functions and variables in RocksDB match a build without sharing
- Random function and header edits, including edits during background work
- 55 edits around statics, lambdas, exceptions, threads and virtual functions
- Self-hosting, including a RocksDB build with the result

## Limits

- `-O0` only
- C++ only, one set of flags per program
- Errors in unused header functions go to `layers.log`
- Some files may initialise an extra copy of a header static
- arm64 Linux and Windows targets in progress

## Licence

TODO

`patches/` changes LLVM under the LLVM licence, Apache 2.0 with LLVM exceptions.
