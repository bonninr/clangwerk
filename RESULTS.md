# Measurements

Date: 27-28 December 2026. Machine: AMD Ryzen 9 5950X, 16 cores, 32 threads, 128 GB, rented.
System: Ubuntu 24.04.5 in a container, Linux 7.0, glibc 2.39, libstdc++ 14.2, mold 2.30.
Project: RocksDB 10.10.1, 351 files, `-O0` unless stated. Compilers: Clang 23.1.8, FTLC 0.4.28, TPDE 0f48fc6.
All builds of the same program gave the same output. Scripts: `bench/`.

## Clean build

| Build | Wall time | CPU |
|---|---|---|
| Clang (apt package) | 55.9 s | 1,646 s |
| Clang + PCH | 9.35 s | 244 s |
| Clang + PCH, with patch 0001 | 7.25 s | 182 s |
| Clang + PCH + TPDE | 8.6 s | 225 s |
| cwk, one process per file, from nothing | 7.8 s | 90 s |
| cwk, shared headers already loaded | 3.5 s | 86 s |
| cwk with patches 0001-0003, Clang built with PGO and ThinLTO, from nothing | 4.0 s | 47 s in the compilers |
| The same with patch 0004, from nothing | 3.3 s | 52 s in the compilers |
| The same, all objects deleted, headers loaded | 2.8 s | 54 s in the compilers |
| FTLC, 350 files | 2.05 s | 4.0 s |
| Clang `-O3`, 353 files | 69.2 s | 2,029 s |
| FTLC `-O3`, 350 files | 2.65 s | 10.6 s |

- The PCH rows leave out the 5 s that build the PCH.
- The FTLC builds leave out `backup_engine.cc`.
- The first two cwk rows use Clang without profile-guided optimisation.

### What each step gave, from nothing

Same machine, same day, two to four runs each. CPU is the time of the compilers, without the header processes.

| Step | Clang without PGO | Clang with PGO and ThinLTO | CPU with PGO |
|---|---|---|---|
| Layers of shared headers | 7.8 s | 5.42 s | 48 + 18 s |
| Functions from headers generated once for the program | 6.95 s | 4.79 s | 34 + 16 s |
| Files start while headers load, memory back on large pages | 6.58 s | not measured | |
| Template functions instantiated on demand | 5.68 s | 3.94-4.04 s | 35 + 12 s |
| Inline functions from headers read on demand | 4.85 s | 3.37-3.42 s | 39 + 11 s |
| Template functions read on demand too | 4.72 s | 3.29-3.31 s | 41 + 11 s |

- CPU is given as user + kernel.
- Loading the shared headers takes 1.29 s of the 3.3 s, on one thread. It was 2.04 s before patch 0004.

## Edits, end to end

Time of the whole command, from the call to the linked program. Clang inside cwk is built with PGO and ThinLTO.

| Case | Compiled before the answer | cwk | FTLC |
|---|---|---|---|
| Nothing changed | 0 | 0.03 s | 0.03 s |
| `util/coding.cc`, body of a function | 1 | 0.14 s | 2.09 s |
| `cache/lru_cache.cc`, body of a function | 1 | 0.16 s | |
| `db/memtable.cc`, body of a function | 1 | 0.17 s | |
| `db/compaction/compaction_job.cc`, body of a function | 1 | 0.21 s | 2.08 s |
| `options/options_helper.cc`, body of a function | 1 | 0.24 s | |
| `table/block_based/block_based_table_reader.cc`, body of a function | 1 | 0.34 s | |
| `db/db_impl/db_impl.cc`, body of a function | 1 | 0.20 s | 2.09 s |
| `db/version_set.cc`, body of a function | 1 | 0.23 s | 2.10 s |
| `db/db_impl/db_impl.cc`, anything else | 1 | 0.73 s | 2.09 s |
| `db/version_set.cc`, anything else | 1 | 0.76 s | 2.10 s |
| `util/coding.h`, new function | 0 of 218 | 0.03 s | 2.09 s |
| `util/coding.h`, body of `PutFixed32` | 1 of 218 | 0.17 s | 2.09 s |
| `include/rocksdb/slice.h`, body of `starts_with` | 2 of 328 | 0.45 s | |
| `db/version_set.h`, new method | 0 of 99 | 0.03 s | 2.09 s |
| `db/version_set.h`, body of a method | 2 of 100 | 0.63 s | 2.09 s |
| `db/compaction/compaction_job.h`, new member | 4 of 64 | 0.65 s | |
| `include/rocksdb/options.h`, comment | 0 of 274 | 0.03 s | |
| `monitoring/instrumented_mutex.h`, new member | 178 of 178 | 3.24 s | |
| `util/fastrange.h`, body of `Fn` | 81 of 229 | 4.50 s | |
| Everything, from nothing | 351 | 3.3 s | 2.05 s |

