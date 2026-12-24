#!/bin/sh
# Run a command inside the RISC OS cross-build image, with the repo at /work.
#   riscos/sdk.sh sh -c '...'
# RISC OS port, copyright David Sharp 2026.
set -e
cd "$(dirname "$0")/.."
IMAGE=${IPERF_SDK_IMAGE:-ghcr.io/adyoull/riscos-crossdev:1.14}
exec docker run --rm --platform linux/amd64 -v "$PWD":/work -w /work \
  -e RCD_DIR=/opt/riscos-crossdev "$IMAGE" "$@"
