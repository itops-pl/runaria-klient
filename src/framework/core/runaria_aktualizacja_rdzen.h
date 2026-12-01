/*
 * Runaria: rdzeń autoaktualizacji klienta (bez zależności od silnika, testowalny osobno).
 *
 * Zasada: serwer (https://runaria.pl/klient/aktualizacja/) podaje manifest.json i manifest.sig.
 * Podpis to SSHSIG (ssh-keygen -Y sign, klucz Ed25519 trzymany offline przez właściciela,
 * przestrzeń nazw "runaria-aktualizacja"). Klucze publiczne są wkompilowane w binarkę.
 * Manifest wymienia każdy plik kodu i danych (ścieżka, SHA-256, rozmiar) oraz binarki platform.
 * Pliki trafiają do katalogu użytkownika jako pełna, zweryfikowana kopia ("nakładka"),
 * podpinana przed katalogiem instalacji przy każdym starcie dopiero po ponownej weryfikacji.
 * Szczegóły: docs/runaria-aktualizacje.md.
 */
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace runaria
{
    namespace fs = std::filesystem;

    inline constexpr std::string_view PRZESTRZEN_PODPISU = "runaria-aktualizacja";
    inline constexpr std::uint64_t MAKS_PLIK = 64ull * 1024 * 1024;
    inline constexpr std::uint64_t MAKS_BINARKA = 200ull * 1024 * 1024;
    inline constexpr std::uint64_t MAKS_RAZEM = 400ull * 1024 * 1024;
    inline constexpr std::size_t MAKS_PLIKOW = 20000;
    inline constexpr std::size_t MAKS_MANIFEST = 8u * 1024 * 1024;
    // Tyle startów zakończonych (zamknięcie albo awaria) przed potwierdzeniem cofa wersję.
    // Liczone po znacznikach procesów (katalog starty/), więc kilka okien gry naraz się nie liczy.
    inline constexpr int PROBY_DO_WYCOFANIA = 3;

    std::string sha256Hex(std::string_view dane);
    // pusty napis, gdy pliku nie da się przeczytać
    std::string sha256Pliku(const fs::path& sciezka, std::uint64_t* rozmiar = nullptr);

    // Weryfikacja podpisu SSHSIG (ssh-ed25519). zaufaneKlucze: drugie pole linii *.pub (base64).
    bool sprawdzPodpis(std::string_view wiadomosc, std::string_view podpisArmor,
                       const std::vector<std::string>& zaufaneKlucze, std::string_view przestrzen,
                       std::string* blad = nullptr);

    struct Wpis
    {
        std::string sha256;
        std::uint64_t rozmiar = 0;
    };

    struct Manifest
    {
        int wersja = 0;
        std::string zrodla;   // skrót źródeł C++, z których zbudowano binarki tego wydania
        std::string kanal;
        std::map<std::string, Wpis> pliki;     // ścieżka względna -> wpis
        std::map<std::string, Wpis> binarki;   // platforma -> wpis
        int androidWersja = 0;                 // versionCode APK z tego wydania (0 = brak)
        std::string androidSha;                // SHA-256 tego APK (Lua porównuje z paczką na stronie)
    };

    // Parsuje i sprawdza manifest (format, ścieżki, limity). Nie sprawdza podpisu.
    std::optional<Manifest> parsujManifest(std::string_view tekst, std::string* blad = nullptr);
    bool poprawnaSciezka(std::string_view sciezka);

    struct Stan
    {
        int aktualna = 0;     // wersja nakładki w użyciu (0 = pliki z instalacji)
        int poprzednia = 0;   // wersja do wycofania
        int najwyzsza = 0;    // najwyższa zainstalowana wersja (ochrona przed cofnięciem)
        int proby = 0;        // starty bez potwierdzenia (wycofanie po PROBY_DO_WYCOFANIA)
        int binarkaWersja = 0; // wersja, w której podmieniono binarkę (0 = nie podmieniano)
        std::string binarkaSha;    // SHA-256 programu wgranego przez aktualizację
        std::string poprzedniaSha; // SHA-256 programu zachowanego jako <program>.poprzednia
        std::vector<int> zle;  // wersje wycofane po nieudanych startach, nie instalować ponownie
    };

    Stan wczytajStan(const fs::path& katalog);
    bool zapiszStan(const fs::path& katalog, const Stan& stan);
    // zapis do pliku tymczasowego i rename (atomowo w obrębie katalogu)
    bool zapiszAtomowo(const fs::path& cel, std::string_view dane);
    std::optional<std::string> czytajPlik(const fs::path& sciezka, std::uint64_t maks);

    // Sprawdza katalog nakładki: każdy plik z manifestu istnieje i ma właściwą sumę,
    // nie ma plików spoza manifestu ani dowiązań. Zwraca pusty napis albo opis błędu.
    std::string sprawdzKatalog(const fs::path& pliki, const Manifest& manifest);

    // Weryfikuje manifest.json + manifest.sig zapisane w katalogu wersji.
    std::optional<Manifest> wczytajPodpisany(const fs::path& katalogWersji,
                                             const std::vector<std::string>& klucze,
                                             std::string* blad = nullptr);

    struct Kontekst
    {
        fs::path katalog;          // .../aktualizacja (stan, wersje, robocza)
        fs::path instalacja;       // katalog roboczy instalacji (init.lua, modules, data)
        fs::path binarka;          // ścieżka uruchomionego pliku wykonywalnego (pusta na Androidzie)
        int wersjaBinarki = 0;     // numer wydania wkompilowany w binarkę
        std::string zrodla;        // skrót źródeł wkompilowany w binarkę
        std::string platforma;     // windows, windows-dx, linux, macos, android
        std::vector<std::string> klucze;
        bool mozeBinarke = false;  // platforma potrafi podmienić własną binarkę
    };

    struct WynikStartu
    {
        fs::path nakladka;          // katalog do podpięcia (pusty = brak nakładki)
        int wersja = 0;
        bool uruchomPonownie = false; // przywrócono poprzednią binarkę, trzeba ją uruchomić
        std::string komunikat;
    };

    // Wywoływane przy każdym starcie, przed init.lua.
    WynikStartu start(const Kontekst& k);

    enum class Status { Brak, Pliki, Binarka, Apk, Blad };

    struct Plan
    {
        Status status = Status::Brak;
        std::string blad;
        int wersja = 0;
        std::vector<std::pair<std::string, std::uint64_t>> doPobrania; // sha256 -> rozmiar (unikalne)
        std::uint64_t bajty = 0;
        std::string apkSha; // przy Status::Apk
    };

    // Sprawdza podpis i manifest z serwera, porównuje z bieżącą wersją, zapisuje manifest
    // do katalogu roboczego i zwraca listę obiektów do pobrania.
    Plan planuj(const Kontekst& k, std::string_view manifestTekst, std::string_view podpis);

    // Zapisuje pobrany obiekt do katalogu roboczego po sprawdzeniu sumy.
    std::string zapiszObiekt(const Kontekst& k, std::string_view sha256, std::string_view dane);

    // Składa nową wersję z obiektów i bieżących plików, weryfikuje, podmienia binarkę
    // (jeśli trzeba) i przełącza wersję. Zwraca pusty napis albo opis błędu.
    std::string zainstaluj(const Kontekst& k);

    // Start zakończony powodzeniem: zeruje licznik prób, sprząta stare wersje.
    void potwierdzStart(const Kontekst& k);
}
