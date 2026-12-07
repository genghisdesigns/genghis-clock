#!/usr/bin/env bash
# Télécharge les bibliothèques (versions figées) dans ./libraries
# Usage : scripts/fetch_libs.sh
set -euo pipefail
cd "$(dirname "$0")/.."
LIB=libraries
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

# Bibliothèques fournies par Waveshare pour la 1.75C (LVGL 8.4, GFX, SensorLib, XPowersLib, brochage)
WAVESHARE_COMMIT=c2f5ee1bc721417e126f26630eef7ad45d19d56c
git -c advice.detachedHead=false clone -q --filter=blob:none --no-checkout \
  https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.75C.git "$TMP/ws"
git -C "$TMP/ws" sparse-checkout set examples/arduino/libraries
git -C "$TMP/ws" -c advice.detachedHead=false checkout -q "$WAVESHARE_COMMIT"
for d in GFX_Library_for_Arduino SensorLib XPowersLib lvgl board_config; do
  rm -rf "$LIB/$d"
  cp -r "$TMP/ws/examples/arduino/libraries/$d" "$LIB/$d"
done

# WiFiManager et ArduinoJson
rm -rf "$LIB/WiFiManager" "$LIB/ArduinoJson"
git -c advice.detachedHead=false clone -q --depth 1 -b v2.0.17 https://github.com/tzapu/WiFiManager.git "$LIB/WiFiManager"
git -c advice.detachedHead=false clone -q --depth 1 -b v7.4.3 https://github.com/bblanchon/ArduinoJson.git "$LIB/ArduinoJson"
rm -rf "$LIB"/*/.git

echo "Bibliotheques pretes dans $LIB/ (lv_conf.h du projet conserve)"
