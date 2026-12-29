#!/usr/bin/env bats

BUILD_SCRIPT="$PWD/bin/build-program.sh"
RUN_SCRIPT="$PWD/bin/run-program.sh"
DATA_DIR='tests/data'

setup() {
    CALLS="$BATS_TEST_TMPDIR/calls"
    # bin/run-program.sh sends this line before the program starts.
    LAUNCHED=$'@launched\ttests.results_per_test\ttests.task_ids\tprograms.stdout\tprograms.executed_lines\tprograms.structured_errors\tprograms.stdout_per_line\n'
    REPLIES="$BATS_TEST_TMPDIR/replies"
    RECEIVED="$BATS_TEST_TMPDIR/received"
    PROGRAM_DIR="$BATS_TEST_TMPDIR/program"
    mkfifo "$CALLS" "$REPLIES"
    cp -r "$DATA_DIR/program_maze" "$PROGRAM_DIR"
}

# The world calls the program made, without the events that the tracer sends.
calls() {
    grep -v '^@' "$RECEIVED"
}

# The events that the tracer sent, without @launched.
events() {
    grep '^@' "$RECEIVED" | grep -v '^@launched'
}

# Stands in for the caller: runs the program, records each line it sends on the
# calls pipe, and answers with the given replies in order.
run_program_with_replies() {
    local replies=("$@")
    (
        # Opening the replies pipe for reading too means a program that never reads it doesn't block this.
        exec 3< "$CALLS" 4<> "$REPLIES"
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

    [[ "$(head -n 1 "$RECEIVED")"$'\n' == "$LAUNCHED" ]]
    [[ "$(calls)" == $'program_started\t0\nmove\t5\nturn_left\t6\ncan_move\t7\nmove\t8' ]]
    [[ "$status" -eq 3 ]]
    [[ "$output" == "Setting off" ]]
}

@test "run-program: a reply reaches the program" {
    "$BUILD_SCRIPT" "$PROGRAM_DIR"
    run_program_with_replies ok ok ok 'ok\tfalse'

    [[ "$(calls)" == $'program_started\t0\nmove\t5\nturn_left\t6\ncan_move\t7' ]]
}

@test "run-program: an error reply stops the program" {
    "$BUILD_SCRIPT" "$PROGRAM_DIR"
    run_program_with_replies ok 'error\thit_a_wall'

    [[ "$status" -eq 1 ]]
    [[ "$(calls)" == $'program_started\t0\nmove\t5' ]]
}

@test "run-program: a done reply ends the program" {
    "$BUILD_SCRIPT" "$PROGRAM_DIR"
    run_program_with_replies ok ok done

    [[ "$status" -eq 0 ]]
    [[ "$(calls)" == $'program_started\t0\nmove\t5\nturn_left\t6' ]]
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

    [[ "$(calls)" == $'program_started\t0\nmove\t0\nturn_left\t0' ]]
}

@test "run-program: each line is sent before it runs, between the calls" {
    "$BUILD_SCRIPT" "$PROGRAM_DIR"
    run_program_with_replies ok ok ok 'ok\ttrue' ok

    expected=$'program_started\t0\n@line_started\t4\n@stdout_written\t4\tSetting off\\n\n@line_started\t5\nmove\t5\n@line_started\t6\nturn_left\t6\n@line_started\t7\ncan_move\t7\n@line_started\t8\nmove\t8\n@line_started\t9'
    [[ "$(grep -v '^@launched' "$RECEIVED")" == "$expected" ]]
}

@test "run-program: a variable is sent with the line that changed it" {
    printf '%s\n' '@include "maze"' 'function twice(n) {' '  return n * 2' '}' 'BEGIN {' '  steps = twice(1)' '  name = "bob"; parts[1] = 0.5' '  move()' '}' > "$PROGRAM_DIR/main.awk"
    "$BUILD_SCRIPT" "$PROGRAM_DIR"
    run_program_with_replies ok ok

    expected=$'@line_started\t6\n@line_started\t3\n@variable_changed\t3\tn\t1\n@variable_changed\t6\tsteps\t2\n@line_started\t7\n@variable_changed\t7\tname\t"bob"\n@variable_changed\t7\tparts[1]\t0.5\n@line_started\t8'
    [[ "$(events)" == "$expected" ]]
}

@test "run-program: a loop on one line sends its line each time round" {
    printf '%s\n' 'BEGIN {' '  while (i < 2) i++' '}' > "$PROGRAM_DIR/main.awk"
    "$BUILD_SCRIPT" "$PROGRAM_DIR"
    run_program_with_replies

    expected=$'@line_started\t2\n@variable_changed\t2\ti\t1\n@line_started\t2\n@variable_changed\t2\ti\t2\n@line_started\t2'
    [[ "$(events)" == "$expected" ]]
}

@test "run-program: after 10,000 lines the program carries on untraced" {
    printf '%s\n' 'BEGIN {' '  while (i < 20000)' '    i++' '  print i' '}' > "$PROGRAM_DIR/main.awk"
    "$BUILD_SCRIPT" "$PROGRAM_DIR"
    run_program_with_replies

    [[ "$(grep -c '^@line_started' "$RECEIVED")" -eq 10000 ]]
    [[ "$(grep '^@lines_stopped' "$RECEIVED")" == $'@lines_stopped\t3' ]]
    [[ "$(tail -n 1 "$RECEIVED")" == $'@stdout_written\t4\t20000\\n' ]]
    [[ "$output" == "20000" ]]
}

@test "build-program: a syntax error is sent as data, with the line of the code gawk shows" {
    cat "$CALLS" > "$RECEIVED" &
    INTEROP_CALLS="$CALLS" run "$BUILD_SCRIPT" "$DATA_DIR/program_syntax_error"
    wait

    [[ "$status" -ne 0 ]]
    expected=$'@error_raised\tsyntax\t3\t\tunexpected newline or end of string\tfile\tmain.awk\traw\t  x = (1 +\\n          ^ unexpected newline or end of string\tstart_column\t11'
    [[ "$(events)" == "$expected" ]]
}

@test "build-program: a function defined twice is sent as a compile error" {
    printf '%s\n' '@include "maze"' 'function move() {' '}' 'BEGIN {' '}' > "$PROGRAM_DIR/main.awk"
    cat "$CALLS" > "$RECEIVED" &
    INTEROP_CALLS="$CALLS" run "$BUILD_SCRIPT" "$PROGRAM_DIR"
    wait

    [[ "$status" -ne 0 ]]
    [[ "$(events)" == $'@error_raised\tcompile\t2\t\tfunction name `move\' previously defined\tfile\tmain.awk' ]]
}

@test "run-program: a runtime error is sent with a frame for each call" {
    printf '%s\n' 'function share(n, d) {' '  return n / d' '}' 'BEGIN {' '  people = 0' '  print share(10, people)' '}' > "$PROGRAM_DIR/main.awk"
    "$BUILD_SCRIPT" "$PROGRAM_DIR"
    run_program_with_replies

    [[ "$status" -eq 2 ]]
    expected=$'@variable_changed\t5\tpeople\t0\n@line_started\t6\n@line_started\t2\n@variable_changed\t2\tn\t10\n@variable_changed\t2\td\t0\n@error_raised\truntime\t2\t\tdivision by zero attempted\n@error_frame_added\t2\tmain.awk\tshare\n@error_frame_added\t6\tmain.awk\tBEGIN'
    [[ "$(events | sed 1d)" == "$expected" ]]
}

@test "run-program: what a line prints is sent with that line, and still reaches stdout" {
    printf '%s\n' 'function greet(name) {' '  printf "hi %s\n", name' '}' 'BEGIN {' '  print "one"; print "two"' '  greet("bob")' '  system("echo child")' '}' > "$PROGRAM_DIR/main.awk"
    "$BUILD_SCRIPT" "$PROGRAM_DIR"
    run_program_with_replies

    [[ "$(events | grep '^@stdout_written')" == $'@stdout_written\t5\tone\\ntwo\\n\n@stdout_written\t2\thi bob\\n\n@stdout_written\t7\tchild\\n' ]]
    [[ "$output" == $'one\ntwo\nhi bob\nchild' ]]
}
