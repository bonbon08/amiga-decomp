from __future__ import annotations

import argparse
import shlex
import sys
from pathlib import Path

from . import decompile, disasm, emu, flux, gfx, hunk, pack, port, record, sound, turrican2, unpack, viewer
from . import mod, targets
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
    elif turrican2.detect(adf.data):
        (out / "files").mkdir(exist_ok=True)
        print("Turrican-II-Disk erkannt")
        for f in turrican2.extract(adf.data):
            if f.data:
                (out / "files" / f.name).write_bytes(f.data)
            print(f"{f.name}: {f.size} -> {len(f.data)} Bytes, {f.status}")
    else:
        (out / "disk.bin").write_bytes(adf.data)
        print(f"Kein Dateisystem: Rohdaten nach {out / 'disk.bin'} geschrieben")
    return _warnings(adf)


def iter_inputs(path: Path):
    """Wie iter_raw, PowerPacker- und Imploder-Dateien werden dabei entpackt."""
    for name, data in iter_raw(path):
        try:
            data = unpack.unpack(data)[0]
        except unpack.UnpackError as e:
            print(f"Warnung: {name}: {e}", file=sys.stderr)
        yield name, data


def iter_raw(path: Path):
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


def cmd_unpack(a) -> int:
    out = Path(a.out)
    count = failed = 0
    for name, data in iter_raw(Path(a.input)):
        if not unpack.detect(data):
            continue
        try:
            result, packers = unpack.unpack(data)
        except unpack.UnpackError as e:
            print(f"{name}: {e}", file=sys.stderr)
            failed += 1
            continue
        target = out / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(result)
        count += 1
        print(f"{target}: {'+'.join(packers)}, {len(data)} -> {len(result)} Bytes")
    print(f"{count} Dateien entpackt" + (f", {failed} fehlgeschlagen" if failed else ""))
    return int(failed > 0)


def _playable(a) -> bool:
    """Startfaehige Diskette, aus der sich beim Spielen etwas mitschneiden laesst?"""
    path = Path(a.input)
    return not a.no_play and path.is_file() and path.suffix.lower() == ".adf" and Adf.open(path).boot.bootable


def cmd_gfx(a) -> int:
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    count = pictures = 0
    for name, data in iter_inputs(Path(a.input)):
        for suffix, pic in gfx.convert(data):
            target = out / f"{name}{suffix}.png"
            target.parent.mkdir(parents=True, exist_ok=True)
            pic.image.save(target)
            count += 1
            pictures += not pic.info.startswith("Icon")
            print(f"{target}: {pic.info}")
    print(f"{count} Bilder konvertiert")
    if not pictures and _playable(a):
        print("Auf der Diskette liegen keine offenen Bilder, vermutlich sind sie gepackt. Ich lasse das Spiel laufen und schneide mit ...", flush=True)
        n, shots = record.graphics([Path(a.input), *map(Path, a.disk or [])], out)
        print(f"{n} Grafiken in {out / 'grafiken'}, {shots} Bildschirmfotos in {out / 'bildschirm'}")
    return 0


def cmd_sound(a) -> int:
    path, out = Path(a.input), Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    if path.is_file() and path.suffix.lower() == ".adf":
        disk = path.read_bytes()
        if turrican2.detect(disk):
            print("Turrican-II-Disk erkannt")
            print(f"{sound.turrican(disk, out)} Klaenge und Stuecke nach {out} geschrieben")
            return 0
    count = 0
    for name, data in iter_inputs(path):
        for i, f in enumerate(sound.scan(data)):
            base = out / (f"{name}_{f.offset:x}" if i or f.offset else name)
            n = sound.save(f, base)
            count += 1
            title = f' "{f.title}"' if f.title else ""
            print(f"{base}: {f.kind}{title}, {n} Klaenge")
    print(f"{count} Funde")
    if not count and _playable(a):
        print("Auf der Diskette liegen keine offenen Klaenge, vermutlich sind sie gepackt. Ich lasse das Spiel laufen und schneide mit ...", flush=True)
        n = record.sounds([path, *map(Path, a.disk or [])], out)
        print(f"{n} Klaenge in {out / 'klaenge'}, der ganze Ton in {out / 'mitschnitt.wav'}")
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


