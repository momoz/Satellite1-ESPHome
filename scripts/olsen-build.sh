#!/bin/bash
# Build the Olsen Satellite1 firmware with a version string moDev-YYYY.MM.D-N.
# N starts at 1 each day (America/New_York) and increments per successful build.
# Usage: scripts/olsen-build.sh [wrapper-yaml]
#   default wrapper: config/olsen/satellite1-training.yaml
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
WRAPPER="${1:-config/olsen/satellite1-training.yaml}"
COUNTER_FILE="${ROOT}/.olsen-build-counter"
OUT_DIR="${OLSEN_OUT_DIR:-/workspace/satellite1-fork-research/firmware-out}"

cd "$ROOT"
source .venv/bin/activate

TODAY="$(TZ=America/New_York date +%Y.%-m.%-d)"
N=1
if [ -f "$COUNTER_FILE" ]; then
  LAST_DAY="$(cut -d' ' -f1 "$COUNTER_FILE")"
  LAST_N="$(cut -d' ' -f2 "$COUNTER_FILE")"
  if [ "$LAST_DAY" = "$TODAY" ]; then
    N=$((LAST_N + 1))
  fi
fi
VERSION="moDev-${TODAY}-${N}"
echo "Building ${WRAPPER} as ${VERSION}"

esphome -s olsen_fw_version "$VERSION" compile "$WRAPPER"

BUILD_DIR="$(dirname "$(find config -path '*/.esphome/build/*' -name firmware.ota.bin -printf '%T@ %p\n' | sort -n | tail -1 | cut -d' ' -f2)")"

mkdir -p "$OUT_DIR"
SHA="$(git rev-parse --short HEAD)"
NAME="sat1-olsen-$(basename "$WRAPPER" .yaml | sed 's/^satellite1-//')-${VERSION}-${SHA}"
cp "${BUILD_DIR}/firmware.ota.bin" "${OUT_DIR}/${NAME}.ota.bin"
if [ -f "${BUILD_DIR}/firmware.factory.bin" ]; then
  cp "${BUILD_DIR}/firmware.factory.bin" "${OUT_DIR}/${NAME}.factory.bin"
fi
( cd "$OUT_DIR" && sha256sum ${NAME}.*.bin | tee -a SHA256SUMS.txt )

echo "${TODAY} ${N}" > "$COUNTER_FILE"
echo "Version ${VERSION} built from ${SHA}"
