/*
 * Runaria: rdzeń autoaktualizacji klienta. Opis w runaria_aktualizacja_rdzen.h
 * i docs/runaria-aktualizacje.md.
 */
#include "runaria_aktualizacja_rdzen.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <fstream>
#include <memory>
#include <set>
#include <system_error>

#include <chrono>
#include <cstdio>
#include <thread>

#include <nlohmann/json.hpp>
#include <openssl/evp.h>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <signal.h>
#include <unistd.h>
#endif

namespace runaria
{
    namespace
    {
        using json = nlohmann::json;

        std::string doNapisu(const fs::path& p)
        {
            const auto u8 = p.generic_u8string();
            return { reinterpret_cast<const char*>(u8.data()), u8.size() };
        }

        fs::path zNapisu(std::string_view s)
        {
            return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
        }

        std::string hex(const unsigned char* d, std::size_t n)
        {
            static constexpr char cyfry[] = "0123456789abcdef";
            std::string out(n * 2, '0');
            for (std::size_t i = 0; i < n; ++i) {
                out[2 * i] = cyfry[d[i] >> 4];
                out[2 * i + 1] = cyfry[d[i] & 15];
            }
            return out;
        }

        bool toHex64(std::string_view s)
        {
            return s.size() == 64 && std::all_of(s.begin(), s.end(), [](char c) {
                return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
            });
        }

        struct EvpMd
        {
            EVP_MD_CTX* ctx = EVP_MD_CTX_new();
            ~EvpMd() { EVP_MD_CTX_free(ctx); }
        };

        bool skrot(const EVP_MD* md, std::string_view dane, std::string& out)
        {
            EvpMd c;
            std::array<unsigned char, EVP_MAX_MD_SIZE> d{};
            unsigned int n = 0;
            if (!c.ctx || EVP_DigestInit_ex(c.ctx, md, nullptr) != 1 ||
                EVP_DigestUpdate(c.ctx, dane.data(), dane.size()) != 1 ||
                EVP_DigestFinal_ex(c.ctx, d.data(), &n) != 1)
                return false;
            out.assign(reinterpret_cast<const char*>(d.data()), n);
            return true;
        }

        // --- SSH wire format ---
        struct Czytnik
        {
            std::string_view d;
            bool ok = true;
            std::uint32_t u32()
            {
                if (d.size() < 4) { ok = false; return 0; }
                const auto* p = reinterpret_cast<const unsigned char*>(d.data());
                const std::uint32_t v = (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) |
                                        (std::uint32_t(p[2]) << 8) | std::uint32_t(p[3]);
                d.remove_prefix(4);
                return v;
            }
            std::string_view str()
            {
                const auto n = u32();
                if (!ok || d.size() < n) { ok = false; return {}; }
                auto v = d.substr(0, n);
                d.remove_prefix(n);
                return v;
            }
        };

        void dopiszStr(std::string& out, std::string_view s)
        {
            const auto n = static_cast<std::uint32_t>(s.size());
            out.push_back(char(n >> 24));
            out.push_back(char(n >> 16));
            out.push_back(char(n >> 8));
            out.push_back(char(n));
            out.append(s);
        }

        std::optional<std::string> base64(std::string_view in)
        {
            std::string czyste;
            for (char c : in)
                if (!std::isspace(static_cast<unsigned char>(c)))
                    czyste.push_back(c);
            if (czyste.empty() || czyste.size() % 4 != 0 || czyste.size() > 64 * 1024)
                return std::nullopt;
            std::string out(czyste.size() / 4 * 3, '\0');
            const int n = EVP_DecodeBlock(reinterpret_cast<unsigned char*>(out.data()),
                                          reinterpret_cast<const unsigned char*>(czyste.data()),
                                          static_cast<int>(czyste.size()));
            if (n < 0)
                return std::nullopt;
            std::size_t pad = 0;
            if (czyste.ends_with("=="))
                pad = 2;
            else if (czyste.ends_with("="))
                pad = 1;
            out.resize(static_cast<std::size_t>(n) - pad);
            return out;
        }

        bool ed25519(std::string_view klucz32, std::string_view podpis64, std::string_view dane)
        {
            if (klucz32.size() != 32 || podpis64.size() != 64)
                return false;
            EVP_PKEY* pkey = EVP_PKEY_new_raw_public_key(
                EVP_PKEY_ED25519, nullptr, reinterpret_cast<const unsigned char*>(klucz32.data()), 32);
            if (!pkey)
                return false;
            EvpMd c;
            bool ok = c.ctx && EVP_DigestVerifyInit(c.ctx, nullptr, nullptr, nullptr, pkey) == 1 &&
                      EVP_DigestVerify(c.ctx, reinterpret_cast<const unsigned char*>(podpis64.data()), 64,
                                       reinterpret_cast<const unsigned char*>(dane.data()), dane.size()) == 1;
            EVP_PKEY_free(pkey);
            return ok;
        }

