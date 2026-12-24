#!/bin/sh
# Build !iPerf3's !RunImage and put the app together in build/app/!iPerf3.
#   app/build.sh        (needs riscos/build.sh done)
# RISC OS port, copyright David Sharp 2026.
set -e
cd "$(dirname "$0")/.."
VER="$(cat VERSION) ($(date '+%-d %b %Y'))"
riscos/sdk.sh sh -c ". \$RCD_DIR/env.sh; mkdir -p build/app/obj && arm-riscos-gnueabihf-gcc -g -O3 -std=gnu99 -Wall -Wno-pointer-to-int-cast -Wno-format-truncation \
  -mfpu=vfpv3 -mfloat-abi=hard -fstack-clash-protection -mtune=cortex-a72 -ffast-math -static -DIPERF_APP_VERSION='\"$VER\"' \
  -Iapp/src -Ibuild/riscos/src -Iiperf/src app/src/*.c iperf/src/cjson.c -o build/app/obj/iperfapp -lm &&
  arm-riscos-gnueabihf-strip -o build/app/obj/s build/app/obj/iperfapp && elf2aif -e build/app/obj/s 'build/app/obj/!RunImage,ff8'"
O='build/app/!iPerf3'
mkdir -p "$O"
cp -R 'app/!iPerf3/.' "$O/"
cp 'build/app/obj/!RunImage,ff8' "$O/"
cp build/riscos/iperf3,ff8 "$O/iperf3,ff8"
cp iperf/LICENSE "$O/iperf3-Licence,fff"
cp LICENCE "$O/Licence,fff"
sed -i '' "s/@VERSION@/$VER/" "$O/!Help,fff"
ls -la "$O"
