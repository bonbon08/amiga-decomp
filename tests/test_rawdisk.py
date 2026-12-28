"""Erweitertes ADF ("UAE--ADF"): rohe Spuren mit eigener Marke."""
import os
import shutil
import struct
import subprocess
from pathlib import Path

import pytest

from amidecomp import port, sound, turrican2

ORIGINAL = os.environ.get("TURRICAN_ORIGINAL")


def ext_adf(tracks: dict[int, tuple[int, bytes]]) -> bytes:
    """tracks: Spur -> (Marke, Daten); alle anderen Spuren sind leer."""
    t = [tracks.get(i, (0, bytes(5632))) for i in range(160)]
    return b"UAE--ADF" + b"".join(struct.pack(">HH", s, len(d)) for s, d in t) + b"".join(d for _, d in t)


def encode(payload: bytes) -> bytes:
    v = struct.unpack(f">{len(payload) // 4}I", payload)
    return b"\xaa\xaa" + b"".join(struct.pack(">II", x >> 1 & 0x55555555, x & 0x55555555) for x in v) + bytes(8)


@pytest.mark.skipif(not shutil.which("sdl2-config"), reason="SDL2 fehlt")
def test_runtime_reads_raw_track(tmp_path):
    code = bytes.fromhex(
        "13fc007f00bfd100 13fc007300bfd100"                  # Laufwerk 0, Motor an, obere Seite: Spur 1
        "33fc952100dff07e 33fc950000dff09e 33fc821000dff096"  # Marke, Suche danach, Disketten-DMA
        "23fc0004000000dff020 33fc802000dff024 33fc802000dff024 60fe".replace(" ", ""))
    body = bytes(range(1, 101)) * 2
    boot = (b"DOS\0" + bytes(8) + code).ljust(5632, b"\0")
    disk = tmp_path / "roh.adf"
    disk.write_bytes(ext_adf({0: (0, boot), 1: (0x9521, body)}))
    exe, ram = tmp_path / "spiel", tmp_path / "ram"
    port.build(exe, [])
    subprocess.run([str(exe), str(disk), "--frames", "30", "--dump", str(ram)], check=True, capture_output=True)
    assert ram.read_bytes()[0x40000:0x40040] == body[:64]     # genau ab dem Wort hinter der Marke
    # abgeschnittenes Abbild darf nicht abstuerzen
    disk.write_bytes(disk.read_bytes()[:700])
    assert subprocess.run([str(exe), str(disk), "--frames", "3"], capture_output=True).returncode in (0, 1)


def test_raw_file_table():
    names = [b"MAIN", b"L1-1", b"MUS1"]
    table = b"".join(struct.pack(">4sHHII", n, 2 + i, 100 * i, 50, 0) for i, n in enumerate(names)).ljust(6800, b"\0")
    second = bytes(100) + b"x" * 50 + bytes(6650)
    disk = ext_adf({2: (0x9521, encode(table)), 3: (0x9521, encode(second))})
    assert turrican2.detect(disk)
    raw = turrican2.raw_tracks(disk)
    f = turrican2.entries(raw, True)[1]
    assert (f.name, raw[f.offset:f.offset + f.size]) == ("L1-1", b"x" * 50)
    assert not turrican2.detect(ext_adf({}))


@pytest.mark.skipif(not ORIGINAL, reason="TURRICAN_ORIGINAL nicht gesetzt")
def test_original_is_complete():
    files = {f.name: f for f in turrican2.extract(Path(ORIGINAL).read_bytes())}
    assert len(files) == 30
    assert b"TFMX-SONG " in files["MUS0"].data
    assert [n for n, f in files.items() if f.status.startswith("nicht")] == ["RA-I"]


@pytest.mark.skipif(not ORIGINAL, reason="TURRICAN_ORIGINAL nicht gesetzt")
def test_title_music_has_its_own_player():
    files = {f.name: f.data for f in turrican2.extract(Path(ORIGINAL).read_bytes())}
    code = files["MAIN"][sound.CODE - turrican2.MAIN_BASE:]
    assert sound.has_title_player(files["MUS0"]) and not sound.has_title_player(files["MUS1"])
    songs = sound.measure(code, *sound.split_music(files["MUS0"]))
    assert [s.number for s in songs] == [0, 1, 2] and all(s.loops for s in songs)
