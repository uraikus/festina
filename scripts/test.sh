#!/bin/sh
# Builds festina and its tests, then runs the unit tests and the cases in
# tests/cases: each name.fest must give name.festl (and the bytes in
# name.fnbhex, when there is one), or the errors in name.errors; a case
# with name.reversed must give that .festl back from its .fnb. Each
# tests/cases/run/name.fest is run, as .fest and again as .fnb, with
# name.in as its input when there is one: it must print name.out, and
# either succeed or fail with the message in name.err (name.fnberr, when
# there is one, for the .fnb run). Each .fnb is also turned back into
# .festl, which must compile to the same bytes.
#   CC=clang scripts/test.sh     choose the compiler (default: cc)
#   SANITIZE=0 scripts/test.sh   build without AddressSanitizer and UBSan
#   LLVM_CONFIG=llvm-config-19 scripts/test.sh   choose the LLVM (18 or newer)
set -eu
cd "$(dirname "$0")/.."

CC="${CC:-cc}"
SANITIZE="${SANITIZE:-1}"

flags="-std=c11 -Wall -Wextra -Wpedantic -Werror -g -O1 -Isrc/transpiler -Isrc/runtime"
if [ "$SANITIZE" = 1 ]; then
    flags="$flags -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer"
fi

# Find LLVM, which festina is built on.
llvm=""
for candidate in "${LLVM_CONFIG:-}" llvm-config-18 llvm-config llvm-config-19 llvm-config-20; do
    if [ -n "$candidate" ] && command -v "$candidate" >/dev/null 2>&1; then
        llvm="$candidate"
        break
    fi
done
if [ -z "$llvm" ]; then
    echo "LLVM's llvm-config was not found. Festina needs LLVM 18 or newer:" >&2
    echo "  Debian or Ubuntu:  apt install llvm-18-dev" >&2
    echo "  Fedora:            dnf install llvm-devel" >&2
    echo "  macOS (Homebrew):  brew install llvm, then" >&2
    echo "                     LLVM_CONFIG=\$(brew --prefix llvm)/bin/llvm-config scripts/test.sh" >&2
    echo "Once festina is built, 'build/festina doctor' checks the rest." >&2
    exit 1
fi
if [ "$("$llvm" --version | cut -d. -f1)" -lt 18 ]; then
    echo "$llvm is LLVM $("$llvm" --version); Festina needs 18 or newer." >&2
    echo "Set LLVM_CONFIG to a newer llvm-config." >&2
    exit 1
fi
llvm_flags="-isystem $("$llvm" --includedir) -Isrc/compiler"
llvm_libs="$("$llvm" --ldflags) $("$llvm" --libs)"

