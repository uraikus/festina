#!/bin/sh
# Times each program in benchmarks/ three ways: its C twin built with
# -O2, the Festina program compiled with --compile, and the Festina
# program run straight from source, which includes compiling it.
#
# Each pair must print the same output, or the script stops. Times are
# the best of several runs, in milliseconds, with output sent to a file.
#
#   scripts/bench.sh              all benchmarks
#   scripts/bench.sh collatz pi   only these
#   RUNS=5 scripts/bench.sh       best of 5 (the default is 3)
#   CC=clang scripts/bench.sh     build festina and the C twins with clang
#   LLVM_CONFIG=llvm-config-19 scripts/bench.sh   choose the LLVM
#
# Needs GNU date, for nanoseconds.
set -eu
cd "$(dirname "$0")/.."

CC="${CC:-cc}"
RUNS="${RUNS:-3}"

llvm=""
for candidate in "${LLVM_CONFIG:-}" llvm-config-18 llvm-config llvm-config-19 llvm-config-20; do
    if [ -n "$candidate" ] && command -v "$candidate" >/dev/null 2>&1; then
        llvm="$candidate"
        break
    fi
done
if [ -z "$llvm" ]; then
    echo "LLVM's llvm-config was not found; scripts/test.sh says how to install it." >&2
    exit 1
fi
case "$(date +%N)" in
*N*)
    echo "This script needs GNU date, for nanoseconds." >&2
    exit 1
    ;;
esac

# festina and its runtime as users get them: optimized, no sanitizers.
out=build/bench
rm -rf "$out"
mkdir -p "$out"
# shellcheck disable=SC2046 # llvm-config prints a list of flags
$CC -std=c11 -O2 -Isrc/transpiler -Isrc/runtime -Isrc/compiler \
    -isystem "$("$llvm" --includedir)" src/transpiler/*.c src/runtime/*.c src/compiler/*.c \
    src/main.c -o "$out/festina" $("$llvm" --ldflags) $("$llvm" --libs) -lm
$CC -std=c11 -O2 -c src/runtime/festrt.c -o "$out/festrt.o"
ar rcs "$out/libfestrt.a" "$out/festrt.o"

# Prints the best time, in milliseconds, of $RUNS runs of a command whose
# output goes to $out/$1.
best_of() {
    output="$1"
    shift
    best=""
    run=0
    while [ "$run" -lt "$RUNS" ]; do
        start="$(date +%s%N)"
        "$@" >"$out/$output" 2>"$out/$output.stderr" </dev/null
        elapsed=$((($(date +%s%N) - start) / 1000000))
        if [ -z "$best" ] || [ "$elapsed" -lt "$best" ]; then
            best="$elapsed"
        fi
        run=$((run + 1))
    done
    echo "$best"
}

if [ "$#" -gt 0 ]; then
    names="$*"
else
    names="$(for source in benchmarks/*.fest; do basename "$source" .fest; done)"
fi

printf '%-10s %10s %12s %8s %14s\n' program "C (ms)" "Festina (ms)" "ratio" "from source"
for name in $names; do
    cp "benchmarks/$name.fest" "$out/$name.fest"
    $CC -std=c11 -O2 "benchmarks/$name.c" -o "$out/$name-c" -lm
    (cd "$out" && ./festina "$name.fest" --compile)
    c_time="$(cd "$out" && out=. best_of "$name.c.out" "./$name-c")"
    native_time="$(cd "$out" && out=. best_of "$name.native.out" "./$name")"
    source_time="$(cd "$out" && out=. best_of "$name.source.out" ./festina "$name.fest")"
    if ! cmp -s "$out/$name.c.out" "$out/$name.native.out" ||
        ! cmp -s "$out/$name.c.out" "$out/$name.source.out"; then
        echo "$name: the programs don't print the same output" >&2
        exit 1
    fi
    # A ratio with one decimal place, by integer arithmetic.
    if [ "$c_time" -gt 0 ]; then
        tenths=$(((native_time * 10 + c_time / 2) / c_time))
        ratio="$((tenths / 10)).$((tenths % 10))x"
    else
        ratio="-"
    fi
    printf '%-10s %10s %12s %8s %14s\n' "$name" "$c_time" "$native_time" "$ratio" "$source_time"
done
