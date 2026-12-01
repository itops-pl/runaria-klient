#!/usr/bin/env python3
"""Runaria: tworzy wersje czcionek bitmapowych klienta w układzie Windows-1250 (polskie znaki).

Klient rysuje tekst bajt po bajcie (jeden bajt = jeden glif). C++ zamienia tekst UTF-8 na cp1250
(stdext::utf8_to_cp1250), więc każda tekstura czcionki musi mieć glify w układzie cp1250.
Oryginalne tekstury (cp1252) zostają bez zmian, skrypt zapisuje obok pliki "<tekstura>-pl.png"
i przestawia na nie pliki .otfont. Uruchomienie ponowne daje ten sam wynik (czyta tylko oryginały).

Polskie litery:
  - jeśli inna tekstura tej samej czcionki ma już gotowe polskie glify (pliki *_cp1250.png), są kopiowane;
  - w przeciwnym razie składane z elementów tej samej czcionki: akcent z é/É, kropka z i,
    ogonek z odbitego poziomo ç/Ç, kreska ł/Ł rysowana na trzonie litery;
  - gdy czcionka nie ma potrzebnych elementów, zostaje sama litera bazowa (ą -> a), nigdy pusty znak.

Użycie: python3 -I tools/runaria/czcionki_cp1250.py data/fonts/otfont
"""
import os
import re
import sys

from PIL import Image

POLISH = {
    'ą': ('a', 'ogonek'), 'ę': ('e', 'ogonek'), 'Ą': ('A', 'ogonek'), 'Ę': ('E', 'ogonek'),
    'ć': ('c', 'acute'), 'ń': ('n', 'acute'), 'ś': ('s', 'acute'), 'ź': ('z', 'acute'),
    'Ć': ('C', 'acute'), 'Ń': ('N', 'acute'), 'Ś': ('S', 'acute'), 'Ź': ('Z', 'acute'),
    'ż': ('z', 'dot'), 'Ż': ('Z', 'dot'), 'ł': ('l', 'stroke'), 'Ł': ('L', 'stroke'),
}

# gotowe polskie glify (te same czcionki, ręcznie narysowane w upstreamie)
DONORS = {
    'verdana-11px-antialised_cp1252.png': 'verdana-11px-antialised_cp1250.png',
    'verdana-11px-monochrome_cp1252.png': 'verdana-11px-monochrome_cp1250.png',
    'verdana-11px-rounded_cp1252.png': 'verdana-11px-rounded_cp1250.png',
}


def byte_of(ch, enc):
    return ch.encode(enc)[0]


def parse_otfont(path):
    text = open(path, encoding='utf-8').read()
    def val(key, default=None):
        m = re.search(r'^\s*' + re.escape(key) + r':\s*(.+?)\s*$', text, re.M)
        return m.group(1) if m else default
    w, h = (int(x) for x in val('glyph-size').split())
    return {
        'text': text,
        'texture': val('texture'),
        'glyph': (w, h),
        'first': int(val('first-glyph', '32')),
        'height': int(val('height', str(h))),
    }


