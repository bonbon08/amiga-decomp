"""AmigaDOS-Ladedateien (Hunk-Format) lesen und relozieren."""
from __future__ import annotations

import struct
from dataclasses import dataclass, field

HEADER = 0x3F3
CODE, DATA, BSS = 0x3E9, 0x3EA, 0x3EB
RELOC32, SYMBOL, DEBUG, END, NAME = 0x3EC, 0x3F0, 0x3F1, 0x3F2, 0x3E8
OVERLAY, BREAK, DREL32, RELOC32SHORT = 0x3F5, 0x3F6, 0x3F7, 0x3FC
KINDS = {CODE: "CODE", DATA: "DATA", BSS: "BSS"}


class HunkError(Exception):
    pass


@dataclass
class Segment:
    kind: str
    base: int
    data: bytearray       # auf die volle Groesse aufgefuellt
    initialized: int      # Bytes, die wirklich in der Datei stehen
    memory: str = ""      # "", "CHIP" oder "FAST"

    @property
    def end(self) -> int:
        return self.base + len(self.data)


@dataclass
class Program:
    segments: list[Segment]
    symbols: dict[int, str] = field(default_factory=dict)
    relocs: set[int] = field(default_factory=set)  # Adressen relozierter Langworte
    entries: list[int] = field(default_factory=list)
    warnings: list[str] = field(default_factory=list)
    kind: str = "hunk"

    def segment(self, addr: int) -> Segment | None:
        for s in self.segments:
            if s.base <= addr < s.end:
                return s
        return None

    def read(self, addr: int, n: int) -> bytes:
        s = self.segment(addr)
        return bytes(s.data[addr - s.base:addr - s.base + n]) if s else b""

    def u16(self, addr: int) -> int | None:
        b = self.read(addr, 2)
        return int.from_bytes(b, "big") if len(b) == 2 else None

    def u32(self, addr: int) -> int | None:
        b = self.read(addr, 4)
        return int.from_bytes(b, "big") if len(b) == 4 else None


class _Reader:
    def __init__(self, data: bytes):
        self.d, self.p = data, 0

    def long(self) -> int:
        if self.p + 4 > len(self.d):
            raise HunkError("Datei ist abgeschnitten")
        self.p += 4
        return struct.unpack_from(">I", self.d, self.p - 4)[0]

    def word(self) -> int:
        if self.p + 2 > len(self.d):
            raise HunkError("Datei ist abgeschnitten")
        self.p += 2
        return struct.unpack_from(">H", self.d, self.p - 2)[0]

    def take(self, n: int) -> bytes:
        if n > len(self.d) - self.p:
            raise HunkError("Datei ist abgeschnitten")
        self.p += n
        return self.d[self.p - n:self.p]

    @property
    def eof(self) -> bool:
        return self.p + 4 > len(self.d)


def is_hunk(data: bytes) -> bool:
    return data[:4] == b"\0\0\x03\xf3"


def load(data: bytes, base: int = 0x10000) -> Program:
    r = _Reader(data)
    if r.long() != HEADER:
        raise HunkError("Keine AmigaDOS-Ladedatei")
    while n := r.long():  # Namen residenter Libraries (historisch)
        r.take(n * 4)
    r.long()  # Tabellengroesse, bei Overlays groesser als die Root
    first, last = r.long(), r.long()
    if last < first or last - first > 4096:
        raise HunkError("Unplausible Hunk-Anzahl")
    sizes, mems = [], []
    for _ in range(last - first + 1):
        v = r.long()
        if v >> 30 == 3:
            r.long()
        sizes.append((v & 0x3FFFFFFF) * 4)
        mems.append(("", "CHIP", "FAST", "")[v >> 30])
    if sum(sizes) > 64 << 20:
        raise HunkError("Unplausible Programmgroesse")

    segs: list[Segment] = []
    addr = base
    for s, m in zip(sizes, mems):
        segs.append(Segment("BSS", addr, bytearray(s), 0, m))
        addr += (s + 7) // 8 * 8 + 8
    prog = Program(segs)
    fixups: list[tuple[int, int, int]] = []
    cur, have = 0, False
    while cur < len(segs) and not r.eof:
        t = r.long() & 0x3FFFFFFF
        if t in KINDS:
            if have:  # manche Linker lassen HUNK_END weg
                cur += 1
                if cur >= len(segs):
                    break
            have = True
            n = (r.long() & 0x3FFFFFFF) * 4
            seg = segs[cur]
            seg.kind = KINDS[t]
            if t != BSS:
                body = r.take(n)
                if n > len(seg.data):
                    prog.warnings.append(f"Hunk {cur} ist groesser als im Kopf angegeben")
                    body = body[:len(seg.data)]
                seg.data[:len(body)] = body
                seg.initialized = len(body)
        elif t == RELOC32:
            while n := r.long():
                target = r.long()
                fixups += [(cur, target - first, o) for o in struct.unpack(f">{n}I", r.take(n * 4))]
        elif t in (RELOC32SHORT, DREL32):
            start = r.p
            while n := r.word():
                target = r.word()
                fixups += [(cur, target - first, o) for o in struct.unpack(f">{n}H", r.take(n * 2))]
            if (r.p - start) & 2:
                r.word()
        elif t == SYMBOL:
            while n := r.long():
                name = r.take((n & 0xFFFFFF) * 4).split(b"\0")[0].decode("latin-1")
                prog.symbols.setdefault(segs[cur].base + r.long(), name)
        elif t in (DEBUG, NAME):
            r.take(r.long() * 4)
        elif t == END:
            cur += 1
            have = False
        elif t == OVERLAY:
            prog.warnings.append("Overlays werden nicht analysiert, nur der Hauptteil")
            break
        elif t == BREAK:
            break
        else:
            raise HunkError(f"Unbekannter Hunk-Typ 0x{t:x}")
    if cur + have == 0:
        raise HunkError("Datei ist abgeschnitten")
    if cur + have < len(segs):
        prog.warnings.append(f"Nur {cur + have} von {len(segs)} Hunks vorhanden")
    if not r.eof and r.p < len(data) and cur >= len(segs):
        rest = data[r.p:]
        if rest[:4] == b"\0\0\x03\xf5":
            prog.warnings.append("Overlays werden nicht analysiert, nur der Hauptteil")
        elif any(rest):
            prog.warnings.append(f"{len(rest)} Bytes hinter dem Programm werden ignoriert")

    for h, target, off in fixups:
        seg = segs[h]
        if not 0 <= target < len(segs) or off + 4 > len(seg.data):
            prog.warnings.append(f"Ungueltige Relokation in Hunk {h} bei 0x{off:x}")
            continue
        v = struct.unpack_from(">I", seg.data, off)[0]
        struct.pack_into(">I", seg.data, off, (v + segs[target].base) & 0xFFFFFFFF)
        prog.relocs.add(seg.base + off)
    if segs and segs[0].kind == "CODE":
        prog.entries.append(segs[0].base)
    return prog


def raw_program(data: bytes, base: int, entries: list[int]) -> Program:
    return Program([Segment("CODE", base, bytearray(data), len(data))],
                   entries=entries, kind="raw")
