#!/usr/bin/env bash

# Synopsis:
# Check the program in a folder, and prepare the file that bin/run-program.sh runs.

# Arguments:
# $1: path to the folder that holds the program, with main.awk as its entry file

# Output:
# Nothing if the program parses.
# Otherwise gawk's syntax errors on the error output, and gawk's exit code.
# With INTEROP_CALLS set, each error is also sent on that pipe as @error_raised.
# The file to run is left in .build/main.awk inside the folder.

# Example:
# ./bin/build-program.sh path/to/program/folder/

if (($# < 1)); then
    echo "usage: $0 path/to/program/folder/" >&2
    exit 1
fi

# The image's gawk sends its errors on the calls pipe as @error_raised when WORLDS_FD names it.
if [ -n "${INTEROP_CALLS:-}" ]; then
    exec 9> "${INTEROP_CALLS}"
    export WORLDS_FD=9
    printf '@launched\ttests.results_per_test\ttests.task_ids\tprograms.stdout\tprograms.executed_lines\tprograms.structured_errors\tprograms.stdout_per_line\n' >&9
fi

cd "$1" || exit 1

# --pretty-print parses the program without running it.
gawk --pretty-print=/dev/null --file main.awk || exit
unset WORLDS_FD

mkdir -p .build

# A caller's library can come with preprocess.awk, which rewrites the program
# so that each call to the library carries its line number.
# If what it writes doesn't parse, the program runs as the student wrote it.
if [[ -f preprocess.awk ]] &&
    gawk --file preprocess.awk main.awk > .build/main.awk &&
    gawk --pretty-print=/dev/null --file .build/main.awk 2> /dev/null; then
    exit 0
fi

cp main.awk .build/main.awk