mkdir -p build
# shellcheck disable=SC2086 # $flags is a list of flags
$CC $flags src/transpiler/*.c src/runtime/*.c tests/*.c -o build/festina-tests -lm
# shellcheck disable=SC2086
$CC $flags $llvm_flags src/transpiler/*.c src/runtime/*.c src/compiler/*.c src/main.c \
    -o build/festina $llvm_libs -lm
./build/festina-tests
if ! ./build/festina doctor >build/doctor.txt; then
    cat build/doctor.txt
    exit 1
fi

rm -rf build/cases
mkdir -p build/cases
failed=0
count=0
for source in tests/cases/*.fest; do
    name="$(basename "$source" .fest)"
    count=$((count + 1))
    cp "$source" "build/cases/$name.fest"
    status=0
    (cd build/cases && ../festina "$name.fest" --to-festl 2>"$name.stderr") || status=$?
    if [ -f "tests/cases/$name.reversed" ]; then
        # The .festl that reverse transpiling the program's .fnb gives.
        mkdir -p build/cases/reversed
        (cd build/cases && ../festina "$name.fest" --save-fnb --no-run &&
            mv "$name.fnb" "reversed/$name.fnb" && cd reversed &&
            ../../festina "$name.fnb" --to-festl) >"build/cases/$name.stderr" 2>&1 || true
        if ! cmp -s "tests/cases/$name.reversed" "build/cases/reversed/$name.festl"; then
            echo "case $name: wrong reverse-transpiled .festl"
            cat "build/cases/$name.stderr"
            diff "tests/cases/$name.reversed" "build/cases/reversed/$name.festl" || true
            failed=$((failed + 1))
        fi
        continue
    fi
    if [ -f "tests/cases/$name.festl" ]; then
        if [ "$status" != 0 ] || ! cmp -s "tests/cases/$name.festl" "build/cases/$name.festl"; then
            echo "case $name: wrong .festl (exit $status)"
            cat "build/cases/$name.stderr"
            diff "tests/cases/$name.festl" "build/cases/$name.festl" || true
            failed=$((failed + 1))
        fi
        if [ -f "tests/cases/$name.fnbhex" ]; then
            # The .fnb file, byte for byte, as od prints it.
            (cd build/cases && ../festina "$name.fest" --save-fnb --no-run &&
                od -An -v -tx1 "$name.fnb" >"$name.fnbhex") || true
            if ! cmp -s "tests/cases/$name.fnbhex" "build/cases/$name.fnbhex"; then
                echo "case $name: wrong .fnb"
                diff "tests/cases/$name.fnbhex" "build/cases/$name.fnbhex" || true
                failed=$((failed + 1))
            fi
        fi
    elif [ "$status" != 1 ] || [ -f "build/cases/$name.festl" ] ||
        ! cmp -s "tests/cases/$name.errors" "build/cases/$name.stderr"; then
        echo "case $name: wrong errors (exit $status)"
        diff "tests/cases/$name.errors" "build/cases/$name.stderr" || true
        failed=$((failed + 1))
    fi
done

# Runs build/cases/$1 as $name; $2 is the file holding the expected failure.
run_case() {
    status=0
    (cd build/cases && ../festina "$1" <"$name.stdin" >"$name.stdout" 2>"$name.stderr") ||
        status=$?
    expected=0
    [ -f "$2" ] && expected=1
    [ -f "$2" ] || : >build/cases/empty
    if [ "$status" != "$expected" ] || ! cmp -s "tests/cases/run/$name.out" "build/cases/$name.stdout" ||
        ! cmp -s "$([ -f "$2" ] && echo "$2" || echo build/cases/empty)" "build/cases/$name.stderr"; then
        echo "run $1: wrong result (exit $status)"
        diff "tests/cases/run/$name.out" "build/cases/$name.stdout" || true
        cat "build/cases/$name.stderr"
        failed=$((failed + 1))
    fi
}
for source in tests/cases/run/*.fest; do
    name="$(basename "$source" .fest)"
    count=$((count + 1))
    cp "$source" "build/cases/$name.fest"
    : >"build/cases/$name.stdin"
    [ -f "tests/cases/run/$name.in" ] && cp "tests/cases/run/$name.in" "build/cases/$name.stdin"
    run_case "$name.fest" "tests/cases/run/$name.err"
    # The saved .fnb must behave the same, naming instructions on failure.
    (cd build/cases && ../festina "$name.fest" --save-fnb --no-run) || true
    # Reverse transpiling the .fnb and compiling the result gives the same
    # bytes back (specification.md 8).
    if [ -f "build/cases/$name.fnb" ]; then
        mkdir -p build/cases/reverse
        cp "build/cases/$name.fnb" "build/cases/reverse/$name.fnb"
        if ! (cd build/cases/reverse && ../../festina "$name.fnb" --to-festl &&
            ../../festina "$name.festl" --save-fnb --no-run) >"build/cases/$name.reverse" 2>&1 ||
            ! cmp -s "build/cases/$name.fnb" "build/cases/reverse/$name.fnb"; then
            echo "reverse $name.fnb: the .festl it gives doesn't compile back to the same file"
            cat "build/cases/$name.reverse"
            failed=$((failed + 1))
        fi
    fi
    if [ -f "tests/cases/run/$name.fnberr" ]; then
        run_case "$name.fnb" "tests/cases/run/$name.fnberr"
    elif [ ! -f "tests/cases/run/$name.err" ]; then
        run_case "$name.fnb" "tests/cases/run/$name.err"
    fi
done
echo "$count cases, $failed failed"
[ "$failed" = 0 ]
