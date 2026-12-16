#!/bin/sh
# Builds festina and its tests, then runs the unit tests and the cases in
# tests/cases: each name.fest must give name.festl (and the bytes in
# name.fnbhex, when there is one), or the errors in name.errors; a case
# with name.reversed must give that .festl back from its .fnb. Each
# tests/cases/run/name.fest is run, as .fest and again as .fnb, with
# name.in as its input when there is one: it must print name.out, and
# either succeed or fail with the message in name.err (name.fnberr, when
# there is one, for the .fnb run). Each .fnb is also turned back into
# .festl, which must compile to the same bytes, and each program is
# compiled to a native executable, which must behave the same.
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

# Environment variables the tests read (tests/cases/run/env.fest and
# tests/test_runtime.c).
export FESTINA_TEST_NAME=World FESTINA_TEST_PORT=8080 FESTINA_TEST_EMPTY= \
    FESTINA_TEST_FLAG=TRUE FESTINA_TEST_FILE=env_out.txt
export FESTINA_TEST_TWIN=upper festina_test_twin=lower
unset FESTINA_TEST_MISSING

# SQLite's library, which the sqlite kit holds (specification.md 3.18): the
# static one, so that neither festina nor a compiled program needs it
# installed where it runs.
sqlite="$($CC -print-file-name=libsqlite3.a)"
if [ ! -f "$sqlite" ]; then
    echo "SQLite's static library, libsqlite3.a, is missing." >&2
    echo "On Debian or Ubuntu: sudo apt-get install libsqlite3-dev" >&2
    exit 1
fi

