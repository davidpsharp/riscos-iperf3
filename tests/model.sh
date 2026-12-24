#!/bin/sh
# Test the app's JSON reading on this machine (it needs only a C compiler).
set -e
cd "$(dirname "$0")/.."
mkdir -p build/model && : > build/model/iperf_config.h     # cjson.c includes it, but needs nothing from it
cc -g -fsanitize=address,undefined -Wall -Wno-deprecated-declarations -Iapp/src -Ibuild/model -Iiperf/src tests/model_test.c app/src/model.c iperf/src/cjson.c -o build/model_test
build/model_test
