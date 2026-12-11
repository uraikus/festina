# Roadmap

Open work only. The reasoning behind every closed item is in [decisions.md](decisions.md).

## Build order

Each step is written specification first, tests second and implementation last.

1. Tokenizer, keyword registry, opcode categories and the first-word rule.
2. Named-variable registration.
3. `assign` and type inference.
4. Phase 1 (.fest to .festl) and phase 2 (.festl to .fnb) transpilation.
5. FNB serialization, loading and validation.
6. Opcode-indexed dispatch.
7. LLVM IR for assign, set and print.
8. ORC JIT execution.
9. Comparisons and `and`.
10. `if … then`, `else`, and `start` … `end` blocks with labels.
11. `while` loops.
12. Arithmetic: `add`, `subtract`, `multiply` and `divide`.
13. Input with `set … from input`.
14. `free` and secure `clear`.
15. Files: handles, `write`, `append`, `set … from` and conversions.
16. Reverse FNB-to-.festl transpilation.
17. AOT native compilation.
18. Benchmarks against equivalent C programs.
19. Environment variables with `get … from env`.
20. Non-blocking blocks, wait for, lock and unlock.
21. Ports and `on request`.
22. Databases: `connect` and `query` for SQLite and PostgreSQL, with things, groups and for each loops.
23. Random values with `get random`, from the system's secure source.
24. TLS with Mbed TLS: HTTP and HTTPS requests, HTTPS serving and encrypted PostgreSQL.
25. Error handling with `attempt` and `on error`.

Milestone 1 covers text, numbers, assign, set and print. Milestone 2 adds comparisons, conditionals, loops, arithmetic and input. Milestone 3 runs both JIT and AOT, ahead of the benchmarks. Milestone 4 adds environment variables, non-blocking blocks and request handling. Milestone 5 adds SQLite and PostgreSQL databases, and random values. Milestone 6 adds Mbed TLS, for HTTP requests, HTTPS serving and encrypted PostgreSQL. Milestone 7 adds error handling with attempt and on error.

## Beta on the Archtelos server

A beta is deployed to the Archtelos server as soon as one runs. Which milestones it needs is still open; request handling, in milestone 4, is the least a server needs.

## Documentation site

festina.archtelos.com is served from `docs/`, which holds only the domain setting. It needs pages for this language before the branch is merged into main.

## Open questions

- **Version number.** The restarted language has no version yet. The previous language reached 0.44; the first release of this one needs a number that can't be mistaken for it.
