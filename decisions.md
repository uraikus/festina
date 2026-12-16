# Festina decision log

This file is the project's numbered, chronological decision log. A citation of the form `decisions.md #N` anywhere in the repository means entry N below. The numbering is permanent: entries are never renumbered, reordered or removed, and new ones are appended.

Entries 1 to 287 describe the previous language and live in the history of main up to commit 67885a1. Entry 288 records the restart, and the entries after it record the decisions behind specification.md.

288. FESTINA RESTARTS AS AN ENGLISH-READABLE LANGUAGE

Asked for: make a new branch of this repository and change Festina's direction to the English-readable language drafted as HUM/NIL, because the previous language had grown too broad too quickly and become muddied, and the new design is cleaner and can be deployed on the Archtelos server sooner once a beta runs.

**Decided.**

- The previous language's compiler, runtime, tests, examples, benchmarks, editor support, packaging, CI workflow and documentation pages are removed from this branch. They remain in the history of main up to commit 67885a1 (version 0.44), and entries 1 to 287 of this log describe them.
- The language is named Festina. The draft's names map as follows: HUM becomes Festina; `.hum` source becomes `.fest`; `.huml` literal source becomes `.festl`; the NIL binary format becomes FNB (Festina binary), with `.fnb` files and the magic number `FNB` plus a zero byte; `libhumrt` becomes `libfestrt`; the `hum` executable becomes `festina`; `--save-nil` and `--to-huml` become `--save-fnb` and `--to-festl`.
- The branch holds the specification and project documents only. Following this project's order of work, the specification comes first, tests second and the implementation last.
- The documentation site's custom domain (`docs/CNAME`, festina.archtelos.com) is kept so the domain stays configured; its pages describe the previous language and are removed, so the site needs new pages before this branch is merged.

**Alternatives considered.** Moving the old code into a `legacy/` folder, or keeping it beside the new specification, would keep it one click away but leave two languages in one tree, which is the muddiness this restart removes. Keeping the HUM/NIL names was considered; the NIL name also collides with `nil`, the null value of Go, Ruby and Lisp, in a language that has no null.

**Numbering.** Entries continue from 288 so that no number ever means two things. The entries from 289 onward record the decisions made while the new specification was drafted, oldest first, under its working names, here written with the Festina names.

**Verified.** specification.md was exported from the draft and checked for leftover HUM, NIL, `.hum`, `.huml`, `.nil` and `libhumrt` names.

289. VERB FIRST

Decided 2026-12-08. Every statement starts with its verb: `set memory 1 to …`, `get memory 1 as text`.

290. REQUIRED CONNECTOR WORDS

Decided 2026-12-08. `get … as <type>` and `set … to <value>` are each one opcode; `as` and `to` are required for readability.

291. SHORTHAND FOR NAMED VARIABLES

Decided 2026-12-08. `set $myvar to 32`, `print get $myvar`; the transpiler infers `as <type>`.

292. TEXT NAMES THE STRING TYPE

Decided 2026-12-08. Replaces `string` everywhere.

293. ASSIGN DECLARES A SLOT

Decided 2026-12-08. `assign memory 1 as text`; replaces `allocate` and takes no byte count.

294. TYPE WORDS TAKE AN ARTICLE

Decided 2026-12-08. `as a number`, `as a file`; `text` is the only type without one.

295. PRINT AND ELSE

Decided 2026-12-08. `print` writes a value to output, replacing `output`; `else` joins `if` and `end`.

296. OPCODE CATEGORIES

Decided 2026-12-08. Lead, inner and dual opcodes (section 4).

297. FIRST-WORD RULE

Decided 2026-12-08. Transpilation fails when a line's first word is not a defined lead or dual opcode.

298. FILE TYPE AND WRITE

Decided 2026-12-08. `assign … as a file`, `write <slot> to file <path>`, and `set <text slot> from <file slot>` reads a file.

299. TO AND FROM

Decided 2026-12-08. `to` takes a literal value; `from` takes another slot and converts between types.

300. AMBIGUOUS FIRST VALUES FAIL

Decided 2026-12-08. An untyped slot whose first value could be more than one type stops transpilation with an error.

301. OPCODE CATEGORIES FOLLOW THEN AND ELSE

Decided 2026-12-08. Statement opcodes such as `set` and `print` are dual, since they can follow `then` or `else`; `else`, `end` and `comment` are lead.

302. BLOCKS USE START … END

Decided 2026-12-08. `if <condition> then <statement>` and `else <statement>` take one statement; several go between `start` and `end`.

303. .FEST AND .FESTL

Decided 2026-12-08. People write .fest, with `$names`, blank lines and comments and no `get`. Phase 1 turns it into .festl, the literal form with `memory N` and `get … as <type>`; phase 2 turns .festl into FNB, and FNB reverse-transpiles to .festl.

304. ONE IF PER LINE

Decided 2026-12-08. `then` cannot be followed by `if`; a nested `if` goes inside a block, and `and` joins several conditions.

305. BLOCKS IN FNB

Decided 2026-12-08. `start` exists only in source; every IF closes with END, so one-line and block forms encode the same way.

306. FNB CONDITIONS

Decided 2026-12-08. IF holds a flat list of conditions, each a typed comparison and two values; FNB has no AND opcode.

307. FNB VERIFIER

Decided 2026-12-08. The loader checks every .fnb file in one pass and refuses to compile one that fails.

308. FNB HEADER AND OPERANDS

Decided 2026-12-08. Magic number FNB plus a zero byte, version and section table; 8-byte little-endian operands; no declarations section.

309. NUMBERS

Decided 2026-12-08. A number in .fest; phase 1 picks an integer (signed 64-bit) or a decimal (IEEE 754 double) and writes it into .festl; an integer and a decimal may also be written directly.

310. BOOLEANS AND DEFAULTS

Decided 2026-12-08. Boolean literals are true and false; there is no null, and each slot starts at 0, empty text, false or no path.

311. LITERAL SHAPES AND SINGLE QUOTES

Decided 2026-12-08. An untyped slot takes its type from its first value's shape: single quotes for text, digits for a number, true or false for a boolean; files are never inferred.

312. BLOCK QUOTES

Decided 2026-12-08. Set … to block quote, then lines of text, then end quote; each $name inside is replaced with its value.

313. DEFINITE ASSIGNMENT

Decided 2026-12-08. Assign, free and clear are allowed anywhere; the transpiler tracks each slot through if/else branches and rejects any use that might hit a freed or unassigned slot.

314. CHECKING AS IN .FESTL

Decided 2026-12-08. Phase 2 rejects any get … as \<type> that doesn't match the slot's assigned type, naming the line.

315. MIXING MEMORY N AND $NAME

Decided 2026-12-08. Phase 1 reserves every memory N the file writes, then gives each $name the lowest unused ID in first-use order.

316. NO FIXED-CAPACITY TEXT

Decided 2026-12-08. Text always grows as needed; an optional size can be added later without breaking existing programs.

317. NO ESCAPES

Decided 2026-12-08. A backslash is always a literal backslash; line breaks come from block quotes.

318. APOSTROPHES AND LITERAL $

Decided 2026-12-08. '' stands for one apostrophe inside single quotes; $$ stands for one $ inside a block quote.

319. TEXT IN CONDITIONS

Decided 2026-12-08. Text inside a condition must be in single quotes; any other unquoted word that isn't a slot, a number, true or false is a compile error.

320. LITERALS IN PRINT

Decided 2026-12-08. Print reads its value like set … to; unquoted text containing a real $name fails with "use a block quote to insert values".

321. BLOCK QUOTE DETAILS

Decided 2026-12-08. End quote closes; its indentation is removed from every line; no trailing line break; a $name ends at the first character that isn't a letter, digit or underscore; unknown names are errors.

322. INTERPOLATED VALUES

Decided 2026-12-08. Text goes in as it is; numbers and booleans as print shows them; a file slot is a compile error.

323. READING A FILE BY PATH

Decided 2026-12-08. Set \<slot> from file \<path> reads a whole file into a text slot, with no file slot needed.

324. INTERPOLATION IN .FESTL

Decided 2026-12-08. Inserted values are written {get memory N as \<type>} inside .festl block quotes; phase 1 doubles literal braces to {{ and }}.

325. CASE AND INDENTATION

Decided 2026-12-08. Keywords and $names ignore case; text keeps its case; indentation only matters inside block quotes; .festl uses lowercase keywords and indents blocks by 4 spaces.

326. WRITING TO A FILE SLOT

Decided 2026-12-08. Write \<slot> to \<file slot> writes to the path the file slot holds; any other kind of destination slot is a compile error.

327. FILE HANDLES

Decided 2026-12-08. A file slot is a handle: set … to \<path> binds it, it opens on first use in a mode the transpiler picks, keeps its position, and closes on free, clear or program end.

328. WRITE AND APPEND

Decided 2026-12-08. Write to a path replaces the file; write to a handle goes at its position; append adds to the end of a path or handle; missing folders are never created.

329. PATHS

Decided 2026-12-08. Relative to the working directory; \~/ for the home folder and ../ for the parent; / and \\ both work as separators on every platform.

330. CONVERSION TABLE

Decided 2026-12-08. Set … from converts text to numbers, booleans and file paths, anything to text, integer to decimal, and decimal to integer by dropping the fraction; other pairs are compile errors.

331. RUN-TIME FAILURES

Decided 2026-12-08. The program stops with a message on standard error naming the failure and its line, flushes and closes open files, and exits with code 1.

332. COMPARING TYPES

Decided 2026-12-08. An integer and a decimal compare as decimals; text compares exactly, in Unicode order; booleans allow only equals and does not equal; text against a number, and files, are compile errors.

333. PRINT FORMAT

Decided 2026-12-08. Each print ends with a line break; integers as plain digits; decimals in the shortest form that reads back the same; booleans as true or false; text as is; printing a file slot is a compile error.

334. SECURE CLEAR

Decided 2026-12-08. Clear uses a volatile memset; slots that are ever cleared stay in memory and zero their old text when it grows.

335. LLVM C API ONLY

Decided 2026-12-08. ORC LLJIT, the O2 pass pipeline and object emission all go through LLVM's C API; no C++ bridge.

336. MASTER OPCODE LIST

Decided 2026-12-08. 5.6 is the master opcode list; a read folds into the instruction that uses it, so FNB has no get opcodes; the compiler keeps a stack of open blocks.

337. COMPILER AND RUNTIME LIBRARY

Decided 2026-12-08. The Festina compiler turns FNB into machine code; the Festina runtime library, libfestrt, is linked into every program; the one executable is festina.

338. ERROR MESSAGES

Decided 2026-12-08. Every error reads "file, line N: message", with $names in .fest and memory N in .festl and .fnb; near misses get a did-you-mean hint; up to 20 errors are reported at once.

339. INPUT

Decided 2026-12-11. Set \<slot> from input reads one line from standard input, converted by the conversion table.

340. ARITHMETIC

Decided 2026-12-11. Add … to, subtract … from, multiply … by, divide … by; division by zero and integer overflow fail while running.

341. LOOPS

Decided 2026-12-11. While \<condition> do \<statement>, or do start … end; definite assignment covers loops.

342. BLOCK LABELS

Decided 2026-12-11. Start \<label> … end \<label>; optional, one word, not a keyword, not reused by an enclosing open block; dropped from FNB.

343. END OF INPUT

Decided 2026-12-11. Input remains is a condition that is true while there is more to read; reading past the end fails while running.

344. PRINT FROM INPUT

Decided 2026-12-11. Reads one line and prints it with no slot; literal text that starts with the word from needs single quotes.

345. ENVIRONMENT VARIABLES

Decided 2026-12-11. Get \<name> from env reads an environment variable as text, anywhere a value can be read.

346. PORTS AND REQUESTS

Decided 2026-12-11. Open port \<number> listens; on request start … end handles each request; the \<property> reads the current request.

347. NON-BLOCKING BLOCKS

Decided 2026-12-11. Without blocking runs a statement or block in the background; it runs in order inside and uses non-blocking variants of I/O.

348. WAITING AND LOCKS

Decided 2026-12-11. Wait for \<label> pauses until a block finishes; a slot shared by contexts that can run at once is used only between lock and unlock; lock $a and $b takes several; locking while holding another is a compile error.

349. PROGRAM END AND BACKGROUND FAILURES

Decided 2026-12-11. The program waits for unfinished non-blocking blocks before exiting; a run-time failure inside one stops the whole program.

350. NON-BLOCKING EXECUTION

Decided 2026-12-11. Each non-blocking block is an LLVM coroutine; libfestrt runs one event loop (epoll, kqueue, IOCP) and a CPU-sized thread pool for files; no new dependency.

351. RESPONDING TO A REQUEST

Decided 2026-12-11. Respond with \<value>, respond with file \<path>, respond with status \<number>; exactly one response per request, checked while transpiling.

352. RESPONSE CODE AND HEADERS

Decided 2026-12-11. Set the http code to \<number> and set the \<name> header to \<value> before responding; the \<property> reads the request, set the … to writes the response.

353. REQUEST PROPERTIES

Decided 2026-12-11. The method, path, query, \<name> parameter, \<name> header, protocol, body and address, all text; missing ones read as empty text; the only works inside on request.

354. PORTS AND HANDLERS

Decided 2026-12-11. One on request block serves every open port, and the port tells which; each request is its own context; a port in use fails while running; the program serves until stopped, then finishes requests in progress.

355. HTTPS

Decided 2026-12-11. Not built in for now; Festina serves plain HTTP behind a reverse proxy such as Caddy or nginx, so no TLS library is added.

356. ENVIRONMENT VARIABLE NAMES

Decided 2026-12-11. Names ignore case; two that differ only in case fail while running; a missing variable reads as empty text; env has \<name> tests for one.

357. ENVIRONMENT VARIABLES IN SET

Decided 2026-12-11. Set \<slot> to get \<name> from env; literal text that starts with the word get needs single quotes.

358. DATABASES

Decided 2026-12-11. Connect to sqlite \<path> or connect to postgres \<connection string>, one database at a time; query runs SQL, alone or as a value for set … from and index … of; non-blocking inside without blocking.

359. DATABASE LIBRARIES

Decided 2026-12-11. SQLite's library is built into libfestrt (approved dependency); PostgreSQL uses a client built into libfestrt, with no encryption.

360. REMOTE POSTGRESQL

Decided 2026-12-11. Connecting to a PostgreSQL server off the local machine fails while running unless the program runs with --allow-remote-postgres.

361. VALUES IN SQL

Decided 2026-12-11. Each $name in a query becomes a bound parameter, never pasted text; values only, not table or column names; $$ is a literal $.

362. UNSAFE QUERIES

Decided 2026-12-11. Unsafe query pastes each $name's value into the SQL unchanged, so values can be table or column names.

363. THINGS AND GROUPS

Decided 2026-12-11. A thing holds named properties like a JavaScript object; a group holds values in order like an array; a query gives a group of things; index counts from 1; past the end gives an empty thing; is empty tests for one.

364. OWNERSHIP OF THINGS

Decided 2026-12-11. A group owns its things; reading a freed group or thing without setting it again is a compile error; a thing kept past its group must be extracted.

365. THING PROPERTIES

Decided 2026-12-11. \<name> of \<thing> reads and set \<name> of \<thing> writes; names ignore case; each property carries its own type; missing reads as empty; \<thing> has \<name> tests; properties can nest.

366. EXTRACTING A THING

Decided 2026-12-11. Extract index \<number> of \<group> to \<slot> takes the thing out of the group's ownership, so it outlives the group.

367. EXTRACT REMOVES

Decided 2026-12-11. Extract removes the thing from its group, and the items after it move up one place.

368. LOOPING OVER A GROUP

Decided 2026-12-11. For each thing in \<group> do \<statement or block>; this \<property> and this index read the current item; stop loop \<label> leaves a loop; changing a group while looping over it is a compile error.

369. TO AND FROM

Decided 2026-12-11. Set … to reads its value as print does: a whole slot, get … from env, index … of, this …, the …, \<name> of … or query … is that value, anything else is literal; to keeps the type, from converts and reads sources.

370. BUILDING GROUPS

Decided 2026-12-11. Groups and things start empty; add \<value> to \<group> appends, and an added thing moves in while its slot keeps referring to it; remove index \<number> of \<group> deletes; count of and position of … in.

371. GROUP ITEM TYPES

Decided 2026-12-11. A group holds one type, from its first item or as a group of \<type>; for each \<type> must match; this is the value, or this \<property> for things.

372. CONNECTING

Decided 2026-12-11. A second connect waits for running queries, then switches; a failed connection fails while running; SQLite creates a missing file but not a folder; a query with no connection is a compile error; disconnect closes early.

373. QUERIES FROM SEVERAL CONTEXTS

Decided 2026-12-11. PostgreSQL uses a pool of 10 connections by default, changed with with \<number> connections; SQLite uses one connection and queries take turns.

374. QUERY FAILURES AND CHANGED ROWS

Decided 2026-12-11. A failed query stops the program with the database's message; changed rows gives the count from the context's most recent query; new IDs come from SQL's returning clause.

375. RANDOM VALUES

Decided 2026-12-11. Get random text of N characters, get random uuid and get random number between A and B, from the operating system's secure random source, anywhere a value can be read (3.20).

376. CHARACTERS IN RANDOM TEXT

Decided 2026-12-11. Random text uses the 62 letters and digits (A–Z, a–z, 0–9), with guidance to use 22 or more characters for anything that guards an account.

377. RANDOM NUMBER RANGE

Decided 2026-12-11. Whole bounds give a whole number with both ends included; decimal bounds give a decimal from A up to B; get random decimal between A and B always gives a decimal.

378. UUID VERSIONS

Decided 2026-12-11. Get random uuid makes version 4; get random uuid7 makes version 7, which sorts by creation time.

379. TLS WITH MBED TLS

Decided 2026-12-11. Mbed TLS joins libfestrt (approved dependency) for HTTP requests, HTTPS serving and encrypted PostgreSQL, replacing the reverse-proxy-only HTTPS decision; the wording for each is open.

380. MAKING REQUESTS

Decided 2026-12-11. Request \<method> \<address>, alone or after set … from, with $body and headers $headers; $name in a written address is percent-encoded; works without blocking.

381. REQUEST REPLIES AND FAILURES

Decided 2026-12-11. The reply is a thing (status, body, error, \<name> header of); error statuses are replies; no reply gives status 0, or stops the program if the reply isn't stored; 30-second default timeout; up to 10 redirects, never https to http. JSON added as an open issue.

382. JSON

Decided 2026-12-11. From converts text to and from things and groups as JSON; things and groups sent with with or respond with go out as JSON; null is left out; mixed arrays and bad JSON fail; keys keep their spelling but read without case.

383. HTTPS SERVING

Decided 2026-12-11. Open port N with certificate \<path> and key \<path>, PEM files, reloaded when they change; plain and HTTPS ports can mix; bad files stop the program when the port opens.

384. ENCRYPTED POSTGRESQL

