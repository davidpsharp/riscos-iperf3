#!/bin/sh
# Configure (once) and build iperf3 for RISC OS: build/riscos/src/iperf3 (unstripped ELF, for
# ro-run dump --elf) and build/riscos/iperf3,ff8.
#   riscos/build.sh [clean]
# RISC OS port, copyright David Sharp 2026.
set -e
cd "$(dirname "$0")/.."
[ "$1" = clean ] && riscos/sdk.sh rm -r build/riscos
if [ ! -f build/riscos/config.status ]; then
  riscos/sdk.sh sh -c '. $RCD_DIR/env.sh; mkdir -p build/riscos && cd build/riscos &&
    /work/iperf/configure --host=arm-riscos-gnueabihf --without-openssl --without-sctp \
      --enable-static --disable-shared --enable-static-bin LDFLAGS=-static \
      CFLAGS="-g -O2 -mfpu=vfpv3 -mfloat-abi=hard -fstack-clash-protection -mtune=cortex-a72 -D_GNU_SOURCE" \
      > configure.log 2>&1'
fi
exec riscos/deploy.sh build/riscos
