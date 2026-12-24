#!/bin/sh
# Zip !iPerf3 with its RISC OS filetypes: dist/iPerf3-riscos-<version>.zip   (after app/build.sh)
# RISC OS port, copyright David Sharp 2026.
set -e
cd "$(dirname "$0")/.."
mkdir -p dist
riscos/sdk.sh python3 /opt/riscos-crossdev/package/rozip.py "dist/iPerf3-riscos-$(cat VERSION).zip" -C build/app '!iPerf3'
