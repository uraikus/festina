# Festina — intent, working instructions and index for AI agents

This file is for an AI agent (or a new contributor) starting work on
Festina. It holds what this project is trying to be, how the owner wants
work on it done, and an index of where every kind of information lives.
It contains no language rules and no history.

- The language is defined in [specification.md](specification.md).
- The reasons behind it are in [decisions.md](decisions.md), the
  numbered decision log. A citation `decisions.md #N` anywhere in the
  repository means entry N of that file.
- The plan for building it is [todo.md](todo.md).

## 1 Intent

- **Festina is an English-readable language that compiles to native
  code**, for small servers and tools. Every statement starts with a
  verb and reads as a plain instruction, and every type is known before
  the program runs.
- **Small and clear before broad.** The scope is the one in
  specification.md and nothing more. A feature earns its place by being
  needed for a real program, starting with the beta deployed on the
  Archtelos server.
- **Batteries are part of the language.** Files, HTTP and HTTPS,
  SQLite, PostgreSQL, JSON and secure random values are statements, not
  libraries, and the runtime library `libfestrt` is linked into every
  compiled program so it runs with nothing installed.
- **Safe by default.** SQL values are bound parameters, TLS
  certificates are verified, random values come from the operating
  system's secure source, and `clear` zeroes memory the optimizer can't
  skip.
- **Performance through compilation.** Types and slot states are
  checked while transpiling, so the only type checks left while running
  are on thing properties; LLVM does the optimizing.
- **Minimal dependencies.** The approved dependencies are LLVM, SQLite's
  library and Mbed TLS. Anything else needs the owner's permission.

## 2 Working instructions

These are the owner's standing instructions.

**Before changing anything**

- Read the relevant specification section and the decision entries the
  index below points at. Most questions have already been decided; find
  the decision before re-deciding it.
- When asked a question, answer it without making changes.
- Do not invent behavior the specification does not define. If the
  answer is genuinely undetermined, or a request would change existing
  semantics at scale, ask the owner and confirm the scope before
  writing code.
- Never add a project dependency (a C library, a build tool, a package)
  without explicit permission.

**The order of work for a language change**

Anything that adds to or changes the language surface (a type, a
statement form, a literal, an opcode, a diagnostic) is written in this
order, and the order is not negotiable:

1. **specification.md first.** Write the rule in prose, beside the
   sections it interacts with, before any other file.
2. **Tests second.** Write them against the specification, and watch
   them fail for the right reason before implementing.
3. **The implementation last**, until those tests pass.

A bug fix, where the specification already says what should happen and
the code disagrees, starts from the failing test instead.

**While changing**

- Keep compiled programs fast: prefer compile-time work and native
  representations; measure before optimizing and record the
  measurement.
- Limitations are documented, never silent: a scope cut goes into
  todo.md with the open design question written down.

**Verifying**

- Run the real program, not only the unit tests: `build/festina program.fest --to-festl`, and add a case under `tests/cases` for new behavior.
- Run the full test suite before pushing, with gcc and clang:
  `scripts/test.sh` turns on AddressSanitizer and
  UndefinedBehaviorSanitizer, and `SANITIZE=0` turns them off. Check
  memory claims under sanitizers or valgrind rather than assuming them.
- A flaky test is measured and fixed at its root, never rerun until
  green, skipped or quarantined.

**Documenting every change**

1. specification.md — the rule.
2. decisions.md — append the next numbered entry: what was asked, what
   was decided and why, alternatives considered, how it was verified.
   Never renumber, reorder or remove an earlier entry.
3. todo.md — remove what is done; add what is newly open.
4. CHANGELOG.md — under the current unreleased version.
5. README.md — keep its claims and status true.

**Documentation describes the present, and only the present.** Every
document states what the project is right now, not what it used to be
and not what it is going to be. Exactly three documents are exempt,
because recording time is their whole purpose:

| | |
|---|---|
| CHANGELOG.md | the past, by version |
| decisions.md | the past, by decision |
| todo.md | the future: open work and deliberate non-work |