Decided 2026-12-11. Remote connections must be encrypted and checked as sslmode=verify-full; local ones encrypt when offered; sslmode and sslrootcert work as in PostgreSQL's client; --allow-remote-postgres renamed --allow-unencrypted-postgres.

385. ERROR HANDLING

Decided 2026-12-11. Attempt blocks catch run-time failures, and if attempt failed checks for one, like try and catch; the details are open (3.22).

386. ATTEMPT FORM AND ON ERROR

Decided 2026-12-11. Attempt start … end like other blocks, plus attempt \<statement> on one line; on error handles uncaught failures with the for details, and a program with it doesn't stop on a failure.

387. CHECKING ATTEMPTS AND ERROR DETAILS

Decided 2026-12-11. If attempt \[label\] failed checks the latest (or labeled) attempt; message of attempt and line of attempt read its failure; inside on error the same details are the message and the line.

388. WHAT AN ATTEMPT CATCHES

Decided 2026-12-11. Every run-time failure in its own context, innermost attempt first; not failures in non-blocking blocks; no rollback; locks released; slots set inside are maybe-set; no respond inside an attempt.

389. RESPOND NEVER FAILS

Decided 2026-12-11. A response to a client that has gone is dropped quietly; respond with file sends 404 for a missing file and 500 for an unreadable one; respond always counts as the one response.

390. AFTER AN UNCAUGHT FAILURE

Decided 2026-12-11. With on error: a failed request gets 500; a failed non-blocking block makes wait for fail; the main program's rest is skipped and the program exits 1 once nothing is left; on error does the logging.

391. CONSISTENCY PASS 2

Decided 2026-12-11. Brought older text in line with random values, HTTP, TLS, JSON and error handling: one-line statement carriers, get in .fest, defaults for things and groups, wait for and locks after failures, the in on error, the port property, nesting checks, compiler block stack, reverse output and section references. Two questions added to Open issues.

392. PRINTING THINGS AND GROUPS

Decided 2026-12-11. Print writes a thing or group as compact JSON on one line, the same as converting to text, interpolating or responding; replaces tab-separated output.

393. QUERY, UNSAFE QUERY AND REQUEST ARE DUAL

Decided 2026-12-11. They can start a line or follow then, do and else, and stay inner after from or of; after attempt or without blocking, the next word is start or a dual opcode other than if.

394. BUILD STEP 1: THE TOKENIZER, THE KEYWORD REGISTRY AND THE FIRST-WORD RULE

Asked for: go ahead with step 1 of the build order in todo.md.

**Specification first.** Writing the rules down before any code turned up gaps the draft had left open, and each is now a clause:

- **Where a quote opens (3.4).** A single quote opens quoted text only at the start of a word, so `set $note to It's fine` works, and quoted text must close on its own line. Unquoted text runs to the end of the line, so an apostrophe inside a word has to be text; the start of a word is the only place a quote can be meant as one.
- **Where a block quote opens (3.4).** `block quote` opens a block only as a whole value at the end of its line, after `set … to`, `print` or `respond with`, so `set $x to my block quote` stores the words. `end quote` closes in any case, and a block quote left open at the end of the file is an error.
- **What the first-word rule checks (4).** An `if` line needs `then`, and `while` and `for each` need `do`; since text in a condition is quoted, the first bare `then` or `do` ends it. A `$name`, `memory`, a number or quoted text can't start a line, and .festl can't hold blank lines or comments.
- **The exact messages (5.7).** A table now gives the text of every line error, including the did-you-mean hint, which suggests a lead or dual word within two letter changes, and fewer changes than the typed word has letters, so `x` gets no hint.
- **Number shapes (3.5).** The decimal point needs digits on both sides, so `3.` and `.5` are text.
- **The registry (4).** Phrases match word by word in a trie, and the longest phrase wins, so `end quote` beats `end`. Operand shapes move from the registry's nodes to each verb's pattern, because one verb has several patterns: `set $x to …`, `set name of $user to …` and `set the http code to …` expect different things after `set`. The C sketch in section 4 now matches the code.

**Code.** `src/transpiler/` holds the lexer (`lexer.c`), the registry (`registry.c`), error collection (`diag.c`) and the line checks (`first_word.c`), in C11. The trie is built from a phrase table on first use, in static storage, with no allocation; the transpiler is single-threaded.

**No new dependency.** `scripts/test.sh` builds and runs the tests with any C11 compiler (`CC`, default `cc`) and plain `sh`, with AddressSanitizer and UndefinedBehaviorSanitizer on unless `SANITIZE=0`. The tests use a forty-line harness in `tests/check.h`.

**Alternatives considered.** A Makefile or CMake would be the usual build, but each is a build tool, which this project adds only with the owner's permission; a shell script does the job at this size. A test framework such as cmocka or Unity was ruled out for the same reason. Keeping operand shapes in the registry was ruled out for the `set` example above.

**Verified.** The tests were written first and run against stubs: 193 of 261 checks failed, each for a missing behavior. With the implementation, all 266 checks pass under gcc 13 with AddressSanitizer and UndefinedBehaviorSanitizer, and under clang 18 without them, since this environment lacks clang's sanitizer runtime. Valgrind reports no errors or leaks, and gcc's `-fanalyzer` with `-Wconversion` and `-Wshadow` reports nothing after one fix: the trie builder now skips a phrase with no words instead of dereferencing a null node. The CI workflow runs the suite with gcc and sanitizers, and with clang.

395. BUILD STEP 2: NAMED-VARIABLE REGISTRATION

Asked for: continue with the build order.

**Specification first.** Section 3.1 said names get the lowest unused IDs in first-use order, but not what counts as a name or a use. These are now clauses:

- **A name starts with a letter or an underscore**, so `$5` is plain text and `print It costs $5` needs no escaping. Without this, every price would register a slot.
- **A name counts wherever it is written** outside single quotes and comments: on its own, inside a longer word, as in `values ($name)` and `/users/$id`, and inside a block quote. Queries and request addresses put names in the middle of words, so counting only whole words would miss them. `$$` is a literal `$` everywhere, so `$$name` is no name.
- **Slot numbers run from 1 to 4294967295.** `memory 0`, a negative number and a decimal are compile errors, with the message in 5.7. Starting at 1 matches every example in the specification and leaves 0 free to mean "no slot" inside the compiler.
- **`memory N` reserves its number anywhere** except single quotes, comments and block quotes, even inside unquoted text such as `print see memory 5`. Reserving a number nobody uses only skips an ID; telling literal text from a slot reference needs each verb's pattern, which comes with phase 1.
- **A name is kept as first written**, for error messages, and compared without case (5.2).

**Code.** `variables.c` reads a file once, collecting names in first-use order and reserved numbers, then sorts the numbers and hands out IDs in one walk. `lines.c` now holds the line reader and block quote rules that this pass and the first-word pass share, so the two cannot drift apart. The lexer's NAME token follows the new start rule.

**Left for later steps.** Each entry's type and assignment state (5.2) arrive with `assign` and type inference. Names are found by a linear search, which is quadratic in the number of names; it becomes a hash table when a real program shows the need, measured first.

**Verified.** Tests first: 50 of 332 checks failed against a stub. All 332 now pass under gcc 13 with AddressSanitizer and UndefinedBehaviorSanitizer and under clang 18; valgrind reports no errors or leaks; gcc's `-fanalyzer` with `-Wconversion` and `-Wshadow` reports nothing.

396. BUILD STEP 3: ASSIGN AND TYPE INFERENCE

Asked for: continue with the build order.

**Specification first.** Sections 3.2 to 3.5 gave the rules for types; writing the tests against them needed these added:

- **`assign $x` with no type** is the untyped form 3.5 refers to, and an untyped slot that never receives a value is a compile error, since phase 1 would have no type to write into .festl.
- **An integer always fits a decimal slot through `to`** (3.4). Without this, `set $price to $count` would pass or fail depending on whether an `a number` slot happened to resolve to an integer, which a reader of the line can't see. The reverse stays an error: an integer slot can't receive a decimal through `to` or arithmetic, and `from` is how to convert.
- **An untyped slot whose first value is a number is `a number`**, resolved like a declared one, and a number slot that never receives a value is an integer (3.5).
- **`true` and `false` count in any case**, like other words of the language.
- **The messages** for type errors, conversions the table lacks, and malformed `assign`, `set` and arithmetic lines are in a new table in 5.7.

**How numbers resolve.** Every `a number` slot starts as an integer. A decimal literal, a division, a line of input or a conversion from text marks it a decimal. A copy from another `a number` slot is recorded as an edge, and after the whole file is read the marks spread along the edges until nothing changes, so the order of the lines doesn't matter. A copy into a declared integer is a strict edge: if its source ends up a decimal, the copy's line gets the type error.

**Code.** `types.c` reads `assign`, `set … to`, `set … from`, the four arithmetic statements, `free` and `clear`, wherever they sit on a line, and produces one entry per `assign` with the type to write into .festl. `statement_start` in `first_word.c` finds the statement after `then`, `do`, `else`, `attempt` and `without blocking`.

**Scope cuts, each written into todo.md.**

- Slots are followed in line order, not through branches. Branch-aware state belongs to definite assignment, which also has to answer what a slot's type is after an `if` and `else` that assign it different types.
- Values from features that later steps add (`get … from env`, `get random …`, `query`, `request`, `index … of`, `<name> of …`, `the …`, `this …`, `count of`, `from file`) are recognized and left untyped, so they raise no error and don't affect number resolution. Each gets its rule with its feature.
- `a group of <type>` is accepted without checking the item type.
- Unquoted text that holds a `$name` is read as text; the "use a block quote" error of 3.7 arrives with the `set` and `print` patterns in phase 1.

**Verified.** Tests first: 122 of 476 checks failed against a stub. All 476 now pass under gcc 13 with AddressSanitizer and UndefinedBehaviorSanitizer and under clang 18; valgrind reports no errors or leaks; gcc's `-fanalyzer` with `-Wconversion` and `-Wshadow` reports nothing.

397. BUILD STEP 4: PHASE 1 FOR ASSIGN, SET, PRINT, ARITHMETIC, FREE AND CLEAR, AND A FESTINA COMMAND

Asked for: go ahead with phase 1 first, covering milestone 1's statements; and make mismatched types across `if` and `else` a compile error.

**Decided by the owner.** A slot that every branch leaves assigned must have the same type in each (3.9). The rule is written; checking it arrives with branch tracking, listed in todo.md.

**Specification first.** These were needed before phase 1 could be tested:

- **Unquoted text** loses the spaces before and after it, and `$$` in it stands for one `$` (3.4), as in block quotes. .festl has no names, so phase 1 writes a plain `$`.
- **Block quotes in .festl** start at the left edge: phase 1 removes the indentation the `end quote` line set, so phase 2 has nothing to remove (3.4).
- **`festina program.fest --to-festl`** runs phase 1 alone and writes `program.festl` beside the source (7). The flag already turned .fnb into .festl; this gives the same output from the other side, and gives the project a program to run.
- **Messages** (5.7) for a slot with no `assign` before it, a `$name` in unquoted text, a file slot printed or put into text, `print` with no value, and `free` or `clear` without exactly one slot.

**Code.** `phase1.c` runs the line checks, registration and type inference, stops if any reported an error, and otherwise writes each line in its .festl form: `$names` as `memory N`, the inferred type in every `assign`, reads spelled `get memory N as <type>`, keywords in lowercase, and block quotes with values in braces. `values.c` holds the value reading that phase 1 and type inference share. Each definition in the type table now records the line of the `free` or `clear` that ends it, so a read finds the type its slot has on that line. `src/main.c` is the command.

**Arithmetic came along.** The plan named `assign`, `set` and `print`; the four arithmetic statements were already typed by step 3 and each is one line of output, so they are in.

**Not built yet, and said so.** A statement phase 1 can't write yet fails with `"if" can't be transpiled yet.`, and a value from a later feature with `this value can't be transpiled yet.`, so no program is ever half-translated without notice. These two messages describe the build, not the language, so they are not in the specification; they disappear as the steps in todo.md land.

**Verified.** Tests first: 60 of 596 checks failed against a stub. Three failures after implementing were mistakes in the tests, not the code: they wrote `memory 1` and `memory 2` beside names, forgetting that written numbers are reserved first; the transpiler's "isn't assigned" errors were right. All 596 checks and 4 end-to-end cases now pass under gcc 13 with AddressSanitizer and UndefinedBehaviorSanitizer and under clang 18. Valgrind reports nothing on the tests or on the command. gcc's `-fanalyzer` found one real fault, a file left open when writing the output failed, now fixed.

398. BUILD STEP 5: PHASE 2 AND THE FNB WRITER

Asked for: start phase 2.

**Specification first.** Section 5.3 gave the header and the instruction record, and 5.6 named the opcodes, but nothing could be written to a file until these were fixed:

- **Opcode numbers.** An opcode's high byte is its family and its low byte its place in it, so new opcodes never renumber old ones. Types have codes (text 1, integer 2, decimal 3, boolean 4, file 5, thing 6, group 7) that the numbers reuse: MEMORY\_ASSIGN plus the code, and CONVERT with the source code in the high four bits and the target in the low four, so CONVERT\_TEXT\_TO\_INTEGER is 0x0312. A dense numbering would make a smaller dispatch table, but every later family would land wherever there was room. The table for these numbers is about 2,600 entries, which is nothing.
- **Operands** for each instruction built so far, in a table.
- **Flags.** Bit 0 says the value operand is a constant, and bit 1 that it is an integer slot to widen to a decimal, the same two ideas the condition encoding in 5.4 already uses.
- **Constants.** Integers are 64-bit two's complement, decimals IEEE doubles, booleans 0 or 1, and text is UTF-8 with no terminator.
- **Layout.** Instructions at offset 56, then operands, then constant data, with zeros up to each 8-byte boundary. The version is 0.1.
- **Text parts.** A part's kind is 0 for a constant or the type code of a slot, since every opcode is typed and the compiler must know how to turn the slot into text.
- **Two cases that need no opcode of their own.** A `set … to` from an integer slot into a decimal slot is CONVERT\_INTEGER\_TO\_DECIMAL, and a `set … from` between slots of one type is a plain MEMORY\_SET.
- **Literals.** Quotes come off only when the whole value is one quoted text, so `say 'hi' now` keeps its quotes. A whole number must fit 64 bits and a decimal must be finite.
- **.festl's own errors** (5.7): a missing type, a slot written without `get`, a `get` that names the wrong type, a number too large, and a stray brace in a block quote.
- **`--save-fnb --no-run`** (7) writes the .fnb file without running. `--save-fnb` alone means "run and keep the file", and nothing runs yet, so the flag that exists today says what it does.

**Phase 2 checks its own input.** .festl can be written by hand, so phase 2 does not trust it: it applies the first-word rules, follows each slot's type, and checks every `get … as <type>` and every value against it.

**Errors keep the source's line numbers.** Phase 1 now returns, for each .festl line, the .fest line it came from, and phase 2 reports through that map, so a problem found in phase 2 still names the line the person wrote.

**Code.** `fnb.c` is the format: opcode numbers and a writer that gathers instructions, operands and constant text and lays out the file. `phase2.c` reads .festl and drives it. The command gained `--save-fnb --no-run` for .fest and .festl.

**Scope.** Text, integers, decimals and booleans. Files, things and groups, and every statement beyond `assign`, `set`, `print`, arithmetic, `free`, `clear` and `set … from input`, fail with "can't be compiled yet", listed in todo.md. Each text constant is stored where it is used; identical ones are not shared.

**Verified.** Tests first: 132 of 794 checks failed against stubs. Two expectations in the new tests were miscounted by hand (an operand total and a text length) and were corrected before the implementation was written. All 826 checks and 4 cases pass under gcc 13 with AddressSanitizer and UndefinedBehaviorSanitizer and under clang 18; one case compares a whole .fnb file byte for byte, and the same bytes come from the .fest and from its .festl. Valgrind reports nothing on the tests or the command. gcc's `-fanalyzer` with `-Wconversion` found a signed-to-unsigned conversion and a possible null passed to `fwrite` for an empty file; both are fixed.

399. TASKS AND PATTERNS JOIN THE SPECIFICATION

Asked for: add to the specification a way to define and run a task, and a way to define a pattern and search text for it, with these examples: `define task 'my task' start` … `end`, `run 'my task' with $my_argument`, `run 'my task'`, `define pattern 'my pattern' 3 digits then 3 alphanumerics then end`, and `set $results in search for 'my pattern' from $page`.

**Decided by the owner.** A task is basically a function. Its name needs quotes only when it has a space. Run `with` a value, the task reads that value as `this`. A task takes one argument, so several values are wrapped into one thing. A pattern is named the same way and is written as parts joined by `then`.

**Written.** Sections 3.23 and 3.24 hold exactly this much. `define` is a lead opcode, `run` a dual one and `search for` an inner one (4). Both features are at the end of the build order.

**Open.** Everything the examples leave unsaid is listed in todo.md under Open questions, to be settled one at a time before either feature is built.

400. A TASK GIVES A VALUE BACK WITH GIVE BACK

Asked: can a task give a value back? Suggested and approved: yes.

**Decided.** `give back <value>` ends the task and hands the value to the line that ran it, and `set <slot> from run <name> with <value>` stores it, the shape `set … from query` and `set … from request` already have. Every `give back` in one task gives the same type. `set … from run` on a task that gives nothing back is a compile error, and a result nobody stores is dropped. `give back` is a dual opcode, and `run` is also inner after `from` (4).

**Why.** Without it a task could only hand results back through shared slots, which is hard to follow and runs into the locking rules for non-blocking blocks (3.15).

**Alternative considered.** `return`, the word most languages use, was passed over because the language reads as plain instructions, and "give back" says what happens.

401. WHAT THIS MEANS INSIDE A TASK

Asked: what is `this` in a task run without `with`, and inside a `for each` loop in a task? Suggested and approved.

**Decided.** Every `run` of a task hands over the same type, which is the type of `this` in it, so the argument's type is known before the program runs. Every `run` of one task hands over a value or none does, and reading `this` in a task run without `with` is a compile error. Inside a `for each` loop, `this` is the loop's item and hides the task's argument; a task that needs both copies the argument into a slot first.

**Alternative considered.** A second word for the task's argument, such as `the argument`, would keep the two apart. The owner's `this` was kept: the copy is one line, and one word for "the value in hand" is less to learn.

402. A TASK'S SLOTS, AND HOW TASKS COMPILE

Asked: which slots can a task use? The owner then asked two things: whether copying a task's content into each place it runs would be faster, and whether tasks need their own slots at all, given `lock` and `unlock`.

**Decided.** A slot a task assigns is its own: each run gets a fresh one that lives for that run. A slot it doesn't assign is the program's, read and changed directly, checked for assignment at every `run` line and subject to the lock rules of 3.15 (3.23). Each task compiles to one private function that LLVM's O2 pipeline is free to copy into its callers, and a task run from one line is always copied in (6).

**Why own slots, when locks exist.** Locks make a shared working slot safe but slow: two requests running the same task at once would have to take turns for the whole task, so every SQL helper would run one request at a time. A slot per run needs no lock.

