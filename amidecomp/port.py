"""Baut aus einer Diskette ein Linux-Programm: messen, uebersetzen, neu bauen."""
from __future__ import annotations

import hashlib
import os
import shutil
import subprocess
import tarfile
import tempfile
import urllib.request
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from . import explore, m68k2c, recomp, targets

RUNTIME = Path(__file__).parent / "runtime"
CACHE = Path(os.environ.get("XDG_CACHE_HOME", Path.home() / ".cache")) / "amidecomp"
PROFILES = Path(__file__).parent / "profiles"
DEMOS = Path(__file__).parent / "demos"
SOURCES = ["cpu.c", "cpu020.c", "recomp.c", "amiga.c", "hle.c", "dos.c", "main.c", "window.c", "record.c", "record_game.c", "perf.c", "menu.c", "input.c", "remaster.c", "profile.c", "objects.c", "state.c", "net.c", "script.c", "learn.c", "zip.c", "mods.c", "saves.c", "platform.c", "oldsdl.c"]
# Das traegt jedes Programm bei sich, um spaeter Gelerntes selbst einzubauen (nachbau.py)
TOOLS = ["__init__.py", "m68k2c.py", "recomp.py", "explore.py", "nachbau.py"]
TOOL_HEADERS = ["cpu.h", "cpu_ops.h", "recomp.h"]
SHARED = "ram codepage hw_read hw_write code_written exception set_sr do_rte hw_reset op020 bcc_long cpu cpu_trace cpu_vector hw_touched interp_step"


class PortError(Exception):
    pass


def _tool(*names: str) -> str:
    for n in names:
        if p := shutil.which(n):
            return p
    raise PortError(f"{names[0]} fehlt")


def compile_all(units: dict[str, str], flags: list[str], jobs: int = 3, tools: list[str] | None = None) -> list[Path]:
    """Uebersetzt C-Quellen parallel; unveraenderte Dateien kommen aus dem Cache."""
    cc = tools or [_tool("gcc", "clang")]
    CACHE.mkdir(parents=True, exist_ok=True)
    common = "".join((RUNTIME / h).read_text() for h in sorted(p.name for p in RUNTIME.glob("*.h")))

    def one(item: tuple[str, str]) -> Path:
        name, text = item
        opt = ["-O1"] if len(text) > 200_000 else ["-O2"]
        key = hashlib.sha256("\0".join([*cc, *flags, *opt, common, text]).encode()).hexdigest()[:24]
        obj = CACHE / f"{key}.o"
        if not obj.exists():
            tmp = CACHE / f"{key}.{os.getpid()}.o"
            r = subprocess.run([*cc, *opt, "-w", *flags, f"-I{RUNTIME}", "-xc", "-", "-c", "-o", str(tmp)],
                               input=text, text=True, capture_output=True)
            if r.returncode:
                raise PortError(f"{name}: {r.stderr[:3000]}")
            tmp.replace(obj)
        return obj

    with ThreadPoolExecutor(jobs) as pool:
        return list(pool.map(one, units.items()))


def _embed_source(files: dict[str, Path], args: list[str]) -> str:
    """C-Datei mit eingebauten Dateien (.incbin) und Startoptionen; ohne Angaben leer."""
    out, rows = _incbin(files)
    out.append(f"const Embedded embedded[] = {{{''.join(rows)}{{0, 0, 0}}}};")
    out.append(f"const char *const embedded_args[] = {{{''.join(_text(a) + ', ' for a in args)}0}};")
    return "\n".join(out) + "\n"


def _tool_source() -> str:
    root = Path(__file__).parent
    out, rows = _incbin({**{f"amidecomp/{n}": root / n for n in TOOLS}, **{n: RUNTIME / n for n in TOOL_HEADERS}})
    return "\n".join([*out, f"const Embedded tools[] = {{{''.join(rows)}{{0, 0, 0}}}};", ""])


