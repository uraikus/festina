# Festina Language Specification

Festina is an English-readable programming language that compiles through LLVM to native code. This specification is a working draft, and no part of it is implemented yet. [decisions.md](decisions.md) records why each rule is what it is, and [todo.md](todo.md) holds the plan for building it.

## 1. Overview

Festina is an English-readable programming language, and FNB (Festina binary) is its binary instruction format. One executable, `festina`, runs either format through an LLVM JIT, converts between them, and compiles either into a standalone native executable.

Festina is designed for people to read, FNB for efficient compilation, and LLVM generates optimized machine code. The goal is minimal syntax, English-readable instructions, and explicit, predictable memory management.

The implementation has five parts: the Festina source language, the transpiler, the FNB format, the Festina compiler with its LLVM backend, and the runtime library `libfestrt`. The transpiler and compiler ship in one executable, `festina`, and the source language, FNB and the LLVM backend stay independent of each other.

## 2. Architecture

```mermaid
flowchart LR
    A[".fest source"] -->|phase 1| B[".festl literal source"]
    B -->|phase 2| C["typed FNB instructions"]
    D[".fnb file"] -->|load and verify| C
    C --> E["LLVM IR, O2"]
    E --> F["run in memory (JIT)"]
    E --> G["standalone executable (AOT)"]
```

A .fest file is transpiled and type-checked, and a .fnb file is loaded and validated; both become the same typed FNB instructions. Those compile to LLVM IR and pass through O2, then either run in memory or link into a standalone executable. `--save-fnb` keeps the transpiler's output as a .fnb file.

## 3. Source language (.fest and .festl)

Festina source comes in two forms. People write .fest; transpiling runs in two phases, .fest to .festl and then .festl to FNB, and reverse transpiling turns FNB back into .festl.

| Form | Written by | Contains |
| --- | --- | --- |
| .fest | People | `$names`, blank lines and `comment` lines; slots are read by naming them, and `get` appears only in `get … from env` and `get random …` |
| .festl | Phase 1 and the reverse transpiler | `memory N` only, every read spelled `get memory N as <type>`, no blank lines or comments |
| .fuse | People | A list of .fest files that make up one program, what they share, and the kits it uses (3.26, 3.27) |

Phase 1 removes blank lines and comments, replaces each `$name` with `memory N`, writes each inferred type into its `assign`, and spells out every read with `get … as <type>`. Phase 2 then maps each .festl line straight to its opcodes, with no inference left to do.

Each line is one statement, and its first word is a lead or dual opcode (section 4); `if … then`, `else`, `while … do`, `for each … do`, `without blocking` and `attempt` carry the statement they control on the same line. Connector words such as `as`, `to`, `from`, `then` and `do` are required, and each complete phrase maps to one opcode.

Keywords and `$names` ignore case, so `Set`, `SET` and `set` are the same word and `$Total` is the same slot as `$total`; text keeps its case. Indentation is only for readability, except inside block quotes, where the `end quote` line sets how much is removed.

### 3.1 Memory slots and named variables

In .fest, a slot is written by number (`memory 1`) or by name (`$greeting`), and one file may use both. Names exist only in .fest. Phase 1 first reserves every number the file writes as `memory N`, then gives each name the lowest unused 32-bit ID in first-use order and writes it as `memory N`, so .festl and FNB never store names.

**Names and numbers.** A name is `$` followed by a letter or an underscore, then any letters, digits and underscores, so `$5` is plain text. A name counts wherever it is written outside single quotes and comments: as a word of its own, inside a longer word such as `values ($name)` or `/users/$id`, and inside a block quote. `$$` stands for a literal `$`, so `$$name` is no name. Slot numbers run from 1 to 4294967295; `memory 0`, a negative number or a decimal is a compile error. A `memory N` inside single quotes, a comment or a block quote is text and reserves nothing; anywhere else it reserves its number, even inside unquoted text.

| Name | Memory ID |
| --- | --- |
| `$counter` | 1 |
| `$greeting` | 2 |

### 3.2 Declaring a slot: assign

```
assign memory 1 as text
assign memory 2 as a number
assign $greeting as text
assign $counter as a number
```

`assign … as <type>` is one opcode per type. Type words take an indefinite article, except `text`. A slot must be assigned before use. No size is given: fixed-size types use their default size, and text grows as needed. `assign $x`, with no type, leaves the type to the slot's first value (3.5).

### 3.3 Types

| Type word | Holds | Size |
| --- | --- | --- |
| `text` | UTF-8 text | Grows as needed |
| `a number` | A whole or decimal number; phase 1 resolves it to `an integer` or `a decimal` | 8 bytes |
| `an integer` | Signed 64-bit integer | 8 bytes |
| `a decimal` | IEEE 754 double | 8 bytes |
| `a boolean` | True or false | 1 byte |
| `a file` | A handle: a path, plus an open file and its position once used | Grows as needed |
| a thing | Named properties, each with its own value, like a JavaScript object (3.19) | Grows as needed |
| a group | Values of one type in order, like an array (3.19) | Grows as needed |

Boolean literals are `true` and `false`, unquoted; in a text slot they are ordinary words. Festina has no null: an assigned slot starts at a default value, which is 0 for numbers, empty text, `false` for booleans, no path for a file, and an empty thing or group.

### 3.4 Setting values: set … to, set … from

```
set memory 1 to Hello World
set $counter to 32
set $label to '32'
set $copy to $counter
set memory 3 from memory 2
```

In `set`, `to` reads its value the same way `print` does (3.7). If the whole value is a slot, `get … from env`, `get random …`, `index … of`, `this …`, `the …`, `<name> of …`, `query …` or `request …`, it is that value, and it must already have the slot's type, except that an integer always fits a decimal slot; anything else is literal text. `write`, `append` and `add` use `to` for their destination instead (3.8, 3.13).

Unquoted text runs to the end of the line, without the spaces before and after it, and `$$` in it stands for one `$`. Single quotes mark explicit boundaries, special characters, or text that looks like a value, so `'32'` is text and `'memory 1'` is the words. Inside single quotes, `''` stands for one apostrophe: `'It''s fine'` stores "It's fine". The value starts after the first `to`, so `set memory 1 to to be or not to be` stores "to be or not to be". There are no backslash escapes: a backslash is always a backslash, so `set $path to C:\new folder` stores exactly what it shows, and line breaks come from block quotes. A single quote opens quoted text only at the start of a word, so the apostrophe in `set $note to It's fine` is part of the unquoted text. Quoted text closes on its own line, and a quote left open is a compile error.

`from` converts between types and reads from sources: another slot, `file <path>` (3.8), `input` (3.14), a request property such as `the id parameter` (3.16), or any value `to` accepts. When the two types differ, the transpiler picks the conversion opcode for that pair of types: with memory 2 a file slot and memory 3 a text slot, `set memory 3 from memory 2` reads the file into text.

**Conversions.** When `set <slot> from <slot>` joins two different types, the pair decides what happens:

| From | To | Result |
| --- | --- | --- |
| text | an integer or a decimal | The digits are read, ignoring spaces and tabs around them; text that isn't a number, or that has a decimal point when the target is an integer, fails while running. A decimal may also be in the scientific form `print` writes, such as `1.5e+25` |
| text | a boolean | `true` or `false` in any case; anything else fails while running |
| text | a file | The handle points at the path the text holds |
| an integer, a decimal or a boolean | text | Written as `print` shows it |
| a file | text | Read from the handle's position to the end |
| an integer | a decimal | Always works |
| a decimal | an integer | The fraction is dropped, so 3.7 becomes 3; a value too large for an integer fails while running |
| text | a thing or a group | Read as JSON: an object becomes a thing and an array a group (3.21); text that isn't JSON of that shape fails while running |
| a thing or a group | text | Written as JSON (3.21) |
| any type | the same type | A copy |

Every other pair is a compile error, including a boolean to or from a number, and a file to or from a number or a boolean.

Each form is one opcode per type, such as MEMORY\_SET\_TEXT or MEMORY\_SET\_INTEGER, so no type is resolved while the program runs.

**Block quotes.** Text that spans several lines goes between `block quote` and a line that reads `end quote`. `block quote` opens a block only as a whole value at the end of its line: after `set … to`, `print` or `respond with`. Each `$name` inside is replaced with that slot's current value when the `set` runs.

```
set $myvar to block quote
Hello,
How are you $name?
end quote
```

Lines inside a block quote are text, not statements, so the first-word rule pauses until `end quote`. A line that reads exactly `end quote`, in any case and with any spaces around it, closes the block, and a block quote still open at the end of the file is a compile error. The indentation of that line is removed from every line, so a block quote inside a `start` block can be indented without the spaces ending up in the text. The text ends with its last line; an empty line before `end quote` adds a final line break.

```
if $late equals true then start
    set $note to block quote
        Sorry, $name,
        I'm running late.
        end quote
end
```

With `$name` set to Ann, `$note` holds two lines, "Sorry, Ann," and "I'm running late.", with no leading spaces.

A `$name` starts with a letter or an underscore (3.1) and runs to the first character that isn't a letter, digit or underscore, so `$name?` and `$name's` both work, and a name that doesn't exist is a compile error. Text goes in as it is, and numbers, booleans, things and groups go in exactly as `print` shows them. A file slot is a compile error, since it could mean the path or the contents; copy the contents into a text slot first. `$$` stands for one `$`: `It costs $$5` stores "It costs $5". Single-quoted text never interpolates: `'$name'` is the five characters `$name`.

In .festl, phase 1 writes each inserted value as `{get memory N as <type>}`, and doubles any literal `{` or `}` in the text to `{{` or `}}`. Braces have this meaning only inside .festl block quotes. Phase 1 also removes the block's indentation and turns each `$$` into `$`, so in .festl the text and its `end quote` start at the left edge.

```
set memory 3 to block quote
Hello,
How are you {get memory 2 as text}?
end quote
```

### 3.5 Type inference and type errors

A slot's type comes from its `assign … as <type>`, and a literal set into a typed slot is read as that type. A slot assigned without a type takes its type from the shape of its first value:

| First value | Type |
| --- | --- |
| In single quotes: `'32'`, `'true'` | text |
| Digits, with an optional leading minus and at most one decimal point, which has digits on both sides: `32`, `-4`, `3.5` (`3.` and `.5` are text) | a number |
| `true` or `false` | a boolean |
| Anything else unquoted: `Hello World` | text |

A file is never inferred, so a file slot must say `as a file`. Once known, a slot's type is fixed until the slot is freed. `true` and `false` count in any case. A slot assigned without a type that never receives a value is a compile error.

```
assign $counter as a number
set $counter to 32
set $counter to Hello
```

Error: `example.fest, line 3: $counter is a number but received text.`

**Numbers.** Phase 1 scans the whole program before choosing how to store each `a number` slot. The slot becomes an integer when every value it can receive is a whole number: a whole-number literal, a copy `from` another integer slot, or the result of adding, subtracting or multiplying whole numbers. Otherwise it becomes a decimal, including when it is divided, or when a value is only known at run time, such as text converted to a number or a line of input. An untyped slot whose first value is a number is `a number` too, and is resolved the same way; a slot that never receives a value becomes an integer. An integer slot can't receive a decimal through `to` or arithmetic, so `set $count to $price` is a type error when `$count` is an integer and `$price` resolves to a decimal; `from` converts instead. Phase 1 writes the result into .festl as `as an integer` or `as a decimal`.

Writing `as an integer` or `as a decimal` in .fest forces the choice, and a value that breaks it is a type error. Either way, a whole number prints without a fractional part, so 32 prints as `32`.

### 3.6 Reading values

In .fest, a slot is read by naming it; `$` or `memory` marks it as a slot rather than a literal.

```
print $greeting
if $counter greater than 10 then print $counter
```

In .festl, every read is spelled out:

```
print get memory 2 as text
if get memory 1 as an integer greater than 10 then print get memory 1 as an integer
```

`get … as <type>` is a typed read, and appears only inside another statement, such as `print` or `if`; in FNB it becomes the slot ID operand of the instruction that uses it. Phase 1 adds it, so phase 2 never infers a type. Phase 2 does check it: a `get` whose type does not match its slot's assigned type fails with an error naming the line.

### 3.7 Output: print

`print <value>` writes a value to standard output, with one opcode per type (PRINT\_TEXT, PRINT\_INTEGER, …). It reads its value the same way `set … to` does:

```
print Hello World
print $name
print memory 1
print 'memory 1'
print block quote
Hello,
How are you $name?
end quote
```

A slot is printed only when the slot reference is the whole value, and single quotes print text that starts with `$` or `memory`. Only block quotes interpolate, so unquoted text that contains a `$name` referring to a slot, such as `print Hello $name`, fails to transpile with "use a block quote to insert values". The same rule applies to `set … to`.

**Print format.** Each `print` ends with a line break. Block quotes and conversions to text use the same printed forms.

| Type | Printed as |
| --- | --- |
| text | As it is, without quotes |
| an integer | Plain digits, with a leading minus when negative: `-42` |
| a decimal | The shortest form that reads back as the same number: `0.1`, `3.5`, and `32` for a whole value; values of 1e21 and above, and values below 0.000001, use scientific notation, such as `1.5e+25` and `2.5e-7` |
| a boolean | `true` or `false` |
| a thing | Compact JSON on one line, properties in the order they were first set: `{"id":1,"name":"Ann"}` |
| a group | A compact JSON array on one line: `[{"id":1},{"id":2}]`, or `["Ann","Bob"]`, `[1,2.5]` and `[true,false]` for a group of plain values. Text is written as a JSON string, with `"`, `\` and control characters escaped; a decimal that is not a finite number is written as `null` |
| a file | A compile error, since it could mean the path or the contents |

### 3.8 Files

```
assign memory 1 as text
assign memory 2 as a file
assign memory 3 as text

set memory 1 to Hello World
write memory 1 to file /to/my/dir/text.txt
set memory 2 to /to/my/dir/text.txt
set memory 3 from memory 2
```

`write <slot> to file <path>` writes the slot's contents to that path, and `write <slot> to <file slot>` writes to the path a file slot holds; any other kind of destination slot is a compile error. In `write`, the word after `to` marks the destination: `file` for a literal path, `$` or `memory` for a file slot. `set <file slot> to <path>` points a file slot at a path, and `set <text slot> from <file slot>` reads the file's contents into text.

**File handles.** A file slot holds a handle. `set $myfile to /notes.txt` binds it to a path without touching the disk. The file opens on its first operation and stays open, keeping its position, so each operation continues where the last one stopped; `set <text slot> from <file slot>` reads from that position to the end. The transpiler sees every operation a file slot gets between its `assign` and its `free`, and opens it to match: read-only when it is only read, write-only when it is only written, and read-write when it is both. A handle that is only appended to opens for appending and never empties the file. 

**Buffered writes.** A handle gathers what is written through it and hands it to the operating system in pieces of up to 64 KB, which makes many small writes about as fast as one large one. Inside a program this is never seen: before the program reads any file, or writes one by its path, everything gathered so far is written out, so a file always reads as the program left it. What is gathered is also written out when the handle is freed or cleared or given a new path, when the program ends, and when it stops on a run-time failure. Two things follow:

- If the program is killed from outside, or the machine loses power, the last piece written through a handle may not have reached the file.
- A write that the operating system refuses, such as one to a full disk, is reported where the piece is written out, which can be a later statement than the `write` itself, or the end of the program.

`write` and `append` to a path have no buffer: the file is complete when the statement finishes.

`free` writes out what the handle has gathered and closes the file, and `clear` also zeroes the path and the handle's buffer; neither deletes the file on disk. Using a handle that has no path yet fails while running. `set $copy to $myfile` copies the path only: the copy is a handle of its own, not yet open, with its own position. Setting a new path closes the old file first, and files still open when the program ends are closed automatically. Definite assignment makes using a closed handle, or closing one twice, a compile error.

**Writing and appending.** `write $x to file /path` replaces the file's whole contents. Through a handle, `write` goes at the handle's position: a write-only handle empties the file when it opens, so the first write replaces the old contents and each later write follows the one before, while a read-write handle never empties the file, so writes land where reading left off. `append` adds to the end of the file without reading it, through a path or a handle. Either creates the file when it doesn't exist. Missing folders are never created, so writing into one fails while the program runs.

`write` and `append` take a slot that holds text, a number or a boolean, written as `print` shows it, with no line break added. A file slot can't be written: copy its contents into a text slot first.

```
write $report to file /notes.txt
append $line to file /log.txt
append $line to $logfile
```

**Paths.** A relative path such as `notes.txt` is found from the working directory, the folder `festina` or the compiled program runs from. `~/` at the start means the home folder and `../` means the parent folder. `/` and `\` both work as separators on every platform, so `~/reports/notes.txt` and `~\reports\notes.txt` name the same file anywhere.

A path written after `file` is literal text, read like the text after `set … to`; a path built from values goes into a text slot and from there into a file slot with `set $myfile from $path`. A path that starts with `/` or a drive letter such as `C:` is absolute and only makes sense on its own platform, so portable programs use relative or `~/` paths. On Linux and macOS, a file name therefore cannot contain a literal backslash.

A slot assigned without a type can't take its type from a file slot, since that could mean its path or its contents; it must say `as text` or `as a file` first. A line of input can't go straight into a file slot; read it into text first.

`set <text slot> from file <path>` reads a whole file straight into text, with no file slot:

```
assign $contents as text
set $contents from file /path/to/file
```

### 3.9 Freeing and clearing

```
free memory 1
clear memory 1
```

Assigning a slot that is already assigned is a compile error; free or clear it first. `free` releases the slot without zeroing it. `clear` zeroes the slot's memory and then releases it, using a mechanism that compiler optimization cannot remove. After either, the slot must be assigned again before use, and may be assigned a different type.

**Definite assignment.** `assign`, `free` and `clear` may appear anywhere, including after `then`, after `else` and inside blocks. The transpiler tracks each slot's state through the program: after an `if`/`else`, a slot counts as assigned only if every branch leaves it assigned, and as freed only if every branch frees it. Using a slot that might be freed or unassigned is a compile error, and so is freeing, clearing or assigning a slot whose state is uncertain. A slot that every branch leaves assigned must have the same type in each: an `if` that assigns it as text and an `else` that assigns it as a number is a compile error. When both branches assign it as `a number`, it is an integer in both or a decimal in both (3.5).

```
if $done equals true then clear $secret
print $secret
```

This fails, because `$secret` might have been cleared. It passes if the `else` branch also clears `$secret` and nothing reads it afterwards, or if `$secret` is assigned again before the `print`. Every check happens while transpiling, so the generated code has no run-time checks.

### 3.10 Conditions and blocks: if, then, else, start, end

```
if $counter greater than 10 then print $counter
else print $greeting
```

`if <condition> then <statement>` runs one statement when the condition is true; `then` is required and ends the condition. `else <statement>` follows the `if` line, or its block's `end`, and runs when the condition is false. In .fest, blank lines and comments may sit between them, since phase 1 removes them.

For several statements, follow `then` or `else` with `start`, and close the block with `end` on its own line. Loops use `do start` the same way (3.12).

```
if $test equals 1 then start
    comment several statements go here
    print $test
    if $counter greater than 10 then print $counter
end
else if $test equals 2 then start
    print $greeting
end
else start
    print $counter
end
```

`end` closes the nearest open `start`, and a single-statement `if` has no `end`. A line holds at most one `if` or `while`: neither `then` nor `do` can be followed by `if` or `while`, so a nested one goes inside a block, and several conditions on one line are joined with `and`. `else if` is an `else` whose statement is a new `if`, so each `start` needs only its own `end`, however long the chain.

**Block labels.** A `start` may carry a one-word label, and its `end` must then repeat it. Labels are optional, so a bare `start` … `end` still works. A label is one word of letters, digits and underscores, starting with a letter or an underscore, and ignores case; it cannot be a keyword or a connector word such as `quote`, and cannot repeat the label of a block it sits inside, though reusing a label after its block has closed is fine. Phase 1 checks labels and drops them, so FNB never stores them; the one kind it keeps in .festl is the label of a non-blocking block, which `wait for` names (3.15).

```
if $count greater than 10 then start report
    print $count
end report
```

A mismatched `end` is a compile error: `report.fest, line 9: "end thing" doesn't match "start counting" on line 3.`

| Source words | Opcode |
| --- | --- |
| `equals` | EQUALS |
| `does not equal` | DOES\_NOT\_EQUAL |
| `greater than` | GREATER\_THAN |
| `less than` | LESS\_THAN |
| `greater than or equal to` | GREATER\_EQUAL |
| `less than or equal to` | LESS\_EQUAL |
| `and` | None in FNB; joins the conditions of an IF or WHILE (5.4) |
| input remains | INPUT\_REMAINS |
| env has \<name> | ENV\_HAS |
| \<thing> has \<name> | HAS\_PROPERTY |
| \<thing or group> is empty | IS\_EMPTY |

Each multiword phrase is one opcode, matched as the longest phrase that fits. `and` short-circuits: the second condition is evaluated only when the first is true, and the backend emits branches rather than an eager AND. Each side of a comparison is a slot, a number, `true`, `false` or text in single quotes, as in `if $name equals 'Bob' then print $name`; any other unquoted word is a compile error. A number written in a condition is an integer when it is whole and a decimal otherwise. Parentheses and more logical operators can come in later versions.

**Comparing types.** An integer and a decimal can be compared; the integer becomes a decimal for the comparison. Text compares exactly, including case: `equals` needs the same characters, and `greater than` and `less than` follow Unicode order, so `'apple'` comes before `'banana'` and capital letters come before lowercase ones. Booleans allow only `equals` and `does not equal`. Comparing text with a number, or comparing a file at all, is a compile error; convert with `set … from` first.

### 3.11 Comments

```
comment Initialize the counter
```

A comment occupies its own line and starts with `comment`. Phase 1 removes comments and blank lines, so neither appears in .festl or FNB; optional debug metadata can keep source locations.

### 3.12 Loops

`while <condition> do <statement>` repeats one statement while the condition holds, and `do start` … `end` repeats a block. The condition follows the same rules as in `if`.

```
assign $count as an integer
set $count to 0
while $count less than 5 do start counting
    print $count
    add 1 to $count
end counting
```

**Leaving a loop early.** `stop loop` leaves the innermost loop at once, and the program carries on after the loop's end. `stop loop <label>` leaves the loop that carries the label, which is how a loop inside another ends the outer one. Both work in `while` loops and in `for each` loops (3.19).

```
while $count less than 100 do start counting
    add 1 to $count
    if $count equals 5 then stop loop counting
end counting
```

A `stop loop` must sit inside the loop it leaves, in the same context: a non-blocking block, an `on request` block or an `on route` block runs on its own, so it can't end a loop around it. Where a loop stops, every slot must be as it was when the loop began: a slot assigned inside the loop is freed before the `stop loop`, and one the loop freed is assigned again. A lock taken inside the loop is given back before the `stop loop` too. A non-blocking block started inside the loop may still be running after a stop, so the lines after the loop treat it as possibly running.

Definite assignment covers loops: a slot's state at the end of the loop body must match its state at the start, so the transpiler never has to guess how many times the body ran. A slot assigned inside the body must be freed or cleared before the body ends, and a slot assigned before the loop can't be left freed by it. A slot the body frees and assigns again keeps its type.

### 3.13 Arithmetic

| Statement | Effect |
| --- | --- |
| `add <value> to <slot>` | The slot gains the value |
| `subtract <value> from <slot>` | The slot loses the value |
| `multiply <slot> by <value>` | The slot is multiplied by the value |
| `divide <slot> by <value>` | The slot is divided by the value |

Each statement is one typed opcode. The value is a number literal or a number slot; as with `write`, `$` or `memory` marks a slot. Dividing an `a number` slot makes phase 1 store it as a decimal, and dividing `an integer` drops the fraction, like C. Dividing by zero, for integers and decimals alike, or an integer result too large for 64 bits, fails while running.

`add` to a group appends an item instead of adding numbers (3.19).

### 3.14 Input

