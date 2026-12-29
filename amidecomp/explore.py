"""Findet Code, der im Messlauf nie an der Reihe war.

Die Laufzeit legt beim Lernen neben das Protokoll auch Abbilder der Speicherseiten rund um den ausgefuehrten Code
(`*.ram`). Von den bekannten Befehlen aus folgt dieses Modul allen Verzweigungen, Aufrufen, Sprungtabellen und Zeigern.
Ergebnis sind Zeilen wie im Protokoll. Ein Irrtum schadet nicht: uebersetzte Stuecke gelten nur bei gleichen Bytes und
laufen nur, wenn das Programm wirklich dorthin springt.
"""
from __future__ import annotations

import multiprocessing
import os
import re
import struct
from concurrent.futures import ProcessPoolExecutor
from functools import lru_cache
from pathlib import Path

from .m68k2c import Illegal
from .recomp import Layer, _emit

SIZE = 0x100000        # Speicher; mit AGA 10 MB
SIZE_AGA = 0xA00000
NEAR = 0x1000
_CONST = re.compile(r"0x[0-9a-f]+")
NO_RETURN = {0x4E75, 0x4E73, 0x4E77}


@lru_cache(maxsize=None)
def decode(addr: int, b: bytes, aga: bool = False) -> tuple[int, bool, tuple[int, ...], tuple[int, ...]] | None:
    """Laenge, laeuft danach weiter?, sichere Ziele, moegliche Zeiger"""
    op = b[0] << 8 | b[1]
    if op == 0 or op >> 12 in (10, 15):
        return None
    try:
        x = _emit(Layer(dict(enumerate(b, addr)), aga=aga), addr)
    except (Illegal, KeyError):
        return None
    sure, maybe = [], []
    if x.target is not None:
        sure.append(x.target)
    for s in x.out:
        for word in ("GO(0x", "CALL(0x"):
            i = s.find(word)
            if i >= 0:
                sure.append(int(_CONST.match(s, i + len(word) - 2).group(), 16))
        if not sure:
            maybe += [int(c, 16) for c in _CONST.findall(s)]
    jump = op & 0xFFC0 == 0x4EC0 or op >> 8 == 0x60 or op == 0x4E74
    return x.pos - addr, not (op in NO_RETURN or jump), tuple(sure), tuple(maybe)


def snapshots(path: Path, SIZE: int = SIZE):
    """Liefert nacheinander den Speicher (None, wo nichts bekannt ist, steht in `have`)."""
    data, at = path.read_bytes(), 0
    ram, have = bytearray(SIZE + 16), bytearray(SIZE >> 8)
    while at + 4 <= len(data):
        page = struct.unpack_from("<I", data, at)[0]
        at += 4
        if page == 0xFFFFFFFF:
            yield ram, have
            continue
        if page >= SIZE >> 8:
            return
        ram[page << 8:(page << 8) + 256] = data[at:at + 256]
        have[page] = 1
        at += 256


