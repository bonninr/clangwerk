# Clangwerk: a fast C++ compiler made from existing parts

Status: the first plan, written on 27 December 2026 before any code. The [README](README.md) describes the result. Figures come from the sources at the end, and none is a measurement of Clangwerk.

## Summary

Clangwerk is a C++ compiler for quick builds while people work on a program. It joins Clang, a fast code generator, a fast linker and a memory of headers and templates. Clang keeps full charge of the language rules, so Clangwerk should accept the programs that Clang accepts.

The first two stages are assembly work and take little new code. The third stage, a server that remembers templates between files, is research. Measurements decide whether it starts.

## The problem

A C++ build repeats the same work many times. Each source file reads its headers again and works out the same templates again.

| Build measured | Reading and understanding C++ | Optimising and generating code |
|---|---|---|
| LLVM, release build, Clang | 50 to 60 % | The rest |
| pbrt, Clang 9 | about 64 % | about 36 % |
| About 4,500 files, GCC, 2010 | 78 % | 22 % |

The first column is the larger target. A fast code generator alone leaves it as it is.

## What others did

### FTLC

FTLC is a new compiler with its own parser, code generators and executable writer. It builds `std::string` and `std::vector` into the parser.

- **Gain**: no header to read and no template to work out for these two types.

Its source (0.4.28, MIT licence) shows these techniques. None of the gains is measured separately.

| Technique | Where | Can Clangwerk use it? |
|---|---|---|
| One program, not many files: an object file holds source text, and the link compiles all files together | driver, `docs/command-line.md` | Yes, the main idea for stage 3 |
| A header is read once for the whole program. Each reading notes the macros it depended on, and a later file reuses it when they still hold | `preprocess.cpp` | Yes, with the above |
| Its own standard library ships inside the compiler, already cut into tokens | `libimage.cpp` | Yes, as a precompiled header |
| Library functions wait: their bodies are worked out only when a program uses them | `libimage.cpp`, `sema_templates.cpp` | Clang delays many templates already |
| Library machine code ships ready made, recorded from its training programs at `-O0` and `-O3` | `codegen.cpp`, `src/tools/train` | Partly, with ready-made instances of common templates |
| `std::string` and `std::vector` inside the parser | `sema_library.cpp` | Yes, as generated fast paths (stage 5) |
| Memory in large blocks that it asks for in huge pages, with the next blocks prepared by another thread | `support.cpp` | Clang uses blocks too. Huge pages are worth a test |
| Work shared between threads inside one compile: tokens, optimiser, code | `parallel.h` | Hard: Clang works on one thread for each file |
| It writes the executable itself, with no assembler and no linker | `elf.cpp` | Clang needs no assembler. A fast linker covers the rest |
| Checking modes that work out stored results again and compare | `verify_memos`, `FTLC_RTMEMO_VERIFY` | Yes, needed from stage 3 on |

### Zapcc

Zapcc was a changed copy of Clang with a server that kept headers, templates and generated code in memory.

- **Gain**: an independent test measured full builds 1.2 to 1.4 times faster than Clang. Press reports gave up to 50 times for recompiling.
- **Cost**: large changes inside Clang, more memory, and no gain for C.
- **State**: last push in 2020. Whether it solved all its correctness problems is unclear.
- **Lesson**: the idea works. A deep fork of Clang is hard to keep alive.

### TPDE

TPDE generates machine code in a single pass and loads into Clang as a plugin.

- **Gain**: its authors report 8 to 24 times the speed of LLVM's `-O0` code generation, with similar code quality.
- **Limits**: Linux on x86-64 and on ARMv8.1. Files with inline assembly, computed `goto` and some vector operations go back to LLVM, with a warning. Its LLVM version must match the one of Clang.

### Light compilers

The small compilers are fast because C is small. None of them reads C++.

| Project | Reads | Licence | Use here |
|---|---|---|---|
| TinyCC | C | LGPL 2.1 | Compiles generated C, as a separate program |
| MIR | C11, own intermediate code | MIT | Light code generator |
| Aro | C | MIT | C files only |
| chibicc | C | MIT | Reading material, last push in 2023 |
| Zig | Zig | MIT | Its own x86-64 code generator, made for quick debug builds, is an example to study |

### EDG

The EDG front end reads complete C and C++, and many commercial tools used it for decades. It became open source on 30 September 2026, under Apache 2.0 with LLVM exception. It aims to accept what Clang, GCC and MSVC accept. It has a back end that writes **C** for a C++ program.