**Why the program's slots too.** Passing every value through `this` is safe but heavy for small programs, and a task that reads a setting such as a site name should be able to. The first suggestion, own slots only, was replaced by this one after the owner's question.

**Why not copy tasks in the transpiler.** LLVM already inlines small functions and skips large ones run from many places, where copying would bloat the executable. Always copying would also rule out a task running itself and blur which line a run-time error belongs to. For tasks that wrap SQL the call is a few nanoseconds beside a query.

403. WHERE TASKS ARE DEFINED AND RUN

Asked: where can tasks be defined and run? Suggested and approved.

**Decided.** Tasks are defined at the top level only and can be run above their definition. Names are unique, ignore case, and are separate from pattern names. A task can run itself, to a depth of 10,000, past which it fails while running with a message an attempt can catch. `without blocking run …` works. A failure inside a task is a failure of the `run` line. `respond` inside a task is a compile error.

**Why a depth limit.** Without one, a task that never stops running itself ends in a stack overflow, which the operating system reports as a crash with no line number. A counted limit turns it into an ordinary failure. 10,000 is far above any sensible depth and well inside a default stack for small frames; it is a number to revisit when the backend can measure frame sizes.

**Why no respond in a task.** The transpiler checks that every path through `on request` responds exactly once. Allowing `respond` in tasks would make that check follow every task and every path inside it, the same reason `respond` is barred from attempts (3.22).

404. THE SEARCH LINE READS SET … FROM SEARCH FOR … IN

Asked: the owner's example read `set $results in search for 'my pattern' from $page`; was `in` meant? Suggested and approved: `set $results from search for 'my pattern' in $page`.

**Why.** Every other `set` line has `to` or `from` after its slot, and `from` already means "receive the result of doing something" for `query`, `request` and `run`. `in $page` says where to look, as people say it. A search also works in a condition with `is empty`, as a query result does.

405. PATTERN PARTS, AND PATTERNS AS REGULAR EXPRESSIONS COMPILED TO STATE MACHINES

Asked: which parts can a pattern have? Suggested and approved, with the owner adding: in transpilation a pattern should be a regular expression, unless something else is more efficient.

**Decided, the parts.** Kinds: `digits`, `letters`, `alphanumerics`, `spaces`, `characters` and quoted text. Counts: an exact number, `A to B`, `N or more`, `any number of`, and `optional`. Places: `start` first and `end` last. Choices and patterns inside patterns are left for later; neither changes what is written now.

**Decided, the form.** Both halves of the owner's instruction hold, at different stages:

- **In FNB a pattern is a regular expression**, in the small subset the table in 3.24 lists. It is compact, anyone can read it in a dump, other tools understand it, and the reverse transpiler can turn it back into words because the subset maps one to one.
- **When compiled it is something more efficient than a regex engine.** The compiler turns the expression into a deterministic state machine and emits it as native code, one function per pattern. A general engine interprets its pattern while the program runs and, if it backtracks, can take exponential time on hostile text; a compiled state machine does neither.

**Why no library.** PCRE2 or RE2 would be a new dependency for every compiled program, and the pattern language is small enough not to need one: no backreferences, no lookaround, and for now no alternation, so the state machines stay small.

**This also settles how matching is built** (one of the open pattern questions): time in proportion to the text, for every pattern.

406. A SEARCH GIVES BACK A GROUP OF THINGS

Asked: what does a search give back? The owner: a group of things, with properties for what matched, where it started, and so on.

**Decided.** One thing per match, in order, with `text` (what matched), `position` (where it starts, counting characters from 1) and `length` (how many characters). No matches gives an empty group. Matches don't overlap, and the longest match wins.

**The names.** `position` was kept over `start`, which is already the word that opens a block, and `end` was left out for the same reason: a match's end is its position plus its length. `position of <match>` has no `in`, which tells it apart from `position of <thing> in <group>` (3.19).

**Left for later.** Named pieces of a match, such as the area code of a phone number, need their own wording in `define pattern`.

407. SPLITTING AND JOINING TEXT

Asked for: a text delimiter. Understood, and confirmed by the owner, as a way to split text into pieces at a delimiter; the suggestions were approved as given.

**Decided.** `set <group> from split <text> by <delimiter>` gives a group of text, and `set <text> from join <group> by <delimiter>` reverses it (3.25). The delimiter is quoted text or a text slot of any length; empty pieces are kept; text without the delimiter gives one item; and `split … by pattern <name>` splits at each match of a pattern.

**Filled in while writing.** An empty delimiter for `split` is an error, at compile time when written out and while running when it comes from a slot, since splitting on nothing has no sensible answer. `join` accepts an empty delimiter, takes groups of text, integers, decimals or booleans, and writes each item as `print` does.

**Why empty pieces are kept.** Dropping them would shift every later column of a line such as `a,,b`, and a program that wants them gone can skip empty items in its loop; the reverse can't be recovered.

408. BUILD STEP 6: LOADING AND VERIFYING FNB FILES

Asked for: continue with the loader, after checking whether LLVM can be installed.

**LLVM.** The workspace has LLVM 18.1.3's shared library but not its C headers; the `llvm-18-dev` package that carries them is available and installs when the backend step begins.

**Specification first.** Section 5.5 listed what the loader checks. Added:

- **The loader stops at the first problem.** One damaged byte, such as an offset, makes everything after it look wrong, so a list of errors would mislead.
- **Instructions are counted from 0** in messages, matching how WAIT names an instruction (5.6).
- **More to check:** the header's flags and reserved bytes are zero; sections sit on 8-byte boundaries, in order, with whole numbers of instructions and operands; an instruction's reserved field is zero and it sets only its opcode's flags; a slot ID is at least 1; boolean constants are 0 or 1, decimal constants are finite, and text parts have a known kind.
- **The messages**, in a table in 5.7: header problems read `program.fnb: <reason>` and instruction problems `program.fnb, instruction 3: <reason>`.

**Code.** `fnb_load.c` holds one table with every opcode's name, operand form, types and allowed flags, and checks each instruction against it while following each slot's type. Slot types live in a hash table sized by the file's operand count, so a file that claims slot 4,000,000,000 can't make the loader allocate for it. A loaded program points into the file's bytes, with accessors for instructions, operands and constant text that the backend will read.

**An opcode without a handler is unknown.** MEMORY\_ASSIGN\_FILE and the other opcodes the specification numbers but the build doesn't compile yet are rejected as unknown, which is the rule in 5.5: every opcode must have a handler.

**Slots are followed in instruction order**, as phase 1 and phase 2 follow them in line order. Branch-aware checking arrives with the control opcodes.

**The command checks itself.** `--save-fnb --no-run` loads what phase 2 wrote before saving it, and the phase 2 tests load every file they produce, so the writer and the loader can't disagree unnoticed.

**Verified.** Tests first: 137 of 1,088 checks failed against a stub; one expectation in the new tests miscounted the instructions of its own program and was corrected. A further test takes a valid file, changes every byte two ways and cuts the file at every length, loading each result under AddressSanitizer: no change crashes the loader or reads outside the file, and every rejected file has exactly one message. 1,847 checks and 4 cases pass under gcc 13 with sanitizers and under clang 18; valgrind and gcc's `-fanalyzer` report nothing.

409. BUILD STEPS 7 TO 9: THE LLVM BACKEND, RUNNING PROGRAMS, AND FESTINA DOCTOR

Asked for: go ahead with the backend, and have `festina doctor` help during difficult first setups.

**Specification first.** Added before any code: the run-time failure messages as a table in 5.7; how decimals print (plain from 0.000001 up to 1e21, scientific outside that, `-0` as `0`); conversion details (spaces and tabs around a number are ignored, decimals accept scientific form); dividing a decimal by zero fails as dividing an integer does; how slots are stored (6.3); and `festina doctor` (7).

**One function per program.** The whole program compiles to one LLVM function. Each `assign` is a stack allocation in the entry block: a 64-bit integer, a double, a one-bit boolean, or a text record of buffer, length and capacity. O2 turns the number slots into registers.

**Dispatch is a table indexed by opcode** (6.1), sparse, with one handler per opcode family. The loader already rejects every opcode without a handler, so the compiler never meets one.

**Text lives in libfestrt.** `src/runtime/festrt.c` owns text buffers, printing, conversions, input and failures. Compiled code calls it; in JIT mode the functions are given to the JIT by address, since libfestrt is part of `festina` itself. Text built from parts is built apart from its target and then moved in, so `set $name to` a block quote that reads `$name` works.

**Integer arithmetic is checked.** Add, subtract and multiply use LLVM's overflow-checking intrinsics; divide checks for zero and for the one quotient that doesn't fit. A failure branches to a call that never returns.

**Secure clear** zeroes the slot with a volatile memset, and a slot that is ever cleared has volatile loads and stores, so no copy of it stays in a register (6.4).

**Failures name the source line.** Phase 2 now records each instruction's source line, through phase 1's line map, and the compiler puts it in the failing call. A .fnb file carries no lines, so its failures name the instruction.

**The JIT** is ORC LLJIT through LLVM's C API. The module is verified, optimized with the `default<O2>` pipeline for the host processor, and run. Text still assigned at the end is freed.

**`festina doctor`** reports the LLVM version, whether LLVM can make code for this machine, whether a test function compiles and runs through the same JIT path a program takes, and whether a linker is on the path. Each failure prints its fix. A missing linker doesn't fail the command, because only `--compile` needs it. `scripts/test.sh` runs doctor after building, and says how to install LLVM when it can't find it.

**Commands added:** `festina program.fest`, `program.festl` and `program.fnb` run a program; `--save-fnb` without `--no-run` saves and runs.

**Build.** LLVM 18 or newer is found through `llvm-config` (`LLVM_CONFIG` chooses one). CI installs `llvm-18-dev`.

**Verified.** Eleven programs with their expected output were written first, under `tests/cases/run`: values and conversions, text parts, input, and seven run-time failures. Each runs from .fest and again from its saved .fnb. 1,930 checks and 15 cases pass under gcc 13 with AddressSanitizer and UBSan, and under clang 18. A deliberately wrong expected output made the script fail, so the cases do check. valgrind reports nothing on the programs tried (hello, numbers, text, input, and a failing run). gcc's `-fanalyzer` reports nothing at -O1 and -O2; at -O0 it reports one finding in `phase1.c`, a 32-byte buffer that holds at most `memory 4294967295`, which is a false alarm.

**Not covered.** The out-of-memory failure has no test. `--compile`, `--to-festl` from .fnb, and everything past arithmetic and input are not built.

410. BUILD STEPS 10 TO 12: COMPARISONS, IF AND ELSE, BLOCKS, AND WHILE LOOPS

Asked for: continue with the build order.

**Specification first.** Added before any code: the Control and Comparison opcode numbers and operands (5.6); how a condition that mixes an integer with a decimal is stored (5.4); what the loader checks in a condition (5.5); and every new message (5.7). Three rules were written down that the text implied but didn't say:

- **Assigning a slot that is already assigned is a compile error** (3.9). Section 3.5 already said a slot's type is fixed until it is freed. Before this, a second `assign` was accepted and leaked the slot's text.
- **A loop body must leave every slot as it found it** (3.12), spelled out as two cases: a slot assigned in the body must be freed before the body ends, and a slot from before the loop can't be left freed.
- **Each side of a comparison** is a slot, a number, `true`, `false` or quoted text, and two literals may be compared.

**One set of rules for slot states, used four times.** `flow.c` holds definite assignment: a slot is not assigned, assigned, or assigned on some paths only. Type inference, phase 2 and the loader all use it, so .fest, .festl and .fnb files are judged alike. It keeps a log of changes and undoes or merges them where paths part and meet, so its cost follows the number of changes, not the number of slots times the number of blocks; a hostile .fnb file with thousands of nested IFs costs memory in proportion and nothing more.

**One reader for block structure.** `blocks.c` turns lines into events in the order FNB stores them: IF, ELSE, WHILE, a statement, and a close for each. An `if` stays open until the next statement line shows whether `else` follows, which is how a one-line `if` gets its END. `else if` is an ELSE holding an IF, so a chain closes with one END for each IF. The line checker uses it to report block errors; type inference, phase 1 and phase 2 use it to follow the same blocks.

**Type inference follows branches.** It records each change of a slot's state with the line after which it applies, so phase 1 can ask for a slot's state on any line. Assigns of one slot that meet where branches join are paired: an untyped one takes the other's type, two `a number` assigns become integers or decimals together, and any other difference is the error `$value is text in one branch but an integer in the other.`

**Conditions.** A comparison's operand holds a typed comparison opcode, with the comparison in the high four bits of its low byte and the type in the low four: GREATER\_THAN\_INTEGER is 0x0832. An integer slot beside a decimal sets its widening bit; a whole number written beside a decimal is stored as a decimal constant.

**Code generation.** IF and WHILE test their conditions in order, and the first false one branches away, so `and` short-circuits with no extra work. A stack of open blocks holds each one's basic blocks. Text is compared by `festrt_text_compare`, byte by byte, which is Unicode order for UTF-8.

**Slot storage no longer needs the slot's state.** Every opcode is typed, so the compiler takes each slot's type from the instruction that uses it. A slot has one stack allocation for each type it is ever assigned. Text storage starts empty and is empty whenever the slot isn't assigned, so `free`, `clear` and the end of the program release it without knowing which branch ran.

**.festl indents blocks by 4 spaces**, as decided on 2026-12-08, whatever the source used, and a block quote's lines move with the statement that opens it.

**Messages.** A use where only some paths assign reads `$total might not be assigned here.`; the loader's shorter form for paths that disagree is `memory 2 has a different state on each path.`

**Verified.** Cases first: 15 of 26 failed before the code existed. 2,931 checks and 27 cases pass under gcc 13 with AddressSanitizer and UBSan and under clang 18; every run case runs from .fest and again from its .fnb. Two deliberate faults, one in the merge rule and one in text comparison, each made tests fail. valgrind reports no memory errors on the new programs or error cases. gcc's `-fanalyzer` reports nothing at -O1 and -O2, after guards were added where it flagged four pointers and a false leak. Every byte past the header of three compiled programs was changed two ways and each file run through the loader and the JIT, 9,260 files in all: none crashed and none failed LLVM's verifier; 35 ran past a 3-second limit, which is what a changed loop bound does.

**Found on the way.** An `else start` inherited the label of its `if` block, so a bare `end` failed to close it; fixed, with a test. Two roadmap lines left from the previous step said `--save-fnb` and `festina program.fnb` waited for the backend; removed.

**Not covered.** `input remains`, `env has`, `has`, `is empty` and `attempt … failed` conditions report "can't be transpiled yet" until their features are built, and so do `for each` and `stop loop`. A condition with more than 21,845 comparisons has a message but no test.

411. BUILD STEP 13: FILES

Asked for: continue with the build order.

**Specification first.** Section 3.8 described files; these were added before any code: the file opcode numbers and operands (5.6), the bits a file assign carries, the messages (5.7), and six points 3.8 left open. Each takes the plainest reading, and each is easy to change:

- **A handle that is only appended to never empties its file.** The text named read-only, write-only and read-write handles; an append-only handle opened as write-only would have wiped a log on its first use.
- **`set $copy to $myfile` copies the path only.** The copy is a handle of its own, not yet open, with its own position.
- **What can be written:** text, numbers and booleans, as `print` shows them, with no line break added. A file slot can't be.
- **A path after `file` is literal text.** A path built from values goes through a text slot and `set $myfile from $path`.
- **An untyped slot can't take its type from a file slot**, since that could mean the path or the contents, and **input can't go straight into a file slot**.
- **Files are written straight through**, with no buffer in Festina. That makes `clear` simple and loses nothing when a program fails; a buffer can come later if measurements ask for one.

**A handle's uses are counted per assign, not per slot.** Phase 2 gives each `assign … as a file` a handle, notes every read, write and append on it, and writes the result into the assign's flags once the whole file is read. Assigns that meet where branches join become one handle, so both open the same way. A slot freed and assigned again starts a new handle, so an earlier life's reads don't change how a later one opens.

**The loader checks uses.** A file slot's state carries its assign's bits, so a read through a handle not opened for reading is rejected, and so are branches whose assigns disagree.

**Opcodes.** Files are family 0x05, with the operation in the high four bits of the low byte and the value's type in the low four: WRITE\_TEXT is 0x0511, APPEND\_BOOLEAN 0x0524, READ\_FILE\_TEXT 0x0531. Reading through a handle is CONVERT\_FILE\_TO\_TEXT, and pointing one at a path held in text is CONVERT\_TEXT\_TO\_FILE, so the conversion table and the opcodes stay one thing.

**Runtime.** `festrt.c` uses the operating system's own open, read and write. A file opens on its first use: read-only, or read-write and created if missing, or write-only and emptied, or append-only. `~/` is the HOME folder and `\` becomes `/`. A path with a zero byte is refused rather than cut short. Failures name the file and the reason in plain words: `can't read notes.txt: it doesn't exist.`

**Code generation.** A file slot is a small record on the stack, empty whenever the slot isn't assigned, like text; `free`, `clear` and the end of the program close it whichever branch ran. Numbers and booleans are written through the same text the `print` path builds.

**Verified.** Cases first: 8 of 34 failed before the code existed. 3,091 checks and 34 cases pass under gcc 13 with AddressSanitizer and UBSan and under clang 18. Two deliberate faults, a write-only handle that doesn't empty its file and joined handles that don't share their uses, each made tests fail. valgrind, with descriptor tracking on, reports nothing on the file program or the three failing ones. gcc's `-fanalyzer` reports nothing at -O1 and -O2. Every byte of the file program's instructions and operands was changed two ways and each result run through the loader and the JIT, 3,280 files: none crashed and none failed LLVM's verifier.

**Not covered.** Nothing tests `~/` through a running program, only through the function that resolves it; permission failures and a path that is a folder have messages but no tests. Reading a file doesn't check that it is UTF-8; text from input isn't checked either, and one rule should cover both. Windows needs its own file calls.

412. BUILD STEP 14: REVERSE TRANSPILATION

Asked for: continue with the build order.

**Specification first.** Section 8 said what the output keeps; three things were added before any code: how each value is written, what the result promises, and the one failure.

**What the result promises.** Compiling the .festl again gives a program that behaves the same; for a file `festina` wrote, it gives the same bytes. The second half is what the tests hold it to. A file made another way can come back different in form and equal in meaning: parts that are all constant text come back as one text, for example.

**How values are written.**

- Text is unquoted when that reads back the same, and in single quotes when it is empty, starts or ends with a space, holds a tab or another control character, a `$`, or an apostrophe at the start of a word, or starts with `get`, `memory`, `block`, `input` or `file`. Quoting is always safe, so the unquoted form is only there to be readable.
- Text in a condition and text being converted with `from` is always quoted, so `set memory 1 from '12'` stays a conversion of text and isn't read as the number 12.
- Text with a line break, and all text built from parts, is a block quote, with braces doubled and its lines at the block's indentation.
- A decimal always shows a point, as in `2.0`, so it reads back as a decimal wherever it stands. It is written in full, since the lexer takes no scientific form, with the fewest digits that give the same number: the largest decimal takes 309 digits.

