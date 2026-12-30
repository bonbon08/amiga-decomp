"""Klaenge und Grafik gepackter Spiele: Das Spiel laeuft ohne Fenster in der eigenen Laufzeit und wird mitgeschnitten.

Bekannte Spiele spielen dabei ihre Vorfuehrung (demos/), alle anderen laufen ohne Eingaben.
"""
from __future__ import annotations

import subprocess
import tempfile
from pathlib import Path

from . import pack, port

FRAMES = 3000                       # ohne Vorfuehrung: eine Minute Spielzeit


def _run(disks: list[Path], options: list[str], every: int = 0) -> int:
    """Laesst das Spiel laufen; liefert die Zahl der Bilder."""
    profile = port.profile_for(disks[0])
    demo = port.demo_for(disks[0], profile)
    frames, script = FRAMES, []
    if demo:
        frames = max([int(z.split()[0]) for z in demo[0].read_text().splitlines() if z.split()[1:] == ["end"]], default=FRAMES)
        script = ["--input", str(demo[0].resolve())]
    with tempfile.TemporaryDirectory() as t:
        exe = Path(t) / "spiel"
        port.build(exe, [])
        r = subprocess.run([str(exe), *(str(d.resolve()) for d in disks), "--frames", str(frames), *script,
                            *(["--profile", str(profile)] if profile else []), *options], capture_output=True, text=True, errors="replace")
    if r.returncode:
        raise port.PortError(f"Mitschnitt gescheitert: {(r.stderr or r.stdout)[-300:].strip()}")
    return frames


def sounds(disks: list[Path], out: Path) -> int:
    """Jeden gespielten Klang einmal nach klaenge/, den ganzen Ton nach mitschnitt.wav."""
    folder = (out / "klaenge").resolve()
    folder.mkdir(parents=True, exist_ok=True)
    for old in folder.glob("[0-9][0-9][0-9][0-9]_*.wav"):       # Reste eines frueheren Mitschnitts
        old.unlink()
    _run(disks, ["--dump-sounds", str(folder), "--wav", str((out / "mitschnitt.wav").resolve())])
    return len(list(folder.glob("*.wav")))


def graphics(disks: list[Path], out: Path) -> tuple[int, int]:
    """Gezeichnete Grafiken nach grafiken/, alle zwei Sekunden ein Bildschirmfoto nach bildschirm/."""
    from PIL import Image
    shots = out / "bildschirm"
    shots.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as t:
        dump, raw = Path(t) / "grafik.bin", Path(t) / "bilder"
        raw.mkdir()
        _run(disks, ["--dump-gfx", str(dump), "--shots", str(raw), "--every", "100"])
        n = 0
        for p in sorted(raw.glob("*.ppm")):
            with Image.open(p) as im:
                if im.convert("L").getextrema()[1] > 16:        # schwarze Ladebilder weglassen
                    im.save(shots / f"{p.stem}.png")
                    n += 1
        return (pack.extract([dump], out / "grafiken") if dump.exists() and dump.stat().st_size else 0), n
