/*
// TEST autoaktualizacji: zmiana źródeł C++ (wymusza nową binarkę)
 * Runaria: autoaktualizacja klienta, warstwa silnika. Opis: docs/runaria-aktualizacje.md.
 */
#include "runaria_aktualizacja.h"
#include "runaria_klucze.h"

#if __has_include("runaria_wersja_gen.h")
// generowany w CI (tools/runaria/wersja.sh): numer wydania i skrót źródeł C++
#include "runaria_wersja_gen.h"
#endif
#ifndef RUNARIA_WERSJA
#define RUNARIA_WERSJA 0
#endif
#ifndef RUNARIA_ZRODLA
#define RUNARIA_ZRODLA ""
#endif

#include <framework/core/logger.h>
#include <framework/core/resourcemanager.h>
#include <framework/platform/platform.h>
#ifdef FRAMEWORK_NET
#include <framework/net/protocolhttp.h>
#endif

#include <nlohmann/json.hpp>
#include <physfs.h>

#include <cstring>

#if defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

RunariaAktualizacja g_aktualizacja;

namespace
{
    namespace fs = std::filesystem;

    // Adres jest wpisany na stałe: Lua i serwer nie mogą go zmienić.
    constexpr const char* ADRES = "https://runaria.pl/klient/aktualizacja-test/"; // TYLKO GAŁĄŹ TESTOWA

    fs::path zUtf8(const std::string& s)
    {
        return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
    }

    std::string doUtf8(const fs::path& p)
    {
        const auto u8 = p.u8string();
        return { reinterpret_cast<const char*>(u8.data()), u8.size() };
    }

    fs::path sciezkaProgramu()
    {
        std::error_code ec;
#if defined(_WIN32)
        std::wstring bufor(32768, L'\0');
        const auto n = GetModuleFileNameW(nullptr, bufor.data(), static_cast<DWORD>(bufor.size()));
        if (n == 0 || n >= bufor.size())
            return {};
        bufor.resize(n);
        return fs::path(bufor);
#elif defined(__APPLE__)
        uint32_t rozmiar = 0;
        _NSGetExecutablePath(nullptr, &rozmiar);
        std::string bufor(rozmiar, '\0');
        if (_NSGetExecutablePath(bufor.data(), &rozmiar) != 0)
            return {};
        bufor.resize(std::strlen(bufor.c_str()));
        auto p = fs::canonical(fs::path(bufor), ec);
        return ec ? fs::path{} : p;
#elif defined(__linux__) && !defined(ANDROID)
        auto p = fs::read_symlink("/proc/self/exe", ec);
        return ec ? fs::path{} : p;
#else
        return {};
#endif
    }

    std::string nazwaPlatformy()
    {
#if defined(ANDROID)
        return "android";
#elif defined(_WIN32) && defined(OPENGL_ES)
        return "windows-dx";
#elif defined(_WIN32)
        return "windows";
#elif defined(__APPLE__)
        return "macos";
#elif defined(__linux__)
        return "linux";
#else
        return "";
#endif
    }
}

std::string RunariaAktualizacja::adres() const { return ADRES; }

bool RunariaAktualizacja::start(const std::string& katalogInstalacji)
{
    m_katalogKodu = katalogInstalacji;
    m_k.instalacja = zUtf8(katalogInstalacji);
    m_k.wersjaBinarki = RUNARIA_WERSJA;
    m_k.zrodla = RUNARIA_ZRODLA;
    m_k.platforma = nazwaPlatformy();
    m_wersja = m_k.wersjaBinarki;
    for (const auto& klucz : RUNARIA_KLUCZE_AKTUALIZACJI)
        if (!klucz.empty())
            m_k.klucze.emplace_back(klucz);

    if (m_k.klucze.empty() || m_k.wersjaBinarki <= 0 || m_k.zrodla.empty() || m_k.platforma.empty()) {
        g_logger.info("Runaria: autoaktualizacja wyłączona w tej wersji programu");
        return true;
    }

#if defined(ANDROID)
    m_k.katalog = zUtf8(g_resources.getBaseDir()) / "aktualizacja";
    m_k.mozeBinarke = false;
#else
    const char* pref = PHYSFS_getPrefDir("runaria", "runaria");
    if (!pref) {
        g_logger.warning("Runaria: brak katalogu użytkownika, autoaktualizacja wyłączona");
        return true;
    }
    m_k.katalog = zUtf8(pref) / "aktualizacja";
    m_k.binarka = sciezkaProgramu();
    m_k.mozeBinarke = !m_k.binarka.empty();
#endif
    m_wlaczona = true;

    const auto wynik = runaria::start(m_k);
    m_komunikat = wynik.komunikat;
    if (!m_komunikat.empty())
        g_logger.warning("Runaria: aktualizacja: {}", m_komunikat);

    if (wynik.uruchomPonownie) {
        g_platform.spawnProcess(doUtf8(m_k.binarka), {});
        return false;
    }

    if (!wynik.nakladka.empty()) {
        const auto katalog = doUtf8(wynik.nakladka);
        // na początek ścieżki wyszukiwania: init.lua i pliki nakładki mają pierwszeństwo przed instalacją
        if (g_resources.addSearchPath(katalog, true)) {
            m_katalogKodu = katalog + "/";
            m_wersja = wynik.wersja;
            g_logger.info("Runaria: pliki klienta w wersji {} (zweryfikowane)", m_wersja);
        } else {
            g_logger.error("Runaria: nie można podpiąć plików wersji {}", wynik.wersja);
        }
    }
    return true;
}

std::string RunariaAktualizacja::plan(const std::string& manifest, const std::string& podpis)
{
    nlohmann::json j;
    if (!m_wlaczona) {
        j = { { "status", "blad" }, { "blad", "aktualizacje wyłączone" } };
        return j.dump();
    }
    const auto p = runaria::planuj(m_k, manifest, podpis);
    static constexpr const char* NAZWY[] = { "brak", "pliki", "binarka", "apk", "blad" };
    j["status"] = NAZWY[static_cast<int>(p.status)];
    j["blad"] = p.blad;
    j["wersja"] = p.wersja;
    j["bajty"] = p.bajty;
    j["obiekty"] = nlohmann::json::array();
    for (const auto& [sha, rozmiar] : p.doPobrania)
        j["obiekty"].push_back({ { "sha256", sha }, { "rozmiar", rozmiar }, { "url", std::string(ADRES) + "obiekty/" + sha } });
    if (!p.blad.empty())
        g_logger.warning("Runaria: aktualizacja: {}", p.blad);
    return j.dump();
}

std::string RunariaAktualizacja::zapisz(const std::string& sha256)
{
    if (!m_wlaczona)
        return "aktualizacje wyłączone";
#ifdef FRAMEWORK_NET
    const auto plik = g_http.getFile(sha256);
    if (!plik)
        return "brak pobranego pliku";
    auto wynik = runaria::zapiszObiekt(m_k, sha256, plik->response);
    g_http.removeFile(sha256);
    return wynik;
#else
    return "brak obsługi sieci";
#endif
}

std::string RunariaAktualizacja::zainstaluj()
{
    if (!m_wlaczona)
        return "aktualizacje wyłączone";
    const auto wynik = runaria::zainstaluj(m_k);
    if (wynik.empty())
        g_logger.info("Runaria: zainstalowano aktualizację");
    else
        g_logger.error("Runaria: aktualizacja nieudana: {}", wynik);
    return wynik;
}

void RunariaAktualizacja::potwierdzStart()
{
    if (m_wlaczona)
        runaria::potwierdzStart(m_k);
}
