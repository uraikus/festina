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
- **HTTP and HTTPS serving** with `open port` and `on request`, and
  **HTTP requests** to other servers with `request get …`.
- **SQLite and PostgreSQL** with `connect` and `query`, where every
  `$name` inside SQL is a bound parameter.
- **JSON**, which converts to and from things and groups with `from`.
- **Non-blocking blocks**, with locks checked while compiling.
- **Error handling** with `attempt` and `on error`.
- **Secure values**: `clear` zeroes memory the optimizer can't skip, and
  `get random …` draws from the operating system's secure source.

## Files

| Extension | What it holds |
|---|---|
| `.fest` | Source code, as people write it |
| `.festl` | Literal source: every slot numbered and every read spelled out |
| `.fnb` | FNB, the compiled binary instruction format |

One executable, `festina`, runs any of the three, converts between
them, and compiles any of them into a native executable.

## Status

The transpiler works for `assign`, `set`, `print`, arithmetic, `free`
and `clear`, on text, numbers and booleans: it checks a program, works
out every type, and writes the literal .festl form and the compiled
.fnb file, which the loader verifies byte by byte. Nothing runs yet;
the LLVM backend comes next. The language is defined in
[specification.md](specification.md), and the build order is in
[todo.md](todo.md).

Building needs only a C11 compiler:

```bash
scripts/test.sh                        # builds, then runs every test
build/festina hello.fest --to-festl    # writes hello.festl
build/festina hello.fest --save-fnb --no-run    # writes hello.fnb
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
