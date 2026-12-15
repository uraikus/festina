# Roadmap

Open work only, shortest useful form. The reasoning behind every closed
item lives in [decisions.md](decisions.md) (the numbered decision log,
cited as `claude.md #N` throughout the repository) and
[tests/CONTRACT.md](tests/CONTRACT.md) (what is verified, and how).

## Reported bugs — all closed

Reported by [uraikus/archtelos-browser](https://github.com/uraikus/archtelos-browser)
— a browser engine written in Festina, whose `FINDINGS.md` and
`festina.md` record where the language ran out — and **reproduced here**
before being listed. Four of its reports were already fixed and are not
listed (mutual recursion across a file, a parameter or local shadowing a
function, and `\n` in a regex literal); three more are fixed in
decisions.md #326 (the `ascii` aliasing use-after-free, `==` on two
struct references, `ascii.toInt()`). The dropped query string is fixed
in decisions.md #330, which also fixed a `Host` header that omitted a
non-default port and a leak on a repeated query key, both found while
verifying it; the thirty-second read is fixed in #331, where the cause
turned out not to be the one reported; the quadratic cycle-collector
walk is fixed in #332, by `weak` fields — checked on read rather than
the uncounted raw pointer the report proposed, so they cannot dangle;
the struct field that could never read as `null` is fixed in #333, by a
rule about terminal reads rather than the narrower one about null tests
that the report suggested, which would have left a list walk still
non-terminating; `'' == null` is fixed in #334, where the cause turned
out to be one line of the runtime's text comparison rather than the
representation the report suspected; and the host-CPU targeting is
fixed in #335, and in #336 the default flipped to portable with
`FESTINA_TARGET_CPU=native` as the opt-in. **Every bug from that report
is now closed, and nothing is open here.**


## Platforms

Linux is the primary, fully verified target. macOS and Windows builds
exist, compile, and type-check against real platform headers in CI —
see [macos.md](macos.md) and [windows.md](windows.md) for exactly
what's supported on each. What remains open:

- **Audio playback on a real Mac and a real Windows machine, and
  windowed mouse/keyboard/window behavior on a real Mac.** Each stays
  behind an explicit opt-in env var (`FESTINA_ENABLE_MACOS_AUDIO`/
  `_GRAPHICS`, `FESTINA_ENABLE_WINDOWS_AUDIO`) until confirmed on real
  hardware. Windows windowing needs no hardware: the CI job opens a
  real Win32 window and drives its mouse, keyboard, resize and close
  handlers itself (see [windows.md](windows.md)).

Compiling to `wasm32-wasi` is supported and CI-verified — see
[wasm.md](wasm.md) — and a compiled `.wasm` runs in a browser tab on
this project's own WASI host (`runtime/wasm/browser.html`, verified in
headless Chromium on every push). Graphics/audio are out of scope there
permanently (WASI has no backend for either), and so, it turns out, is
sanitizer coverage: `clang --target=wasm32-wasi -fsanitize=address` is
rejected by the compiler outright, and the wasm32 compiler-rt package
ships only `builtins` — no sanitizer runtime exists for the target.
Nothing this project can work around, and nothing it needs to: every
allocation the native sanitizer runs exercise is the same C source a
wasm build compiles, whose entire `__wasi__` delta is non-allocating
stubs. Nothing open here.

## Language & standard library

- **Media formats** stay PNG/JPEG + WAV/MP3, deliberately: each new
  format is a new system dependency for every machine that compiles a
  media-using program. Revisit only with a concrete need.
- **The `blob` write half is now a prerequisite, not just an idea.**
  [runtime.md](runtime.md) plans to rewrite Cairo's drawing, libjpeg
  and mpg123 in Festina, and every one of those is a DECODER for the
  same reason: `arr[int]` is mutable so a decoder can build its output,
  while `blob`'s only writer is `.write(text)` and `text` stops at its
  first NUL. So PNG *encode* — and any wire protocol — waits on this.
  It is the same feature described just below, with a caller now.

