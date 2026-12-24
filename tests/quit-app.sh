#!/bin/bash
# Quit every !iPerf3 on a target: tests/quit-app.sh <target>
# By handle, because ro-run takes task names without regard to case, and iperf3 itself is another task.
RO=${RO_RUN:-$HOME/code/RORTH/tools/ro-run}
for h in $("$RO" -t "$1" tasks | awk '$NF == "iPerf3" {print $1}'); do "$RO" -t "$1" quit "$h"; done
