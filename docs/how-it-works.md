# How Clangwerk works

`cwk` is one program with Clang and TPDE as libraries. The first call starts a
server for the calls that follow.

| File | Content |
|---|---|
| `src/cwk.cpp` | Server, layers, compilers |
| `src/names.h` | Reach of a header change |
| `src/part.h` | Single functions and shares of a file |
| `src/memory.h` | Memory allocator |
| `patches/` | Four patches for Clang and LLVM |

## Processes

- **Server:** knows the files, their dependencies and their symbols; parses nothing
- **Layer:** a live Clang process with some shared headers in memory; each layer is a `fork()` of the one before with more headers
- **Compiler:** a `fork()` of a layer that parses one source file and writes its object

The kernel copies a page when a compiler writes to it. A file that does not go
with the shared headers steps back a layer, in the last case to an empty Clang.

**Header order.** The server puts the headers first that let the most source
text start. Files compile while later headers load. A header edit replaces the
layers from that header on.

## Functions

**Ownership.** Every file that uses an inline or template function would emit
its own copy. The compilers share a table of function names. The first compiler
that needs a function claims it, and the others declare it (patch 0003).

**Bodies on demand.** Clang stores the bodies of inline and template functions
in shared headers as tokens. It parses a body when a file emits the function
(patch 0004). Name lookup then ignores what the header declares after that
place.

## Edits

| Edit | Work before the answer |
|---|---|
| Comment, time stamp | None |
| Function bodies | The changed functions |
| Other changes in a source file | The file; idle threads share its functions |
| Header | The files that mention a changed name |

**Function bodies.** `cwk` compares the source with the text of the last object.
If the changes lie inside functions, it compiles these functions into a second
object and writes a jump to the new code at the start of the old code.

**Confirmation.** After the answer, the server compiles the edited file and the
other dependent files again with low priority. It replaces the quick objects and
links. `-exact` does this work before the answer.

**Line numbers.** Until the confirmation ends, functions behind an edit keep the
line numbers from before it.

## Machine code

TPDE writes object files in a single pass. The LLVM code generator takes over
for modules that TPDE does not support and for builds with `-g`. mold links.

## Memory

- **Large pages:** the code and the data of `cwk` use 2 MB pages
- **Allocator:** a new process leaves the free blocks of its parent alone, so the kernel copies fewer pages
- **Hash tables:** a layer keeps its tables half full, so that a compiler finds room (patch 0002)

## Last build

The server links the objects of the last good build into `~/.cache/cwk`. A new
server without objects starts from there and compares contents. `-fresh` ignores
this copy for one build. An empty `CWK_CACHE` turns it off.

## Profiling results without a change

| Idea | Finding |
|---|---|
| AVX2 in the lexer | Lexing takes 2.4 % of a file |
| Code for reachable functions only | `main` reaches 76 % of the RocksDB code |
| Shares of large files in a build from nothing | 3.4 s with shares, 3.0 s with whole files; all threads have work already |