`set <slot> from input` reads one line from standard input, without its line break. The conversion table applies, so reading into an integer slot fails while running when the line isn't a whole number. An untyped slot whose first value is input becomes text.

```
assign $name as text
set $name from input
```

**End of input.** `input remains` is a condition that is true while there is more to read, so a loop can stop at the end of its input. Reading when nothing remains fails while running.

```
while input remains do start reading
    set $line from input
    print $line
end reading
```

`print from input` reads one line and prints it straight away, with no slot needed. Because `from` after `print` names a source, literal text that starts with the word "from" needs single quotes: `print 'from the top'`.

### 3.15 Non-blocking blocks

`without blocking <statement>` runs one statement in the background, and `without blocking start` … `end` runs a block. The program carries on with the next line straight away. Inside, the statements still run in order, one after another, and every statement that has a non-blocking variant uses it: reading and writing files, reading input, and network operations.

```
without blocking start backup
    set $page from file /data/report.txt
    write $page to file /backup/report.txt
end backup
print Backup started
```

Here "Backup started" prints while the copy is still running.

**How blocks take turns.** A block starts running at once and keeps going until it has to wait: for a file, for a lock, for another block, or to start a block when too many are going (below). Only then does the context that started it carry on, and from there on each context runs until its own next wait. So between two waits, a context's statements are never mixed with another's. In this version a block waits when it reads or writes a file by its path; the other statements with non-blocking variants (file handles, input and the network) join them as they are built.

**How many at once.** At most 1,024 contexts go at once. A `without blocking` that would start one more waits there until a run ends, so a loop that starts blocks faster than they finish holds steady instead of using more and more memory. This is one more place a context can wait. If everything going is itself waiting, the block starts all the same, so the limit never stops a program.

**A block's own slots.** A slot assigned inside a block belongs to that run of the block, and must be freed or cleared before the block ends. A slot assigned outside the block can be read and set inside it, but not assigned, freed or cleared there.

**Waiting.** `wait for <label>` pauses until the labeled non-blocking block finishes. Only the context that started a block can wait for it, on a line after the one that starts it, and not while holding a lock. A block started in a loop can be running several times over; `wait for` waits for every run started so far. A one-statement `without blocking` has no label, so nothing can wait for it by name. The labels of non-blocking blocks are unique in a program, and .festl keeps them, since `wait for` needs them. Every context, not only the main program, waits for the blocks it started before it ends. If that block failed, `wait for` fails too, and an attempt can catch that (3.22).

**Contexts and locks.** The main program, each non-blocking block and each request handler is a context. A slot used in only one context needs nothing. A slot used by two contexts that can run at the same time, where either one changes it, must be used only between `lock` and `unlock` in each of them; a use outside a lock is a compile error. `lock $x` waits until no other context holds `$x`, then gives the current context sole read and write access until `unlock $x`.

```
without blocking start counter
    lock $total
    add 1 to $total
    unlock $total
end counter
lock $total
print $total
unlock $total
wait for counter
```

**When two contexts can meet.** The transpiler works this out from the program's text, by these rules:

- A block may be running from its `end` line until the context that started it waits for it. A `wait for` inside an `if` counts only inside that `if`, unless both of its parts wait. Before a block's first line, and after it has been waited for, nothing in it can meet anything.
- A block started inside a loop and not waited for before the loop turns may be running through the whole loop, the loop's test included, and more than one run of it may be going at once. So what it changes it must lock, even when nothing else uses it.
- A block can meet what its starter does while the block may be running, and two blocks the same context starts can meet when one starts while the other may be running. Whatever is inside a block meets what the block meets.
- A slot assigned inside a block is that run's own (see above), so two runs never share it.

A use needs a lock when it can meet one that changes the slot, or when it changes the slot and can meet any use of it. Two contexts that only read a slot need none. The error names the line of each use that needs a lock and has none: `$total can be used by another context at the same time, so lock it first.`

A slot can't be freed or cleared while a block that uses it may be running; wait for the block first.

Every `lock` needs an `unlock` in the same block on every path: a lock taken inside an `if` part, a loop or a block is given back before that part ends, and a lock taken outside one isn't given back inside it. Unlocking a slot you don't hold, or naming one twice in a `lock`, is a compile error. `unlock` may give back some of the slots a `lock` took and leave the rest for a later `unlock`. `lock $a and $b` takes several slots at once, and locking another slot while already holding one is a compile error, so two contexts can never wait on each other forever. A program made some other way that does reach that state stops with `the program is waiting for something that can never happen.` Once a block has finished and been waited for, the slots it shared need no lock. When an attempt fails, the locks taken inside it are released (3.22).

**Ending and failures.** When the main program reaches its last line, it waits for every unfinished non-blocking block before it exits, so background work is never cut off halfway. A run-time failure inside a non-blocking block stops the whole program in the usual way (7), unless an attempt inside the block catches it or the program has `on error` (3.22).

### 3.16 Ports and requests

`open port <number>` starts listening for requests on that port. `on request start` … `end` runs its block each time a request arrives. Inside it, `the` names the current request, and the word after it is one of the request's properties, such as `the protocol` or `the path`.

```
open port 8080
on request start
    print the protocol
    if the path equals '/hello' then respond with Hello
    else respond with status 404
end
```

**Responding.** `respond with <value>` sends a value with status 200, reading the value the way `print` does: plain text, a slot or a block quote. `respond with file <path>` sends a file, with its content type chosen from the file's extension, and `respond with status <number>` sends only a status. A thing or group is sent as JSON, with content-type application/json unless that header was set (3.21). Each request gets exactly one response: the transpiler checks that every path through `on request` responds once, never zero times and never twice. `respond` only works inside `on request` and `on route`.

`respond` can't appear inside an attempt: respond after it instead, so that a failure can never come after the response (3.22).

**`respond` never fails.** If the client has gone (a closed tab, a dropped connection or a client timeout), the response is dropped quietly and the handler finishes normally. `respond with file` sends status 404 when the file is missing and 500 when it can't be read, checking before anything is sent. Every value can be sent: things and groups always convert to JSON. So `respond` always counts as the one response, and responding can never stop a server.

**Response code and headers.** Before responding, `set the http code to <number>` changes the status, and `set the <name> header to <value>` adds a response header, as in `set the authorization header to …`. Reading `the <name> header` gives the request's header, while setting one writes the response's; header names ignore case. Setting either after the response has been sent is a compile error.

```
on request start
    if the path equals '/admin' then start
        set the http code to 400
        set the content-type header to text/plain
        respond with Client auth issue
    end
    else respond with file /site/index.html
end
```

**Request properties.** `the` reads these properties of the current request:

| Property | Holds |
| --- | --- |
| `the method` | `GET`, `POST` and so on |
| `the path` | The path, such as `/hello` |
| `the query` | Everything after the `?`, such as `id=7&sort=asc` |
| `the <name> parameter` | One value from the query: `the id parameter` gives `7` |
| `the <name> header` | One request header |
| `the protocol` | The protocol version, such as `HTTP/1.1` |
| `the body` | What the client sent |
| `the address` | The client's IP address |
| the port | The port the request arrived on, such as 8080 |

Every property is text, and a missing header or parameter reads as empty text. Only these exact forms are properties: any other words after `the`, as in `print the server is ready`, are plain text. `the` only works inside `on request` and `on route`, and inside `on error` for the failure's details (3.22); anywhere else it is a compile error. Convert with `set … from` when a number is needed, as in `set $id from the id parameter`.

**Routes.** `on route <path> start` … `end` defines a block for requests whose path has a given shape, and `use route`, inside `on request`, hands the request to the route that matches:

```
open port 8080

on request start
    print the path
    use route
end

on route '/api/users/:uid' start
    respond with the uid parameter
end

on route '/health' start
    respond with ok
end
```

- **Handing over.** `use route` runs the matching route's block and then carries on with the line after it. When no route matches, it responds with status 404.
- **Who responds.** `use route` passes the duty to respond to the route, and counts as the one response of `on request`. A `respond` on a path through `on request` that has already reached `use route` is a compile error, and so is setting the http code or a header there. Each `on route` block must itself respond exactly once on every path, by the same rule as `on request`.
- **Before and after.** `on request` can still respond by itself on other paths, as in `if the path equals '/' then respond with file /site/index.html` followed by `else use route`. An http code or header set before `use route` is kept for the route's response. Statements after `use route` run once the route has finished, so a request can be logged after it is answered.
- **Where routes go.** `on route` blocks sit at the top level of a program, outside `on request` and every other block, in any order, like task definitions (3.23). `use route` works only inside `on request` itself, not in a non-blocking block or a loop inside it and not in a route, and not inside an attempt, for the same reason `respond` doesn't (3.22). A route block is part of the request's context (3.15), and `the` works inside it.
- **The path.** A route's path is text in single quotes that starts with `/`. It is fixed when the program is transpiled, so it can't be a slot. It is split at each `/` into pieces. A piece that starts with `:` is a parameter: it matches any one piece that isn't empty, and gives it a name of letters, digits and underscores, starting with a letter. Every other piece must match exactly, including its case.
- **Reading a parameter.** Inside the route, `the uid parameter` gives what stood where `:uid` is, as text, with any percent-encoding undone. A path parameter comes before a query parameter of the same name.
- **Matching.** Only the path is compared, never the query. A slash at the very end makes no difference: `/health` and `/health/` are the same path. When more than one route could match, the one with an exact piece wins over one with a parameter, comparing piece by piece from the left, so `/api/users/me` is chosen over `/api/users/:uid`.
- **When routes are ready.** Requests are answered from the last of the `on request` and `on route` blocks on, so every route is in place before the first request, wherever the blocks stand. A route uses the slots assigned above it, as `on request` does, and can't free them.
- **A route is a context.** The request starts the route's block as it would a non-blocking block, and waits for it before carrying on, so a route can wait for a file or a lock like any block. The slots a route assigns are its own, and the lock rules of 3.15 hold between routes, requests and the main program.
- **Pieces.** A piece of the request's path is compared, and given as a parameter, with its percent-encoding undone, so `/files/a%20b` matches the route `'/files/a b'`. An exact piece is tried before a parameter; when what follows the exact piece matches no route, the parameter is tried after all, so with `/x/a/b` and `/x/:p/c` the path `/x/a/c` goes to the second. A parameter's name is matched as written, capitals included. A route's path can't have an empty piece, a `?`, a `#` or a tab, and `'/'` alone is the route for the path `/`.
- **Mistakes caught by the transpiler.** Two routes with the same shape, such as `/users/:id` and `/users/:name`; a parameter named twice in one route; `use route` in a program with no `on route` block; and an `on route` block in a program that never says `use route`.

**What a request is.** The server reads HTTP/1.1 and HTTP/1.0, and keeps a connection open for further requests when the client asks it to. A request's first line and headers may take 64 KB and hold 100 headers, and its body 16 MB; one that goes past is refused with status 431 or 413, one that isn't HTTP with 400, another version of HTTP with 505, and a body sent in chunks, which isn't read yet, with 501. Refusals never reach `on request`. `the path` and `the query` are given as the client sent them; `the <name> parameter` has `+` and percent encoding undone, and when a name comes twice it is the first. A `HEAD` request is answered like a `GET`, without the body. A connection that sends or takes nothing for a minute is closed. When the server closes a connection after a response, it first says it is done sending, with TLS's own goodbye on an HTTPS port, and gives the client up to five seconds to close, so that the response arrives whole even when the client had sent more.

**What a response carries.** Every response has `date`, `connection`, and, unless the status allows no body, `content-length`. A response with a body is `text/plain; charset=utf-8` unless the content-type header was set; `respond with file` sets it from the file's ending when the program hasn't. Setting a header twice keeps the second value. `content-length`, `connection` and `transfer-encoding` belong to the server, and setting them does nothing. A line break in a header's value is sent as a space, so nothing a client supplies can add a header. The http code is a number from 100 to 599: written out, it is checked while transpiling; from a slot, `set the http code` fails while running when it is out of range, and `respond with status`, which never fails, sends 500.

**Where the statements go.** `open port` takes a number, an integer slot, or text from the environment, and can stand anywhere; a program that opens a port must have an `on request` block. That block stands at the top level, outside every other block, and requests are answered from its line on: one that arrives earlier waits until the program has reached it. So the slots the block uses are the ones assigned above it, as with a non-blocking block (3.15), and the block can't free them. `respond`, `set the http code` and `set the … header` go in the request's own block, not in a non-blocking block inside it, and not in a loop, where one could run twice or not at all; `the` works in such a block too.

**Ports and handling.** A program has at most one `on request` block, and it serves every open port; `the port` tells which port a request arrived on. Each request runs as its own context, so a slow request never holds up the others, and the lock rules in 3.15 apply to slots that requests share with each other or with the main program. Opening a port that is already in use fails while running. A program that opens a port keeps serving after its last line until it is stopped, with Ctrl+C or the signal a process manager sends to stop a program. It then takes no new connections, answers the requests that have arrived whole, lets the ones in progress finish, and exits with code 0. A second Ctrl+C stops it at once. At most 1,024 requests are handled at a time (3.15); more wait their turn.

**HTTPS.** A port serves HTTPS when `open port` names a certificate and key, using the Mbed TLS library in the TLS kit (3.27):

```
open port 443 with certificate /etc/festina/cert.pem and key /etc/festina/key.pem
open port 80
```

- **Files.** Both are PEM files, the format Let's Encrypt and most other certificate sources give, such as `fullchain.pem` and `privkey.pem`. Each path is written out, a text slot, or `get … from env`, and nothing else: a server's certificate isn't chosen by what a request holds. A path with a space in it goes in single quotes. A key protected by a passphrase can't be read.
- **Mixing ports.** One program can serve plain HTTP on one port and HTTPS on another. The one `on request` block handles both, and `the port` tells them apart.
- **Renewals.** When the files change, as they do when a certificate is renewed, new connections use the new ones without a restart, and connections already open keep the ones they began with. The files are looked at each time a connection arrives. When they have changed but can't be read or don't belong together, as halfway through a renewal, the ones in use stay until the files change again.
- **Failures.** A missing file, or a key that doesn't match its certificate, fails when the port opens, with a message naming the file: `can't open port 443: can't read the certificate in cert.pem.`, `can't open port 443: can't read the key in key.pem.` or `can't open port 443: the key in key.pem doesn't belong to the certificate in cert.pem.`
- **What is spoken.** TLS 1.2 and 1.3, and HTTP/1.1 inside it. The server asks no certificate of the client. What arrives on such a port and is no TLS gets no answer, and the connection is closed.

Running behind a reverse proxy such as Caddy or nginx still works and needs nothing extra. Fetching and renewing certificates automatically, as Caddy does, may come later.

### 3.17 Environment variables

`get <name> from env` reads an environment variable as text. It works anywhere a value can be read, including in .fest, where `get` is otherwise used only for random values (3.20).

```
open port get port from env
print get home from env
```

Where a number is needed, the conversion table applies, so `open port get port from env` fails while running if the variable isn't a whole number.

A name is one word. Names ignore case, like the rest of Festina, so `get port from env` finds `PORT`. If two variables differ only in case, such as `PORT` and `port` on Linux, reading either fails while running, and the message names both: `the environment has both PORT and port, which differ only in case.` `env has port` is true there, since it reads neither. A missing variable reads as empty text, like a missing header, and `env has <name>` is a condition that tells missing apart from empty:

```
if env has port then open port get port from env
else open port 8080
```

`set <slot> to get <name> from env` stores a variable in a text slot, by the same rule as `print` (3.4); literal text such as `get milk` needs single quotes. A variable is always text, so storing one in a number slot converts it with `from`: `set $port from get port from env`.

### 3.18 Databases

`connect to sqlite <path>` opens an SQLite database file, and `connect to postgres <connection string>` connects to a PostgreSQL server. Either can take its target from the environment, as in `connect to sqlite get DATABASE_URL from env`. A program is connected to one database at a time.

**Connections.** A second `connect` waits for any queries in progress, closes the current connection and opens the new one. A connection that fails stops the program like other run-time failures: `app.fest, line 1: can't connect to PostgreSQL at localhost: connection refused.` SQLite creates a missing database file, but never a missing folder, and its path follows the rules of 3.8; a file that is no database fails when it connects: `app.fest, line 1: can't open the SQLite database at notes.txt: file is not a database.` A query with no `connect` before it on every path is a compile error, by the same tracking as definite assignment; where that can't be known, it fails while running: `app.fest, line 2: no database is connected: "connect" comes before a query.` The connection closes when the program ends, and `disconnect` closes it early.

**Connection strings.** PostgreSQL's connection string takes either of the forms PostgreSQL's own client takes: an address, `postgres://user:password@host:5432/database`, where `postgresql://` works as well, `%` escapes stand for characters an address can't hold, and settings may follow a `?`; or words, `host=localhost port=5432 user=app password=secret dbname=shop`, where a value with spaces goes in single quotes. What is left out takes the client's defaults: the local socket in `/var/run/postgresql` for the host, 5432 for the port, the `USER` environment variable for the user, and the user's name for the database. A host that starts with `/` is the folder of a local socket. The words are `host`, `port`, `user`, `password`, `dbname`, `sslmode` and `sslrootcert`; `application_name`, `connect_timeout`, `options` and `target_session_attrs` are accepted and not used, and any other word fails when the program connects, as a string in neither form does: `can't connect to PostgreSQL: the connection string has a word Festina doesn't know.` The password is proved to the server by SCRAM-SHA-256, or sent as the server asks, as an MD5 digest or as it is. A server that refuses gives its reason: `can't connect to PostgreSQL at localhost: password authentication failed for user "app".`

**Pools.** PostgreSQL keeps a pool of connections to the one database. Each context that queries borrows a connection and returns it, so requests can query in parallel. The pool holds 10 connections unless `connect to postgres <connection string> with <number> connections` says otherwise, and when all are busy, the next query waits on the event loop without holding up a thread. A pool holds from 1 to 1000 connections; a number outside that, or what is no number, is a compile error: `a pool holds from 1 to 1000 connections, as in "with 20 connections".` Text that itself ends in `with <number> connections` goes in single quotes with the pool's size after it. SQLite uses one connection, and queries take turns, since SQLite allows only one writer at a time.

**Failures and changed rows.** A failed query stops the program like other run-time failures, passing on the database's own message: `app.fest, line 4: query failed: no such table: userz.` `changed rows` gives, as an integer, how many rows the most recent query in the current context changed, and works anywhere a number can go; each request or non-blocking block sees its own count. A query that only reads leaves it at 0. For the ID of a new row, use SQL's `returning` clause, which SQLite and PostgreSQL both support.

```
query update users set active = false where last_seen < '2025-01-01'
print changed rows
set $new from query insert into users (name) values ($name) returning id
print id of index 1 of $new
```

`query <sql>` runs one SQL statement against that database; the SQL runs to the end of the line. A query can stand alone, or give its rows to `set … from` and `index … of`:

```
connect to sqlite /data/app.db
query update users set name = $name where id = 1
set $first_user from index 1 of query select * from users limit 1
set $users from query select * from users
set $first_user to index 1 of $users
```

A query gives a group of things, one thing per row (3.19), and `index 1 of` picks the first. The group it goes into is emptied first, so a loop can't be going over it.

**One statement.** A query runs one SQL statement. A `;` or an SQL comment may follow it, and a second statement fails while running: `query failed: a query runs one statement, and this SQL has more than one.`

**Rows.** Each column becomes a property under the column's own name, so `select count(*) as total from users` gives a property the program can read as `total`, while a column with no such name, like `count(*)` itself, is kept and written as JSON but can't be read by name (3.19). A whole number becomes an integer, a number with a fraction a decimal, and text stays text. A column that is null is left out, as a null is when JSON is read (3.21), so the property reads as missing. SQLite has no booleans: `true` and `false` go in as 1 and 0 and come back as integers. PostgreSQL gives each column a type, and that decides: `smallint`, `integer`, `bigint` and `oid` columns become integers; `real`, `double precision` and `numeric` become decimals, except a `numeric` that is no number Festina holds, such as `NaN`, which stays text; `boolean` becomes a boolean; and every other type, a date or JSON among them, is text as PostgreSQL writes it. A column of bytes that are no text fails: `query failed: column "photo" holds bytes that are no text, which can't be read yet.` Inside `without blocking`, `query` uses its non-blocking form, so a slow query never holds up the rest of the program.

**Libraries and encryption.** SQLite's own library is in the SQLite kit, and PostgreSQL uses a client in the PostgreSQL kit (3.27), so programs still need nothing installed. The SQLite kit is built from SQLite's static library, `libsqlite3.a`, so building Festina needs that library and running a program does not. The PostgreSQL client encrypts with the Mbed TLS library, in the TLS kit.