        bool zarezerwowanaNazwa(std::string_view czlon)
        {
            std::string rdzen(czlon.substr(0, czlon.find('.')));
            for (auto& c : rdzen)
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            static const std::set<std::string> nazwy = {
                "CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8",
                "COM9", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9" };
            return nazwy.contains(rdzen);
        }

        bool zapiszPlik(const fs::path& cel, std::string_view dane)
        {
            std::ofstream f(cel, std::ios::binary | std::ios::trunc);
            if (!f)
                return false;
            f.write(dane.data(), static_cast<std::streamsize>(dane.size()));
            f.flush();
            return static_cast<bool>(f);
        }

        // kopiuje plik i sprawdza sumę tego, co trafiło na dysk
        bool kopiujSprawdz(const fs::path& z, const fs::path& do_, const Wpis& w)
        {
            std::error_code ec;
            fs::create_directories(do_.parent_path(), ec);
            if (ec)
                return false;
            if (fs::is_symlink(fs::symlink_status(z, ec)))
                return false;
            fs::copy_file(z, do_, fs::copy_options::overwrite_existing, ec);
            if (ec)
                return false;
            std::uint64_t rozmiar = 0;
            return sha256Pliku(do_, &rozmiar) == w.sha256 && rozmiar == w.rozmiar;
        }

        int pidProcesu()
        {
#ifdef _WIN32
            return static_cast<int>(GetCurrentProcessId());
#else
            return static_cast<int>(getpid());
#endif
        }

        bool procesZyje(int pid)
        {
            if (pid <= 0)
                return false;
#ifdef _WIN32
            HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
            if (!h)
                return GetLastError() == ERROR_ACCESS_DENIED;
            const DWORD r = WaitForSingleObject(h, 0);
            CloseHandle(h);
            return r == WAIT_TIMEOUT;
#else
            return kill(pid, 0) == 0 || errno == EPERM;
#endif
        }

        // Prosta blokada między procesami (plik tworzony wyłącznie). Najlepszy wysiłek: po 3 s
        // działa bez blokady, porzucona blokada (awaria) wygasa po 30 s.
        struct Blokada
        {
            fs::path plik;
            bool mam = false;
            explicit Blokada(const fs::path& katalog) : plik(katalog / "stan.lock")
            {
                std::error_code ec;
                fs::create_directories(katalog, ec);
                for (int i = 0; i < 60 && !mam; ++i) {
#ifdef _WIN32
                    FILE* f = _wfopen(plik.c_str(), L"wx");
#else
                    FILE* f = std::fopen(plik.c_str(), "wx");
#endif
                    if (f) {
                        std::fclose(f);
                        mam = true;
                        break;
                    }
                    const auto czas = fs::last_write_time(plik, ec);
                    if (!ec && fs::file_time_type::clock::now() - czas > std::chrono::seconds(30))
                        fs::remove(plik, ec);
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                }
            }
            ~Blokada()
            {
                if (mam) {
                    std::error_code ec;
                    fs::remove(plik, ec);
                }
            }
        };

        fs::path robocza(const Kontekst& k) { return k.katalog / "robocza"; }
        fs::path wersje(const Kontekst& k) { return k.katalog / "wersje"; }
        fs::path katalogWersji(const Kontekst& k, int w) { return wersje(k) / std::to_string(w); }

        fs::path sciezkaObok(const fs::path& p, std::string_view przyrostek)
        {
            auto s = p.native();
            s += fs::path(przyrostek).native();
            return fs::path(s);
        }

        // aktywna nakładka po start(): ta sama logika co tam, bez zmian w stanie
        struct Biezaca
        {
            int wersja = 0;
            fs::path pliki;
        };

        Biezaca biezaca(const Kontekst& k)
        {
            const auto stan = wczytajStan(k.katalog);
            Biezaca b{ k.wersjaBinarki, k.instalacja };
            if (stan.aktualna > 0 && stan.aktualna >= k.wersjaBinarki) {
                const auto dir = katalogWersji(k, stan.aktualna);
                if (const auto m = wczytajPodpisany(dir, k.klucze);
                    m && m->wersja == stan.aktualna && m->zrodla == k.zrodla) {
                    b.wersja = stan.aktualna;
                    b.pliki = dir / "pliki";
                }
            }
            return b;
        }

        std::string podmienBinarke(const Kontekst& k, const fs::path& nowaZrodlo, const Wpis& w)
        {
            if (k.binarka.empty())
                return "nieznana ścieżka programu";
            std::error_code ec;
            const auto nowa = sciezkaObok(k.binarka, ".nowa");
            const auto stara = sciezkaObok(k.binarka, ".poprzednia");
            fs::remove(nowa, ec);
            if (!kopiujSprawdz(nowaZrodlo, nowa, w)) {
                fs::remove(nowa, ec);
                return "nie można zapisać nowej wersji programu w folderze gry (brak uprawnień?)";
            }
#ifndef _WIN32
            fs::permissions(nowa, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec |
                                      fs::perms::others_read | fs::perms::others_exec,
                            fs::perm_options::replace, ec);
#endif
            fs::remove(stara, ec);
            fs::rename(k.binarka, stara, ec);
            if (ec) {
                fs::remove(nowa, ec);
                return "nie można podmienić programu (brak uprawnień do folderu gry?)";
            }
            fs::rename(nowa, k.binarka, ec);
            if (ec) {
                std::error_code ec2;
                fs::rename(stara, k.binarka, ec2);
                fs::remove(nowa, ec2);
                return "nie można podmienić programu";
            }
            return {};
        }
    } // namespace