**Blocks.** A body of one statement stays on its line. An empty body, a longer one, or one that is itself an `if` or a loop gets `start` and `end`. An ELSE holding nothing but an IF comes out as `else if`. The writer finds each block's ELSE and END in one pass and then walks the instructions with a stack, so thousands of nested blocks need no deep recursion.

**Text .festl can't spell.** A block quote line can't end with a carriage return or read `end quote`, and text outside a block quote can't hold a line break. No source produces these, so they only come from files made another way; such a file stops with `its text can't be written in .festl.` rather than writing something that reads back wrong.

**The command.** `festina program.fnb --to-festl` verifies the file as it would before running it, then writes `program.festl` beside it.

**Verified.** The case and its expected output were written first. 3,147 checks and 35 cases pass under gcc 13 with AddressSanitizer and UBSan and under clang 18. `scripts/test.sh` now turns every run case's .fnb back into .festl and compiles it again: all 21 give the same bytes. Two deliberate faults, in the rule for words that must be quoted and in the carriage return check, each made tests fail. valgrind and gcc's `-fanalyzer` (-O1 and -O2) report nothing. Every byte past the header of two compiled programs was changed two ways, 8,234 files: none crashed the reverse transpiler; of the 1,285 the loader accepted, one held text .festl can't spell and was refused, and the other 1,284 gave .festl that compiled. 267 of those compiled to different bytes; 266 gave the same .festl a second time, and the one that didn't was all-constant parts becoming one text.

**Not covered.** Names and comments from debug metadata, which FNB doesn't carry yet. Opcodes of later steps will each need their line here.

413. BUILD STEP 15: NATIVE EXECUTABLES WITH --COMPILE

Asked for: go ahead with `--compile`, with the runtime as a static library beside the executable.

**Decided by the user:** the runtime ships as `libfestrt.a` in the same folder as `festina`, and `--compile` links it in with the system's `cc`. The other choice, the library's bytes inside `festina`, would have meant one file to install and a larger executable with more build machinery.

**Specification first.** Sections 6.5 and 7 gained what `--compile` writes and where, what it says when it can't finish, and a fifth line for `festina doctor`.

**How it builds.** The program compiles to the same LLVM module the JIT runs, plus a `main` that hands the program to `festrt_run`. That module is optimized at O2 and written as one object file, which `cc` links with `libfestrt.a` and the math library. The object file is named after the output with `.festina.o` added, so it can't replace a file of the user's, and it is removed whether or not the link succeeds.

**Built for any machine of its kind.** JIT code is tuned to the processor it runs on. A compiled executable is built for the platform's baseline processor, so one built on a developer's machine runs on the Archtelos server. The object is position-independent, as current linkers expect.

**Failure messages are the same.** A program compiled from .fest or .festl names the line, and one compiled from .fnb names the instruction. The name is the source's file name without its folders, since the executable may run anywhere.

**Finding the library.** The folder `festina` is in comes from `/proc/self/exe`, or from how `festina` was started when there is no `/proc`. `festina doctor` now says whether the library is there. Like the linker, a missing one doesn't fail the check, since only `--compile` needs it.

**The linker is started directly**, not through a shell, so no file name can be read as a command.

**One way to run a program.** `festrt_run` names the program for messages, runs it and writes out what it printed; the JIT and compiled executables both use it.

**Found on the way: booleans crossing into C.** C passes a `bool` as a whole byte holding 0 or 1. The compiler passed one bit and left the rest of the byte unstated, which happened to work. Every one-bit value that crosses into libfestrt is now marked zero-extended, on its declaration and on each call.

**Build.** `scripts/test.sh` builds `build/libfestrt.a` beside `build/festina`, optimized and without the sanitizers, as users get it.

**Verified.** The tests were written first: 25 of 36 cases failed before the code existed. 3,147 checks and 36 cases pass under gcc 13 with AddressSanitizer and UBSan and under clang 18. Every one of the 21 run programs is compiled and run as an executable, and gives the same output, messages and exit code as under `festina`; one is also compiled from its .fnb. A deliberate fault in the flag that tells the executable it has line numbers made 12 runs fail. valgrind reports nothing, leaks included, on three compiled executables. On `festina --compile` itself it reports one read of an uninitialised value inside LLVM 18's code generator; LLVM's own `llc-18` gives the same report on the same module, so it is LLVM's, and the JIT path doesn't show it. The executables it wrote ran correctly in every test. gcc's `-fanalyzer` reports nothing at -O1 and -O2, after a guard where it flagged a possible null code address. The clang build caught a missing declaration for `realpath`, fixed by asking for the X/Open part of POSIX.

**Not covered.** A link that fails has its message but no test. The valgrind report inside LLVM is not chased further. Windows and macOS need their own ways to find the executable's folder and start the linker. The executable links the C library dynamically. There is no way yet to choose the optimization level or to build for another platform.

414. BUILD STEP 16: BENCHMARKS AGAINST C

Asked for: go ahead with the benchmarks.

**What was built.** `benchmarks/` holds six programs, each written in Festina and in C as a C programmer would write it. `scripts/bench.sh` builds `festina` and its runtime optimized and without sanitizers, compiles each pair, stops unless they print the same output, and prints the best of three runs for the C program, the compiled Festina program, and the Festina program run from source. `benchmarks/README.md` holds the method and the results.

**Results on this machine** (2-core Xeon at 2.3 GHz, gcc 13.3, LLVM 18.1), compiled Festina over C: `collatz` 1.5x, `pi` 1.0x, `text` 1.1x, `lines` 1.0x, `files` 7.1x. Running from source adds 15 to 70 ms.

**Found: growing text was quadratic, and is fixed.** `set $text to` a block quote that starts with `$text` built the whole text again each time, so 20,000 appends already took 12 times as long as C, and two million would not have finished. The compiler now sees that the text starts with the slot's own text and never reads it again, and appends the rest in place. The same benchmark is now at 1.1x. A text that reads itself twice, or doesn't start with itself, takes the old path. A case with each form was written first and passes before and after the change, so what the program prints didn't move.

**Found: the integer gap is the overflow checks.** To test that explanation and not assume it, the C program was given the same checks with the compiler's overflow builtins: it took 821 ms with gcc and about 695 ms with clang, either side of Festina's 769 ms, against 518 ms unchecked. The checks stay: a wrong sum is worse than a slower one.

**Found: small file writes are seven times slower than C's.** This is decision 411's choice to write files straight through, measured. It is left as it is here and put to the user, because a buffer changes what is on disk if the machine loses power mid-program.

**Not a test.** Timings aren't checked in CI, where they would vary too much to mean anything. `scripts/test.sh` checks only that each benchmark still compiles and has its C twin.

**Limits.** Six small programs on one two-core machine show where time goes; they aren't a claim about programs in general. Nothing measures memory use, a long-running server, or text comparison.

415. FUSE FILES JOIN SEVERAL SOURCE FILES INTO ONE PROGRAM

The owner asked for a .fuse file in the specification: a file with its own plain language that connects several files while transpiling, with `include <path>`, `share memory from <path> with <path>` or `with all`, and `share tasks from <path> with all`. Each file has its own memory slots, even for variables of the same name, unless memory is shared. The transpiler appends the files into one, turning names into memory numbers that count up, except that a shared name gets the number the other file gave it.

**Written as asked** in specification.md 3.26, with the commands in section 7 and the fusing step in 5.1.

**Filled in, each the plainest reading, for the owner to confirm:**

- **`of` and `from` both work.** The owner's examples used each once.
- **A relative path starts from the .fuse file's folder**, not from where `festina` was started, so a program can be moved whole. Paths in running programs (3.8) stay relative to where they run.
- **Files run in the order they are included.**
- **Sharing joins names both files use,** and follows through a chain of shares. A name only one file uses stays its own.
- **`memory N` written out is the same slot in every file,** since a number is not a name.
- **Tasks are private to their file unless shared,** which is what "share tasks" implies. A shared task keeps using its own file's variables.
- **`share tasks … with <path>`** exists beside `with all`, to match `share memory`.
- **Only .fest files can be included**, and a file can be included once.
- **The result is one .festl and one FNB program** with no trace of the files, though errors name the file and line.

Not built. Its messages (5.7) are written when it is.

416. ROUTES: ON ROUTE AND USE ROUTE

The owner asked for a route keyword. `use route`, inside `on request`, matches the request to a route and runs that route's block, or responds 404 when there is none. A route block sits outside `on request`: `on route '/api/users/:uid' start` … `end`. Once `use route` is used, responding is the route's job, and a response after it in `on request` is an error.

**Written as asked** in specification.md 3.16.

**Filled in, for the owner to confirm:**

- **A path parameter is read as `the uid parameter`.** The owner's example read `print uid parameter`; `the` was added because every other request property is read with it.
- **A path parameter comes before a query parameter of the same name.**
- **A response after `use route` is a compile error**, found while transpiling like every other response mistake, not a failure while running. Setting the http code or a header after it is one too.
- **A code or header set before `use route` is kept** for the route's response, which is how one place can set headers for every route.
- **Statements after `use route` run when the route is done.**
- **Each route must respond exactly once on every path.**
- **Matching.** Exact pieces beat parameters, left to right; a slash at the end makes no difference; the query is never compared; case matters. Two routes of the same shape are a compile error.
- **Only the path is matched.** A route that cares about GET or POST checks `the method` itself.
- **A 404 from `use route` has no body.**
- **Routes compile to native code:** one function per route and a matcher written out from the program's routes, with no table looked up while running.

Not built; it follows ports in the build order.

417. FILE HANDLES GATHER THEIR WRITES IN A BUFFER

Asked: should file handles get a write buffer, after the benchmarks showed a million small writes taking seven times as long as C's? The owner: yes, add a buffer. This replaces the part of decision 411 that wrote files straight through.

**Decided.** Each handle gathers what is written through it and hands it to the operating system in pieces of up to 64 KB. A write of 64 KB or more goes straight out, after whatever came before it.

**A program never sees the buffer.** Before any file is read, by handle or by path, and before any write by path, every handle's gathered writes go out. So a file always reads as the program's statements left it, and the order of writes on disk is their order in the program. `libfestrt` keeps a list of open files for this.

**When else it is written out:** when the handle is freed, cleared or given a new path, when the program ends, and when it stops on a run-time failure. `clear` zeroes the buffer as well as the path.

**What changes for the user,** both written into 3.8: a program killed from outside, or a machine that loses power, can lose the last piece written through a handle; and a write the operating system refuses, such as one to a full disk, is reported where the piece is written out, which can be a later statement or the end of the program.

**`write` and `append` to a path stay unbuffered**: the file is complete when the statement ends.

**Verified.** Two cases were written first and pass on the unbuffered runtime, so they pin down what must not change: one writes through handles and reads the files back every way, and one stops on a failure and must still leave its writes in the file. Both pass after the change, from .fest, from .fnb and compiled. 3,164 checks and 46 cases pass under gcc 13 with AddressSanitizer and UBSan and under clang 18; the new checks fill the buffer several times, cross its edge with a large write, and open and close handles in mixed order. Two deliberate faults, no writing out on a failure and none before a read, each made tests fail. valgrind, with descriptor tracking, and gcc's `-fanalyzer` report nothing. The `files` benchmark went from 7.1x to 1.4x of C.

**Not covered.** Nothing tests a write the operating system refuses. A program stopped by a signal such as Ctrl+C doesn't write its buffers out yet; that belongs with stopping a server cleanly (3.16).

418. BUILD STEP 17: ENVIRONMENT VARIABLES, AND INPUT REMAINS

Asked for: go ahead with environment variables.

**What was built.** `get <name> from env` wherever text can be read today: after `set … to` into a text slot, after `set … from` into any slot text converts to, after `print`, and on either side of a comparison. `env has <name>` as a condition. And `input remains`, the other condition that compares nothing, since the same machinery carries both and a loop over input is not much use without it.

**Specification first.** Three things were added before any code: how a value that comes from the environment is stored, the two value-less conditions' opcodes, and the messages.

**Reading a variable is a place a value comes from, not an instruction.** The specification named an ENV\_GET opcode. As an instruction it would have needed somewhere to put its result, and a `while` must read the variable again each time round, which an instruction before the loop can't do. So bits 4 to 7 of an instruction's flags, and bits 20 to 27 of a condition's comparison, now say where a text value comes from: 0 is a slot or constant, as before, and 1 is an environment variable whose name stands where the slot would. The request properties, random values and the other sources of 3.16 to 3.25 will take the next numbers. ENV\_GET is gone from the tables.

**`env has` and `input remains` are condition opcodes**, 0x0B01 and 0x0A06, in the place a comparison would stand. ENV\_HAS has the name as its left operand.

**Names.** A name is one word, kept as written and found without regard to case. When the environment holds two that differ only in case, reading either stops the program and names both, always in the same order; `env has` is true there, since it reads neither.

**A variable is text.** `set $port to get port from env` into an integer slot is the type error it would be for any text, and `from` converts it. Arithmetic refuses it as it refuses text.

**The runtime** searches the process's own environment, so nothing is copied or cached, and a variable's value is read where the statement runs. `input remains` looks one character ahead and puts it back.

**Code generation.** A variable's text is read into a temporary that is released as soon as the instruction, or the comparison, has used it, on both ways out of a condition.

**Reverse transpilation** writes all three forms back. A name that isn't one plain word, which no source produces, is refused like other text .festl can't spell.

**Verified.** Cases first: 13 of 53 failed before the code existed. 3,314 checks and 53 cases pass under gcc 13 with AddressSanitizer and UBSan and under clang 18; every run case runs from .fest, from .fnb and compiled, and reverses to the same bytes. Two deliberate faults were caught: matching names with regard to case, by four runs, and not releasing a comparison's temporary, by the sanitizer's leak check. valgrind reports nothing on the compiled programs. gcc's `-fanalyzer` is clean at -O1 and -O2 after the reverse transpiler's buffer stopped using `realloc`, whose failure the analyzer misreads.

**Not covered.** `print from input`, the one input form still unbuilt. An environment variable inside a block quote, which the specification doesn't offer. Windows, where the environment is reached differently.

419. BUILD STEP 18: NON-BLOCKING BLOCKS, WAIT FOR, LOCK AND UNLOCK

Asked for: go ahead with non-blocking blocks; and, asked how a block should run in this first version, "Coroutines now, as the spec says".

**What was built.** `without blocking start` … `end`, and the one-statement form; `wait for <label>`; `lock` and `unlock`, of one slot or several joined by `and`. Each block is a coroutine, and so is the main program of any program that has one. libfestrt keeps a queue of the contexts that are ready and resumes them one at a time, and a pool of threads does the file work of blocks. The rules of specification.md 3.15 are checked while transpiling and again by the loader.

**Specification first.** These were written before any code: how blocks take turns, which slots a block may assign and free, who may wait for what, when two contexts can meet, the opcode numbers and operands, how .festl names a block, and every message.

**How blocks take turns.** A block runs at once, on the starter's own thread, until it has to wait; then the starter carries on. From there each context runs until its own next wait. So no two contexts ever run at the same moment, and between two waits nothing is mixed in. A block waits for a file read or written by its path, for a lock another context holds, and for a block it waits for. Nothing else waits yet: file handles, input and the network are not built for it.

**Locks are still required, though only one context runs at a time.** The owner's rule stands as written: a slot two contexts can use at the same time, where either changes it, is used only inside a lock. A context can be paused in the middle of several statements that belong together, and the lock is what keeps another context out until it is done. A lock held across a wait is kept.

**When two contexts can meet** is worked out from the program's text. A block may be running from its `end` until its starter waits for it; a wait inside an `if` counts only there unless both parts wait; a block left running where a loop turns may be running through the whole loop, and more than once. The transpiler follows this the way it follows which slots are assigned, with the same code (`flow.c`), and keeps for each block the stretches of its starter's instructions through which it may be running. A use needs a lock when it can meet a use that changes the slot, or changes it and can meet any use.

**One implementation of the rules.** `contexts.c` reads instructions, so phase 2 and the loader share it, and a .fnb file made by hand is held to the same rules as source. Phase 1 has no instructions, so after it has written .festl for a program with any of these statements it runs phase 2 over that text as a check, with the program's names, and the errors read `$total …` and name the .fest line. Those errors therefore come after phase 1's own, once those are fixed.

**Points the specification left open, and the reading taken.** Each is written into specification.md; any can be changed.

- A slot assigned inside a block is that run's own, and must be freed or cleared before the block ends. A block can read and set a slot from outside, but not free, clear or assign it.
- A slot can't be freed or cleared while a block that uses it may be running.
- Only the context that started a block can wait for it, after the line that starts it, and not while holding a lock. `wait for` a block started in a loop waits for every run so far.
- A context waits for the blocks it started before it ends, the main program included, as 3.15 already said of the main program.
- Labels of non-blocking blocks are unique in the whole program, since `wait for` finds a block by its label alone.
- .festl keeps the label of a non-blocking block, on `start`, `end` and `wait for`. FNB keeps none: WAIT holds the index of the block's NONBLOCKING instruction. Reverse transpiling makes labels up, `block_1` for the first non-blocking block and so on, and only for blocks something waits for.
- `lock` takes all its slots or none, and those waiting get theirs in the order they asked. `unlock` may give back some of the slots and leave the rest for later.
- A lock taken inside an `if` part, a loop or a block is given back before that part ends, and one taken outside isn't given back inside. That is the checkable form of "an unlock on every path".
- A one-statement `without blocking` can't follow `then`, `do` or `else` on the same line; it goes in a block there. This was already the first-word rule.
- Inside a block, a file read or written by its path doesn't hold up other contexts. In the main program it does, as before, since nothing in 3.15 says the main program's own statements become non-blocking.

**FNB.** Concurrency is family 0x0C: NONBLOCKING 1, closed by END, with no operands; WAIT 2, one operand; LOCK 3 and UNLOCK 4, one or more slots. The earlier text spoke of a flag bit choosing the non-blocking form of each I/O opcode. None is needed: whether an instruction is inside a block says it, so the same bytes mean the same thing and reverse transpiling stays exact.

**How it is compiled.** Each block is a function of its own, marked for LLVM's coroutine passes, which the O2 pipeline already runs. Its slots live in its frame, which libfestrt allocates. A block reaches a slot of a context around it through a pointer; which ones it needs is found while its body is compiled, and its starter hands them over in an array when it starts the block. A program with no concurrency opcode compiles exactly as it did: the benchmarks are unchanged (collatz 494 against 668 ms, pi 317 against 316).

**The runtime.** A context is a record of its coroutine, its starter, and how many runs of each block it has started that haven't ended. A lock is an entry in a list of held slots, each known by its address. The file pool starts a thread when there is more work out than threads, up to the processor's cores and at most 64, and is stopped when the program ends. It writes a copy of the text, so a slot is never touched by a second thread. If no thread can be started, the work is done on the spot. When nothing is ready and no file work is out, the program stops with `the program is waiting for something that can never happen.`

**No new dependency.** The pool uses POSIX threads, which are part of the system's C library, as the file calls are. Native executables are now linked with `-pthread`.

**Found while building.**

- A loop's test wasn't counted as part of the loop, so a test that read a slot a block in the loop changes passed without a lock. Found by a test written for it; fixed.
- A block inside a block that is waited for in each turn of a loop was taken to run many times at once, which asked for locks that weren't needed. Found by planting a fault and seeing no test fail; a test was added and it is right now.
- `unlock` looked at every waiting context each time. 65,561 runs of one block waiting for one lock took more than 30 seconds; now it stops once nothing more can be handed out, and the same program takes 2.3 seconds.
- `print the program goes on` is refused as a value that can't be transpiled yet, because `the` starts a kind of value. The message didn't say so; see #420. (This entry first blamed `file` and `first` as well. That was a misreading of which line the error was on: only `the` did it.)

**Checked.** 3,468 unit checks and 64 cases pass with gcc 13 under the address and undefined-behaviour sanitizers, and with clang 18. Eleven new cases; the six that run do so from .fest, from .fnb, as a native executable, and through .festl and back to the same bytes. gcc's analyzer with `-Wall -Wextra -Wconversion -Wshadow -Werror` is clean at -O1 and -O2. Under valgrind the compiled `background`, `background_many` and `background_locks` programs leave no leak and no error, and helgrind and drd report nothing; each also gave the same output 40 times in a row. Fifteen planted faults, in the rules, the loader, the code generator and the runtime, were each caught by a test, after the one test mentioned above was added. 9,376 copies of two compiled programs with one byte changed were run and written back as .festl: none crashed in festina. 34 used memory without end: 6, run with no limit, were stopped by the operating system, and 28, run under a 3 GB limit, stopped with `out of memory.` 11 ran past 30 seconds. The six of these that were read back as .festl were all loops whose bound or step the change had altered.

**Not covered.** `the program is waiting for something that can never happen.` can't be reached by a program that passes the checks, so only the planted faults showed it. The pool's fall-back when no thread can be started has no test. A loop that starts blocks without waiting for them had nothing to hold it back, and `festina doctor` didn't try a non-blocking block; #420 changes both. Windows has no POSIX threads. `attempt` and `on error` are not built, so a failure in a block always stops the program.

420. A LIMIT ON RUNS, A CLEARER MESSAGE, AND ONE MORE DOCTOR CHECK

Asked for: "Add your suggestions", the three made after #419.

**At most 1,024 contexts go at once.** A `without blocking` that would start one more waits until a run ends. A loop that starts blocks without end, which used memory until the system stopped it, now holds at 69 MB. The limit gives way when everything going is itself waiting, as when the starter holds a lock they all want: otherwise the limit would stop a program that is correct. 1,024 is a judgment: far more than the file pool can work on at once, and small enough that the memory is of no account. It is one number in `festrt.h`.

**This adds a place where a context can wait**, the `without blocking` line itself. The rules of 3.15 don't depend on where waits fall, so nothing else changes.

**A value that starts with a word of the language.** `print the program goes on` now gives `"the" starts a kind of value that can't be transpiled yet. If it is meant as text, put the text in single quotes.` It names the word, and says what to do. The same message serves a value that really is one of the unbuilt kinds, such as `get random uuid`.

