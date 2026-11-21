#!/bin/bash
# Baut und startet die Host-Tests der reinen Rechenlogik (lib/lamp_logic) mit dem g++ des Rechners —
# ohne ESP32 und ohne PlatformIO-Plattform "native". Exit-Code 1 bei Fehlern (auch für die CI).
set -e
cd "$(dirname "$0")/../.."
OUT="${TMPDIR:-/tmp}/lamp_native_tests"
g++ -std=gnu++17 -Wall -Wextra -O1 -Ilib/lamp_logic/src test/native/test_main.cpp lib/lamp_logic/src/*.cpp -o "$OUT"
"$OUT"