def _text(s: str) -> str:
    return '"' + "".join(chr(b) if 32 <= b < 127 and b not in b'"\\\\?' else f"\\{b:03o}" for b in s.encode()) + '"'


def _incbin(files: dict[str, Path]) -> tuple[list[str], list[str]]:
    out, rows = ['#include "amiga.h"'], []
    for i, (name, path) in enumerate(files.items()):
        real = str(path.resolve())
        if any(c in real for c in '"\\\n'):
            raise PortError(f"Pfad mit Sonderzeichen: {real}")
        out.append(f"/* {hashlib.sha256(path.read_bytes()).hexdigest()} */")   # Inhalt gehoert zum Cache-Schluessel
        asm = f'.section .rodata\n.balign 16\nres{i}:\n.incbin "{real}"\nres{i}_end:\n.byte 0\n.previous\n'
        out.append(f"__asm__({_text(asm)}); extern const u8 res{i}[], res{i}_end[];")
        rows.append(f"{{{_text(name)}, res{i}, res{i}_end}}, ")
    return out, rows


SDL_VERSION = "2.32.10"
SDL_SHA256 = "5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165"


def static_sdl(log=print) -> Path:
    """Baut SDL2 einmalig als statische Bibliothek in den Cache und liefert dessen sdl2-config."""
    root = CACHE / f"sdl2-{SDL_VERSION}"
    config = root / "bin" / "sdl2-config"
    if config.exists():
        return config
    cmake = _tool("cmake")
    work = CACHE / f"sdl2-bau.{os.getpid()}"
    work.mkdir(parents=True)
    try:
        log(f"Lade und baue SDL {SDL_VERSION} (nur beim ersten Mal) ...")
        url = f"https://github.com/libsdl-org/SDL/releases/download/release-{SDL_VERSION}/SDL2-{SDL_VERSION}.tar.gz"
        try:
            with urllib.request.urlopen(url, timeout=60) as r:
                data = r.read()
        except OSError as e:
            raise PortError(f"SDL nicht ladbar: {e}") from e
        if hashlib.sha256(data).hexdigest() != SDL_SHA256:
            raise PortError("SDL-Archiv hat die falsche Pruefsumme")
        (work / "sdl.tar.gz").write_bytes(data)
        with tarfile.open(work / "sdl.tar.gz") as t:
            t.extractall(work, filter="data")
        for cmd in ([cmake, "-S", str(work / f"SDL2-{SDL_VERSION}"), "-B", str(work / "b"), "-DCMAKE_BUILD_TYPE=Release",
                     "-DSDL_SHARED=OFF", "-DSDL_STATIC=ON", "-DSDL_TEST=OFF", f"-DCMAKE_INSTALL_PREFIX={root}"],
                    [cmake, "--build", str(work / "b"), "-j", str(max(1, (os.cpu_count() or 2) // 2))],
                    [cmake, "--install", str(work / "b")]):
            r = subprocess.run(cmd, capture_output=True, text=True)
            if r.returncode:
                raise PortError(f"SDL-Bau: {(r.stdout + r.stderr)[-3000:]}")
    finally:
        shutil.rmtree(work, ignore_errors=True)
    return config


def _embedded_disks(disks: list[Path]) -> dict[str, Path]:
    if not 1 <= len(disks) <= 12:
        raise PortError("eine bis zwoelf Disketten angeben")
    for p in disks:
        if not p.is_file():
            raise PortError(f"{p} fehlt")
    return {f"@/{p.name}": p for p in disks} if len({p.name for p in disks}) == len(disks) else {f"@/{i}_{p.name}": p for i, p in enumerate(disks, 1)}


def exe_name(disk: Path) -> str:
    """So heisst das uebersetzte Programm im Ausgabeordner."""
    return disk.stem.replace(" ", "_")


def disk_id(path: Path) -> str:
    """Kennung wie in der Laufzeit (FNV-1a, 64 Bit); so heisst auch der Ordner mit den Spielstaenden."""
    h = 1469598103934665603
    for b in path.read_bytes()[:0x280000]:
        h = (h ^ b) * 1099511628211 & 0xFFFFFFFFFFFFFFFF
    return f"{h:016x}"


def profile_for(disk: Path) -> Path | None:
    """Mitgeliefertes Profil, das diese erste Diskette nennt (Zeilen "disk KENNUNG")."""
    want = None
    for p in sorted(PROFILES.glob("*.txt")):
        ids = [z.split()[1] for z in p.read_text().splitlines() if z.startswith("disk ")]
        if ids:
            want = want or disk_id(disk)
            if want in ids:
                return p
    return None


def learned_layers(folder: Path, log=print, aga: bool = False) -> list[recomp.Layer]:
    """Alles aus den Messlaeufen: Ausgefuehrtes zuerst, dann was sich in den Speicherabbildern noch an Code findet."""
    text = "".join(p.read_text() for p in sorted(folder.glob("*.txt")))
    images = sorted(folder.glob("*.ram"))
    layers = recomp.load_trace(text, aga)
    if images:
        key = hashlib.sha256("\0".join([str(aga), text, (Path(__file__).parent / "recomp.py").read_text(), (Path(__file__).parent / "m68k2c.py").read_text(), (Path(__file__).parent / "explore.py").read_text(), *(hashlib.sha256(p.read_bytes()).hexdigest() for p in images)]).encode()).hexdigest()[:24]
        CACHE.mkdir(parents=True, exist_ok=True)
        cached = CACHE / f"{key}.zeilen"
        if not cached.exists():
            tmp = cached.with_suffix(f".{os.getpid()}")
            tmp.write_text(explore.explore(text, images, aga))
            tmp.replace(cached)
        more = recomp.load_trace(cached.read_text(), aga)
        log(f"{sum(len(x.insns) for x in layers)} Befehle ausgefuehrt, {sum(len(x.insns) for x in more)} weitere im Speicher gefunden")
        layers += more
    return layers


def demo_for(disk: Path, profile: Path | None) -> tuple[Path, int] | None:
    """Eingabeskript der Vorfuehrung hinter dem Startmenue und das Bild, ab dem sie laeuft ("N start")."""
    for name in (disk_id(disk), profile.stem if profile else ""):
        p = DEMOS / f"{name}.txt"
        if name and p.is_file():
            start = [int(z.split()[0]) for z in p.read_text().splitlines() if z.split()[1:] == ["start"]]
            return p, start[0] if start else 0
    return None


def _with_demo(exe: Path, disk: Path, profile: Path | None, files: dict[str, Path], opts: list[str], make, log, target: str | None = None) -> Path:
    """Baut das Programm; gibt es eine Vorfuehrung, spielt es einmal bis zu deren Anfang und nimmt den Speicherstand mit auf.
    Fuer ein anderes Geraet spielt eine Fassung fuer diesen PC den Anfang; der Speicherstand ist ueberall gleich aufgebaut."""
    device = targets.TARGETS[target](log) if target else None
    if device and exe.suffix != device.suffix:
        exe = exe.with_name(exe.name + device.suffix)
    demo = demo_for(disk, profile)
    if not demo or not demo[1]:
        if demo:
            files = {**files, "@/demo/eingabe.txt": demo[0]}
            opts = [*opts, "--demo-input", "@/demo/eingabe.txt"]
        make(exe, _embed_source(files, opts), device)
        return exe
    script, start = demo
    exe.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=exe.parent, prefix=".bau") as tmp:
        here = Path(tmp) / "spiel" if device else exe
        make(here, _embed_source(files, opts), None)
        state = Path(tmp) / "anfang.bin"
        log(f"Vorfuehrung: spiele bis Bild {start}")
        r = subprocess.run([str(here.resolve()), "--frames", str(start), "--input", str(script.resolve()), "--no-picture", "--save-state", str(state)],
                           capture_output=True, text=True, env={**os.environ, "XDG_DATA_HOME": tmp})
        if r.returncode or not state.is_file():
            raise PortError(f"Vorfuehrung: {(r.stdout + r.stderr)[-500:]}")
        files = {**files, "@/demo/eingabe.txt": script, "@/demo/anfang.bin": state}
        make(exe, _embed_source(files, [*opts, "--demo-input", "@/demo/eingabe.txt", "--demo-state", "@/demo/anfang.bin"]), device)
    return exe


def title(profile: Path | None, disk: Path) -> str:
    """Name des Spiels aus dem Profil, sonst der Dateiname."""
    for z in profile.read_text().splitlines() if profile else []:
        if z.startswith("name "):
            return z[5:].strip()
    return disk.stem


def bundle(disks: list[Path], learned: Path, exe: Path, profile: Path | None, pack: Path | None, args: list[str], log=print, target: str | None = None) -> Path:
    """Eine einzige Programmdatei mit Diskette, Profil, Grafikpaket, Startoptionen und SDL."""
    learn = sorted((learned / "learn").glob("*.txt"))
    if not learn:
        raise PortError(f"{learned}/learn enthaelt keine Messlaeufe; zuerst 'amidecomp port' ausfuehren")
    files = _embedded_disks(disks)
    if not profile and (profile := profile_for(disks[0])):
        log(f"Profil: {profile.stem}")
    opts = list(files)
    for flag, path in (("--profile", profile), ("--pack", pack)):
        if path:
            files[f"@/{flag[2:]}/{path.name}"] = path
            opts += [flag, f"@/{flag[2:]}/{path.name}"]
    for p in files.values():
        if not p.is_file():
            raise PortError(f"{p} fehlt")
    sdl = static_sdl(log)
    layers = learned_layers(learned / "learn", log)
    return _with_demo(exe, disks[0], profile, files, opts + args, lambda to, embed, device: build(to, layers, embed, sdl, target=device, title=title(profile, disks[0])), log, target)


def aga(disks: list[Path], exe: Path, log=print, learned: Path | None = None, target: str | None = None) -> Path:
    """Programm fuer AGA-Spiele (68020) mit eingebauten Disketten. Ohne Messlaeufe (`learned`/learn) laeuft alles im Interpreter."""
    files = _embedded_disks(disks)
    opts = list(files)
    if profile := profile_for(disks[0]):
        log(f"Profil: {profile.stem}")
        files[f"@/profile/{profile.name}"] = profile
        opts += ["--profile", f"@/profile/{profile.name}"]
    sdl = static_sdl(log)
    layers = learned_layers(learned / "learn", log, aga=True) if learned else []
    return _with_demo(exe, disks[0], profile, files, opts, lambda to, embed, device: build(to, layers, embed, sdl, aga=True, target=device, title=title(profile, disks[0])), log, target)


def build(exe: Path, layers: list[recomp.Layer], embed: str | None = None, sdl_config: Path | None = None, aga: bool = False,
          target: targets.Target | None = None, title: str = "") -> recomp.Translator:
    tr = recomp.Translator()
    for lay in layers:
        tr.add(lay)
    sdl = [] if target else subprocess.run([str(sdl_config), "--cflags", "--static-libs"] if sdl_config else [_tool("sdl2-config"), "--cflags", "--libs"], capture_output=True, text=True, check=True).stdout.split()
    cflags = target.cflags[:] if target else [f for f in sdl if f[:2] in ("-I", "-D")]
    if aga:
        cflags.append("-DAGA=1")
    units = {n: (RUNTIME / n).read_text() for n in SOURCES}
    units["interp.c"] = m68k2c.interpreter_source()
    units |= tr.units()
    units["werkzeug.c"] = _tool_source()
    headers = [h.read_text() for h in sorted(RUNTIME.glob("*.h"))]
    build_id = hashlib.sha256("\0".join([*(units[n] for n in sorted(units)), *headers]).encode()).hexdigest()[:16]
    units["embed.c"] = (embed or _embed_source({}, [])) + f"const unsigned long long build_id = 0x{build_id}ull;\n"
    exe.parent.mkdir(parents=True, exist_ok=True)
    if embed is None:
        (exe.parent / "code.c").write_text(tr.source())
    objs = compile_all(units, cflags, tools=target.cc if target else None)
    CACHE.mkdir(parents=True, exist_ok=True)
    names = CACHE / "gemeinsam.txt"                          # diese Namen brauchen dazugeladene Teile
    names.write_text("{ " + " ".join(f"{n};" for n in SHARED.split()) + " };\n")
    tmp = exe.with_name(f".{exe.name}.{os.getpid()}")       # ein laufendes Spiel nicht ueberschreiben
    dynamic = [f"-Wl,--dynamic-list={names}"]
    if target:
        r = subprocess.run([*target.cc, "-s", "-o", str(tmp), *map(str, objs), *target.libs, *(dynamic if "-DNO_LEARN=1" not in target.cflags else [])], capture_output=True, text=True, env={**os.environ, **target.env})
        if r.returncode:
            raise PortError(f"{target.name}: {r.stderr[-3000:]}")
        target.finish(tmp, exe, title)
        return tr
    subprocess.run([_tool("gcc", "clang"), *(["-s"] if embed else []), "-o", str(tmp), *map(str, objs),
                    *[f for f in sdl if f[:2] not in ("-I", "-D")], "-lm", "-lpthread", "-ldl", *dynamic], check=True)
    tmp.replace(exe)
    return tr


def port(disks: list[Path], out: Path, inputs: list[Path], frames: int, play: bool, log=print, measure: bool = True) -> Path:
    """Messlaeufe mit dem Interpreter, danach Uebersetzung. Weitere Aufrufe ergaenzen das Gelernte. measure=False: nur uebersetzen, was schon bekannt ist"""
    out.mkdir(parents=True, exist_ok=True)
    learn = out / "learn"
    learn.mkdir(exist_ok=True)
    exe = out / exe_name(disks[0])

    def layers() -> list[recomp.Layer]:
        return learned_layers(learn, log)

    def translate() -> Path:
        tr = build(exe, layers())
        log(f"{tr.count} Befehle in {len(tr.chunks)} C-Funktionen uebersetzt, {tr.skipped} bleiben beim Interpreter")
        return exe

    if not measure:
        return translate()
    build(exe, layers())
    found = profile_for(disks[0])
    if found:
        log(f"Profil: {found.stem}")
    n = len(list(learn.glob("*.txt")))
    runs: list[list[str]] = [["--frames", str(frames), "--input", str(i.resolve())] for i in inputs]
    if play:
        runs.append([])
    elif not inputs:
        runs.append(["--frames", str(frames)])

    def one(item: tuple[int, list[str]]) -> tuple[int, str]:
        i, args = item
        with tempfile.TemporaryDirectory() as tmp:             # Messlaeufe sollen echte Spielstaende weder lesen noch aendern
            r = subprocess.run([str(exe.resolve()), *(str(d.resolve()) for d in disks), *(["--profile", str(found)] if found else []),
                                "--learn", str((learn / f"{i:03}.txt").resolve()), *args],
                               capture_output=True, text=True, env={**os.environ, "XDG_DATA_HOME": tmp} if args else None)
        return r.returncode, r.stdout + r.stderr

    with ThreadPoolExecutor(2) as pool:
        for code, text in pool.map(one, enumerate(runs, n)):
            log(text.strip())
            if code:
                raise PortError(f"Messlauf mit Rueckgabewert {code} beendet")
    return translate()