This opens a second route: EDG reads the C++, and a light compiler turns the generated C into machine code.

- **For**: complete C++ with no Clang and no LLVM in the quick build.
- **Open points**: its speed beside Clang, exceptions, inline assembly and vector instructions in the generated C, debugging, and whether its objects link with a C++ library built by GCC or Clang.

## Principles

1. **A proven front end decides what C++ means**: Clang, or EDG if the trial goes well. Clangwerk has no parser and no language rules of its own.
2. **No special case written by hand.** A fast path for a type comes from a generator, and a check proves it equal to the normal path.
3. **As little change inside Clang as possible.** Plugins, options and wrappers come first. A patch needs a measured gain and must be small enough to move to the next Clang version in a day.
4. **A doubt means the slow way.** When a stored result may not fit, Clangwerk works it out again.
5. **The user's source stays as it is.** Everything generated lives in the build folder.
6. **Quick builds only.** Release builds keep the normal compiler.

## Parts

| Part | Taken from | Licence |
|---|---|---|
| C++ front end, optimiser | Clang and LLVM | Apache 2.0 with LLVM exception |
| Fast code generation | TPDE | Apache 2.0 with LLVM exception |
| Linker | mold or LLVM's lld | MIT / Apache 2.0 with LLVM exception |
| Cache of unchanged files | ccache | GPL 3, used as a separate program |
| Build analysis | ClangBuildAnalyzer | Unlicense |
| Choice of headers, driver, tests | New | Open question |

Zapcc serves as reading material for stage 3. Its licence (University of Illinois/NCSA) is permissive, but its code belongs to a Clang of 2018.

## Stages

The limits of 25 %, 30 % and 10 % below are starting proposals. Stage 0 can correct them.

### Stage 0: measure

Three or four open projects of different kinds: one heavy in templates, one plain, one with many small tests, one large.

- Time of each file by headers, templates, optimiser and code generator, with `-ftime-trace`
- Share of the time that repeats: the same header under the same macros, the same template with the same arguments
- Share of `std::string`, `std::vector` and the rest of the standard library

- The same files through EDG alone, beside Clang with `-fsyntax-only`
- EDG's generated C through TinyCC, beside Clang with TPDE: time, files that fail, tests that pass

**Result**: the largest gain that each later stage could give, and the choice of front end. The stages below describe the Clang route.

### Stage 1: assembly

A driver, `clangwerk++`, that takes the options of `clang++`.

- Clang with the TPDE plugin and a fast linker
- `ccache` in front
- LLVM for the files that TPDE hands back, with a count of them in the report

**Goes on if** a full build takes at least 25 % less time than Clang at `-O0` with the same linker, and every test passes.

### Stage 2: headers digested once

A tool reads the compile commands of the project and generates a precompiled header.

- It picks headers that most files include and that change rarely.
- `-fpch-instantiate-templates` works out the templates of those headers in advance.
- Files with macros that change those headers stay out.
- Small files can compile in groups, where their private names do not clash.

A precompiled header can hide a missing `#include`. A separate check compiles each file without it.

**Goes on if** the tool saves time on every test project without a change to their source.

### Stage 3: a memory of templates (research)

A server stays open between files and keeps headers and templates that are already worked out.

The hard question is when two uses are the same. The meaning of a template can depend on:

- the macros and declarations before the header
- functions that name lookup finds at the place of use
- specialisations declared later in one of the files
- compiler options

The key of each stored result must cover all of these. A key that misses one gives a wrong program with no warning.

FTLC avoids part of this question: all files of a program go through one process, so nothing has to be stored and trusted later. A version for Clang would read the files of one program in a row, keep each header with the macros it depended on, and keep apart the private names of each file. It loses the saving between builds and wins it inside each one. It comes before the server.

First experiment, with no server: record the key and the result of every template in a full build, and count how many keys repeat and whether equal keys ever give different results.

**Starts only if** stage 0 shows that repeated work still takes more than 30 % of the time after stage 2, and the experiment finds no equal key with a different result.

### Stage 4: Clang trained on real code

Clang itself built with profile-guided optimisation, link-time optimisation and BOLT. LLVM's guide measures 12 % less build time from BOLT on top of the other two, and 25 % on a Clang without them. A downloaded Clang may already have part of this. BOLT serves Linux programs.

This stage changes no source and can run beside any other. One build for each Clang version, kept as a download.

### Stage 5: generated fast paths

Ready-made answers for the most used library types, made again for every version of Clang and of its standard library.