    std::string sha256Hex(std::string_view dane)
    {
        std::string d;
        if (!skrot(EVP_sha256(), dane, d))
            return {};
        return hex(reinterpret_cast<const unsigned char*>(d.data()), d.size());
    }

    std::string sha256Pliku(const fs::path& sciezka, std::uint64_t* rozmiar)
    {
        std::ifstream f(sciezka, std::ios::binary);
        if (!f)
            return {};
        EvpMd c;
        if (!c.ctx || EVP_DigestInit_ex(c.ctx, EVP_sha256(), nullptr) != 1)
            return {};
        std::array<char, 1 << 16> bufor{};
        std::uint64_t razem = 0;
        while (f) {
            f.read(bufor.data(), bufor.size());
            const auto n = f.gcount();
            if (n > 0) {
                razem += static_cast<std::uint64_t>(n);
                if (EVP_DigestUpdate(c.ctx, bufor.data(), static_cast<std::size_t>(n)) != 1)
                    return {};
            }
        }
        if (f.bad())
            return {};
        std::array<unsigned char, EVP_MAX_MD_SIZE> d{};
        unsigned int n = 0;
        if (EVP_DigestFinal_ex(c.ctx, d.data(), &n) != 1)
            return {};
        if (rozmiar)
            *rozmiar = razem;
        return hex(d.data(), n);
    }

    bool sprawdzPodpis(std::string_view wiadomosc, std::string_view armor,
                       const std::vector<std::string>& zaufane, std::string_view przestrzen, std::string* blad)
    {
        const auto ustaw = [&](const char* b) { if (blad) *blad = b; return false; };
        static constexpr std::string_view POCZ = "-----BEGIN SSH SIGNATURE-----";
        static constexpr std::string_view KON = "-----END SSH SIGNATURE-----";
        const auto a = armor.find(POCZ);
        const auto b = armor.find(KON);
        if (a == std::string_view::npos || b == std::string_view::npos || b < a)
            return ustaw("podpis: brak nagłówka SSH SIGNATURE");
        const auto blob = base64(armor.substr(a + POCZ.size(), b - a - POCZ.size()));
        if (!blob)
            return ustaw("podpis: błędny base64");

        Czytnik r{ *blob };
        if (r.d.substr(0, 6) != "SSHSIG")
            return ustaw("podpis: brak SSHSIG");
        r.d.remove_prefix(6);
        const auto wersja = r.u32();
        const auto klucz = r.str();
        const auto ns = r.str();
        const auto zarezerw = r.str();
        const auto algorytm = r.str();
        const auto podpisBlob = r.str();
        if (!r.ok || !r.d.empty() || wersja != 1)
            return ustaw("podpis: zła struktura");
        if (ns != przestrzen)
            return ustaw("podpis: inna przestrzeń nazw");

        // klucz musi być jednym z wkompilowanych (porównanie całego bloba klucza)
        bool znany = false;
        for (const auto& z : zaufane) {
            const auto zb = base64(z);
            if (zb && *zb == klucz)
                znany = true;
        }
        if (!znany)
            return ustaw("podpis: nieznany klucz");

        Czytnik kr{ klucz };
        const auto typKlucza = kr.str();
        const auto surowyKlucz = kr.str();
        Czytnik pr{ podpisBlob };
        const auto typPodpisu = pr.str();
        const auto surowyPodpis = pr.str();
        if (!kr.ok || !pr.ok || !kr.d.empty() || !pr.d.empty() || typKlucza != "ssh-ed25519" ||
            typPodpisu != "ssh-ed25519")
            return ustaw("podpis: obsługiwany jest tylko ssh-ed25519");

        std::string h;
        if (algorytm == "sha512") {
            if (!skrot(EVP_sha512(), wiadomosc, h))
                return ustaw("podpis: błąd skrótu");
        } else if (algorytm == "sha256") {
            if (!skrot(EVP_sha256(), wiadomosc, h))
                return ustaw("podpis: błąd skrótu");
        } else {
            return ustaw("podpis: nieobsługiwany skrót");
        }

        std::string dane = "SSHSIG";
        dopiszStr(dane, ns);
        dopiszStr(dane, zarezerw);
        dopiszStr(dane, algorytm);
        dopiszStr(dane, h);
        if (!ed25519(surowyKlucz, surowyPodpis, dane))
            return ustaw("podpis: nieprawidłowy");
        return true;
    }

