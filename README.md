<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/img/logo-dark.svg">
    <img src="docs/img/logo-light.svg" alt="Clangwerk" width="560">
  </picture>
</p>

# Clangwerk: ultra fast compiling for Clang

[![Clang 23.1.8](https://img.shields.io/badge/Clang-23.1.8-262D3A?logo=llvm&logoColor=white)](https://github.com/llvm/llvm-project)
[![C++](https://img.shields.io/badge/C%2B%2B-98%20to%2026-00599C?logo=cplusplus&logoColor=white)](https://clang.llvm.org/cxx_status.html)
[![platform](https://img.shields.io/badge/Linux-x86--64-555?logo=linux&logoColor=white)](docs/platforms.md)

Clangwerk is an optimized fork of Clang. It adds techniques seen in [FTLC](https://github.com/rysana-os/ftlc) and several improvements of its own, and compiles up to **TODO times faster** than standard Clang in debug builds. After you edit a function in RocksDB, a project of 351 files, the new program is ready in **0.14 to 0.34 s**.

It consists of four patches to Clang 23, a server that keeps parsed headers in memory between builds, the [TPDE](https://github.com/tpde2/tpde) code generator and the [mold](https://github.com/rui314/mold) linker. You call it like a compiler, with your flags and all your source files.

Clangwerk keeps the Clang front end, which thousands of contributors have worked on since 2007, and the standard library already on your system. The patches add about 250 lines.

## Performance

We timed debug builds (`-O0`) of RocksDB 10.10.1 on a Ryzen 9 5950X with 32 threads. The times run from the command to the linked program.

| | Clang 23 | FTLC 0.4.28 | Clangwerk |
|---|---:|---:|---:|
| Function edit | TODO | 2.09 s | **0.14 to 0.34 s** |
| Large-file edit | TODO | 2.09 s | **0.39 to 0.58 s** |
| Header edit | TODO | 2.09 s | 0.03 to 4.5 s |
| After `make clean` | TODO | 2.05 s | **0.24 s** |
| Full build | TODO | 2.05 s | 3.0 s |
| Full build CPU time | TODO | 4.0 s | TODO |

TODO other projects

Header edits take longer when more files use what changed. [RESULTS.md](RESULTS.md) lists every measurement.

## Quick start

The build script downloads LLVM and TPDE, applies the patches and installs `cwk` in `~/.local`. These commands are for Ubuntu 24.04. The [platform guide](docs/platforms.md) covers other systems.

```sh
sudo apt install git cmake ninja-build mold python3 g++
git clone https://github.com/bonninr/clangwerk && cd clangwerk
./build.sh --pgo --prefix ~/.local
```

Go to your project and give `cwk` your compiler flags and all the source files. Repeat the same command after each edit.

```sh
cwk -o app -- -std=c++20 -Iinclude src/*.cpp -lpthread && ./app
```

The first call leaves a server running, which makes the next builds fast. `cwk -stop` ends it.

## Options

Options for `cwk` come before the `--`. Everything after it goes to Clang and the linker.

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

Clangwerk compiles any C++ version that Clang 23 does, because Clang still reads every line. The patches change when Clang does its work and leave the language rules alone. FTLC has its own front end, runtime and standard library.

| | Clang 23 | Clangwerk | FTLC 0.4.28 |
|---|---|---|---|
| C++ versions | C++98 to C++26 | C++98 to C++26 | C++23, parts of C++26 |
| C | Yes | No | Yes |
| Standard library | System | System | Own |
| Prebuilt libraries | Yes | Yes | No |
| Optimised builds | Yes | No | Yes |
| Target systems | All LLVM targets | x86-64 Linux | Linux, macOS, Windows, WebAssembly |

### Popular projects

We compiled 15 projects with the same flags in all three compilers. RocksDB, z3, cppcheck and flatbuffers are larger examples. The others are the most-starred C++ projects on GitHub under 20 MB that configure on a plain Ubuntu system. Clang compiles every file.

| Project | Files | Clangwerk compiles | FTLC compiles |
|---|---:|---:|---:|
| googletest | 1 | 1 | 1 |
| MyTinySTL | 1 | 1 | 1 |
| jsoncpp | 4 | 4 | 4 |
| EASTL | 10 | 10 | 10 |
| CPlusPlusThings | 15 | 15 | 15 |
| fmt | 21 | 21 | 16 |
| meshoptimizer | 21 | 21 | 21 |
| flatbuffers | 37 | 37 | 3 |
| leveldb | 38 | 38 | 38 |
| ninja | 38 | 38 | 37 |
| gperftools | 39 | 39 | 36 |
| cppcheck | 87 | 87 | 84 |
| BitNet | 165 | 165 | 164 |
| RocksDB | 351 | 351 | 350 |
| z3 | 905 | 905 | 839 |
| **Total** | **1,733** | **1,733** | **1,619** |

RocksDB, leveldb, flatbuffers, cppcheck and z3 also link with Clangwerk, and the programs print the same as with Clang.

For the counts, we compiled each file on its own. `bench/29-popular.py` repeats the test for the small projects.

## How it works

In a debug build, Clang spends most of its time parsing the same headers and compiling the same inline functions again for every file. Clangwerk does that work once for the whole program. After an edit, it compiles what the edit affects and reuses the rest. [How Clangwerk works](docs/how-it-works.md) has the details.

### Techniques seen in FTLC

FTLC is a separate C++ compiler built for speed. These ideas work in Clang too:

- The whole program is one job, so files can share results.
- Each header needs parsing only once.
- Library functions compile only when the program uses them.
- Several threads can work on one large file.
- Memory comes from huge pages.
- The code generator writes object files directly, without an assembler.

### Improvements to Clang

Profiling Clang on RocksDB showed where the rest of the time went, which led to these changes:

- Compiler processes fork from a running Clang that has already parsed the headers. This replaces precompiled headers.
- One file compiles each inline or template function for all the others.
- Clang parses function bodies in headers when it first needs them.
- After an edit inside a function, only that function compiles. The old code jumps to the new code.
- A background recompile then replaces the patched object files.
- After a header edit, the files that mention the changed names compile first.
- The memory allocator avoids page copies after a fork.
- `cwk` compares files by content, so a new time stamp alone triggers no work.

## Tests

The scripts in `bench/` make random edits to RocksDB and compare the result with a full build. Another set edits code with statics, lambdas, exceptions, threads and virtual functions. Clangwerk also compiles itself.

## Limits

Clangwerk is for the edit and test cycle. Use Clang for release builds.

- It compiles C++ at `-O0` only.
- It runs on x86-64 Linux. Targets for arm64 Linux and Windows are in progress.
- All files share one set of flags.
- An error in an unused header function goes to `layers.log` and does not stop the build.
- Some files may initialise an extra copy of a static variable from a header.

## Licence

TODO

The files in `patches/` change LLVM and use its licence, Apache 2.0 with LLVM exceptions.