BOOT_BASE = 0x70000


def iter_programs(a):
    """(Name, Programm, Anfangszustand) fuer alle Programme der Eingabe."""
    path = Path(a.input)
    if a.raw:
        entries = a.entry or [a.base]
        yield path.name, hunk.raw_program(path.read_bytes(), a.base, entries), None
        return
    if path.suffix.lower() in (".adf", ".adz"):
        adf = Adf.open(path)
        if adf.boot.has_code:
            # Das Kickstart springt an Offset 12, a6 = SysBase
            yield ("bootblock", hunk.raw_program(adf.data[:1024], BOOT_BASE, [BOOT_BASE + 12]),
                   {"a6": ("lib", disasm.EXEC)})
        if not adf.has_filesystem:
            return
    for name, data in iter_inputs(path):
        if hunk.is_hunk(data):
            try:
                yield name, hunk.load(data), None
            except hunk.HunkError as e:
                print(f"Warnung: {name}: {e}", file=sys.stderr)
        elif path.is_file() and path.suffix.lower() not in (".adf", ".adz"):
            raise hunk.HunkError("Keine AmigaDOS-Ladedatei, fuer Rohdaten --raw --base --entry angeben")


def cmd_disasm(a) -> int:
    out = Path(a.out)
    count = 0
    for name, prog, state in iter_programs(a):
        an = disasm.analyze(prog, state)
        target = out / f"{name}.asm"
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(disasm.listing(an, name), encoding="utf-8")
        count += 1
        packed = ", vermutlich gepackt" if disasm.looks_packed(prog) else ""
        print(f"{target}: {len(an.functions)} Funktionen, "
              f"{an.named_calls}/{an.os_calls} OS-Aufrufe benannt{packed}")
    print(f"{count} Programme disassembliert")
    return 0


def cmd_decompile(a) -> int:
    ghidra = decompile.find_ghidra(a.ghidra)
    out = Path(a.out)
    items = []
    for name, prog, state in iter_programs(a):
        if a.only and not any(o.lower() in name.lower() for o in a.only):
            continue
        items.append((name, disasm.analyze(prog, state), out / f"{name}.c"))
    if not items:
        print("Keine passenden Programme gefunden")
        return 1
    print(f"{len(items)} Programme an Ghidra uebergeben ...", flush=True)
    failed = False
    for line in decompile.decompile(items, ghidra, a.verbose):
        failed |= line.startswith("AMIDECOMP-FEHLER")
        print(line.removeprefix("AMIDECOMP").lstrip(" -"))
    return int(failed)


def add_program_args(s) -> None:
    num = lambda v: int(v, 0)
    s.add_argument("input", help="ADF, Ordner oder Programmdatei")
    s.add_argument("--raw", action="store_true", help="Datei als reinen 68000-Code behandeln")
    s.add_argument("--base", type=num, default=0x10000, help="Ladeadresse fuer --raw")
    s.add_argument("--entry", type=num, action="append", help="Einstiegsadresse fuer --raw (mehrfach moeglich)")


def add_play_args(s) -> None:
    s.add_argument("--disk", action="append", help="weitere Diskette desselben Spiels (mehrfach moeglich), falls es zum Mitschneiden laufen muss")
    s.add_argument("--no-play", action="store_true", help="nur die Diskette durchsuchen, das Spiel nicht laufen lassen")


def cmd_port(a) -> int:
    exe = port.port([Path(d) for d in a.adf], Path(a.out), [Path(i) for i in a.input or []], a.frames, a.play, measure=not a.translate)
    print(f"Fertig: {exe} {shlex.join(a.adf)}")
    return 0


def cmd_flux(a) -> int:
    for name in a.scp:
        src = Path(name)
        dst = (Path(a.out) if a.out else src.parent) / f"{src.stem}.adf"
        if dst.exists() and not a.force:
            raise flux.FluxError(f"{dst} gibt es schon (--force ueberschreibt)")
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_bytes(flux.convert(src.read_bytes()))
        print(dst)
    return 0


