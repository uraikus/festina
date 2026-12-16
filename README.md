# Festina

**An English-readable programming language that compiles to native code.**

Every Festina statement starts with a verb and reads as a plain English
instruction. Programs are type-checked before they run, then compiled
through LLVM, either straight into memory or into a standalone
executable that needs nothing installed.

```
assign $name as text
set $name to World
print block quote
Hello, $name!
end quote
```

A small web server backed by SQLite:

```
connect to sqlite /data/app.db
open port get port from env

on request start
    if the path equals '/users' then start
        assign $users as a group of things
        set $users from query select id, name from users
        respond with $users
    end
    else respond with status 404
end
```

## What's built in

- **Files, input and environment variables**, read and written with
  plain statements such as `write $report to file notes.txt`.
- **HTTP and HTTPS serving** with `open port` and `on request`,
  **routes** such as `on route '/users/:id'`, and **HTTP requests** to
  other servers with `request get …`.
- **SQLite and PostgreSQL** with `connect` and `query`, where every
  `$name` inside SQL is a bound parameter.
- **JSON**, which converts to and from things and groups with `from`.
- **Non-blocking blocks**, with locks checked while compiling.
- **Kits**: HTTP, TLS, PostgreSQL, SQLite and JSON are separate parts of
  the runtime, so a program carries only the ones it uses.
- **Error handling** with `attempt` and `on error`.
- **Secure values**: `clear` zeroes memory the optimizer can't skip, and
  `get random …` draws from the operating system's secure source.

## Files

| Extension | What it holds |
|---|---|
| `.fest` | Source code, as people write it |
| `.festl` | Literal source: every slot numbered and every read spelled out |
| `.fnb` | FNB, the compiled binary instruction format |
| `.fuse` | A program of several .fest files: which to include, what they share, and which kits it uses |

One executable, `festina`, runs any of them, converts between the
first three, and compiles any of them into a native executable.

## Status

Programs run. `festina` checks a program, works out every type,
compiles it through LLVM and runs it, for `assign`, `set`, `print`,
arithmetic, input, files, environment variables, `free`, `clear`, `if`,
`else`, `while`, `for each` and `stop loop`, non-blocking blocks with
`wait for`, `lock` and `unlock`, and HTTP serving with `open port`,
`on request`, `respond` and routes, requests to other servers with
`request`, on text, numbers, booleans,
things with properties, and groups of any of them, read from JSON
and written as JSON, SQLite and PostgreSQL databases with `connect` and `query`, random
values with `get random`, and
`attempt` and `on error` for what may fail. HTTPS serving and
PostgreSQL connections are encrypted with Mbed TLS, and so are
requests to other servers at `https://` addresses. Serving runs on
Linux only so far. The language is defined in
[specification.md](specification.md), and the build order is in
[todo.md](todo.md).

Building needs a C11 compiler, LLVM 18 or newer and SQLite's static
library (on Debian or Ubuntu: `apt install llvm-18-dev libsqlite3-dev`).
Mbed TLS is built from its source in `third_party/mbedtls`.
Programs that Festina compiles need none of them to run. The tests
of the PostgreSQL client start a server of their own where PostgreSQL
is installed, and are passed over where it isn't:

```bash
scripts/test.sh                        # builds, then runs every test
build/festina doctor                   # checks this machine can run programs
build/festina hello.fest               # runs hello.fest
build/festina hello.fest --to-festl    # writes hello.festl
build/festina hello.fnb --to-festl     # writes hello.festl back from a compiled program
build/festina hello.fest --compile     # builds the executable ./hello, which needs no Festina to run
build/festina hello.fest --save-fnb --no-run    # writes hello.fnb
scripts/bench.sh                       # times the benchmarks against C
```

```
assign $counter as a number            assign memory 1 as an integer
set $counter to 32             →       set memory 1 to 32
print $counter                         print get memory 1 as an integer
```

Mistakes are reported in plain words:

```
hello.fest, line 2: "sett" isn't a statement. Did you mean "set"?
hello.fest, line 3: $counter is a number but received text.
```

| | |
|---|---|
| **Language specification** | [specification.md](specification.md) |
| **Design decision log** | [decisions.md](decisions.md) |
| **Roadmap** | [todo.md](todo.md) |
| **Changelog** | [CHANGELOG.md](CHANGELOG.md) |
| **Benchmarks against C** | [benchmarks/README.md](benchmarks/README.md) |
| **Working instructions for agents** | [claude.md](claude.md) |

## Design philosophy

- Statements a person can read aloud, one instruction per line
- Every type known before the program runs
- Explicit, predictable memory management with `assign`, `free` and `clear`
- Native code through LLVM, with no interpreter at run time
- Safe defaults: bound SQL parameters, verified TLS and a secure
  random source

## License

MIT — see [LICENSE](LICENSE).
