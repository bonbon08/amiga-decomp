"""Turrican II (Rainbow Arts, 1991): Dateitabelle der Trackloader-Disk und PAK+-Entpacker.

Zwei Fassungen: das Original als erweitertes ADF ("UAE--ADF", rohe Spuren mit eigener Marke 0x9521,
Tabelle am Anfang von Spur 2 mit Spur und Lage) und gecrackte Disks im normalen ADF:

Tabelle ab 0x1600: Name[4], Offset, Laenge, Merker (0x100 = gepackt). MAIN ist der ungepackte
Hauptcode, wird nach 0xC0 geladen und enthaelt bei 0xDCC den Entpacker. Dieser arbeitet am Platz:
Die gepackten Daten liegen buendig am Ende des Zielpuffers.
"""
from __future__ import annotations

import struct
from dataclasses import dataclass

from . import emu, unpack

TABLE, TABLE_END = 0x1600, 0x17E0
MAIN_BASE, DEPACK, WORK = 0xC0, 0xDCC, 0x1F0000
DEPACK_CODE = bytes.fromhex("2f182f18303c04002649")
BUFFER = 0x40000


@dataclass
class DiskFile:
    name: str
    offset: int
    size: int
    flags: int
    data: bytes = b""
    status: str = ""


RAW, SYNC, PAYLOAD, FIRST = b"UAE--ADF", 0x9521, 6800, 2


def raw_tracks(disk: bytes, count: int = 160) -> bytes:
    """Nutzdaten der rohen Spuren ab Spur 2, je 6800 Byte: Langworte aus ungeraden und geraden Bits."""
    out, pos = [], 648
    for t in range(count):
        sync, size = struct.unpack_from(">HH", disk, 8 + 4 * t)
        if sync == SYNC:
            body = disk[pos + 2:pos + 2 + 2 * PAYLOAD].ljust(2 * PAYLOAD, b"\0")
            v = struct.unpack(f">{PAYLOAD // 2}I", body)
            out.append(struct.pack(f">{PAYLOAD // 4}I", *((a & 0x55555555) << 1 | b & 0x55555555 for a, b in zip(v[::2], v[1::2]))))
        pos += size
    return b"".join(out)


def detect(disk: bytes) -> bool:
    if disk[:8] == RAW:
        head = raw_tracks(disk, FIRST + 1)
        return {b"MAIN", b"L1-1", b"MUS1"} <= {head[o:o + 4] for o in range(0, 480, 16)}
    names = {disk[o:o + 4] for o in range(TABLE, TABLE_END, 16)}
    return {b"MAIN", b"L1-1", b"MUS1"} <= names


def entries(disk: bytes, raw: bool = False) -> list[DiskFile]:
    """Liest die Tabelle; `raw`: `disk` sind die Nutzdaten aus `raw_tracks`."""
    out = []
    for o in range(0, 480, 16) if raw else range(TABLE, TABLE_END, 16):
        name, off, size, flags = struct.unpack_from(">4sIII", disk, o)
        if raw:
            off = ((off >> 16) - FIRST) * PAYLOAD + (off & 0xFFFF)
        if not name.strip(b"\0") or not all(32 < b < 127 for b in name):
            break
        out.append(DiskFile(name.decode(), off, size, flags))
    return out


def depack(main: bytes, packed: bytes) -> bytes:
    total = struct.unpack_from(">I", packed)[0]
    if not len(packed) < total < 0x80000:
        raise emu.EmuError("kein gueltiger PAK-Kopf")
    m = emu.call({MAIN_BASE: main, BUFFER + total - len(packed): packed}, DEPACK,
                 {"a0": BUFFER + total - len(packed), "a1": BUFFER, "a2": WORK})
    return m.read(BUFFER, total)


def extract(disk: bytes) -> list[DiskFile]:
    raw = disk[:8] == RAW
    if raw:
        disk = raw_tracks(disk)
    files = entries(disk, raw)
    main = next(f for f in files if f.name == "MAIN")
    code = disk[main.offset:main.offset + main.size]
    if code[:4] == b"PP20":
        code = unpack.unpack_powerpacker(code)
    if code[DEPACK - MAIN_BASE:][:len(DEPACK_CODE)] != DEPACK_CODE:
        raise emu.EmuError("Entpacker nicht an der erwarteten Stelle, andere Turrican-II-Version?")
    for f in files:
        if f.offset + f.size > len(disk):
            f.status = "liegt nicht auf dieser Disk"
            continue
        f.data = disk[f.offset:f.offset + f.size]
        if not f.flags & 0x100 or f is main:
            f.status = "ungepackt"
            if f.data[:4] == b"PP20":
                f.data = unpack.unpack_powerpacker(f.data)
                f.status = "PowerPacker"
            continue
        if f.data[:4] == code[:4]:
            f.status = "ungepackt (Code)"
            continue
        try:
            f.data = depack(code, f.data)
            f.status = "entpackt"
        except emu.EmuError as e:
            f.status = f"nicht entpackbar: {e}"
    return files