def cmd_aga(a) -> int:
    exe = port.aga([Path(d) for d in a.adf], Path(a.out), learned=Path(a.learned) if a.learned else None, target=a.target)
    print(f"Fertig: {exe} ({exe.stat().st_size / 1e6:.1f} MB)")
    return 0


def cmd_bundle(a) -> int:
    path = lambda p: Path(p) if p else None
    exe = port.bundle([Path(d) for d in a.adf], Path(a.learned), Path(a.out), path(a.profile), path(a.pack), shlex.split(a.options), target=a.target)
    print(f"Fertig: {exe} ({exe.stat().st_size / 1e6:.1f} MB)")
    return 0


def cmd_pack(a) -> int:
    root = Path(a.dir)
    if a.dump:
        print(f"{pack.extract([Path(d) for d in a.dump], root / 'orig')} Grafiken in {root / 'orig'}")
    if a.auto:
        print(f"{pack.upscale(root / 'orig', root / 'hd')} Grafiken automatisch vergroessert nach {root / 'hd'}")
    if (root / "hd").is_dir():
        n, scale = pack.build(root / "orig", root / "hd", root / "pack.bin")
        print(f"{root / 'pack.bin'}: {n} Grafiken, {scale}x")
    return 0


def cmd_mod(a) -> int:
    root = Path(a.dir).resolve()
    if a.disk:
        for line in mod.create(root, [Path(d) for d in a.disk], [Path(d) for d in a.changed or []], a.name, a.info):
            print(line)
    elif a.changed or not (root / "mod.txt").is_file():
        print("Fehler: --disk ORIGINAL fehlt", file=sys.stderr)
        return 1
    if a.zip:
        print(mod.pack(root))
    return 0