- **A raw byte-buffer type** — the *read* half of this shipped as
  `blob.byteAt(i)`/`blob.slice(a, b)` (claude.md #272), on the type that
  already is a file's bytes, rather than as a new primitive. What is
  still open is the **write** half: `[i] =` assignment into a mutable,
  indexable buffer, for binary protocol and data construction. Still
  unmotivated — nothing in the repository needs it, and the case that
  motivated the read half (a lexer carrying non-ASCII bytes through) is
  answered. `blob.slice` answering `text` rather than a blob is the
  deliberate part: a blob is a *file*, carrying its own path, so a slice
  of one has no path to carry.

### After the bootstrap port — now unblocked

Queued behind the self-hosting effort because each adds a *capability*
— new syntax, new runtime surface, or a new type — and every one would
have needed porting to `bootstrap/` a second time if it landed
mid-flight. **That target is reached** (decisions.md #313), so the
reason for the queue is gone. Each of these now costs its own
implementation plus a port of that implementation, which is the
ordinary price of a language change from here on.

A caution that applies to all six: `bootstrap/` is a second
implementation of the compiler, and a capability that changes codegen
has to land in both or the differential test goes red. That is the
point of the test, not a problem with it — but it does mean these are
larger than they look.

- **A native file picker.** The platform's own open/save dialog, so a
  program can ask for a path without inventing its own browser. Three
  backends (GTK/portal, Cocoa, Win32) behind one call, on the same
  opt-in-per-platform footing the graphics backends already use.
- **A `ContextMenu` API.** Right-click menus on a windowed program:
  items, separators, submenus, and a handler per item. Pairs with the
  existing mouse handlers rather than replacing them.
- **Clipboard.** Read and write the system clipboard, text first.
  Deliberately smaller than the other two: no format negotiation until
  something needs it.
- **A `vid` type, alongside `img` and `aud`.** Same shape as the media
  types that exist — a value that owns decoded frames, with the codec
  dependency compiled in *only when the type appears in the program*,
  exactly as `img`/`aud` already gate theirs. That conditional-linking
  property is the point: a program with no `vid` in it must not grow a
  video decoder.
- **The `test` type's remaining methods.** `.throws()` and
  `.contains()` were named in the original sketch as the natural home
  for assertions that are not plain equality, and decisions.md #341
  shipped only `.near()` — the one that answers a real trap (exact float
  equality) rather than a convenience. `.throws()` needs a decision
  about what it takes: a `func[]:void` value is the obvious shape, and
  it interacts with `try`/`catch` in ways the equality assertions do
  not.

- **Deep equality, if an assertion ever needs it.** #341 restricted an
  assertion's arguments to types whose `==` is value equality, because a
  struct compares by identity (specification.md 8.9.1) and giving `test`
  a second meaning of equality would make it disagree with `==` on the
  same two values. Widening that restriction stays compatible; it needs
  its own answers for cycles, map ordering and NaN first, and nothing
  has asked for it yet.

- **Research a `gguf` type, for talking to a model directly.** The
  open questions are what the value actually owns (a memory-mapped
  file? a loaded context?), what the call surface is, and whether the
  dependency can be gated the way `vid`'s would be. Research first —
  the test suite above has open decisions of its own, but its shape is
  given; this one's is not.

## Memory model

Automatic reclamation is escape analysis plus reference counting.
Most managed types (`struct`/`arr[T]`/`map[T]`/`ascii`/`img`/`aud`/
`regex`/`blob`/`http`/`url`/`socket`/table rows) carry a refcount
header;
`text` is the exception — it has no header at all and is instead
copied on alias and freed outright — a live `text` pointer can be a
heap buffer, a bare `.rodata` literal, a borrowed environ pointer or an
X11 stack buffer, and a header would have to be valid for all four. Reference cycles are collected by trial
deletion, with `free`/`delete` as the manual override. What remains
open:

- **Text globals are not freed at process exit** — deliberate: they are
  reachable until exit, LeakSanitizer agrees, and freeing them would be
  exit-time busywork.

## The bootstrap compiler

**The port is complete.** Every pass agrees with its original on every
file of the corpus, the bootstrap's own 125,769-line-of-IR source
included:

| | |
|---|---|
| lexer | 136 match, 0 differ |
| parser | 136 match, 0 differ, 0 unported |
| semantic | 136 match, 0 differ, 0 unported |
| escape analysis | 123 match, 0 differ, 0 unported — 2,384 of 2,384 records |
| codegen | 123 match, 0 differ, 0 unported — 443,493 of 443,493 IR lines |
| canaries | 161 registered, 0 missed — 154 caught, 7 via the ratchet |

The corpus is 136 files, of which 123 compile and 13 are rejected by
both implementations, so the two column shapes above are the whole of
it either way. It grew by four without anyone adding a case:
`bootstrap/difftest.py` discovers `.f` files rather than listing them,
so [runtime.md](runtime.md) phase 1's `inflate.f`, `png.f` and
`checksums.f`, and phase 2's `jpeg.f`, joined the corpus the moment
they were written — and the bootstrap compiler, itself written in
Festina, reproduces their IR byte for byte, including `jpeg.f`'s
`arr[float]` and `Math.cos`, which no component had used before. A
decoder written for this project is held to the same standard as the
compiler's own source, which was not planned and is worth keeping. The
443,493 is file-specific IR: `irdiff`'s shared
preamble is subtracted per file, which is why it is smaller than 119
whole dumps added together.

All ten of the bootstrap's own files reproduce their own compilation
byte for byte, and the second-generation binary built from that IR is
identical to the first. The thirteen files neither side compiles are
deliberately ill-formed sources the corpus keeps so that both
implementations are checked on the rejection too.

What is left below is not the port. An empty blocker table is a
statement about this corpus, not about the language: a construct no
file exercises is unmeasured however carefully both sides were
written, which is what `bootstrap/canary.py` exists to say out loud.

- **`cgParseFloat`'s exact-conversion window is narrow, and it is now
  the only float gap left.** decisions.md #342 fixed the DUMPS: a float
  compares by its IEEE-754 bit pattern, so the token dump and the AST
  dump both render the double a literal actually denotes, and both
  implementations agree over 652 generated literals including
  subnormals. What is still narrow is `bootstrap/codegen.f`'s own
  decimal→double conversion, which is exact only for at most 18
  significant digits with the digit string below 2^53, and reports
  anything else **unported**.

  So these compile in the shipped compiler and not in the port:

  ```festina
  float big = 10000000000000000.0       // 1e16, 17 digits, >= 2^53
  float excess = 1.23456789012345678901 // 21 significant digits
  float past = 9007199254740993.0       // the nearest double ends ...992
  ```

  The window is not arbitrary — `d / 10^k` is a single correctly-rounded
  division exactly when `d < 2^53` and `10^k` is representable (k ≤ 22),
  which is why it stops there. Widening it means a real correctly-
  rounded decimal→binary conversion in Festina (the Clinger/Eisel-Lemire
  problem), which is its own piece of work and the reason the roadmap
  used to point at Grisu/Ryū for the other direction. Nothing needs it
  yet: no program in the repository carries such a literal, and a
  corpus file cannot contain one without the port reporting it unported.

## Ubuntu 26.04 compatibility (found 2026-12-15, CI run 238)

`ubuntu-latest` became Ubuntu 26.04 and the Linux job failed 34 tests and
errored 24 there; the job is pinned to `ubuntu-24.04` until these are done.
Known causes, from that run's log:

- **mbedTLS 3.x.** `festina_runtime_https.c:145` calls
  `mbedtls_pk_parse_key` with the 2.x signature (5 arguments); 3.x wants
  the RNG callback and context too (7). Every `openSecurePort` and HTTPS
  client program fails to compile against mbedTLS 3.6, which is what a
  current distribution ships -- a product gap, not a test one.
- **WASI toolchain** packaged differently (the wasm tests error at setup:
  "no working wasm32-wasi clang").
- `tests/test_transform_matrix.py::test_the_runtimes_matrices_are_cairos_to_the_bit`
  (133,648 of 240,000 differ) and
  `tests/test_target_cpu.py::...test_a_generic_build_drops_the_host_only_encodings`
  have not been looked into yet.

## Deliberate behavior (documented, not planned work)

- **Array indexing is not bounds-checked** — a performance choice, see
  [api.md](api.md#indexing-is-not-bounds-checked).
- **`keyDown` auto-repeats while held** (that is how text entry works);
  a held key still fires exactly one `keyUp`. Track held keys yourself
  for edge-triggered input.
- **`regex(pattern, flags)` is memoized per call site** — the runtime
  compares the actual pattern+flags against the site's last
  compilation, so a repeated pattern costs what a literal does (~24x
  cheaper than recompiling) and a changed one recompiles. One site
  *alternating* patterns still recompiles per change — see
  [api.md](api.md#literals-are-compiled-once-regex-is-memoized-per-call-site).
