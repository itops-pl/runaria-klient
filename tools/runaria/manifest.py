#!/usr/bin/env python3
"""Runaria: manifest autoaktualizacji (aktualizacja.json) i paczka plików (Runaria-pliki.zip).

Uruchamiany w CI (job publish) po spakowaniu paczek do out/. Manifest wymienia każdy plik
kodu i danych (ścieżka, SHA-256, rozmiar), binarki zbudowane w tym przebiegu oraz wersję APK.
Podpisuje go właściciel kluczem offline (ssh-keygen -Y sign), serwer publikuje go dopiero
z poprawnym podpisem (skrypty/10-aktualizacja-klienta.sh w repo serwera).
Reguły ścieżek muszą zgadzać się z poprawnaSciezka() w src/framework/core/runaria_aktualizacja_rdzen.cpp.

Użycie: manifest.py --wersja N --zrodla Z --commit SHA --out out
"""
import argparse
import hashlib
import json
import re
import sys
import zipfile
from pathlib import Path

PLIKI = ["init.lua", "otclientrc.lua", "cacert.pem", "config.ini"]
KATALOGI = ["data", "modules", "mods"]
ZNAKI = re.compile(r"[A-Za-z0-9/._\- ()\[\]]+")
ZAREZERWOWANE = {"CON", "PRN", "AUX", "NUL", *(f"COM{i}" for i in range(1, 10)), *(f"LPT{i}" for i in range(1, 10))}
BINARKI = {  # platforma: (paczka, ścieżka w paczce)
    "windows": ("Runaria-Windows.zip", "Runaria/Runaria.exe"),
    "windows-dx": ("Runaria-Windows-DirectX.zip", "Runaria/Runaria.exe"),
    # Linux: tylko do testów wewnętrznych, gracze nie dostają paczki ani aktualizacji
    "macos": ("Runaria-macOS.zip", "Runaria.app/Contents/MacOS/OTClient"),
}


def poprawna(s: str) -> bool:
    if not s or len(s) > 200 or s[0] == "/" or s[-1] == "/" or not ZNAKI.fullmatch(s):
        return False
    for c in s.split("/"):
        if c in ("", ".", "..") or c[0] == " " or c[-1] in " ." or c.split(".")[0].upper() in ZAREZERWOWANE:
            return False
    if s in PLIKI:
        return True
    if s == "data/things" or s.startswith("data/things/"):
        return False
    return s.startswith(("modules/", "mods/", "data/"))


def sha(dane: bytes) -> str:
    return hashlib.sha256(dane).hexdigest()


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--wersja", type=int, required=True)
    ap.add_argument("--zrodla", required=True)
    ap.add_argument("--commit", required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--kanal", default="testowa")
    a = ap.parse_args()
    if not re.fullmatch(r"[0-9a-f]{16,64}", a.zrodla) or a.wersja < 1:
        sys.exit("złe --zrodla albo --wersja")

    sciezki = [p for p in PLIKI if Path(p).is_file()]
    for k in KATALOGI:
        for p in sorted(Path(k).rglob("*")):
            if p.is_symlink():
                sys.exit(f"dowiązanie w danych: {p}")
            if p.is_file():
                s = p.as_posix()
                if s.startswith("data/things/"):
                    continue  # grafika gry: osobny mechanizm (client_assets)
                sciezki.append(s)
    pliki = {}
    male = set()
    for s in sorted(sciezki):
        if not poprawna(s):
            sys.exit(f"ścieżka niedozwolona w autoaktualizacji: {s}")
        if s.lower() in male:
            sys.exit(f"ścieżka różni się tylko wielkością liter: {s}")
        male.add(s.lower())
        dane = Path(s).read_bytes()
        pliki[s] = {"sha256": sha(dane), "rozmiar": len(dane)}
    if "init.lua" not in pliki:
        sys.exit("brak init.lua")

    binarki = {}
    for platforma, (paczka, wnetrze) in BINARKI.items():
        p = a.out / paczka
        if p.is_file():
            dane = zipfile.ZipFile(p).read(wnetrze)
            binarki[platforma] = {"sha256": sha(dane), "rozmiar": len(dane)}

    manifest = {
        "format": 1,
        "kanal": a.kanal,
        "wersja": a.wersja,
        "zrodla": a.zrodla,
        "commit": a.commit,
        "pliki": pliki,
        "binarki": binarki,
    }
    apk = a.out / "Runaria-Android.apk"
    if apk.is_file():
        # suma APK: klient pokazuje „nowa wersja” tylko, gdy strona naprawdę oferuje ten plik
        # (serwer publikuje wyłącznie APK podpisany stałym kluczem Runarii)
        manifest["android"] = {"wersja": a.wersja, "sha256": sha(apk.read_bytes())}

    tekst = json.dumps(manifest, sort_keys=True, separators=(",", ":"), ensure_ascii=True)
    (a.out / "aktualizacja.json").write_text(tekst, encoding="ascii")

    # wszystkie pliki manifestu w jednym archiwum: serwer robi z nich obiekty /klient/aktualizacja/obiekty/<sha256>
    with zipfile.ZipFile(a.out / "Runaria-pliki.zip", "w", zipfile.ZIP_DEFLATED) as z:
        for s in pliki:
            z.write(s, s)
    print(f"manifest: wersja {a.wersja}, {len(pliki)} plików, binarki: {', '.join(binarki) or 'brak'}, "
          f"android: {'tak' if 'android' in manifest else 'nie'}, sha256 {sha(tekst.encode())}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
