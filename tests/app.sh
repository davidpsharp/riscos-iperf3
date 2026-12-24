#!/bin/bash
# Put the built !iPerf3 on a target, start a test with it and take a screenshot part of the way through.
#   tests/app.sh <target> <full path of the directory to hold !iPerf3> <wait secs> <picture> <arguments...>
# RISC OS port, copyright David Sharp 2026.
RO=${RO_RUN:-$HOME/code/RORTH/tools/ro-run}
t=$1 dir=$2 wait=$3 pic=$4; shift 4
"$(dirname "$0")/quit-app.sh" "$t" >/dev/null 2>&1
"$RO" -t "$t" sync 'build/app/!iPerf3' "$dir.!iPerf3" | tail -1
"$RO" -t "$t" launch "$dir.!iPerf3 $*" | tail -1
sleep "$wait"; "$RO" -t "$t" mouse 2 2 >/dev/null; "$RO" -t "$t" screenshot -o "$pic"
