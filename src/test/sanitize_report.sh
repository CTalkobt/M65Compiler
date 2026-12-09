#!/bin/bash
# The result of `make sanitize-test` (#1098): the runs' exit statuses and the
# AddressSanitizer / UBSan reports the tools wrote (ASAN_OPTIONS /
# UBSAN_OPTIONS log_path: one file per process that found something, named
# <dir>/asan.<pid> or <dir>/ubsan.<pid>). Each distinct report is printed
# once (its first line and the first frames of the stack in our sources),
# with the number of processes that wrote it. Exit 0 only when both runs
# passed and there is no report.
dir=${1:-build/sanitize}
status=0
for run in test lto; do
    s=$(cat "$dir/$run.status" 2>/dev/null || echo missing)
    echo "sanitize-test: $run: exit $s"
    [ "$s" = 0 ] || status=1
done
shopt -s nullglob
logs=("$dir"/asan.* "$dir"/ubsan.*)
if [ ${#logs[@]} -eq 0 ]; then
    echo "sanitize-test: no sanitizer reports"
    exit $status
fi
echo "sanitize-test: ${#logs[@]} process(es) wrote sanitizer reports in $dir:"
# a report's key: its kind (the "runtime error" or "ERROR: AddressSanitizer"
# line without addresses) and the first frame in src/ or include/
for f in "${logs[@]}"; do
    awk '
        /runtime error:|ERROR: AddressSanitizer|ERROR: LeakSanitizer/ && !kind {
            kind = $0; sub(/^==[0-9]+==/, "", kind); gsub(/0x[0-9a-f]+/, "ADDR", kind) }
        /#[0-9]+ / && /\/(src|include)\// && !frame { frame = $NF }
        END { print kind " @ " frame }' "$f"
done | sort | uniq -c | sort -rn
echo "(full reports: $dir/asan.* / ubsan.*)"
exit 1