- `.cc` rows are the middle of three runs, header rows are single runs. FTLC figures are the middle of three edits, for any edit of the file. Empty cells were not measured.
- The rows for headers and "anything else" are from before patch 0004.
- If only bodies of functions changed, cwk compiles just those functions (`src/part.h`). The old code of each one starts with a jump to the new one. The whole file compiles in the background right after the answer, and then the object is again what a build from nothing makes.
- Until then, line numbers in functions that did not change can be those of before the edit.
- Of the 0.14-0.34 s, linking takes 0.11 s.
- After a header edit, cwk compiles the files that can notice it, answers, and compiles the other files that include the header in the background.
- The last two header rows are wide cases, where most of the time goes into compiling many files: a type that most classes contain, and a function that a template of many files is built on.

## Optimised builds

Times with `-O3`, on two Intel Xeon Gold 6152 processors with 42 threads available. The speed of this machine changes with the load of its other users. For Jolt Physics and Bullet, the three compilers therefore took turns. For RocksDB, FTLC and Clangwerk took turns with the full builds. The RocksDB edits and all RocksDB times of Clang are from separate runs on the same machine. Each time is the middle of three runs. Clang made each full build once.

| | Clang 23 | FTLC 0.5.3 | Clangwerk |
|---|---:|---:|---:|
| RocksDB, small source file | 0.65 s | 4.38 s | **0.13 s** |
| RocksDB, source file of 3,000 lines | 6.01 s | 4.38 s | **0.48 s** |
| RocksDB, largest source file | 9.68 s | 4.38 s | **0.28 s** |
| RocksDB, comment in a header | – | 4.38 s | **0.04 s** |
| RocksDB, inline method in a header | 12.52 s | 4.38 s | **0.38 s** |
| RocksDB, new member in a header | – | 4.38 s | **1.63 s** |
| RocksDB, header that most files use | 24.67 s | 4.38 s | **0.22 s** |
| RocksDB, full build | 30.48 s | **4.38 s** | 6.57 s |
| Jolt Physics, source file | 1.99 s | 4.67 s | **0.13 s** |
| Jolt Physics, header that few files use | 4.05 s | 4.78 s | **0.18 s** |
| Jolt Physics, header that all files use | 10.51 s | 5.38 s | **1.15 s** |
| Jolt Physics, full build | 10.49 s | 4.60 s | **3.53 s** |
| Bullet, source file | 0.72 s | 0.73 s | **0.08 s** |
| Bullet, header that few files use | 1.12 s | 0.72 s | **0.17 s** |
| Bullet, header that all files use | 4.16 s | 0.75 s | **0.37 s** |
| Bullet, full build | 4.20 s | **0.70 s** | 1.85 s |

The edits of Jolt Physics and Bullet change the body of a function in one source file or in one header (`bench/38-same-files.py`). The edits of RocksDB are in `bench/35-optimized-edits.py`. After an edit, Clang compiles the files that include the edited one, as Ninja would. FTLC compiles the complete program, so its RocksDB edits show the time of a full build. FTLC also has a cache, which is off by default. With `--cache`, an unchanged program takes 0.02 to 0.06 s, an edit of RocksDB with `-O3` takes 3.6 to 4.0 s, and the other edits take about as long as in the tables. A dash stands for a time that we did not measure.

The same runs with `-O0`.

| | Clang 23 | FTLC 0.5.3 | Clangwerk |
|---|---:|---:|---:|
| RocksDB, small source file | 0.68 s | 2.92 s | **0.15 s** |
| RocksDB, source file of 3,000 lines | 4.40 s | 2.92 s | **0.29 s** |
| RocksDB, largest source file | 5.52 s | 2.92 s | **0.21 s** |
| RocksDB, comment in a header | – | 2.92 s | **0.09 s** |
| RocksDB, inline method in a header | 9.75 s | 2.92 s | **0.36 s** |
| RocksDB, new member in a header | – | 2.92 s | **0.79 s** |
| RocksDB, header that most files use | 23.36 s | 2.92 s | **0.45 s** |
| RocksDB, full build | 26.38 s | **2.92 s** | 3.81 s |
| Jolt Physics, source file | 1.47 s | 3.54 s | **0.09 s** |
| Jolt Physics, header that few files use | 2.04 s | 3.57 s | **0.14 s** |
| Jolt Physics, header that all files use | 7.47 s | 3.74 s | **0.98 s** |
| Jolt Physics, full build | 7.39 s | 3.55 s | **2.46 s** |
| Bullet, source file | 0.47 s | 0.53 s | **0.06 s** |
| Bullet, header that few files use | 0.53 s | 0.54 s | **0.07 s** |
| Bullet, header that all files use | 1.58 s | 0.52 s | **0.07 s** |
| Bullet, full build | 1.57 s | **0.54 s** | 0.79 s |