    bool poprawnaSciezka(std::string_view s)
    {
        if (s.empty() || s.size() > 200 || s.front() == '/' || s.back() == '/')
            return false;
        for (char c : s) {
            const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                            c == '/' || c == '.' || c == '_' || c == '-' || c == ' ' || c == '(' || c == ')' ||
                            c == '[' || c == ']';
            if (!ok)
                return false;
        }
        std::size_t pocz = 0;
        while (pocz <= s.size()) {
            const auto kon = s.find('/', pocz);
            const auto czlon = s.substr(pocz, kon == std::string_view::npos ? std::string_view::npos : kon - pocz);
            if (czlon.empty() || czlon == "." || czlon == ".." || czlon.front() == ' ' || czlon.back() == ' ' ||
                czlon.back() == '.' || zarezerwowanaNazwa(czlon))
                return false;
            if (kon == std::string_view::npos)
                break;
            pocz = kon + 1;
        }
        // tylko kod i dane klienta; grafiki gry (data/things) ma osobny mechanizm
        static constexpr std::string_view PLIKI[] = { "init.lua", "otclientrc.lua", "config.ini", "cacert.pem" };
        for (auto p : PLIKI)
            if (s == p)
                return true;
        if (s.starts_with("data/things/") || s == "data/things")
            return false;
        return s.starts_with("modules/") || s.starts_with("mods/") || s.starts_with("data/");
    }

    std::optional<Manifest> parsujManifest(std::string_view tekst, std::string* blad)
    {
        const auto zle = [&](const std::string& b) -> std::optional<Manifest> {
            if (blad) *blad = "manifest: " + b;
            return std::nullopt;
        };
        if (tekst.size() > MAKS_MANIFEST)
            return zle("za duży");
        const auto j = json::parse(tekst, nullptr, false);
        if (j.is_discarded() || !j.is_object())
            return zle("to nie jest obiekt JSON");
        if (!j.contains("format") || !j["format"].is_number_integer() || j["format"].get<int>() != 1)
            return zle("nieznany format");

        Manifest m;
        if (!j.contains("wersja") || !j["wersja"].is_number_integer())
            return zle("brak wersji");
        const auto w = j["wersja"].get<long long>();
        if (w < 1 || w > 2000000000)
            return zle("zła wersja");
        m.wersja = static_cast<int>(w);
        if (!j.contains("zrodla") || !j["zrodla"].is_string())
            return zle("brak zrodla");
        m.zrodla = j["zrodla"].get<std::string>();
        if (m.zrodla.size() < 16 || m.zrodla.size() > 64 ||
            !std::all_of(m.zrodla.begin(), m.zrodla.end(), [](char c) { return std::isxdigit(static_cast<unsigned char>(c)); }))
            return zle("złe zrodla");
        if (j.contains("kanal") && j["kanal"].is_string())
            m.kanal = j["kanal"].get<std::string>();

        const auto wpis = [&](const json& v, std::uint64_t maks, Wpis& out) {
            if (!v.is_object() || !v.contains("sha256") || !v["sha256"].is_string() || !v.contains("rozmiar") ||
                !v["rozmiar"].is_number_unsigned())
                return false;
            out.sha256 = v["sha256"].get<std::string>();
            out.rozmiar = v["rozmiar"].get<std::uint64_t>();
            return toHex64(out.sha256) && out.rozmiar <= maks;
        };

        if (!j.contains("pliki") || !j["pliki"].is_object())
            return zle("brak listy plików");
        if (j["pliki"].size() > MAKS_PLIKOW)
            return zle("za dużo plików");
        std::uint64_t razem = 0;
        std::set<std::string> male;
        for (const auto& [sciezka, v] : j["pliki"].items()) {
            if (!poprawnaSciezka(sciezka))
                return zle("niedozwolona ścieżka: " + sciezka.substr(0, 80));
            std::string mala = sciezka;
            for (auto& c : mala)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (!male.insert(mala).second)
                return zle("powtórzona ścieżka: " + sciezka.substr(0, 80));
            Wpis e;
            if (!wpis(v, MAKS_PLIK, e))
                return zle("zły wpis: " + sciezka.substr(0, 80));
            razem += e.rozmiar;
            m.pliki.emplace(sciezka, e);
        }
        if (razem > MAKS_RAZEM)
            return zle("za duża suma plików");
        if (!m.pliki.contains("init.lua"))
            return zle("brak init.lua");
        // katalog/plik o tej samej nazwie (np. "data" i "data/x") rozwaliłby składanie katalogu
        for (const auto& [sciezka, _] : m.pliki) {
            for (auto poz = sciezka.find('/'); poz != std::string::npos; poz = sciezka.find('/', poz + 1)) {
                std::string przodek = sciezka.substr(0, poz);
                for (auto& c : przodek)
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (male.contains(przodek))
                    return zle("plik i katalog o tej samej nazwie: " + przodek.substr(0, 80));
            }
        }

        if (j.contains("binarki")) {
            if (!j["binarki"].is_object())
                return zle("złe binarki");
            static const std::set<std::string> platformy = { "windows", "windows-dx", "linux", "macos" };
            for (const auto& [p, v] : j["binarki"].items()) {
                Wpis e;
                if (!platformy.contains(p) || !wpis(v, MAKS_BINARKA, e))
                    return zle("zła binarka: " + p.substr(0, 20));
                m.binarki.emplace(p, e);
            }
        }
        if (j.contains("android")) {
            const auto& a = j["android"];
            if (!a.is_object() || !a.contains("wersja") || !a["wersja"].is_number_integer())
                return zle("zły wpis android");
            const auto aw = a["wersja"].get<long long>();
            if (aw < 0 || aw > 2000000000)
                return zle("zła wersja android");
            m.androidWersja = static_cast<int>(aw);
            if (a.contains("sha256")) {
                if (!a["sha256"].is_string() || !toHex64(a["sha256"].get<std::string>()))
                    return zle("zła suma APK");
                m.androidSha = a["sha256"].get<std::string>();
            }
        }
        return m;
    }

