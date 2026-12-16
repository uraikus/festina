# Roadmap

Open work only. The reasoning behind every closed item is in [decisions.md](decisions.md).

## Build order

Each step is written specification first, tests second and implementation last.

1. Databases, in parts. Built: groups of plain values, `for each` over them and `stop loop`; things and their properties; groups of things, with `index … of`, `extract`, `position of` and `for each thing`; reading and writing JSON, with things and groups inside things; `connect`, `query`, `unsafe query` and `changed rows` for SQLite.
2. Error handling. Built: `attempt`, `if attempt failed`, `message of attempt` and `line of attempt`; `on error`, with `the message` and `the line`, and what follows an uncaught failure in a request, a block and the main program.
3. PostgreSQL. Built: `connect to postgres` with a connection string, signing in with a password, and queries on one connection. Open: the pool, with queries that wait on the event loop instead of holding the program.
4. Random values. Built: `get random text`, `uuid`, `uuid7`, `number` and `decimal`, wherever a value is read. Open: a random number straight into a number property, a group of numbers or arithmetic.
5. TLS with Mbed TLS. Built: the tls kit, with Mbed TLS 3.6 in `third_party/mbedtls`, and encrypted PostgreSQL. HTTPS serving with `open port … with certificate` is built too, and so is `request` to other servers, which waits on the runtime's pool.
6. Tasks with `define task` and `run`.
7. Patterns with `define pattern` and `search for`.
8. Splitting and joining text with `split … by` and `join … by`.
9. Programs of several files with .fuse: `include`, `share memory`, `share tasks`, `use kit` and `auto kit`.

Kits (specification.md 3.27) come with what they hold: the http kit is built, the json kit reads and writes things and groups, the sqlite kit connects and queries, the postgres kit does the same, and the tls kit encrypts the postgres kit's connections, the http kit's HTTPS ports and its requests to `https://` addresses. `use kit` and `auto kit` come with step 9, and until then every program gets the kits its statements need.

Milestone 1 covers text, numbers, assign, set and print. Milestone 2 adds comparisons, conditionals, loops, arithmetic and input. Milestone 3 runs both JIT and AOT, ahead of the benchmarks. Milestone 4 adds environment variables, non-blocking blocks and request handling. Milestone 5 adds SQLite and PostgreSQL databases, and random values. Milestone 6 adds Mbed TLS, for HTTP requests, HTTPS serving and encrypted PostgreSQL. Milestone 7 adds error handling with attempt and on error.

## Backend

Open work in `src/compiler/` and `src/runtime/`:

