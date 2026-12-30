"""ADF-Images lesen: Bootblock und AmigaDOS-Dateisysteme (OFS/FFS)."""
from __future__ import annotations

import gzip
import re
import struct
from dataclasses import dataclass, field
from datetime import datetime, timedelta
from pathlib import Path, PurePosixPath
from typing import Iterator

BSIZE = 512
DD_SIZE = 901_120
HD_SIZE = 1_802_240

T_HEADER, T_DATA, T_LIST = 2, 8, 16
ST_ROOT, ST_DIR, ST_SOFTLINK, ST_LINKDIR, ST_FILE, ST_LINKFILE = 1, 2, 3, 4, -3, -4

FS_NAMES = {
    0: "OFS", 1: "FFS", 2: "OFS-INTL", 3: "FFS-INTL",
    4: "OFS-DCFS", 5: "FFS-DCFS", 6: "OFS-LNFS", 7: "FFS-LNFS",
}


class AdfError(Exception):
    pass


def u32(b: bytes, off: int) -> int:
    return struct.unpack_from(">I", b, off)[0]


def s32(b: bytes, off: int) -> int:
    return struct.unpack_from(">i", b, off)[0]


def block_checksum_ok(block: bytes) -> bool:
    return sum(struct.unpack(f">{len(block) // 4}I", block)) & 0xFFFFFFFF == 0


def bootblock_checksum_ok(boot: bytes) -> bool:
    total = 0
    for v in struct.unpack(">256I", boot):
        total += v
        if total > 0xFFFFFFFF:
            total = (total + 1) & 0xFFFFFFFF
    return total == 0xFFFFFFFF


@dataclass
class Entry:
    path: str
    kind: str  # "file", "dir", "softlink", "hardlink"
    block: int
    size: int = 0
    protect: int = 0
    comment: str = ""
    mtime: datetime | None = None
    target: str = ""

    @property
    def flags(self) -> str:
        # hsparwed: rwed sind invertiert gespeichert
        return "".join(
            c if bool(self.protect >> bit & 1) != (bit < 4) else "-"
            for bit, c in zip(range(7, -1, -1), "hsparwed")
        )


@dataclass
class BootInfo:
    dostype: bytes
    checksum_ok: bool
    has_code: bool
    code: bytes = field(repr=False)

    @property
    def bootable(self) -> bool:
        return self.checksum_ok and self.dostype[:3] == b"DOS"