- **Remote servers.** A connection to a server off the local machine must be encrypted, and the server's certificate is checked against the system's trusted roots and the host name, as PostgreSQL's strictest setting, `sslmode=verify-full`, does. PostgreSQL's own client defaults to `prefer`, which quietly falls back to no encryption; Festina does not.
- **Local servers.** For `localhost`, `127.0.0.1`, `::1` or a local socket, the connection is encrypted when the server offers it and plain otherwise, since the data never leaves the machine. Its certificate is not checked, since a local server's is usually one it made for itself, unless the connection string names `sslrootcert`. A local socket is never encrypted.
- **Connection string.** `sslmode` and `sslrootcert` in the connection string work as they do in PostgreSQL's own client, so a managed database with its own certificate authority can add `sslrootcert=/path/to/ca.pem`. `disable` never encrypts; `allow` and `prefer` encrypt when the server offers, without checking its certificate; `require` always encrypts, and checks the certificate's authority only when `sslrootcert` is given; `verify-ca` checks that an authority signed it and that it is in date; `verify-full` checks the host name as well. `sslrootcert` with no `sslmode` means `verify-full`, on any server, and `sslrootcert=system` names the system's trusted roots. Another word after `sslmode=` fails when the program connects: `sslmode=sometimes is no mode; the modes are disable, allow, prefer, require, verify-ca and verify-full.`
- **Trusted roots.** The system's trusted roots are the PEM file the system keeps, or the file the environment variable `SSL_CERT_FILE` names. `festina doctor` says which it found (7).
- **Failures.** An untrusted certificate, or a host name that doesn't match it, stops the program when it connects, like other connection failures, and says which: `can't connect to PostgreSQL at db.example.com: its certificate isn't signed by an authority this machine trusts.`, `… its certificate is for another host.`, `… its certificate has expired.` or `… its certificate isn't valid yet.`

A remote connection without encryption fails while running unless the program runs with `--allow-unencrypted-postgres`. When the server doesn't offer encryption:

```
app.fest, line 2: db.example.com does not offer an encrypted connection; run with --allow-unencrypted-postgres to connect without one.
```

When the connection string asks for `sslmode=disable`: `sslmode=disable leaves the connection to db.example.com unencrypted; run with --allow-unencrypted-postgres to allow that.` With the flag, a server that does offer encryption is still encrypted and still checked. A string that asks for encryption is never served without it, flag or no flag: `can't connect to PostgreSQL at db.example.com: the server doesn't offer an encrypted connection, which sslmode=require asks for.`


**Values in queries.** Each `$name` in a query becomes a bound parameter. The transpiler replaces it with a placeholder (`?` for SQLite; `$1`, `$2` and so on for PostgreSQL) and sends the value separately, so the database never reads a value as SQL: a name such as `'; drop table users; --` is stored as plain text. A `$name` can only stand where SQL expects a value, not as a table or column name; anywhere else, the query fails when it runs. Integers, decimals, text and booleans reach the database as their matching types, and `$$` stands for one literal `$`. A thing, a group or a file is no value for a query, which is a compile error: `a query's values are text, numbers and booleans, but $user is a thing.` A `$name` inside an SQL string or an SQL comment is still a value of the query, and no place for one, so the query fails: `query failed: a value can only stand where SQL expects a value.` PostgreSQL takes an integer as `bigint`, a decimal as `double precision`, a boolean as `boolean`, and text as whatever type the SQL needs where it stands, so text can fill a date column. Where the SQL needs no type at all, as in `select $name is null`, PostgreSQL can't tell what the text is, and the SQL says so with a cast such as `::text`: `query failed: could not determine data type of parameter $1. Give the value a type in the SQL, as in ::text.`

**In .festl** a query keeps its SQL on the one line, with each value as a read between braces and a literal brace doubled, as a block quote has them (3.4): `query update users set name = {get memory 1 as text} where id = 1`. `changed rows` is read with `set memory 2 to changed rows`.

**Unsafe queries.** `unsafe query <sql>` pastes each `$name`'s value into the SQL exactly as it is, with no quoting or escaping, so a value can be a table or column name: `unsafe query delete from $table`. Because a value can then change what the query does, use it only with values the program controls. `unsafe query` works anywhere `query` does. A number is pasted as `print` would show it, and a boolean as `true` or `false`.

### 3.19 Things and groups

`a thing` holds named properties, each with its own value, much like a JavaScript object; every database row is a thing. `a group` holds values in order, much like an array; every query result is a group of things.

```
assign $users as a group
assign $first_user as a thing
set $users from query select * from users
set $first_user from index 1 of $users
```

An untyped slot whose first value is a query becomes a group, and one whose first value is `index … of` or a request becomes a thing. `index` counts from 1. Past the end it gives an empty thing, and the condition `$first_user is empty` tells you there was no row. Printing a thing or a group writes it as JSON on one line (3.7). `free` releases a group's memory.

**Ownership.** A group owns the things in it. `set $first_user from index 1 of $users` makes `$first_user` refer to the group's thing rather than a copy, so setting a property through the slot changes the thing in the group. That lasts only while the group exists: freeing or clearing `$users` frees `$first_user` with it, so reading `$first_user` afterwards without assigning it again is a compile error, as is reading any freed group or thing. To keep a thing after its group is freed, extract it, so the group no longer owns it. Freeing the slot on its own lets go of the thing without taking it out of the group.

The thing the slot held before is let go. A slot that may show a group's thing on one path and its own thing on another is treated as showing the group's, so it is freed with the group either way.

**Extracting.** `extract index <number> of <group> to <slot>` takes a thing out of its group and into the slot, which is a thing, so it outlives the group; the items after it move up one place. A place the group doesn't have fails while running:

```
extract index 1 of $people to $first
free $people
print name of $first
```

**Properties.** `name of $user` reads a property anywhere a value can go, and `set name of $user to Bob` or `set name of $user from $n` sets one; because the word after `set` is not `$` or `memory`, it names a property. Property names are one word and ignore case. A name is made of letters, digits, `_` and `-`, starts with a letter or `_`, and is 255 bytes at most. It can't be one of the words a condition or a read is built from: `and`, `equals`, `does`, `greater`, `less`, `has`, `of`, `as`, `to`, `from` and `memory`. A thing keeps a name as it was first written, which is how it prints.

```
print name of $user
if name of $user equals 'Bob' then print Found
set name of $user to Robert
```

Each property carries its own type, like a JavaScript object, which makes properties the one place Festina checks a type while running. A property takes the type of what it is given: `set age of $user to 42` makes an integer, `to 2.5` a decimal, `to true` a boolean and any other literal text, so `to '42'` is text; `from $slot` takes the slot's type. Setting a property again replaces it, type and all. A property holds text, a number or a boolean, or a thing or a group (see Nesting).

Reading one into a typed slot goes through the conversion table and fails while running if it cannot convert, so a slot that receives a property needs a declared type. A property of the slot's own type is taken as it is; an integer and a decimal convert as numbers do; anything else converts as its text would, so the text `42` goes into an integer slot and `Bob` fails with `can't convert 'Bob' to an integer.` Where no type is asked for, as in `print` or in a group of text, a property is read as text. A missing property reads as empty, and the condition `$user has name` tests for one; `$user is empty` holds when the thing has no properties at all.

In a condition, a property is read as the type of what it is compared with, and two properties compare as text. Against a number the property's own type counts: two integers compare exactly, and anything else as decimals, so `height of $user less than 2` holds for 1.85. Text is read as the number it spells, and text that spells none fails while running, as does a missing property, which is empty text.

```
if age of $user greater than 40 and admin of $user equals true then print Old admin
if $user has email then print email of $user
```

A property named `count` is read like any other; `count of` a group is the group's count, and the slot's type tells them apart.

**Nesting.** A property can hold a thing or a group, and a group can hold things or groups, so data read from JSON keeps its shape: `city of address of $user` reads a property of a property (3.21), and `set city of address of $user to Lyon` sets one. A name on the way that is missing makes the whole read missing, so it reads as empty; one that holds anything but a thing fails while running, and so does setting through a name that is missing.

```
assign $address as a thing
set $address from address of $user
set home of $user from $address
assign $tags as a group of text
set $tags from tags of $user
set tags of $user from $tags
```

`set <thing> from <name> of <thing>` makes the slot show the thing the property holds, as `index … of` does for a group's thing, and a missing property gives an empty thing. `set <group> from <name> of <thing>` fills the group with a copy of the group the property holds, which must hold the type the slot's group does; whole numbers go into a group of decimals, and a missing property leaves the group empty. A property that holds text is read as JSON in both. Going the other way, `set <name> of <thing> from <slot>` makes the property hold the slot's thing, which the slot still shows, or a copy of the slot's group. A thing can't come to hold itself, directly or through what it holds; that fails while running. A property that holds a thing or a group has no text of its own, so reading it where text or a number is wanted fails while running.

From a database, integer columns become integers, real and numeric columns become decimals, booleans stay booleans, and every other type, dates included, becomes text. A NULL leaves the property missing.

**Looping over a group.** `for each <type> in <group> do <statement>`, or `do start` … `end`, runs once per item, in order. The type is the one the group holds. Over a group of plain values, `this` reads the current item and `this index` its position, counting from 1. `this` and `this index` can be read anywhere a slot can, and they exist only inside the loop. `this` is the loop's own copy of the item, so setting it changes the copy and not the group.

```
for each text in $names do start
    print this index
    print this
end
```

Over a group of things, `this <property>` reads the current thing's property, the way `the` reads the current request inside `on request`.

```
assign $user_index as an integer
for each thing in $group do start find_user
    if this id equals 2 then start
        set $user_index to this index
        stop loop find_user
    end
end find_user
extract index $user_index of $group to $user
free $group
```

`stop loop <label>` leaves the labeled loop at once, and a bare `stop loop` leaves the innermost one (3.12). In nested loops, `this` means the innermost loop's item, and `this index` always means the position. Changing a group while looping over it, such as adding to it, removing from it, extracting from it, freeing it or clearing it, is a compile error, so find the position inside the loop and change the group afterwards. That holds for a non-blocking block inside the loop too. The loop reads the group afresh each time round, so an item that another context adds while the loop waits is reached as well. Each time round, the loop gives `this` and `this index` their values, so a non-blocking block that reads them shares them with the loop, under the rules for sharing (3.15). A slot set only inside a loop might never be set, so definite assignment needs it assigned before the loop, as `$user_index` is here.

**Building groups.** `assign $names as a group` starts an empty group, and `assign $user as a thing` a thing with no properties; these are their default values. `add <value> to <group>` puts an item at the end. `add` also does arithmetic, but the transpiler knows each slot's type, so `add 1 to $count` adds and `add Bob to $names` appends. `remove index <number> of <group>` deletes and frees an item, and the items after it move up; the number counts from 1 and is a whole number or an integer slot, and a place the group doesn't have fails while running. `count of <group>` gives the number of items anywhere a number can go. A group takes its items one at a time, so `set` can't give a group a value.

```
assign $names as a group
add Ann to $names
add Bob to $names
print count of $names
remove index 1 of $names
```

Adding text or a number copies the value. Adding a thing moves it into the group, which owns it from then on, and the slot keeps referring to it there. It follows the thing rather than its position, so removing other items never changes what it points to, and `position of <thing> in <group>` gives its current index, or 0 when the thing is not in the group. To use the slot for another thing, free it and assign it again; the group keeps the first one. Adding the same thing twice gives it two places in the group.

```
add $user to $users
print name of $user
print position of $user in $users
```

As with `index … of`, reading `$user` after `$users` is freed is a compile error, and `extract` takes the thing back out.

**Item types.** A group holds one type, set by its first item or declared with `assign $names as a group of text`; adding another type is a compile error, and a query always gives a group of things. The type after `of` is `text`, `integers`, `decimals`, `booleans`, `things` or `groups`, and the singular works too. What `add` takes is a slot of the group's type or a literal: a whole number can go into a group of decimals, and any literal is text to a group of text, so `add 42 to $names` adds the text `42`. A group of plain values prints as a JSON array of them, such as `["Ann","Bob"]` (3.7). The word after `each` names the item type and must match the group's, so `this` always has a known type: for things, `this <property>` reads a property, and for other types `this` alone is the value.

```
for each text in $names do print this
for each integer in $scores do add this to $total
for each thing in $users do print this name
```

### 3.20 Random values

`get random …` makes a value from the operating system's secure random source. Like `get … from env`, it works anywhere a value can be read, in .fest and .festl.

```
set $code to get random text of 8 characters
set $id to get random uuid
set $key to get random uuid7
set $roll to get random number between 1 and 300
set $chance to get random decimal between 0 and 1
print get random number between 1 and 6
```

- `get random text of N characters` gives text N characters long, drawn from the 62 letters and digits (A–Z, a–z and 0–9). These are safe in URLs, file names, headers, SQL and JSON without escaping. `of 1 character` also works. N is a whole number or an integer slot; 0 gives empty text, and a negative N fails while running, `random text can't have -3 characters.`, or is a compile error with the same words when it is written out.
- `get random uuid` gives a version 4 UUID: 122 random bits, as 36 characters of lowercase text with hyphens. It reveals nothing about when or where it was made.
- `get random uuid7` gives a version 7 UUID in the same form. It starts with the time it was made, in milliseconds, followed by 74 random bits, so later ones sort after earlier ones; within one program, ones made in the same millisecond still come out in order. That makes it a good database key, because new rows go at the end of the index instead of scattering across it. Anyone holding one can see when it was made, so use version 4 where that matters.
- `get random number between A and B` gives a number between A and B. When both are whole numbers, the result is a whole number and both ends can come up, so between 1 and 6 works like a die. When either is a decimal, the result is a decimal from A up to, but not including, B. A and B are numbers written out or number slots, and nothing else: `a random value takes numbers, but $name is text.` If A is greater than B, the pick fails while running, `a random number runs from the lower bound to the higher, and 6 is greater than 1.`, and when both are written out that is a compile error with the same words. A and B may be the same number, which is then the only one that can come up. The `and` after `between` belongs to it, so `if get random number between 1 and 6 equals 6 and $lucky equals true then …` reads as two comparisons.
- `get random decimal between A and B` always gives a decimal from A up to, but not including, B, even when both bounds are whole numbers. `get random decimal between 0 and 1` gives values such as 0.4172…, where `get random number between 0 and 1` would give only 0 or 1. When A and B are the same, the result is that number.

**Types.** Random text and both kinds of UUID are text. A random number is an integer or a decimal as described above, and a slot with no type takes that type from it. `set … to` needs a slot of the value's type, where a whole number also fits a decimal slot: `$code is text but received an integer.` `set … from` converts, so `set $label from get random number between 100 and 999` makes text of the number. In a condition a random number compares as a number, with a number, a number slot or a property. Where text is read, as by `print`, `respond with`, a header, a group of text or `open port`, a random number is its text. A random number can't yet go straight into a property that holds a number, a group of numbers, or `add`, `subtract`, `multiply` and `divide`: `a random number can't go straight into arithmetic yet: set a slot to it first.` A slot that bounds a random value is read by it, so the lock rules of 3.15 apply to that slot. A failure in a random value is caught by an attempt like any other (3.22).

**Length.** Each character carries about 6 bits, so 8 characters give about 48 bits, which is fine for a short code a person types in. Anything that guards an account, such as a session token, a password reset link or an API key, should use at least 22 characters, about 128 bits.

**Source.** `libfestrt` asks the operating system for random bytes: `getrandom` on Linux, `arc4random_buf` on macOS and the BSDs, and `BCryptGenRandom` on Windows. These come with each system, so nothing new is linked. There is no weaker fallback: if the system source fails, the program stops rather than make guessable values. Bytes are turned into characters and numbers by rejection sampling, so every character and every number in range is equally likely. There is no seed, so a run can't be repeated with the same values. The runtime takes the system's bytes a few hundred at a time and wipes each as it is used. A version 7 UUID made in the same millisecond as the one before, or after the clock has gone back, is the one before plus a random step of up to 32 bits, which keeps the order without making the next one guessable.

### 3.21 HTTP requests

Programs can send HTTP and HTTPS requests to other servers. Requests belong to the http kit, and HTTPS uses the Mbed TLS library in the tls kit (3.27).

`request <method> <address>` sends one request. Like `query`, it can stand alone, or give its reply to `set … from`:

```
request delete https://api.example.com/users/$id
set $reply from request get https://api.example.com/users/$id
set $reply from request post https://api.example.com/users with $body
set $reply from request get https://api.example.com/me with headers $headers
set $reply from request put https://api.example.com/users/$id with $body and headers $headers
```

- **Method.** The word after `request` is the method: get, post, put, patch, delete, head or options. Like other Festina words, it ignores case.
- **Address.** It starts with `http://` or `https://`, which decides whether the request is encrypted, and runs to the next space, so it holds none. It can also be one text slot or `get … from env`, as in `request get $url`. An address has a host, which is a name or an IP address (an IPv6 address in brackets), then optionally a port, a path and a query. What follows a `#` is not sent. An address with a name and password before the host (`user:secret@host`) is refused, and so is a host with letters outside ASCII.
- **Values in the address.** A `$name` inside a written address is filled in and percent-encoded, so a value holding spaces, `&`, `?` or `/` can't change the address. This is the same protection `query` gets from bound parameters. Only letters, digits, `-`, `.`, `_` and `~` stay as they are. The value is text, a number or a boolean. When the whole address is one slot or comes from the environment, it is used as it is. A written address starts with `http://` or `https://` itself, so no value decides where the request goes.
- **Body.** `with $body` sends a text slot as the body, or a thing or group as JSON (see JSON below).
- **Headers.** `with headers $headers` takes a thing: each property is one header, named by the property, and its value is text, a number or a boolean.
- **Options.** What follows `with` is a body, `headers` and a thing, and `timeout` and a number of seconds, each at most once, in any order, joined with `and`: `with $body and headers $headers and timeout 5 seconds`.
- **Non-blocking.** Inside `without blocking`, a request handler, a route or an `on error` block, the context waits for the reply while the other contexts go on, so a request handler can call another server without holding up other requests. The main program itself waits where it stands.

**What is sent.** Each request goes on a connection of its own, as HTTP/1.1, with these headers unless the program's headers name them: `host`, `user-agent: festina`, `accept: */*`, and with a body `content-type`, which is `application/json` for a thing or group and `text/plain; charset=utf-8` for text. `content-length` and `connection: close` are the request's own: a property with either name, or `transfer-encoding`, is not sent. Post, put and patch say `content-length: 0` when they have no body.

**Replies.** The reply is a thing with four properties. `status of $reply` is the status code as an integer, `body of $reply` is the body as text, and `error of $reply` is empty text. `header of $reply` is a thing with one text property for each header, named in small letters; a header that arrives more than once has its values joined with a comma and a space. `<name> header of $reply` reads one header, such as `content-type header of $reply`, and is the same read as `<name> of header of $reply`; header names ignore case, and a missing header reads as empty text. Setting a slot from a request replaces the thing the slot held. A slot with no type yet becomes a thing.

```
assign $reply as a thing
set $reply from request get https://api.example.com/users/$id
if status of $reply equals 200 then print body of $reply
else print error of $reply
```

A reply to `head`, and one with status 204 or 304, has no body. Replies in the 100s other than 101 are passed over, and the reply is the one that follows. A body may be up to 1 GB.

**Failures.** A reply with an error status, such as 404 or 500, is still a reply, and the program checks `status of` itself. When there is no reply at all, the status is 0, the body is empty, `header of` has no properties, and `error of $reply` says why:

| Why | `error of $reply` |
|---|---|
| The address is none a request can go to | `"ftp://example.com" isn't an address a request can go to` |
| The host's name isn't known | `could not find api.example.com` |
| Nothing answers there | `could not connect to api.example.com` |
| Its certificate is refused | `api.example.com's certificate isn't signed by an authority this machine trusts`, `… is for another host`, `… has expired`, `… isn't valid yet` |
| TLS can't be set up for another reason | `could not connect to api.example.com: ` and the reason |
| The time runs out | `no reply from api.example.com within 30 seconds` |
| The connection ends early, or what arrives isn't HTTP | `api.example.com didn't send a whole reply` |
| The body is larger than 1 GB | `api.example.com's reply is larger than 1 GB` |
| More than 10 redirects | `api.example.com redirected more than 10 times` |
| A redirect leads nowhere | `api.example.com redirected to an address a request can't go to` |
| A header can't be sent | `a header can't be named "two words"`, `the x-note header's value has a line break in it`, `a header is text, a number or a boolean, and the x-note header is a thing` |
| The timeout is out of range | `a request waits from 1 to 86400 seconds, and this one was given 0` |

A request whose reply isn't stored has nothing to check, so that kind of failure fails the program, as a failed `query` does, and `attempt` and `on error` see it: `app.fest, line 4: request failed: could not connect to api.example.com.` A reply with any status is not a failure.

**Certificates.** An `https` address is always checked in full: the certificate must be signed by an authority the machine trusts (3.27) and be for the host in the address. No option turns the check off.

**Timeouts and redirects.** A request waits up to 30 seconds by default, counted from when it starts to when its whole reply has arrived, redirects included. `with timeout N seconds` sets its own limit, from 1 to 86400; N is a whole number or an integer slot, and `second` may be written for `seconds`. Looking up the host's name is not cut short by the limit. Redirects (301, 302, 303, 307 and 308 with a `location` header) are followed automatically, up to 10. A 303 turns the request into a `get` with no body, unless it was a `head`; so do 301 and 302 when the request was a `post`; otherwise the method and body stay. A redirect from `https` to `http` is never followed: the redirect itself is the reply, with its status and `location header of`. Headers from `with headers` are dropped when a redirect leads to a different host or port, so credentials aren't sent somewhere new.

**In .festl** a request keeps its address in place, with each value as a read between braces and a literal brace doubled, as a query has them (3.18), and reads its other values as .festl reads any: `set memory 1 from request post https://api.example.com/users/{get memory 2 as an integer} with get memory 3 as a thing and headers get memory 4 as a thing and timeout 5 seconds`. A header of a reply is read as the property it is: `get content-type of header of memory 1 as text`.

**JSON.** `from` converts between text and things or groups as JSON, so a reply body becomes data in one line, and data becomes a body:

```
assign $user as a thing
set $user from body of $reply
print city of address of $user

assign $users as a group of things
set $users from body of $reply

set $reply from request post https://api.example.com/users with $user
```

- **Mapping.** An object becomes a thing and an array becomes a group. A string becomes text, and `true` and `false` become booleans. A number becomes an integer when it is whole and fits in 64 bits, and a decimal otherwise. Things and groups nest, so `city of address of $user` works.
- **Which text.** The text after `from` is a text slot, a property, a value from the request or the environment such as `the body`, or JSON written on the line. A thing is read from an object and a group from an array; the other way round fails.
- **null.** Festina has no null, so a null property is left out and reads as empty, like any missing property. A null inside an array fails, since a group has no gaps.
- **Failures.** A group holds one type, so an array of mixed types fails to convert, and so does text that isn't JSON. Both stop the program, like other failed conversions, and the message says what is wrong and where: `can't read this text as JSON: a list holds a whole number among text, and a group holds one type, at character 31.` An array read into a group slot must hold the type the group was assigned with. Whole numbers and numbers with a fraction in one array are not mixed types: the array becomes a group of decimals. JSON nested more than 200 deep fails.
- **Sending.** A thing or group given to `with` or to `respond with` goes out as JSON, with `content-type: application/json` unless that header was set. Converting one to text with `from` writes the same JSON, with properties in the order they were first set.
- **Key case.** JSON keys keep their spelling, but reading ignores case, as everywhere in Festina, so `name of $user` finds `Name`. When two keys differ only in case, reading either fails, and the message names both. The same key twice keeps the later value.
- **Keys that are no property names.** A key can be any text, such as `first name` or `and`. It is kept and written back out, but a program can only read the keys that are names a property can have (3.19).

### 3.22 Error handling

`attempt` runs statements that might fail without stopping the program, much like try and catch in other languages. If a run-time failure happens inside, the rest of the attempt is skipped and the program carries on after it, and `if attempt failed` checks whether that happened:

```
attempt start
    set $count from get count from env
    set $rows from query select * from orders
end
if attempt failed then print 'Could not load orders'
```

An attempt closes with `end`, like every other `start` block, and can carry a label: `attempt start load` … `end load`. A single statement can be attempted on one line, the same way `without blocking` takes one:

```
attempt set $port from get port from env
if attempt failed then set $port to 8080
```

**Checking an attempt.** `if attempt failed` checks the most recent attempt before it in the same context, and `if attempt load failed` checks the one labeled `load`. A failed attempt's details are its properties, read with `of`:

```
attempt start load
    set $rows from query select * from orders
end load
if attempt load failed then start
    print message of attempt load
    print line of attempt load
end
```

- `message of attempt` is what went wrong, as text, such as `query failed: no such table: orders`: the same text that would have been printed had the program stopped.
- `line of attempt` is the line number in the .fest file where the failure happened, as an integer.

Without a label, `of attempt` and `attempt failed` read the last attempt to have ended above the line in the same context: after an attempt that holds another, that is the outer one. A labeled attempt is read by its label from anywhere below its `end` in its own context; two attempts can't share a label. After a success, and for an attempt the program passed over, the message is empty and the line is 0, and an attempt inside a loop starts afresh each time round. Checking or reading an attempt when none ends above the line, naming a label no attempt carries, or reading an attempt from another context or from inside itself is a compile error: `no attempt ends above this line in the same context.`, `no attempt labeled "load" starts above this line.`, `the attempt "load" is in another context, and only its own can read it.`, `the attempt "load" has not ended here, so there is nothing to read yet.`

The message and the line are read by `print message of attempt` and `print line of attempt`, and into a slot by `set $problem to message of attempt` and `set $n to line of attempt`. Run from a .fnb file, which keeps no lines, the line is the instruction's number, as it is in a failure's own message (7).

**What an attempt catches.**

- **Every run-time failure in its own context:** failed conversions, queries and connects, file errors, bad JSON and requests that get no reply. When attempts are nested, the innermost one catches the failure.
- **Not failures in non-blocking blocks.** A `without blocking` block started inside an attempt runs in its own context, so its failures don't reach that attempt. To catch them, put the attempt inside the block.
- **No rollback.** Whatever ran before the failure stays done: slots set, files written, rows changed. A slot whose `set` failed keeps what it held, except that a number being converted or computed may be left as 0.
- **Locks are released.** A lock the context took inside a failed attempt is given back where the attempt ends, so nothing stays locked.
- **Slots.** An attempt can stop at any of its statements, so a slot it assigns or frees is, after it, assigned on some paths only (3.9): it can't be read, freed or assigned again. The exception is the slot an attempt uses for itself: one that is unassigned before the attempt and unassigned again at its `end`. Whatever such a slot holds when the attempt fails is freed there, so an attempt can `assign` what it needs and `free` it, and the name is free after it either way. A slot that should outlive the attempt is assigned before it.
- **Left through its end.** `stop loop` can't leave an attempt for a loop around it: `"stop loop" can't leave an attempt: an attempt is left through its end.` A loop inside the attempt can be stopped as usual.
- **Running out of memory, and things nested too deeply, still stop the program.** Nothing can be relied on after them.
- **No `respond` inside an attempt.** A failure after `respond` would break the one-response rule, so `respond` comes after the attempt, and putting it inside is a compile error:

