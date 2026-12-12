# Benchmarks

Each benchmark is one program written twice: in Festina, and in C the way a C programmer would write it. `scripts/bench.sh` builds both, checks that they print the same output, and times them.

```bash
scripts/bench.sh              # all of them
scripts/bench.sh collatz pi   # only these
```

It times three things, taking the best of three runs with output sent to a file:

- **C**: the C program, built with `-O2`.
- **Festina**: the Festina program built with `festina --compile`.
- **From source**: `festina program.fest`, which checks, compiles and runs the program in one go.

## The programs

| Program | What it exercises |
|---|---|
| `collatz` | Integer arithmetic, comparisons and nested loops |
| `pi` | Decimal arithmetic in a loop |
| `text` | Growing text a piece at a time, two million times |
| `lines` | Printing five million short lines |
| `files` | A million small writes through a file handle, then reading the file back |
| `hello` | Starting up |

## Results

Measured on 2026-12-12, on a 2-core Intel Xeon at 2.3 GHz running Linux, with gcc 13.3 and LLVM 18.1. Times are in milliseconds; the ratio is Festina over C.

| Program | C | Festina | Ratio | From source |
|---|---:|---:|---:|---:|
| `collatz` | 518 | 769 | 1.5x | 834 |
| `pi` | 316 | 316 | 1.0x | 353 |
| `text` | 80 | 84 | 1.1x | 102 |
| `lines` | 188 | 191 | 1.0x | 216 |
| `files` | 38 | 271 | 7.1x | 291 |
| `hello` | 2 | 1 | - | 15 |

## What the numbers say

- **Decimals, printing and growing text run at the speed of C.**
- **Integer arithmetic costs about half again as much, and the cost is the overflow checks.** Festina stops a program whose integer result doesn't fit; C lets it wrap or go wrong silently. The same C program with the same checks written in (`__builtin_mul_overflow` and `__builtin_add_overflow`) took 821 ms with gcc and about 695 ms with clang on this machine, either side of Festina's 769.
- **Many small writes to a file are seven times slower than C's**, because C's library gathers them in a buffer and Festina hands each one to the operating system (specification.md 3.8). One large write costs the same in both.
- **Running from source adds 15 to 70 ms** for checking and compiling, most of it LLVM starting up.

These are six small programs on one machine. They show where time goes; they are not a claim about programs in general.
