/*
 * Runaria: klucze publiczne, którymi musi być podpisany manifest aktualizacji
 * (https://runaria.pl/klient/aktualizacja/manifest.json + manifest.sig, ssh-keygen -Y sign,
 * przestrzeń nazw "runaria-aktualizacja").
 *
 * Wpis = drugie pole pliku *.pub klucza ssh-ed25519 (base64). Prywatna część zostaje
 * u właściciela (offline): nie trafia do repozytorium, CI ani na serwer WWW.
 * Bez żadnego klucza autoaktualizacja jest wyłączona.
 * Zmiana klucza: dopisz nowy, wydaj wersję podpisaną starym, dopiero potem usuń stary.
 */
#pragma once

#include <string_view>

inline constexpr std::string_view RUNARIA_KLUCZE_AKTUALIZACJI[] = {
    "", // tu wkleić klucz właściciela (ssh-ed25519 AAAA... -> sama część AAAA...)
};
