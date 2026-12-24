#!/bin/bash
# Run an iperf3 binary as a server on a RISC OS target and connect to it from here, once per mode.
#   tests/server.sh <target> <remote binary> <target address> <port> <secs each> <client iperf3> mode...
# RISC OS port, copyright David Sharp 2026.
RO=${RO_RUN:-$HOME/code/RORTH/tools/ro-run}
t=$1 bin=$2 addr=$3 port=$4 secs=$5 client=$6; shift 6
log=$(mktemp)
"$RO" -t "$t" cmd "$bin -s -p $port --forceflush" --timeout $(( $# * (secs + 2) + 6 )) > "$log" 2>&1 &
sleep 4
for m in "$@"; do
  echo "=== $m"
  "$client" -c "$addr" -p "$port" -t "$secs" $m 2>&1 | grep -vE '^warning|^$|iperf Done' | tail -${LINES_SHOWN:-4}
done
wait
echo "=== server's own lines"; grep -E "${SERVER_GREP:-error|receiver|sender}" "$log"; rm -f "$log"
