#!/usr/bin/env bash
# Runaria: nagłówek z numerem wydania (numer przebiegu CI) i skrótem źródeł dla autoaktualizacji.
# Uruchamiany w CI przed budową każdej platformy. Bez niego (budowa lokalna) aktualizacja jest wyłączona.
set -euo pipefail
cd "$(dirname "$0")/../.."
wersja="${GITHUB_RUN_NUMBER:?brak GITHUB_RUN_NUMBER}"
[[ $wersja =~ ^[0-9]+$ ]] || { echo "zły numer wydania: $wersja"; exit 1; }
zrodla="$(bash tools/runaria/zrodla.sh)"
cat > src/framework/core/runaria_wersja_gen.h <<H
// Wygenerowane przez tools/runaria/wersja.sh, nie edytować i nie dodawać do repozytorium.
#pragma once
#define RUNARIA_WERSJA ${wersja}
#define RUNARIA_ZRODLA "${zrodla}"
H
echo "Runaria: wydanie ${wersja}, źródła ${zrodla}"
