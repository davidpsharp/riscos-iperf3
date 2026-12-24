#!/bin/bash
# Run an iperf3 binary on a RISC OS target as client against a peer, once per mode.
#   tests/modes.sh <target> <remote binary> <peer> <port> [secs] [mode...]
# RISC OS port, copyright David Sharp 2026.
RO=${RO_RUN:-$HOME/code/RORTH/tools/ro-run}
t=$1 bin=$2 peer=$3 port=$4 secs=${5:-4}; shift 5
[ $# -eq 0 ] && set -- "" "-R" "-P 4" "--bidir"
for m in "$@"; do
  echo "=== $m"
  "$RO" -t "$t" cmd "$bin -c $peer -p $port -t $secs --forceflush $m" --timeout $((secs+12)) 2>&1 | tail -${LINES_SHOWN:-14}
done