```
attempt set $user from query select * from users where id = $id
if attempt failed then respond with status 500
else respond with $user
```

**Uncaught failures.** `on error` runs when a failure isn't caught by any attempt. When a program has one, a failure no longer stops it: the work that failed ends, and everything else carries on. Inside the block, `the` reads the failure's details, the way it reads a request's inside `on request`:

```
on error start
    print the line
    print the message
end
```

Inside `on error`, `the message` and `the line` give the uncaught failure's details, the same ones `message of attempt` and `line of attempt` give for an attempt. Like every property read with `the`, both are text (3.16), so the line goes into a number with `set $n from the line`. They belong to the run of the block that was started for the failure, so they are read in the block itself and not in a non-blocking block inside it: `"the message" and "the line" are a failure's, and can only be read inside "on error", outside any block inside it.`

A program has at most one `on error` block, at the top level like `on request`, and each uncaught failure runs it once, in its own context. It takes failures from the line it ends on: one that happens above it stops the program as before, so the block goes at the top. Several runs can be going at once, so a slot the block shares with the rest of the program is locked, as in `on request` (3.15). A failure inside `on error` itself stops the program, unless an attempt inside the block catches it. Without `on error`, an uncaught failure stops the program, as before (7).

**After an uncaught failure.** With `on error`, the work that failed ends and the rest carries on:

- **In a request handler,** the client gets status 500 right away, with an empty body, and the server keeps handling other requests. A route's block is the same. A failure after the response has been sent leaves that response as it was.
- **In a non-blocking block,** that block ends, and the locks it holds are given back. A `wait for` on it then fails in the waiting context, with the block's message after `the block this line waited for failed: `, as in `the block this line waited for failed: query failed: no such table: orders.`, and `attempt wait for load` can catch that, so a waiting block never carries on with half-loaded data. A block nobody waits for just ends.
- **In the main program,** the rest of it is skipped, while open ports and running blocks carry on. When nothing is left, the program ends with exit code 1, so scripts and CI still see that something went wrong.
- **Messages.** With `on error`, Festina prints nothing itself; the block decides what to log. Without it, the first uncaught failure prints its message and stops the program (7).

Wherever this spec says a failure stops the program, it means unless an attempt catches it or `on error` handles it.

### 3.23 Tasks

A task is a named block of statements that can be run from anywhere in the program, much like a function in other languages. `define task <name> start` … `end` defines one, and `run <name>` runs it:

```
define task 'greet user' start
    print block quote
    Hello, $this!
    end quote
end

run 'greet user' with $name
run 'greet user'
```

- **Names.** A task's name goes in single quotes when it has a space, and needs none otherwise: `define task greet start`, `run greet`.
- **The argument.** `run <name> with <value>` hands the task one value, which the task reads as `this`. `run <name>` hands it nothing.
- **Several values.** A task takes one argument, so several values travel as the properties of one thing (3.19).

**Giving a value back.** `give back <value>` ends the task and hands a value to the line that ran it, reading its value the way `print` does. `set <slot> from run <name>` stores it, as `set … from query` stores rows:

```
define task double start
    assign $result as a number
    set $result to this
    multiply $result by 2
    give back $result
end

assign $answer as a number
set $answer from run double with 21
```

- **Type.** A task's result has one type: every `give back` in it must give the same type, and that type is checked against the slot that receives it, converting as `from` does (3.4).
- **Tasks that give nothing back** are run on a line of their own. `set … from run` on one is a compile error.
- **A result nobody stores** is dropped: `run double with 21` on its own line is allowed.
- `give back` only works inside a task.

**`this` in a task.**

- **One type.** Every `run` of a task hands over the same type, and that is the type of `this` inside it. `run double with 21` beside `run double with Bob` is a compile error.
- **All or none.** Every `run` of one task hands over a value, or none does. In a task that is run without `with`, reading `this` is a compile error.
- **Inside a `for each` loop,** `this` is the loop's current item, as everywhere else (3.19), and the task's argument is hidden. A task that needs both copies its argument into a slot before the loop:

```
define task 'print all' start
    assign $list as a group of text
    set $list to this
    for each text in $list do print this
end
```

**A task's slots.**

- **A slot the task assigns is its own.** Each run of the task gets a fresh one, which lives for that run and is freed when the run ends, so two runs at the same time, such as two requests, never share it and it needs no lock. This holds for the whole task, even on lines above the `assign`, and even when the program has a slot of the same name.
- **A slot the task doesn't assign is the program's.** The task reads and changes it directly. The transpiler checks at every `run` line that each program slot the task uses is assigned there, and the lock rules of 3.15 apply to it when it is shared between contexts that can run at the same time.

```
assign $site_name as text
set $site_name to Archtelos

define task 'load user' start
    assign $rows as a group of things
    set $rows from query select * from users where id = $this
    print $site_name
    give back $rows
end
```

Here `$rows` belongs to each run, and `$site_name` is the program's.

**Defining and running.**

- **At the top level only.** A `define task` can't sit inside an `if`, a loop, a request handler, an attempt or another task.
- **Any order.** A task can be run on a line above its definition.
- **Names** are unique and ignore case. Tasks and patterns have separate names, so one of each can be called `user`.
- **A task can run itself,** since each run has its own slots. A task that runs itself more than 10,000 deep fails while running with `task 'count down' ran itself too deeply.`, which an attempt can catch.
- **`without blocking run …`** works, like any other statement.
- **Failures pass through.** A failure inside a task is a failure of the `run` line, so `attempt run 'load user' with 5` catches it (3.22).
- **No `respond` inside a task.** It is a compile error, as inside an attempt, so the one-response check never has to follow a task; the task gives a value back and the handler responds.

### 3.24 Patterns

A pattern describes the shape of a piece of text, in words, so text can be searched without a regular expression. `define pattern <name>` names one, with its parts joined by `then`:

```
define pattern 'product code' 3 digits then 3 alphanumerics then end
set $results from search for 'product code' in $page
```

- **Names** follow the rule for task names.
- **Parts.** Each part is a count and a kind of character, quoted text, or a place:

| Part | Matches | In FNB |
| --- | --- | --- |
| `digits` | 0 to 9 | `[0-9]` |
| `letters` | Any letter, upper or lower case, accented ones included | `\p{L}` |
| `alphanumerics` | Letters or digits | `[\p{L}0-9]` |
| `spaces` | Spaces and tabs | `[ \t]` |
| `characters` | Anything except a line break | `[^\n]` |
| Quoted text, such as `'-'` or `'ID:'` | Exactly that text | The text, escaped |
| `3 digits` | Exactly three | `{3}` |
| `2 to 4 digits` | A range | `{2,4}` |
| `1 or more digits` | At least that many | `{1,}` |
| `any number of spaces` | None or more | `*` |
| `optional '-'`, `optional 3 digits` | The part, or nothing | `(?:…)?` |
| `start`, as the first part | The text must begin here | `^` |
| `end`, as the last part | The text must stop here | `$` |

A count of 1 takes the singular: `1 digit`, `1 letter`. A phone number reads:

```
define pattern phone 3 digits then optional '-' then 3 digits then optional '-' then 4 digits
```

- **In FNB,** a pattern is stored as a regular expression in the small subset the table's last column shows, so the phone number above is `[0-9]{3}(?:-)?[0-9]{3}(?:-)?[0-9]{4}`. Reverse transpilation turns it back into words.
- **Matching** takes time in proportion to the text's length, whatever the pattern and the text, so no input can make a search hang (6).
- **Searching.** `search for <pattern> in <slot>` looks through the slot's text for the pattern, and `set <slot> from search for …` stores what it finds, as `set … from query` stores rows. A search also works in a condition: `if search for 'product code' in $page is empty then …`.

**What a search gives back.** A group of things, one per match, in the order they appear in the text:

```
assign $results as a group of things
set $results from search for 'product code' in $page

print count of $results
for each thing in $results do print text of this
```

| Property | Holds |
| --- | --- |
| `text` | What matched, as text |
| `position` | Where the match starts in the searched text, as an integer, counting characters from 1 |
| `length` | How many characters matched, as an integer |

- **No matches** gives an empty group, so `is empty` and `count of` work as they do for query results (3.19).
- **Matches don't overlap.** After a match, the search carries on from where it ended.
- **The longest match wins.** `1 or more digits` on `12345` gives one match, `12345`.
- `position of <match>`, with no `in`, is this property; `position of <thing> in <group>` is still a thing's place in a group (3.19).

Taking named pieces out of a match, choices between parts, such as `'cat' or 'dog'`, and one pattern used inside another may come later.

### 3.25 Splitting and joining text

`split <text> by <delimiter>` breaks text into a group of text at each delimiter, and `join <group> by <delimiter>` puts a group back together:

```
assign $parts as a group of text
set $parts from split $line by ','

for each text in $parts do print this

assign $line as text
set $line from join $parts by ', '
```

- **The text** is a text slot or quoted text.
- **The delimiter** is quoted text or a text slot, and can be longer than one character, such as `', '`. It is never part of the pieces. An empty delimiter is a compile error when written out, and fails while running when it comes from a slot.
- **Empty pieces are kept.** `a,,b` split by `','` gives three items, the middle one empty, so columns stay lined up. Empty text gives one empty item.
- **No delimiter found** gives a group with one item, the whole text.
- **A pattern as the delimiter.** `split $line by pattern <name>` splits at every match of a pattern (3.24), so `define pattern gap 1 or more spaces` and `split $line by pattern gap` split on runs of spaces.
- **Joining** takes a group of text, integers, decimals or booleans, writes each item as `print` shows it (3.7), and puts the delimiter between items. An empty group gives empty text, and the delimiter may be empty.

### 3.26 Fusing files: .fuse

A program can be written as several .fest files. A .fuse file lists them and says what they share, and the transpiler fuses them into one program. It has a small plain language of its own, separate from the opcodes of section 4:

```
comment app.fuse
include settings.fest
include ~/shared/logging.fest
include '/srv/my app/users.fest'

share memory from settings.fest with users.fest
share memory from '~/shared/logging.fest' with all
share tasks from '~/shared/logging.fest' with all
```

**The statements.**

| Statement | What it does |
| --- | --- |
| `include <path>` | Adds a file to the program |
| `share memory from <path> with <path>` | The two files' variables of the same name become one slot |
| `share memory from <path> with all` | The same, between that file and every other |
| `share tasks from <path> with <path>` | The second file can run the tasks the first defines |
| `share tasks from <path> with all` | Every file can run them |
| `use kit <name>` | The program uses that kit (3.27) |
| `auto kit` | The program uses every kit its statements need (3.27) |
| `comment …` | Ignored, like blank lines |

`of` may be written in place of `from`. Words ignore case, and each statement is one line.

**Paths.** A path follows the rules of 3.8, with one difference: a relative path starts from the folder the .fuse file is in, not from where `festina` was started, so a program can be moved as a whole. A path with a space, or one that holds the word `with`, goes in single quotes. A `share` names a file exactly as its `include` did.

**Order.** The files are joined in the order they are included, as if one followed the other in a single file, and run from the first line of the first to the last line of the last. Task definitions and `on route` blocks can sit in any file, as they can sit anywhere in one (3.23, 3.16), and a program still has at most one `on request` and one `on error` across all its files.

**Each file has its own memory.** A `$name` belongs to the file it is written in. `$total` in one file and `$total` in another are two slots, unless the files share memory.

**Sharing memory.** `share memory from a.fest with b.fest` makes every name that both files use one slot. A name only one of them uses stays that file's own. Sharing follows through: when `a.fest` shares with `b.fest` and `b.fest` with `c.fest`, a name all three use is one slot. Shared or not, the rules for a slot don't change: it must be assigned before it is used, on every path, counting the files in the order they run (3.9), and a slot that two contexts use must be locked (3.15).

**Memory numbers.** The transpiler gives every variable of the fused program its own memory number, counting up through the files in order; a shared variable gets one number, and every file that shares it uses that number. A slot written as `memory N` is the program's, the same slot in every file, since a number is not a name.

**Tasks.** A task belongs to the file that defines it, and other files can't run it, so two files may each have a task called `log`. `share tasks from a.fest with b.fest` lets `b.fest` run every task `a.fest` defines; a file that is given a task with the same name as one of its own is a compile error. A shared task still reads and writes the variables of the file that defines it, not those of the file that runs it.

**What comes out.** Fusing happens before phase 1 writes .festl, so the result is one .festl file and one FNB program, with nothing in them to say there were several files. Errors still name the file and line the mistake is on: `users.fest, line 12: $count isn't assigned.`

**Running.** Every command of section 7 takes a .fuse file: `festina app.fuse` runs the program, `festina app.fuse --to-festl` writes `app.festl`, and `festina app.fuse --compile` builds `app`.

**Mistakes caught by the transpiler.** A file that can't be read; a file included twice; a `share` that names a file not included, or the same file twice; a line that is none of the statements above; a .fuse file that includes nothing; a `use kit` that names no kit, or the same kit twice; and a statement that needs a kit the .fuse file doesn't use (3.27). A .fuse file includes .fest files only.

### 3.27 Kits

The runtime is in parts. `libfestrt` holds what every program needs: text, numbers, files, input, the environment, things and groups, random values, and non-blocking blocks. Each larger part is a kit, a static library of its own, so a program, or another program that Festina is embedded in, carries only the kits it uses.

| Kit | What it holds | Statements that need it |
| --- | --- | --- |
| `http` | Serving and sending HTTP | `open port`, `on request`, `on route`, `use route`, `respond`, the request's parts read with `the`, and `request` (3.16, 3.21) |
| `tls` | Encryption, with the Mbed TLS library | `open port … with certificate`, a `request` to an `https://` address, and an encrypted PostgreSQL connection |
| `postgres` | The PostgreSQL client | `connect to postgres`, and `query` on such a connection (3.18) |
| `sqlite` | The SQLite library | `connect to sqlite`, and `query` on such a connection (3.18) |
| `json` | Reading and writing JSON | Anything that turns a thing or a group into text or back (3.21): `set … from` between text and a thing or group, and `print`, `write`, `append`, `respond with` and `request … with` given a thing or a group |

More kits follow the same pattern as they are built, such as one for drawing windows and one for sound.

**Choosing kits.** The .fuse file decides (3.26):

```
include app.fest
use kit http
use kit postgres
```

`use kit <name>` takes one kit by line. A statement that needs a kit the .fuse file doesn't use is a compile error, on the statement's own line: `app.fest, line 3: "open port" needs the http kit. Add "use kit http" to app.fuse.`

**`auto kit`** has the transpiler work the kits out from the program's statements, by the table above. Where the text can't settle it, the kit is taken: `tls` comes with any `request`, since even one written out as `http://` may be redirected to an `https://` address, and with any `connect to postgres`, since whether the connection is encrypted is only known while running. `json` comes with a `request` whose body is a thing or a group. `auto kit` and `use kit` may both appear; the program then uses the kits named and the kits worked out.

**Without a .fuse file.** A program run or compiled from a single .fest, .festl or .fnb file has no .fuse file to decide, so it gets `auto kit`.

**A kit that turns out to be missing.** With kits named by hand, the tls kit can be left out of a program that sends requests or uses PostgreSQL. If such a program then reaches for encryption while running, it stops with `app.fest, line 9: this needs the tls kit, which this program was built without.`

**What a kit changes.** Nothing in the language, in .festl or in FNB: the same statements compile to the same opcodes. Kits decide what is linked. `festina` itself holds every kit, so running a program and compiling it check the same rules and behave the same.

**Mistakes caught by the transpiler.** A `use kit` with no name, with more than one, or with a name that is no kit: `app.fuse, line 4: "sound" is no kit. The kits are http, tls, postgres, sqlite and json.` A kit named twice. A statement that needs a kit the .fuse file doesn't use.

## 4. Opcode categories and keyword registry

Every opcode belongs to one of three categories, set by where it may appear in a line.

| Category | Where it appears | Opcodes |
| --- | --- | --- |
| Lead | Only as a line's first word | `while`, `for each`, `else`, `end` (with an optional label), `end quote`, `comment` (.fest only), `without blocking`, `attempt`, `on`, `define` |
| Dual | As a line's first word, or right after `then`, `do` or `else` | `assign`, `set`, `print`, `write`, `append`, `add`, `subtract`, `multiply`, `divide`, `open`, `connect`, `disconnect`, `run` (also inner, after `from`), `give back`, `query` and `unsafe query` (also inner, after `from` or `of`), `request` (also inner, after `from`), `extract`, `remove`, `respond`, `use route`, `lock`, `unlock`, `wait for`, `stop loop`, `free`, `clear`, `if` (as a first word, or after `else`) |
| Inner | Only after another opcode | `memory`, `get` (.festl, plus `get … from env` and `get random …` anywhere), `start` (with an optional label), `block quote`, `input`, `port`, `the`, `this`, `index … of`, `<name> of`, `<name> header of`, `<name> of attempt`, `attempt … failed`, `count of`, `position of … in`, `changed rows`, `search for` (after `from`, or in a condition), `split` and `join` (after `from`), `has`, `is empty`, the comparisons, `and` |

**First-word rule.** Transpilation fails when a line's first word is not a defined lead or dual opcode, and the error names the line and the word. After `then`, `do`, `attempt` or `without blocking`, the next word must be `start` or a dual opcode other than `if`; after `else`, it must be `start` or any dual opcode. An `if` line needs `then`, and a `while` or `for each` line needs `do`; text in a condition is single-quoted (3.10), so the first unquoted `then` or `do` ends it. A line whose first word is `$name`, `memory`, a number or quoted text fails the same way, and so, in .festl, does a blank line or a `comment` line, since .festl has neither. Lines inside a block quote are text and are not checked.

**Operand shape.** Each verb's pattern records what must follow each of its words: nothing, a slot (`memory N` or `$name`), an index, a type word, a literal or a path. `memory` takes an index. Shape is separate from category, and the registry itself holds only words, phrases and categories, so one verb, such as `set`, can have several patterns.

**Registry.** The transpiler matches a line's first word in a trie, word by word, taking the longest registered phrase, so `end quote` wins over `end` and `greater than or equal to` over `greater than`. It then matches that verb's fixed pattern.

| Pattern | Opcode chosen by |
| --- | --- |
| `assign <slot> as <type>` | The type word |
| `set <slot> to <value>` | The slot's type |
| `set <slot> to block quote` … `end quote` | Text only; MEMORY\_SET\_TEXT\_PARTS when it interpolates |
| `set <slot> from <slot>` | Both slots' types |
| `set <slot> from file <path>` | Text only; READ\_FILE\_TEXT |
| `get <slot> as <type>` | The type word (.festl only); folded into the instruction that uses it |
| `print <value>` | The value's type |
| `write <slot> to file <path>` | The slot's type |
| `write <slot> to <file slot>` | The slot's type |
| `append <slot> to file <path>` | The slot's type |
| `append <slot> to <file slot>` | The slot's type |
| `free <slot>`, `clear <slot>` | One opcode each |
| `if <condition> then <statement>` | One opcode; the statement may be `start`, but not `if` or `while` |
| `else <statement>` | One opcode; the statement may be `start` |
| `start` … `end` | Groups several statements into one; start \<label> … end \<label> names the block |
| while \<condition> do \<statement> | One opcode; the statement may be start, but not if or while |
| add \<value> to \<slot> | The slot's type |
| subtract \<value> from \<slot> | The slot's type |
| multiply \<slot> by \<value> | The slot's type |
| divide \<slot> by \<value> | The slot's type |
| set \<slot> from input | The slot's type; READ\_INPUT\_\<TYPE> |
| print from input | One opcode; PRINT\_INPUT\_LINE |
| without blocking \<statement> | One opcode, NONBLOCKING, closed by END; the statement may be start |
| on request start … end | One opcode, ON\_REQUEST, closed by END |
| on route \<path> start … end | One opcode, ON\_ROUTE, closed by END, with the path as a text constant |
| use route | One opcode, USE\_ROUTE |
| open port \<value> | One opcode, OPEN\_PORT |
| open port N with certificate \<path> and key \<path> | Serves HTTPS; one opcode, OPEN\_PORT\_SECURE |
| get \<name> from env | Text; a value source of the instruction that uses it (5.6) |
| the \<property> | The property's type; a value of the current request inside on request, or of the failure inside on error |
| lock \<slot>, lock \<slot> and \<slot> | One opcode, LOCK, with a list of slots |
| unlock \<slot>, unlock \<slot> and \<slot> | One opcode, UNLOCK, with a list of slots |
| wait for \<label> | One opcode, WAIT, naming the block |
| respond with \<value> | The value's type; RESPOND\_TEXT and the like |
| respond with file \<path> | One opcode, RESPOND\_FILE |
| respond with status \<number> | One opcode, RESPOND\_STATUS |
| set the http code to \<number> | One opcode, SET\_STATUS |
| set the \<name> header to \<value> | One opcode, SET\_HEADER |
| env has \<name> | A condition; ENV\_HAS inside an IF or WHILE |
| set \<slot> to get \<name> from env | MEMORY\_SET\_TEXT from the environment; the slot must be text, or use from to convert |
| connect to sqlite \<path> | One opcode, CONNECT\_SQLITE |
| connect to postgres \<connection string> | One opcode, CONNECT\_POSTGRES |
| query \<sql> | One opcode, QUERY, with a non-blocking form |
| set \<slot> from query \<sql> | QUERY into the slot |
| set \<thing> from index \<number> of \<group> | One opcode, GROUP\_INDEX |
| unsafe query \<sql> | One opcode, UNSAFE\_QUERY, with a non-blocking form |
| \<thing or group> is empty | A condition; IS\_EMPTY inside an IF or WHILE |
| \<name> of \<thing> | A value source of the instruction that uses it (5.6), read as the type that instruction works on and checked while running |
| set \<name> of \<thing> to \<literal>, or from \<value> | One opcode, SET\_PROPERTY, typed by the value |
| \<thing> has \<name> | A condition; HAS\_PROPERTY inside an IF or WHILE |
| extract index \<number> of \<group> to \<slot> | One opcode, GROUP\_EXTRACT |
| for each \<type> in \<group> do \<statement> | One opcode, FOR\_EACH, closed by END; the statement may be start |
| this, this \<property>, this index | Reads of the two slots the loop gives its item and its index (5.6); a property of the item for `this <property>` |
| stop loop, stop loop \<label> | One opcode, STOP\_LOOP, naming the loop |
| add \<value> to \<group> | One opcode, GROUP\_ADD, typed by the value |
| remove index \<number> of \<group> | One opcode, GROUP\_REMOVE |
| count of \<group> | An integer; GROUP\_COUNT |
| position of \<thing> in \<group> | An integer; GROUP\_POSITION |
| disconnect | One opcode, DISCONNECT |
| connect to postgres \<connection string> with \<number> connections | CONNECT\_POSTGRES with a pool size |
| changed rows | An integer; CHANGED\_ROWS |
| get random text of N characters | Text; a value source of the instruction that uses it (5.6), of the kind RANDOM\_TEXT |
| get random uuid | Text; the same source, of the kind RANDOM\_UUID |
| get random uuid7 | Text; the same source, of the kind RANDOM\_UUID7 |
| get random number between A and B | An integer, or a decimal if either bound is one; the same source, of the kind RANDOM\_INTEGER or RANDOM\_DECIMAL |
| get random decimal between A and B | A decimal; the same source, of the kind RANDOM\_DECIMAL |
| request \<method> \<address> | Sends one request; REQUEST |
| set \<slot> from request \<method> \<address> | Stores the reply as a thing; REQUEST\_INTO |
| request … with \<body> and headers \<thing> | Body text and headers from a thing's properties; operands of either opcode |
| request … with timeout N seconds | Sets the time limit, 30 seconds by default; operands of either opcode |
| status of / body of / error of \<reply> | An integer, text and text; ordinary thing properties |
| \<name> header of \<reply> | The property \<name> of the reply's `header` thing; an ordinary property read |
| \<name> header of \<reply> | Text, empty when missing; REPLY\_HEADER |
| attempt start … end | Runs a block, catching run-time failures; ATTEMPT, closed by END |
| attempt \<statement> | ATTEMPT around one statement |
| on error start … end | Runs for each uncaught failure; ON\_ERROR, closed by END |
| if attempt \[label\] failed | A condition on the latest or labeled attempt; ATTEMPT\_FAILED inside an IF or WHILE |
| message of attempt \[label\] / line of attempt \[label\] | Text and an integer; value operands naming the ATTEMPT |
| the message / the line (inside on error) | Text and an integer; value operands, like request properties |

