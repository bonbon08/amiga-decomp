"""Entpacker fuer PowerPacker (PP20) und File Imploder (IMP! und umbenannte Varianten).

Formatwissen: Entpackroutine aus Turrican II sowie die Dokumentation im Quelltext von
ancient (Teemu Suutari, BSD-2-Clause, https://github.com/temisu/ancient).
"""
from __future__ import annotations

import struct


class UnpackError(Exception):
    pass


MAX_SIZE = 16 << 20
PP_MODES = {0x09090909, 0x090A0A0A, 0x090A0B0B, 0x090A0C0C, 0x090A0C0D}
# Kennung -> Startwert der Pruefsumme (None: Variante ohne pruefbare Summe)
IMP_IDS: dict[bytes, int | None] = {
    b"IMP!": 7, b"ATN!": 7, b"EDAM": 7, b"M.H.": 7, b"BDPI": 0x6E8, b"CHFI": 0xFE4,
    b"RDC9": None, b"Dupa": None, b"FLT!": None, b"PARA": None,
}


def _copy(out: bytearray, pos: int, dist: int, count: int) -> int:
    """Rueckwaerts kopieren: out wird vom Ende her gefuellt."""
    if count > pos or pos + dist > len(out):
        raise UnpackError("Beschaedigte Daten (Verweis ausserhalb)")
    for _ in range(count):
        pos -= 1
        out[pos] = out[pos + dist]
    return pos


# -- PowerPacker -----------------------------------------------------------

def is_powerpacker(data: bytes) -> bool:
    return (len(data) >= 16 and data[:4] == b"PP20"
            and int.from_bytes(data[4:8], "big") in PP_MODES)


def unpack_powerpacker(data: bytes) -> bytes:
    if data[:4] == b"PX20":
        raise UnpackError("PowerPacker-Datei ist mit einem Passwort verschluesselt")
    if not is_powerpacker(data):
        raise UnpackError("Keine PowerPacker-Datei")
    data = data[:len(data) & ~3]
    table = data[4:8]
    size, skip = int.from_bytes(data[-4:-1], "big"), data[-1]
    if not size or skip >= 32:
        raise UnpackError("Unplausibler PowerPacker-Abschluss")
    src = len(data) - 4
    buf = left = 0

    def bits(n: int) -> int:
        nonlocal buf, left, src
        v = 0
        for _ in range(n):
            if not left:
                src -= 4
                if src < 8:
                    raise UnpackError("PowerPacker-Daten sind abgeschnitten")
                buf, left = int.from_bytes(data[src:src + 4], "big"), 32
            v = v << 1 | buf & 1
            buf >>= 1
            left -= 1
        return v

    bits(skip)
    out = bytearray(size)
    pos = size
    while True:
        if not bits(1):
            n = 1
            while True:
                t = bits(2)
                n += t
                if t < 3:
                    break
            if n > pos:
                raise UnpackError("Beschaedigte Daten (zu viele Literale)")
            for _ in range(n):
                pos -= 1
                out[pos] = bits(8)
        if not pos:
            break
        mode = bits(2)
        if mode < 3:
            n, dist = mode + 2, bits(table[mode]) + 1
        else:
            dist = bits(table[3] if bits(1) else 7) + 1
            n = 5
            while True:
                t = bits(3)
                n += t
                if t < 7:
                    break
        pos = _copy(out, pos, dist, n)
        if not pos:
            break
    if src != 8:
        raise UnpackError(f"{src - 8} Bytes uebrig, Daten passen nicht zur Laengenangabe")
    return bytes(out)


# -- Imploder --------------------------------------------------------------

def is_imploder(data: bytes) -> bool:
    if len(data) < 0x32 or data[:4] not in IMP_IDS:
        return False
    size, end = struct.unpack_from(">II", data, 4)
    return 0 < size <= MAX_SIZE and end >= 12 and not end & 1 and end + 0x2E <= len(data)


def unpack_imploder(data: bytes) -> bytes:
    if not is_imploder(data):
        raise UnpackError("Keine Imploder-Datei")
    size, end = struct.unpack_from(">II", data, 4)
    start = IMP_IDS[data[:4]]
    if start is not None and len(data) >= end + 0x32:
        total = start + sum(struct.unpack_from(f">{(end + 0x2E) // 2}H", data))
        if total & 0xFFFFFFFF != struct.unpack_from(">I", data, end + 0x2E)[0]:
            raise UnpackError("Imploder-Pruefsumme ist falsch")
    # Die ersten 12 Bytes liegen in umgekehrter Langwort-Reihenfolge hinter den Daten
    stream = data[end + 8:end + 12] + data[end + 4:end + 8] + data[end:end + 4] + data[12:end]
    literals = struct.unpack_from(">I", data, end + 12)[0]
    src = end if data[end + 16] & 0x80 else end - 1
    base = struct.unpack_from(">8H", data, end + 18)
    extra = data[end + 34:end + 46]
    buf = data[end + 17]  # Bitpuffer mit Markierungsbit an unterster Stelle

    def byte() -> int:
        nonlocal src
        src -= 1
        if src < 0:
            raise UnpackError("Imploder-Daten sind abgeschnitten")
        return stream[src]

    def bit() -> int:
        nonlocal buf
        v = buf >> 7
        buf = buf << 1 & 0xFF
        if not buf:  # nur noch die Markierung war uebrig
            b = byte()
            v = b >> 7
            buf = (b << 1 | 1) & 0xFF
        return v

    def bits(n: int) -> int:
        v = 0
        for _ in range(n):
            v = v << 1 | bit()
        return v

    out = bytearray(size)
    pos = size
    while True:
        if literals > pos:
            raise UnpackError("Beschaedigte Daten (zu viele Literale)")
        for _ in range(literals):
            pos -= 1
            out[pos] = byte()
        if not pos:
            break
        code = 0
        while code < 5 and bit():
            code += 1
        sel = min(code, 3)
        count = code + 2
        if code == 4:
            count = 6 + bits(3)
        elif code == 5:
            count = byte()
            if not count:
                raise UnpackError("Beschaedigte Daten (Laenge 0)")
        kind = 1 + bit() if bit() else 0
        literals = (0, 2, (6, 10, 10, 18)[sel])[kind] + bits(((1, 1, 1, 1), (2, 3, 3, 4), (4, 5, 7, 14))[kind][sel])
        kind = 1 + bit() if bit() else 0
        dist = 1 + (base[(kind - 1) * 4 + sel] if kind else 0) + bits(extra[kind * 4 + sel])
        pos = _copy(out, pos, dist, count)
    return bytes(out)


# -- Allgemein -------------------------------------------------------------

def detect(data: bytes) -> str | None:
    if is_powerpacker(data) or data[:4] == b"PX20":
        return "PowerPacker"
    if is_imploder(data):
        return "Imploder"
    return None


def unpack(data: bytes) -> tuple[bytes, list[str]]:
    """Entpackt, solange ein bekanntes Format erkannt wird: (Daten, Namen der Packer)."""
    names: list[str] = []
    while len(names) < 4 and (name := detect(data)):
        data = unpack_powerpacker(data) if name == "PowerPacker" else unpack_imploder(data)
        names.append(name)
    return data, names