    std::optional<std::string> czytajPlik(const fs::path& sciezka, std::uint64_t maks)
    {
        std::error_code ec;
        if (!fs::is_regular_file(fs::symlink_status(sciezka, ec)))
            return std::nullopt;
        const auto rozmiar = fs::file_size(sciezka, ec);
        if (ec || rozmiar > maks)
            return std::nullopt;
        std::ifstream f(sciezka, std::ios::binary);
        if (!f)
            return std::nullopt;
        std::string s(static_cast<std::size_t>(rozmiar), '\0');
        f.read(s.data(), static_cast<std::streamsize>(s.size()));
        if (static_cast<std::uint64_t>(f.gcount()) != rozmiar)
            return std::nullopt;
        return s;
    }

    bool zapiszAtomowo(const fs::path& cel, std::string_view dane)
    {
        std::error_code ec;
        fs::create_directories(cel.parent_path(), ec);
        const auto tmp = sciezkaObok(cel, ".tmp");
        if (!zapiszPlik(tmp, dane))
            return false;
        fs::rename(tmp, cel, ec);
        if (ec) {
            fs::remove(tmp, ec);
            return false;
        }
        return true;
    }

    Stan wczytajStan(const fs::path& katalog)
    {
        Stan s;
        const auto tekst = czytajPlik(katalog / "stan.json", 64 * 1024);
        if (!tekst)
            return s;
        const auto j = json::parse(*tekst, nullptr, false);
        if (j.is_discarded() || !j.is_object())
            return s;
        const auto liczba = [&](const char* k) {
            return j.contains(k) && j[k].is_number_integer() ? std::max(0, j[k].get<int>()) : 0;
        };
        s.aktualna = liczba("aktualna");
        s.poprzednia = liczba("poprzednia");
        s.najwyzsza = liczba("najwyzsza");
        s.proby = liczba("proby");
        s.binarkaWersja = liczba("binarka");
        const auto sha = [&](const char* k) {
            return j.contains(k) && j[k].is_string() && toHex64(j[k].get<std::string>()) ? j[k].get<std::string>() : std::string{};
        };
        s.binarkaSha = sha("binarka_sha256");
        s.poprzedniaSha = sha("poprzednia_sha256");
        if (j.contains("zle") && j["zle"].is_array())
            for (const auto& v : j["zle"])
                if (v.is_number_integer() && s.zle.size() < 100)
                    s.zle.push_back(v.get<int>());
        return s;
    }

    bool zapiszStan(const fs::path& katalog, const Stan& s)
    {
        json j = { { "aktualna", s.aktualna }, { "poprzednia", s.poprzednia }, { "najwyzsza", s.najwyzsza },
                   { "proby", s.proby }, { "binarka", s.binarkaWersja }, { "binarka_sha256", s.binarkaSha },
                   { "poprzednia_sha256", s.poprzedniaSha }, { "zle", s.zle } };
        return zapiszAtomowo(katalog / "stan.json", j.dump(1));
    }

    std::string sprawdzKatalog(const fs::path& pliki, const Manifest& m)
    {
        std::error_code ec;
        if (!fs::is_directory(fs::symlink_status(pliki, ec)))
            return "brak katalogu nakładki";
        std::size_t znalezione = 0;
        for (auto it = fs::recursive_directory_iterator(pliki, fs::directory_options::none, ec);
             !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            const auto st = it->symlink_status(ec);
            if (ec)
                return "błąd odczytu nakładki";
            if (fs::is_symlink(st))
                return "dowiązanie w nakładce";
            if (fs::is_directory(st))
                continue;
            if (!fs::is_regular_file(st))
                return "nietypowy plik w nakładce";
            const auto rel = doNapisu(fs::relative(it->path(), pliki, ec));
            const auto e = m.pliki.find(rel);
            if (ec || e == m.pliki.end())
                return "plik spoza manifestu: " + rel.substr(0, 80);
            std::uint64_t rozmiar = 0;
            if (sha256Pliku(it->path(), &rozmiar) != e->second.sha256 || rozmiar != e->second.rozmiar)
                return "zła suma pliku: " + rel.substr(0, 80);
            ++znalezione;
        }
        if (ec)
            return "błąd odczytu nakładki";
        if (znalezione != m.pliki.size())
            return "brakuje plików w nakładce";
        return {};
    }

