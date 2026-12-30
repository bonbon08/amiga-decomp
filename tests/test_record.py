"""Gepackte Spiele: Klaenge aus dem laufenden Spiel statt von der Diskette."""
import wave

from amidecomp import cli, record
from test_features import boot_disk


def startable(path):
    """Diskette mit gueltiger Pruefsumme im Bootblock."""
    d = bytearray(boot_disk(path).read_bytes())
    d[4:8] = bytes(4)
    total = 0
    for i in range(0, 1024, 4):
        total += int.from_bytes(d[i:i + 4], "big")
        total = (total & 0xFFFFFFFF) + (total >> 32)
    d[4:8] = (total ^ 0xFFFFFFFF).to_bytes(4, "big")
    path.write_bytes(d)
    return path


def test_sound_falls_back_to_playing(tmp_path, monkeypatch, capsys):
    disk, out = startable(tmp_path / "a.adf"), tmp_path / "klang"
    monkeypatch.setattr(record, "FRAMES", 50)
    assert cli.main(["sound", str(disk), "-o", str(out), "--no-play"]) == 0
    assert out.is_dir() and not list(out.iterdir())
    (out / "klaenge").mkdir()
    (out / "klaenge" / "eigener.wav").write_bytes(b"x")
    assert cli.main(["sound", str(disk), "-o", str(out)]) == 0
    with wave.open(str(out / "mitschnitt.wav")) as w:
        assert w.getnframes() > 40000
    assert (out / "klaenge" / "eigener.wav").exists() and "mitschnitt.wav" in capsys.readouterr().out


def test_graphics_fall_back_to_playing(tmp_path, monkeypatch):
    disk, out = startable(tmp_path / "a.adf"), tmp_path / "bilder"
    monkeypatch.setattr(record, "FRAMES", 200)
    assert cli.main(["gfx", str(disk), "-o", str(out)]) == 0
    assert (out / "bildschirm").is_dir()