**`festina doctor` runs a non-blocking block** that has to wait for a lock, so it is paused and resumed: `ok    a non-blocking block paused and went on`. An LLVM without the coroutine passes shows here and not in the middle of someone's program.

**Checked.** 3,468 checks and 66 cases, with gcc under the sanitizers and with clang; the analyzer is clean on the files changed. A new case starts 3,000 runs that each read a file, then 1,500 that all wait for a lock the program holds; valgrind and helgrind report nothing on it. Three planted faults: two were caught. The third, taking out the release of a waiting starter when a run ends, was not: starters are then let go only when nothing else can go on, which is slower and gives the same output. No test measures that.

421. KITS

Asked for: the HTTP functions as a static module of their own, and the same for PostgreSQL and SQLite, so a smaller runtime can be embedded with only what a program uses; such modules are called kits; for now http, tls, postgres and sqlite; the .fuse file decides them with `use kit http`; and an `auto kit` that has the transpiler infer them.

**What was written.** Specification 3.27, and the two new statements in 3.26. None of the four kits' contents is built yet, so this is specification only; the kits become libraries as ports, databases and TLS are built, and the build order is unchanged.

**The core.** `libfestrt` keeps what every program needs: text, numbers, files, input, the environment, things and groups with JSON, random values, and non-blocking blocks.

**Points left open, and the reading taken.** Each can be changed.

- A program without a .fuse file gets `auto kit`. A single .fest file has nowhere to name kits, and would otherwise be unable to open a port.
- A .fuse file that names no kit and has no `auto kit` uses none, and a statement that needs one is an error that says which line to add.
- `auto kit` and `use kit` together give the kits named and the kits worked out.
- Where the text can't settle whether encryption is needed, `auto kit` takes the tls kit: with a `request` whose address isn't written out as `http://`, and with any `connect to postgres`.
- With kits named by hand, a program can leave tls out and still send requests; if it then needs encryption while running, it stops and says the kit is missing.
- Kits change nothing in the language, .festl or FNB. `festina` holds every kit, so a .fnb file compiled later on its own gets `auto kit`.
- The libraries sit beside `festina` as `libfestkit_<name>.a`.

**Other candidates.** JSON could be a kit, since a program with no things or groups never needs it; it is left in the core because converting things to text is part of `print`. Patterns need no kit: they compile to code. A window kit and a sound kit, which the owner named, would follow the same pattern.

422. JSON IS A KIT

Asked for: "Let's have json be its own kit."

Specification 3.27 now lists five kits: http, tls, postgres, sqlite and json. The json kit holds reading and writing JSON, and a program needs it when it turns a thing or a group into text or back: `set … from` between text and a thing or group, and `print`, `write`, `append`, `respond with` and `request … with` given one. Things and groups themselves stay in `libfestrt`. This replaces the note in #421 that left JSON in the core. Nothing of it is built: things and groups come with databases.

423. BUILD STEP 19: PORTS AND REQUESTS, AND THE HTTP KIT

Asked for: "You can continue on", to the next step of the build order.

**What was built.** `open port`; `on request start` … `end`; the request's properties with `the`: method, path, query, protocol, body, address, port, `the <name> parameter` and `the <name> header`; `respond with` a value, `respond with status`, `respond with file`; `set the http code` and `set the <name> header`. A program serves HTTP/1.1 and 1.0 with connections kept open, until it is asked to stop. Not built in this step: routes, HTTPS, and things or groups as responses, which are the next steps and the tls and json kits.

**The http kit is a library of its own**, `libfestkit_http.a`, as #421 asked: `src/runtime/festkit_http.c`. `--compile` links it only into a program that has a request opcode, which is `auto kit` for a single file. `libfestrt` doesn't name the kit anywhere. It offers kits five things instead: a function to call when no context is ready, a value to attach to a context, a way to keep the main program from ending, a file read that reports failure instead of stopping, and the usual way to stop with a message. A program with no port links none of the kit: the compiled `hello` holds no function of it.

**A request's property is a place a value comes from**, as an environment variable is (#418): bits 4 to 7 of the flags, numbers 2 to 10. So every statement that reads text reads `the path` with no new opcode, in conditions too.

**RESPOND opcodes mirror PRINT opcodes**, 0x0910 above them, since `respond with` reads its value the way `print` does. Both phases, the loader and the reverse transpiler handle the two with the same code.

**`on request` is a block that runs once per request**, from its `end` until the program stops, and many at once. So everything #419 built applies to it unchanged: it can't free the program's slots, and a slot it changes needs a lock. The rules about responding are checked beside the rules about contexts, in `contexts.c`, by following whether a response has been sent through each `if` the same way a slot's state is followed.

**No handler waits for the network.** The kit reads a request whole before it starts the handler, and takes the response whole when the handler responds, sending it as the client makes room. A slow client costs a connection, not a context.

**Points the specification left open, and the reading taken.** All are in specification.md 3.16.

- Requests are answered from the line of `on request` on. Otherwise a request could run the block before the slots above it were assigned.
- `the path` and `the query` are as the client sent them; only `the <name> parameter` is decoded. Decoding the path would make `%2F` look like a `/`.
- Limits: 64 KB and 100 headers for the head, 16 MB for the body, a minute of silence. Refused with 431, 413, 400, 505, or 501 for a body sent in chunks, without reaching the program.
- A response is `text/plain; charset=utf-8` unless the program sets the content type; a file's is chosen from its ending. `content-length`, `connection` and `transfer-encoding` are the server's and can't be set.
- A line break in a header's value becomes a space. Otherwise a value taken from a request could add headers of its own to the response.
- `respond` and the two `set the …` forms go in the request's own block: not in a non-blocking block inside it, and not in a loop.
- A program that opens a port must have an `on request` block.
- `open port`, `set the http code` and `respond with status` take a number, an integer slot, or text from the environment or the request. An http code that is out of range stops the program in `set the http code`, and is sent as 500 by `respond with status`, which never fails.
- Stopping: Ctrl+C or a stop signal ends the serving; requests that have arrived whole are answered; the program exits with 0. A second Ctrl+C stops at once.
- `open port … with certificate` waits for the tls kit and says so.

**Found while building.**

- A client that finishes sending and then waits for its answer was dropped unanswered, because the end of its sending was read as its leaving. Found by the first run of the test client; fixed.
- A refused request was used after its connection had been closed and freed. Found by the address sanitizer on the first full run; fixed.
- The lock rule caught two of my own test programs and my first example server, each of which changed a shared counter outside a lock.

**The tests need no outside tool.** `tests/tools/http_client.c` sends bytes exactly as a test writes them and prints what comes back, so the suite still depends on nothing but a C compiler and LLVM.