class Explorer:
    def __init__(self, seen: dict[int, set[bytes]], aga: bool = False):
        self.seen, self.aga, self.size = seen, aga, SIZE_AGA if aga else SIZE
        self.found: dict[int, set[bytes]] = {}
        self.done: set[bytes] = set()

    def lines(self) -> str:
        return "".join(f"{a:x} {b.hex()}\n" for a in sorted(self.found) for b in sorted(self.found[a]))

    def snapshot(self, ram: bytearray, have: bytearray) -> None:
        SIZE, high = self.size, self.size >> 16

        def decode(a: int, b: bytes):
            return globals()["decode"](a, b, self.aga)

        owner = bytearray(SIZE + 16)                # 1 Anfang, 2 Inneres eines Befehls
        todo: list[int] = []
        starts = []
        for a, forms in self.seen.items():
            b = bytes(ram[a:a + 10])
            if a < SIZE and have[a >> 8] and any(f[:2] == b[:2] for f in forms) and (d := decode(a, b)):
                if not any(owner[a:a + d[0]]):
                    owner[a] = 1
                    owner[a + 1:a + d[0]] = b"\2" * (d[0] - 1)
                    starts.append((a, d))
        if not starts:
            return

        def known(a: int) -> bool:
            return 0x400 <= a < SIZE - 10 and not a & 1 and have[a >> 8] and have[a + 9 >> 8]

        def take(a: int, d) -> bool:
            if any(owner[a:a + d[0]]):
                return False
            owner[a] = 1
            owner[a + 1:a + d[0]] = b"\2" * (d[0] - 1)
            b = bytes(ram[a:a + 10])
            if b not in self.seen.get(a, ()):
                self.found.setdefault(a, set()).add(b)
            return True

        def plausible(a: int) -> bool:
            """Zeiger auf Code? Der Weg muss ohne Unsinn bis zu einem Ende fuehren."""
            for n in range(200):
                if not known(a) or owner[a] == 2:
                    return False
                if owner[a] == 1:
                    return n > 0
                d = decode(a, bytes(ram[a:a + 10]))
                if not d or any(owner[a:a + d[0]]) or any(t & 1 for t in d[2]):
                    return False
                a += d[0]
                if not d[1]:
                    return n > 0
            return False

        def tables(a: int, d) -> None:
            op, ext = ram[a] << 8 | ram[a + 1], ram[a + 3]
            if op not in (0x4EFB, 0x4EBB) or ram[a + 2] & 1:
                return
            base = a + 2 + ((ext ^ 0x80) - 0x80)
            t = base
            while known(t) and ram[t] == 0x60 and ram[t + 1] == 0 and not owner[t] == 2:      # Tabelle aus bra.w
                todo.append(t)
                t += 4
            if t != base:
                return
            for back in (4, 6, 8):                                                            # move.w Tabelle(pc,dn),dn
                p = a - back
                if known(p) and owner[p] == 1 and ram[p] & 0xF1 == 0x30 and ram[p + 1] & 0x3F == 0x3B:
                    t = p + 2 + ((ram[p + 3] ^ 0x80) - 0x80)
                    low = SIZE
                    while known(t) and t < low and not owner[t]:
                        to = base + ((ram[t] << 8 | ram[t + 1]) ^ 0x8000) - 0x8000
                        if not known(to) or owner[to] == 2 or not decode(to, bytes(ram[to:to + 10])):
                            break
                        todo.append(to)
                        if to > t:
                            low = min(low, to)
                        t += 2
                    return

        maybe: list[int] = []

        def follow(a: int, d) -> None:
            if d[1]:
                todo.append(a + d[0])
            todo.extend(d[2])
            maybe.extend(d[3])
            tables(a, d)

        for a, d in starts:
            follow(a, d)

        def drain() -> None:
            while todo:
                a = todo.pop()
                while known(a) and not owner[a]:
                    d = decode(a, bytes(ram[a:a + 10]))
                    if not d or not take(a, d):
                        break
                    todo.extend(d[2])
                    maybe.extend(d[3])
                    tables(a, d)
                    if not d[1]:
                        break
                    a += d[0]

        drain()
        pages = {a >> 8 for a, _ in starts}
        code = bytearray(SIZE >> 8)
        for p in pages:
            for q in range(max(0, p - 16), min(SIZE >> 8, p + 17)):
                code[q] = 1
        for p in range(SIZE >> 8):                  # Zeiger in Daten rund um den Code
            if code[p] and have[p]:
                for a in range(p << 8, (p << 8) + 256, 2):
                    if not owner[a] and not ram[a] and ram[a + 1] < high:
                        v = int.from_bytes(ram[a:a + 4], "big")
                        if not v & 1 and v >= 0x400 and code[v >> 8]:
                            maybe.append(v)
        tried: set[int] = set()
        while maybe:
            batch, maybe[:] = list(maybe), []
            for v in batch:
                if v in tried:
                    continue
                tried.add(v)
                if v < SIZE and code[v >> 8] and not owner[v] and plausible(v):
                    todo.append(v)
                    drain()


def _needed(path: Path, e: Explorer):
    """Alle Abbilder; bei AGA (Hunderte je Lauf, 10 MB) nur die, nach denen Code ausgetauscht wird, und das letzte."""
    if not e.aga:
        yield from snapshots(path, e.size)
        return
    code: dict[int, list[int]] = {}
    for a in e.seen:
        code.setdefault(a >> 8, []).append(a)
    kept = None
    for ram, have in snapshots(path, e.size):
        if kept:
            old, known = kept
            gone = 0
            for p, addrs in code.items():
                at = p << 8
                if p < len(known) and known[p] and old[at:at + 256] != ram[at:at + 256]:
                    gone += sum(old[a:a + 2] != ram[a:a + 2] and any(old.startswith(f[:2], a) for f in e.seen[a]) for a in addrs)
            if gone >= 8:                       # einzelne Aenderungen sind Variablen oder schon im Protokoll
                yield kept
        kept = bytearray(ram), bytearray(have)
    if kept:
        yield kept


def _explore_file(job) -> dict[int, set[bytes]]:
    seen, path, aga = job
    e = Explorer(seen, aga)
    for ram, have in _needed(path, e):
        e.snapshot(ram, have)
    return e.found


def explore(traces: str, images: list[Path], aga: bool = False) -> str:
    seen: dict[int, set[bytes]] = {}
    for line in traces.splitlines():
        a, _, b = line.partition(" ")
        if b and a not in "!*":
            seen.setdefault(int(a, 16), set()).add(bytes.fromhex(b))
    total = Explorer(seen, aga)
    jobs = [(seen, p, aga) for p in sorted(images, key=lambda p: -p.stat().st_size)]
    if len(jobs) < 2:
        results = map(_explore_file, jobs)
    else:
        with ProcessPoolExecutor(min(len(jobs), os.cpu_count() or 1), multiprocessing.get_context("fork")) as pool:
            results = list(pool.map(_explore_file, jobs))
    for found in results:
        for a, forms in found.items():
            total.found.setdefault(a, set()).update(forms)
    return total.lines()
