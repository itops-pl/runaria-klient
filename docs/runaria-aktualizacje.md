# Runaria: autoaktualizacja klienta

## Co się aktualizuje

| Platforma | Pliki Lua i dane | Program |
|---|---|---|
| Windows (OpenGL i DirectX) | sama, przy starcie | sam, przy starcie (kopia poprzedniego obok) |
| Linux | sama, przy starcie | sam, przy starcie |
| macOS | sama, przy starcie | sam, przy starcie (nie sprawdzone na prawdziwym Macu) |
| Android | sama, przy starcie (gdy APK jest zgodny) | komunikat „Nowa wersja” z linkiem do runaria.pl/pobierz |

„Zgodny” znaczy: program zbudowano z tych samych źródeł C++ co nowe pliki Lua (`zrodla` w manifeście,
`tools/runaria/zrodla.sh`). Zmiana samych Lua lub danych nie wymaga nowego programu ani nowego APK.

## Jak to działa

1. CI (`.github/workflows/ci.yml`, job publish) buduje paczki i `aktualizacja.json` (`tools/runaria/manifest.py`):
   numer wydania (numer przebiegu CI), skrót źródeł, ścieżka + SHA-256 + rozmiar każdego pliku
   (`init.lua`, `otclientrc.lua`, `config.ini`, `cacert.pem`, `modules/`, `mods/`, `data/` bez `data/things/`)
   i binarki zbudowane w tym przebiegu. Każda binarka ma wkompilowany numer wydania i skrót źródeł
   (`tools/runaria/wersja.sh` -> `runaria_wersja_gen.h`).
2. Serwer: `sudo skrypty/09-paczki-klienta.sh` publikuje paczki i wywołuje `10-aktualizacja-klienta.sh przygotuj`,
   które układa pliki jako `https://runaria.pl/klient/aktualizacja/obiekty/<sha256>`. Manifest czeka na podpis.
3. Właściciel na swoim Macu: `skrypty/mac/podpisz-aktualizacje.sh` (repo serwera) pobiera manifest z GitHuba
   i podpisuje go `ssh-keygen -Y sign` kluczem Ed25519, który nigdy nie opuszcza Maca.
4. Serwer: `sudo skrypty/10-aktualizacja-klienta.sh opublikuj <podpis>` sprawdza podpis, wersję i komplet plików
   i publikuje `manifest.json` + `manifest.sig`.
5. Klient przy starcie (`modules/updater`, C++ `g_aktualizacja`):
   - pobiera manifest i podpis, C++ sprawdza podpis kluczem wkompilowanym w program (`runaria_klucze.h`);
   - przyjmuje tylko wersję wyższą niż bieżąca i niż każda już zainstalowana, pomija wersje wycofane;
   - pobiera tylko zmienione pliki, adresy buduje C++ (`https://runaria.pl/klient/aktualizacja/obiekty/<sha256>`),
     każdy plik jest sprawdzany SHA-256 przed zapisem;
   - składa pełną kopię w `<katalog użytkownika>/aktualizacja/wersje/<N>.nowa`, sprawdza ją całą, przełącza
     wersję przez rename i zapis stanu (`stan.json`, zapis atomowy), poprzednia wersja zostaje;
   - program: zapis `<program>.nowa`, sprawdzenie sumy, `<program>` -> `<program>.poprzednia`, `.nowa` -> `<program>`;
   - restart.
6. Każdy start (C++, przed `init.lua`): wersja z katalogu użytkownika jest podpinana tylko po ponownym sprawdzeniu
   podpisu, zgodności z programem i SHA-256 każdego pliku (plik spoza manifestu albo dowiązanie = odrzucenie).
   Kod z aktualizacji nigdy nie jest wykonywany z niesprawdzonego pliku. Pliki gry z folderu instalacji
   (`data/things`) zostają. Klient nie ładuje już `runariarc.lua` ani paczek `*.otpkg` (mogłyby leżeć w katalogu
   użytkownika, poza kontrolą). Katalog ustawień użytkownika nadal jest w ścieżce wyszukiwania (konfiguracja);
   ktoś, kto może pisać do katalogu użytkownika, może też zmienić sam folder gry, więc to poza modelem zagrożeń.
