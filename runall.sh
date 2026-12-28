#!/bin/bash
# Builds and runs all tests, then prints a summary. The exit code is 1 if any test fails.
# Usage: bash runall.sh [one_one] [many_one] [many_many]     (no arguments: all three)
# Optional settings: CFLAGS, CC (compiler) and RUN (command that starts each test, such as an emulator).
# On a Mac, use a Linux ARM container. Docker's x86-64 emulation with Rosetta cannot run many_many.
# QEMU starts signal handlers with a misaligned x86-64 stack. With QEMU and -O2, add -mstackrealign to CFLAGS.

cd "$(dirname "$0")" || exit 2
case "$(uname -sm)" in
    "Linux x86_64"|"Linux aarch64") ;;
    *) echo "These tests need Linux on x86-64 or ARM64, but this is $(uname -sm)."; exit 2 ;;
esac

models=("$@")
[ ${#models[@]} -eq 0 ] && models=(one_one many_one many_many)
for model in "${models[@]}"; do
    [ -f "$model/mythread.c" ] || { echo "Unknown model: $model"; exit 2; }
done

out=$(mktemp -d) || exit 2
trap 'rm -rf "$out"' EXIT
summary=()
failed=0

# run_test MODEL SECONDS SOURCE [ARGUMENTS]
run_test() {
    local model=$1 limit=$2 source=$3
    shift 3
    local name result code
    name="$(basename "$source" .c)${*:+ $*}"
    local program="$out/$model-$(basename "$source" .c)"

    echo
    echo "=== $model: $name"
    if [ ! -x "$program" ] && ! ${CC:-cc} -g $CFLAGS -I"$model" "$source" "$model/mythread.c" "$model/lock.c" -o "$program" 2>"$out/errors"; then
        grep -E 'error|undefined|multiple definition' "$out/errors" | head -5
        result="DOES NOT BUILD"
    else
        timeout -s KILL "$limit" $RUN "$program" "$@" | tee "$out/log"
        code=${PIPESTATUS[0]}
        case $code in
            0) grep -aq "Test finished" "$out/log" && result="PASS" || result="FAIL (ended too early)" ;;
            137) result="FAIL (stuck, stopped after ${limit}s)" ;;
            129|1[3-9][0-9]) result="FAIL (crashed, signal $((code - 128)))" ;;
            *) result="FAIL" ;;
        esac
    fi
    [ "$result" = "PASS" ] || failed=$((failed + 1))
    summary+=("$(printf '%-10s %-24s %s' "$model" "$name" "$result")")
}

for model in "${models[@]}"; do
    case $model in
        one_one) sizes=(30 50 100 1000) ;;
        *) sizes=(5 10 30 50 100) ;;
    esac

    run_test "$model" 40 "$model/testing/libraryFunctionsTest.c"
    for n in "${sizes[@]}"; do
        run_test "$model" 20 "$model/testing/matrixMultiTest.c" "$n"
    done
    run_test "$model" 40 "$model/testing/sync_test.c"

    for test in sleep_test nested_lock_test create_race_test guard_page_test return_value_test exit_status_test lock_owner_test \
        header_test main_exit_test exec_test create_error_test; do
        run_test "$model" 10 "testing/$test.c"
    done
    [ "$model" = many_one ] && run_test "$model" 8 testing/signal_queue_test.c
    [ "$model" = many_many ] && run_test "$model" 15 testing/kernel_threads_test.c
    if [ "$model" != one_one ]; then
        run_test "$model" 10 testing/ended_joiner_test.c
        run_test "$model" 20 testing/signal_handler_test.c
    fi
    run_test "$model" 30 testing/malloc_test.c
    run_test "$model" 30 testing/memory_test.c
done

echo
echo "=== Summary"
printf '%s\n' "${summary[@]}"
echo "$failed of ${#summary[@]} failed"
[ "$failed" -eq 0 ]
