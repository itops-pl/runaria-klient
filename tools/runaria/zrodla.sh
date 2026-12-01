#!/usr/bin/env bash
# Runaria: skrót źródeł, z których powstaje program (C++, budowa, zależności).
# Ta sama wartość = binarka zgodna z plikami Lua tego wydania, więc aktualizacja
# może podmienić same pliki. Inna wartość = trzeba nowej binarki (albo nowego APK).
set -euo pipefail
cd "$(dirname "$0")/../.."
for p in src cmake CMakeLists.txt CMakePresets.json vcpkg.json vcpkg-configuration.json overlay-ports vc18 android; do
  git rev-parse "HEAD:$p" 2>/dev/null || echo "brak:$p"
done | sha256sum | cut -c1-32