7. Wycofanie: każdy start z nakładką zostawia znacznik `starty/<pid>`, usuwany przez `potwierdzStart`
   (5 s po załadowaniu modułów). Znacznik procesu, który już nie żyje, to nieudany start; działające okna gry
   się nie liczą. Po 3 nieudanych startach klient wraca do poprzedniej wersji plików, a jeśli ta wersja podmieniła
   program (i zgadza się suma zapisanego programu i kopii), przywraca `<program>.poprzednia` i uruchamia go.
   Wycofana wersja trafia na listę `zle` i nie jest instalowana ponownie. Po ręcznej instalacji nowszej paczki
   stan wycofania jest kasowany (suma programu nie zgadza się z zapisaną). Plik stanu chroni blokada `stan.lock`.
   Nie da się wycofać programu, który nie dochodzi nawet do `main()` (np. brak biblioteki): wtedy pomaga tylko
   ponowna instalacja ze strony, dlatego binarki z CI trzeba sprawdzić przed podpisem.

Katalog użytkownika: Windows `%APPDATA%\runaria\runaria\aktualizacja`, Linux `~/.local/share/runaria/aktualizacja`,
macOS `~/Library/Application Support/runaria/aktualizacja`, Android katalog aplikacji `aktualizacja`.

## Bezpieczeństwo

- Klucz prywatny podpisu jest tylko u właściciela, offline. Nie ma go w CI ani na serwerze WWW.
  Przejęcie serwera runaria.pl albo podsłuch TLS nie wystarczy do podsunięcia graczom kodu.
- Przejęcie repozytorium lub CI nadal jest groźne (podpisuje się to, co zbudowało CI). Właściciel widzi
  przed podpisem numer wersji i commit, warto go zerknąć na GitHubie.
- Odpowiedzi HTTP aktualizacji mają limit rozmiaru (manifest 8 MB, podpis 64 KB, plik = rozmiar z manifestu)
  i nie podążają za przekierowaniami.
- Adres aktualizacji jest wpisany w program, Lua i serwer nie mogą go zmienić. Ścieżki plików są ograniczone
  do kodu i danych klienta (bez `..`, ścieżek absolutnych, `data/things`, nazw zarezerwowanych w Windows).
- Usunięte upstreamowe `launchCorrect()`, które uruchamiało najnowszy plik `<nazwa>-*.exe` z folderu gry bez weryfikacji.
- Bez klucza w `runaria_klucze.h` albo bez `runaria_wersja_gen.h` (budowa lokalna) aktualizacja jest wyłączona.
- Ochrona przed zamrożeniem (ukrycie nowych wersji przez atakującego) nie jest pełna: stary podpisany manifest
  nic nie zainstaluje, ale klient nie wie, że istnieje nowszy. Manifest nie ma daty ważności.

## Klucz podpisu

Jednorazowo na Macu: `skrypty/mac/podpisz-aktualizacje.sh nowy-klucz`. Część publiczną
(`ssh-ed25519 AAAA... runaria-aktualizacje`) wpisz:
- w `src/framework/core/runaria_klucze.h` (sama część `AAAA...`),
- w `serwer/klient/klucze-aktualizacji.pub` w repo serwera (cała linia).

Programy zbudowane przed dodaniem klucza nie aktualizują się same: trzeba raz pobrać paczkę ze strony.

Wymiana klucza: dodaj nowy obok starego, wydaj i podpisz wersję starym kluczem, poczekaj aż gracze się zaktualizują,
dopiero potem usuń stary.

## Android

APK nie podmieni się bez instalatora systemu. Klient pokazuje komunikat z linkiem do runaria.pl/pobierz,
gdy manifest ma nowszy APK, a źródła C++ się zmieniły. Instalacja nowego APK na starym wymaga, żeby oba były
podpisane TYM SAMYM kluczem. Obecnie każdy build CI ma inny klucz debug, więc gracz musi odinstalować starą wersję.
Do zrobienia przez właściciela: stały keystore w sekretach CI.

## Testy

`tests/runaria/uruchom.sh` (Docker): podpis SSHSIG (prawdziwy ssh-keygen), ścieżki, aktualizacja plików,
podmiana programu, ochrona przed cofnięciem wersji, odrzucenie zmienionej nakładki, wycofanie po nieudanych startach.