1. Stage 0 names the templates that cost the most.
2. A generator reads the real library header and Clang's own result for each of them, and writes the fast path. Nobody edits it.
3. For each new version, the generator runs again. A test compiles every method and every form of its arguments both ways and compares the result.
4. A row that differs turns itself off, and that method takes the normal path until someone looks at it.
5. A type that the program changes, such as a class that inherits from `std::vector` or a specialisation of its own, always takes the normal path.

The first form to try needs no change in Clang: common instances such as `std::vector<int>` compiled in advance and declared `extern template`. A path inside Clang comes only if that leaves a large share of the time.

**Starts only if** the types it covers take more than 10 % of the build after stage 3.

## Generated tables

Repetitive code in Clangwerk, such as the list of options that change a header's meaning, comes from a table. A generator writes the C++ and a test for each row. The build folder holds the generated files, and people edit only the table. LLVM works this way with TableGen.

## Correctness

A fast compiler with wrong output has no value, so each stage passes these checks before it counts:

- Clang's own test suite and the C++ library tests, with the same results as plain Clang
- The tests of every sample project
- Random programs, compiled with Clang and with Clangwerk, whose output must match
- Stage 3: a mode that works out every stored result again and compares both

## Measuring

| Case | Why |
|---|---|
| Full build, empty cache | First build and CI |
| One source file changed | The daily case |
| One common header changed | The slow daily case |
| Test program run time | Fast builds of slow programs can lose overall |
| Memory at the peak | A server can use much of it |

Each figure is the median of five runs on an idle computer, beside Clang `-O0`, Clang `-O2` and GCC. A comparison with FTLC covers the projects it accepts.

## Risks

| Risk | Answer |
|---|---|
| Clang moves and the work ages, as with Zapcc | Plugins and options first, a limit on patches, a test with each new version |
| TPDE and Clang need the same LLVM version | One tested pair for each Clangwerk version |
| TPDE hands back too many files | The report counts them. Stage 1 stops if the gain is lost |
| Stage 3 gives wrong programs | It starts last, behind an experiment and a checking mode |
| Stages 1 and 2 already give enough | A good result: stage 3 never starts |

## Scope

- **Platform**: Linux on x86-64 first, then ARM64. Windows and macOS need another code generator for quick builds, and come later if at all.
- **Out of scope**: a new language, a new standard library, a new optimiser, release builds.

## First steps

1. Choose the sample projects.
2. Run stage 0 and publish the figures with the commands that repeat them.
3. Build the pair of Clang and TPDE, and compile the sample projects.
4. Decide on stage 1 with the results.

## Open questions

- Which licence for the new parts?
- One downloadable program, or a script that uses the Clang already installed?
- Would the authors of TPDE or Clang prefer some of this in their own projects?

## Sources

- Time in Clang: https://discourse.llvm.org/t/if-llvm-is-so-slow-is-anything-being-done-about-it/75389/23
- Profile of the pbrt build: https://pharr.org/matt/blog/2019/10/23/profiling-the-pbrt-build
- GCC front end share, 2010: https://inbox.sourceware.org/gcc/AANLkTinaqVy3qL7qmtxO0PIQf5SDz8wK1HWnF0JlUVFr@mail.gmail.com
- FTLC: https://github.com/rysana-os/ftlc (`src/front/sema_library.cpp`, version 0.4.28)
- Zapcc: https://github.com/yrnkrn/zapcc
- EDG: https://github.com/edgcpp/compiler and https://www.phoronix.com/news/EDG-CPP-Open-Sourced
- TinyCC: https://github.com/TinyCC/tinycc
- MIR: https://github.com/vnmakarov/mir
- Aro: https://github.com/Vexu/arocc
- chibicc: https://github.com/rui314/chibicc
- Quick debug builds in Zig: https://ziglang.org/devlog/2025/ and https://mitchellh.com/writing/zig-builds-getting-faster
- Zapcc measured: https://baptiste-wicht.com/posts/2016/11/zapcc-a-faster-cpp-compiler.html
- Zapcc in the press: https://www.infoq.com/news/2018/06/zapcc-caching-cpp-compiler-open
- TPDE: https://github.com/tpde2/tpde and https://arxiv.org/abs/2505.22610
- Precompiled headers in Clang: https://clang.llvm.org/docs/PCHInternals.html
- BOLT on Clang: https://github.com/llvm/llvm-project/blob/main/bolt/docs/OptimizingClang.md
- LLVM builds with PGO and BOLT: https://github.com/llvm/llvm-project/blob/main/llvm/docs/AdvancedBuilds.md