    std::optional<Manifest> wczytajPodpisany(const fs::path& dir, const std::vector<std::string>& klucze,
                                             std::string* blad)
    {
        const auto tekst = czytajPlik(dir / "manifest.json", MAKS_MANIFEST);
        const auto podpis = czytajPlik(dir / "manifest.sig", 64 * 1024);
        if (!tekst || !podpis) {
            if (blad) *blad = "brak manifestu";
            return std::nullopt;
        }
        if (!sprawdzPodpis(*tekst, *podpis, klucze, PRZESTRZEN_PODPISU, blad))
            return std::nullopt;
        return parsujManifest(*tekst, blad);
    }

    WynikStartu start(const Kontekst& k)
    {
        WynikStartu wynik;
        if (k.klucze.empty() || k.wersjaBinarki <= 0)
            return wynik;
        Blokada blokada(k.katalog);
        auto stan = wczytajStan(k.katalog);
        std::error_code ec;
        const auto stara = sciezkaObok(k.binarka, ".poprzednia");

        // Program podmieniony ręcznie (paczka ze strony) albo nie ten, który wgrała aktualizacja:
        // zapomnij o wycofywaniu programu, żeby nie przywrócić starszego.
        if (stan.binarkaWersja > 0 && (k.binarka.empty() || sha256Pliku(k.binarka) != stan.binarkaSha)) {
            stan.binarkaWersja = 0;
            stan.binarkaSha.clear();
            stan.poprzedniaSha.clear();
            if (!k.binarka.empty())
                fs::remove(stara, ec);
        }
        // Instalacja nowsza niż nakładka: pliki z paczki wygrywają, stan od zera
        if (stan.aktualna > 0 && stan.aktualna < k.wersjaBinarki) {
            stan.aktualna = 0;
            stan.poprzednia = 0;
            stan.proby = 0;
            wynik.komunikat = "nakładka starsza niż instalacja, pomijam";
        }

        // Znaczniki startów: proces, który zakończył się przed potwierdzeniem, liczy się jako nieudany start
        // tej wersji. Żywe procesy (kilka okien gry naraz) się nie liczą.
        const auto starty = k.katalog / "starty";
        const int mojPid = pidProcesu();
        for (auto it = fs::directory_iterator(starty, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
            const auto nazwa = doNapisu(it->path().filename());
            int pid = 0;
            try { pid = std::stoi(nazwa); } catch (...) { pid = 0; }
            if (pid == mojPid || (pid > 0 && procesZyje(pid)))
                continue;
            const auto wersja = czytajPlik(it->path(), 32);
            if (stan.aktualna > 0 && wersja && *wersja == std::to_string(stan.aktualna))
                stan.proby += 1;
            std::error_code e;
            fs::remove(it->path(), e);
        }
        ec.clear();

        if (stan.aktualna > 0 && stan.proby >= PROBY_DO_WYCOFANIA) {
            const int zla = stan.aktualna;
            if (std::find(stan.zle.begin(), stan.zle.end(), zla) == stan.zle.end())
                stan.zle.push_back(zla);
            stan.proby = 0;
            if (k.mozeBinarke && stan.binarkaWersja == zla && !k.binarka.empty() && fs::exists(stara, ec) &&
                !stan.poprzedniaSha.empty() && sha256Pliku(stara) == stan.poprzedniaSha) {
                const auto odrzucona = sciezkaObok(k.binarka, ".zla");
                fs::remove(odrzucona, ec);
                ec.clear();
                fs::rename(k.binarka, odrzucona, ec);
                if (!ec) {
                    fs::rename(stara, k.binarka, ec);
                    if (ec) {
                        std::error_code e;
                        fs::rename(odrzucona, k.binarka, e); // nie zostawiaj folderu bez programu
                    }
                }
                if (!ec) {
                    stan.binarkaWersja = 0;
                    stan.binarkaSha.clear();
                    stan.poprzedniaSha.clear();
                    stan.aktualna = stan.poprzednia;
                    stan.poprzednia = 0;
                    zapiszStan(k.katalog, stan);
                    wynik.uruchomPonownie = true;
                    wynik.komunikat = "wersja " + std::to_string(zla) + " nie uruchomiła się, przywrócono poprzedni program";
                    return wynik;
                }
            }
            stan.aktualna = stan.poprzednia;
            stan.poprzednia = 0;
            wynik.komunikat = "wersja " + std::to_string(zla) + " nie uruchomiła się, przywrócono poprzednie pliki";
        }
        zapiszStan(k.katalog, stan);

        if (stan.aktualna == 0)
            return wynik;
        const auto dir = katalogWersji(k, stan.aktualna);
        std::string blad;
        const auto m = wczytajPodpisany(dir, k.klucze, &blad);
        if (!m) {
            wynik.komunikat = "nakładka odrzucona: " + blad;
            return wynik;
        }
        if (m->wersja != stan.aktualna || m->zrodla != k.zrodla) {
            wynik.komunikat = "nakładka nie pasuje do tej wersji programu";
            return wynik;
        }
        if (const auto b = sprawdzKatalog(dir / "pliki", *m); !b.empty()) {
            wynik.komunikat = "nakładka odrzucona: " + b;
            return wynik;
        }
        zapiszAtomowo(starty / std::to_string(mojPid), std::to_string(stan.aktualna));
        wynik.nakladka = dir / "pliki";
        wynik.wersja = m->wersja;
        return wynik;
    }

    Plan planuj(const Kontekst& k, std::string_view manifestTekst, std::string_view podpis)
    {
        Plan p;
        const auto blad = [&](std::string b) { p.status = Status::Blad; p.blad = std::move(b); return p; };
        if (k.klucze.empty() || k.wersjaBinarki <= 0)
            return blad("aktualizacje wyłączone w tej wersji programu");
        std::string b;
        if (!sprawdzPodpis(manifestTekst, podpis, k.klucze, PRZESTRZEN_PODPISU, &b))
            return blad(b);
        const auto m = parsujManifest(manifestTekst, &b);
        if (!m)
            return blad(b);

        const auto stan = wczytajStan(k.katalog);
        const auto cur = biezaca(k);
        p.wersja = m->wersja;
        // ochrona przed cofnięciem: tylko nowsza niż bieżąca i niż każda już zainstalowana
        if (m->wersja <= cur.wersja || m->wersja < stan.najwyzsza ||
            std::find(stan.zle.begin(), stan.zle.end(), m->wersja) != stan.zle.end())
            return p; // Brak

        const bool zgodna = m->zrodla == k.zrodla;
        const Wpis* binarka = nullptr;
        if (!zgodna) {
            const auto it = m->binarki.find(k.platforma);
            if (k.platforma == "android") {
                if (m->androidWersja > k.wersjaBinarki) {
                    p.status = Status::Apk;
                    p.apkSha = m->androidSha;
                }
                return p;
            }
            if (!k.mozeBinarke || it == m->binarki.end()) {
                // ta platforma nie ma binarki w tym wydaniu: nie ruszamy niczego
                return p;
            }
            // binarka z manifestu już działa, a zrodla się nie zgadzają: manifest niespójny,
            // bez tego klient pobierałby ten sam program przy każdym starcie
            if (std::uint64_t r = 0; sha256Pliku(k.binarka, &r) == it->second.sha256 && r == it->second.rozmiar)
                return blad("manifest niespójny: ten program ma inne zrodla niż podaje manifest");
            binarka = &it->second;
        }

        std::error_code ec;
        const auto rob = robocza(k);
        // katalog roboczy z innym manifestem zaczynamy od nowa
        const auto stary = czytajPlik(rob / "manifest.json", MAKS_MANIFEST);
        if (!stary || *stary != manifestTekst) {
            fs::remove_all(rob, ec);
            fs::create_directories(rob / "obiekty", ec);
            if (ec || !zapiszAtomowo(rob / "manifest.sig", podpis) || !zapiszAtomowo(rob / "manifest.json", manifestTekst))
                return blad("nie można zapisać plików aktualizacji (brak miejsca?)");
        }

        std::set<std::string> dodane;
        const auto potrzebny = [&](const Wpis& w) {
            if (dodane.contains(w.sha256))
                return;
            std::uint64_t r = 0;
            const auto obiekt = rob / "obiekty" / w.sha256;
            if (fs::exists(obiekt, ec) && sha256Pliku(obiekt, &r) == w.sha256 && r == w.rozmiar)
                return;
            dodane.insert(w.sha256);
            p.doPobrania.emplace_back(w.sha256, w.rozmiar);
            p.bajty += w.rozmiar;
        };
        for (const auto& [sciezka, w] : m->pliki) {
            std::uint64_t r = 0;
            const auto lokalny = cur.pliki / zNapisu(sciezka);
            if (sha256Pliku(lokalny, &r) == w.sha256 && r == w.rozmiar)
                continue;
            potrzebny(w);
        }
        if (binarka)
            potrzebny(*binarka);
        p.status = binarka ? Status::Binarka : Status::Pliki;
        return p;
    }

    std::string zapiszObiekt(const Kontekst& k, std::string_view sha, std::string_view dane)
    {
        if (!toHex64(sha))
            return "zła nazwa obiektu";
        if (sha256Hex(dane) != sha)
            return "pobrany plik ma złą sumę SHA-256";
        std::error_code ec;
        const auto dir = robocza(k) / "obiekty";
        fs::create_directories(dir, ec);
        if (ec || !zapiszAtomowo(dir / std::string(sha), dane))
            return "nie można zapisać pobranego pliku (brak miejsca?)";
        return {};
    }

    std::string zainstaluj(const Kontekst& k)
    {
        Blokada blokada(k.katalog);
        std::string b;
        const auto rob = robocza(k);
        const auto m = wczytajPodpisany(rob, k.klucze, &b);
        if (!m)
            return b;
        auto stan = wczytajStan(k.katalog);
        const auto cur = biezaca(k);
        if (m->wersja <= cur.wersja || m->wersja < stan.najwyzsza)
            return "wersja nie jest nowsza";

        const bool zgodna = m->zrodla == k.zrodla;
        const Wpis* binarka = nullptr;
        if (!zgodna) {
            const auto it = m->binarki.find(k.platforma);
            if (!k.mozeBinarke || it == m->binarki.end())
                return "ta wersja wymaga nowego programu, pobierz go ze strony";
            binarka = &it->second;
        }

        std::error_code ec;
        const auto cel = katalogWersji(k, m->wersja);
        const auto tmp = sciezkaObok(cel, ".nowa");
        fs::remove_all(tmp, ec);
        fs::create_directories(tmp / "pliki", ec);
        if (ec)
            return "nie można utworzyć katalogu aktualizacji";
        const auto sprzataj = [&](std::string blad) { std::error_code e; fs::remove_all(tmp, e); return blad; };

        for (const auto& [sciezka, w] : m->pliki) {
            const auto doc = tmp / "pliki" / zNapisu(sciezka);
            const auto obiekt = rob / "obiekty" / w.sha256;
            if (fs::exists(obiekt, ec) ? kopiujSprawdz(obiekt, doc, w) : kopiujSprawdz(cur.pliki / zNapisu(sciezka), doc, w))
                continue;
            return sprzataj("brak albo zły plik: " + sciezka.substr(0, 80));
        }
        if (const auto t = czytajPlik(rob / "manifest.json", MAKS_MANIFEST), s = czytajPlik(rob / "manifest.sig", 65536);
            !t || !s || !zapiszAtomowo(tmp / "manifest.json", *t) || !zapiszAtomowo(tmp / "manifest.sig", *s))
            return sprzataj("nie można zapisać manifestu");
        // ostateczna kontrola tego, co leży na dysku, zanim wersja stanie się aktywna
        if (const auto bk = sprawdzKatalog(tmp / "pliki", *m); !bk.empty())
            return sprzataj(bk);

        std::string poprzedniaSha;
        if (binarka) {
            poprzedniaSha = sha256Pliku(k.binarka);
            if (const auto bb = podmienBinarke(k, rob / "obiekty" / binarka->sha256, *binarka); !bb.empty())
                return sprzataj(bb);
        }

        fs::remove_all(cel, ec);
        fs::rename(tmp, cel, ec);
        if (ec)
            return sprzataj("nie można przełączyć wersji");

        // poprzednia = nakładka, która była aktywna (0: pliki z instalacji)
        stan.poprzednia = cur.pliki != k.instalacja ? cur.wersja : 0;
        stan.aktualna = m->wersja;
        stan.najwyzsza = std::max(stan.najwyzsza, m->wersja);
        stan.proby = 0;
        if (binarka) {
            stan.binarkaWersja = m->wersja;
            stan.binarkaSha = binarka->sha256;
            stan.poprzedniaSha = poprzedniaSha;
        }
        if (!zapiszStan(k.katalog, stan))
            return "nie można zapisać stanu aktualizacji";
        fs::remove_all(rob, ec);
        return {};
    }

    void potwierdzStart(const Kontekst& k)
    {
        std::error_code ec;
        const auto starty = k.katalog / "starty";
        fs::remove(starty / std::to_string(pidProcesu()), ec);
        Blokada blokada(k.katalog);
        auto stan = wczytajStan(k.katalog);
        if (stan.proby != 0) {
            stan.proby = 0;
            zapiszStan(k.katalog, stan);
        }
        // zostaw bieżącą, poprzednią i wersje używane przez inne działające okna gry
        std::set<std::string> zostaw = { std::to_string(stan.aktualna), std::to_string(stan.poprzednia) };
        for (auto it = fs::directory_iterator(starty, ec); !ec && it != fs::directory_iterator(); it.increment(ec))
            if (const auto w = czytajPlik(it->path(), 32))
                zostaw.insert(*w);
        ec.clear();
        for (auto it = fs::directory_iterator(wersje(k), ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
            if (!zostaw.contains(doNapisu(it->path().filename()))) {
                std::error_code e;
                fs::remove_all(it->path(), e);
            }
        }
    }
}
