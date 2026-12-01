// Runaria: testy rdzenia autoaktualizacji (bez silnika). Uruchom: tests/runaria/uruchom.sh
// Podpisy robi prawdziwy ssh-keygen -Y sign kluczem testowym tworzonym na czas testu.
#include "framework/core/runaria_aktualizacja_rdzen.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace runaria;
namespace fs = std::filesystem;

static int bledy = 0;
#define SPRAWDZ(w)                                                                      \
    do {                                                                                \
        if (!(w)) {                                                                     \
            std::cerr << "BŁĄD " << __LINE__ << ": " #w << std::endl;                   \
            ++bledy;                                                                    \
        }                                                                               \
    } while (0)

static fs::path T;

static void zapisz(const fs::path& p, const std::string& s)
{
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << s;
}
static std::string czytaj(const fs::path& p) { return *czytajPlik(p, 1 << 30); }

static std::string podpisz(const std::string& tekst, const std::string& klucz = "klucz",
                           const std::string& ns = "runaria-aktualizacja")
{
    zapisz(T / "m.json", tekst);
    fs::remove(T / "m.json.sig");
    const auto cmd = "ssh-keygen -q -Y sign -f " + (T / klucz).string() + " -n " + ns + " " + (T / "m.json").string() +
                     " >/dev/null 2>&1";
    if (std::system(cmd.c_str()) != 0)
        std::abort();
    return czytaj(T / "m.json.sig");
}

static std::string kluczPub(const std::string& nazwa)
{
    std::istringstream s(czytaj(T / (nazwa + ".pub")));
    std::string typ, b64;
    s >> typ >> b64;
    return b64;
}

struct Plik { std::string sciezka, tresc; };

static std::string manifest(int wersja, const std::string& zrodla, const std::vector<Plik>& pliki,
                            const std::string& binPlatforma = "", const std::string& binTresc = "", int android = 0)
{
    std::string s = "{\"format\":1,\"wersja\":" + std::to_string(wersja) + ",\"zrodla\":\"" + zrodla + "\",\"pliki\":{";
    for (std::size_t i = 0; i < pliki.size(); ++i)
        s += (i ? "," : "") + std::string("\"") + pliki[i].sciezka + "\":{\"sha256\":\"" + sha256Hex(pliki[i].tresc) +
             "\",\"rozmiar\":" + std::to_string(pliki[i].tresc.size()) + "}";
    s += "}";
    if (!binPlatforma.empty())
        s += ",\"binarki\":{\"" + binPlatforma + "\":{\"sha256\":\"" + sha256Hex(binTresc) + "\",\"rozmiar\":" +
             std::to_string(binTresc.size()) + "}}";
    if (android)
        s += ",\"android\":{\"wersja\":" + std::to_string(android) + ",\"sha256\":\"" + sha256Hex("APK") + "\"}";
    return s + "}";
}

static void pobierz(const Kontekst& k, const Plan& p, const std::map<std::string, std::string>& tresci)
{
    for (const auto& [sha, _] : p.doPobrania)
        SPRAWDZ(zapiszObiekt(k, sha, tresci.at(sha)).empty());
}

