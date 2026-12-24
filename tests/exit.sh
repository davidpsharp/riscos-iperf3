#!/bin/bash
# Does iperf3 leave cleanly? Runs it in a TaskWindow and then launched directly, and compares crash dumps.
#   tests/exit.sh <target> <peer> <port> <full RISC OS path of the binary>
# RISC OS port, copyright David Sharp 2026.
RO=${RO_RUN:-$HOME/code/RORTH/tools/ro-run}
t=$1; args="-c $2 -p $3 -t 1"; bin=$4
last() { "$RO" -t "$t" dumps 2>&1 | tail -1; }
echo "##### $t"; echo "last dump before: $(last)"
"$RO" -t "$t" cmd "$bin $args" --timeout 12 > /tmp/exit.$$ 2>&1; echo "TaskWindow: rc $?"; tail -2 /tmp/exit.$$; rm -f /tmp/exit.$$
echo "last dump: $(last)"
"$RO" -t "$t" launch "$bin $args" 2>&1 | tail -2; sleep 4
"$RO" -t "$t" screenshot -o "build/exit-$t.png"
"$RO" -t "$t" info | grep -E 'error_box|stale'
echo "last dump after launch: $(last)"
