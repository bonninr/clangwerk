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

Clangwerk rebuilds a large C++ project in a fraction of a second after most edits. In RocksDB (351 files), changing a function takes **0.14 to 0.34 s** including the link.

It is Clang 23 with four small patches, running as a server that remembers the last build. It handles debug builds on x86-64 Linux and leaves release builds to plain Clang.

## Performance

RocksDB 10.10.1 at `-O0` on a Ryzen 9 5950X, from the command to the linked program:

| | Clang 23 | FTLC 0.4.28 | Clangwerk |
|---|---:|---:|---:|
| Function edit | TODO | 2.09 s | **0.14 to 0.34 s** |
| Large-file edit | TODO | 2.09 s | **0.39 to 0.58 s** |
| Header edit | TODO | 2.09 s | 0.03 to 4.5 s |
| After `make clean` | TODO | 2.05 s | **0.24 s** |
| Full build | TODO | 2.05 s | 3.0 s |
| Full build CPU time | TODO | 4.0 s | TODO |

TODO other projects

[RESULTS.md](RESULTS.md) has the full measurements.

## Quick start

Build Clangwerk from the upstream LLVM and TPDE sources. There are guides for [other systems](docs/platforms.md).

```sh
sudo apt install git cmake ninja-build mold python3 g++      # Ubuntu 24.04
git clone https://github.com/bonninr/clangwerk && cd clangwerk
./build.sh --pgo --prefix ~/.local
```

Then give `cwk` your compiler flags and all source files:

```sh
cwk -o app -- -std=c++20 -Iinclude src/*.cpp -lpthread && ./app
```

Run the same command after each edit. The first call leaves a server running, and `cwk -stop` ends it.

| Option | |
|---|---|
| `-o` | Output file |
| `-objdir` | Object directory, `cwk.o` by default |
| `-j` | Number of jobs |
| `-exact` | Recompile all dependent files before linking |
| `-fresh` | Ignore earlier builds |
| `-once` | Exit after one build |
| `-v` | Print timings |

## Compatibility

Clangwerk parses with Clang itself and uses the libstdc++ on your system. Language support and error messages are those of Clang 23.

## How it works

A debug build spends most of its time parsing the same headers and compiling the same inline functions in every file. Clangwerk does that work once per program, and after an edit it repeats only what the edit affects.

[FTLC](https://github.com/rysana-os/ftlc) explored several of the techniques used here:

- Compiling the whole program as one job
- Parsing each header once
- Compiling library functions only when used
- Putting several threads on one large file
- Keeping memory on huge pages
- Writing object files without an assembler

Profiling Clang led to the rest:

- Compilers fork from a live Clang that has the headers parsed
- Each inline or template function compiles in one file only
- Header function bodies stay unparsed until needed
- Edited functions recompile alone, with a jump from the old code to the new
- A background recompile then replaces the patched objects
- Header edits first recompile the files that mention the changed names
- The allocator avoids page copies after a fork
- Content hashes keep `touch` from triggering a rebuild

[TPDE](https://github.com/tpde2/tpde) generates the machine code and [mold](https://github.com/rui314/mold) links it. [How Clangwerk works](docs/how-it-works.md) goes into detail.

## Tests

The scripts in `bench/` apply random edits to RocksDB and compare the result with a full build. A second set covers statics, lambdas, exceptions, threads and virtual functions. Clangwerk also builds itself.

## Limits

- C++ debug builds only (`-O0`)
- One set of flags for all files
- Errors in unused header functions go to `layers.log` and do not stop the build
- Some files may initialise an extra copy of a static variable from a header

Targets for arm64 Linux and Windows are in progress.

## Licence

TODO

`patches/` changes LLVM under the LLVM licence, Apache 2.0 with LLVM exceptions.
