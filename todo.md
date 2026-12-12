# Roadmap

Open work only. The reasoning behind every closed item is in [decisions.md](decisions.md).

## Build order

Each step is written specification first, tests second and implementation last.

1. Environment variables with `get … from env`.
2. Non-blocking blocks, wait for, lock and unlock.
3. Ports and `on request`.
4. Routes with `on route` and `use route`.
5. Databases: `connect` and `query` for SQLite and PostgreSQL, with things, groups and for each loops.
6. Random values with `get random`, from the system's secure source.
7. TLS with Mbed TLS: HTTP and HTTPS requests, HTTPS serving and encrypted PostgreSQL.
8. Error handling with `attempt` and `on error`.
9. Tasks with `define task` and `run`.
10. Patterns with `define pattern` and `search for`.
11. Splitting and joining text with `split … by` and `join … by`.
12. Programs of several files with .fuse: `include`, `share memory` and `share tasks`.

Milestone 1 covers text, numbers, assign, set and print. Milestone 2 adds comparisons, conditionals, loops, arithmetic and input. Milestone 3 runs both JIT and AOT, ahead of the benchmarks. Milestone 4 adds environment variables, non-blocking blocks and request handling. Milestone 5 adds SQLite and PostgreSQL databases, and random values. Milestone 6 adds Mbed TLS, for HTTP requests, HTTPS serving and encrypted PostgreSQL. Milestone 7 adds error handling with attempt and on error.

## Backend

Open work in `src/compiler/` and `src/runtime/`:

- **Out of memory.** The `out of memory.` failure has no test; it needs an allocator that can be made to fail.
- **Input line length.** `set … from input` reads a whole line into memory, with no limit, and a file is read whole the same way.
- **Text that isn't UTF-8.** Input and files are taken as they come. Decide one rule for both: refuse, or pass through.
- **File failures without tests.** Permission denied, a path that is a folder, a write the operating system refuses, and `~/` through a running program.
- **Stopping by a signal.** A program stopped with Ctrl+C doesn't write its file buffers out; do this with stopping a server cleanly (specification.md 3.16).
- **Windows.** The runtime's file calls are POSIX; Windows needs its own.

## Benchmarks

`scripts/bench.sh` times the programs in `benchmarks/` against C. Open:

- **More to measure.** Memory use, text comparison, and a server under load once ports are built.

## Native executables

`src/compiler/run.c` builds them with `--compile`. Open:

- **A failed link** has its message but no test.
- **A valgrind report inside LLVM.** Writing an object file reads one uninitialised value in LLVM 18's code generator; `llc-18` does the same on the same module. Check it again on a newer LLVM.
- **Windows and macOS** need their own ways to find the folder `festina` is in and to start the linker.
- **Installing.** `libfestrt.a` must sit beside `festina`; there is no install step yet that puts both in place.
- **Choices.** The optimization level is fixed at O2 (specification.md 6.5 says it is configurable), and there is no building for another platform.

## Reverse transpilation

`src/transpiler/reverse.c` writes .festl for every opcode built so far. Open:

- **Debug metadata.** FNB carries no names or comments yet, so none come back (specification.md 8).
- Each later opcode needs its line in `reverse.c`, and a line in `tests/cases/reverse.fest`.

## Type inference

Open work in `src/transpiler/types.c`:

- **Values from later features.** `get … from env`, `get random …`, `query`, `request`, `index … of`, `<name> of …`, `the …`, `this …`, `count of` and `from file` are left untyped. Each needs its type rule when its feature is built.
- **Group item types.** `a group of <type>` is accepted without checking or recording the item type.
- **Lookups.** Names and live slots are found by linear search. Measure on a real program before replacing them with a hash table.

## Phase 1

`src/transpiler/phase1.c` writes `assign`, `set … to`, `set … from`, `print`, arithmetic, `write`, `append`, `free`, `clear`, `if`, `else`, `while` and their blocks. Everything else fails with "can't be transpiled yet" until its step:

- `for each` and `stop loop`.
- The conditions `input remains`, `env has`, `has`, `is empty` and `attempt … failed`.
- `print from input`, and values from later features (see Type inference).
- `set <name> of <thing>` and `set the …`.
- `a group of <type>`.

## Phase 2 and FNB

`src/transpiler/phase2.c` compiles `assign`, `set`, `print`, arithmetic, `write`, `append`, `free`, `clear`, `set … from input`, `if`, `else` and `while` for text, integers, decimals, booleans and files. Open:

- Things and groups, and every other statement, fail with "can't be compiled yet" until their steps.
- Debug metadata (names, comments and source locations) is not written; the header marks it absent.
- Identical text constants are stored once per use. Share them if file size ever matters.
- Lock checks and the one-response check (5.5) arrive with the opcodes they concern.
- A condition with more than 21,845 comparisons has its message but no test.
- Phase 2 copies text from the source as it stands, so a source file that isn't UTF-8 makes a .fnb file the loader rejects. Phase 1 should report the line instead.

## Beta on the Archtelos server

A beta is deployed to the Archtelos server as soon as one runs. Which milestones it needs is still open; request handling, in milestone 4, is the least a server needs.

## Documentation site

festina.archtelos.com is served from `docs/`, which holds only the domain setting. It needs pages for this language before the branch is merged into main.

## Open questions

- **Version number.** The restarted language has no version yet. The previous language reached 0.44; the first release of this one needs a number that can't be mistaken for it.