When a change makes an existing sentence read as history or as a
promise, rewrite the sentence rather than annotating it.

**Delivering**

- Work on the designated branch, commit with clear messages, push, and
  open a pull request at the end of every task.
- Report outcomes faithfully: what passed, what failed with its output,
  what was left out and why.
- Tell the owner about better ways of doing things and about
  improvements to these instructions.
- Never put a model identifier in a commit, a comment, a document or
  any other repository artifact.

## 3 Index — where to find things

| Topic | specification.md |
|---|---|
| Overview and architecture | §1, §2 |
| .fest and .festl, slots, `assign`, types, `set … to` and `set … from`, conversions | §3, §3.1 to §3.5 |
| Reading values, `print`, files, `free` and `clear` | §3.6 to §3.9 |
| Conditions, blocks, labels, comments, loops, arithmetic, input | §3.10 to §3.14 |
| Non-blocking blocks, contexts and locks | §3.15 |
| Ports, requests that arrive, responses and HTTPS serving | §3.16 |
| Environment variables | §3.17 |
| Databases and encryption | §3.18 |
| Things, groups and `for each` | §3.19 |
| Random values | §3.20 |
| HTTP requests and JSON | §3.21 |
| Error handling | §3.22 |
| Opcode categories, the first-word rule and the registry | §4 |
| Transpiler phases, the FNB file layout, verification and the opcode list | §5 |
| Error messages | §5.7 |
| Compiler, `libfestrt`, TLS, attempts, secure clear and coroutines | §6 |
| Command line and run-time failures | §7 |
| Reverse transpilation | §8 |
| A complete worked example | §9 |
| Every decision at a glance | §10 |

Why something is designed the way it is: decisions.md, entries 288
onward, and its closing list of settled questions, each pointing to
the section that answers it.

## 4 Repository map

