#!/bin/bash
# Builds and runs all tests, then prints a summary. The exit code is 1 if any test fails.
# Usage: bash runall.sh [one_one] [many_one] [many_many]     (no arguments: all three)

cd "$(dirname "$0")" || exit 2
if [ "$(uname -sm)" != "Linux x86_64" ]; then
    echo "These tests need x86-64 Linux, but this is $(uname -sm)."
    exit 2
fi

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
    if [ ! -x "$program" ] && ! cc -g $CFLAGS -I"$model" "$source" "$model/mythread.c" "$model/lock.c" -o "$program" 2>"$out/errors"; then
        grep -E 'error|undefined|multiple definition' "$out/errors" | head -5
        result="DOES NOT BUILD"
    else
        timeout -s KILL "$limit" "$program" "$@"
        code=$?
        case $code in
            0) result="PASS" ;;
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
        many_one) sizes=(5 10 30 50 100) ;;
        *) sizes=(5 10 30) ;;
    esac

    run_test "$model" 40 "$model/testing/libraryFunctionsTest.c"
    for n in "${sizes[@]}"; do
        run_test "$model" 20 "$model/testing/matrixMultiTest.c" "$n"
    done
    run_test "$model" 40 "$model/testing/sync_test.c"

    for test in sleep_test nested_lock_test create_race_test guard_page_test return_value_test; do
        run_test "$model" 8 "testing/$test.c"
    done
    [ "$model" = many_one ] && run_test "$model" 8 testing/signal_queue_test.c
    [ "$model" = many_many ] && run_test "$model" 8 testing/exit_status_test.c
done

echo
echo "=== Summary"
printf '%s\n' "${summary[@]}"
echo "$failed of ${#summary[@]} failed"
[ "$failed" -eq 0 ]