- **HTTPS serving without tests.** A handshake that has to wait before it can write; the server closing its sending side after a last response (without it the tests pass, more slowly); and a lingering connection let go of as soon as the client closes (without it, five seconds later).
- **HTTPS serving, later.** Keys protected by a passphrase; sessions resumed, so that a returning client skips most of the handshake; an answer in plain text to plain HTTP on an encrypted port; certificates fetched and renewed by Festina itself.
- **The tests' ports.** `scripts/test.sh` gives each serving case a fixed port. A server left over from a run that was killed keeps its port, and the next run talks to it. Pick free ports, or stop what is left over first.
- **Requests on the event loop.** A request to another server is blocking code on one of the pool's threads, at most 64 at a time; more wait their turn. On the event loop none would hold a thread. Until then a server whose handlers call the server itself can fill every thread with requests that wait on further requests of its own, and none moves before a timeout; and a request that waits its turn hasn't started its time limit yet. The same move would let PostgreSQL's pool share the work.
- **Requests keep no connection.** Each request, and each redirect, connects anew and sets TLS up from the start. Connections kept open between requests to the same host, and TLS sessions resumed, would make the second request faster.
- **Requests, later.** A body written on the line (`with` takes a slot); a reply's body as a file, or read a piece at a time; replies compressed with gzip; a proxy; a certificate of the program's own to show a server; a way to trust one more authority for one request; cookies kept between requests; hosts with letters outside ASCII; HTTP/2.
- **A host's name is looked up without a limit.** The lookup is the system's, which can take longer than the request's timeout when no name server answers.
- **Requests without tests.** Trying a host's next address when its first doesn't answer; a host whose name isn't known (`could not find …`), which needs a name server the tests don't have; a reply near 1 GB; running out of memory partway through a reply; and a program that ends while a request is still out, which was tried by hand.
- **Code scanning.** GitHub's CodeQL check on the pull request reports alerts, 22 of them inside `third_party/mbedtls`, which is another project's code and unchanged here. The default setup can't leave a folder out; the advanced setup can, with `paths-ignore: third_party`, and that is a repository setting. In Festina's own code it names: the response head in `festkit_http.c` built with `snprintf` into a buffer sized by a sum (the sum is right, and a bound check would say so in the code); a PostgreSQL password sent where the connection is not encrypted, which 3.18 allows for a local server; and, in the tests, plain `http://` addresses and a file written and then given its mode. Each wants a decision: change the code, or dismiss the alert with the reason.
- **Trusted roots on macOS and Windows.** The tls kit reads the PEM file Linux systems keep, or `SSL_CERT_FILE`. The Keychain and the certificate store are not read.
- **Time limits on connections.** A PostgreSQL server that stops answering, during the TLS handshake or a query, holds the program. Limits come with the pool on the event loop.
- **A smaller Mbed TLS.** The kit is built with the library's default configuration but for its thread guards, which are on, and its self-tests, which are out: about a megabyte in a compiled program. A configuration of Festina's own would leave out what the kit never uses.
- **SCRAM with channel binding** (`SCRAM-SHA-256-PLUS`), which ties a PostgreSQL sign-in to its encrypted connection.
- **A real server.** No test connects over the internet, so no certificate signed by a public authority has been checked by a test; the tests use an authority of their own.
- **Typed values from a source.** SET\_PROPERTY, GROUP\_ADD and the arithmetic opcodes take a slot or a constant of their type and no value source, so a random number can't go straight into them, and neither can a property. Give them the source bits, with the loader and the compiler reading a number from the source.
- **Random values on other systems.** `arc4random_buf` for macOS and the BSDs and `BCryptGenRandom` for Windows are written in `festrt.c` and have never been compiled or run.
- **PostgreSQL's pool.** `with <number> connections` is kept in the file and not used: the postgres kit holds one connection and a query holds the program until the answer comes. The pool needs the event loop, which lives in the http kit; it has to move where both kits reach it.
- **PostgreSQL without tests.** A server that asks for an MD5 digest or a plain password (the tests' server asks for SCRAM-SHA-256), a server that ends the connection while it signs in, and a query with more than 65,535 values.
- **`$1` written by hand.** `query select $$1` puts a placeholder of the program's own into the SQL, beside the ones Festina numbers. Decide whether to refuse it.
- **Out of memory.** The `out of memory.` failure has no test; it needs an allocator that can be made to fail.
- **Input line length.** `set … from input` reads a whole line into memory, with no limit, and a file is read whole the same way.
- **Text that isn't UTF-8.** Input and files are taken as they come. Decide one rule for both: refuse, or pass through.
- **File failures without tests.** Permission denied, a path that is a folder, a write the operating system refuses, and `~/` through a running program.
- **Stopping by a signal.** A program that serves ends cleanly on Ctrl+C. One that doesn't serve still stops at once, without writing its file buffers out.
- **Windows.** The runtime's file calls are POSIX; Windows needs its own.

## Groups and loops

`src/runtime/festrt.c` holds groups, `src/runtime/festkit_json.c` writes them as JSON, and the loop rules are in `src/transpiler/phase2.c` and `fnb_load.c`. Open:

- **A block that failed is named by no label where the wait for it fails.** The specification's message is `block load failed: …`; FNB keeps no labels, so the message says `the block this line waited for failed: …`. Keeping a block's label in FNB would give the specification's wording, and the reverser its real labels.
- **`on error` takes failures from the line it ends on.** One above it stops the program. Decide whether the block should instead be required to come first, or be registered before the program's first line.
- **`the line` is text,** like every property read with `the`, where `line of attempt` is an integer.
- **A failure where a context ends,** such as a file whose last write is refused as its slot is released, stops the program even with `on error`.
- **A route's block that fails** answers 500 and `on error` runs; the request block that handed over to it ends as if the route had answered.
- **Without tests.** A failure in a block while more than 1,024 contexts are live, when the run of `on error` itself has to wait to start.
- **`message of attempt` and `line of attempt` stand in two places:** after `print` and after `set … to`. The specification makes them values, which can stand anywhere, such as in `respond with` or a condition.
- **A slot whose `set` failed inside an attempt** keeps its value, except a number being converted or computed, which may be left as 0. Decide whether that should be the old value too.
- **Running out of memory and nesting too deep are not caught** by an attempt; they stop the program.
- **A failure while a failed attempt lets go of what it held,** such as a file whose last write is refused as its slot is freed, belongs to the attempt around it, or stops the program when there is none.
- **Without tests inside an attempt.** `set … from input` at the end of input, two environment variables that differ only in case, a file slot, and opening a port.
- **Where SQLite's library comes from** is the owner's to choose (decisions.md #430): the system's `libsqlite3.a`, as now, or SQLite's source kept in the repository.
- **`changed rows` only after `set … to`.** The specification lets it stand anywhere a number can, as in `print changed rows`.
- **`index 1 of query …`** in one statement is not built: the rows go into a group first.
- **A query with no `connect` before it fails while running.** The specification makes it a compile error where every path is known, by the tracking definite assignment uses.
- **A query inside `without blocking` still runs in turn** on the program's own thread. The specification gives SQLite queries to the file pool.
- **A query line with an unclosed single quote is refused** before it is known to be a query.
- **A column of bytes that are no text stops the program;** there is no type for bytes.
- **Without tests.** A database another program holds locked for more than five seconds, and a database file that can be read but not written.
- **A group inside a thing is reached by copying it out.** `for each` and `index … of` work on a slot, so `set $tags from tags of $user` comes first, and changes to the copy go back with `set tags of $user from $tags`. Groups of groups can be read, kept and written, but not assigned or looped over.
- **A property that holds a thing or a group can't be printed,** only read into a slot of its own type. A property set from a property is refused.
- **`$user has city of address`** is refused: `has` takes one name.
- **`write` and `append` of a thing or a group to a file** are not built.
- **A slot must be assigned as a thing before `index … of` or `extract` fills it.** The specification lets an untyped slot take its type from them.
- **`position of` only after `set … to`,** like `count of`. `index … of` only as the whole value of a `set`, and only on a group of things: a plain value is read out of a group by a loop.
- **Which slots show a group's things is followed in line order, not through branches.** A slot that shows a group's thing on one path only is still freed with the group.
- **Locks are per slot, and two slots can show one thing.** A block that changes a thing through its own slot, taken from a shared group, is asked to lock the group to read it, but nothing ties the group's lock to another slot that shows the same thing.
- **A property stands in four places:** `print`, `set`, conditions and `add … to` a group of text. Arithmetic with one, and adding one to a group of numbers, are refused.
- **Property names are plain words.** JSON keys and database columns can hold spaces, dots and the words conditions use, such as `and`; reading those needs a way to write such a name, in .fest, in .festl and in FNB.
- **A missing property compared with a number fails while running,** because it is empty text. `has` asks first. A gentler rule would be a change to the specification.
- **A group must say what it holds.** `assign $g as a group`, which takes its type from its first item, is refused until things are built.
- **`count of` only after `set … to`.** The specification lets it stand anywhere a number can, such as in a condition.
- **A non-blocking block can't read `this` freely.** The loop sets `this` each time round, so a block that reads it shares it with the loop and needs a lock the loop itself can't take. Until that has an answer, copy what the block needs into the block's own slot under a lock, or loop inside the block.
- **Text that isn't UTF-8** goes into the JSON as it is, so the output isn't valid JSON then; this waits on the one rule for such text (Backend, above).
- **Without tests.** A loop's item text is released where a `stop loop` leaves the loop and where the loop ends; only a hand-written .festl that assigns the same slot again could tell, and the cases are all .fest. A group so large that its memory can't be had.

## Non-blocking blocks

`src/transpiler/contexts.c` holds the rules, `src/compiler/codegen.c` the coroutines and `src/runtime/festrt.c` the queue of contexts and the file pool. Open:

- **What still holds everyone up inside a block.** File handles and input. Only a file read or written by its path is handed to the pool (specification.md 3.15); the network comes with ports.
- **The event system for sockets** (specification.md 6.6) comes with ports; the queue has no way yet to wait for one.
- **The limit of 1,024 contexts** is fixed in `festrt.h`. Nothing measures whether a starter that waited is let go as soon as a run ends.
- **Without tests.** The pool's fall-back when no thread can be started, and `the program is waiting for something that can never happen.`, which no program that passes the checks can reach.
- **Failures.** `wait for` a block that failed, and locks given back when an attempt fails, wait for `attempt` and `on error` (specification.md 3.22).
- **Where a lock left behind is reported.** After `else`, it is the `else` line, not the `end` before it.
- **Windows** needs its own threads in place of POSIX ones.

## Ports and requests

`src/runtime/festkit_http.c` is the http kit; the rules of responding are in `src/transpiler/contexts.c`. Open:

- **Linux only.** The kit watches its sockets with epoll. macOS needs kqueue and Windows its own, and until then `festina` itself doesn't build there.
- **A body sent in chunks** is refused with 501.
- **`the path` is not decoded.** A program that compares it with text holding a space must write `%20`. Decide whether it should be decoded, with `%2F` left alone.
- **`respond with file`** takes a path written out; a slot or the environment as its path is not built.
- **`the` and `get … from env` inside a block quote** are not offered, so a response that mixes text and a property goes through a slot.
- **The limits are fixed**: 64 KB of headers, 16 MB of body, a minute of silence, 10,000 connections.
- **A handler that never ends** holds its connection for ever; there is no time limit on a request.
- **Without tests.** The one-minute limit, a body near 16 MB, IPv6, running out of descriptors, and stopping while requests are in progress, which was tried by hand.
- **When the request block is handed to the kit** has no test: it must be after the last route's block, which only shows when the main program pauses between the two.
- **Reasons.** Only the common http codes have their own words in the status line; the rest get their class, such as `Client Error`.

## Benchmarks

`scripts/bench.sh` times the programs in `benchmarks/` against C. Open:

- **More to measure.** Memory use, text comparison, starting and waiting for blocks, and a server under load.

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

- **Values from later features.** `query`, `index … of`, `<name> of …`, `the …`, `this …` and `count of` are left untyped. Each needs its type rule when its feature is built.
- **Group item types.** `a group of <type>` is accepted without checking or recording the item type.
- **Lookups.** Names and live slots are found by linear search. Measure on a real program before replacing them with a hash table.

## Phase 1

`src/transpiler/phase1.c` writes `assign`, `set … to`, `set … from`, `print`, arithmetic, `write`, `append`, `free`, `clear`, `if`, `else`, `while` and their blocks. Everything else fails with "can't be transpiled yet" until its step:

- `for each` and `stop loop`.
- The conditions `has`, `is empty` and `attempt … failed`.
- `print from input`.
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
