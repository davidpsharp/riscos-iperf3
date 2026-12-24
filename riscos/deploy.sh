#!/bin/sh
# Make in an already configured build directory, convert to AIF and put it on a target.
#   riscos/deploy.sh <build dir> <target> <remote name>
# RISC OS port, copyright David Sharp 2026.
set -e
cd "$(dirname "$0")/.."
riscos/sdk.sh sh -c ". \$RCD_DIR/env.sh; cd $1 && make -j6 -C src iperf3 > make.log 2>&1 || { grep -E 'error|undefined' make.log; exit 1; }
grep warning make.log; arm-riscos-gnueabihf-strip -o iperf3.s src/iperf3 && elf2aif -e iperf3.s iperf3,ff8"
[ -z "$2" ] || "${RO_RUN:-$HOME/code/RORTH/tools/ro-run}" -t "$2" put "$1/iperf3,ff8" "$3" --type ff8
