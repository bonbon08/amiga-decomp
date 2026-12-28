"""Baut aus einer Diskette ein Linux-Programm: messen, uebersetzen, neu bauen."""
from __future__ import annotations

import hashlib
import os
import shutil
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from . import m68k2c, recomp

RUNTIME = Path(__file__).parent / "runtime"
CACHE = Path(os.environ.get("XDG_CACHE_HOME", Path.home() / ".cache")) / "amidecomp"
SOURCES = ["cpu.c", "recomp.c", "amiga.c", "hle.c", "main.c", "window.c", "menu.c", "input.c", "remaster.c", "objects.c"]


class PortError(Exception):
    pass


def _tool(*names: str) -> str:
    for n in names:
        if p := shutil.which(n):
            return p
    raise PortError(f"{names[0]} fehlt")


def compile_all(units: dict[str, str], flags: list[str], jobs: int = 3) -> list[Path]:
    """Uebersetzt C-Quellen parallel; unveraenderte Dateien kommen aus dem Cache."""
    cc = _tool("gcc", "clang")
    CACHE.mkdir(parents=True, exist_ok=True)
    common = "".join((RUNTIME / h).read_text() for h in sorted(p.name for p in RUNTIME.glob("*.h")))

    def one(item: tuple[str, str]) -> Path:
        name, text = item
        opt = ["-O1"] if len(text) > 200_000 else ["-O2"]
        key = hashlib.sha256("\0".join([cc, *flags, *opt, common, text]).encode()).hexdigest()[:24]
        obj = CACHE / f"{key}.o"
        if not obj.exists():
            tmp = CACHE / f"{key}.{os.getpid()}.o"
            r = subprocess.run([cc, *opt, "-w", *flags, f"-I{RUNTIME}", "-xc", "-", "-c", "-o", str(tmp)],
                               input=text, text=True, capture_output=True)
            if r.returncode:
                raise PortError(f"{name}: {r.stderr[:3000]}")
            tmp.replace(obj)
        return obj

    with ThreadPoolExecutor(jobs) as pool:
        return list(pool.map(one, units.items()))


def build(exe: Path, layers: list[recomp.Layer]) -> recomp.Translator:
    tr = recomp.Translator()
    for lay in layers:
        tr.add(lay)
    sdl = subprocess.run([_tool("sdl2-config"), "--cflags", "--libs"], capture_output=True, text=True, check=True).stdout.split()
    cflags = [f for f in sdl if f[:2] in ("-I", "-D")]
    units = {n: (RUNTIME / n).read_text() for n in SOURCES}
    units["interp.c"] = m68k2c.interpreter_source()
    code = tr.source()
    units["code.c"] = code
    exe.parent.mkdir(parents=True, exist_ok=True)
    (exe.parent / "code.c").write_text(code)
    objs = compile_all(units, cflags)
    subprocess.run([_tool("gcc", "clang"), "-o", str(exe), *map(str, objs), *[f for f in sdl if f not in cflags], "-lm"], check=True)
    return tr


def port(disk: Path, out: Path, inputs: list[Path], frames: int, play: bool, log=print) -> Path:
    """Messlaeufe mit dem Interpreter, danach Uebersetzung. Weitere Aufrufe ergaenzen das Gelernte."""
    out.mkdir(parents=True, exist_ok=True)
    learn = out / "learn"
    learn.mkdir(exist_ok=True)
    exe = out / disk.stem.replace(" ", "_")

    def layers() -> list[recomp.Layer]:
        return recomp.load_trace("".join(p.read_text() for p in sorted(learn.glob("*.txt"))))

    build(exe, layers())
    n = len(list(learn.glob("*.txt")))
    runs: list[list[str]] = [["--frames", str(frames), "--input", str(i.resolve())] for i in inputs]
    if play:
        runs.append([])
    elif not inputs:
        runs.append(["--frames", str(frames)])

    def one(item: tuple[int, list[str]]) -> tuple[int, str]:
        i, args = item
        r = subprocess.run([str(exe.resolve()), str(disk.resolve()), "--learn", str((learn / f"{i:03}.txt").resolve()), *args],
                           capture_output=True, text=True)
        return r.returncode, r.stdout + r.stderr

    with ThreadPoolExecutor(2) as pool:
        for code, text in pool.map(one, enumerate(runs, n)):
            log(text.strip())
            if code:
                raise PortError(f"Messlauf mit Rueckgabewert {code} beendet")
    tr = build(exe, layers())
    log(f"{tr.count} Befehle in {len(tr.chunks)} C-Funktionen uebersetzt, {tr.skipped} bleiben beim Interpreter")
    return exe
