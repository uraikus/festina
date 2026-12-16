# Changelog

All notable changes to Festina are tracked here. Dates are in
`YYYY-MM-DD`.

## [Unreleased]

### Changed

- **Festina restarts as an English-readable language** (decisions.md
  #288). Every statement starts with a verb, programs are type-checked
  before they run, and they compile through LLVM to native code. The
  language is defined in [specification.md](specification.md), and the
  decisions behind it are entries 289 onward of
  [decisions.md](decisions.md). Source files are `.fest`, literal
  source `.festl`, and compiled FNB files `.fnb`.
- **File handles buffer their writes** (decisions.md #417): many small
  writes through a handle are now about as fast as one large one. A
  program still reads back exactly what it wrote; a program killed
  from outside can lose the last piece written through a handle.
- **Growing text is fast** (decisions.md #414): setting text to its
  own value followed by more now adds to it in place. Building a long
  text a piece at a time took time in proportion to the square of its
  length, and now takes time in proportion to its length.
- **Assigning a slot that is already assigned is an error**
  (decisions.md #410): free or clear it first.

- Text that starts with `the`, such as `print the server is ready`, is
  plain text unless the words name a request's property (decisions.md
  #425). A value that starts with another word of the language whose
  kind isn't built yet gets a message that names the word (#420).

### Added

- **Requests to other servers** (decisions.md #437). `request get
  https://api.example.com/users/$id` sends an HTTP or HTTPS request,
  and `set $reply from request …` keeps the reply as a thing with
  `status`, `body`, `error` and each header, read as
  `content-type header of $reply`. `with` gives a body, `headers` and
  a `timeout`. A `$name` in a written address is percent-encoded.
  Certificates are always checked, redirects are followed, and inside
  a request handler or a non-blocking block the rest of the program
  goes on while the reply is awaited.
- A thing or a group inside a block quote is now an error that says
  what to do (decisions.md #437); it used to give a file that could
  not be loaded.
- **HTTPS serving** (decisions.md #436). `open port 443 with
  certificate cert.pem and key key.pem` serves HTTPS, with TLS 1.2 and
  1.3. The same `on request` block answers plain and encrypted ports,
  and a renewed certificate is taken up without a restart.
- **Responses arrive whole** (decisions.md #436). A response on a
  connection the server then closes could arrive cut short when the
  client had sent something more. The server now says it is done
  sending and gives the client a moment to close.
- **Encrypted PostgreSQL** (decisions.md #435). A connection to a
  PostgreSQL server on another machine is encrypted, and the server's
  certificate is checked against the system's trusted authorities and
  the host name. `sslmode` and `sslrootcert` in the connection string
  work as in PostgreSQL's own client. The tls kit does the encryption
  with Mbed TLS 3.6, whose source is in `third_party/mbedtls`, so
  nothing new is needed to build or to run. `festina doctor` reports
  the list of authorities it finds.
- **Random values** (decisions.md #434). `get random text of 8
  characters`, `get random uuid`, `get random uuid7`, `get random
  number between 1 and 6` and `get random decimal between 0 and 1`
  work wherever a value is read, from `set` and `print` to the
  condition of a `while`. The values come from the operating system's
  secure source, with no weaker fallback and no seed.
- **PostgreSQL** (decisions.md #433). `connect to postgres
  postgres://user:password@localhost/app` connects to a PostgreSQL
  server, and `query`, `unsafe query` and `changed rows` work on it as
  they do on SQLite. The postgres kit is Festina's own client, so
  nothing new is needed to build or to run. Connections aren't
  encrypted yet: a server on another machine is reached only with
  `--allow-unencrypted-postgres`. The tests start a PostgreSQL server
  of their own when one is installed.
- **`on error`** (decisions.md #432). A program with an `on error`
  block no longer stops at a failure no attempt catches: the block runs
  with `the message` and `the line`, a request gets status 500, a
  failed non-blocking block ends and makes `wait for` on it fail, and a
  failed main program skips its rest and ends with exit code 1.
- **Attempts** (decisions.md #431). `attempt start … end`, or
  `attempt` and one statement, runs statements that may fail without
  stopping the program; `if attempt failed`, `message of attempt` and
  `line of attempt` say what happened, and a label picks out one
  attempt. A server can now answer a bad request and carry on.
- **SQLite** (decisions.md #430). `connect to sqlite app.db` opens a
  database file, `query` runs SQL with each `$name` sent as a value
  beside it, `set $users from query …` gives the rows as a group of
  things, `unsafe query` pastes its values in, and `changed rows` says
  how many rows the last query changed. The sqlite kit is a third
  static library and holds SQLite's own, so building Festina now needs
  `libsqlite3-dev` and running a program needs nothing.
- **Reading and writing JSON** (decisions.md #429). `set $user from
  $text` reads a JSON object into a thing and `set $users from $text`
  an array into a group; `set $text from $user` writes it back, and
  `respond with $user` sends it as `application/json`. A property can
  hold a thing or a group, and `city of address of $user` reads a
  property of a property.
- **Groups of things** (decisions.md #428). `assign $users as a group
  of things`, `add $user to $users`, `set $first from index 1 of
  $users`, `extract index 1 of $users to $kept`, `set $n to position
  of $user in $users`, and `for each thing in $users do` with
  `this name` for the item's properties. A slot that shows one of a
  group's things is freed with the group.
- **Things and their properties** (decisions.md #427). `assign $user
  as a thing`, `set name of $user to Bob`, and `name of $user` as a
  value in `print`, `set` and conditions. Each property carries its
  own type and converts while running. `$user has name` and
  `$user is empty` are conditions, and `print $user` writes a JSON
  object.
- **Groups of plain values, `for each` and `stop loop`** (decisions.md
  #426). `assign $names as a group of text` (or integers, decimals or
  booleans), `add … to`, `remove index … of`, `set … to count of`, and
  `print`, which writes the group as a JSON array. `for each text in
  $names do` runs once per item, with `this` for the item and
  `this index` for its place. `stop loop` leaves a `while` or
  `for each` loop early, and `stop loop <label>` an outer one. The
  json kit is a second static library, linked only into programs that
  print a group.
- **The tokenizer, the keyword registry and the first-word rule**
  (decisions.md #394), in C11 under `src/transpiler/`. They check every
  line of a .fest or .festl file against the first-word and quote rules
  and report errors in the form `file, line N: message`, up to 20 at a
  time, with did-you-mean hints.
- **Named-variable registration** (decisions.md #395): every `$name`
  in a .fest file gets a memory ID, after every number written as
  `memory N` is reserved.
- **`assign` and type inference** (decisions.md #396): each slot's type
  from its `assign` or its first value, type errors such as
  `$counter is a number but received text.`, and `a number` resolved to
  an integer or a decimal across the whole file.
- **Phase 1 and the `festina` command** (decisions.md #397):
  `festina program.fest --to-festl` checks a program and writes its
  .festl form, for `assign`, `set`, `print`, arithmetic, `free` and
  `clear`.
- **Phase 2 and the FNB format** (decisions.md #398):
  `festina program.fest --save-fnb --no-run` writes the compiled .fnb
  file, from .fest or .festl, for text, integers, decimals and
  booleans. The specification now fixes opcode numbers, operands,
  flags and constants.
- **Routes and .fuse files in the specification** (decisions.md #415
  and #416): `on route '/users/:id'` blocks chosen by `use route`
  inside `on request`, and .fuse files that `include` several .fest
  files and say which `share memory` and `share tasks`. Neither is
  built.
- **Tasks and patterns in the specification** (decisions.md #399):
  `define task` with `run` and `give back`, `define pattern` with
  `search for`, and `split … by` with `join … by` (decisions.md #400 to
  #407). None is built.
- **The FNB loader** (decisions.md #408): every .fnb file is verified
  before use, byte by byte, and a damaged file is rejected with the
  instruction and the reason.
- **A test suite and CI.** `scripts/test.sh` builds `festina`, runs the unit
  tests and the end-to-end cases in `tests/cases` with any C11 compiler and LLVM 18 or newer, with AddressSanitizer and
  UndefinedBehaviorSanitizer on by default; CI runs it with gcc and
  clang.
- **Programs run** (decisions.md #409). `festina program.fest` checks,
  compiles through LLVM at O2 and runs a program in memory; .festl and
  .fnb files run the same way, and `--save-fnb` keeps the .fnb file as
  well. Run-time failures such as `can't divide by zero.` name the
  source line, stop the program and exit with 1.
- **Conditions, blocks and loops** (decisions.md #410): `if … then`,
  `else`, `else if`, `while … do`, `start` … `end` blocks with
  optional labels, the six comparisons and `and`, on numbers, text and
  booleans. A slot's state is followed through every branch and loop,
  so a program that might use a freed or unassigned slot is rejected
  before it runs, with messages such as
  `$total might not be assigned here.`
- **Files** (decisions.md #411): `write` and `append` to a path or a
  file slot, `set … from file <path>`, and file slots that open on
  first use and keep their place. A handle opens read-only,
  write-only, read-write or append-only to match how the program uses
  it. Failures name the file and the reason, such as
  `can't read notes.txt: it doesn't exist.`
- **Non-blocking blocks** (decisions.md #419): `without blocking`
  runs a statement or a block in the background, `wait for <label>`
  waits for one, and `lock` and `unlock` guard the slots that contexts
  share. A use of a shared slot outside a lock is an error before the
  program runs, and so is a lock that isn't given back. Inside a block,
  reading or writing a file by its path no longer holds up the rest of
  the program.
- **Ports and requests** (decisions.md #423): `open port` and
  `on request` serve HTTP. Inside the block, `the path`, `the method`,
  `the body`, `the <name> parameter`, `the <name> header` and the rest
  read the request; `respond with` sends a value, a status or a file;
  `set the http code` and `set the <name> header` shape the response.
  That every request gets exactly one response is checked before the
  program runs. A server stops cleanly on Ctrl+C.
- **Routes** (decisions.md #424): `on route '/users/:id'` blocks, and
  `use route` inside `on request` to hand a request to the one that
  matches. `the id parameter` reads the piece of the path. No match is
  answered with 404.
- **The http kit** (decisions.md #423): serving is a static library of
  its own, `libfestkit_http.a`, linked only into programs that open a
  port.
- **A limit on running blocks** (decisions.md #420): at most 1,024
  contexts go at once, and a `without blocking` past that waits for one
  to end.
- **`festina doctor`** (decisions.md #420) also runs a non-blocking
  block that is paused and resumed.
- **Kits in the specification** (decisions.md #421): the HTTP, TLS,
  PostgreSQL, SQLite and JSON parts of the runtime are separate static
  libraries, chosen in a .fuse file with `use kit <name>` or worked out
  with `auto kit`. The http kit is built; `use kit` and the other
  kits are not yet (decisions.md #422).
- **Environment variables** (decisions.md #418): `get <name> from env`
  wherever text is read, and the condition `env has <name>`. Names
  ignore case.
- **`input remains`** (decisions.md #418): a condition that is true
  while there is more input to read, so a loop can stop at the end.
- **Benchmarks** (decisions.md #414): `scripts/bench.sh` times six
  programs against the same programs in C; `benchmarks/README.md` has
  the results.
- **Native executables** (decisions.md #413):
  `festina program.fest --compile` builds a standalone executable
  beside the program, from .fest, .festl or .fnb. It needs no Festina
  to run, and behaves as the program does under `festina`. Linking
  needs a C compiler and `libfestrt.a`, which the build puts beside
  `festina`; `festina doctor` checks for both.
- **Reverse transpilation** (decisions.md #412):
  `festina program.fnb --to-festl` writes the literal .festl a
  compiled program stands for. Compiling that .festl again gives the
  same bytes.
- **`festina doctor`** (decisions.md #409) checks that this machine can
  run Festina programs (the LLVM version, native code generation, a
  test program through the JIT, and a linker) and says how to fix
  whatever fails.

### Removed

- The previous language: its Python compiler, C runtime, test suite,
  examples, benchmarks, bootstrap sources, editor support, packaging,
  installer, CI workflow and documentation site pages. They remain in
  the history of main up to commit 67885a1 (version 0.44), and
  decisions.md entries 1 to 287 describe them.