mkdir -p build
# Mbed TLS, which the tls kit holds (specification.md 3.27), from the copy
# in third_party/mbedtls: built once for each compiler and kept, as users
# get it, optimized and without the sanitizers.
mbed=third_party/mbedtls
# src/runtime/festkit_tls_config.h holds what the kit changes in the
# library's configuration, for the library and for whatever reads its
# headers.
mbed_flags="-I$mbed/include -Isrc/runtime -DMBEDTLS_USER_CONFIG_FILE=<festkit_tls_config.h>"
mbed_stamp="$($CC --version | head -n 1) $(cat $mbed/VERSION) $(cksum <src/runtime/festkit_tls_config.h)"
if [ "$(cat build/mbedtls/stamp 2>/dev/null)" != "$mbed_stamp" ]; then
    rm -rf build/mbedtls
    mkdir -p build/mbedtls
    for source in "$mbed"/library/*.c; do
        # shellcheck disable=SC2086
        $CC -std=c99 -O2 $mbed_flags -I"$mbed/library" -c "$source" \
            -o "build/mbedtls/$(basename "$source" .c).o"
    done
    ar rcs build/mbedtls/libmbedtls.a build/mbedtls/*.o
    echo "$mbed_stamp" >build/mbedtls/stamp
fi
flags="$flags $mbed_flags"
# shellcheck disable=SC2086 # $flags is a list of flags
$CC $flags src/transpiler/*.c src/runtime/*.c tests/*.c -o build/festina-tests "$sqlite" \
    build/mbedtls/libmbedtls.a -lm -ldl -pthread
# shellcheck disable=SC2086
$CC $flags $llvm_flags src/transpiler/*.c src/runtime/*.c src/compiler/*.c src/main.c \
    -o build/festina $llvm_libs "$sqlite" build/mbedtls/libmbedtls.a -lm -ldl -pthread
# The runtime as a static library, which --compile links into executables.
# It ships as users get it: optimized, and without the sanitizers.
$CC -std=c11 -Wall -Wextra -Wpedantic -Werror -O2 -c src/runtime/festrt.c -o build/festrt.o
rm -f build/libfestrt.a build/libfestkit_http.a build/libfestkit_json.a \
    build/libfestkit_sqlite.a build/libfestkit_postgres.a build/libfestkit_tls.a
ar rcs build/libfestrt.a build/festrt.o
# Each kit is a static library of its own (specification.md 3.27).
$CC -std=c11 -Wall -Wextra -Wpedantic -Werror -O2 -Isrc/runtime -c src/runtime/festkit_http.c \
    -o build/festkit_http.o
$CC -std=c11 -Wall -Wextra -Wpedantic -Werror -O2 -Isrc/runtime -c \
    src/runtime/festkit_request.c -o build/festkit_request.o
ar rcs build/libfestkit_http.a build/festkit_http.o build/festkit_request.o
$CC -std=c11 -Wall -Wextra -Wpedantic -Werror -O2 -Isrc/runtime -c src/runtime/festkit_json.c \
    -o build/festkit_json.o
ar rcs build/libfestkit_json.a build/festkit_json.o
# The sqlite kit carries SQLite's own objects along with its own.
$CC -std=c11 -Wall -Wextra -Wpedantic -Werror -O2 -Isrc/runtime -c src/runtime/festkit_sqlite.c \
    -o build/festkit_sqlite.o
rm -rf build/sqlite_objects
mkdir -p build/sqlite_objects
(cd build/sqlite_objects && ar x "$sqlite")
ar rcs build/libfestkit_sqlite.a build/festkit_sqlite.o build/sqlite_objects/*.o
$CC -std=c11 -Wall -Wextra -Wpedantic -Werror -O2 -Isrc/runtime -c \
    src/runtime/festkit_postgres.c -o build/festkit_postgres.o
ar rcs build/libfestkit_postgres.a build/festkit_postgres.o
# The tls kit carries Mbed TLS's objects along with its own.
# shellcheck disable=SC2086
$CC -std=c11 -Wall -Wextra -Wpedantic -Werror -O2 -Isrc/runtime $mbed_flags -c \
    src/runtime/festkit_tls.c -o build/festkit_tls.o
ar rcs build/libfestkit_tls.a build/festkit_tls.o build/mbedtls/*.o
# A PostgreSQL server of the tests' own (specification.md 3.18), for the
# postgres kit: started here on a port and a socket of its own, with a
# password, and stopped when the script ends. Where no server is installed
# the tests that need one are passed over, unless FESTINA_NEED_POSTGRES=1
# says that would be a mistake, as it does in CI.
# Certificates of the tests' own (tests/certs.h): an authority, and what
# it signed for localhost. The servers the tests start show them, and the
# tests check them against that authority.
rm -rf build/certs
mkdir -p build/certs
build/festina-tests --write-certificates build/certs
FESTINA_TEST_CERTS="$(pwd)/build/certs"
FESTINA_TEST_CERT="$FESTINA_TEST_CERTS/server.pem"
FESTINA_TEST_KEY="$FESTINA_TEST_CERTS/server.key"
export FESTINA_TEST_CERTS FESTINA_TEST_CERT FESTINA_TEST_KEY

unset FESTINA_TEST_POSTGRES FESTINA_TEST_POSTGRES_SOCKET
postgres_bin=""
for candidate in "$(pg_config --bindir 2>/dev/null || true)" /usr/lib/postgresql/*/bin; do
    if [ -n "$candidate" ] && [ -x "$candidate/initdb" ] && [ -x "$candidate/pg_ctl" ]; then
        postgres_bin="$candidate"
    fi
done
postgres_as=""
if [ "$(id -u)" = 0 ]; then
    # The server refuses to run as root.
    if id postgres >/dev/null 2>&1 && command -v runuser >/dev/null 2>&1; then
        postgres_as="runuser -u postgres --"
    else
        postgres_bin=""
    fi
