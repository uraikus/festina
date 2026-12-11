#!/bin/sh
# Builds festina and its tests, then runs the unit tests and the cases in
# tests/cases: each name.fest must give name.festl, or the errors in
# name.errors.
#   CC=clang scripts/test.sh     choose the compiler (default: cc)
#   SANITIZE=0 scripts/test.sh   build without AddressSanitizer and UBSan
set -eu
cd "$(dirname "$0")/.."

CC="${CC:-cc}"
SANITIZE="${SANITIZE:-1}"

flags="-std=c11 -Wall -Wextra -Wpedantic -Werror -g -O1 -Isrc/transpiler"
if [ "$SANITIZE" = 1 ]; then
    flags="$flags -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer"
fi

mkdir -p build
# shellcheck disable=SC2086 # $flags is a list of flags
$CC $flags src/transpiler/*.c tests/*.c -o build/festina-tests
# shellcheck disable=SC2086
$CC $flags src/transpiler/*.c src/main.c -o build/festina
./build/festina-tests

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
    if [ -f "tests/cases/$name.festl" ]; then
        if [ "$status" != 0 ] || ! cmp -s "tests/cases/$name.festl" "build/cases/$name.festl"; then
            echo "case $name: wrong .festl (exit $status)"
            cat "build/cases/$name.stderr"
            diff "tests/cases/$name.festl" "build/cases/$name.festl" || true
            failed=$((failed + 1))
        fi
    elif [ "$status" != 1 ] || [ -f "build/cases/$name.festl" ] ||
        ! cmp -s "tests/cases/$name.errors" "build/cases/$name.stderr"; then
        echo "case $name: wrong errors (exit $status)"
        diff "tests/cases/$name.errors" "build/cases/$name.stderr" || true
        failed=$((failed + 1))
    fi
done
echo "$count cases, $failed failed"
[ "$failed" = 0 ]