def cmd_gui(a) -> int:
    try:
        from . import gui
    except ImportError as e:
        print(f"Fehler: {e}", file=sys.stderr)
        return 1
    return gui.main(a.disks)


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
    add_play_args(s)
    s.set_defaults(func=cmd_gfx)

    s = sub.add_parser("sound", help="Musik und Klaenge (MOD, 8SVX, TFMX, Turrican II) herausholen")
    s.add_argument("input", help="ADF, Ordner oder Einzeldatei")
    s.add_argument("-o", "--out", default="out/sound")
    add_play_args(s)
    s.set_defaults(func=cmd_sound)

    s = sub.add_parser("unpack", help="PowerPacker- und Imploder-Dateien entpacken")
    s.add_argument("input", help="ADF, Ordner oder Einzeldatei")
    s.add_argument("-o", "--out", default="out/unpacked")
    s.set_defaults(func=cmd_unpack)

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

    s = sub.add_parser("disasm", help="68000-Programme disassemblieren")
    add_program_args(s)
    s.add_argument("-o", "--out", default="out/asm")
    s.set_defaults(func=cmd_disasm)

    s = sub.add_parser("decompile", help="Pseudo-C ueber Ghidra erzeugen")
    add_program_args(s)
    s.add_argument("-o", "--out", default="out/c")
    s.add_argument("--only", action="append", help="nur Programme, deren Name diesen Text enthaelt")
    s.add_argument("--ghidra", help="Ghidra-Ordner (sonst GHIDRA_INSTALL_DIR oder .tools/)")
    s.add_argument("-v", "--verbose", action="store_true", help="Ghidra-Ausgabe zeigen")
    s.set_defaults(func=cmd_decompile)

    s = sub.add_parser("port", help="Spiel nach C uebersetzen und als Linux-Programm bauen")
    s.add_argument("adf", nargs="+", help="Diskette, bei mehreren alle in Reihenfolge")
    s.add_argument("-o", "--out", default="out/port")
    s.add_argument("--input", action="append", help="Eingabeskript fuer einen Messlauf (mehrfach moeglich)")
    s.add_argument("--frames", type=int, default=3000, help="Laenge der Messlaeufe in Bildern (50 je Sekunde)")
    how = s.add_mutually_exclusive_group()
    how.add_argument("--play", action="store_true", help="Messlauf im Fenster selbst spielen")
    how.add_argument("--translate", action="store_true", help="nicht spielen, nur uebersetzen, was schon gelernt ist")
    s.set_defaults(func=cmd_port)

    s = sub.add_parser("flux", help="Rohabtastungen (.scp) in erweitertes ADF umwandeln, mitsamt Kopierschutzspuren")
    s.add_argument("scp", nargs="+")
    s.add_argument("-o", "--out", help="Zielordner (sonst neben der Quelle)")
    s.add_argument("--force", action="store_true", help="vorhandene Dateien ueberschreiben")
    s.set_defaults(func=cmd_flux)

    s = sub.add_parser("aga", help="Spiel fuer AGA-Amigas (68020, bis vier Disketten) als eine Programmdatei bauen")
    s.add_argument("adf", nargs="+", help="Disketten in der Reihenfolge DF0 bis DF3")
    s.add_argument("-o", "--out", required=True, help="Name der fertigen Programmdatei")
    s.add_argument("--learned", help="Ordner mit learn/ aus Messlaeufen (--learn DATEI.txt); ohne laeuft alles im Interpreter")
    s.add_argument("--target", choices=sorted(targets.TARGETS), help="fuer ein anderes Geraet: pi (Raspberry Pi, 32 Bit), rg350 (RG350M, OpenDingux), switch (Homebrew)")
    s.set_defaults(func=cmd_aga)

    s = sub.add_parser("bundle", help="Uebersetztes Spiel als eine einzige Programmdatei bauen (Diskette, Profil, SDL inklusive)")
    s.add_argument("adf", nargs="+", help="Diskette, bei mehreren alle in Reihenfolge")
    s.add_argument("--learned", default="out/port", help="Ausgabeordner von 'port' mit den Messlaeufen")
    s.add_argument("-o", "--out", required=True, help="Name der fertigen Programmdatei")
    s.add_argument("--profile", help="Profildatei fuer Breitbild und Hinweise")
    s.add_argument("--pack", help="Grafikpaket (pack.bin)")
    s.add_argument("--options", default="", help="Startoptionen, z. B. --options='--wide --hd 4 --smooth'")
    s.add_argument("--target", choices=sorted(targets.TARGETS), help="fuer ein anderes Geraet: pi (Raspberry Pi, 32 Bit), rg350 (RG350M, OpenDingux), switch (Homebrew)")
    s.set_defaults(func=cmd_bundle)

    s = sub.add_parser("pack", help="Grafikpaket fuer uebersetzte Spiele anlegen und bauen")
    s.add_argument("dir", help="Paketordner mit orig/ (vom Spiel) und hd/ (eigene Bilder, gleiche Namen)")
    s.add_argument("--dump", action="append", help="Mitschrift aus --dump-gfx (mehrfach moeglich)")
    s.add_argument("--auto", action="store_true", help="hd/ automatisch als 4x-Fassung erzeugen")
    s.set_defaults(func=cmd_pack)

    s = sub.add_parser("mod", help="Mod fuer ein fertiges Spiel anlegen und als ZIP packen")
    s.add_argument("dir", help="Ordner des Mods")
    s.add_argument("--disk", action="append", help="Originaldiskette, bei mehreren in der Reihenfolge des Spiels")
    s.add_argument("--changed", action="append", help="geaenderte Fassung dazu (gleiche Reihenfolge)")
    s.add_argument("--name", help="Anzeigename")
    s.add_argument("--info", help="Beschreibung in einem Satz")
    s.add_argument("--zip", action="store_true", help="ZIP zum Weitergeben schreiben")
    s.set_defaults(func=cmd_mod)

    s = sub.add_parser("gui", help="grafische Oberflaeche starten (braucht PySide6)")
    s.add_argument("disks", nargs="*", help="Disketten, die gleich geoeffnet werden")
    s.set_defaults(func=cmd_gui)
    return p


def main(argv: list[str] | None = None) -> int:
    a = build_parser().parse_args(argv)
    try:
        return a.func(a)
    except (AdfError, gfx.GfxError, hunk.HunkError, decompile.GhidraError, emu.EmuError, port.PortError, targets.TargetError, pack.PackError, sound.SoundError, flux.FluxError, OSError) as e:
        print(f"Fehler: {e}", file=sys.stderr)
        return 1
    except BrokenPipeError:
        return 0