## Full builds from `main`

With `-O1` and above, a full build of Clangwerk 0.1.1 compiles the functions that the program can reach from `main`. `-keep-all` compiles everything, as Clang does.

The table shows full builds with `-O3` of a library together with one program that uses it. Each time is the middle of three runs on an Intel Core i7-14700K. Every build had 8 threads on 8 performance cores.

| Library and program | Files | Clang 23 | Clangwerk `-keep-all` | Clangwerk |
|---|---:|---:|---:|---:|
| Bullet, `HelloWorld` | 174 | 6.33 s | 2.58 s | **1.25 s** |
| Jolt Physics, `HelloWorld` | 159 | 12.87 s | 3.04 s | **2.38 s** |
| Jolt Physics, `UnitTests` | 248 | 23.80 s | 6.55 s | **6.45 s** |
| RocksDB, `simple_example` | 349 | 75.48 s\* | 13.08 s | **10.96 s** |

Clang ran once and compiled every file.

\* With another small program in place of `simple_example`.

The gain depends on the program. `HelloWorld` reaches 30% of the functions of Bullet, and `UnitTests` reaches 94% of Jolt Physics.

An edit of `DBImpl::Close` in RocksDB gives the new program in **0.19 s** on the same machine. Directly after a full build it takes 0.36 s, because the complete files still compile in the background. Both are the middle of three edits.

## Version 0.1.2

Date: 31 December 2026. Machine: AMD Ryzen 9 5950X, rented, Ubuntu 24.04 in a container. Every build had 8 threads on 8 cores. Clangwerk 0.1.2 was a build of the same source on that machine, and 0.1.1 was the package of the release.

Full builds of a library together with one program that uses it:

| Library and program | Files | Clangwerk 0.1.1 | Clangwerk 0.1.2 |
|---|---:|---:|---:|
| Bullet, `HelloWorld`, `-O0` | 174 | 0.54 s | **0.39 s** |
| Bullet, `HelloWorld`, `-O3` | 174 | 1.00 s | **0.87 s** |
| Jolt Physics, `HelloWorld`, `-O0` | 159 | 1.39 s | **0.96 s** |
| Jolt Physics, `HelloWorld`, `-O3` | 159 | 2.07 s | **1.98 s** |
| RocksDB, small program, `-O0` | 349 | 4.74 s | **4.59 s** |

The times of 0.1.2 are the middle of five runs, the others the middle of three. The first of the five runs starts without the library process. It took 0.50 s for Bullet with `-O0` and 1.09 s for Jolt Physics with `-O0`.

Small programs, the middle of seven runs:

| Program | Clang 23 | Clangwerk without the process | Clangwerk with the process |
|---|---:|---:|---:|
| One file with `<iostream>`, `-O0` | 0.143 s | 0.129 s | **0.026 s** |
| Two files, `-O0` | 0.341 s | 0.189 s | **0.066 s** |
| One file with `<iostream>`, `-O3` | 0.144 s | 0.133 s | **0.028 s** |
| Two files, `-O3` | 0.435 s | 0.268 s | **0.135 s** |

The column without the process has the times with `-once`. Clang ran as one command, which compiles the files one after the other.

Edits with Clangwerk 0.1.2, two of each kind:

| Edit | Bullet, `-O0` | Bullet, `-O3` | Jolt Physics, `-O3` |
|---|---:|---:|---:|
| Function | 0.03 s | 0.04 s | 0.07 to 0.08 s |
| Header that few files use | 0.03 s | 0.07 s | 0.04 s |
| Header that all files use | 0.03 s | 0.37 to 0.41 s | 0.80 to 0.98 s |

## Live update

Date: 31 December 2026. Clangwerk: branch `live`, commit 17abd4c. Machine: AMD EPYC 7C13, 128 threads, rented. Project: Bullet 3.24 with a simulation of 60 bodies, 154 files, `-O0`. Each edit adds code to a random function of a source file or a header while the simulation runs. Script: `bench/67-live-project.py`.

| | Median | Longest |
|---|---|---|
| Edit until the command ends, 30 updates | 117 ms | 250 ms |
| Update of the process alone | 2.0 ms | 30.8 ms |