fi
postgres_home=""
stop_postgres() {
    if [ -n "$postgres_home" ]; then
        # shellcheck disable=SC2086 # $postgres_as is a command and its flags
        $postgres_as "$postgres_bin/pg_ctl" -D "$postgres_home/data" -m immediate stop \
            >/dev/null 2>&1 || true
        rm -rf "$postgres_home"
    fi
}
trap stop_postgres EXIT
if [ -n "$postgres_bin" ]; then
    postgres_home="$(mktemp -d /tmp/festina-postgres.XXXXXX)"
    chmod 755 "$postgres_home"
    echo secret >"$postgres_home/password"
    # The server offers encryption, with the tests' certificate.
    cp "$FESTINA_TEST_CERTS"/ca.pem "$FESTINA_TEST_CERTS"/server.pem \
        "$FESTINA_TEST_CERTS"/server.key "$postgres_home"/
    chmod 600 "$postgres_home/server.key"
    if [ -n "$postgres_as" ]; then
        chown -R postgres "$postgres_home"
    fi
    postgres_port=$((20000 + $$ % 20000))
    # shellcheck disable=SC2086
    if $postgres_as "$postgres_bin/initdb" -D "$postgres_home/data" -A scram-sha-256 \
        --pwfile="$postgres_home/password" -U festina >"$postgres_home/initdb.log" 2>&1; then
        # Another program may hold the port, so a few are tried.
        for _ in 1 2 3 4; do
            if $postgres_as "$postgres_bin/pg_ctl" -D "$postgres_home/data" \
                -l "$postgres_home/log" -w \
                -o "-p $postgres_port -k $postgres_home -c listen_addresses=127.0.0.1 -c ssl=on -c ssl_cert_file=$postgres_home/server.pem -c ssl_key_file=$postgres_home/server.key" \
                start \
                >"$postgres_home/start.log" 2>&1; then
                export FESTINA_TEST_POSTGRES="postgres://festina:secret@127.0.0.1:$postgres_port/postgres"
                export FESTINA_TEST_POSTGRES_SOCKET="host=$postgres_home port=$postgres_port user=festina password=secret dbname=postgres"
                break
            fi
            postgres_port=$((postgres_port + 101))
        done
    fi
    if [ -z "${FESTINA_TEST_POSTGRES:-}" ]; then
        cat "$postgres_home/initdb.log" "$postgres_home/start.log" "$postgres_home/log" \
            2>/dev/null || true
    fi
fi
if [ -z "${FESTINA_TEST_POSTGRES:-}" ]; then
    if [ "${FESTINA_NEED_POSTGRES:-0}" = 1 ]; then
        echo "no PostgreSQL server could be started, and FESTINA_NEED_POSTGRES=1 asks for one." >&2
        exit 1
    fi
    echo "note: no PostgreSQL server here, so the tests that need one are passed over."
fi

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
# $1 is a program for festina, or with $3 set, an executable to run itself.
run_case() {
    status=0
    if [ -n "${3:-}" ]; then
        (cd build/cases && "./$1" <"$name.stdin" >"$name.stdout" 2>"$name.stderr") || status=$?
    else
        (cd build/cases && ../festina "$1" <"$name.stdin" >"$name.stdout" 2>"$name.stderr") ||
            status=$?
    fi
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
    case "$name" in
    postgres* | fail_postgres*)
        # These talk to the tests' own PostgreSQL server.
        [ -n "${FESTINA_TEST_POSTGRES:-}" ] || continue
        ;;
    esac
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
    # Compiled to a native executable, the program behaves the same
    # (specification.md 7), and from its .fnb it names instructions.
    rm -f "build/cases/$name"
    if (cd build/cases && ../festina "$name.fest" --compile) >"build/cases/$name.compile" 2>&1 &&
        [ -x "build/cases/$name" ]; then
        run_case "$name" "tests/cases/run/$name.err" native
    else
        echo "compile $name.fest: no executable"
        cat "build/cases/$name.compile"
        failed=$((failed + 1))
    fi
    if [ -f "tests/cases/run/$name.fnberr" ]; then
        rm -f "build/cases/$name"
        (cd build/cases && ../festina "$name.fnb" --compile) >"build/cases/$name.compile" 2>&1 ||
            true
        run_case "$name" "tests/cases/run/$name.fnberr" native
    fi
done

# A program that stops on a failure still leaves what it wrote through a
# handle in the file (specification.md 3.8).
count=$((count + 1))
if [ "$(cat build/cases/fail_flush.txt 2>/dev/null)" != "4612" ]; then
    echo "fail_flush: the file holds '$(cat build/cases/fail_flush.txt 2>/dev/null)', not '4612'"
    failed=$((failed + 1))
fi