Connector words (`as`, `to`, `from`, `file`, `then`, `do`, `by`, `block`, `quote`) are part of each pattern, so a phrase with a slot or value between its words still maps to one opcode. Only the transpiler uses the registry; the compiler never looks up keywords.

```c
typedef enum { OPCAT_LEAD, OPCAT_INNER, OPCAT_DUAL } OpcodeCategory;

/* One word of a registered phrase. keyword is KW_NONE while the words so
   far only begin a longer phrase, as "for" begins "for each". */
typedef struct KeywordNode {
    const char *word;
    Keyword keyword;
    OpcodeCategory category;
    const struct KeywordNode *first_child;
    const struct KeywordNode *next_sibling;
} KeywordNode;

/* What a verb's pattern expects after each of its words. */
typedef enum {
    OPERAND_NONE, OPERAND_SLOT, OPERAND_INDEX,
    OPERAND_TYPE, OPERAND_LITERAL, OPERAND_PATH
} OperandShape;
```

## 5. Transpiler and FNB binary format

The transpiler, written in C, works in two phases: phase 1 turns .fest into .festl, and phase 2 turns .festl into binary FNB. The whole program is type-checked before anything runs.

### 5.1 Responsibilities

Fusing, for a .fuse file, before phase 1: read each included .fest file, give each its own variable registry, join the registries of files that share memory, and hand phase 1 the files in order as one program whose lines remember their file (3.26). The kits the .fuse file names, or the ones worked out for `auto kit`, are checked against the program's statements and handed on to the link (3.27).

Phase 1, .fest to .festl:

1. Remove blank lines and comments.
2. Apply the first-word rule and match each line's pattern.
3. Reserve every `memory N` the file writes, then give each named variable the lowest unused memory ID and write it as `memory N`.
4. Record each slot's declared or inferred type and write it into its `assign`.
5. Check that every value matches its slot's type.
6. Track each slot's state through every branch and loop, and reject any use that might hit a freed or unassigned slot.
7. Find slots shared between contexts that can run at the same time, and check that every use of them is locked and every `lock` is paired with an `unlock`.
8. Check that every path through `on request` responds exactly once or reaches `use route` once, that every path through each `on route` responds exactly once, and that the http code and headers are set before the response. Check that no two routes have the same shape.
9. Check that no `respond` or `use route` sits inside an attempt, and that every `attempt … failed` and `of attempt` comes after an attempt, with a label that exists.
10. Spell out every read as `get memory N as <type>`.
11. Check that every `start` has a matching `end` with the same label, if any, and that every `else` follows an `if`; then drop the labels.

Phase 2, .festl to FNB:

1. Map each line's pattern to its typed opcode.
2. Check every `get … as <type>` against its slot's assigned type.
3. Store text literals in the constant-data section.
4. Resolve comparisons and `and`.
5. Write binary FNB.

### 5.2 Variable registry

Each entry holds the name, memory ID, type, assignment state and source location. A program fused from several files has one registry for each file, and names that files share point at one entry (3.26). The name is kept as first written, for error messages, and compared without case.

| Name | ID | Type |
| --- | --- | --- |
| `$counter` | 1 | a number, resolved to an integer |
| `$greeting` | 2 | text |

### 5.3 FNB file layout

A FNB file is a 56-byte header followed by up to four sections, each starting on an 8-byte boundary. Every multibyte value is little-endian, and the format never depends on C struct padding.

| Offset | Bytes | Field |
| --- | --- | --- |
| 0 | 4 | Magic number: `FNB` and a zero byte |
| 4 | 2 | Major version |
| 6 | 2 | Minor version |
| 8 | 4 | Flags, zero for now |
| 12 | 4 | Highest memory ID, so the slot table is sized once |
| 16 | 8 | Instructions: offset and size, 4 bytes each |
| 24 | 8 | Operands: offset and size |
| 32 | 8 | Constant data: offset and size |
| 40 | 8 | Debug metadata: offset and size, zero when absent |
| 48 | 8 | Reserved, zero |

The current version is 0.1. A loader rejects a different major version, or a newer minor version than its own. The instructions follow the header at offset 56, then the operands, then the constant data, with zero bytes filling the gap before each 8-byte boundary; an empty section has size zero. There is no declarations section: each MEMORY\_ASSIGN opcode carries its slot's type, so a freed slot can be assigned again as another type.

Every instruction record is a fixed 12-byte header.

```c
typedef struct {
    uint16_t opcode;
    uint16_t flags;
    uint32_t operand_offset;
    uint16_t operand_count;
    uint16_t reserved;
} Instruction;
```

- Opcodes are 16 bits.
- `operand_offset` counts operands, not bytes, from the start of the operand section.
- Every operand is 8 bytes, and the opcode fixes what each one means.
- A slot ID uses the low 32 bits of its operand.
- A number constant fills all 8 bytes, as the opcode's type says.
- A text constant packs its offset into the constant-data section in the low 32 bits and its length in bytes in the high 32 bits. Constant text is UTF-8 with no terminator.
- An integer constant is a 64-bit two's-complement number, a decimal constant is an IEEE 754 double, and a boolean constant is 0 or 1.
- In the instruction flags, bit 0 says the instruction's value operand is a constant rather than a slot ID, and bit 1 says the value is an integer slot to be widened to a decimal.
- Bits 4 to 7 of the flags say where a text value comes from when it is neither: 0 for a slot or a constant, and 1 for an environment variable, whose name is the operand, as a text constant. 2 to 10 are the properties of the request being answered (3.16): 2 the method, 3 the path, 4 the query, 5 a parameter, 6 a header, 7 the protocol, 8 the body, 9 the address and 10 the port; the operand is the name for a parameter or a header, a text constant that is one plain word, and 0 for the rest. MEMORY\_SET\_TEXT, the CONVERT opcodes that read text, PRINT\_TEXT, RESPOND\_TEXT, SET\_HEADER and the opcodes that take a whole number take one; so `get port from env` and `the path` are places a value comes from, not instructions of their own. 11 is a property of a thing (3.19). Its operand holds the thing's slot in its high 32 bits and, in its low 32 bits, where the property's name is in the constants section: one byte of length, then the name. Unlike the other sources, a property is not always text: it is read as the type the instruction works on. So a CONVERT opcode from text to an integer, a decimal or a boolean, with this source, reads the property as that type (3.19), and a comparison of any type may have a property on either side. 14 is a random value (3.20). The top four bits of its operand say which kind: 1 RANDOM\_TEXT, 2 RANDOM\_UUID, 3 RANDOM\_UUID7, 4 RANDOM\_INTEGER and 5 RANDOM\_DECIMAL. RANDOM\_TEXT keeps its count of characters, and RANDOM\_INTEGER and RANDOM\_DECIMAL their two bounds, in 28 bits each: bits 28 to 55 for the count or the first bound, and bits 0 to 27 for the second. Bit 59 says the first is a slot and bit 58 the second; one that is no slot is where 8 bytes in the constants section hold the number, an integer or, for RANDOM\_DECIMAL, a decimal. Bits 57 and 56 say that a bound of RANDOM\_DECIMAL is an integer slot, read as a decimal. Bits a kind has no use for are 0. Like a property, a random number is not text: a CONVERT opcode from text reads a whole one into an integer or a decimal and a decimal one into a decimal, a comparison of integers has a whole one on either side, and a comparison of decimals either kind, while random text and UUIDs are text wherever text is taken. Any other instruction that takes a source reads a random number as its text. Because the value is a source and no instruction of its own, it is made anew each time the instruction runs, which is what a `while` that rolls a die needs. The other sources of 3.18 to 3.25 get their numbers when they are built.

### 5.4 Conditions

An IF's operands are a flat list of conditions that must all be true; that is what `and` means, so FNB has no AND opcode. Each condition takes three operands:

1. The comparison: a typed comparison opcode such as GREATER\_THAN\_INTEGER in the low 16 bits, with bit 16 set when the left value is a constant, bit 17 set when the right value is, and bits 18 and 19 set when the left or right value is an integer to be widened to a decimal.
2. The left value: a slot ID or a constant.
3. The right value: a slot ID or a constant.

The compiler emits one compare and one branch per condition, and the first false condition jumps to the ELSE or END, so short-circuiting needs no extra work. `if $counter greater than 10 and $counter does not equal 0` becomes `IF [GREATER_THAN_INTEGER, slot 1, 10] [DOES_NOT_EQUAL_INTEGER, slot 1, 0]`. When `or` or parentheses arrive, a second encoding can join this one.

WHILE uses the same condition list, and its END jumps back to test the conditions again.

A comparison of an integer with a decimal uses the decimal opcode. An integer slot sets its widening bit; a whole number written in the source is stored as a decimal constant, so a constant never sets one. A text constant is packed as in MEMORY\_SET\_TEXT.

In a condition, bits 20 to 23 of the comparison operand say where the left value comes from and bits 24 to 27 the right, numbered as in an instruction's flags (5.6): 1 is an environment variable, whose name is that side's operand, and 2 to 10 a property of the request.

`input remains` is a condition with no values: its comparison operand holds INPUT\_REMAINS, and its two value operands are zero. `env has <name>` holds ENV\_HAS, with the name as its left operand, a text constant, and zero as its right. `<thing> has <name>` holds HAS\_PROPERTY, with the property as its left operand, in the form a property source has (5.3), and `<thing or group> is empty` holds IS\_EMPTY, with the slot as its left operand; both have zero as their right. A comparison of integers or decimals with a property on one side asks the runtime for the property's order against the number, which compares two integers exactly and anything else as decimals.

### 5.5 Verification

The loader checks every .fnb file in one pass before generating any code. A file that fails is never compiled. The loader stops at the first problem, since one damaged byte can make everything after it look wrong, and the error names the instruction, counting from 0, and the reason (5.7). The loader checks:

- The magic number, the version, that the header's flags and reserved bytes are zero, and that every section starts on an 8-byte boundary and lies inside the file without overlapping another, with a size that is a whole number of instructions or operands.
- That every opcode is in range and has a handler.
- That each instruction's operands lie inside the operand section, in the count its opcode expects; an IF or WHILE needs a positive multiple of three. Its reserved field is zero, and it sets only the flags its opcode uses.
- That each memory ID is at least 1 and no higher than the header's highest ID.
- That every slot is definitely assigned wherever it is used, by the same rules as phase 1.
- That every shared slot is used only while locked, by the same rules as phase 1.
- That every path through an ON\_REQUEST block responds exactly once or reaches USE\_ROUTE once, that every path through an ON\_ROUTE block responds exactly once, and that no two ON\_ROUTE paths have the same shape.
- That each typed opcode matches its slot's assigned type.
- That every text constant lies inside the constant-data section and is valid UTF-8, every boolean constant is 0 or 1, every decimal constant is finite, and every text part has a known kind.
- That each condition of an IF or WHILE holds a comparison opcode, INPUT\_REMAINS, ENV\_HAS, HAS\_PROPERTY or IS\_EMPTY, sets only the bits of 5.4, and compares values of the opcode's type.
- That a property operand names a slot that holds a thing, and a name that lies inside the constants section and is a word a property can have (3.19).
- That IF, WHILE, FOR\_EACH, NONBLOCKING, ON\_REQUEST, ON\_ROUTE, ATTEMPT, ON\_ERROR, ELSE and END nest correctly, with at most one ELSE per IF, none in a WHILE, and no RESPOND or USE\_ROUTE inside an ATTEMPT.

### 5.6 Typed opcodes

This is the master list of FNB opcodes; the dispatch table and every example follow it. Every opcode is specific to its type, so the backend never resolves a type while the program runs. A read is the slot ID operand of the instruction that uses it, so FNB has no get opcodes.

| Family | Opcodes |
| --- | --- |
| Assign | MEMORY\_ASSIGN\_TEXT, MEMORY\_ASSIGN\_INTEGER, MEMORY\_ASSIGN\_DECIMAL, MEMORY\_ASSIGN\_BOOLEAN, MEMORY\_ASSIGN\_FILE, MEMORY\_ASSIGN\_THING, MEMORY\_ASSIGN\_GROUP |
| Set | MEMORY\_SET\_TEXT, MEMORY\_SET\_TEXT\_PARTS, MEMORY\_SET\_INTEGER, MEMORY\_SET\_DECIMAL, MEMORY\_SET\_BOOLEAN, MEMORY\_SET\_FILE |
| Convert | `CONVERT_<SOURCE>_TO_<TARGET>`, one per pair in the conversion table (3.4) |
| Output | PRINT\_TEXT, PRINT\_TEXT\_CONSTANT, PRINT\_TEXT\_PARTS, PRINT\_INTEGER, PRINT\_DECIMAL, PRINT\_BOOLEAN, PRINT\_THING, PRINT\_GROUP |
| Files | WRITE\_TEXT and APPEND\_TEXT, each with one per other writable type and taking a literal path or a file slot; READ\_FILE\_TEXT |
| Memory | MEMORY\_FREE, MEMORY\_CLEAR |
| Control | IF, WHILE, FOR\_EACH, ELSE, END, STOP\_LOOP |
| Comparison | EQUALS, DOES\_NOT\_EQUAL, GREATER\_THAN, LESS\_THAN, GREATER\_EQUAL and LESS\_EQUAL, each typed (GREATER\_THAN\_INTEGER, EQUALS\_TEXT, …); used only inside an IF or WHILE |
| Arithmetic | ADD, SUBTRACT, MULTIPLY and DIVIDE, each typed (ADD\_INTEGER, DIVIDE\_DECIMAL, …) |
| Input | READ\_INPUT\_TEXT, READ\_INPUT\_INTEGER, READ\_INPUT\_DECIMAL, READ\_INPUT\_BOOLEAN, PRINT\_INPUT\_LINE; INPUT\_REMAINS inside an IF or WHILE |
| Concurrency | NONBLOCKING, closed by END; a flag bit selects the non-blocking form of each I/O opcode; WAIT; LOCK and UNLOCK |
| Network | OPEN\_PORT, OPEN\_PORT\_SECURE for HTTPS, ON\_REQUEST (closed by END), ON\_ROUTE (closed by END), USE\_ROUTE, SET\_STATUS, SET\_HEADER, RESPOND\_TEXT and the other typed RESPOND opcodes, RESPOND\_FILE, RESPOND\_STATUS; request properties are value operands |
| Environment | ENV\_HAS inside an IF or WHILE; reading a variable is a value source (5.6) |
| Database | CONNECT\_SQLITE, CONNECT\_POSTGRES, DISCONNECT, QUERY and UNSAFE\_QUERY (each with a non-blocking form), CHANGED\_ROWS, GROUP\_INDEX; IS\_EMPTY inside an IF or WHILE |
| Things and groups | GET\_PROPERTY, SET\_PROPERTY, GROUP\_INDEX, GROUP\_EXTRACT, GROUP\_ADD, GROUP\_REMOVE, GROUP\_COUNT, GROUP\_POSITION; HAS\_PROPERTY and IS\_EMPTY inside an IF or WHILE |
| Random values | No opcode: a random value is a value source (5.6), whose operand names one of the kinds RANDOM\_TEXT, RANDOM\_UUID, RANDOM\_UUID7, RANDOM\_INTEGER and RANDOM\_DECIMAL |
| HTTP requests | REQUEST, and REQUEST\_INTO, which keeps the reply |
| Patterns | DEFINE\_PATTERN, with the pattern's regular expression as a text constant; SEARCH |
| Splitting and joining | SPLIT\_TEXT, SPLIT\_PATTERN, JOIN\_TEXT and the other typed JOIN opcodes |
| Error handling | ATTEMPT and ON\_ERROR (each closed by END); ATTEMPT\_FAILED inside an IF or WHILE; an attempt's message and line are read by ATTEMPT\_MESSAGE, ATTEMPT\_LINE and their PRINT twins; the message and the line inside ON\_ERROR are value operands |

**Opcode numbers.** An opcode's high byte is its family and its low byte its place in the family. Zero is never an opcode. Types have codes that the numbers reuse: text 1, integer 2, decimal 3, boolean 4, file 5, thing 6, group 7.

| Family | High byte | Opcodes, by low byte |
| --- | --- | --- |
| Assign | 0x01 | MEMORY\_ASSIGN\_ plus the type, numbered by type code: MEMORY\_ASSIGN\_TEXT is 0x0101, MEMORY\_ASSIGN\_GROUP is 0x0107 |
| Set | 0x02 | MEMORY\_SET\_TEXT 1, MEMORY\_SET\_TEXT\_PARTS 2, MEMORY\_SET\_INTEGER 3, MEMORY\_SET\_DECIMAL 4, MEMORY\_SET\_BOOLEAN 5, MEMORY\_SET\_FILE 6 |
| Convert | 0x03 | The source's type code in the high four bits and the target's in the low four: CONVERT\_TEXT\_TO\_INTEGER is 0x0312 |
| Output | 0x04 | PRINT\_TEXT 1, PRINT\_TEXT\_CONSTANT 2, PRINT\_TEXT\_PARTS 3, PRINT\_INTEGER 4, PRINT\_DECIMAL 5, PRINT\_BOOLEAN 6, PRINT\_THING 7, PRINT\_GROUP 8 |
| Files | 0x05 | The operation in the high four bits (WRITE 1, APPEND 2, READ\_FILE 3) and the value's type code in the low four: WRITE\_TEXT is 0x0511, APPEND\_BOOLEAN 0x0524 and READ\_FILE\_TEXT 0x0531 |
| Memory | 0x06 | MEMORY\_FREE 1, MEMORY\_CLEAR 2 |
| Control | 0x07 | IF 1, WHILE 2, FOR\_EACH 3, ELSE 4, END 5, STOP\_LOOP 6 |
| Comparison | 0x08 | The comparison in the high four bits (EQUALS 1, DOES\_NOT\_EQUAL 2, GREATER\_THAN 3, LESS\_THAN 4, GREATER\_EQUAL 5, LESS\_EQUAL 6) and the type code in the low four: GREATER\_THAN\_INTEGER is 0x0832. Booleans have only EQUALS and DOES\_NOT\_EQUAL |
| Arithmetic | 0x09 | ADD\_INTEGER 1, ADD\_DECIMAL 2, SUBTRACT\_INTEGER 3, SUBTRACT\_DECIMAL 4, MULTIPLY\_INTEGER 5, MULTIPLY\_DECIMAL 6, DIVIDE\_INTEGER 7, DIVIDE\_DECIMAL 8 |
| Input | 0x0A | READ\_INPUT\_TEXT 1, READ\_INPUT\_INTEGER 2, READ\_INPUT\_DECIMAL 3, READ\_INPUT\_BOOLEAN 4, PRINT\_INPUT\_LINE 5, INPUT\_REMAINS 6 |
| Environment | 0x0B | ENV\_HAS 1 |
| Concurrency | 0x0C | NONBLOCKING 1, WAIT 2, LOCK 3, UNLOCK 4 |
| Network | 0x0D | OPEN\_PORT 0x01, ON\_REQUEST 0x02, SET\_STATUS 0x05, SET\_HEADER 0x06, OPEN\_PORT\_SECURE 0x07; RESPOND\_TEXT 0x11, RESPOND\_TEXT\_CONSTANT 0x12, RESPOND\_TEXT\_PARTS 0x13, RESPOND\_INTEGER 0x14, RESPOND\_DECIMAL 0x15 and RESPOND\_BOOLEAN 0x16, each 0x0910 above the PRINT opcode for the same value; RESPOND\_FILE 0x19, RESPOND\_STATUS 0x1A; ON\_ROUTE 0x03, USE\_ROUTE 0x04 |
| Database | 0x0F | CONNECT\_SQLITE 0x01, CONNECT\_POSTGRES 0x02, DISCONNECT 0x03; QUERY 0x11, QUERY\_ROWS 0x12, UNSAFE\_QUERY 0x13, UNSAFE\_QUERY\_ROWS 0x14; CHANGED\_ROWS 0x21 |
| HTTP requests | 0x11 | REQUEST 0x01, REQUEST\_INTO 0x02 |
| Error handling | 0x10 | ATTEMPT 0x01, ON\_ERROR 0x02; ATTEMPT\_FAILED 0x11; ATTEMPT\_MESSAGE 0x21, ATTEMPT\_LINE 0x22, PRINT\_ATTEMPT\_MESSAGE 0x23, PRINT\_ATTEMPT\_LINE 0x24 |
| Things and groups | 0x0E | GROUP\_ADD\_ plus the type of the value, numbered by type code: GROUP\_ADD\_TEXT is 0x0E01 and GROUP\_ADD\_BOOLEAN 0x0E04; GROUP\_ADD\_THING 0x06; GROUP\_REMOVE 0x11, GROUP\_COUNT 0x12, GROUP\_INDEX 0x13, GROUP\_EXTRACT 0x14, GROUP\_POSITION 0x15; SET\_PROPERTY\_ plus the type of the value, from SET\_PROPERTY\_TEXT 0x21 to SET\_PROPERTY\_BOOLEAN 0x24, then SET\_PROPERTY\_THING 0x26 and SET\_PROPERTY\_GROUP 0x27; GET\_PROPERTY\_THING 0x46 and GET\_PROPERTY\_GROUP 0x47; HAS\_PROPERTY 0x31 and IS\_EMPTY 0x32, inside an IF or WHILE |

The other families, and the rest of this one, get their numbers when they are built.

**Operands.** Each of these instructions takes the operands listed, in order:

| Instruction | Operands |
| --- | --- |
| MEMORY\_ASSIGN\_…, MEMORY\_FREE, MEMORY\_CLEAR, READ\_INPUT\_… | The slot |
| MEMORY\_SET\_… (but not TEXT\_PARTS), CONVERT\_…, and the arithmetic opcodes | The target slot, then the value: a slot of the opcode's type, or of its source type for CONVERT, or a constant when flag bit 0 is set |
| PRINT\_TEXT, PRINT\_INTEGER, PRINT\_DECIMAL, PRINT\_BOOLEAN | The slot to print |
| PRINT\_TEXT\_CONSTANT | A text constant |
| MEMORY\_SET\_TEXT\_PARTS | The target slot, then two operands per part |
| PRINT\_TEXT\_PARTS | Two operands per part |
| WRITE\_…, APPEND\_… | The destination, a file slot or, when flag bit 0 is set, a path as a text constant; then the slot to write |
| READ\_FILE\_TEXT | The target text slot, then the path as a text constant |
| IF, WHILE | Three operands per condition (5.4) |
| NONBLOCKING | None; closed by END |
| WAIT | The index of the NONBLOCKING instruction it waits for |
| LOCK, UNLOCK | One or more slots |
| OPEN\_PORT\_SECURE | Five operands: the port, as OPEN\_PORT has it, with the same flags; then the certificate's path and the key's, each as a kind and a value. Kind 0 is text in the constants section, 1 a text slot, and 2 the name of an environment variable, in the constants section |
| REQUEST | Nine operands or more. The method: 1 get, 2 post, 3 put, 4 patch, 5 delete, 6 head, 7 options. The body: 0 and 0 for none, or the type code of a slot (text, a thing or a group) and the slot. The headers: 0 and 0 for none, or 1 and a thing's slot. The timeout: 0 and 0 for the default, 1 and a number of seconds from 1 to 86400, or 2 and an integer slot. The address: a kind, then 1 a text slot, 2 the name of an environment variable in the constants section, or 0 followed by text parts in pairs as PRINT\_TEXT\_PARTS has them. The first part of a written address is a constant that starts with `http://` or `https://`, no constant part holds a space or a control character, and a slot's value is percent-encoded where it stands |
| REQUEST\_INTO | The slot of the thing that takes the reply, then REQUEST's operands |
| OPEN\_PORT, SET\_STATUS, RESPOND\_STATUS | A whole number: an integer slot; a constant, with the constant flag; or text from the environment or the request, converted when it runs |
| ON\_REQUEST | None; closed by END |
| ON\_ROUTE | The route's path, as a text constant; closed by END |
| USE\_ROUTE | None |
| SET\_HEADER | The header's name as a text constant, then its value: a text slot, a constant, or text from the environment or the request |
| The RESPOND opcodes for a value | As the PRINT opcode for the same value |
| RESPOND\_FILE | The path, as a text constant |
| ELSE, END | None |
| MEMORY\_ASSIGN\_GROUP | The slot; flag bits 8 to 11 hold the type code of what the group holds |
| PRINT\_GROUP | The group's slot |
| PRINT\_THING | The thing's slot |
| SET\_PROPERTY\_… | The property, as a property source writes one (5.3), then the value: a slot of the opcode's type; a constant, with the constant flag; or, for text, text from a source |
| GET\_PROPERTY\_THING, GET\_PROPERTY\_GROUP | The slot of that type, then the property |
| RESPOND\_THING, RESPOND\_GROUP | The slot; the PRINT twins, 0x0D17 and 0x0D18 |
| CONNECT\_SQLITE | The path: a text slot; a text constant, with the constant flag; or text from a source |
| CONNECT\_POSTGRES | The connection string, as CONNECT\_SQLITE has its path, then the pool's size, from 1 to 1000; a line that names no size gives 10 |
| DISCONNECT | None |
| QUERY, UNSAFE\_QUERY | The SQL as text parts, as PRINT\_TEXT\_PARTS has them: a constant part is SQL, and a slot part is a value where it stands |
| QUERY\_ROWS, UNSAFE\_QUERY\_ROWS | The slot of a group of things, which takes the rows, then the parts |
| CHANGED\_ROWS | An integer slot, which takes the count |
| ATTEMPT, ON\_ERROR | None; END closes it |
| ATTEMPT\_FAILED | Only as a condition of an IF or WHILE (5.4): the opcode, the index of an ATTEMPT instruction, and zero |
| ATTEMPT\_MESSAGE, ATTEMPT\_LINE | A text slot, or an integer slot, which takes the value; then the index of an ATTEMPT instruction |
| PRINT\_ATTEMPT\_MESSAGE, PRINT\_ATTEMPT\_LINE | The index of an ATTEMPT instruction |
| GROUP\_ADD\_… | The group's slot, then the value: a slot of the opcode's type; a constant, with the constant flag; or, for text, text from the environment or the request |
| GROUP\_REMOVE | The group's slot, then the place: an integer slot, or a constant with the constant flag |
| GROUP\_COUNT | The integer slot that takes the count, then the group's slot |
| GROUP\_INDEX, GROUP\_EXTRACT | The thing's slot, the slot of a group of things, then the place: an integer slot, or a constant with the constant flag |
| GROUP\_POSITION | The integer slot that takes the position, the slot of a group of things, then the thing's slot |
| FOR\_EACH | The group's slot, the slot the loop gives each item, and the slot it gives the item's index; flag bits 8 to 11 hold the type code of the items; closed by END |
| STOP\_LOOP | The index of the WHILE or FOR\_EACH instruction of the loop it leaves |

A part's first operand is its kind: 0 for a text constant, or the type code of a slot whose value is converted to text. Its second is the constant or the slot. A `set … to` that puts an integer slot into a decimal slot is CONVERT\_INTEGER\_TO\_DECIMAL, and a `set … from` between slots of one type is a MEMORY\_SET. A decimal arithmetic opcode whose value is an integer slot sets flag bit 1.

**Literals.** Phase 2 reads each literal as its target's type (3.5). Quotes are removed, and `''` becomes one apostrophe, only when the whole value is one quoted text; any other value is kept as written. A whole number must fit 64 bits, and a decimal must be finite. `print` with a literal always prints it as text.

**Blocks.** `start` and block labels exist only in source. In FNB, IF holds its condition, an optional ELSE separates the two branches, and END closes every IF; WHILE holds its condition the same way, and its END jumps back to test it again. One-line and block forms encode the same way, and the compiler opens and closes LLVM basic blocks with a simple stack as it meets these opcodes. `else if` is an ELSE that holds an IF, so a chain ends with one END for each IF.

**Things in groups.** A thing in a group is counted (6.3), so a slot that outlived its group would still hold a thing that is there. The rule that such a slot is freed with its group is a rule of the language, and every pass keeps it the same way: a slot shows a group's thing after GROUP\_ADD\_THING or GROUP\_INDEX, until it is extracted into, freed or assigned again, followed in the order of the instructions. Phase 1 writes the frees into .festl, each on a line of its own before the group's, lowest slot first. Phase 2 refuses a .festl, and the loader a .fnb file, that frees or clears a group while a slot that shows one of its things is still assigned. In .festl the statements are `add get memory 2 as a thing to memory 1`, `set memory 2 from index 1 of memory 1`, `extract index 1 of memory 1 to memory 2` and `set memory 3 to position of memory 2 in memory 1`, and a loop's item is a thing's slot like any other.

**JSON.** Reading and writing JSON are conversions like any other: CONVERT from text to a thing (0x0316) or a group (0x0317), which take the text as the CONVERT opcodes that read text do, and from a thing (0x0361) or a group (0x0371) to text. In .festl they are `set memory 1 from get memory 2 as text` and `set memory 2 from get memory 1 as a thing`, told apart by the slots' types.

**Paths.** A property of a property keeps one operand: the name it carries is the path, outermost first with dots between, so `city of address of memory 1` is stored as `address.city`. The loader checks each name of the path.

**Properties.** In .festl a property is set with its type written out, `set name of memory 1 as text to Bob` or `set age of memory 1 as an integer to get memory 2 as an integer`, and read as `get name of memory 1 as text`, where the type is the one the read is wanted as. The type may be a thing or a group, as in `set home of memory 1 as a thing to get memory 2 as a thing` and `set memory 2 from get address of memory 1 as a thing`. The conditions are `memory 1 has name` and `memory 1 is empty`.

**Loops over groups.** FNB has no `this`: FOR\_EACH names two slots, which it assigns for as long as its body runs, one of the group's item type for the item and an integer for its index. Both must be unassigned where the loop starts, and are unassigned again after its END. Phase 1 numbers them after every other slot of the file: the first `for each` in the source gets the next two IDs for its item and its index, the second the two after, and so on. In .festl the loop is written with them, as `for each text in memory 1 as memory 4 at memory 5 do`, and reads of `this` and `this index` are reads of those slots. STOP\_LOOP names its loop by the index of the instruction that opened it, so labels never reach FNB; .festl writes `stop loop` for the innermost loop and `stop loop 2`, `stop loop 3` and so on for the loop that many loops out. The loader checks that the loop is open around the STOP\_LOOP in the same context, that every slot but the items of the loops being left is as the loop found it, and that no instruction inside a FOR\_EACH adds to, removes from, frees or clears its group.

**Interpolated text.** MEMORY\_SET\_TEXT\_PARTS takes the target slot, then a list of parts. Each part is two operands: its kind, then a packed text constant or a slot ID whose value is converted to text. The compiler adds up the lengths, allocates once and copies the parts in order.

**File modes.** Each MEMORY\_ASSIGN\_FILE carries what its handle is used for in its instruction flags, so libfestrt never switches modes: bit 8 for reading, bit 9 for writing and bit 10 for appending. Assigns of one slot that meet where branches join carry the same bits, and the loader rejects a use the bits don't allow. MEMORY\_SET\_FILE takes a path as a text constant, or a file slot whose path it copies; CONVERT\_TEXT\_TO\_FILE takes the path from text, and CONVERT\_FILE\_TO\_TEXT reads the file.

**Arithmetic.** ADD, SUBTRACT, MULTIPLY and DIVIDE take the target slot and a value, a slot or a constant marked by the instruction flags. The integer forms use LLVM's overflow-checking intrinsics, and DIVIDE tests for a zero divisor, so either problem fails while running instead of wrapping silently.

**Non-blocking forms.** Rather than a second copy of every I/O opcode, one instruction flag bit marks the non-blocking form. Inside a NONBLOCKING block, phase 2 sets that bit on every opcode that has a non-blocking form.

**Waiting and locks.** WAIT names the NONBLOCKING instruction it waits for by its index, so labels still never reach FNB. LOCK and UNLOCK take a list of slots. A lock is `libfestrt`'s record that a slot is held (6.6), and slots that are never locked cost nothing.

**Queries.** QUERY takes its SQL as text parts, so the file says where each value stands without marking the SQL: the runtime puts a placeholder where a slot part is and sends the slot's value beside the SQL, while UNSAFE\_QUERY pastes the value in. A query whose rows are kept is QUERY\_ROWS, with the group's slot first. With the non-blocking flag set, SQLite queries run on the file thread pool, and PostgreSQL queries wait on the event loop.

**Things.** A thing stores each property as a name, a type tag and a value. GET\_PROPERTY checks the tag and, when the target slot's type differs, converts through the conversion table.

### 5.7 Error messages

Every error, at compile time or while running, reads `file, line N: what went wrong`, in the source's own words.

```
report.fest, line 3: $counter is a number but received text.
report.fest, line 7: "sett" isn't a statement. Did you mean "set"?
report.fest, line 12: can't convert 'abc' to an integer.
```

- Errors from .fest use `$names`; errors from .festl or .fnb, where names are gone, say `memory N`.
- When a line nearly matches a pattern, the error suggests the right phrase.
- The transpiler reports every error it finds, up to 20, before stopping.

**Line errors.** The first-word rule (4), the quote rules (3.4) and slot numbering (3.1) report these messages:

| Problem | Message |
|---|---|
| The first word is no statement | `"sett" isn't a statement.`, adding `Did you mean "set"?` when a lead or dual word is within two letter changes of it, and within fewer changes than it has letters |
| The first word is an inner word, `$name`, `memory`, a number or quoted text | `"memory" can't start a line.` |
| A word that can't follow `then`, `do`, `else`, `attempt` or `without blocking` | `"while" can't follow "then".` For `if`, it adds `Put it inside a start block.` |
| Nothing after one of them | `nothing follows "then".` |
| No `then` or `do` | `"if" needs "then".`, `"while" needs "do".` or `"for each" needs "do".` |
| A single quote left open | `a quote isn't closed.` |
| A block quote with no `end quote`, reported at the `block quote` line | `"block quote" has no "end quote".` |
| `end quote` with no block quote open | `"end quote" has no block quote to close.` |
| `memory` with a number that is no slot | `"memory 0" isn't a slot. Slots are numbered from 1 to 4294967295.` |
| More slots than there are numbers | `this file needs more than 4294967295 slots.` |
| A blank line or comment in .festl | `.festl can't have blank lines.` or `.festl can't have comments.` |

**Type errors.** `assign`, `set` and arithmetic report these messages:

| Problem | Message |
|---|---|
| A value of the wrong type | `$counter is a number but received text.` The slot is named as its `assign` declared it, and the value as text, a number, an integer, a decimal, a boolean, a file, a thing or a group |
| A conversion the table in 3.4 doesn't have | `can't convert a boolean to an integer.` |
| An untyped slot that never receives a value, reported at its `assign` | `$x has no type. Give it one with "as", or set a value.` |
| `assign` with no slot | `"assign" needs a slot, such as $name or memory 1.` |
| `free` or `clear` with anything but one slot | `"free" needs one slot, such as $name or memory 1.` |
| `print` with no value | `"print" needs a value.` |
| A slot read or set where it has no `assign` before it | `$total isn't assigned.` |
| Unquoted text that holds a `$name` (3.7) | `use a block quote to insert values.` |
| Printing a file slot, or inserting one into a block quote | `$log is a file and can't be printed. Copy its contents into a text slot first.` or `$log is a file and can't be put into text. Copy its contents into a text slot first.` |
| `assign` with words after the slot other than `as` | `"assign" needs "as" before the type.` |
| `as` with no type, or an unknown one | `"as" needs a type: text, a number, an integer, a decimal, a boolean, a file, a thing or a group.` |
| `set <slot>` with neither `to` nor `from` | `"set" needs "to" or "from" after the slot.` |
| Nothing after `to` or `from` | `"set" needs a value after "to".` |
| Arithmetic on a slot that holds no number | `"add" needs a number slot, but $greeting is text.` |
| Arithmetic with a value that is no number | `"add" needs a number, but received text.` |
| `write` or `append` with anything but a slot before `to` | `"write" needs a slot to write, then "to".` |
| `write` or `append` whose destination is neither `file <path>` nor a slot | `"write" needs "file" and a path, or a file slot, after "to".` |
| `file` with no path after it | `"write" needs a path after "file".` |
| A destination slot that is no file | `"write" needs a file slot after "to", but $total is an integer.` |
| Writing a file slot, a thing or a group | `$log is a file and can't be written. Copy its contents into a text slot first.` |
| `set … from file <path>` into a slot that isn't text | `can't convert a file to an integer.` |
| An untyped slot whose first value is a file slot | `$copy needs a type first: "as text" takes the file's contents, and "as a file" its path.` |
| A line of input set into a file slot | `input can't go into a file slot. Read it into text first.` |
| A slot assigned inside a non-blocking block and still assigned where it ends | `$page is assigned inside the block but not freed before it ends.` |
| A slot from outside a non-blocking block freed, cleared or assigned again inside it | `$page was assigned outside this block, so it can't be freed or assigned again inside it.` |
| A slot whose state where a non-blocking block ends is uncertain | `$page might not be assigned when the block ends.` |
| A slot assigned while it is already assigned | `$total is already assigned.` |
| A slot used, freed or cleared where only some paths leave it assigned | `$total might not be assigned here.` |
| A slot assigned where only some paths leave it freed | `$total might already be assigned here.` |
| A slot that the branches of an `if` leave with different types, reported where the branches meet | `$value is text in one branch but an integer in the other.` |
| A slot assigned inside a loop and still assigned where the body ends | `$line is assigned inside the loop but not freed before it repeats.` |
| A slot assigned before a loop and freed where the body ends | `$line is freed inside the loop, so it is missing when the loop repeats.` |
| A slot whose state where a loop's body ends is uncertain | `$line might not be assigned when the loop repeats.` |

**Block and condition errors.**