| Full build, median of 5 | |
|---|---|
| Without `-live` | 0.77 s |
| With `-live` | 1.00 s |

Four longer runs at the same time gave 696 updates with 1,275 functions. They used TPDE twice, `-backend llvm` and `-g`. After every update, the positions of all bodies were equal to those of the program without edits. 400 lines of input took 2.00 to 2.09 s without `-live` and 2.04 to 2.06 s with it.

## The Android runtime

`dex2oat` compiles apps on an Android phone. The program contains the runtime of Android 17 with its compilers for five processors, and has 613 C and C++ files. We built it for x86-64 Linux with the options of Android and the C++ library of Clang.

| | Clang 23, `-O3` | Clangwerk, `-O3` | Clang 23, `-O0` | Clangwerk, `-O0` |
|---|---:|---:|---:|---:|
| Full build | 78.6 s | **19.5 s** | 62.0 s | **12.9 s** |
| Edit of a source file | 8.6 s | **0.32 s** | 8.0 s | **0.23 s** |
| Edit of a header that 87 files use | 26.8 s | **1.8 s** | 23.3 s | **1.6 s** |
| Edit of a header that most files use | 65.9 s | **14.5 s** | 58.8 s | **8.8 s** |
| Peak memory, full build | 11.7 GB | **9.7 GB** | 11.9 GB | **4.8 GB** |

- `bench/48-android-runtime` fetches the sources and repeats the measurement on the machine of the optimised builds, with 42 processes.
- Each edit changes the body of one function. Clang compiles every file that includes the edited one, as Ninja would. Its times leave out the search for these files.
- Edits show the middle of three runs for Clangwerk. Clang ran once.
- The memory is that of all processes together without the file cache. A page that several processes share counts once. Between builds, the server keeps 1.8 GB for the next edit, and Clang keeps nothing.
- With `-O3`, three files with large tables of instructions need about 3 GB each with both compilers. They make up most of the peak.
- FTLC 0.5.3 compiles 67 of 611 files with the C++ library of Clang, and 164 with libstdc++.

## Building itself

cwk compiles its own source, one file of 2,100 lines that includes Clang and LLVM, and links it with the static Clang,
LLVM and TPDE libraries (`bench/22-self.sh`). The cwk that comes out builds RocksDB, and that program gives the same output.

| Case | Time |
|---|---|
| Optimised build with Clang and lld, for comparison | 17-18 s |
| Unoptimised with cwk, from nothing | 7.0 s |
| Unoptimised with cwk, after an edit of a function body | 0.29-0.30 s |
| Unoptimised with cwk, after any other edit | 2.5-2.9 s |
| RocksDB from nothing with the unoptimised cwk | 7.4 s |

## Same program

The objects of two builds are compared function by function, taking the copy that the linker keeps (`bench/objcheck.cpp`,
`bench/objsame.py`). Stack slots, labels and direct or indirect addresses count by role, not by number.

| Comparison | Shared functions and variables | Local ones | Different |
|---|---|---|---|
| Each function once, against every file with its own copies | 76,313 | 14,505 | 0 |
| Every file from the last layer, against the first build | 76,313 | 14,408 | 0 |

- Both rows were repeated with patch 0004, with the same result: 0 different.
- 42 random edits of function bodies in all files (`bench/25-parts.py`), 41 of them compiled function by function: the program gave the right answer after each one. After the confirmation, no function differs from a build from nothing.
- 55 edits of a file with static variables, lambdas, exceptions, threads and virtual functions (`bench/26-part-cases.py`): the same output as a whole compile each time.
- The second row leaves out the start-up code of header variables. The version measured here also put it into files that do
  not include the header. The current version runs the same start-up code as Clang (`bench/45-header-variables.sh`).

## Popular projects

We compiled 20 well-known C++ projects with the same flags in Clang, Clangwerk and FTLC 0.5.3, each file on its own. The table counts the files that compile. The last column names what the first remaining file of a project needs.