class Adf:
    def __init__(self, data: bytes):
        if data[:2] == b"\x1f\x8b":
            data = gzip.decompress(data)
        if data[:8] == b"UAE-1ADF" or data[:8] == b"UAE--ADF":
            raise AdfError("Extended ADF (MFM-Rohdaten) wird nicht unterstuetzt")
        if len(data) < 1024 or len(data) % BSIZE:
            raise AdfError(f"Ungueltige Groesse fuer ein ADF: {len(data)} Bytes")
        self.data = data
        self.nblocks = len(data) // BSIZE
        self.warnings: list[str] = []
        self.fstype = data[3] if data[:3] == b"DOS" else None

    @classmethod
    def open(cls, path: str | Path) -> "Adf":
        return cls(Path(path).read_bytes())

    def _warn(self, msg: str) -> None:
        if msg not in self.warnings:
            self.warnings.append(msg)

    def block(self, n: int) -> bytes:
        if not 0 <= n < self.nblocks:
            raise AdfError(f"Block {n} liegt ausserhalb des Images")
        return self.data[n * BSIZE:(n + 1) * BSIZE]

    # -- Bootblock ---------------------------------------------------------
    @property
    def boot(self) -> BootInfo:
        raw = self.data[:1024]
        return BootInfo(raw[:4], bootblock_checksum_ok(raw), any(raw[12:]), raw[12:])

    # -- Dateisystem -------------------------------------------------------
    @property
    def root_block(self) -> int:
        return self.nblocks // 2

    @property
    def has_filesystem(self) -> bool:
        """Entscheidet nach dem Root-Block, nicht nach der Bootkennung:
        Trackloader-Disks tragen oft trotzdem 'DOS' im Bootblock."""
        b = self.block(self.root_block)
        return (u32(b, 0) == T_HEADER and s32(b, 508) == ST_ROOT
                and u32(b, 12) == 72 and block_checksum_ok(b))

    @property
    def is_ffs(self) -> bool:
        return bool((self.fstype or 0) & 1)

    @property
    def volume_name(self) -> str:
        return self._name(self.block(self.root_block))

    def _name(self, b: bytes) -> str:
        if self.fstype in (6, 7) and s32(b, 508) != ST_ROOT:
            raise AdfError("Long-Filename-Dateisystem (DOS\\6, DOS\\7) wird nicht unterstuetzt")
        return b[433:433 + min(b[432], 30)].decode("latin-1")

    def _children(self, dirblock: bytes) -> Iterator[int]:
        seen: set[int] = set()
        for i in range(72):
            n = u32(dirblock, 24 + 4 * i)
            while n:
                if n in seen:
                    self._warn(f"Schleife in Hash-Kette bei Block {n}")
                    break
                seen.add(n)
                try:
                    b = self.block(n)
                except AdfError as e:
                    self._warn(str(e))
                    break
                if u32(b, 0) != T_HEADER:
                    self._warn(f"Block {n} ist kein Header-Block")
                    break
                yield n
                n = u32(b, 496)

    def walk(self) -> Iterator[Entry]:
        if not self.has_filesystem:
            raise AdfError("Kein AmigaDOS-Dateisystem (vermutlich Trackloader-Disk)")
        yield from self._walk(self.root_block, "", {self.root_block})

    def _walk(self, dirno: int, prefix: str, active: set[int]) -> Iterator[Entry]:
        kids = sorted(self._children(self.block(dirno)),
                      key=lambda n: self._name(self.block(n)).lower())
        for n in kids:
            e = self._entry(n, prefix)
            if e is None:
                continue
            yield e
            if e.kind == "dir":
                if n in active:
                    self._warn(f"Verzeichnisschleife bei Block {n}")
                    continue
                yield from self._walk(n, e.path + "/", active | {n})

    def _entry(self, n: int, prefix: str) -> Entry | None:
        b = self.block(n)
        if not block_checksum_ok(b):
            self._warn(f"Falsche Pruefsumme in Block {n}")
        e = Entry(prefix + self._name(b), "", n, protect=u32(b, 320),
                  comment=b[329:329 + min(b[328], 79)].decode("latin-1"))
        try:
            e.mtime = datetime(1978, 1, 1) + timedelta(
                days=u32(b, 420), minutes=u32(b, 424), seconds=u32(b, 428) / 50)
        except OverflowError:
            pass
        st = s32(b, 508)
        if st == ST_FILE:
            e.kind, e.size = "file", u32(b, 324)
        elif st == ST_DIR:
            e.kind = "dir"
        elif st == ST_SOFTLINK:
            e.kind = "softlink"
            e.target = b[24:312].split(b"\0")[0].decode("latin-1")
        elif st in (ST_LINKFILE, ST_LINKDIR):
            e.kind = "hardlink"
            real = u32(b, 444)
            try:
                e.target = self._full_path(real)
                if st == ST_LINKFILE:
                    e.size = u32(self.block(real), 324)
            except AdfError as err:
                self._warn(f"Hardlink {e.path}: {err}")
        else:
            self._warn(f"Unbekannter Eintragstyp {st} in Block {n}")
            return None
        return e

    def _full_path(self, n: int) -> str:
        parts: list[str] = []
        while n != self.root_block:
            b = self.block(n)
            parts.append(self._name(b))
            n = u32(b, 500)
            if len(parts) > 100:
                raise AdfError("Elternkette ist zu lang")
        return "/".join(reversed(parts))

    def read_block_file(self, header: int) -> bytes:
        """Datei ueber ihren Header-Block lesen (Hardlinks werden verfolgt)."""
        b = self.block(header)
        if s32(b, 508) == ST_LINKFILE:
            header = u32(b, 444)
            b = self.block(header)
        if u32(b, 0) != T_HEADER or s32(b, 508) != ST_FILE:
            raise AdfError(f"Block {header} ist keine Datei")
        size = u32(b, 324)
        if size > len(self.data):
            raise AdfError(f"Unplausible Dateigroesse {size}")
        out = bytearray()
        seen, bad = {header}, []
        name = b[433:433 + min(b[432], 30)].decode("latin-1").strip()
        while True:
            for i in range(min(u32(b, 8), 72)):
                n = u32(b, 308 - 4 * i)
                d = self.block(n)
                if self.is_ffs:
                    out += d
                else:
                    if u32(d, 0) != T_DATA or not block_checksum_ok(d):
                        bad.append(n)
                    out += d[24:24 + min(u32(d, 12), 488)]
            ext = u32(b, 504)
            if not ext:
                break
            if ext in seen:
                raise AdfError(f"Schleife in Erweiterungsbloecken bei {ext}")
            seen.add(ext)
            b = self.block(ext)
            if u32(b, 0) != T_LIST:
                raise AdfError(f"Block {ext} ist kein Erweiterungsblock")
        if bad:
            self._warn(f"Datei {name or '(ohne Namen)'!r}: {len(bad)} Datenbloecke auf der Diskette sind beschaedigt ({', '.join(map(str, bad[:3]))}"
                       f"{' ...' if len(bad) > 3 else ''}), der Rest wird trotzdem gelesen")
        if len(out) < size:
            self._warn(f"Datei in Block {header}: {len(out)} statt {size} Bytes lesbar")
        return bytes(out[:size])

    def read(self, path: str) -> bytes:
        want = path.strip("/").lower()
        for e in self.walk():
            if e.path.lower() == want:
                return self.read_block_file(e.block)
        raise AdfError(f"Datei nicht gefunden: {path}")

    def extract(self, dest: str | Path) -> list[tuple[Entry, Path]]:
        dest = Path(dest)
        dest.mkdir(parents=True, exist_ok=True)
        done: list[tuple[Entry, Path]] = []
        used: set[str] = set()
        for e in self.walk():
            target = dest / safe_relpath(e.path)
            if e.kind == "dir":
                target.mkdir(parents=True, exist_ok=True)
            elif e.kind == "file" or (e.kind == "hardlink" and e.size):
                while str(target) in used:
                    target = target.with_name(target.name + "_")
                used.add(str(target))
                try:
                    data = self.read_block_file(e.block)
                except AdfError as err:
                    self._warn(f"{e.path}: {err}")
                    continue
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(data)
                done.append((e, target))
        return done


def safe_relpath(path: str) -> PurePosixPath:
    """Amiga-Pfad in einen Host-Pfad wandeln, der das Ziel nicht verlassen kann."""
    parts = []
    for p in path.split("/"):
        p = re.sub(r'[\x00-\x1f\\:*?"<>|]', "_", p)
        parts.append("_" * len(p) if p.strip(".") == "" and p else p or "_")
    return PurePosixPath(*parts)
