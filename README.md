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

Fast debug builds with Clang. RocksDB, 351 files, rebuilds in **0.14 to 0.34 s** after a function edit.

## Performance

RocksDB 10.10.1, `-O0`, Ryzen 9 5950X.

| | Clang 23 | FTLC 0.4.28 | Clangwerk |
|---|---:|---:|---:|
| Function edit | TODO | 2.09 s | **0.14 to 0.34 s** |
| Other edit, large file | TODO | 2.09 s | **0.39 to 0.58 s** |
| Header edit | TODO | 2.09 s | 0.03 to 4.5 s |
| After `make clean` | TODO | 2.05 s | **0.24 s** |
| Full build | TODO | 2.05 s | 3.0 s |
| CPU, full build | TODO | 4.0 s | TODO |

TODO other projects

[All results](RESULTS.md)

## Quick start

```sh
sudo apt install git cmake ninja-build mold python3 g++      # Ubuntu 24.04
git clone https://github.com/bonninr/clangwerk && cd clangwerk
./build.sh --pgo --prefix ~/.local
```

[Other systems](docs/platforms.md)

```sh
cwk -o app -- -std=c++20 -Iinclude src/*.cpp -lpthread && ./app
```

Same command to rebuild.

| Option | |
|---|---|
| `-o` | Output |
| `-objdir` | Objects, default `cwk.o` |
| `-j` | Jobs |
| `-exact` | Full recompile before linking |
| `-fresh` | No reuse |
| `-once` | No server |
| `-v` | Timings |
| `-stop` | Stop server |

## Compatibility

Clang front end, system libstdc++.

## How it works

Also in FTLC:

- Whole-program compilation
- Header reuse
- Lazy library functions
- Threads within a file
- Huge pages
- No assembler

Added after profiling:

- Forked Clang, no PCH
- Deduplication, 218,913 to 66,025 functions
- Lazy body parsing
- Function patching
- Background recompile
- Name-based header invalidation
- Copy-on-write allocator
- Content hashing

[Details](docs/how-it-works.md)

Built with [Clang](https://github.com/llvm/llvm-project), [TPDE](https://github.com/tpde2/tpde) and [mold](https://github.com/rui314/mold).

## Tests

- 90,818 identical RocksDB symbols
- Random edits
- 55 C++ edge cases
- Self-hosting

## Limits

- `-O0`, C++, x86-64 Linux
- One flag set per program
- Non-fatal errors in unused header functions
- Duplicate initialisation of some header statics

arm64 and Windows in progress.

## Licence

TODO

`patches/` changes LLVM under the LLVM licence, Apache 2.0 with LLVM exceptions.
