from __future__ import annotations

import argparse
import sys
from pathlib import Path

from . import gfx, viewer
from .adf import FS_NAMES, Adf, AdfError, safe_relpath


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


def iter_inputs(path: Path):
    """(relativer Name, Daten) aus einem ADF, einem Ordner oder einer Einzeldatei."""
    if path.is_dir():
        for p in sorted(path.rglob("*")):
            if p.is_file() and not p.is_symlink():
                yield str(p.relative_to(path)), p.read_bytes()
        return
    if path.suffix.lower() in (".adf", ".adz"):
        adf = Adf.open(path)
        if adf.has_filesystem:
            for e in adf.walk():
                if e.kind == "file":
                    try:
                        yield str(safe_relpath(e.path)), adf.read_block_file(e.block)
                    except AdfError as err:
                        print(f"Warnung: {e.path}: {err}", file=sys.stderr)
            _warnings(adf)
        else:
            yield path.stem, adf.data
        return
    yield path.name, path.read_bytes()


def cmd_gfx(a) -> int:
    out = Path(a.out)
    count = 0
    for name, data in iter_inputs(Path(a.input)):
        for suffix, pic in gfx.convert(data):
            target = out / f"{name}{suffix}.png"
            target.parent.mkdir(parents=True, exist_ok=True)
            pic.image.save(target)
            count += 1
            print(f"{target}: {pic.info}")
    print(f"{count} Bilder konvertiert")
    return 0


def cmd_planes(a) -> int:
    data = Path(a.input).read_bytes()
    pal = gfx.grey_palette(1 << a.depth)
    if a.copper is not None:
        lists = {c.offset: c for c in gfx.find_copperlists(data)}
        if a.copper not in lists:
            raise gfx.GfxError(f"Keine Copperliste bei 0x{a.copper:x}. Gefunden: "
                               + (", ".join(f"0x{o:x}" for o in lists) or "keine"))
        pal = lists[a.copper].palette
    px = gfx.decode_planes(data, a.width, a.height, a.depth, offset=a.offset,
                           interleaved=a.interleaved)
    gfx.indexed_image(px, a.width, a.height, pal).save(a.out)
    print(a.out)
    return 0


def cmd_copper(a) -> int:
    for c in gfx.find_copperlists(Path(a.input).read_bytes()):
        depth = f", {c.depth} Planes" if c.depth is not None else ""
        cols = " ".join("%X%X%X" % tuple(v // 17 for v in rgb) for rgb in c.palette)
        print(f"0x{c.offset:06x}: {c.length} Bytes{depth}, Farben: {cols}")
    return 0


def cmd_view(a) -> int:
    src = Path(a.input)
    Path(a.out).write_text(viewer.build(src.read_bytes(), src.name), encoding="utf-8")
    print(f"{a.out} im Browser oeffnen")
    return 0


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

    s = sub.add_parser("gfx", help="Bilder (ILBM, PBM, Icons, PIK) nach PNG wandeln")
    s.add_argument("input", help="ADF, Ordner oder Einzeldatei")
    s.add_argument("-o", "--out", default="out/gfx")
    s.set_defaults(func=cmd_gfx)

    num = lambda v: int(v, 0)
    s = sub.add_parser("planes", help="rohe Bitplanes nach PNG wandeln")
    s.add_argument("input")
    s.add_argument("-W", "--width", type=num, default=320)
    s.add_argument("-H", "--height", type=num, default=256)
    s.add_argument("-d", "--depth", type=num, default=5, choices=range(1, 9))
    s.add_argument("--offset", type=num, default=0)
    s.add_argument("--interleaved", action="store_true", help="Planes zeilenweise verschachtelt")
    s.add_argument("--copper", type=num, help="Palette aus der Copperliste an diesem Offset")
    s.add_argument("-o", "--out", default="planes.png")
    s.set_defaults(func=cmd_planes)

    s = sub.add_parser("copper", help="Copperlisten und ihre Farben suchen")
    s.add_argument("input")
    s.set_defaults(func=cmd_copper)

    s = sub.add_parser("view", help="HTML-Viewer fuer rohe Bitplanes erzeugen")
    s.add_argument("input")
    s.add_argument("-o", "--out", default="view.html")
    s.set_defaults(func=cmd_view)
    return p


def main(argv: list[str] | None = None) -> int:
    a = build_parser().parse_args(argv)
    try:
        return a.func(a)
    except (AdfError, gfx.GfxError, OSError) as e:
        print(f"Fehler: {e}", file=sys.stderr)
        return 1
    except BrokenPipeError:
        return 0
