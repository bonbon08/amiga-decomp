"""Amiga-Grafik nach PIL-Bildern: IFF/ILBM/PBM, Workbench-Icons, rohe Bitplanes."""
from __future__ import annotations

import struct
from dataclasses import dataclass, field
from typing import Iterator

from PIL import Image

from . import lzhuf


class GfxError(Exception):
    pass


Palette = list[tuple[int, int, int]]

MAX_PIXELS = 64_000_000
CAMG_HAM, CAMG_EHB, CAMG_HIRES, CAMG_LACE = 0x800, 0x80, 0x8000, 0x4

# Standardfarben der Workbench: 1.x (blau) und ab 2.0 (grau)
WB1_PALETTE: Palette = [(0x00, 0x55, 0xAA), (0xFF, 0xFF, 0xFF), (0x00, 0x00, 0x22), (0xFF, 0x88, 0x00)]
WB2_PALETTE: Palette = [(0xAA, 0xAA, 0xAA), (0x00, 0x00, 0x00), (0xFF, 0xFF, 0xFF), (0x66, 0x88, 0xBB)]


def grey_palette(n: int) -> Palette:
    return [(v, v, v) for v in (i * 255 // max(n - 1, 1) for i in range(n))]


def rgb4(v: int) -> tuple[int, int, int]:
    return ((v >> 8 & 15) * 17, (v >> 4 & 15) * 17, (v & 15) * 17)


# -- Bitplanes -------------------------------------------------------------

_SPREAD = [bytes(b >> (7 - i) & 1 for i in range(8)) for b in range(256)]


def _expand(row: bytes, bit: int) -> int:
    """Eine Planezeile als grosse Zahl: ein Byte pro Pixel, Wert 0 oder 1<<bit."""
    return int.from_bytes(b"".join([_SPREAD[b] for b in row]), "big") << bit


def planar_rows_to_chunky(rows: list[bytes], width: int) -> bytes:
    """rows = Zeilen der Planes 0..n-1 (max. 8) derselben Bildzeile."""
    acc = 0
    for bit, r in enumerate(rows):
        acc |= _expand(r, bit)
    return acc.to_bytes(len(rows[0]) * 8, "big")[:width]


def decode_planes(data: bytes, width: int, height: int, depth: int, *,
                  offset: int = 0, interleaved: bool = False,
                  rowbytes: int | None = None) -> bytes:
    """Rohe Bitplanes zu einem Byte pro Pixel. Fehlende Daten gelten als 0."""
    if not (0 < width and 0 < height and 1 <= depth <= 8) or width * height > MAX_PIXELS:
        raise GfxError(f"Unplausible Bildmasse {width}x{height}x{depth}")
    rb = rowbytes or (width + 15) // 16 * 2
    if rb * 8 < width:
        raise GfxError("rowbytes ist zu klein fuer die Breite")
    need = rb * height * depth
    buf = data[offset:offset + need].ljust(need, b"\0")
    out = []
    for y in range(height):
        if interleaved:
            starts = [(y * depth + p) * rb for p in range(depth)]
        else:
            starts = [(p * height + y) * rb for p in range(depth)]
        out.append(planar_rows_to_chunky([buf[s:s + rb] for s in starts], width))
    return b"".join(out)


def indexed_image(pixels: bytes, width: int, height: int, palette: Palette) -> Image.Image:
    im = Image.frombytes("P", (width, height), pixels)
    pal = (palette + [(0, 0, 0)] * 256)[:256]
    im.putpalette([c for rgb in pal for c in rgb])
    return im


# -- IFF -------------------------------------------------------------------

def unpack_byterun1(src: bytes, size: int) -> bytes:
    out = bytearray()
    i = 0
    while len(out) < size and i < len(src):
        n = src[i]
        i += 1
        if n < 128:
            out += src[i:i + n + 1]
            i += n + 1
        elif n > 128 and i < len(src):
            out += src[i:i + 1] * (257 - n)
            i += 1
    return bytes(out[:size]).ljust(size, b"\0")


def iff_chunks(data: bytes) -> Iterator[tuple[bytes, bytes]]:
    pos = 0
    while pos + 8 <= len(data):
        cid, n = struct.unpack_from(">4sI", data, pos)
        yield cid, data[pos + 8:pos + 8 + n]
        pos += 8 + n + (n & 1)


@dataclass
class Picture:
    image: Image.Image
    info: str
    aspect: tuple[int, int] = (1, 1)
    palette: Palette = field(default_factory=list)


def decode_iff(data: bytes) -> Picture:
    if data[:4] != b"FORM" or data[8:12] not in (b"ILBM", b"PBM "):
        raise GfxError("Kein IFF-ILBM/PBM")
    form = data[8:12]
    size = struct.unpack_from(">I", data, 4)[0]
    chunks: dict[bytes, bytes] = {}
    for cid, body in iff_chunks(data[12:8 + size]):
        chunks.setdefault(cid, body)
    if b"BMHD" not in chunks or len(chunks[b"BMHD"]) < 20:
        raise GfxError("BMHD fehlt")
    if b"BODY" not in chunks:
        raise GfxError("Kein Bildinhalt (nur Palette)")
    w, h, _, _, depth, masking, comp, _, transp, xa, ya, _, _ = struct.unpack(
        ">HHhhBBBBHBBHH", chunks[b"BMHD"][:20])
    if not w or not h or w * h > MAX_PIXELS:
        raise GfxError(f"Unplausible Bildmasse {w}x{h}")
    if comp not in (0, 1):
        raise GfxError(f"Unbekannte Kompression {comp}")
    cmap = chunks.get(b"CMAP", b"")
    pal: Palette = [tuple(cmap[i:i + 3]) for i in range(0, len(cmap) - 2, 3)]
    # Alte Programme speichern 4-Bit-Farben nur im oberen Nibble
    if pal and all(c & 15 == 0 for rgb in pal for c in rgb):
        pal = [tuple(c | c >> 4 for c in rgb) for rgb in pal]
    mode = struct.unpack(">I", chunks[b"CAMG"][:4])[0] if len(chunks.get(b"CAMG", b"")) >= 4 else 0

    if form == b"PBM ":
        rb = w + (w & 1)
        raw = chunks[b"BODY"]
        raw = unpack_byterun1(raw, rb * h) if comp else raw.ljust(rb * h, b"\0")
        px = b"".join(raw[y * rb:y * rb + w] for y in range(h))
        return Picture(indexed_image(px, w, h, pal or grey_palette(256)),
                       f"PBM {w}x{h}, {len(pal)} Farben", (xa or 1, ya or 1), pal)

    if not 1 <= depth <= 8 and depth not in (24, 32):
        raise GfxError(f"Farbtiefe {depth} wird nicht unterstuetzt")
    rb = (w + 15) // 16 * 2
    nplanes = depth + (masking == 1)
    need = rb * nplanes * h
    raw = chunks[b"BODY"]
    raw = unpack_byterun1(raw, need) if comp else raw[:need].ljust(need, b"\0")

    def chunky(first: int, count: int) -> bytes:
        return b"".join(
            planar_rows_to_chunky(
                [raw[(y * nplanes + p) * rb:(y * nplanes + p + 1) * rb]
                 for p in range(first, first + count)], w)
            for y in range(h))

    aspect = (xa or 1, ya or 1)
    if depth >= 24:
        bands = [Image.frombytes("L", (w, h), chunky(i * 8, 8)) for i in range(depth // 8)]
        return Picture(Image.merge("RGB" if depth == 24 else "RGBA", bands),
                       f"ILBM {w}x{h}, {depth} Bit", aspect)

    px = chunky(0, depth)
    ham = bool(mode & CAMG_HAM) and depth in (5, 6, 7, 8)
    if ham:
        return Picture(decode_ham(px, w, h, depth, pal), f"ILBM {w}x{h}, HAM{depth}", aspect, pal)
    # EHB: Kennung oder 6 Planes mit hoechstens 32 Farben
    if depth == 6 and (mode & CAMG_EHB or 0 < len(pal) <= 32):
        base = (pal + [(0, 0, 0)] * 32)[:32]
        pal = base + [tuple(c >> 1 for c in rgb) for rgb in base]
        kind = "EHB"
    else:
        kind = f"{1 << depth} Farben"
    im = indexed_image(px, w, h, pal or grey_palette(1 << depth))
    if masking == 1:
        im = im.convert("RGBA")
        im.putalpha(Image.frombytes("L", (w, h), chunky(depth, 1)).point(lambda v: 255 * v))
    elif masking == 2 and transp < 256:
        im.info["transparency"] = transp
    return Picture(im, f"ILBM {w}x{h}, {kind}", aspect, pal)


def decode_ham(px: bytes, w: int, h: int, depth: int, pal: Palette) -> Image.Image:
    # HAM5/HAM7: das fehlende oberste Steuerbit gilt als 0
    bits = 4 if depth <= 6 else 6
    mask = (1 << bits) - 1
    scale = [v * 255 // mask for v in range(mask + 1)]
    base = (pal + [(0, 0, 0)] * (mask + 1))[:mask + 1]
    out = bytearray(w * h * 3)
    o = 0
    for y in range(h):
        r, g, b = base[0]
        for v in px[y * w:(y + 1) * w]:
            c, d = v >> bits, v & mask
            if c == 0:
                r, g, b = base[d]
            elif c == 1:
                b = scale[d]
            elif c == 2:
                r = scale[d]
            else:
                g = scale[d]
            out[o] = r
            out[o + 1] = g
            out[o + 2] = b
            o += 3
    return Image.frombytes("RGB", (w, h), bytes(out))


# -- Workbench-Icons -------------------------------------------------------

def decode_icon(data: bytes) -> list[Picture]:
    """Klassische .info-Datei: ein oder zwei Bilder (normal, ausgewaehlt)."""
    if len(data) < 78 or data[:4] != b"\xe3\x10\x00\x01":
        raise GfxError("Kein Workbench-Icon")
    render, select = struct.unpack_from(">II", data, 22)
    wb2 = data[47] == 1
    pos = 78 + (56 if struct.unpack_from(">I", data, 66)[0] else 0)
    out = []
    for ptr, name in ((render, "normal"), (select, "ausgewaehlt")):
        if not ptr:
            continue
        if pos + 20 > len(data):
            raise GfxError("Icon ist abgeschnitten")
        _, _, w, h, depth, img = struct.unpack_from(">hhHHHI", data, pos)
        pos += 20
        if not w or not h or not img or not depth:
            continue
        if depth > 8:
            raise GfxError(f"Icon mit {depth} Planes")
        px = decode_planes(data, w, h, depth, offset=pos)
        pos += (w + 15) // 16 * 2 * h * depth
        pal = list(WB2_PALETTE if wb2 else WB1_PALETTE)
        if depth > 2:  # MagicWB/8-Farben-Icons: Farben 4..7 sind nicht festgelegt
            pal += grey_palette((1 << depth) - 4)
        out.append(Picture(indexed_image(px, w, h, pal),
                           f"Icon {w}x{h}x{depth} ({name})", palette=pal))
    return out


# -- Suche -----------------------------------------------------------------

def find_iff(data: bytes) -> Iterator[tuple[int, Picture]]:
    """Alle ILBM/PBM-Bilder in beliebigen Daten, auch in ANIMs und Rohdisks."""
    pos = data.find(b"FORM")
    while pos >= 0:
        if data[pos + 8:pos + 12] in (b"ILBM", b"PBM "):
            size = struct.unpack_from(">I", data, pos + 4)[0]
            if size <= len(data) - pos:
                try:
                    yield pos, decode_iff(data[pos:pos + 8 + size])
                except GfxError:
                    pass
        pos = data.find(b"FORM", pos + 4)


@dataclass
class CopperList:
    offset: int
    length: int
    palette: Palette
    depth: int | None
    registers: dict[int, int]


def find_copperlists(data: bytes, min_colors: int = 4) -> Iterator[CopperList]:
    """Sucht Copperlisten: Folgen von MOVE/WAIT, die Farbregister setzen."""
    n = len(data) & ~1
    words = struct.unpack(f">{n // 2}H", data[:n])
    i = 0
    while i + 1 < len(words):
        if not (0x180 <= words[i] <= 0x1BE and not words[i] & 1 and words[i + 1] < 0x1000):
            i += 1
            continue
        start = i
        # rueckwaerts bis zum Anfang der Liste
        while start >= 2 and _is_copper(words[start - 2], words[start - 1]):
            start -= 2
        regs: dict[int, int] = {}
        j = start
        while j + 1 < len(words) and _is_copper(words[j], words[j + 1]):
            if not words[j] & 1:
                regs.setdefault(words[j], words[j + 1])
            j += 2
        colors = {(r - 0x180) // 2: v for r, v in regs.items() if 0x180 <= r <= 0x1BE}
        if len(colors) >= min_colors:
            pal = [rgb4(colors.get(k, 0)) for k in range(max(colors) + 1)]
            con = regs.get(0x100)
            yield CopperList(start * 2, (j - start) * 2, pal,
                             (con >> 12 & 7) if con is not None else None, regs)
        i = max(j, i + 1)


def _is_copper(a: int, b: int) -> bool:
    if a & 1:  # WAIT/SKIP
        return a != 0xFFFF and b & 0x8000 != 0
    if 0x180 <= a <= 0x1BE:
        return b < 0x1000
    return 0x80 <= a < 0x180 or 0x1DC <= a <= 0x1E4


# -- PIK (Space 1889) ------------------------------------------------------

def decode_pik(data: bytes) -> Picture:
    """64-Byte-Kopf (Masse, Groessen, 16 RGB-Farben), danach LZHUF, 1 Byte pro Pixel."""
    if len(data) < 64 or data[:2] != b"\x14\x00":
        raise GfxError("Kein PIK-Bild")
    w, h, packed, size = struct.unpack_from(">HHII", data, 4)
    if not size or size != w * h or packed > len(data) - 64 or size > MAX_PIXELS:
        raise GfxError("PIK-Kopf ist unplausibel")
    px, used = lzhuf.decompress_ex(data[64:64 + packed], size)
    if used > packed:
        raise GfxError("PIK-Daten sind abgeschnitten")
    # Farben liegen als Vielfache von 16 vor (4 Bit pro Kanal)
    pal: Palette = [tuple((c >> 4) * 17 for c in data[i:i + 3]) for i in range(16, 64, 3)]
    return Picture(indexed_image(px, w, h, pal), f"PIK {w}x{h}, 16 Farben", palette=pal)


def split_archive(data: bytes) -> list[bytes] | None:
    """Archiv: Anzahl, dann (Offset, Laenge) je Eintrag, dann die Daten."""
    if len(data) < 12:
        return None
    n = struct.unpack_from(">I", data)[0]
    if not 1 <= n <= 4096 or 4 + 8 * n > len(data):
        return None
    table = list(struct.iter_unpack(">II", data[4:4 + 8 * n]))
    if table[0][0] != 4 + 8 * n or any(o + s > len(data) for o, s in table):
        return None
    return [data[o:o + s] for o, s in table]


def convert(data: bytes) -> list[tuple[str, Picture]]:
    """Alle erkannten Bilder einer Datei als (Namenszusatz, Bild)."""
    if data[:4] == b"\xe3\x10\x00\x01":
        try:
            return [("" if i == 0 else "_sel", p) for i, p in enumerate(decode_icon(data))]
        except GfxError:
            return []
    if data[:2] == b"\x14\x00":
        try:
            return [("", decode_pik(data))]
        except GfxError:
            pass
    parts = split_archive(data)
    if parts:
        out = []
        for i, part in enumerate(parts):
            try:
                out.append((f"_{i:03d}", decode_pik(part)))
            except GfxError:
                pass
        if out:
            return out
    return [("" if off == 0 else f"_{off:06x}", p) for off, p in find_iff(data)]