# --allow-unencrypted-postgres lets a program reach a server that isn't on
# this machine, run by festina, from its .fnb, or compiled: nothing listens
# where this one connects, so it gets as far as being refused.
count=$((count + 1))
mkdir -p build/cases/flag
cat >build/cases/flag/elsewhere.fest <<'PROGRAM'
connect to postgres postgres://0.0.0.0:1/app?sslmode=disable
PROGRAM
needs="elsewhere.fest, line 1: sslmode=disable leaves the connection to 0.0.0.0 unencrypted; run with --allow-unencrypted-postgres to allow that."
refused="elsewhere.fest, line 1: can't connect to PostgreSQL at 0.0.0.0: connection refused."
flag=--allow-unencrypted-postgres
if ! (
    cd build/cases/flag && ../../festina elsewhere.fest --compile >/dev/null 2>&1
    [ "$(../../festina elsewhere.fest 2>&1)" = "$needs" ] &&
        [ "$(./elsewhere 2>&1)" = "$needs" ] &&
        [ "$(./elsewhere --allow 2>&1)" = "$needs" ] &&
        [ "$(../../festina elsewhere.fest $flag 2>&1)" = "$refused" ] &&
        [ "$(../../festina $flag elsewhere.fest 2>&1)" = "$refused" ] &&
        [ "$(./elsewhere $flag 2>&1)" = "$refused" ] &&
        ../../festina elsewhere.fest --save-fnb --no-run $flag &&
        [ "$(../../festina elsewhere.fnb $flag 2>&1)" = "elsewhere.fnb, instruction 0: ${refused#*: }" ]
); then
    echo "--allow-unencrypted-postgres: wrong result"
    (cd build/cases/flag && ../../festina elsewhere.fnb $flag) 2>&1 || true
    failed=$((failed + 1))
fi

# What --compile says when it can't finish.
count=$((count + 1))
mkdir -p build/cases/alone
cp build/festina build/cases/alone/festina
cp tests/cases/run/hello.fest build/cases/alone/hello.fest
cp tests/cases/mistakes.fest build/cases/alone/mistakes.fest
status=0
(cd build/cases/alone && ./festina hello.fest --compile) >build/cases/alone/out 2>&1 || status=$?
if [ "$status" != 1 ] || [ -e build/cases/alone/hello ] ||
    ! grep -q "^festina: can't find libfestrt.a beside festina, in .*/build/cases/alone\.\$" \
        build/cases/alone/out; then
    echo "compile without libfestrt.a: wrong result (exit $status)"
    cat build/cases/alone/out
    failed=$((failed + 1))
fi
# A program with errors gives no executable, and leaves nothing behind.
cp build/libfestrt.a build/cases/alone/libfestrt.a
status=0
(cd build/cases/alone && ./festina mistakes.fest --compile) >build/cases/alone/out 2>&1 ||
    status=$?
if [ "$status" != 1 ] || [ -e build/cases/alone/mistakes ] ||
    [ "$(find build/cases/alone -name '*.o' | wc -l)" != 0 ]; then
    echo "compile a program with errors: wrong result (exit $status)"
    failed=$((failed + 1))
fi
# A .festl file compiles too, and its executable replaces a file of its name.
cp tests/cases/hello.festl build/cases/alone/hello.festl
echo "an older file" >build/cases/alone/hello
status=0
(cd build/cases/alone && ./festina hello.festl --compile && ./hello) >build/cases/alone/out 2>&1 ||
    status=$?
if [ "$status" != 0 ] || ! cmp -s tests/cases/run/hello.out build/cases/alone/out ||
    [ "$(find build/cases/alone -name '*.o' | wc -l)" != 0 ]; then
    echo "compile a .festl file: wrong result (exit $status)"
    cat build/cases/alone/out
    failed=$((failed + 1))
fi
rm -f build/cases/alone/hello
# With no C compiler on the path, it says what to install.
status=0
(cd build/cases/alone && PATH=/nonexistent ./festina hello.fest --compile) \
    >build/cases/alone/out 2>&1 || status=$?
