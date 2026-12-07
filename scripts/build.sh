#!/usr/bin/env bash
# Compile le firmware avec arduino-cli.
# Sortie : build/firmware.bin (mise à jour OTA) et build/genghis-clock-factory.bin (premier flash, adresse 0x0)
# Variables optionnelles : FW_VERSION, UPDATE_URL
set -euo pipefail
cd "$(dirname "$0")/.."

FQBN="esp32:esp32:esp32s3:PSRAM=opi,FlashMode=qio,FlashSize=16M,PartitionScheme=app3M_fat9M_16MB,CDCOnBoot=cdc,USBMode=hwcdc"
SKETCH=firmware/genghis_clock
OUT=build

FLAGS="-DFW_VERSION=\"${FW_VERSION:-dev}\""
[ -n "${UPDATE_URL:-}" ] && FLAGS="$FLAGS -DUPDATE_URL=\"${UPDATE_URL}\""

EXTRA=()
# Permet de compiler sans l'outil ctags d'Arduino (environnements hors ligne)
[ -n "${CTAGS_PATH:-}" ] && EXTRA+=(--build-property "runtime.tools.ctags.path=${CTAGS_PATH}")

arduino-cli compile -b "$FQBN" \
  --libraries libraries \
  --build-property "compiler.cpp.extra_flags=${FLAGS}" \
  --output-dir "$OUT/raw" \
  "${EXTRA[@]}" \
  "$SKETCH"

cp "$OUT/raw/genghis_clock.ino.bin" "$OUT/firmware.bin"
# Image complète (bootloader + partitions + appli) sans le remplissage final 0xFF
python3 - "$OUT/raw/genghis_clock.ino.merged.bin" "$OUT/genghis-clock-factory.bin" <<'PY'
import sys
data = open(sys.argv[1], "rb").read().rstrip(b"\xff")
data += b"\xff" * (-len(data) % 4096)
open(sys.argv[2], "wb").write(data)
PY
ls -l "$OUT"/*.bin
