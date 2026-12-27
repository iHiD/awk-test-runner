#!/usr/bin/env bats

BUILD_SCRIPT="$PWD/bin/build-program.sh"
RUN_SCRIPT="$PWD/bin/run-program.sh"
DATA_DIR='tests/data'

setup() {
    CALLS="$BATS_TEST_TMPDIR/calls"
    # bin/run-program.sh sends this line before the program starts.
    LAUNCHED=$'@launched\ttests.results_per_test\ttests.task_ids\tprograms.stdout\n'
    REPLIES="$BATS_TEST_TMPDIR/replies"
    RECEIVED="$BATS_TEST_TMPDIR/received"
    PROGRAM_DIR="$BATS_TEST_TMPDIR/program"
    mkfifo "$CALLS" "$REPLIES"
    cp -r "$DATA_DIR/program_maze" "$PROGRAM_DIR"
}

# Stands in for the caller: runs the program, records each line it sends on the
# calls pipe, and answers with the given replies in order.
run_program_with_replies() {
    local replies=("$@")
    (
        exec 3< "$CALLS" 4> "$REPLIES"
        i=0
        while IFS= read -r line <&3; do
            echo "$line" >> "$RECEIVED"
            [[ "$line" == @* ]] && continue
            printf '%b\n' "${replies[i++]}" >&4
        done
    ) &
    INTEROP_CALLS="$CALLS" INTEROP_REPLIES="$REPLIES" run "$RUN_SCRIPT" "$PROGRAM_DIR"
    wait
}

@test "build-program: a program that parses builds with no output" {
    run "$BUILD_SCRIPT" "$PROGRAM_DIR"

    [[ "$status" -eq 0 ]]
    [[ -z "$output" ]]
}

@test "build-program: a syntax error fails the build and names its line" {
    run "$BUILD_SCRIPT" "$DATA_DIR/program_syntax_error"

    [[ "$status" -ne 0 ]]
    [[ "$output" == *"main.awk:4:"* ]]
}

@test "run-program: a program that has not been built does not run" {
    run "$RUN_SCRIPT" "$PROGRAM_DIR"

    [[ "$status" -eq 1 ]]
    [[ "$output" == *"has not been built"* ]]
}

@test "run-program: the calls reach the caller with their lines" {
    "$BUILD_SCRIPT" "$PROGRAM_DIR"
    run_program_with_replies ok ok ok 'ok\ttrue' ok

    expected="$LAUNCHED"$'program_started\t0\nmove\t5\nturn_left\t6\ncan_move\t7\nmove\t8'
    [[ "$(< "$RECEIVED")" == "$expected" ]]
    [[ "$status" -eq 3 ]]
    [[ "$output" == "Setting off" ]]
}

@test "run-program: a reply reaches the program" {
    "$BUILD_SCRIPT" "$PROGRAM_DIR"
    run_program_with_replies ok ok ok 'ok\tfalse'

    expected="$LAUNCHED"$'program_started\t0\nmove\t5\nturn_left\t6\ncan_move\t7'
    [[ "$(< "$RECEIVED")" == "$expected" ]]
}

@test "run-program: an error reply stops the program" {
    "$BUILD_SCRIPT" "$PROGRAM_DIR"
    run_program_with_replies ok 'error\thit_a_wall'

    [[ "$status" -eq 1 ]]
    [[ "$(< "$RECEIVED")" == "$LAUNCHED"$'program_started\t0\nmove\t5' ]]
}

@test "run-program: a done reply ends the program" {
    "$BUILD_SCRIPT" "$PROGRAM_DIR"
    run_program_with_replies ok ok done

    [[ "$status" -eq 0 ]]
    [[ "$(< "$RECEIVED")" == "$LAUNCHED"$'program_started\t0\nmove\t5\nturn_left\t6' ]]
}

@test "run-program: an error at run time names its line" {
    printf 'BEGIN {\n  x = 0\n  print 1 / x\n}\n' > "$PROGRAM_DIR/main.awk"
    "$BUILD_SCRIPT" "$PROGRAM_DIR"
    run "$RUN_SCRIPT" "$PROGRAM_DIR"

    [[ "$status" -eq 2 ]]
    [[ "$output" == *"main.awk:3: fatal: division by zero attempted"* ]]
}

@test "run-program: without preprocess.awk the calls have line 0" {
    mv "$PROGRAM_DIR/preprocess.awk" "$BATS_TEST_TMPDIR/"
    "$BUILD_SCRIPT" "$PROGRAM_DIR"
    run_program_with_replies ok ok done

    [[ "$(< "$RECEIVED")" == "$LAUNCHED"$'program_started\t0\nmove\t0\nturn_left\t0' ]]
}
