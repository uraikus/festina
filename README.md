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

Festina is a specification with the first pieces of its transpiler.
The tokenizer, the keyword registry and the first-word rule check every
line of a source file and report errors such as
`report.fest, line 7: "sett" isn't a statement. Did you mean "set"?`,
variable registration gives every `$name` its memory number, and type
inference works out each slot's type and reports errors such as
`report.fest, line 3: $counter is a number but received text.`
Nothing runs yet. The language is defined in
[specification.md](specification.md), and the build order is in
[todo.md](todo.md).

The tests need only a C11 compiler:

```bash
scripts/test.sh               # with AddressSanitizer and UBSan
CC=clang SANITIZE=0 scripts/test.sh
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