| Problem | Message |
|---|---|
| `else` that doesn't follow an `if` or its block's `end` | `"else" has no "if" before it.` |
| `end` with no open block | `"end" has no "start" to close.` |
| An `end` whose label differs from its `start`'s | `"end thing" doesn't match "start counting" on line 3.` |
| A `start` whose block is never closed, reported at the `start` | `"start" has no "end".` |
| More than one word after `start` | `"start" takes one label at most.` |
| A label that isn't a word, or is a keyword or a connector word | `"quote" can't be a block label.` |
| A label that a block around it already uses | `the label "counting" is already used by the block on line 3.` |
| Nothing between `if` and `then`, or `while` and `do`, or beside an `and` | `a condition is missing.` |
| A condition with no comparison | `this condition needs a comparison, such as "equals".` |
| A comparison with nothing on one side | `"equals" needs a value on each side.` |
| An unquoted word in a condition that is no slot, number, `true` or `false` | `text in a condition needs single quotes, as in 'Bob'.` |
| Values of types that can't be compared | `can't compare text with an integer.` |
| `wait for` without exactly one label | `"wait for" needs the label of one non-blocking block.` |
| `wait for` a label no non-blocking block above it has | `no non-blocking block labeled "backup" starts above this line.` |
| `wait for` a block another context started, or one this line is inside | `only the context that started "backup" can wait for it.` |
| `wait for` while holding a lock | `unlock $total before waiting for a block.` |
| A label two non-blocking blocks share | `the label "backup" is already used by the non-blocking block on line 3.` |
| `lock` or `unlock` without slots joined by `and` | `"lock" needs a slot, or slots joined by "and".` |
| `lock` while a lock is held | `unlock $total first, or lock both at once with "lock $total and $count".` |
| A slot named twice in one `lock` | `$total is named twice.` |
| `unlock` of a slot that isn't locked there | `$total isn't locked here.` |
| A lock still held where its block ends, or at the end of the program | `$total is still locked where this block ends.` or `$total is locked on line 4 and never unlocked.` |
| A slot locked outside a block and unlocked inside it | `$total was locked outside this block, so it must be unlocked outside it.` |
| A use of a slot that another context can meet, outside a lock (3.15) | `$total can be used by another context at the same time, so lock it first.` |
| A slot freed or cleared while a block that uses it may be running | `a block that uses $page may still be running; wait for it first.` |
| `env has` without exactly one name after it | `"env has" needs one name.` |
| A request property read, a `respond`, or the http code or a header set outside `on request` | `a request's properties, such as "the path", can only be read inside "on request".`, `"respond" only works inside "on request".` or `the http code and headers can only be set inside "on request".` |
| A `respond`, or the http code or a header set, in a non-blocking block inside `on request` | `"respond" can't be inside a non-blocking block: the request's own block responds.` or `the http code and headers can't be set inside a non-blocking block.` |
| A path through `on request` with no response, reported at its `end` | `"on request" doesn't respond on every path.` |
| A `respond` where a response has been sent, or may have been | `this request has already been responded to.` or `this request might already have been responded to.` |
| A `respond` inside a loop | `a "respond" inside a loop could run more than once, or not at all.` |
| The http code or a header set after the response | `the http code and headers must be set before the response.` |
| A second `on request`, or one inside another block | `a program has one "on request" block, and it is on line 6.` or `"on request" can't be inside another block.` |
| `on route` without a path in single quotes | `"on route" needs a path in single quotes, then "start".` |
| A route's path that breaks a rule of 3.16 | `a route's path starts with "/", as in '/users/:id'.`, `a route's path can't have an empty piece, as in '/users//list'.`, `":1d" can't be a parameter: after the colon comes a name of letters, digits and underscores that starts with a letter.`, `the parameter ":id" is named twice in this route.` or `a route's path can't hold "?", "#" or a tab.` |
| Two routes with the same shape | `this route has the same shape as the one on line 14.` |
| A path through a route with no response | `"on route" doesn't respond on every path.` |
| `on route` inside another block | `"on route" can't be inside another block.` |
| `use route` anywhere but in `on request` itself, or with words after it | `"use route" only works inside "on request", and not in a block inside it.` or `"use route" stands alone: the request itself says which route.` |
| `use route` with no route, or routes with no `use route` | `"use route" needs "on route" blocks to choose from.` or `no "use route" hands requests to the routes: add one inside "on request".` |
| `open port` in a program with no `on request` | `a program that opens a port needs an "on request" block to answer what arrives.` |
| `open port`, `respond with status` or `set the http code` without a whole number | `"open port" needs a whole number.` or `"open port" needs a whole number, but $rate is a decimal.` |
| A port or an http code written out, and out of range | `a port is a number from 1 to 65535.` or `an http code is a number from 100 to 599.` |
| `respond` without `with`, without a value, or `respond with file` without a path | `"respond" needs "with": a value, "status" and a number, or "file" and a path.`, `"respond with" needs a value.` or `"respond with file" needs a path.` |
| A file slot after `respond with` | `$log is a file slot. To send a file, use "respond with file" and its path.` |
| A header's name that isn't one plain word, or a value that isn't text | `"bad:name" can't be a header's name.` or `a header's value is text, but $rate is a decimal.` |
| `get random` with none of its five forms after it, or with a bound that is no number | `"get random" goes on as "text of 8 characters", "uuid", "uuid7", "number between 1 and 6" or "decimal between 0 and 1".`, `a random value takes a number written out, or a slot that holds one.`, `a random value takes numbers, but $name is text.` or `random text has a whole number of characters.` |
| A random number where a typed value is taken and no source can stand | `a random number can't go straight into a property yet: set a slot to it first.`; the same for a group and for arithmetic |
| `request` without a method or an address | `"request" needs a method after it: get, post, put, patch, delete, head or options.` or `a request needs an address after its method, as in "request get https://example.com/users".` |
| An address that is neither written out from `http://` or `https://`, nor one text slot, nor read from the environment | `a request's address starts with http:// or https://, or is a text slot or read from the environment.` or `a request's address is text, but $n is an integer.` |
| Anything after the address but `with` and its options, or an option twice | `after its address a request takes "with" and a body, "headers" and a thing, or "timeout" and a number of seconds, joined with "and".` |
| A body, headers, timeout or reply slot of the wrong type | `a request's body is text, a thing or a group, but $n is an integer.`, `a request's headers are a thing, but $name is text.`, `a request's timeout is a whole number of seconds, but $name is text.`, `a request's reply is a thing, but $name is text.` or `$log is a file, and a request takes text, things, groups and numbers.` |
| A timeout without `seconds`, or outside 1 to 86400 | `a request's timeout is in seconds, as in "with timeout 5 seconds".` or `a request waits from 1 to 86400 seconds, as in "with timeout 5 seconds".` |
| A thing or a group as a value inside a block quote or a request's address | `$user is a thing and can't be put into text. Set a text slot from it first, which gives its JSON.` In .festl: `a value in a block quote is text, a number or a boolean, and memory 1 is a thing.` or `a value in an address is text, a number or a boolean, and memory 1 is none of them.` |
| `open port … with certificate` without both paths, or with a path that is no text | `a port that serves HTTPS reads "open port 443 with certificate cert.pem and key key.pem".`, `a path is text, but $n is an integer.` or `a certificate's path and its key's are written out, read from a text slot, or read from the environment.` |
| A value that starts with a word of the language that begins a kind of value not built yet | `"get" starts a kind of value that can't be transpiled yet. If it is meant as text, put the text in single quotes.` |
| `input remains` with more beside it | `"input remains" takes nothing else.` |
| A boolean compared by size | `booleans can only be compared with "equals" or "does not equal".` |
| A property of a slot that is no thing | `$t is text, and only a thing has properties.` |
| A name a property can't have | `a property's name is one word of letters, digits, "_" and "-", and not a word that conditions use, such as "and".` |
| `set` with neither a slot nor a property after it, or a property with no `to` or `from` | `"set" needs a slot or a property, as in "set $name to Bob" or "set name of $user to Bob".` or `"set" needs "to" or "from" after the property.` |
| A property read into a file | `a property is read into text, a number, a boolean, a thing or a group, but $f is a file.` |
| `set` with a thing or a group as its target and a value it can't be read from | `a thing takes its properties one at a time, as in "set name of $user to Bob", comes from "index … of" a group, or is read from JSON text with "from".` or `a group takes its items one at a time, with "add", or is read from JSON text with "from".` |
| The names of a property of a property past 255 bytes together | `the names of a property of a property are 255 bytes at most together.` |
| A property compared with a thing, a group or a file | `can't compare a property with a thing.` |
| `has` or `is empty` after a slot that is no thing | `$t is text, and only a thing has properties.` or `$t is text, and only a thing or a group can be empty.` |
| A group assigned without what it holds | `say what the group holds, as in "a group of text": a group that takes its type from its first item can't be transpiled yet.` |
| `add` with a value the group doesn't hold | `$names is a group of text, so it can't take an integer.` |
| `remove` that doesn't fit its pattern, names no group, or has no whole number | `"remove" needs a place and a group, as in "remove index 1 of $names".`, `"remove" needs a group, but $n is an integer.` or `"remove index" needs a whole number, such as 1 or an integer slot.` |
| `count of` without one group, of a slot that is no group, or into a slot that is no integer | `"count of" needs one group, such as $names.`, `"count of" needs a group, but $t is text.` or `"count of" gives an integer, but $t is text.` |
| `for each` that doesn't fit its pattern, or goes over no group | `"for each" needs a type, "in" and a group, as in "for each text in $names do".` or `"for each" needs a group, but $n is an integer.` |
| `for each` with a type the group doesn't hold, or one that is no plain type | `$names is a group of text, not of integers.` or `"for each" goes over text, integers, decimals, booleans or things.` |
| `this` outside a `for each` loop | `"this" is read inside a "for each" loop. If it is meant as text, put the text in single quotes.` |
| `add` of a thing to a group that holds something else, or of something else to a group of things | `$t is a group of text, so it can't take a thing.` or `$g is a group of things, so it can't take text.` |
| `index … of` or `extract` that doesn't fit its pattern, has no whole number, names no group of things, or goes into a slot that is no thing | `"index … of" needs a place and a group, as in "index 1 of $users".`, `"extract" needs a place, a group and a slot, as in "extract index 1 of $users to $first".`, `"index" needs a whole number, such as 1 or an integer slot.`, `"index … of" needs a group of things, but $t is a group of text.` or `"index … of" gives a thing, but $n is an integer.` |
| `position of` that doesn't fit its pattern, or has the wrong types | `"position of" needs a thing and a group, as in "position of $user in $users".`, `"position of" needs a thing, but $n is an integer.` or `"position of" gives an integer, but $t is text.` |
| A group freed on the line of an `if` or a loop while a slot shows one of its things | `$u shows a thing of $g and is freed with it, which takes a line of its own: free the group inside "start" and "end".` |
| A group changed inside a loop over it | `$names is being looped over, so it can't change here.` |
| `connect` without a database, or `connect to sqlite` without a path or with a path that isn't text | `"connect" needs a database, as in "connect to sqlite app.db".`, `"connect to sqlite" needs the path of a database file.` or `a database's path is text, but $n is an integer.` |
| `query` with nothing after it | `"query" needs its SQL after it, on the same line.` |
| A thing, a group or a file as a query's value | `a query's values are text, numbers and booleans, but $user is a thing.` |
| A query's rows set into a slot that is no group of things | `"a query" needs a group of things, but $n is an integer.` |
| `changed rows` set into a slot that is no integer | `"changed rows" gives an integer, but $name is text.` |
| `disconnect` with anything after it | `"disconnect" stands alone.` |
| Reading an attempt where none has ended, by a label none carries, from inside it, or from another context | `no attempt ends above this line in the same context.`, `no attempt labeled "load" starts above this line.`, `the attempt "load" has not ended here, so there is nothing to read yet.` or `the attempt "load" is in another context, and only its own can read it.` |
| Two attempts with one label | `the label "load" is already used by the attempt on line 3.` |
| A second `on error`, or one inside a block | `a program has one "on error" block, and it is on line 3.` or `"on error" can't be inside another block.` |
| `the message` or `the line` outside `on error`, or in a block inside it | `"the message" and "the line" are a failure's, and can only be read inside "on error", outside any block inside it.` |
| An attempt's message or line set into a slot of another type | `an attempt's message is text, but $n is an integer.` or `an attempt's line is an integer, but $name is text.` |
| `respond` or `use route` inside an attempt | `"respond" can't be inside an attempt. Respond after it, so that no failure can come after the response.` or `"use route" can't be inside an attempt, since the route responds.` |
| `stop loop` for a loop outside the attempt it is in | `"stop loop" can't leave an attempt: an attempt is left through its end.` |
| `stop loop` with no loop around it in its context, with more than one label, or with a label no loop around it carries | `"stop loop" has no loop around it.`, `"stop loop" takes one label at most.` or `no loop labeled "rows" is around this line.` |
| `stop loop` where a slot isn't as the loop found it | `$line isn't as it was when the loop began. Free it or assign it before "stop loop".` |

In these messages a loop's own item and index are named `"this"` and `"this index"`.

**.festl errors.** Phase 2 reports type errors in the words of the table above, naming slots as `memory N`, and these of its own:

| Problem | Message |
|---|---|
| An `assign` with no type | `.festl needs a type in every assign.` |
| An `assign` whose type is missing, unknown or `a number` | `"as" needs a type: text, an integer, a decimal, a boolean, a file, a thing or a group.` |
| An arithmetic line that doesn't fit its pattern | `"add" needs a value, "to" and a slot.` |
| A slot written as a value without `get` | `.festl reads a slot with "get memory 1 as <type>".` |
| A `get … as <type>` that names the wrong type | `memory 1 is an integer, but this line reads it as text.` |
| A condition with more than 21845 comparisons | `this condition has too many comparisons.` |
| A whole number past 64 bits, or a decimal past what a decimal holds | `"99999999999999999999" is too large for an integer.` or `… for a decimal.` |
| A `{` or `}` in a block quote or a query that is neither doubled nor part of `{get memory N as <type>}` | `a brace in a block quote must be doubled, or hold "get memory N as <type>".`, or `a brace in a query …` |
| A file too large for the format's 32-bit offsets, or text with more than 32767 parts | `this program is too large for one .fnb file.` |
| A group freed while a slot that shows one of its things is assigned | `memory 2 shows a thing of memory 1, so free it before the group.` |
| A property set or read without its type | `.festl sets a property with "set <name> of memory 1 as <type> to <value>", with text, an integer, a decimal, a boolean, a thing or a group as the type.` or `.festl reads a property with "get <name> of memory 1 as <type>", with text, an integer, a decimal, a boolean, a thing or a group as the type.` |
| A property set with a value of another type than the line names | `this line sets the property as an integer, but received text.` |
| A property read as another type than the slot it goes into, or as anything but text where only text can stand | `memory 2 is an integer, but this line reads the property as text.` or `a property is read as text here: write "as text".` |
| A group assigned without what it holds | `.festl says what a group holds, as in "a group of text".` |
| A `for each` that doesn't name its group and its two slots | `.festl writes "for each <type> in memory 1 as memory 2 at memory 3 do", with text, integer, decimal, boolean or thing as the type.` |
| A `for each` whose item or index slot is assigned already, or is the group, or whose two slots are one | `"for each" needs two slots of its own, not assigned, for the item and its index.` |
| A `stop loop` followed by anything but a count | `.festl writes "stop loop", or "stop loop" and how many loops out.` |

**.fnb errors.** A header problem reads `program.fnb: <reason>`, and a problem in an instruction reads `program.fnb, instruction 3: <reason>`:

| Problem | Reason |
|---|---|
| Too short for a header, or the wrong magic number | `this isn't an FNB file.` |
| A major version other than the loader's, or a newer minor version | `this is FNB version 1.0, and this festina reads version 0.1 and older.` |
| Flags or reserved bytes that aren't zero, or a section that is misplaced, overlaps another or has a broken size | `the header is damaged.` |
| An opcode with no handler | `unknown opcode 0x7777.` |
| A reserved field that isn't zero, or a flag the opcode doesn't use | `the instruction is damaged.` |
| Operands outside the operand section | `its operands lie outside the file.` |
| The wrong number of operands | `MEMORY_SET_INTEGER has the wrong number of operands.` |
| A slot number of 0, past 32 bits, or above the header's highest ID | `memory 9 is no slot of this file.` |
| A slot used with no assign before it | `memory 2 isn't assigned.` |
| A slot of the wrong type for the opcode | `memory 2 is text, but MEMORY_SET_INTEGER needs an integer.` |
| A CONNECT\_POSTGRES whose pool size is outside 1 to 1000 | `a pool holds from 1 to 1000 connections.` |
| A text constant outside the constant data, or not UTF-8 | `its text lies outside the file.` or `its text isn't valid UTF-8.` |
| A boolean constant other than 0 or 1, a decimal constant that isn't finite, or an unknown kind of text part | `its constant is damaged.` |
| A REQUEST whose method, kinds or count of operands are none it can have | `the instruction is damaged.` |
| A REQUEST whose written address doesn't start with a constant that begins `http://` or `https://`, or has a constant with a space in it | `its address is damaged.` |
| A REQUEST whose constant timeout is outside 1 to 86400 | `a request waits from 1 to 86400 seconds.` |
| A random value whose number is not within the constants, or whose numbers written out are out of order or a count below 0 | `its number lies outside the file.` or `its random value's numbers are out of range.` |
| A condition whose comparison is no comparison opcode, or sets bits it shouldn't | `its condition is damaged.` |
| An ELSE outside an IF, a second ELSE, or an END with nothing to close | `ELSE has no IF to belong to.` or `END has nothing to close.` |
| A block still open where the file ends, reported without an instruction | `a block is never closed.` |
| While reverse transpiling: text that .festl has no way to spell (section 8) | `its text can't be written in .festl.` |
| A slot assigned while assigned, or assigned or used where only some paths assign it | `memory 2 is already assigned.`, `memory 2 might already be assigned here.` or `memory 2 might not be assigned here.` |
| A file slot used in a way its assign's flags don't allow | `memory 2 isn't opened for reading.`, `… for writing.` or `… for appending.` |
| A WAIT that doesn't name an earlier NONBLOCKING block started by the same context and already closed | `WAIT names no block this context started.` |
| A slot from outside a NONBLOCKING block freed or cleared inside it | `memory 2 was assigned outside this block.` |
| A LOCK, UNLOCK or WAIT that breaks a rule of 3.15 | `LOCK while memory 2 is locked.`, `LOCK names memory 2 twice.`, `memory 2 isn't locked here.`, `memory 2 was locked outside this block.`, `memory 2 is still locked where this block ends.`, `memory 2 is locked and never unlocked.` or `WAIT while memory 2 is locked.` |
| An ON\_ROUTE whose path breaks a rule, or has the shape of an earlier one | `its path is no route's path.` or `this route has the same shape as the one at instruction 4.` |
| A route opcode out of place | `ON_ROUTE belongs outside every block.`, `USE_ROUTE belongs inside ON_REQUEST, and not in a block inside it.`, `USE_ROUTE in a program with no ON_ROUTE.` or `ON_ROUTE in a program with no USE_ROUTE.` |
| A request opcode that breaks a rule of 3.16 | `RESPOND_TEXT belongs inside ON_REQUEST, and not in a block inside it.`, `a request must get one response on every path.`, `SET_STATUS comes after the response.`, `a program has one ON_REQUEST, outside every block.` or `OPEN_PORT in a program with no ON_REQUEST.` |
| A use of a shared slot outside a lock, or a slot freed under a block that uses it | `memory 2 can be used by another context at the same time, and isn't locked.` or `a block that uses memory 2 may still be running.` |
| A slot that branches leave with different types, or whose state changes across a loop body or a non-blocking block, or between a loop's start and a STOP\_LOOP | `memory 2 has a different state on each path.` |
| A MEMORY\_ASSIGN\_GROUP that holds no plain type | `the instruction is damaged.` |
| A FOR\_EACH whose item or index slot is assigned already, or whose two slots are one | `FOR_EACH needs two slots of its own for the item and the index.` |
| A FOR\_EACH or GROUP\_ADD of a type the group doesn't hold | `memory 1 is a group of an integer, but FOR_EACH goes over another type.` or `memory 1 is a group of an integer, but GROUP_ADD_DECIMAL adds a decimal.` |
| A group added to, removed from, freed or cleared inside a FOR\_EACH over it | `memory 1 is being looped over, and can't change here.` |
| A QUERY\_ROWS whose group doesn't hold things | `memory 1 is a group of an integer, but QUERY_ROWS gives things.` |
| What reads an attempt naming none that ended above it in its context | `it names no attempt that ended above it in this context.` |
| A second ON\_ERROR, or one inside a block | `a program has one ON_ERROR, outside every block.` |
| The failure's message or line read outside ON\_ERROR, or in a block inside it | `PRINT_TEXT reads a failure, and belongs inside ON_ERROR, and not in a block inside it.` |
| A response, a route's turn or a STOP\_LOOP that would leave, inside an attempt | `RESPOND_TEXT can't be inside an attempt.` or `STOP_LOOP can't leave an attempt.` |
| A STOP\_LOOP that names no WHILE or FOR\_EACH open around it in its context | `STOP_LOOP names no loop around it.` |
| A group freed or cleared while a slot that shows one of its things is assigned | `memory 1 shows a thing of memory 4, and is freed before it.` |
| GROUP\_INDEX, GROUP\_EXTRACT or GROUP\_POSITION on a group that holds no things | `memory 5 is no group of things, which GROUP_INDEX needs.` |
| A property operand whose slot holds no thing, or an IS\_EMPTY whose slot holds neither a thing nor a group | `memory 2 is an integer, but PRINT_TEXT needs a thing.` or `memory 3 is text, but IS_EMPTY needs a thing or a group.` |
| A property operand whose name is not a word a property can have | `the instruction is damaged.` |

**Run-time failures.** These stop the program (7), each after `program.fest, line N: `, or after `program.fnb, instruction N: ` when the file carries no source lines:

| Problem | Message |
|---|---|
| Text that isn't a number or a boolean, converted to one | `can't convert 'abc' to an integer.`, `… to a decimal.` or `… to a boolean.` |
| A decimal too large for an integer | `1.5e+25 is too large for an integer.` |
| An integer result past 64 bits | `the result is too large for an integer.` |
| Dividing by zero | `can't divide by zero.` |
| Random text with a count below 0, or a random number whose first bound is greater than its second | `random text can't have -3 characters.` or `a random number runs from the lower bound to the higher, and 6 is greater than 1.` |
| The system giving no random bytes | `the system gave no random bytes.`; no attempt catches it |
| `remove index` or `extract index` of a place the group doesn't have | `the group has no item 3: it holds 2.` |
| Text that isn't JSON, or JSON a thing or a group can't hold | `can't read this text as JSON: there is no value here, at character 7.`; the middle part says what is wrong, such as `a thing is read from an object, which starts with "{"`, `a list holds null, and a group has no gaps`, `a list holds text, but the group holds integers` or `something follows the value` |
| A thing with two properties that differ only in case, when either is read or set | `the thing has both "Name" and "name", which differ only in case.` |
| A property of a property whose way holds no thing, or is missing when it is set | `"a" holds no thing, so it has no "b".` or `"a.b" can't be set: part of it is missing.` |
| A property that holds a thing or a group, read as text or a number, or one that holds neither, read as a thing or a group | `"v" is a thing, so it can't be read as text or a number. Read it into a slot of its own type first.`, `"n" is an integer, not a thing.` or `"l" holds integers, but the group holds text.` |
| A thing set to hold itself | `a thing can't hold itself.` |
| A database file that can't be opened, or is no database | `can't open the SQLite database at /data/app.db: unable to open database file.`; the last part is SQLite's own message |
| A PostgreSQL server that can't be reached or refuses, or a connection string that is none | `can't connect to PostgreSQL at localhost: connection refused.`, with the server's own message where it gives one, or `can't connect to PostgreSQL: the connection string is empty.` |
| A PostgreSQL connection to a server elsewhere that would not be encrypted | `db.example.com does not offer an encrypted connection; run with --allow-unencrypted-postgres to connect without one.` or `sslmode=disable leaves the connection to db.example.com unencrypted; run with --allow-unencrypted-postgres to allow that.` |
| A PostgreSQL server whose certificate is refused, or that offers no encryption where the connection string asks for it | `can't connect to PostgreSQL at db.example.com: its certificate is for another host.`, with the other reasons of 3.18, or `… the server doesn't offer an encrypted connection, which sslmode=require asks for.` |
| Encryption in a program built without the tls kit | `this needs the tls kit, which this program was built without.` |
| A connection the PostgreSQL server ends during a query | `query failed: the connection to the database was lost.`; later queries find no database connected |
| A query with no database connected | `no database is connected: "connect" comes before a query.` |
| A query the database refuses | `query failed: no such table: userz.`; the last part is the database's own message |
| A query with more than one statement, with no SQL, or with a value where SQL takes none | `query failed: a query runs one statement, and this SQL has more than one.`, `query failed: there is no SQL to run.` or `query failed: a value can only stand where SQL expects a value.` |
| A row with a column of bytes that are no text | `query failed: column "photo" holds bytes that are no text, which can't be read yet.` |
| Waiting for a block that failed, in a program with `on error` | `the block this line waited for failed: can't read notes.txt: it doesn't exist.` |
| Things and groups inside one another more than 1,000 deep | `things and groups are nested too deeply.` |
| Reading input when none remains | `there is no more input to read.` |
| Every context waiting, with nothing left that could end a wait | `the program is waiting for something that can never happen.` |
| A port that can't be opened | `can't open port 8080: it is already in use.`, `can't open port 80: permission was denied.` or `a port is a number from 1 to 65535, not 70000.` |
| An HTTPS port whose certificate or key can't be used | `can't open port 443: can't read the certificate in cert.pem.`, `can't open port 443: can't read the key in key.pem.`, `can't open port 443: the key in key.pem doesn't belong to the certificate in cert.pem.` or `can't open port 443: the certificate's path is empty.` |
| An http code out of range, from a slot | `an http code is a number from 100 to 599, not 700.` |
| An environment variable that exists twice, differing only in case | `the environment has both PORT and port, which differ only in case.` |
| A file that can't be read | `can't read notes.txt: it doesn't exist.` |
| A file that can't be written | `can't write reports/notes.txt: its folder doesn't exist.` |
| Other reasons a file can't be read or written | `…: permission was denied.`, `…: it is a folder.`, or the operating system's own words |
| A handle used before it has a path | `this file slot has no path yet.` |
| A path that is empty, holds a zero byte, or starts with `~/` when the home folder isn't known | `the path is empty.`, `a path can't hold a zero byte.` or `can't find the home folder.` |
| No memory left | `out of memory.` |

## 6. FNB compiler and LLVM backend

The Festina compiler, written in C, turns FNB instructions into LLVM IR; it never parses source or resolves names. Compiled code calls the Festina runtime library, `libfestrt`, a small C library for printing, growing text, secure clear, file handles, conversions, error messages, the event loop, the SQLite library, a PostgreSQL client and the Mbed TLS library. `libfestrt` is linked into every AOT executable, so compiled programs need nothing installed; in JIT mode it is part of `festina` itself.

**TLS.** The tls kit includes Mbed TLS, statically linked as the sqlite kit includes SQLite, for HTTPS requests, HTTPS serving and encrypted PostgreSQL connections. Its source is in the repository, in `third_party/mbedtls`, unchanged from the release, so building Festina needs nothing more installed. It speaks TLS 1.2 and 1.3 and checks certificates against the operating system's trusted roots: the CA bundle file on Linux, or the file `SSL_CERT_FILE` names, the Keychain on macOS and the certificate store on Windows. Each compiled program that uses the kit carries its own copy, so a security fix in Mbed TLS reaches compiled programs only when they are rebuilt. Festina stays on one Mbed TLS release line, 3.6, the long-term support line, and upgrades on purpose, since its major versions change its interface. A server's side never waits inside the kit: reading and writing come back at once and say whether the connection must first become readable or writable, so encrypted connections share the http kit's event loop with plain ones. The kits don't call each other: the tls kit hands `libfestrt` a table of its functions when a program that uses it starts to need them, and the other kits ask `libfestrt` for that table, which a program built without the kit doesn't have (3.27). Mbed TLS takes its random bytes from the runtime's secure source (3.20). The library is built with its default configuration but for what `src/runtime/festkit_tls_config.h` changes: its guards for use on several threads are on, with POSIX threads, because requests to other servers run on the pool's threads (6.6), and its tests of itself are left out. A client's side of the kit may be used from several threads at once, each with a connection of its own; a server's side belongs to the program's thread.

**Attempts.** ATTEMPT opens a block that ends at its END. FNB keeps no labels: what reads an attempt names it by the index of its ATTEMPT instruction, as WAIT names a block, and the loader checks that the attempt has ended above the instruction, in the same context. A .festl file written back from FNB gives an attempt a label, `attempt_1` for the first attempt and so on, only where a line reads one that is not the last to have ended.

Inside an attempt, the compiler follows each instruction with a check that jumps to the attempt's end, and `libfestrt` hands the failure back to compiled code instead of stopping the program: the function that met the failure keeps its message, returns at once, and leaves what it was given usable. There is no unwinding and no `setjmp`. Compiled code tells `libfestrt` when it enters and leaves an attempt, and a context that pauses inside one is inside it again when it goes on. Where a failed attempt ends, it takes the message and the line into its own storage, in the frame of the function it sits in; frees the slots assigned inside it and the items of loops inside it; and gives back the locks the context took inside it. Code outside attempts compiles exactly as before, so attempts cost nothing where they aren't used; the one exception is that a program with any attempt no longer tells LLVM that the two arithmetic failures never return.

**On error.** ON\_ERROR opens a block that compiles to a function of its own, like ON\_REQUEST, and is handed to `libfestrt` where its END is. In a program that has one, failures are kept everywhere but inside that block, and every instruction is followed by the check: outside an attempt it jumps to the end of the function's work, which answers 500 for a request's or a route's block, hands the failure to `libfestrt`, and ends as the function would have, releasing what its slots hold. `libfestrt` gives back the context's locks, notes a failed block for whoever waits for it, sets the exit code to 1 for the main program, and starts the `on error` function in a new context that holds the message and the line. The message and the line are value sources 12 and 13, read like a request's properties. A program without ON\_ERROR compiles as before.

**Tasks.** Each task compiles to one private function, with its own slots in that function's frame. The O2 pipeline copies a task's body into the lines that run it wherever that is faster, so a small task costs no call, and a task run from only one line is always copied in. The transpiler never copies tasks itself, which keeps executables small and lets LLVM choose.

**Patterns.** The compiler reads each pattern's regular expression from FNB, builds a deterministic state machine for it, and emits that machine as native code: one function per pattern, a loop over the text with a branch per state. No regular-expression library is linked, nothing is interpreted while the program runs, and a search never backtracks, so its time grows only with the length of the text.

### 6.1 Instruction dispatch

A table indexed by opcode maps each opcode to the handler that generates its LLVM IR. The compiler checks each opcode against the table's range, and for a missing handler, before indexing. Handlers generate IR; they never execute instructions one at a time like an interpreter. Comparisons live inside IF and WHILE operands, so `compile_if` and `compile_while` emit them, and reads are slot operands of the instruction that uses them. The excerpt below follows the master list in 5.6.

```c
typedef void (*InstructionHandler)(
    CompilerContext *ctx,
    const Instruction *instruction
);

InstructionHandler instruction_table[] = {
    [OP_MEMORY_ASSIGN_TEXT]    = compile_assign_text,
    [OP_MEMORY_ASSIGN_INTEGER] = compile_assign_integer,
    [OP_MEMORY_ASSIGN_DECIMAL] = compile_assign_decimal,
    [OP_MEMORY_SET_TEXT]       = compile_set_text,
    [OP_MEMORY_SET_TEXT_PARTS] = compile_set_text_parts,
    [OP_MEMORY_SET_INTEGER]    = compile_set_integer,
    [OP_MEMORY_SET_DECIMAL]    = compile_set_decimal,
    [OP_ADD_INTEGER]           = compile_add_integer,
    [OP_DIVIDE_DECIMAL]        = compile_divide_decimal,
    [OP_PRINT_TEXT]            = compile_print_text,
    [OP_PRINT_TEXT_CONSTANT]   = compile_print_text_constant,
    [OP_PRINT_INTEGER]         = compile_print_integer,
    [OP_PRINT_DECIMAL]         = compile_print_decimal,
    [OP_READ_INPUT_TEXT]       = compile_read_input_text,
    [OP_WRITE_TEXT]            = compile_write_text,
    [OP_APPEND_TEXT]           = compile_append_text,
    [OP_READ_FILE_TEXT]        = compile_read_file_text,
    [OP_MEMORY_FREE]           = compile_free,
    [OP_MEMORY_CLEAR]          = compile_clear,
    [OP_IF]                    = compile_if,
    [OP_WHILE]                 = compile_while,
    [OP_ELSE]                  = compile_else,
    [OP_END]                   = compile_end,
};
```

### 6.2 Compiler context

Each handler receives a context holding the LLVM context, module and IR builder; memory metadata; type information; constant-data references; the current function and basic block; a stack of open blocks (IF, ELSE, WHILE, FOR\_EACH, NONBLOCKING, ON\_REQUEST, ON\_ROUTE, ATTEMPT and ON\_ERROR), so each ELSE and END finds its match; and the error state.

### 6.3 Memory slots

