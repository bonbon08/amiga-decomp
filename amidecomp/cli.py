from __future__ import annotations

import argparse
import sys
from pathlib import Path

from .adf import FS_NAMES, Adf, AdfError


def cmd_info(a) -> int:
    adf = Adf.open(a.adf)
    b = adf.boot
    print(f"Groesse:     {len(adf.data)} Bytes ({adf.nblocks} Bloecke)")
    print(f"Kennung:     {b.dostype!r}")
    print(f"Bootblock:   {'bootfaehig' if b.bootable else 'nicht bootfaehig'}"
          f"{', enthaelt Code' if b.has_code else ''}")
    if adf.has_filesystem:
        files = [e for e in adf.walk() if e.kind == "file"]
        print(f"Dateisystem: {FS_NAMES.get(adf.fstype, 'unbekannt')}")
        print(f"Name:        {adf.volume_name}")
        print(f"Dateien:     {len(files)} ({sum(e.size for e in files)} Bytes)")
    else:
        print("Dateisystem: keins (vermutlich Trackloader-Disk)")
    return _warnings(adf)


def cmd_ls(a) -> int:
    adf = Adf.open(a.adf)
    for e in adf.walk():
        size = "<dir>" if e.kind == "dir" else str(e.size)
        arrow = f" -> {e.target}" if e.target else ""
        note = f"  ; {e.comment}" if e.comment else ""
        print(f"{e.flags} {size:>8} {e.mtime:%Y-%m-%d %H:%M} {e.path}{arrow}{note}"
              if e.mtime else f"{e.flags} {size:>8} {'?':>16} {e.path}{arrow}{note}")
    return _warnings(adf)


def cmd_extract(a) -> int:
    adf = Adf.open(a.adf)
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    if adf.boot.has_code:
        (out / "bootblock.bin").write_bytes(adf.data[:1024])
    if adf.has_filesystem:
        done = adf.extract(out / "files")
        print(f"{len(done)} Dateien nach {out / 'files'} extrahiert")
    else:
        (out / "disk.bin").write_bytes(adf.data)
        print(f"Kein Dateisystem: Rohdaten nach {out / 'disk.bin'} geschrieben")
    return _warnings(adf)


def _warnings(adf: Adf) -> int:
    for w in adf.warnings:
        print(f"Warnung: {w}", file=sys.stderr)
    return 0


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(prog="amidecomp", description="Amiga-Disketten-Images zerlegen")
    sub = p.add_subparsers(dest="cmd", required=True)

    s = sub.add_parser("info", help="Ueberblick ueber ein ADF")
    s.add_argument("adf")
    s.set_defaults(func=cmd_info)

    s = sub.add_parser("ls", help="Dateien auflisten")
    s.add_argument("adf")
    s.set_defaults(func=cmd_ls)

    s = sub.add_parser("extract", help="Bootblock und Dateien extrahieren")
    s.add_argument("adf")
    s.add_argument("-o", "--out", default="out")
    s.set_defaults(func=cmd_extract)
    return p


def main(argv: list[str] | None = None) -> int:
    a = build_parser().parse_args(argv)
    try:
        return a.func(a)
    except (AdfError, OSError) as e:
        print(f"Fehler: {e}", file=sys.stderr)
        return 1
    except BrokenPipeError:
        return 0