| Path | Contents |
|---|---|
| `specification.md` | The language |
| `decisions.md` | The decision log |
| `todo.md` | The build order and open work |
| `CHANGELOG.md` | Changes by version |
| `src/transpiler/` | The transpiler in C11: `lexer.c` (tokens, 3.4 and 3.5), `registry.c` (the keyword trie and categories, 4), `first_word.c` (the first-word and quote rules, 4), `variables.c` (names to memory IDs, 3.1 and 5.2), `types.c` (`assign` and type inference, 3.2 to 3.5), `values.c` (reading slots and values, 3.4 and 3.7), `phase1.c` (.fest to .festl, 5.1), `phase2.c` (.festl to FNB, 5.1), `fnb.c` (opcode numbers and the file writer, 5.3 and 5.6), `fnb_load.c` (the loader and verifier, 5.5), `borrows.c` (which slots show a thing that a group holds, 3.19); `blocks.c` (block structure: `if`, `else`, `while`, `for each`, `without blocking`, `start` and `end` as events, 3.10, 3.12, 3.15 and 3.19), `flow.c` (definite assignment through branches, loops and non-blocking blocks, 3.9, shared with the loader), `contexts.c` (the rules for `wait for`, `lock` and `unlock`, and which shared slots need a lock, 3.15, shared by phase 2 and the loader), `routes.c` (the rules for an `on route` path, and which routes have the same shape, 3.16, shared by phase 2 and the loader), `lines.c` (the line reader and block quote rules the passes share), `diag.c` (error collection, 5.7), `reverse.c` (FNB back to .festl, 8) |
| `src/runtime/` | libfestrt in C11: `festrt.c` (text slots, printing, conversions, input, files, run-time failures, random values from the system's secure source, the contexts of non-blocking blocks with their locks and file pool, and what kits build on, 3.5, 3.7, 3.8, 3.15, 5.7 and 6.6); `festkit_http.c` and `festkit_request.c`, the http kit, built as `libfestkit_http.a` (ports, reading requests and sending responses, 3.16 and 3.27; and requests to other servers, 3.21, as blocking code that a context hands to the runtime's pool); `festkit_json.c`, the json kit, built as `libfestkit_json.a` (reading and writing things and groups as JSON, 3.19, 3.21 and 3.27); `festkit_sqlite.c`, the sqlite kit, built as `libfestkit_sqlite.a` together with the objects of the system's `libsqlite3.a` (`connect to sqlite`, `query` and `changed rows`, 3.18); `festkit_postgres.c`, the postgres kit, built as `libfestkit_postgres.a` (Festina's own client for PostgreSQL's wire protocol, with the hashes it signs in with, 3.18); `festkit_tls.c`, the tls kit, built as `libfestkit_tls.a` with Mbed TLS's objects (a client's side of TLS, a server's side, and what is trusted, 3.27 and 6), which the other kits reach through `festrt_tls`; `festkit_tls_config.h` is what the kit changes in Mbed TLS's configuration, and everything compiled with the library's headers names it as `MBEDTLS_USER_CONFIG_FILE`. A kit that connects hands `festrt.c` its `FestDatabase`, and queries go through `festrt_query_*` to whichever database is connected. Things and groups themselves are in `festrt.c` |
| `src/compiler/` | The backend on LLVM's C API: `codegen.c` (the opcode-indexed handler table and LLVM IR, with a coroutine for each non-blocking block, 6.1 to 6.4 and 6.6), `run.c` (ORC LLJIT, O2, native executables with `--compile`, and the checks of `festina doctor`, 6.5 and 7) |
| `src/main.c` | The `festina` command (7) |
| `third_party/mbedtls/` | Mbed TLS 3.6, unchanged from its release, which the tls kit is built from; its `README.md` says where it came from and how to move to a later release. Nothing in it is edited |
| `tests/` | The test suite: `check.h` (the harness), `test_lexer.c`, `test_registry.c`, `test_first_word.c`, `test_variables.c`, `test_types.c`, `test_phase1.c`, `test_phase2.c`, `test_fnb_load.c`, `test_runtime.c`, `test_blocks.c`, `test_flow.c`, `test_reverse.c`, `test_contexts.c`, `test_http.c`, `test_groups.c` (groups, `for each` and `stop loop` through every pass), `test_things.c` (things and properties through every pass), `test_json.c` (JSON and nesting in the runtime), `test_sqlite.c` (the sqlite kit), `test_attempts.c` (failures kept inside an attempt), `test_random.c` (random values in the runtime: their forms, ranges and spread), `test_tls.c` (the tls kit: its client side against a TLS server the test runs itself, and its server side against its client side), `test_request.c` (requests to other servers, against a plain and an encrypted server the test runs itself, which answer by the path asked for), `certs.c` (the certificates the tests make for that server and for the tests' PostgreSQL server), `test_postgres.c` (the postgres kit: its hashes, connection strings and, against the server `scripts/test.sh` starts, connecting and queries); `tools/http_client.c`, the client the served cases are tested with, plain and over TLS (on Mbed TLS directly, so that it shares no code with the tls kit); `cases/` holds end-to-end programs, each `name.fest` with the `name.festl` (and, as `name.fnbhex`, the .fnb bytes) or the `name.errors` it must give; `cases/run/` holds programs that are run, each `name.fest` with the `name.out` it must print, its input in `name.in`, and the failure it must end with in `name.err` (`name.fnberr` when run from .fnb); `cases/serve/` holds programs that serve, each `name.fest` with the requests to send in `name.requests`, the answers they must get in `name.expected` and what the program must print in `name.out` |
| `benchmarks/` | Programs written in Festina and in C, with the method and results in `README.md` |
| `scripts/bench.sh` | Builds and times the benchmarks; not part of the tests |
| `scripts/test.sh` | Finds LLVM, builds `build/festina`, `build/libfestrt.a` and the tests, and runs the unit tests, `festina doctor` and the cases |
| `.github/workflows/ci.yml` | Runs the tests with gcc and sanitizers, and with clang |
| `docs/` | The documentation site's domain setting (festina.archtelos.com) |

## 5 Conventions

- The executable is `festina`; source files end in `.fest`, literal
  source in `.festl`, and compiled FNB files in `.fnb`.
- Errors read `file, line N: message`.
- Decisions are cited as `decisions.md #N`.
