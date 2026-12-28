# How Clangwerk works

Resident server with Clang and TPDE built in.

## Layers

Forked Clang processes with preparsed headers. Each file forks the last layer it fits. Header edits invalidate later layers only.

## Deduplication

Shared claim table before codegen (patch 0003). Lazy header parsing (patch 0004).

## Edits

| Edit | Compiled before linking |
|---|---|
| Comment, `touch` | Nothing |
| Function body | Function |
| Other source change | File, split across threads |
| Header | Files with a changed name |

Old code jumps to the new. A background recompile follows. Line numbers can be stale until then. `-exact` waits.

## Code generation

TPDE. LLVM as fallback and for `-g`.

## Memory

2 MB pages. No reuse of inherited blocks. Spare hash table capacity before forks (patch 0002).

## Cache

Last good build in `~/.cache/cwk`, as hard links. `CWK_CACHE=` disables it.

## Tried and dropped

| Idea | Reason |
|---|---|
| AVX2 lexer | Lexing is 2.4 % |
| Reachable code only | 76 % is reachable |
| Splitting in full builds | 3.4 s, up from 3.0 s |

## Source

| | |
|---|---|
| `src/cwk.cpp` | Server, layers, compilers |
| `src/names.h` | Header change tracking |
| `src/part.h` | Function-level compilation |
| `src/memory.h` | Allocator |