int main(int argc, char** argv)
{
    // tryb: sprawdzenie manifestu z CI (tools/runaria/manifest.py) parserem klienta
    if (argc == 2) {
        std::string blad;
        const auto m = parsujManifest(*czytajPlik(argv[1], MAKS_MANIFEST), &blad);
        if (!m) {
            std::cerr << blad << std::endl;
            return 1;
        }
        std::cout << "manifest OK: wersja " << m->wersja << ", plików " << m->pliki.size() << ", binarek "
                  << m->binarki.size() << std::endl;
        return 0;
    }
    T = fs::temp_directory_path() / "runaria-test";
    fs::remove_all(T);
    fs::create_directories(T);
    for (const char* n : { "klucz", "obcy" })
        if (std::system(("ssh-keygen -q -t ed25519 -N '' -f " + (T / n).string()).c_str()) != 0)
            return 2;
    const std::vector<std::string> klucze = { kluczPub("klucz") };
    const std::string Z1 = "aaaaaaaaaaaaaaaa", Z2 = "bbbbbbbbbbbbbbbb";

    // --- podpis ---
    {
        const std::string m = "{\"x\":1}";
        const auto sig = podpisz(m);
        SPRAWDZ(sprawdzPodpis(m, sig, klucze, PRZESTRZEN_PODPISU));
        SPRAWDZ(!sprawdzPodpis(m + " ", sig, klucze, PRZESTRZEN_PODPISU));
        SPRAWDZ(!sprawdzPodpis(m, sig, { kluczPub("obcy") }, PRZESTRZEN_PODPISU));
        SPRAWDZ(!sprawdzPodpis(m, sig, {}, PRZESTRZEN_PODPISU));
        SPRAWDZ(!sprawdzPodpis(m, podpisz(m, "obcy"), klucze, PRZESTRZEN_PODPISU));
        SPRAWDZ(!sprawdzPodpis(m, podpisz(m, "klucz", "inna-przestrzen"), klucze, PRZESTRZEN_PODPISU));
        SPRAWDZ(!sprawdzPodpis(m, "", klucze, PRZESTRZEN_PODPISU));
        auto zepsuty = sig;
        zepsuty[60] = zepsuty[60] == 'A' ? 'B' : 'A';
        SPRAWDZ(!sprawdzPodpis(m, zepsuty, klucze, PRZESTRZEN_PODPISU));
    }

    // --- ścieżki ---
    SPRAWDZ(poprawnaSciezka("init.lua"));
    SPRAWDZ(poprawnaSciezka("modules/client/client.lua"));
    SPRAWDZ(poprawnaSciezka("data/fonts/otfont/Verdana Bold-11px.png"));
    SPRAWDZ(poprawnaSciezka("data/images/game/slots/right-hand (2).png"));
    SPRAWDZ(!poprawnaSciezka("../init.lua"));
    SPRAWDZ(!poprawnaSciezka("modules/../../x.lua"));
    SPRAWDZ(!poprawnaSciezka("/etc/passwd"));
    SPRAWDZ(!poprawnaSciezka("modules\\x.lua"));
    SPRAWDZ(!poprawnaSciezka("C:/x.lua"));
    SPRAWDZ(!poprawnaSciezka("Runaria.exe"));
    SPRAWDZ(!poprawnaSciezka("data/things/1525/Tibia.dat"));
    SPRAWDZ(!poprawnaSciezka("modules/con.lua"));
    SPRAWDZ(!poprawnaSciezka("modules//x.lua"));
    SPRAWDZ(!poprawnaSciezka("modules/x.lua."));
    SPRAWDZ(!parsujManifest(manifest(5, Z1, { { "init.lua", "a" }, { "../x", "b" } })));
    SPRAWDZ(!parsujManifest(manifest(5, Z1, { { "init.lua", "a" }, { "modules/A.lua", "b" }, { "modules/a.lua", "c" } })));
    SPRAWDZ(!parsujManifest(manifest(5, Z1, { { "init.lua", "a" }, { "data/x", "b" }, { "data/x/y", "c" } })));
    SPRAWDZ(!parsujManifest(manifest(5, Z1, { { "modules/a.lua", "b" } }))); // bez init.lua
    SPRAWDZ(parsujManifest(manifest(5, Z1, { { "init.lua", "a" } })));

    // --- instalacja: wersja 5 z paczki, zrodla Z1 ---
    const auto inst = T / "inst";
    const std::vector<Plik> baza = { { "init.lua", "print(1)" }, { "modules/a/a.lua", "A1" }, { "data/x.png", "PNG" } };
    for (const auto& p : baza)
        zapisz(inst / p.sciezka, p.tresc);
    zapisz(inst / "Runaria", "BINARKA-5");
    Kontekst k;
    k.katalog = T / "uzytkownik" / "aktualizacja";
    k.instalacja = inst;
    k.binarka = inst / "Runaria";
    k.wersjaBinarki = 5;
    k.zrodla = Z1;
    k.platforma = "linux";
    k.klucze = klucze;
    k.mozeBinarke = true;

    SPRAWDZ(start(k).nakladka.empty());

    // bez kluczy nic nie działa
    {
        auto bez = k;
        bez.klucze.clear();
        const auto m = manifest(6, Z1, baza);
        SPRAWDZ(planuj(bez, m, podpisz(m)).status == Status::Blad);
    }
    // stara i ta sama wersja: nic do zrobienia; podpis obcym kluczem: błąd
    {
        const auto m5 = manifest(5, Z1, baza);
        SPRAWDZ(planuj(k, m5, podpisz(m5)).status == Status::Brak);
        const auto m4 = manifest(4, Z1, baza);
        SPRAWDZ(planuj(k, m4, podpisz(m4)).status == Status::Brak);
        const auto m6 = manifest(6, Z1, baza);
        SPRAWDZ(planuj(k, m6, podpisz(m6, "obcy")).status == Status::Blad);
        SPRAWDZ(planuj(k, m6 + " ", podpisz(m6)).status == Status::Blad);
    }

    // --- wersja 6: zmiana jednego pliku Lua i nowy moduł ---
    const std::vector<Plik> v6 = { { "init.lua", "print(1)" }, { "modules/a/a.lua", "A2" }, { "modules/b/b.lua", "B" },
                                   { "data/x.png", "PNG" } };
    const auto m6 = manifest(6, Z1, v6);
    {
        const auto p = planuj(k, m6, podpisz(m6));
        SPRAWDZ(p.status == Status::Pliki);
        SPRAWDZ(p.doPobrania.size() == 2);
        // zły obiekt jest odrzucany
        SPRAWDZ(!zapiszObiekt(k, sha256Hex("A2"), "A3").empty());
        // instalacja przed pobraniem wszystkiego się nie udaje i nic nie przełącza
        SPRAWDZ(!zainstaluj(k).empty());
        SPRAWDZ(wczytajStan(k.katalog).aktualna == 0);
        pobierz(k, p, { { sha256Hex("A2"), "A2" }, { sha256Hex("B"), "B" } });
        SPRAWDZ(zainstaluj(k).empty());
        const auto s = start(k);
        SPRAWDZ(s.wersja == 6 && !s.nakladka.empty());
        SPRAWDZ(czytaj(s.nakladka / "modules/a/a.lua") == "A2");
        SPRAWDZ(czytaj(inst / "modules/a/a.lua") == "A1"); // instalacja nietknięta
        potwierdzStart(k);
        // po instalacji wersja 6 jest bieżąca
        SPRAWDZ(planuj(k, m6, podpisz(m6)).status == Status::Brak);
        // podrzucony stary manifest (5) też nic nie robi
        const auto m5 = manifest(5, Z1, baza);
        SPRAWDZ(planuj(k, m5, podpisz(m5)).status == Status::Brak);
    }

    // --- nakładka zmieniona na dysku: odrzucona przy starcie ---
    {
        const auto plik = k.katalog / "wersje/6/pliki/modules/a/a.lua";
        zapisz(plik, "ZLOSLIWY");
        SPRAWDZ(start(k).nakladka.empty());
        potwierdzStart(k);
        zapisz(plik, "A2");
        zapisz(k.katalog / "wersje/6/pliki/modules/zly/zly.otmod", "x");
        SPRAWDZ(start(k).nakladka.empty());
        potwierdzStart(k);
        fs::remove_all(k.katalog / "wersje/6/pliki/modules/zly");
        fs::create_symlink("/etc/passwd", k.katalog / "wersje/6/pliki/data/link");
        SPRAWDZ(start(k).nakladka.empty());
        potwierdzStart(k);
        fs::remove(k.katalog / "wersje/6/pliki/data/link");
        SPRAWDZ(start(k).wersja == 6);
        potwierdzStart(k);
    }

    // --- wersja 7: nowe źródła C++ -> nowa binarka ---
    const std::vector<Plik> v7 = { { "init.lua", "print(2)" }, { "modules/a/a.lua", "A2" }, { "modules/b/b.lua", "B" },
                                   { "data/x.png", "PNG" } };
    const auto m7 = manifest(7, Z2, v7, "linux", "BINARKA-7", 7);
    {
        // Android nie podmienia binarki: dostaje informację o nowym APK
        auto andr = k;
        andr.platforma = "android";
        andr.mozeBinarke = false;
        const auto pa = planuj(andr, m7, podpisz(m7));
        SPRAWDZ(pa.status == Status::Apk && pa.apkSha == sha256Hex("APK"));
        // Windows: brak binarki w wydaniu -> nic nie robimy
        auto win = k;
        win.platforma = "windows";
        SPRAWDZ(planuj(win, m7, podpisz(m7)).status == Status::Brak);
        // manifest z binarką identyczną z działającą, ale innymi zrodla: bez pętli aktualizacji
        const auto mPetla = manifest(7, Z2, v7, "linux", "BINARKA-5", 7);
        SPRAWDZ(planuj(k, mPetla, podpisz(mPetla)).status == Status::Blad);

        const auto p = planuj(k, m7, podpisz(m7));
        SPRAWDZ(p.status == Status::Binarka);
        SPRAWDZ(p.doPobrania.size() == 2);
        pobierz(k, p, { { sha256Hex("print(2)"), "print(2)" }, { sha256Hex("BINARKA-7"), "BINARKA-7" } });
        SPRAWDZ(zainstaluj(k).empty());
        SPRAWDZ(czytaj(inst / "Runaria") == "BINARKA-7");
        SPRAWDZ(czytaj(inst / "Runaria.poprzednia") == "BINARKA-5");
        // stary program (zrodla Z1) nie podpina nakładki dla Z2
        SPRAWDZ(start(k).nakladka.empty());
    }
    // nowy program: wersja 7, Z2
    auto k7 = k;
    k7.wersjaBinarki = 7;
    k7.zrodla = Z2;
    {
        // stan.proby wyzerowane przez start() starego programu? nie: liczymy dalej
        auto s = wczytajStan(k.katalog);
        s.proby = 0;
        zapiszStan(k.katalog, s);
        const auto w = start(k7);
        SPRAWDZ(w.wersja == 7 && czytaj(w.nakladka / "init.lua") == "print(2)");
        // kolejne starty w tym samym procesie i żywe procesy (pid 1) się nie liczą
        start(k7);
        start(k7);
        zapisz(k.katalog / "starty" / "1", "7");
        SPRAWDZ(start(k7).wersja == 7);
        SPRAWDZ(wczytajStan(k.katalog).proby == 0);
        // trzy procesy zakończone przed potwierdzeniem: następny start przywraca poprzedni program i pliki
        for (const char* pid : { "900001", "900002", "900003" })
            zapisz(k.katalog / "starty" / pid, "7");
        const auto r = start(k7);
        SPRAWDZ(r.uruchomPonownie);
        SPRAWDZ(czytaj(inst / "Runaria") == "BINARKA-5");
        SPRAWDZ(czytaj(inst / "Runaria.zla") == "BINARKA-7");
        const auto st = wczytajStan(k.katalog);
        SPRAWDZ(st.aktualna == 6 && st.zle.size() == 1 && st.zle[0] == 7);
        // stary program wraca na nakładkę 6 i nie instaluje ponownie wersji 7
        const auto w2 = start(k);
        SPRAWDZ(w2.wersja == 6);
        potwierdzStart(k);
        SPRAWDZ(planuj(k, m7, podpisz(m7)).status == Status::Brak);
    }

    // --- ręczna instalacja nowszej paczki po aktualizacji programu: bez cofania do starego programu ---
    {
        auto st = wczytajStan(k.katalog);
        st.aktualna = 7;
        st.binarkaWersja = 7;
        st.binarkaSha = sha256Hex("BINARKA-7");
        st.poprzedniaSha = sha256Hex("BINARKA-5");
        zapiszStan(k.katalog, st);
        zapisz(inst / "Runaria", "BINARKA-9");
        zapisz(inst / "Runaria.poprzednia", "BINARKA-5");
        auto k9 = k;
        k9.wersjaBinarki = 9;
        k9.zrodla = "cccccccccccccccc";
        for (const char* pid : { "900011", "900012", "900013" })
            zapisz(k.katalog / "starty" / pid, "7");
        const auto w = start(k9);
        SPRAWDZ(!w.uruchomPonownie && w.nakladka.empty());
        SPRAWDZ(czytaj(inst / "Runaria") == "BINARKA-9");
        SPRAWDZ(!fs::exists(inst / "Runaria.poprzednia"));
        SPRAWDZ(wczytajStan(k.katalog).binarkaWersja == 0 && wczytajStan(k.katalog).aktualna == 0);
    }

    // --- świeża paczka ze strony (nowsza niż nakładka) wygrywa ---
    {
        auto nowa = k;
        nowa.wersjaBinarki = 9;
        SPRAWDZ(start(nowa).nakladka.empty());
    }

    fs::remove_all(T);
    if (bledy) {
        std::cerr << bledy << " błędów" << std::endl;
        return 1;
    }
    std::cout << "OK: wszystkie testy aktualizacji przeszły" << std::endl;
    return 0;
}