**Things.** A thing's slot holds a pointer to the thing, which `libfestrt` allocates: its properties in the order they were first set, each with its name, its type code and its value. Things are counted, so one that two holders share lives until both let go of it. A group of things holds pointers; `add`, `index … of` and a loop's step each make the slot and the group hold the same thing, and `extract` passes the group's hold to the slot. `clear` zeroes a thing's values only when the group was its last holder. A property that holds a thing is one more holder of it, and a property that holds a group owns a copy. A group read from JSON that is still empty holds no type until its first item. A property is found by going through the names, ignoring case. A thing still assigned where its function ends is released there.

**Groups.** A group's slot holds a record of its items, how many there are, how many it has room for and the type code of what it holds. The items sit side by side in one allocation that `libfestrt` doubles as it fills: 8 bytes for each integer or decimal, 1 for each boolean, and a text record for each text, which owns its own bytes. A FOR\_EACH asks `libfestrt` for the next item each time round, giving it the type the loop was compiled for; a group that holds another type by then gives it nothing, so a loop never reads an item as the wrong shape. The loop's text item is released where the loop ends, including where a STOP\_LOOP leaves it. A group still assigned where its function ends is released there.

Slots are logical allocations. The implementation tracks each slot's size, current length, type, assignment state, alignment and ownership. LLVM may keep a slot's value in registers, except for slots that are ever cleared (6.4).

Each `assign` gets a stack allocation in the program's function: 8 bytes for an integer or a decimal, 1 for a boolean, and for text a record of its buffer, its length in bytes and its capacity, which `libfestrt` grows as needed. A slot starts at its default value (3.3). Text that is set to its own value followed by more, as in a block quote that starts with `$text`, grows in place, so building text a piece at a time in a loop takes time in proportion to the text, not to its square. Text still assigned when the program ends is released.

### 6.4 Secure clear

`clear` zeroes memory before releasing it with LLVM's `memset` intrinsic, its volatile flag set, which optimization can never remove and which needs no C library call. Every slot that is ever cleared stays in memory: its loads and stores are volatile, so the optimizer never moves it into registers, and whenever its text grows libfestrt zeroes the old buffer before releasing it. Values may still pass briefly through CPU registers while in use; `clear` zeroes memory, not registers.

### 6.5 Code generation and optimization

The prototype compiles the main program as one function, and each non-blocking block as one more (6.6), so LLVM can optimize across instructions. The default level is O2 and is configurable. The pipeline includes constant propagation, dead-code elimination, memory-to-register promotion, instruction combining, inlining, control-flow simplification and loop optimizations.

The backend uses only LLVM's C API, with no C++ bridge: ORC LLJIT from `llvm-c/LLJIT.h` for JIT, `LLVMRunPasses` with `default<O2>` for optimization, and `LLVMTargetMachineEmitToFile` for AOT object files, which the system linker then links into an executable.

**Native executables.** `--compile` writes the program as one object file, with a `main` that runs it, and links that with `libfestrt.a`, the runtime as a static library, which sits in the same folder as the `festina` executable. The link is done by the system's C compiler driver, `cc`, so `--compile` needs one installed; it links the system's thread library too, for the file pool of 6.6. Each kit the program uses (3.27) is one more static library beside `festina`, named `libfestkit_http.a`, `libfestkit_tls.a`, `libfestkit_postgres.a`, `libfestkit_sqlite.a` and `libfestkit_json.a`, and only those are linked. `libfestrt` reaches a kit only through the functions compiled code calls, so a program that uses no kit links none, and another program can embed `libfestrt` with just the kits it needs. JIT code is tuned to the processor it runs on; a compiled executable is built for the platform's baseline processor, so it runs on any machine of the same kind. The object file is position-independent, as current linkers expect.

### 6.6 Non-blocking execution

**What is built.** Each NONBLOCKING block compiles to a coroutine of its own, and so does the main program when it holds any concurrency opcode; a program without one compiles as a plain function. A coroutine's slots live in its frame, and a block reaches the slots of the contexts around it through pointers handed to it when it starts. Starting a block calls it, and it runs until its first wait. `libfestrt` keeps a queue of contexts that are ready to go on and resumes them one at a time, so compiled code never runs on two threads at once. A file read or written by path inside a block is handed to a small pool of threads, sized to the processor's cores and started on first use, and the block goes back on the queue when the work is done. The pool works on a copy of the text it writes, and what it reads goes into the slot once the block is resumed, so no thread but the program's own touches a slot. LOCK is a record of which slots are held, each known by where it is kept, which is one place for every context that shares it; LOCK takes all its slots or none, and a context that finds one held waits, in the order the contexts asked, until an UNLOCK frees what it needs. A context that reaches its end pauses until the blocks it started have ended, and only then gives up its frame. The pool uses the operating system's own threads, so nothing new is linked.

**Serving.** The http kit (3.27) holds the sockets and the event system that watches them, which on Linux is epoll. `libfestrt` knows none of it: the kit hands it one function to call when no context is ready, and that function accepts connections, reads requests and writes responses, all on the program's own thread. The ON\_REQUEST block compiles to a coroutine, as a non-blocking block does, and the kit starts it once for each request that has arrived whole; the request's properties are read from the bytes it arrived in. A response is handed to the kit and goes out as the client takes it, so a handler never waits for a slow client. `respond with file` has the file read by the pool while the handler is paused. The main program doesn't end while a port is open: the kit holds it as a block it had started would.

**Routes.** Each ON\_ROUTE block compiles to a private coroutine, and USE\_ROUTE to a matcher the compiler writes out as native code from the program's routes: it walks the path piece by piece, tries exact pieces before parameters, and starts the one route that matches and waits for it, or responds with 404. No routing table is looked up while running, and no pattern library is used. Inside a route, a parameter its path names is read as the piece at that place in the request's path, which is known when the route is compiled.

Each NONBLOCKING block, each request an ON\_REQUEST block handles, and each run of ON\_ERROR, compiles to an LLVM coroutine, a function that can pause partway and resume later. At each non-blocking I/O call, and at a LOCK that has to wait, the block pauses instead of holding a thread. `libfestrt` runs one event loop per program, which watches network connections with the platform's own system (epoll on Linux, kqueue on macOS, IOCP on Windows) and resumes a block when its data is ready. File operations run on a small thread pool sized to the number of CPU cores, since most systems cannot read files without blocking. None of this adds a dependency.

**Requests to other servers.** The http kit builds a request a piece at a time as compiled code hands it the method, the address, the body, the headers and the timeout, and then carries it out with plain blocking calls: look the host up, connect, set up TLS through the tls kit's table, write, read, follow redirects. The main program outside every context does that where it stands. A context hands the same work to the runtime's pool with `festrt_work_start` and pauses, and is resumed when the work is back, so the program's thread never waits on another server. Work that waits like this gets a thread of its own beside the ones file work uses, up to 64 threads in all; requests beyond that wait their turn. The work touches nothing but its own request and never fails the program from its thread: it writes down what went wrong, and the program's thread turns that into the reply's `error` or into a failure.

## 7. Execution modes

One executable, `festina`, picks its path from the file extension.

| Command | What happens |
| --- | --- |
| `festina program.fest` | Run phase 1 and phase 2, generate IR, optimize, JIT-compile, run |
| `festina program.festl` | Run phase 2, then the same |
| `festina program.fest --save-fnb` | The same as `festina program.fest`, and keep the .fnb file |
| `festina program.fnb` | Load and validate FNB, generate IR, optimize, JIT-compile, run |
| `festina program.fest --compile` | Build a standalone native executable; also works on .festl and .fnb |
| `festina program.fnb --to-festl` | Write literal .festl source |
| `festina program.fest --to-festl` | Run phase 1 only, and write `program.festl` beside the source |
| `festina program.fest --save-fnb --no-run` | Write `program.fnb` without running; also works on .festl |
| `festina program.fuse` | Fuse the .fest files it includes into one program (3.26), then the same as `festina program.fest`; every flag above works on .fuse |
| `festina doctor` | Check that this machine can run Festina programs, and say how to fix what can't |
| festina app.fest --allow-unencrypted-postgres | Run, allowing unencrypted connections to PostgreSQL servers off the local machine; compiled programs accept the same flag |

A compiled executable needs no Festina compiler: `libfestrt` and the kits the program uses (3.27) are linked into it, so it runs with nothing installed.

**`--compile`** writes the executable beside the program, under its name without the ending: `report.fest` gives `report`, replacing a file of that name. It checks the program exactly as running it would, and writes nothing when the program has errors. A run-time failure in the executable reads as it does under `festina`: by line, with the source's file name, when it was compiled from .fest or .festl, and by instruction when it was compiled from .fnb. The executable exits with 0, or with 1 after a failure.

When `--compile` can't finish, it says why and exits with 1: `festina: can't find libfestrt.a beside festina, in /usr/local/bin.`, `festina: --compile needs the C compiler "cc" to link with, and it wasn't found. Install gcc or clang.`, or `festina: linking report failed.` after the linker's own words.

**`festina doctor`** checks the things a first setup most often gets wrong, one per line, and says how to fix each one that fails:

```
ok    LLVM 18.1.3
ok    native code for x86_64-pc-linux-gnu
ok    a test program compiled and ran
ok    a non-blocking block paused and went on
ok    linker found: cc (needed by --compile)
ok    runtime library found: /usr/local/bin/libfestrt.a (needed by --compile)
ok    trusted certificate authorities found: /etc/ssl/certs/ca-certificates.crt (needed by encrypted connections)
```

A check that fails starts with `FAIL` in place of `ok`, and the next line, indented, says how to fix it. The command exits with 0 when this machine can run programs and 1 when it can't. The last three checks don't decide that: only `--compile` needs the linker and the runtime library, and only a connection whose certificate is checked needs the list of authorities, so a missing one is reported and the exit code stays 0.

**Run-time failures.** A failure that can only happen while running, such as a missing file, text that isn't a number, or a write into a missing folder, stops the program, unless an attempt catches it or the program has on error (3.22). The message goes to standard error in the format of 5.7, for example `report.fest, line 12: can't convert 'abc' to an integer.` A .fnb file without source locations reports the instruction number instead; JIT runs from .fest always keep source locations. Open files are flushed and closed first, and the program exits with code 1.

## 8. Reverse transpilation

`--to-festl` rebuilds .festl from FNB, using memory numbers because FNB stores no names.

Original .fest:

```
assign $counter as a number
set $counter to 32
print $counter
```

Reverse-transpiled .festl:

```
assign memory 1 as an integer
set memory 1 to 32
print get memory 1 as an integer
```

The output keeps instruction order, memory IDs, types, literal values, comparisons, logical operations and control flow. A one-statement `if`, `else`, `while`, `for each`, `without blocking` or `attempt` body comes out on the same line, and a longer body, an empty one, or one that is itself a block as `start` … `end`, indented by 4 spaces. An `else` that holds nothing but an `if` comes out as `else if`. Keywords come out in lowercase. Names and comments come back only when debug metadata kept them; block labels never do.

**Values.** Text comes out unquoted when that reads back the same, as in `set memory 2 to Hello World`. It is put in single quotes when it is empty, starts or ends with a space, holds a tab, a `$`, or an apostrophe at the start of a word, or starts with a word that would be read as something else (`get`, `memory`, `block`, `input` or `file`). Text in a condition is always quoted. Text with a line break comes out as a block quote, and so does every text built from parts, with literal braces doubled. A decimal always shows a decimal point, as in `2.0`, and is written in full, never in scientific form, with the fewest digits that read back as the same number.

**Text that reads as something else.** Text that starts with `the` or `status` comes out in single quotes, as text that starts with `get` or `file` does, so it reads back as text and not as a request's property or a status.

**Loops.** A FOR\_EACH comes back in its .festl form, `for each text in memory 1 as memory 4 at memory 5 do`, and a read of the loop's item or index as a read of that slot. A STOP\_LOOP comes back as `stop loop`, or `stop loop 2` and so on when its loop is not the innermost.

**Labels.** FNB keeps no labels, so a non-blocking block that some `wait for` names gets one made from its place among the program's non-blocking blocks: `block_1` for the first, `block_2` for the second, and so on, written after `start`, after `end` and after `wait for`. A block nothing waits for gets no label.

**What the result promises.** Compiling the .festl again gives a program that behaves the same. For a file `festina` wrote, it gives the same bytes. The .fnb file is verified first, as it is before running.

**Text .festl can't write.** A line of a block quote can't end with a carriage return or read `end quote`, and text outside a block quote can't hold a line break; `festina` never writes such a file from source. Reverse transpiling one stops with `program.fnb, instruction 4: its text can't be written in .festl.`

`festina program.fnb --to-festl` writes `program.festl` beside the file, replacing one that is there.

## 9. Complete demonstration

`example.fest` prints "Hello World" and then 32.

```
comment Initialize variables
assign $counter as a number
assign $greeting as text

set $counter to 32
set $greeting to Hello World

comment Check the counter
if $counter greater than 10 and $counter does not equal 0 then print $greeting

print $counter
```

Phase 1 writes `example.festl`:

```
assign memory 1 as an integer
assign memory 2 as text
set memory 1 to 32
set memory 2 to Hello World
if get memory 1 as an integer greater than 10 and get memory 1 as an integer does not equal 0 then print get memory 2 as text
print get memory 1 as an integer
```

The header of `example.fnb` records 2 as the highest memory ID, and each slot's type travels in its assign opcode.

Instructions:

| Index | Opcode | Operands |
| --- | --- | --- |
| 0 | MEMORY\_ASSIGN\_INTEGER | 1 |
| 1 | MEMORY\_ASSIGN\_TEXT | 2 |
| 2 | MEMORY\_SET\_INTEGER | 1, 32 |
| 3 | MEMORY\_SET\_TEXT | 2, text at offset 0 with length 11 |
| 4 | IF | \[GREATER\_THAN\_INTEGER, slot 1, 10\] \[DOES\_NOT\_EQUAL\_INTEGER, slot 1, 0\] |
| 5 | PRINT\_TEXT | 2 |
| 6 | END | None |
| 7 | PRINT\_INTEGER | 1 |

Constant data holds `Hello World`. When the program runs, the first false condition in the IF jumps straight to END.

Expected output:

```
Hello World
32
```

Run it from source with `festina example.fest` or from FNB with `festina example.fnb`; add `--compile` to either for a native executable, or run `festina example.fnb --to-festl` to get `example.festl` back.

## 10. Technical decisions

| Component | Decision |
| --- | --- |
| Language name | Festina |
| Binary format | FNB |
| File extensions | .fest source, .festl literal source, .fnb binary, .fuse for a program of several files |
| Implementation | C |
| Transpiler and compiler | Same executable |
| LLVM integration | LLVM C API only, no C++ bridge |
| JIT | LLVM ORC LLJIT |
| AOT | LLVM native object generation |
| Statement form | Verb first, with required connector words |
| Declaration | `assign <slot> as <type>`, no size |
| Literal or slot | `to` takes a literal or a value of the slot's type, read as `print` reads; `from` converts and reads sources |
| Opcode categories | Lead, inner, dual |
| First-word rule | An unknown or inner first word fails transpilation |
| Opcode width | 16 bits |
| Instruction header | 12 bytes |
| Operand storage | Separate section of 8-byte operands |
| Memory IDs | 32 bits |
| Types | text, a number (an integer or a decimal), a boolean, a file, a thing, a group |
| Text | UTF-8, grows as needed |
| Boolean | 1 byte |
| Default optimization | O2 |
| Keyword resolution | Trie on the first word, then the verb's pattern |
| Runtime dispatch | Opcode-indexed function table |
| Type system | Declared or inferred, fixed until freed; ambiguous first values fail |
| Memory management | Explicit assign, free and clear |
| Comparisons | One opcode per English phrase |
| Logical conjunction | `and`, short-circuit |
| Output | `print` |
| Comments | Own line, starting with `comment` |
| Reverse transpilation | Supported, to .festl |
| Execution targets | JIT and AOT |
| Blocks | if … then one statement; several statements between start and end |
| Transpilation | Two phases: .fest to .festl, then .festl to FNB |
| Reading a slot | Name it in .fest; get … as \<type> in .festl |
| Byte order | Little-endian; files start with the magic number FNB and a zero byte |
| FNB verification | One pass over every .fnb file before any code generation |
| Text literals | Single quotes; block quote … end quote for several lines, with $name interpolation |
| Null | None; slots start at 0, empty text, false, no path, or an empty thing or group |
| Slot states | Definite assignment, checked while transpiling and again by the FNB verifier; no run-time checks |
| IDs for names | Numbers written as memory N are reserved first; names take the lowest unused IDs |
| Escapes | None; a backslash is always literal. '' is an apostrophe inside single quotes, and $$ is a $ inside a block quote |
| Case and indentation | Keywords and names ignore case; indentation only matters inside block quotes |
| Files | A file slot is a handle, opened on first use in a compile-time mode and closed by free, clear or program end |
| Write and append | write replaces a file, or writes at a handle's position; append adds to the end |
| Paths | Working directory; \~/ and ../; / and \\ as separators on every platform |
| Run-time failures | Stop with a message on standard error and exit code 1, after closing open files, unless an attempt catches the failure or on error handles it |
| Comparing types | Integer with decimal as decimals; text in Unicode order; booleans by equality only; other mixes are compile errors |
| Print format | A line break after each print; shortest round-trip decimals; things and groups as one-line JSON; no file printing |
| Secure clear | Volatile memset; cleared slots stay in memory and zero old text when it grows |
| Runtime library | libfestrt, linked into every compiled program and built into festina for JIT |
| Error messages | file, line N: message; did-you-mean hints; up to 20 per run |
| Loops | while … do, one statement or a start … end block |
| Block labels | Optional; start \<label> … end \<label>, checked in phase 1 and dropped |
| Arithmetic | add, subtract, multiply, divide; checked overflow and division by zero |
| Input | set … from input or print from input, one line at a time; input remains tests for more |
| Non-blocking blocks | without blocking, one statement or a block; in order inside, with non-blocking I/O |
| Requests | open port, on request, and the \<property> for the current request |
| Environment | get \<name> from env, as text, anywhere a value can be read |
| Sharing between contexts | wait for \<label>; shared slots used only between lock and unlock, checked while transpiling; no nested locks |
| Program end | Waits for unfinished non-blocking blocks; a failure in one stops the program unless on error handles it |
| Non-blocking execution | LLVM coroutines; one event loop (epoll, kqueue, IOCP) and a file thread pool in libfestrt |
| Responses | respond with a value, a file or a status, exactly once per request; set the http code and headers first |
| Request properties | method, path, query, \<name> parameter, \<name> header, protocol, body, address, port; all text, empty when missing |
| Ports | One on request block for every open port; requests run at the same time; serves until stopped |
| Routes | on route \<path> blocks outside on request, chosen by use route; :name pieces are parameters; 404 when none matches; the route responds |
| Programs of several files | A .fuse file includes .fest files and says which share memory and tasks; each file's names are its own otherwise; fused into one program before phase 1 |
| Kits | The runtime's larger parts are separate static libraries: http, tls, postgres, sqlite and json. A .fuse file names them with `use kit`, or `auto kit` to have them worked out; a program without a .fuse file gets the kits its statements need |
| HTTPS | Built in with Mbed TLS: open port N with certificate \<path> and key \<path>, PEM files reloaded when they change; a reverse proxy still works |
| Environment names | Ignore case; missing reads as empty text; env has \<name> tests for one |
| Databases | One at a time: connect to sqlite \<path> or postgres \<connection string>; query runs SQL |
| Database libraries | SQLite's library, in the sqlite kit, which is built from the system's static library; a built-in PostgreSQL client in the postgres kit; PostgreSQL encrypted with Mbed TLS; an unencrypted remote connection needs --allow-unencrypted-postgres |
| Values in SQL | Bound parameters, never pasted text |
| Things and groups | a thing has named properties like a JavaScript object; a group holds values in order; a group owns its things |
| Unsafe queries | unsafe query pastes values into SQL unchanged |
| Properties | \<name> of \<thing>; each carries its own type; read as the type wanted, converting while running; \<thing> has \<name>; \<thing> is empty |
| Extract | extract index \<number> of \<group> to \<slot> |
| Looping over groups | for each \<type> in \<group>; this for the current item; stop loop \<label> |
| Things in groups | add moves a thing in and the slot still shows it; index … of shows a thing; extract takes one out; a slot that shows a group's thing is freed with the group |
| A property in FNB | A value source: the thing's slot and the name's place in one operand; SET\_PROPERTY typed by the value |
| Groups of plain values | a group of text, integers, decimals or booleans; add … to, remove index … of, count of; printed as a JSON array |
| A loop's item in FNB | Two slots of the loop's own, numbered after every other slot; no opcode for `this` |
| Extract behavior | Removes the thing; later items move up |
| Building groups | add, remove index, count of, position of … in; an added thing moves in and its slot keeps referring to it |
| Connections | A second connect switches; disconnect closes early; queries need a connection on every path |
| Query concurrency | PostgreSQL pool of 10 connections by default; SQLite one connection, in turn |
| Query results | Failures stop the program; changed rows per context; new IDs through returning |
| Rows | A thing for each row, a property for each column under the column's name; a null column left out; SQLite's 1 and 0 for true and false |
| Queries in FNB | The SQL as text parts, a slot part where a value stands, so a `?` in the SQL is never a value and reversing gives the line back |
| Random values | get random text, uuid, uuid7, number and decimal anywhere a value can be read; from the system's secure source, with no weaker fallback and no seed |
| Random text characters | The 62 letters and digits; 22 or more characters for anything that guards an account |
| Random number range | Whole bounds include both ends; decimal bounds, or get random decimal, give a decimal from A up to but not including B |
| UUID versions | get random uuid is version 4; get random uuid7 is version 7, in order within a program |
| TLS | Mbed TLS 3.6, in the tls kit, from its source in third_party/mbedtls (approved dependency); TLS 1.2 and 1.3; certificates checked against the system's trusted roots; one release line, upgraded on purpose |
| Making requests | request \<method> \<address>, alone or after set … from; with $body and headers $headers; $name in a written address is percent-encoded, a whole-slot address is used as it is |
| Request replies | A thing with status, body, error and \<name> header of; error statuses are replies; no reply gives status 0, or stops the program if the reply isn't stored; 30 seconds by default; up to 10 redirects, never https to http, headers dropped across hosts |
| Nesting | A property holds a thing, shared with the slot it came from, or a copy of a group; \<name> of \<name> of \<thing> reads and sets through; a thing can't hold itself |
| JSON | No keyword: from converts text to and from things and groups; objects are things, arrays are groups; null is left out; mixed arrays and bad JSON fail; sent as application/json; keys read without case, a clash fails |
| PostgreSQL encryption | Remote: required and checked as sslmode=verify-full; local: encrypted when offered; sslmode and sslrootcert honoured; --allow-unencrypted-postgres for an unencrypted remote connection |
| Compiling attempts | A check after each instruction inside an attempt; the runtime keeps the failure and returns; no unwinding or setjmp; zero cost outside attempts |
| Attempts | attempt start … end, with an optional label, or attempt \<statement> on one line |
| Uncaught failures | on error, at most one per program, runs once per uncaught failure in its own context, with the message and the line as its details; takes failures from the line it ends on; with it, the failed work ends and the program carries on |
| Error details | if attempt \[label\] failed; message of attempt and line of attempt for an attempt; the message and the line inside on error |
| Which attempt | Without a label, the last to have ended above the line in the same context; with one, that attempt, from below its end in its own context |
| Slots and attempts | A slot an attempt assigns or frees is assigned on some paths only after it, unless it was unassigned before and is again at the end; the attempt frees what such a slot holds when it fails |
| Attempt scope | Every run-time failure in its own context, innermost first; not non-blocking blocks; no rollback; locks released; maybe-set slots; respond only after an attempt |
| Responding | respond never fails: a gone client is ignored, a missing file is 404, an unreadable one 500 |
| After an uncaught failure | With on error: request gets 500; a failed block's locks are given back; wait for a failed block fails (catchable), with the block's message after "the block this line waited for failed:"; main program's rest skipped, exit code 1 once nothing is left; Festina prints nothing itself |
| Queries and requests in lines | query, unsafe query and request are dual, and inner after from or of; attempt and without blocking take start or a dual opcode other than if |