**Checked.** 7,918 unit checks and 78 cases pass with gcc 13 under the sanitizers and with clang 18; gcc's analyzer is clean at -O1 and -O2 on every file changed. The served case sends 30 kinds of request, two of them on 200 and 300 connections at once, and is run from .fest, from .fnb and as a native executable; the native one gives the same answers under valgrind and under helgrind, which report nothing. 3,000 damaged requests sent to the server under the sanitizers: no error, and it answered a good request afterwards. 6,360 copies of the served program's .fnb with one bit changed went through the loader and the reverse transpiler: no crash, and every one the loader accepted compiled back. Ten planted faults: nine were caught, two of them only after tests were added for them (a line break in a header's value, and `on request` counting as many runs).

**Not covered.** The tenth planted fault: a second response is ignored by the kit, but the transpiler rules a second response out, so no program can show it. The one-minute limit on a silent connection has no test, nor has a body near 16 MB, nor IPv6, nor running out of descriptors. Stopping while requests are in progress was tried by hand: the server exited with 0 and answered the requests it had read, and those it hadn't read yet got nothing. The kit uses epoll, so it builds on Linux only; macOS needs kqueue.

424. BUILD STEP 20: ROUTES

Asked for: "Go ahead", to the next step of the build order.

**What was built.** `on route '<path>' start` … `end`, and `use route` inside `on request`, as specification 3.16 already described them: pieces and `:name` parameters, an exact piece before a parameter, no difference for a slash at the end, 404 when nothing matches, the route responding in place of the request, and every mistake the specification lists caught while transpiling.

**The matcher is written out as code.** For each `use route` the compiler builds the choice among the program's routes as branches: at each piece, the exact pieces some route has there are compared in turn, then the parameter. Nothing is looked up in a table while running, as 6.6 asks.

**A route's parameter needs nothing at run time.** Which piece of the path `:uid` stands at is known when the route is compiled, so `the uid parameter` inside that route compiles to reading that piece. A name the route's path doesn't have is read from the query, as elsewhere.

**A route is a context of its own.** The request starts it as it would a non-blocking block and waits for it. That is what lets a route wait for a file or a lock, and it meant nothing new was needed in `libfestrt`. The rules of #419 apply to routes as they stand.

**Points the specification left open, and the reading taken.** All are in 3.16.

- Requests are answered from the last of the `on request` and `on route` blocks on. A route may stand below `on request`, and it must be in place, with the slots above it assigned, before a request can reach it.
- When what follows an exact piece matches no route, the parameter at that place is tried after all: with `/x/a/b` and `/x/:p/c`, `/x/a/c` goes to the second. Stopping at the first exact piece would answer 404 for a path a route plainly matches.
- A piece of the path is compared and handed over with its percent-encoding undone. So `%2F` inside a piece stays inside that piece.
- A route's path can't have an empty piece, `?`, `#` or a tab. `'/'` is the route for `/`.
- `use route` goes in `on request` itself: not in a non-blocking block or a loop inside it, and not in a route.
- A parameter's name is matched as written, capitals included.

**FNB.** ON\_ROUTE is 0x0D03, with the path as its operand, and USE\_ROUTE 0x0D04, with none.

**Checked.** 7,960 unit checks and 85 cases pass with gcc 13 under the sanitizers and with clang 18; the analyzer is clean on the files changed. A served case with twelve routes sends 28 kinds of request, from .fest, from .fnb and as a native executable; the native one gives the same answers under valgrind and helgrind, which report nothing. 2,984 copies of its .fnb with one bit changed went through the loader and the reverse transpiler with no crash, and the 214 the loader accepted all compiled to native code. Eight planted faults: seven were caught, one of them only after a request was added whose route has to wait.

**Not covered.** The eighth planted fault: telling the kit the request block is ready before the last route has ended. It only matters when the main program pauses between the two and a request arrives just then, which no test here can time.

**Noticed again.** I wrote `print the route is done` in a test and it was refused, the third time in three steps that plain text starting with `the` has caught me. The message is clear now (#420), but people will write this often. One way out, for the owner to decide: treat text after `print` or `respond with` that starts with `the` as text unless the words after it name a request property.

425. TEXT THAT STARTS WITH "THE" IS TEXT

Asked for: "Go ahead", to the suggestion at the end of #424.

`the` begins a request's property only in the exact forms of 3.16: `the path`, `the method` and the rest, `the <name> parameter` and `the <name> header`. Any other words after `the` are plain text, so `print the server is ready` prints that. Before, every value that started with `the` was refused as a kind of value not built yet. The forms `the` gets in later steps, such as a failure's details inside `on error`, join the list when they are built. Text that is exactly a property's words, as in `print the path` outside `on request`, is still an error, and single quotes still make it text.

426. GROUPS OF PLAIN VALUES, FOR EACH AND STOP LOOP

Asked for: "Go ahead", to the next build step named at the end of #424: databases, with things, groups and `for each` loops.

That step is too large to build and check in one piece, so it is split, and this is its first part. The parts after it are things (with `index … of`, `extract`, properties and groups of things), reading and writing JSON, SQLite, and PostgreSQL.

**Built.**

- `assign $names as a group of text`, and the same for integers, decimals and booleans. `add <value> to <group>`, `remove index <number> of <group>`, `set <integer slot> to count of <group>`, `print <group>`, `free` and `clear`.
- `for each <type> in <group> do`, on one line or with `start` … `end`, with `this` for the item and `this index` for its place, counting from 1.
- `stop loop` and `stop loop <label>`, in `while` loops and `for each` loops.
- The json kit, `libfestkit_json.a`, which so far writes a group of plain values as a JSON array. `--compile` links it only into a program that prints a group.

**How a loop's item is kept.** FNB gets no opcode for `this`. Each `for each` has two slots of its own, one for the item and one for its index, numbered after every other slot in the file; FOR\_EACH names them, and assigns them for as long as its body runs. So `this` is read, compared, converted and locked by the code that already does those things for slots, and the loader checks it with the rules it already has. .festl writes the two slots out: `for each text in memory 1 as memory 4 at memory 5 do`. LOOP\_INDEX, which 5.6 had reserved, is not needed and is gone from the list.

**How a stop names its loop.** STOP\_LOOP carries the index of the instruction that opened its loop, as WAIT does for its block, so labels still never reach FNB. .festl writes `stop loop` for the innermost loop and `stop loop 2` for the next one out.

**Readings I took, for the owner to confirm.**

- Where a loop stops, every slot must be as it was when the loop began, and a lock taken inside the loop must be given back first. This is the rule 3.12 already has for the end of a loop's body, applied to the other way out of it.
- A non-blocking block, an `on request` block or an `on route` block can't stop a loop around it: it runs on its own, and the loop may be long over.
- A block started inside a loop counts as possibly running after a `stop loop`, since the stop may come before the loop's own `wait for`.
- Adding to a group, removing from it, freeing it and clearing it are all "changing" it, and none is allowed inside a loop over it, in a non-blocking block inside the loop either.
- `this` is the loop's own copy of the item. `set this to …` changes the copy, not the group.
- Any literal added to a group of text is text: `add 42 to $names` adds `42`, and `add true to $names` adds `true`. A whole number can go into a group of decimals. Nothing else converts.
- `remove index` of a place the group doesn't have fails while running, with `the group has no item 3: it holds 2.`
- In a JSON array, a decimal that is not a finite number is written as `null`, because JSON can't write one.
- Messages name a loop's own slots `"this"` and `"this index"`.

**Left for the next parts,** each refused with a message until then: a group with no declared type (`assign $g as a group`), groups of things or of groups, `count of` anywhere but after `set … to`, `index … of`, `extract`, `position of`, `this <property>`, and `respond with` a group.

**A limit worth knowing.** The loop sets `this` each time round. A non-blocking block that reads `this` therefore shares it with the loop, and the rules of 3.15 ask for a lock that the loop's own step can't take, so such a program is refused. A block has to loop over the group itself, or be given what it needs another way. This is the rule doing its job, since the block could otherwise read an item that has already moved on, but it will surprise people, and it is in todo.md.

**FNB.** FOR\_EACH is 0x0703 and STOP\_LOOP 0x0706. The new family, things and groups, is 0x0E: GROUP\_ADD\_TEXT 0x0E01 to GROUP\_ADD\_BOOLEAN 0x0E04, GROUP\_REMOVE 0x0E11 and GROUP\_COUNT 0x0E12. MEMORY\_ASSIGN\_GROUP and FOR\_EACH carry the item's type code in flag bits 8 to 11.

**A safeguard.** When a FOR\_EACH asks the runtime for the next item it says which type it was compiled for, and a group that holds another type by then gives it nothing. Without that, a block paused inside a loop could wake to find the group assigned again with another type and read its items as the wrong shape.

**Checked.** 8,511 unit checks and 95 cases pass with gcc 13 under the sanitizers and with clang 18; the analyzer is clean on every file changed. The run cases go from .fest, from .fnb and as native executables, and each .fnb reverses to .festl that compiles back to the same bytes. The three new native programs give the same output under valgrind, with no error and no leak, and the one with blocks gives nothing under helgrind. 22 faults were planted in the new code one at a time: 21 were caught as the tests stood, and the last, taking place 0 for a valid place in `remove index`, after a case was added for it. 10,440 copies of the three programs' .fnb files with one bit changed went through the loader, a run and the reverse transpiler: no crash, no sanitizer report, and every copy the loader accepted reversed and compiled again. 51 of them ran past eight seconds and 15 ran out of memory and said so; in each the changed bit was in a loop's condition or bound.

**Not covered.** A loop's text item is released where a `stop loop` leaves the loop and where the loop ends. Only a hand-written .festl that assigns the same slot again afterwards could tell if it weren't, and every run case is a .fest file. A group too large for memory is reported by the program, which the damaged files showed, but no test asks for it.

**A mistake of mine along the way.** My first run case was named `loops.fest`, and a case of that name already existed; I had overwritten it before I noticed, and restored it from git. Nothing was lost. The harness for damaged files also held a whole program's output in memory, so a damaged file that printed without end used the machine's memory up; that was the harness, not Festina, and it now throws the output away.

427. THINGS AND THEIR PROPERTIES

Asked for: "Continue on", after #426 named things as the next part of the databases step.

Things are built on their own here. Groups of things, with `index … of`, `extract`, `position of`, `for each thing` and the rule about who owns a thing, are the part after this one; then reading JSON, SQLite and PostgreSQL.

**Built.**

- `assign $user as a thing`, `set name of $user to Bob` and `from $slot`, and `name of $user` as a value in `print`, `set`, conditions and `add … to` a group of text.
- The conditions `$user has name` and `$user is empty`; `is empty` works on a group too.
- `print $user`, which writes a JSON object through the json kit, and `free` and `clear`.

**A property is a place a value comes from.** FNB already had value sources: an environment variable and the parts of a request. A property is source 11. So reading one needed no new opcode, and every instruction that takes a sourced value takes a property. The one difference is that the other sources are text and a property is read as the type the instruction works on. Its operand holds the thing's slot and where the name is in the constants. A text constant's operand has no room left for a slot, so a property's name is stored with one byte of length in front of it.

**Readings I took, for the owner to confirm.**

- A property takes the type of the literal it is given: `42` an integer, `2.5` a decimal, `true` a boolean, anything else text; quotes make text of any of them.
- Read into a slot, a property of the slot's type is taken as it is, an integer and a decimal convert as numbers do, and everything else converts as its text would. So a boolean never becomes a number, and the text `42` becomes the integer 42.
- In a condition, a property is read as the type of the other side, and two properties compare as text. Against a number the runtime compares by the property's own type, so 1.85 is less than 2; reading it as an integer first, which is what the other side's type alone would say, made it 1.
- A missing property is empty text everywhere. Compared with a number or read into a number slot it therefore fails while running, with `can't convert '' to a decimal.` The specification's "a missing property reads as empty" allows nothing gentler without a rule of its own, and `has` is there to ask first.
- A property's name is letters, digits, `_` and `-`, starting with a letter or `_`, and not one of eleven words that conditions and reads are built from, such as `and`. Without that, a .fnb file could carry a name that reverses into a different .festl program. Names from JSON and from database columns can break this rule, so the parts that read those will need a way to write such a name; that is noted in todo.md.
- A thing keeps a property's name as it was first written and matches it ignoring ASCII case.
- `count of $user` is the property named `count` when `$user` is a thing.
- Comparing a property with text that spells no number reports `can't convert 'word' to a decimal.` even when the other side is an integer.

**Left for the next parts,** each refused with a message: a thing or a group as a property, `city of address of $user`, a property set from a property, a property in arithmetic or added to a group of numbers, and `respond with` a thing.

**Opcode names.** The specification already named the two conditions HAS\_PROPERTY and IS\_EMPTY, and those are the names used. GET\_PROPERTY is gone from it, since a read is a source and not an opcode.

**Things are counted.** A slot holds a pointer to its thing, and the thing counts its holders. Nothing shares one yet. Groups of things will, and with a count a thing that a group and a slot both hold can't be freed under either, whatever a damaged file does.

**Checked.** 8,824 unit checks and 100 cases pass with gcc 13 under the sanitizers and with clang 18, and the analyzer is clean on the files changed. The run cases go from .fest, from .fnb and as native executables, and each .fnb reverses to .festl that compiles back to the same bytes. The native thing program gives the same output under valgrind, with no error and no leak, and nothing under helgrind. 22 faults were planted in the new code one at a time and the tests caught all 22. 6,756 copies of the thing program's .fnb file with one bit changed went through the loader, a run and the reverse transpiler: no crash, no sanitizer report, none ran on without end, and every copy the loader accepted reversed and compiled again.

**A mistake of mine along the way.** When `is empty` was widened to groups, the loader read a variable it had not set for the other condition, `has`. The sanitizer build did not flag it; the plain gcc build, which I run only to make the binary for the damaged-file check, refused to compile it. It was fixed before anything was committed. Had I skipped that check it would have gone in.

**Not covered.** A thing too large for memory. A name of exactly 255 bytes.

428. GROUPS OF THINGS

Asked for: "continue", after #427 named groups of things as the next part of the databases step.

**Built.**

- `assign $users as a group of things`, and `add $user to $users`, after which the slot still shows the thing that is now in the group.
- `set $first from index 1 of $users`, which makes the slot show the group's thing. Past the end it gives an empty thing.
- `extract index 1 of $users to $kept`, `remove index … of`, and `set $n to position of $user in $users`.
- `for each thing in $users do`, with `this name` for a property of the item, `set seen of this to true`, and `this has name`.
- Printing a group of things as a JSON array of objects, `count of`, `is empty`, `free` and `clear`.

**How one thing is in two places.** Things are counted (#427). A group of things holds pointers, and `add`, `index … of` and a loop's step each make a slot and the group hold the same thing; `extract` passes the group's hold to the slot. So a property set through the slot is seen in the group, and nothing a program or a damaged file does can free a thing under a slot that still holds it.

**The rule about who owns a thing.** The specification says that once a group is freed, reading a slot that referred to one of its things is a compile error. I built that as: a slot that shows a group's thing is freed with the group. Three passes follow which slots those are, the type pass, phase 1 and phase 2, from one small shared record so they agree. Phase 1 writes the frees into .festl, each on its own line before the group's, so .festl stays literal; phase 2 refuses a .festl that leaves one out, and the loader a .fnb file. The count already keeps memory safe, so the loader's check is not about safety. I first left it out for that reason, and the damaged-file run showed what that cost: one file the loader accepted reversed into .festl that phase 2 refused. Every file the loader accepts should be one the transpiler could have written, so the loader now follows the rule too.

**Readings I took, for the owner to confirm.**

- After the group is freed the slot is unassigned, so using it again takes `assign $first as a thing`, not just a `set`. The specification says "without setting it again"; with definite assignment as it stands, a freed slot has to be assigned.
- To put a second thing into a group from the same slot, the program writes `free $user` and assigns it again. Freeing the slot lets go of the thing and leaves it in the group. This follows from "a slot that is assigned can't be assigned again", and it reads a little oddly, since `free` here frees nothing.
- `index … of` past the end, or at 0, gives a new empty thing, as the specification says. `extract` there fails while running, like `remove`.
- `position of` gives 0 for a thing that is not in the group.
- The same thing can be added twice, and then has two places.
- A slot that shows a group's thing on one path and its own on another is freed with the group all the same. The passes follow this in line order, not through branches, so this is the careful side to err on.
- Freeing a group on the line of an `if` or a loop, as in `if $done then free $users`, is refused when a slot shows one of its things, because the slot's own free needs a line. The message says to use `start` and `end`.
- `clear` on a group zeroes a thing only when the group was its last holder.

**Left for later,** each refused with a message: a slot with no type taking one from `index … of`, `index … of` a group of plain values, `position of` and `count of` anywhere but after `set … to`, groups of groups, and a thing or a group as a property. The last two are what reading JSON needs, and come with it.

**A limit worth knowing.** Locks belong to slots, and now two slots can show one thing. A block that takes a thing out of a shared group must lock the group to read it, which is right. But once it holds the thing in its own slot, nothing makes it keep that lock while it changes the thing, and another context may be reading the same thing through the group. One thread runs all the code, so this can't corrupt memory; it can let one context see another's half-finished changes across a wait. It is in todo.md.

**FNB.** GROUP\_ADD\_THING is 0x0E06, GROUP\_INDEX 0x0E13, GROUP\_EXTRACT 0x0E14 and GROUP\_POSITION 0x0E15. A group and a FOR\_EACH may carry type code 6, a thing, as what they hold.

**Checked.** 9,028 unit checks and 104 cases pass with gcc 13 under the sanitizers, with plain gcc and with clang 18, and the analyzer is clean on the files changed. The run cases go from .fest, from .fnb and as native executables, and each .fnb reverses to .festl that compiles back to the same bytes. The native program gives the same output under valgrind, with no error and no leak, and nothing under helgrind. 22 faults were planted in the new code one at a time. 17 were caught as the tests stood. Two more were caught after I added a test for each: a group that `extract` changes while a block reads it, and leaving an outer loop from inside a loop over things. The last three changed nothing a valid program can reach, because a slot is already taken off the record when it is freed. 6,312 copies of the program's .fnb file with one bit changed went through the loader, a run and the reverse transpiler: no crash, no sanitizer report, none ran on without end, and every copy the loader accepted reversed and compiled again.

**Not covered.** A group of things too large for memory.

429. READING AND WRITING JSON, AND THINGS INSIDE THINGS

Asked for: "Continue on", after #428 named reading and writing JSON as the next part of the databases step.

**Built.**

- `set $user from $text` reads a JSON object into a thing, and `set $users from $text` a JSON array into a group. The text is a text slot, a property, `the body` or another value from the request or the environment, or JSON written on the line.
- `set $text from $user` and `from $users` write the JSON that `print` writes.
- `respond with $user` and `respond with $users` send JSON, as `application/json` unless the program set a content type.
- A property can hold a thing or a group: `set home of $user from $address`, `set tags of $user from $tags`, and back out with `set $address from home of $user` and `set $tags from tags of $user`.
- `city of address of $user` reads a property of a property, to any depth, and `set city of address of $user to Lyon` sets one.

**How it sits in FNB.** Reading and writing JSON are four more CONVERT opcodes, so they take their text the way every conversion from text does, sources included. A property of a property needed no new form: the name a property operand carries became a path, `address.city`, which the runtime walks.

**Readings I took, for the owner to confirm.**

- A slot filled from a property that holds a thing shows that thing, as `index … of` shows a group's: change it through the slot and the outer thing changes. A group comes out, and goes in, as a copy, because a group is not counted the way a thing is. So `add` to the slot's group afterwards does not change the thing; the program sets the property again.
- A property that holds text is read as JSON when it goes into a thing or a group slot. That is what lets `set $user from body of $reply` work, and it means the same line reads a nested thing or parses text, by what the property holds when the program runs.
- `[1, 2.5]` is a group of decimals. The specification says a group holds one type and a mixed array fails; I read a whole number and a number with a fraction as one type, numbers, since JSON itself has only the one.
- An array read into a group slot must hold what the slot's group was assigned with. `[1.5]` into a group of integers fails.
- A missing name on the way, as in `city of address of $user` with no address, reads as empty, like any missing property. A name on the way that holds text or a number fails while running, and so does setting through a missing one. I did not make `set` build the way as it goes.
- A property that holds a thing or a group can't be read as text, so `print address of $user` fails while running and asks for a slot of its own type. Printing it as JSON would be the friendlier answer; it needs the json kit to be linked for any program that prints a property, since what the property holds is only known when the program runs.
- A thing can't hold itself, directly or through what it holds. That fails while running, because only then is it known.
- A JSON key that is no property name, such as `first name` or `and`, is kept and written back, and can't be read by name.
- The same key twice keeps the later value. Two keys that differ only in case are both kept, and reading either fails, as the specification says.
- JSON nested more than 200 deep fails to read, and things and groups nested more than 1,000 deep stop the program wherever the runtime walks them, instead of running out of stack.

**Left for later:** `write` and `append` of a thing or a group to a file, `request … with` a thing, `for each` over a group that sits inside a thing without copying it out, `index … of` on such a group, and `$user has city of address`.

**What a server does with bad JSON.** A request body that isn't JSON stops the program, as the specification says a failed conversion does. For a server that is the wrong outcome, and nothing in the language can catch it until `attempt` is built. It is the first thing error handling should cover, and todo.md says so.

**Found by the checks.** A file whose bytes were changed could set a property to text with a line break, which the loader accepts and .festl can't spell; the reverser now says so instead of writing a file that doesn't compile.

430. SQLITE: CONNECT, QUERY AND CHANGED ROWS

Asked for: "Go ahead And we can put attempt on error ahead of postgres", after #429 named `connect` and `query` for SQLite as the next part.

**Built.**

- `connect to sqlite <path>` opens a database file, creating it when it is missing, and `disconnect` closes it. The path is text on the line, a text slot, or a source such as `get DATABASE from env`.
- `query <sql>` runs one statement. Each `$name` in it is a value sent beside the SQL, so the database never reads it as SQL, and `$$` is one `$`.
- `set $users from query <sql>` fills a group of things, one thing for each row. A slot with no type yet becomes that group.
- `unsafe query <sql>` pastes each value into the SQL instead, for a table's or a column's name.
- `set $n to changed rows` gives how many rows the context's last query changed.

**Where SQLite's library comes from.** The plan was to keep SQLite's source in the repository, as its single-file form. That file is made by SQLite's own build, from its source tree, and this session was not allowed to run a build script it had downloaded; sqlite.org, which publishes the file ready-made, is outside what this session can reach. So the sqlite kit is built from the system's static library instead, `libsqlite3.a`, which `scripts/test.sh` finds through the compiler and CI installs as `libsqlite3-dev`. The kit's library holds SQLite's objects along with its own, so `festina` and every compiled program still run with nothing installed; what changed is that building Festina needs one more package, as it needs LLVM. The version is then the system's (3.45.1 on Ubuntu 24.04) and its fixes arrive with the system's. Keeping the source in the repository instead pins one version on every machine, at the cost of a file of about nine megabytes and of updating it by hand. The owner chooses; moving between the two changes `scripts/test.sh` and nothing else.

**The order of the build.** The owner moved error handling ahead of PostgreSQL, since a server that stops on a bad request body or a failed query needs `attempt` before it needs a second database. todo.md has the new order.

**How it sits in FNB.** The specification had QUERY take its SQL as one text constant with placeholders, then the slots. I stored the SQL as text parts instead, the form PRINT\_TEXT\_PARTS already has: a constant part is SQL and a slot part is a value where it stands. The file then says where each value goes without marking the SQL, so a `?` that is part of the SQL is never taken for a value, reversing gives the line back exactly, and UNSAFE\_QUERY is the same instruction with the values pasted in. Rows that are kept make it QUERY\_ROWS, with the group first, where the specification had an optional last operand that the instruction's length would have had to explain.

**Readings I took, for the owner to confirm.**

- A column becomes a property under its own name. `count(*)` is no property name, so it is kept and printed but can't be read; `select count(*) as total` can.
- A null column is left out of the thing, as a JSON null is, so `$row has note` asks whether it had a value.
- SQLite has no booleans. `true` goes in as 1 and comes back as the integer 1.
- A column of bytes that are no text stops the program. There is no type for bytes yet.
- A query that only reads sets `changed rows` to 0, where SQLite's own count would keep the last change's.
- One statement to a query. A `;` or a comment after it is allowed, since people write them, and a second statement fails while running.
- A `$name` inside an SQL string is still a value, as the specification says every `$name` is, so SQLite finds no place for it and the query fails while running. The message says a value can only stand where SQL expects one.
- In an unsafe query a boolean is pasted as `true` or `false` and a number as `print` shows it.
- A second `connect` closes the first connection. `disconnect` with no connection does nothing.
- A file that is no database fails at `connect`, not at the first query: SQLite reads a file only when it must, so the kit asks it one question on connecting.
- The kit waits up to five seconds for a database another program has locked, then fails with SQLite's message.

**Left for later**, each in todo.md:

- `changed rows` only after `set … to`. The specification lets it stand anywhere a number can, as in `print changed rows`.
- `index 1 of query …` in one statement. The rows go into a group first.
- A query with no `connect` before it fails while running. The specification makes it a compile error where every path is known.
- Inside `without blocking`, a query still runs in turn on the program's own thread, so a slow query holds up the rest. The specification gives it to the file pool.
- A line with an unclosed single quote is refused before it is known to be a query, so SQL can't hold an odd number of them outside the usual `''`.

**Found by the checks.** An SQL comment after the statement was taken for a second statement; the kit now asks SQLite whether anything runnable follows. Bytes changed in a compiled file could give SQL with a quote that one line of .festl can't hold; the reverser now refuses it with a message.

431. ATTEMPTS

Asked for: "You can go ahead with attempt and on error". This entry is the first half, `attempt`; `on error` follows in its own.

**Built.**

- `attempt start … end`, with a label or none, and `attempt <statement>` on one line.
- `if attempt failed` and `if attempt load failed`, alone or with `and`, and in `while`.
- `print message of attempt`, `print line of attempt`, `set $problem to message of attempt` and `set $n to line of attempt`, each with a label or none.
- Every run-time failure but two is caught: conversions, arithmetic, files, JSON, properties, places in a group, connecting and queries, and whatever a kit reports.

**How a failure comes back.** The specification asks for no unwinding and no `setjmp`: the runtime hands the failure back and compiled code checks. Until now every failure in the runtime ended the process, so nothing after it had to make sense. Now `festrt_fail` returns when the program is inside an attempt, and each of the hundred or so places that call it returns straight after, leaving what it was given usable and letting go of what it had made. The JSON reader, which failed from deep inside itself, now passes the failure up through every function. Compiled code asks `festrt_failing` after each instruction of an attempt and jumps to the attempt's end. Outside an attempt nothing is asked and `festrt_fail` still never returns.

The tests run every failure the runtime and the kits can report twice: once in a process of its own, which must stop with the message, and once inside an attempt, which must come back with the same message and leak nothing.

**Where an attempt keeps what it caught.** In the frame of the function it sits in, which is why only its own context can read it, and why an attempt that was passed over reads as one that did not fail. FNB names an attempt by the index of its ATTEMPT instruction, as WAIT names a block, and keeps no labels; a file written back from FNB makes up `attempt_1` where it needs one.

**Readings I took, for the owner to confirm.**

- "The most recent attempt" is the last one to have ended above the line. After `attempt start` … `attempt …` … `end`, that is the outer one. An attempt can't be read from inside itself.
- A slot an attempt assigns or frees can't be used after it, since the attempt may have stopped before or after that statement. The exception is a slot that is unassigned before the attempt and again at its end: the attempt frees whatever it holds when it fails. So `assign $scratch` and `free $scratch` inside an attempt work and leak nothing, and a slot that should outlive the attempt is assigned before it. The specification's "a slot first set inside an attempt counts as possibly set" says the same of the simple case; this fills in the rest.
- `stop loop` can't leave an attempt for a loop around it. It would skip the attempt's end, where the attempt is closed.
- `message of attempt` and `line of attempt` are read by instructions of their own, after `print` and after `set … to`, and not yet as values that can stand anywhere. `respond with message of attempt` needs a slot in between.
- From a .fnb file the line is the instruction's number, as it is in a failure's own message.
- A number whose conversion or arithmetic failed may be left as 0, where text, things and groups keep what they held.
- Running out of memory and nesting more than 1,000 deep stop the program even inside an attempt.
- A label is the attempt's own: a non-blocking block and an attempt may carry the same word.

**Locks.** The runtime now records which context holds each lock, so that a failed attempt gives back the locks its own context took inside it and no others.

**Found by the checks.** `print` of a property that could not be read printed an empty line before the attempt was left; compiled code now leaves before the instruction uses what a failed read gave. "The last attempt" was first taken as the last to start, which the round trip through FNB showed to disagree with the reverser.

432. ON ERROR

Asked for: "Go ahead with \"on error\"", the second half of error handling after #431.

**Built.**

- `on error start … end`, once in a program, at the top level.
- Inside it, `the message` and `the line` of the failure the run was started for.
- After a failure no attempt catches, in a program that has the block: a request's or a route's block answers 500 with an empty body and the server carries on; a non-blocking block ends, its locks are given back, and `wait for` on it fails in the waiting context, which an attempt can catch; the main program skips its rest, what is still running carries on, and the program ends with exit code 1. Festina prints nothing itself.
- A failure inside `on error` stops the program with its message, unless an attempt in the block catches it.

**How it is built.** It rests on #431. In a program with ON\_ERROR the runtime keeps every failure, not only those inside attempts, and compiled code asks after every instruction. Outside an attempt the check jumps to the end of the function's work: one extra block per function, which answers 500 where the function is a request's, hands the failure to `libfestrt`, and then ends the way the function always ends, so what its slots hold is released by the code that already did that. `libfestrt` starts the `on error` function as it starts any block, as a child of the main program, which therefore waits for every run of it. A program without ON\_ERROR compiles exactly as before.

**Readings I took, for the owner to confirm.**

- `on error` takes failures from the line it ends on, as `on request` answers requests from the line it ends on. A failure above it stops the program, so the block belongs at the top. The other choices are to require it to come first, or to make it apply from the program's first line wherever it is written.
- The wait for a failed block fails with `the block this line waited for failed: <the block's message>`. The specification's example is `block load failed: …`, with the block's label, and FNB keeps no labels. Keeping them would be a change to NONBLOCKING worth making on its own: the reverser would then write the program's real labels too.
- `the line` is text, as every property read with `the` is; `set $n from the line` makes it a number. `line of attempt` is an integer.
- `the message` and `the line` are read in the block itself, not in a non-blocking block inside it, since they belong to that run. A request's properties have the same rule.
- Several runs of `on error` can be going at once, so a slot the block shares with the program needs a lock, by the rule `on request` already follows.
- Exit code 1 is for a failure of the main program. A failed block or request that `on error` took leaves the exit code alone.
- A failure after a request has been answered leaves that answer as it was; `on error` still runs.
- A block nobody waits for, when it fails, just ends.

**Changed on the way.** `festrt_run` now ends the process with the exit code when the main program failed, after writing out open files, as a failure that stops the program does.

433. POSTGRESQL

Asked for: "Go ahead", for step 3 of the build order, `connect to postgres` and its pool.

**Built.**

- `connect to postgres <connection string>`, with the string written out, in a text slot, or from a source such as `get DATABASE_URL from env`, and `with <number> connections` after it.
- `query`, `set … from query`, `unsafe query`, `changed rows` and `disconnect` on that connection, by the rules SQLite's follow (#430), and failures that an attempt or `on error` catches (#431, #432).
- The connection string as an address or as words, with the defaults of PostgreSQL's own client.
- Signing in with a password by SCRAM-SHA-256, by MD5, or sent as it is, whichever the server asks for.
- Rows typed by their columns: integers, decimals, booleans, and text for everything else.
- `--allow-unencrypted-postgres`, for `festina` and for compiled programs.

**How it is built.** The postgres kit, `libfestkit_postgres.a`, is Festina's own client for PostgreSQL's wire protocol, version 3, in C on the system's sockets: no library was added, and `libpq` is not used. It holds its own MD5, SHA-256, HMAC and PBKDF2, each checked in the tests against the published values of RFC 1321, FIPS 180-4, RFC 4231, RFC 7914 and RFC 7677. A query goes by the extended protocol, as one Parse, Bind, Describe, Execute and Sync, so values travel beside the SQL and one query is one statement. `libfestrt` no longer knows which database is connected: a kit hands it a `FestDatabase`, a table of functions, when it connects, and compiled code calls `festrt_query_begin`, `festrt_query_sql`, `festrt_query_text` and the rest, which pass through to whichever kit is connected. CONNECT\_POSTGRES is opcode 0x0F02, with the connection string and the pool's size as operands. A program's arguments reach the runtime through `festrt_set_arguments`, which the `main` of a compiled program calls, so the flag works there too. The tests start a PostgreSQL server of their own, in a folder under `/tmp`, on a port and a socket of its own, with a password, and stop it when they end. They use the PostgreSQL that is on the machine, as GitHub's runners have, and nothing is installed for them; on a machine without one, the tests that need a server are passed over with a note, unless `FESTINA_NEED_POSTGRES=1` asks for them, as CI does.

**Not built, and why.**

- **The pool.** `with <number> connections` is read, checked and kept in the file, but the kit holds one connection, and a query holds the program until the server answers. The pool belongs with queries that wait on the event loop, which is the http kit's today; sharing it between kits is its own piece of work, in todo.md.
- **Encryption.** It waits for the tls kit (step 5). Until then a local server is reached in the clear, a server elsewhere only with `--allow-unencrypted-postgres`, and `sslmode=require`, `verify-ca` and `verify-full` fail, since they ask for what can't be given.

**Readings I took, for the owner to confirm.**

- Text is sent with no type, so PostgreSQL reads it as what the SQL needs where it stands: text fills a date or a JSON column without a cast. An integer goes as `bigint`, a decimal as `double precision`, a boolean as `boolean`.
- A `$name` inside quoted SQL, a quoted name or an SQL comment fails with SQLite's message, `a value can only stand where SQL expects a value.` PostgreSQL itself would have used or ignored such a value, depending on its type, so the kit reads the SQL far enough to see where each value stands.
- Columns come back by type: `smallint`, `integer`, `bigint` and `oid` as integers; `real`, `double precision` and `numeric` as decimals; `boolean` as a boolean, where SQLite gives 1 and 0; all else as text. A `numeric` with more digits than a decimal holds loses the digits beyond it.
- A connection string's unknown words are refused instead of ignored, so a misspelt `pasword` is found at once. `application_name`, `connect_timeout`, `options` and `target_session_attrs` are accepted and not used.
- When the server ends a connection, the query fails with `the connection to the database was lost`, and later queries find no database connected until the program connects again. Nothing reconnects by itself.
- `connect to sqlite app.db with 5 connections` opens a file named `app.db with 5 connections`: the pool's words belong to PostgreSQL only.
- A password sent "as it is" goes out in the clear when the server asks for that. With a local server it never leaves the machine; with a server elsewhere it can only happen under `--allow-unencrypted-postgres`.

**Changed on the way.** The message for a query with no connection reads `"connect" comes before a query`, since it no longer names SQLite. The reverser writes a pool of 10 only where leaving it out would let the text before it be read as a pool's size.

**Checks.** 10,730 checks and 153 cases pass on the sanitized gcc build, plain gcc and clang. gcc's analyzer is clean on the kit. valgrind finds no error and no lost memory in the tests and the PostgreSQL programs, compiled and run. Of 29 planted faults, 2 did not compile; of the other 27, 25 were caught, 3 of them after tests were added (a decimal cut to `real`, rows nobody keeps, a lost connection), and 2 change nothing that can be observed. 1,952 single-bit flips of a program that connects were each loaded or refused without a crash.

434. RANDOM VALUES

Asked for: "Go ahead with random values", step 4 of the build order.

**Built.**

- `get random text of N characters`, `get random uuid`, `get random uuid7`, `get random number between A and B` and `get random decimal between A and B`, in .fest and .festl, by section 3.20.
- They stand where `get … from env` stands: after `set … to` and `set … from`, in `print` and `respond with`, on either side of a comparison in `if` and `while`, as a header's value, a connection's target, a port's number, an item of a group of text and a property that holds text.
- The bytes come from `getrandom` on Linux, with `arc4random_buf` and `BCryptGenRandom` written for the other systems and not yet built there. Nothing new is linked.
- The postgres kit takes the bytes of its sign-in from the same function, in place of reading `/dev/urandom` itself.

**How it is built.** The specification had named five opcodes. A random value is instead a value source, number 14, as an environment variable and a property are: one operand of the instruction that uses it, with the kind in its top four bits and the count or the two bounds below, each a slot or the place of a number in the constants section (5.6). That is what lets it stand anywhere a value is read without a hidden slot, and what makes `while get random number between 1 and 6 does not equal 6` roll again on every turn. The loader checks the kind, the slots' types, that the numbers lie within the file, and that numbers written out are in order; the slots count as reads for the lock rules. Compiled code calls `festrt_random_text`, `festrt_random_uuid`, `festrt_random_integer` and `festrt_random_decimal`. Where text is read, a number is written as `print` writes it; where a number is read, it is never text on the way.

**Readings I took, for the owner to confirm.**

- A `number` between two slots is a decimal when either slot is one, as with numbers written out, so its type is known before the program runs.
- `between 5 and 5` is allowed and gives 5, for integers and decimals alike, though a decimal's range then holds nothing "up to, but not including" its end. Only a first bound greater than the second fails.
- `set $text to get random number …` is an error, and `set $text from …` makes text of it, as with any number. But `print`, `respond with`, a header and the other places that read text take a random number as its text without a word, as they take a number slot.
- A random number can't yet go straight into a number property, a group of numbers or arithmetic; the message says to set a slot first. Those instructions take typed values and no source today (todo.md).
- A version 7 UUID in the same millisecond as the last is the last plus a random step of up to 32 bits, instead of plus one, so the next can't be guessed from one that was seen. The first of a millisecond keeps its top random bit clear, to leave room to count. If the clock goes back, the time in the UUID stays where it was until the clock passes it.
- When the system gives no random bytes the program stops, and no attempt catches it.
- The runtime asks the system for 256 bytes at a time and wipes each byte as it is used, so a loop of small numbers doesn't make a system call for each.
- Random text has no upper limit of its own: a count the machine has no memory for ends in `out of memory.`

**Changed on the way.** A loader message, `its random value's numbers are out of range.`, was added after changed bytes produced files whose bounds no source could have written. `random text of 1 character` is written back as `1 characters`.

**Checks.** 11,425 checks and 160 cases pass on the sanitized gcc build, plain gcc and clang. gcc's analyzer is clean on the runtime and the transpiler files touched. valgrind finds no error and no lost memory in the tests and the random programs, compiled and run. All 41 planted faults were caught, 4 of them after tests were added (a UUID's bit layout, the second bound's slot, a decimal second bound, and a property beside a random number) and one only by the sanitized build, as a leak. 5,984 single-bit flips of a program full of random values gave no crash, and every file the loader accepted reversed and compiled again. The tests of the values themselves check ranges, forms and spread, with margins a fair source misses less than once in 10^15 runs; they cannot show that the values are unpredictable, which rests on the system's source.

435. TLS, FIRST PART: THE TLS KIT AND ENCRYPTED POSTGRESQL

Asked for: "Yes you can fetch it", for Mbed TLS, the dependency approved for step 5 of the build order.

**What step 5 holds, and what this part is.** Step 5 is three things that all rest on TLS: encrypted PostgreSQL connections, HTTPS serving, and `request` to other servers. This entry is the library, the tls kit and the first of the three. HTTPS serving and `request` follow as their own parts, since each brings its own statements, tests and work on the event loop.

**Built.**

- Mbed TLS 3.6.8, in `third_party/mbedtls`: the release's `library` and `include` folders and its license, unchanged. The archive came from the project's GitHub releases, and both folders were compared file for file with the tag `v3.6.8`. 3.6 is the long-term support line; the 4.x line moves its cryptography into a second project and changes the interface.
- The tls kit, `libfestkit_tls.a`: a client's side of TLS 1.2 and 1.3 over a connection another kit has opened, with the server's certificate checked against a file of authorities or the system's list.
- PostgreSQL connections encrypted through it, with `sslmode` and `sslrootcert` read from the connection string.
- `festina doctor` reports the list of trusted authorities it finds.

**How it is built.** `scripts/test.sh` compiles Mbed TLS once for each compiler, with its default configuration, and keeps the objects in `build/mbedtls`; the tls kit's library carries them, as the sqlite kit carries SQLite's. Kits don't call each other: the tls kit hands `libfestrt` a table of four functions, `FestTls`, when compiled code calls `festkit_tls_use`, and the postgres kit asks `libfestrt` for it. A program built without the kit gets none, and says `this needs the tls kit, which this program was built without.` where it needs encryption. A program with `connect to postgres` always carries the kit (3.27), which adds about a megabyte to its executable. Mbed TLS draws its random bytes from `festrt_random_bytes`. The handshake runs with the check's result read afterwards, not enforced inside it, so the failure can say which thing was wrong: the authority, the dates or the host.

**Readings I took, for the owner to confirm.**

- With no `sslmode`, a server elsewhere must be encrypted and is checked in full, authority, dates and host. A server on this machine is encrypted when it offers to be and is not checked, since a local server's certificate is usually one it made for itself; naming `sslrootcert` makes it checked in full, and required.
- An explicit `sslmode` is honored as PostgreSQL's own client reads it, including the weaker ones: `require` encrypts without checking the certificate, unless `sslrootcert` is given, and `prefer` and `allow` encrypt when the server offers. The words are in the connection string for anyone to see, and a managed database's instructions often give them.
- `--allow-unencrypted-postgres` lets a connection to a server elsewhere go on when the server offers no encryption, or with `sslmode=disable`. When the server does offer it, the connection is still encrypted and still checked.
- `sslmode=disable` to a server elsewhere, without the flag, fails with its own message, `sslmode=disable leaves the connection to db.example.com unencrypted; run with --allow-unencrypted-postgres to allow that.`, since "does not offer" would not be true of it.
- `sslrootcert=system` means the system's list and goes only with `verify-full`, as in PostgreSQL 16.
- The system's list is the PEM file Linux distributions keep, looked for in five places, or the file `SSL_CERT_FILE` names, the variable most programs that check certificates honor. That variable can redirect what a program trusts, like any setting in its environment.
- A file of authorities with one unreadable certificate in it is refused whole. The system's list is taken with whatever in it can be read, since such lists carry certificates of kinds one library or another doesn't know.
- On a local socket the connection is never encrypted and `sslmode` is ignored, as in PostgreSQL's own client.

**Not built.**

- HTTPS serving and `request`, the rest of step 5.
- The macOS Keychain and the Windows certificate store. Only the Linux file is read.
- A time limit: a server that stops answering during the handshake, or after it, holds the program. The pool's work on the event loop is where limits belong (todo.md).
- A smaller configuration of Mbed TLS. The default one is used whole.
- SCRAM with channel binding, which would tie the sign-in to the encrypted connection.

**Changed on the way.** The messages of #433 that said Festina "can't make" an encrypted connection "yet" are gone. A leftover was fixed in the postgres kit: after an address that refused and one that answered, the first's "connection refused" could outlive the connection when nothing after it set a reason.

**Checks.** 12,062 checks and 160 cases pass on the sanitized gcc build, plain gcc and clang. The tests run a TLS server of their own, with Mbed TLS and certificates they make themselves: an authority, a second authority, a server's certificate for `localhost` and `127.0.0.1`, an expired one and one not yet valid. The tests' PostgreSQL server is started with that certificate, so every query test now runs encrypted, and a compiled program was checked to be encrypted by asking the server. gcc's analyzer is clean on both kits. valgrind finds no error and no lost memory in the tests and in a compiled program that connects encrypted. Of 26 planted faults, 25 were caught, 4 of them after tests were added (trust in the system's list, a server's goodbye, a half-readable file of authorities, an empty `SSL_CERT_FILE`) and one only by the sanitized build; the last changes nothing in this release of Mbed TLS. FNB is unchanged, so no bytes were flipped. What no test does: connect to a real server on the internet, since the tests run without a network.

436. TLS, SECOND PART: HTTPS SERVING

Asked for: "And you can continue on", after the first part of step 5 (#435). The same message answered the open question of #433: the tests may use the PostgreSQL server installed on the machine.

**Built.**

- `open port <number> with certificate <path> and key <path>` serves HTTPS on that port, by 3.16. The number is anything `open port` takes; each path is written out, a text slot, or `get … from env`.
- One `on request` block answers plain ports and encrypted ones alike, and `the port` tells them apart.
- A renewed certificate is taken up without a restart.
- The server's side of the tls kit: TLS 1.2 and 1.3, on connections that never make the program wait.

**How it is built.** OPEN\_PORT\_SECURE, opcode 0x0D07, is its own opcode with five operands: the port as OPEN\_PORT has it, then the certificate's path and the key's, each as a kind (text among the constants, a text slot, or a name in the environment) and its value. The specification had said OPEN\_PORT with further operands; an opcode whose operand count is fixed is simpler to check. The tls kit's table in `libfestrt` gained five functions: one that reads a certificate and key and gives an identity, one that ends it, one that starts the server's side on an accepted connection, and `take` and `give`, which read and write without waiting and say when they need the connection to become readable or writable. The http kit keeps its one event loop; an encrypted connection differs from a plain one only in which function moves its bytes, and in that reading may have to wait for writing and the other way round during the handshake. The handshake says the server speaks `http/1.1`, so a client that also offers HTTP/2 settles on what the server has. A program with such a port always carries the tls kit (3.27).

**Renewals.** Each time a connection is accepted, the two files are looked at (their size, time of change and identity on disk; not their contents). When either has changed, both are read again. If they can be read and belong together, connections from then on get them; connections already open keep what they began with. If not, as halfway through a renewal that writes one file and then the other, the ones in use stay, and the files are read again only once they change again.

**A fault found on the way, in plain HTTP too.** The first long answer over TLS 1.2 came back 140 bytes short. The server closed the connection as soon as the answer was written; when something the client had sent was still unread at that moment, the system told the client the connection had broken, and the client dropped what it had not read yet. Plain connections had the same fault whenever a client sent more after a request that asked for the connection to close. The server now says it is done sending, and waits up to five seconds for the client to close, throwing away what else arrives. Over TLS it sends TLS's own goodbye first, so a client can tell a whole answer from one cut short.

**Readings I took, for the owner to confirm.**

- A missing file, a file that is no certificate or no key, and a key that doesn't belong to its certificate each stop the program when the port opens, and an attempt catches them: `can't open port 443: can't read the certificate in cert.pem.`, `… can't read the key in key.pem.`, `… the key in key.pem doesn't belong to the certificate in cert.pem.`
- What arrives on an encrypted port and is no TLS gets no answer, not even a 400 in plain text, and the connection is closed.
- A key protected by a passphrase can't be read; nothing asks for one.
- The server asks no certificate of the client.
- Each connection does a whole handshake; the server keeps nothing to shorten the next one.
- The paths can't come from a request, a property or a random value: a server's certificate isn't chosen by what a client sends.

**Not built.**

- `request` to other servers, the last part of step 5.
- Three paths that no test reaches: a handshake that has to wait before it can write, the server's own closing of its sending side (without it the tests pass, more slowly), and letting go of a lingering connection the moment the client closes (without it, five seconds later). They are in todo.md.

**Checks.** 12,379 checks and 164 cases pass on the sanitized gcc build, plain gcc and clang. The serving case runs a program with a plain port and an encrypted one, from .fest, from .fnb and compiled, and sends it requests over TLS 1.2 and 1.3 from a client the tests build on Mbed TLS directly, not on Festina's tls kit: two requests on one connection, a body a few bytes at a time, 60 connections at once, a 10 MB answer to a client that is slow to read, a certificate checked against the wrong authority, and plain HTTP on the encrypted port. The kit's server side is tested against its client side, with a renewal one file at a time. gcc's analyzer is clean on both kits and the transpiler files touched. valgrind finds no error and no lost memory in the tests and in a compiled program serving HTTPS. Of 35 planted faults, 3 did not compile; of the other 32, 26 were caught, 6 of them after tests were added and 2 only by the sanitized build; 3 change nothing that can be observed, and 3 are the untested paths above. 2,368 single-bit flips of a program that opens HTTPS ports gave no crash, and every file the loader accepted reversed and compiled again.

437. TLS, THIRD PART: REQUESTS TO OTHER SERVERS

Asked for: "Go ahead", after HTTPS serving (#436). This finishes step 5 of the build order.

**Built.**

- `request <method> <address>` sends an HTTP or HTTPS request, by 3.21: get, post, put, patch, delete, head and options; an address written out, held in one text slot, or read from the environment.
- `set $reply from request …` keeps the reply as a thing: `status`, `body`, `error`, and `header`, a thing with a property for each header. `<name> header of $reply` reads one.
- `with` gives a body (text, or a thing or group as JSON), `headers` and a thing, and `timeout` and a number of seconds, in any order, joined with `and`.
- A `$name` in a written address is percent-encoded where it stands.
- An `https://` address is encrypted through the tls kit, and its certificate is always checked against the machine's authorities and the host's name.
- Redirects are followed, up to 10. The whole request has 30 seconds unless it is given its own limit.
- In a request handler, a route, a non-blocking block or `on error`, the context waits for the reply while the rest of the program goes on.

**How it is built.** Two opcodes in a family of their own, REQUEST 0x1101 and REQUEST\_INTO 0x1102, whose operands are the method, the body, the headers, the timeout and the address (5.6). The http kit's new file, `festkit_request.c`, is given a request a piece at a time by compiled code and then carries it out as plain blocking code: look up, connect, TLS, write, read, redirects, each step bound by the one deadline. The main program runs that where it stands. A context hands it to the runtime's pool through two new functions, `festrt_work_start` and `festrt_work_finish`, and pauses; work of this kind gets a thread beside the ones file work uses, up to 64 in all. The work never fails the program from its thread: it writes down what went wrong, and the program's thread turns that into `error of` or a failure. The reply's headers are an ordinary thing in the property `header`, so `<name> header of $reply` needed no opcode: it is read as `<name> of header of $reply`, and .festl writes it that way.

**Mbed TLS on several threads.** Requests are the first use of the tls kit off the program's own thread. Mbed TLS is now built with its thread guards on (`MBEDTLS_THREADING_C` with POSIX threads) and without its self-tests, whose counters every thread would write to unguarded; `src/runtime/festkit_tls_config.h` holds both changes, and the library's source stays untouched. In the kit, what clients share is guarded, and what went wrong is kept for each thread. A run under a race detector found two things, both fixed before this entry: the self-test counters, and the kit registering itself again on every request while other threads read the registration.

**A hole closed on the way.** A thing or a group named inside a block quote was written into the FNB file, which the loader then refused as damaged. It is now an error on its own line: `$user is a thing and can't be put into text. Set a text slot from it first, which gives its JSON.` The same holds for a value in an address.

**Changed in the specification.**

- The tls kit comes with every `request`, not only with those whose address isn't written as `http://`: a redirect can lead to `https://`.
- REPLY\_HEADER and the "non-blocking form" of REQUEST are gone from the opcode list; neither is needed.
- The sample message `certificate for api.example.com is not trusted` became the kit's own words with the host in front: `api.example.com's certificate isn't signed by an authority this machine trusts`.

**Readings I took, for the owner to confirm.**

- No option turns the certificate check off, and none adds an authority; `SSL_CERT_FILE` names another list for the whole program, as for PostgreSQL.
- A redirect from `https` to `http` is not followed and is not a failure: the redirect itself is the reply, with status 302 and its `location` header.
- More than 10 redirects is a failure (`… redirected more than 10 times`), as is a redirect to an address a request can't go to.
- A 303 makes the request a `get` without its body; so do 301 and 302 for a `post`. Other methods keep their method and body, as browsers do.
- A different port on the same host counts as a different host: the program's headers are dropped.
- Whatever keeps a request from getting a reply goes the same way: into `error of` when the reply is kept, and a failure when it isn't. That includes mistakes in the program, such as a timeout of 0 from a slot, a header whose value has a line break, or an address that doesn't start with `http://`.
- The body after `with` is a slot. Text written on the line is not taken there.
- Header names are the property names as they are; `_` is not turned into `-`. `set content-type of $headers to text/csv` works, since a property's name may hold `-`.
- `content-length`, `transfer-encoding` and `connection` among the program's headers are left out without a word; `host`, `user-agent`, `accept` and `content-type` replace the kit's own.
- A header that arrives twice is joined with `, `, `set-cookie` included.
- A reply may be up to 1 GB, and is refused beyond.
- A reply whose body runs to the close of an encrypted connection must end with TLS's goodbye, or it is taken as cut short.
- An address with a name and password in it, or with letters outside ASCII in its host, is refused.
- A host that can't be found says `could not find <host>`; the specification named only `could not connect to`.
- An unset environment variable as the address reads as empty text, as `get … from env` does elsewhere, so the request gets no reply: `"" isn't an address a request can go to`.
- `print total header of $x` now reads a property; before, `header of` after another word was plain text.
- Each request has a connection of its own, closed after the reply.

**Not built.** Requests on the event loop in place of pool threads; connections kept open between requests; a limit on the name lookup; a body written on the line; compressed replies; proxies; client certificates; cookies. All are in todo.md.

**Checks.** 12,959 checks and 174 cases pass on the sanitized gcc build, plain gcc and clang, run repeatedly. The unit tests send requests to a plain server and an encrypted one that the test runs itself and that answer by the path asked for: bodies by length, in chunks and up to the close, replies in the 100s, every redirect with every method, headers sent and received, certificates refused, and limits of time. A serving case has a program make requests to its own ports from inside its request handlers, two deep, plain and encrypted, with 40 handlers waiting at once, from .fest, from .fnb and compiled. Both static analyzers are clean on the new file, and gcc's on every changed one. Valgrind is clean on the unit tests and on the compiled serving program, and so is its race detector on that program. Of 55 planted faults, 52 were caught: 2 after a test was added (the reverser had none for requests), 1 only on the sanitized build, 4 by the run hanging. 2 made no difference a test could see, and 1 is an untested path, trying a host's next address when the first doesn't answer, which this machine has no host for. 2,952 flipped bits in a compiled file full of requests crashed nothing.

## Questions settled while the specification was drafted

Every question raised during drafting, by topic, with where its answer lives in specification.md.

### Binary format

- [x] **Conditions have no binary encoding.** Settled: IF holds a flat list of conditions, each a typed comparison and two values (5.4).
- [x] **Operand size is undefined.** Settled: every operand is 8 bytes (5.3).
- [x] **.fnb files need a verifier.** Settled: the loader checks each file in one pass before compiling (5.5).
- [x] **No magic number or fixed byte order.** Settled: the magic number `FNB` plus a zero byte, and little-endian throughout (5.3).
- [x] **Re-typed slots don't fit the declarations section.** Settled: FNB has no declarations section, and each assign opcode carries its type (5.3).

### Types and memory slots

- [x] **What `a number` covers.** Settled: phase 1 resolves `a number` to `an integer` or `a decimal` (3.3, 3.5).
- [x] **Boolean and null literals.** Settled: `true` and `false`; no null, and slots start at a default value (3.3).
- [x] **The ambiguity rule.** Settled: an untyped slot takes its type from its first value's shape, and files are never inferred (3.5).
- [x] **`assign`, `free` and `clear` under an `if`.** Settled: allowed anywhere, checked by definite assignment while transpiling (3.9).
- [x] **Checking `as` in .festl.** Settled: phase 2 rejects a `get … as <type>` that doesn't match its slot (3.6).
- [x] **Mixing `memory N` and `$name`.** Settled: phase 1 reserves every `memory N` first, then gives names the lowest unused IDs (3.1).
- [x] **Fixed-capacity text.** Settled: none for now; text always grows as needed (3.2).

### Syntax

- [x] **`//` comments.** Settled: only whole-line comment lines exist, which keeps unquoted text safe, as in `set $site to http://example.com`.
- [x] **Case and indentation.** Settled: keywords and names ignore case, text keeps its case, and indentation only matters inside block quotes (3).
- [x] **Interpolation in .festl.** Settled: `{get memory N as <type>}` inside .festl block quotes, with `{{` and `}}` for literal braces (3.4).
- [x] **Interpolated values.** Settled: text as it is, numbers and booleans as `print` shows them, and a file slot is a compile error (3.4).
- [x] **Block quote details.** Settled: `end quote` closes, its indentation is stripped, no trailing line break, and names end at the first non-name character (3.4).
- [x] **Literals in `print`.** Settled: `print` reads its value like `set … to`, and unquoted text holding a real `$name` is an error (3.7).
- [x] **Text literals in conditions.** Settled: text inside a condition must be in single quotes (3.10).
- [x] **Apostrophes in single quotes.** Settled: `''` stands for one apostrophe, and `$$` for one `$` in a block quote (3.4).
- [x] **Escapes in unquoted text.** Settled: no backslash escapes anywhere; line breaks come from block quotes (3.4).
- [x] **`assign … to file`.** Settled: `assign … as a file`, which follows the article rule and keeps `to` for literals (3.8).
- [x] **`else if`.** Settled: `else if` is an `else` whose statement is a new `if`, so each `start` needs only its own `end`.
- [x] **Dangling `else`.** Settled: one `if` per line, and a nested `if` goes inside a block.
- [x] **get in conditions.** Settled: .fest reads slots without `get`, and .festl always spells reads with it; .fest uses `get` only in `get … from env` and `get random …`.
- [x] **get on its own line.** Settled: `get` is an inner opcode, never a line's first word; reading a slot with it happens only in .festl.
- [x] **Where `else` may sit.** Settled: phase 1 removes blank lines and comments, so in .fest they may sit between an `if` and its `else`.
- [x] **Blocks in FNB and reverse output.** Settled: `start` exists only in source, every IF closes with END, and reverse output puts a one-statement body on the `if` line.

### Files and conversions

- [x] **Run-time failures.** Settled: the program stops with a message naming the failure and its line, closes open files and exits with code 1 (7), unless an attempt catches the failure or `on error` handles it (3.22).
- [x] **Conversion table.** Settled: the pairs in the table in 3.4; every other pair is a compile error.
- [x] **Relative paths.** Settled: relative to the working directory, with `~/`, `../`, and `/` or `\` on every platform (3.8).
- [x] **Overwrite or append.** Settled: `write` to a path replaces the file, `write` to a handle goes at its position, and `append` adds to the end; missing folders are never created (3.8).
- [x] **What a file slot holds.** Settled: a handle, opened on first use and closed by `free`, `clear` or program end; neither touches the file on disk (3.8).
- [x] **Writing to a file slot.** Settled: `write <slot> to <file slot>`; `file`, `$` and `memory` mark which kind of destination follows (3.8).

### Comparisons and output

- [x] **Print format.** Settled: a line break after each `print`, and one printed form per type (3.7).
- [x] **Mixed-type comparisons.** Settled: an integer and a decimal compare as decimals, text in Unicode order, booleans only by equality; other mixes are compile errors (3.10).

### Secure clear

- [x] **Use a volatile memset.** Settled: `clear` emits `llvm.memset` with its volatile flag set (6.4).
- [x] **Keep cleared slots in memory.** Settled: slots that are ever cleared use volatile loads and stores and never move into registers (6.4).
- [x] **Zero text on growth.** Settled: when a cleared slot's text grows, the old buffer is zeroed before it is released (6.4).

### Backend and runtime

- [x] **Error messages.** Settled: "file, line N: message", with names where the source has them, did-you-mean hints, and up to 20 errors at once (5.7).
- [x] **Name the support library.** Settled: the Festina compiler, and the Festina runtime library `libfestrt` (6).
- [x] **The C++ bridge may be unnecessary.** Settled: the backend uses LLVM's C API only (6.5).
- [x] **One authoritative opcode list.** Settled: 5.6 is the master list, and a read folds into the instruction that uses it (5.6).
- [x] **Block stack.** Settled: the compiler context keeps a stack of open IF and ELSE blocks (6.2).

### Language scope

- [x] **End of input.** Settled: `input remains` is true while there is more to read, and reading past the end fails while running (3.14).
- [x] **Arithmetic, loops and input.** Settled: `add`, `subtract`, `multiply` and `divide`; `while … do` with optional block labels; and `set … from input` (3.10, 3.12 to 3.14).

### Concurrency and networking

- [x] **`get … from env` in `set`.** Settled: `set $port to get port from env`, with literal text that starts with the word "get" needing single quotes (3.17).
- [x] **Environment variable names.** Settled: names ignore case, a missing variable reads as empty text, and `env has <name>` tests for one (3.17).
- [x] **HTTPS.** Settled: built in with Mbed TLS, as open port N with certificate \<path> and key \<path>; a reverse proxy still works (3.16).
- [x] **Ports and handlers.** Settled: one `on request` block for every open port, requests at the same time, a port in use fails while running, and the program serves until stopped (3.16).
- [x] **Request properties.** Settled: method, path, query, parameters, headers, protocol, body, address and port, all text, with missing ones read as empty text (3.16).
- [x] **Responding to a request.** Settled: `respond with` a value, a file or a status, exactly once per request, with `set the http code` and `set the <name> header` before it (3.16).
- [x] **How non-blocking I/O is built.** Settled: LLVM coroutines, one event loop using each platform's own system, and a thread pool for files; no new dependency (6.6).
- [x] **Program end and failures.** Settled: the program waits for unfinished non-blocking blocks before exiting, and a failure inside one stops the whole program unless `on error` handles it (3.15, 3.22).
- [x] **Sharing slots with a non-blocking block.** Settled: `wait for <label>`, and `lock`/`unlock` around every use of a shared slot, checked while transpiling (3.15).

### Databases

- [x] **Query failures and changed rows.** Settled: a failed query stops the program, `changed rows` counts per context, and new IDs come from `returning` (3.18).
- [x] **Queries from several contexts.** Settled: a pool of PostgreSQL connections, 10 by default; SQLite queries take turns on one connection (3.18).
- [x] **Connecting.** Settled: a second `connect` switches, failures stop the program, SQLite creates a missing file, queries need a connection, and `disconnect` closes early (3.18).
- [x] **Item types in `for each`.** Settled: a group holds one type, and the word after `each` names it (3.19).
- [x] **Building groups.** Settled: `add`, `remove index`, `count of` and `position of … in`; an added thing moves in, and its slot keeps referring to it (3.19).
- [x] **`to` with computed values.** Settled: `set … to` reads its value as `print` does, keeping the type; `from` converts (3.4).
- [x] **Going through a group.** Settled: `for each thing in <group> do`, with `this` and `stop loop` (3.19).
- [x] **What extracting leaves behind.** Settled: the thing is removed, and the items after it move up (3.19).
- [x] **Thing properties.** Settled: `<name> of <thing>` to read, `set <name> of <thing>` to write, each property typed while running, missing ones empty (3.19).
- [x] **Result and row types.** Settled: `a group` and `a thing`, with `index` from 1, an empty thing past the end, and ownership by the group (3.19).
- [x] **`$name` inside SQL.** Settled: each `$name` becomes a bound parameter, never pasted text, except in `unsafe query` (3.18).
- [x] **Database libraries.** Settled: SQLite's library and a built-in PostgreSQL client, both in `libfestrt`; PostgreSQL connections are encrypted with Mbed TLS, and an unencrypted remote one needs `--allow-unencrypted-postgres` (3.18).

### Random values

- [x] **Characters in random text.** Settled: the 62 letters and digits, A–Z, a–z and 0–9 (3.20).
- [x] **Random number range.** Settled: whole bounds include both ends; decimal bounds, or `get random decimal`, give a decimal from A up to B (3.20).
- [x] **UUID version.** Settled: `get random uuid` makes version 4, and `get random uuid7` makes version 7 (3.20).

### HTTP requests and TLS

- [x] **TLS library.** Settled: Mbed TLS, built into `libfestrt` (approved dependency) (6).
- [x] **Making requests.** Settled: `request <method> <address>`, with `with $body` and `with headers $headers`; `$name` in a written address is percent-encoded (3.21).
- [x] **Responses and failures.** Settled: the reply is a thing with `status`, `body`, `error` and `<name> header of`; no reply gives status 0, or stops the program when the reply isn't stored; 30-second default timeout (3.21).
- [x] **JSON.** Settled: from converts text to and from things and groups as JSON, and things and groups sent in a request or response go out as JSON (3.21).
- [x] **HTTPS serving.** Settled: `open port N with certificate <path> and key <path>`, with PEM files reloaded when they change (3.16).
- [x] **Encrypted PostgreSQL.** Settled: remote connections must be encrypted and are checked as `sslmode=verify-full`; local ones encrypt when offered; the flag is now `--allow-unencrypted-postgres` (3.18).

### Error handling

- [x] **Attempt block form.** Settled: `attempt start` … `end`, with an optional label, and `attempt <statement>` on one line (3.22).
- [x] **Checking and the message.** Settled: `if attempt [label] failed`, with `message of attempt` and `line of attempt`; inside `on error`, `the message` and `the line` (3.22).
- [x] **What an attempt catches.** Settled: every run-time failure in its own context, not in non-blocking blocks; no rollback; locks released; no `respond` inside an attempt (3.22).
- [x] **After an uncaught failure.** Settled: a failed request gets 500, `wait for` a failed block fails, the main program's rest is skipped and the program exits with 1 once nothing is left, and `on error` does the logging (3.22).

### Found in the second consistency pass

- [x] **Printing things and groups.** Settled: `print` writes compact JSON on one line, the same as converting to text (3.7).
- [x] **Statements after one-line carriers.** Settled: `query`, `unsafe query` and `request` are dual, and after `attempt` or `without blocking` the next word is `start` or a dual opcode other than `if` (4).
