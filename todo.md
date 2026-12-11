# Roadmap

Open work only. The reasoning behind every closed item is in [decisions.md](decisions.md).

## Build order

Each step is written specification first, tests second and implementation last.

1. Comparisons and `and`.
2. `if … then`, `else`, and `start` … `end` blocks with labels.
3. `while` loops.
4. Files: handles, `write`, `append`, `set … from` and conversions.
5. Reverse FNB-to-.festl transpilation.
6. AOT native compilation.
7. Benchmarks against equivalent C programs.
8. Environment variables with `get … from env`.
9. Non-blocking blocks, wait for, lock and unlock.
10. Ports and `on request`.
11. Databases: `connect` and `query` for SQLite and PostgreSQL, with things, groups and for each loops.
12. Random values with `get random`, from the system's secure source.
13. TLS with Mbed TLS: HTTP and HTTPS requests, HTTPS serving and encrypted PostgreSQL.
14. Error handling with `attempt` and `on error`.
15. Tasks with `define task` and `run`.
16. Patterns with `define pattern` and `search for`.
17. Splitting and joining text with `split … by` and `join … by`.

Milestone 1 covers text, numbers, assign, set and print. Milestone 2 adds comparisons, conditionals, loops, arithmetic and input. Milestone 3 runs both JIT and AOT, ahead of the benchmarks. Milestone 4 adds environment variables, non-blocking blocks and request handling. Milestone 5 adds SQLite and PostgreSQL databases, and random values. Milestone 6 adds Mbed TLS, for HTTP requests, HTTPS serving and encrypted PostgreSQL. Milestone 7 adds error handling with attempt and on error.

## Backend

Open work in `src/compiler/` and `src/runtime/`:

- **Out of memory.** The `out of memory.` failure has no test; it needs an allocator that can be made to fail.
- **Input line length.** `set … from input` reads a whole line into memory, with no limit.

## Type inference

Open work in `src/transpiler/types.c`:

- **Branches.** Slots are followed in line order. Definite assignment (specification.md 3.9) needs each slot's state tracked through `if`, `else` and loops, including the error for branches that assign a slot different types.
- **Values from later features.** `get … from env`, `get random …`, `query`, `request`, `index … of`, `<name> of …`, `the …`, `this …`, `count of` and `from file` are left untyped. Each needs its type rule when its feature is built.
- **Group item types.** `a group of <type>` is accepted without checking or recording the item type.
- **Lookups.** Names and live slots are found by linear search. Measure on a real program before replacing them with a hash table.

## Phase 1

`src/transpiler/phase1.c` writes `assign`, `set … to`, `set … from`, `print`, arithmetic, `free` and `clear`. Everything else fails with "can't be transpiled yet" until its step:

- `if`, `else`, `while`, `for each`, blocks with `start` and `end`, and their 4-space indentation in .festl.
- `print from input`, and values from later features (see Type inference).
- `set <name> of <thing>` and `set the …`.
- `a group of <type>`.

## Phase 2 and FNB

`src/transpiler/phase2.c` compiles `assign`, `set`, `print`, arithmetic, `free`, `clear` and `set … from input` for text, integers, decimals and booleans. Open:

- Files, things and groups, and every other statement, fail with "can't be compiled yet" until their steps.
- `festina program.fest --save-fnb` without `--no-run` waits for the backend, since it also runs the program.
- Debug metadata (names, comments and source locations) is not written; the header marks it absent.
- Identical text constants are stored once per use. Share them if file size ever matters.
- The loader follows slots in instruction order. Branch-aware assignment checks, lock checks and the one-response check (5.5) arrive with the opcodes they concern.
- Phase 2 copies text from the source as it stands, so a source file that isn't UTF-8 makes a .fnb file the loader rejects. Phase 1 should report the line instead.
- `festina program.fnb` has nothing to do until the backend exists; the loader is reached through `--save-fnb --no-run` and the tests.

## Beta on the Archtelos server

A beta is deployed to the Archtelos server as soon as one runs. Which milestones it needs is still open; request handling, in milestone 4, is the least a server needs.

## Documentation site

festina.archtelos.com is served from `docs/`, which holds only the domain setting. It needs pages for this language before the branch is merged into main.

## Open questions

- **Version number.** The restarted language has no version yet. The previous language reached 0.44; the first release of this one needs a number that can't be mistaken for it.
