# Roadmap

Open work only. The reasoning behind every closed item is in [decisions.md](decisions.md).

## Build order

Each step is written specification first, tests second and implementation last.

1. FNB serialization, loading and validation.
2. Opcode-indexed dispatch.
3. LLVM IR for assign, set and print.
4. ORC JIT execution.
5. Comparisons and `and`.
6. `if … then`, `else`, and `start` … `end` blocks with labels.
7. `while` loops.
8. Arithmetic: `add`, `subtract`, `multiply` and `divide`.
9. Input with `set … from input`.
10. `free` and secure `clear`.
11. Files: handles, `write`, `append`, `set … from` and conversions.
12. Reverse FNB-to-.festl transpilation.
13. AOT native compilation.
14. Benchmarks against equivalent C programs.
15. Environment variables with `get … from env`.
16. Non-blocking blocks, wait for, lock and unlock.
17. Ports and `on request`.
18. Databases: `connect` and `query` for SQLite and PostgreSQL, with things, groups and for each loops.
19. Random values with `get random`, from the system's secure source.
20. TLS with Mbed TLS: HTTP and HTTPS requests, HTTPS serving and encrypted PostgreSQL.
21. Error handling with `attempt` and `on error`.
22. Tasks with `define task` and `run`.
23. Patterns with `define pattern` and `search for`.

Milestone 1 covers text, numbers, assign, set and print. Milestone 2 adds comparisons, conditionals, loops, arithmetic and input. Milestone 3 runs both JIT and AOT, ahead of the benchmarks. Milestone 4 adds environment variables, non-blocking blocks and request handling. Milestone 5 adds SQLite and PostgreSQL databases, and random values. Milestone 6 adds Mbed TLS, for HTTP requests, HTTPS serving and encrypted PostgreSQL. Milestone 7 adds error handling with attempt and on error.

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

## Beta on the Archtelos server

A beta is deployed to the Archtelos server as soon as one runs. Which milestones it needs is still open; request handling, in milestone 4, is the least a server needs.

## Documentation site

festina.archtelos.com is served from `docs/`, which holds only the domain setting. It needs pages for this language before the branch is merged into main.

## Open questions

- **Tasks (specification.md 3.23).**
  - Whether a task gives a value back, and the wording for it.
  - What `this` is in a task run without `with`, and how `this` in a task sits beside `this` in a `for each` loop inside it.
  - Which slots a task can use: the program's, or only its own.
  - Whether a task can run itself, be run without blocking, or be defined after the line that runs it.
- **Patterns (specification.md 3.24).**
  - The wording of `set $results in search for …`: whether `in` is meant, or `to` or `from` as other `set` lines use.
  - The full list of parts: kinds of character, literal text, counts and ranges, optional parts, and `start` beside `end`.
  - What a search gives back: the first match or every match, as text or with positions, and how to take pieces out of a match.
  - How matching is built, so that no pattern can take unreasonably long on hostile text.
- **Version number.** The restarted language has no version yet. The previous language reached 0.44; the first release of this one needs a number that can't be mistaken for it.
