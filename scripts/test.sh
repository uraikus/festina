#!/bin/sh
# Builds and runs the test suite.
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
./build/festina-tests