| Project | Files | Clang | Clangwerk | FTLC | Needs |
|---|---:|---:|---:|---:|---|
| googletest | 1 | 1 | 1 | 1 |  |
| simdjson | 1 | 1 | 1 | 1 |  |
| pugixml | 1 | 1 | 1 | 1 |  |
| tinyxml2 | 2 | 2 | 2 | 2 |  |
| jsoncpp | 4 | 4 | 4 | 4 |  |
| spdlog | 7 | 7 | 7 | 7 |  |
| snappy | 18 | 18 | 18 | 18 |  |
| fmt | 21 | 21 | 21 | 17 | Deeply nested expressions |
| yaml-cpp | 31 | 31 | 31 | 31 |  |
| leveldb | 38 | 38 | 38 | 38 |  |
| ninja | 38 | 38 | 38 | 38 |  |
| flatbuffers | 40 | 40 | 40 | 4 | `strtoll_l` |
| llama.cpp | 64 | 64 | 64 | 53 | `std::float_t` |
| cppcheck | 71 | 71 | 71 | 70 | Declaration in an `if` condition |
| Catch2 | 108 | 108 | 108 | 107 | `unique_ptr` |
| nlohmann/json | 130 | 130 | 130 | 119 | Allocators of `char8_t` strings |
| protobuf | 154 | 154 | 154 | 153 | `NT_GNU_BUILD_ID` |
| Abseil | 161 | 161 | 161 | 160 | `NT_GNU_BUILD_ID` |
| DuckDB | 211 | 211 | 211 | 202 | A choice between constructors |
| RocksDB | 640 | 640 | 640 | 403 | `DEFINE_string` of gflags |
| **Total** | **1,741** | **1,741** | **1,741** | **1,429** | |

For RocksDB, FTLC received the path of the installed gflags library as a flag. DuckDB joins its sources into 211 files by default. Without that it has about 2,200 files. Clangwerk built them into a program that runs SQL queries.

`bench/29-popular.py` repeats the test with the list in `bench/29-popular.txt`.

## Program

| | write 1M | read 1M | scan | Size, stripped |
|---|---|---|---|---|
| Clang `-O3`, AVX2 | 1.55-1.86 s | 2.89-2.90 s | 0.120 s | 10.2 MB |
| FTLC `-O3`, AVX2 | 1.61-1.64 s | 2.94-3.08 s | 0.145 s | 7.5 MB |
| FTLC `-O3`, x86-64 | 1.63-1.88 s | 3.00-3.05 s | 0.142 s | 7.4 MB |

## Findings

- **Same Clang, better build**: the official LLVM package compiles single files 1.7 times faster than the apt package.
- **TPDE alone saves little**: about 2 % of a build without a PCH. Reading C++ takes nearly all the time.
- **Lexing is 2.4 % of a file**, the ceiling for AVX2 in that part.
- **Repeated code**: 351 files emit 218,913 inline and template functions, 66,025 of them different.
- **PCH gap in Clang**: virtual functions of templates used in a PCH are instantiated again in every file. Patch 0001 adds one line and saves 25 % of the CPU time.
- **Errors in unused header functions**: with patch 0004, an inline function in a header is only read when a file uses it or when the server is idle. An error in one that no file uses does not stop the build and appears in `layers.log`.
- **How many files must share a header to load it early hardly matters**: from 5 to 32 of 351 files, a build takes 3.25-3.46 s. At 48 it takes 16 s.
- **Class templates are instantiated again in each file**: 186,650 times for 91,475 classes, 22 s of CPU without PGO. 11.6 s of it is repeated work.
- **Huge pages** cut the cost of forking 32 processes from 0.42 s to 0.16 s.
- **One process per file costs little**: 82 s of CPU, beside 75 s when files share a process, and each file stays isolated.
- **Too many shared headers break a file**: with 359 headers, `block_based_table_reader.cc` specialises a template that a shared header already used. 165 headers work.

- **Template instantiation was 1 s of the header phase**: on demand, a template function is instantiated by the one file that emits it.
- **Function bodies are 40 % of reading the shared headers**: 1.78 s with them, 1.07 s without.
- **Starting files early gives only 3 %**: one header brings in most of the others, and 31 busy threads slow the header thread by 40 %. With 8 or 14 files beside it, it keeps its speed.
- **Large pages break up**: a layer that writes to memory it shares with the one before splits its 2 MB pages. Merging them again takes 0.07 s and saves 4 % of the compile phase.
- **Clang on large pages** saves 2 %.
- **Kernel time is work, not waiting for locks**: it grows by the same factor as user time from 8 to 32 jobs.

## Where a large file spends its time

Clang (PGO, ThinLTO) with a PCH, one thread, middle of three runs. Each column includes the ones before it.

| File | Without function bodies | All parsed | With LLVM IR | With LLVM machine code |
|---|---|---|---|---|
| `db/db_impl/db_impl.cc` | 0.11 s | 0.81 s | 1.34 s | 1.79 s |
| `db/version_set.cc` | 0.12 s | 0.74 s | 1.19 s | 1.60 s |
| `table/block_based/block_based_table_reader.cc` | 0.14 s | 0.49 s | 0.72 s | 0.94 s |
| `db/compaction/compaction_job.cc` | 0.08 s | 0.34 s | 0.60 s | 0.78 s |
