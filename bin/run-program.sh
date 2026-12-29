#!/usr/bin/env bash

# Synopsis:
# Run the program in a folder once, after bin/build-program.sh has prepared it.

# Arguments:
# $1: path to the folder that holds the program, with main.awk as its entry file

# Environment:
# INTEROP_CALLS and INTEROP_REPLIES are the paths of two named pipes, set by the caller.
# The program inherits them, and its library uses them to talk to the caller.

# Output:
# The program's output, error output and exit code.

# Example:
# INTEROP_CALLS=/tmp/calls INTEROP_REPLIES=/tmp/replies ./bin/run-program.sh path/to/program/folder/

if (($# < 1)); then
    echo "usage: $0 path/to/program/folder/" >&2
    exit 1
fi

# The program inherits this open end of the calls pipe, so a caller that reads
# the pipe until it closes also reads the program's calls.
# The image's gawk has the Worlds tracer built in (see gawk/ and the Dockerfile).
# WORLDS_FD tells it to send each line of main.awk, the variables it changes and its errors on this pipe.
# It also sends what each line prints, and copies the text to stdout.
if [ -n "${INTEROP_CALLS:-}" ]; then
    exec 9> "${INTEROP_CALLS}"
    printf '@launched\ttests.results_per_test\ttests.task_ids\tprograms.stdout\tprograms.executed_lines\tprograms.structured_errors\tprograms.stdout_per_line\n' >&9
    export WORLDS_FD=9
fi

cd "$1" || exit 1

if [[ ! -f .build/main.awk ]]; then
    echo "The program has not been built. Run bin/build-program.sh first." >&2
    exit 1
fi

# gawk looks for main.awk in .build first, so it runs the prepared file
# and still names it main.awk in its error messages.
AWKPATH=".build:${AWKPATH:-.:/usr/share/awk}" exec gawk --file main.awk
