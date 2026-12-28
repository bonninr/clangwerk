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
| Function body | Changed function |
| Other source change | Whole file, multithreaded |
| Header | Affected files, matched by name |

Jumps from old code to new. Background recompile afterwards, with stale line numbers until it ends. `-exact` waits.

## Code generation

TPDE. LLVM for `-g` and as fallback.

## Memory

2 MB pages. Fresh blocks after each fork. Spare hash table capacity (patch 0002).

## Cache

Hard links to the last good build, in `~/.cache/cwk`. `CWK_CACHE=` disables it.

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