if [ "$status" != 1 ] || [ -e build/cases/alone/hello ] ||
    [ "$(find build/cases/alone -name '*.o' | wc -l)" != 0 ] ||
    ! grep -q '^festina: --compile needs the C compiler "cc" to link with, and it wasn.t found. Install gcc or clang.$' \
        build/cases/alone/out; then
    echo "compile without a C compiler: wrong result (exit $status)"
    cat build/cases/alone/out
    failed=$((failed + 1))
fi

# Programs that serve (specification.md 3.16): each name.fest in
# tests/cases/serve is started on a port of this machine and sent the
# requests in name.requests by tests/tools/http_client.c. What comes back
# must be name.expected and what the program prints name.out; asked to
# stop, it must end with exit code 0. Each is run from .fest, from .fnb
# and as a native executable.
# shellcheck disable=SC2086
$CC -std=c11 -Wall -Wextra -Wpedantic -Werror -O1 $mbed_flags tests/tools/http_client.c \
    -o build/http-client build/mbedtls/libmbedtls.a
port=18431
# $1 names the run; the rest is the command, run in build/cases.
serve_case() {
    label="$1"
    shift
    count=$((count + 1))
    # A server that makes requests of its own checks certificates against
    # the tests' authority, as the tests' client does.
    (cd build/cases && FESTINA_TEST_HTTP_PORT=$port FESTINA_TEST_HTTPS_PORT=$((port + 1000)) \
        SSL_CERT_FILE="$FESTINA_TEST_CERTS/ca.pem" \
        exec "$@" >"$name.stdout" 2>"$name.stderr") &
    server=$!
    status=0
    if build/http-client $port wait; then
        FESTINA_TEST_HTTPS_PORT=$((port + 1000)) build/http-client $port \
            "tests/cases/serve/$name.requests" >"build/cases/$name.answers" 2>&1
        kill -TERM "$server" 2>/dev/null || true
    else
        kill -KILL "$server" 2>/dev/null || true
        echo "never took a connection" >"build/cases/$name.answers"
    fi
    wait "$server" || status=$?
    if [ "$status" != 0 ] || ! cmp -s "tests/cases/serve/$name.expected" "build/cases/$name.answers" ||
        ! cmp -s "tests/cases/serve/$name.out" "build/cases/$name.stdout" ||
        [ -s "build/cases/$name.stderr" ]; then
        echo "serve $label: wrong result (exit $status)"
        diff "tests/cases/serve/$name.expected" "build/cases/$name.answers" || true
        diff "tests/cases/serve/$name.out" "build/cases/$name.stdout" || true
        cat "build/cases/$name.stderr"
        failed=$((failed + 1))
    fi
    port=$((port + 1))
}
for source in tests/cases/serve/*.fest; do
    name="$(basename "$source" .fest)"
    cp "$source" "build/cases/$name.fest"
    serve_case "$name.fest" ../festina "$name.fest"
    if (cd build/cases && ../festina "$name.fest" --save-fnb --no-run) 2>/dev/null; then
        serve_case "$name.fnb" ../festina "$name.fnb"
    else
        echo "serve $name.fnb: no .fnb file"
        failed=$((failed + 1))
    fi
    rm -f "build/cases/$name"
    if (cd build/cases && ../festina "$name.fest" --compile) >"build/cases/$name.compile" 2>&1 &&
        [ -x "build/cases/$name" ]; then
        serve_case "$name" "./$name"
    else
        echo "compile $name.fest: no executable"
        cat "build/cases/$name.compile"
        failed=$((failed + 1))
    fi
done

# The benchmark programs are timed by scripts/bench.sh, not here, but they
# must still be programs this build accepts.
mkdir -p build/cases/benchmarks
for source in benchmarks/*.fest; do
    name="$(basename "$source" .fest)"
    count=$((count + 1))
    cp "$source" "build/cases/benchmarks/$name.fest"
    if ! (cd build/cases/benchmarks && ../../festina "$name.fest" --save-fnb --no-run) \
        >"build/cases/benchmarks/$name.out" 2>&1 || [ ! -f "benchmarks/$name.c" ]; then
        echo "benchmark $name: doesn't compile, or has no C twin"
        cat "build/cases/benchmarks/$name.out"
        failed=$((failed + 1))
    fi
done
echo "$count cases, $failed failed"
[ "$failed" = 0 ]
