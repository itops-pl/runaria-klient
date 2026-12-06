/*
 * Runaria: klucze publiczne, którymi musi być podpisany manifest aktualizacji
 * (https://runaria.pl/klient/aktualizacja/manifest.json + manifest.sig, ssh-keygen -Y sign,
 * przestrzeń nazw "runaria-aktualizacja").
 *
 * Wpis = drugie pole pliku *.pub klucza ssh-ed25519 (base64). Prywatna część nie trafia
 * do repozytorium, CI ani na serwer WWW (klucz serwera: root, 600, poza kontenerami).
 * Bez żadnego klucza autoaktualizacja jest wyłączona.
 * Zmiana klucza: dopisz nowy, wydaj wersję podpisaną starym, dopiero potem usuń stary.
 */
#pragma once

#include <string_view>

inline constexpr std::string_view RUNARIA_KLUCZE_AKTUALIZACJI[] = {
    // klucz serwera runaria.pl (decyzja właściciela 2026-12-06), prywatna część tylko w /etc/runaria/aktualizacja
    "AAAAC3NzaC1lZDI1NTE5AAAAIIdeBMs0iShFwxxvkB6ssv0QqjYRqueCZjhRqYMl7nz4",
};