class Atlas:
    def __init__(self, image, glyph, first):
        self.im = image
        self.gw, self.gh = glyph
        self.first = first
        self.cols = image.width // self.gw

    def box(self, code):
        i = code - self.first
        x, y = (i % self.cols) * self.gw, (i // self.cols) * self.gh
        return (x, y, x + self.gw, y + self.gh)

    def has(self, code):
        b = self.box(code)
        return code >= self.first and b[3] <= self.im.height

    def get(self, code):
        return self.im.crop(self.box(code))

    def put(self, code, cell):
        self.im.paste(cell, self.box(code)[:2])


def alpha(cell, x, y):
    return cell.getpixel((x, y))[3]


def ink(cell, threshold=1):
    pts = [(x, y) for y in range(cell.height) for x in range(cell.width) if alpha(cell, x, y) >= threshold]
    return pts


def bbox(pts):
    if not pts:
        return None
    xs = [p[0] for p in pts]
    ys = [p[1] for p in pts]
    return min(xs), min(ys), max(xs), max(ys)


def diff_mark(accented, base, above=True):
    """Piksele akcentu: są w znaku z akcentem, nie ma ich w literze bazowej; nad (lub pod) literą."""
    bb = bbox(ink(base, 40))
    if not bb:
        return []
    pts = []
    for (x, y) in ink(accented, 1):
        if alpha(base, x, y) == 0 and ((above and y < bb[1]) or (not above and y > bb[3])):
            pts.append((x, y, accented.getpixel((x, y))))
    return pts


def strongest(cell):
    best = (0, 0, 0, 0)
    for (x, y) in ink(cell):
        p = cell.getpixel((x, y))
        if p[3] > best[3]:
            best = p
    return best


def center_x(cell, rows=None):
    pts = [p for p in ink(cell, 80) if rows is None or p[1] in rows]
    if not pts:
        pts = ink(cell, 1)
    if not pts:
        return cell.width / 2
    xs = [p[0] for p in pts]
    return (min(xs) + max(xs)) / 2


def place(cell, mark, dx, dy=0):
    out = cell.copy()
    for (x, y, px) in mark:
        nx, ny = x + dx, y + dy
        if 0 <= nx < out.width and 0 <= ny < out.height:
            old = out.getpixel((nx, ny))
            if px[3] > old[3]:
                out.putpixel((nx, ny), px)
    return out


def shift_right(cell, n):
    out = Image.new('RGBA', cell.size, (0, 0, 0, 0))
    out.paste(cell.crop((0, 0, cell.width - n, cell.height)), (n, 0))
    return out


def strip_common(cell, common):
    """Kopia glifu bez linii wspólnych dla całej czcionki (podkreślenie, przekreślenie), do pomiarów."""
    if not common:
        return cell
    out = cell.copy()
    for (x, y) in common:
        out.putpixel((x, y), (0, 0, 0, 0))
    return out


def synthesize(atlas, enc_src, ch):
    base_ch, kind = POLISH[ch]
    # piksele obecne w spacji to linie dekoracyjne (np. podkreślenie): pomijamy je przy pomiarach
    common = set(ink(atlas.get(0x20)))
    full = atlas.get(byte_of(base_ch, enc_src))
    base_measure = strip_common(full, common)
    if not ink(base_measure):
        return full
    upper = base_ch.isupper()
    get = lambda c: strip_common(atlas.get(byte_of(c, enc_src)), common)
    base = base_measure

    if kind == 'acute':
        acc = get('É' if upper else 'é')
        ref = get('E' if upper else 'e')
        mark = diff_mark(acc, ref, above=True)
        if not mark:
            return full
        mx = (min(p[0] for p in mark) + max(p[0] for p in mark)) / 2
        # akcent w é bywa przesunięty względem środka e; zachowujemy to przesunięcie
        dx = round(center_x(base) + (mx - center_x(ref)) - mx)
        return place(full, mark, dx)

    if kind == 'dot':
        accent = None
        if upper:
            acc = get('É')
            ref = get('E')
            accent = diff_mark(acc, ref, above=True)
        i_cell = get('i')
        n_cell = get('n')
        nb = bbox(ink(n_cell, 40))
        if not nb:
            return full
        dot = [(x, y, i_cell.getpixel((x, y))) for (x, y) in ink(i_cell, 1) if y < nb[1]]
        # tylko górna, oddzielona część "i"
        if not dot:
            return full
        stem_top = min(y for (x, y) in ink(i_cell, 1) if y >= nb[1]) if any(y >= nb[1] for (x, y) in ink(i_cell, 1)) else nb[1]
        dot = [p for p in dot if p[1] < stem_top]
        dmaxy = max(p[1] for p in dot)
        dot = [p for p in dot if p[1] > dmaxy - 3]
        if not dot:
            return full
        mx = (min(p[0] for p in dot) + max(p[0] for p in dot)) / 2
        dx = round(center_x(base) - mx)
        dy = 0
        if upper:
            if not accent:
                return full
            dy = max(p[1] for p in accent) - dmaxy
        return place(full, dot, dx, dy)

    if kind == 'ogonek':
        ced = get('Ç' if upper else 'ç')
        ref = get('C' if upper else 'c')
        mark = diff_mark(ced, ref, above=False)
        if not mark:
            return full
        minx = min(p[0] for p in mark)
        maxx = max(p[0] for p in mark)
        mirrored = [(minx + maxx - x, y, px) for (x, y, px) in mark]
        bb = bbox(ink(base, 80)) or bbox(ink(base, 1))
        # ogonek przy prawym dolnym rogu litery
        bottom_cols = [x for (x, y) in ink(base, 80) if y == bb[3]]
        right = max(bottom_cols) if bottom_cols else bb[2]
        top_of_mark = min(p[1] for p in mirrored)
        # prawy brzeg ogonka równo z prawym brzegiem litery, żeby nie zmieniać szerokości znaku
        dx = right - max(p[0] for p in mirrored)
        dy = (bb[3] + 1) - top_of_mark
        return place(full, mirrored, dx, dy)

    if kind == 'stroke':
        pts = ink(base, 120) or ink(base, 1)
        bb = bbox(pts)
        mid = (bb[1] + bb[3]) // 2 + (1 if not upper else 0)
        stem_cols = sorted({x for (x, y) in pts if y == mid})
        if not stem_cols:
            return full
        # pierwsza zwarta grupa kolumn = trzon
        left = stem_cols[0]
        right = left
        while right + 1 in stem_cols:
            right += 1
        cell = full
        if left - 1 < 0:
            cell = shift_right(full, 1)
            left, right = left + 1, right + 1
        color = strongest(cell)
        out = cell.copy()
        for (x, y) in ((left - 1, mid + 1), (right + 1, mid - 1)):
            if 0 <= x < out.width and 0 <= y < out.height:
                out.putpixel((x, y), color)
        return out

    return full


def convert(folder, texture, info, cache):
    src_path = os.path.join(folder, texture + '.png')
    out_name = texture + '-pl'
    if out_name in cache:
        return out_name
    im = Image.open(src_path).convert('RGBA')
    src = Atlas(im.copy(), info['glyph'], info['first'])
    dst = Atlas(im.copy(), info['glyph'], info['first'])
    donor = None
    donor_name = DONORS.get(texture + '.png')
    if donor_name and os.path.exists(os.path.join(folder, donor_name)):
        donor = Atlas(Image.open(os.path.join(folder, donor_name)).convert('RGBA'), info['glyph'], info['first'])

    for b in range(0x80, 0x100):
        if not dst.has(b):
            continue
        try:
            ch = bytes([b]).decode('cp1250')
        except UnicodeDecodeError:
            continue
        try:
            same = bytes([b]).decode('cp1252') == ch
        except UnicodeDecodeError:
            same = False
        if same:
            continue
        if donor is not None and donor.has(b) and ink(donor.get(b)):
            dst.put(b, donor.get(b))
            continue
        try:
            src_b = ch.encode('cp1252')[0]
            if src.has(src_b) and ink(src.get(src_b)):
                dst.put(b, src.get(src_b))
                continue
        except UnicodeEncodeError:
            pass
        if ch in POLISH:
            dst.put(b, synthesize(src, 'cp1252', ch))
        # pozostałe znaki spoza polskiego zostają jak w oryginale

    dst.im.save(os.path.join(folder, out_name + '.png'), optimize=True)
    cache.add(out_name)
    return out_name


def main(folder):
    cache = set()
    for name in sorted(os.listdir(folder)):
        if not name.endswith('.otfont'):
            continue
        path = os.path.join(folder, name)
        info = parse_otfont(path)
        texture = info['texture']
        if texture.endswith('-pl'):
            texture = texture[:-3]
        out = convert(folder, texture, info, cache)
        text = re.sub(r'^(\s*texture:\s*).+?\s*$', lambda m: m.group(1) + out, info['text'], count=1, flags=re.M)
        open(path, 'w', encoding='utf-8').write(text)
        print(f'{name}: {texture} -> {out}')


if __name__ == '__main__':
    main(sys.argv[1] if len(sys.argv) > 1 else 'data/fonts/otfont')
