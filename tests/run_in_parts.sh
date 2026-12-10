#!/bin/bash
# Runs the test program in several parts side by side - each part takes its
# share of the tests - and fails if any part does. What the parts print is
# put together, in order, on the standard output.
#
# Usage: run_in_parts.sh <test program> <number of parts>
#
# For the debug build, where the whole suite in one go takes most of an hour.

program="$1"
parts="$2"

if [ ! -x "$program" ] || ! [ "$parts" -ge 1 ] 2>/dev/null; then
    echo "usage: $0 <test program> <number of parts>" >&2
    exit 2
fi

logs="$(mktemp -d)" || exit 2
pids=()

for ((part = 0; part < parts; ++part)); do
    "$program" --shard-count "$parts" --shard-index "$part" > "$logs/$part.log" 2>&1 &
    pids+=("$!")
done

status=0

for ((part = 0; part < parts; ++part)); do
    if ! wait "${pids[$part]}"; then
        status=1
        failed="$failed $((part + 1))"
    fi
done

for ((part = 0; part < parts; ++part)); do
    echo "=== partie $((part + 1)) sur $parts ==="
    cat "$logs/$part.log"
done

rm -rf "$logs"

if [ "$status" -ne 0 ]; then
    echo "=== en échec : partie(s)$failed ==="
fi

exit "$status"
