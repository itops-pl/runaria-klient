/*
 * Runaria: autoaktualizacja klienta, warstwa silnika (start przed init.lua, funkcje dla Lua).
 * Logika i weryfikacja: runaria_aktualizacja_rdzen.{h,cpp}. Opis: docs/runaria-aktualizacje.md.
 */
#pragma once

#include "runaria_aktualizacja_rdzen.h"

#include <string>

class RunariaAktualizacja
{
public:
    // Przed init.lua. Zwraca false, gdy przywrócono poprzedni program i proces ma się zakończyć.
    bool start(const std::string& katalogInstalacji);

    bool wlaczona() const { return m_wlaczona; }
    int wersja() const { return m_wersja; }
    int wersjaBinarki() const { return m_k.wersjaBinarki; }
    std::string zrodla() const { return m_k.zrodla; }
    std::string platforma() const { return m_k.platforma; }
    // katalog z init.lua, modules, mods i data w użyciu (nakładka albo instalacja), z ukośnikiem na końcu
    std::string katalogKodu() const { return m_katalogKodu; }
    std::string adres() const;
    std::string komunikatStartu() const { return m_komunikat; }

    // Dla modułu updater (Lua). Adresy plików buduje C++, Lua podaje tylko pobrane treści.
    std::string plan(const std::string& manifest, const std::string& podpis);
    std::string zapisz(const std::string& sha256);
    std::string zainstaluj();
    void potwierdzStart();

private:
    runaria::Kontekst m_k;
    bool m_wlaczona = false;
    int m_wersja = 0;
    std::string m_katalogKodu;
    std::string m_komunikat;
};

extern RunariaAktualizacja g_aktualizacja;
