"""Weiterlernen im fertigen Spiel: merken, beim naechsten Start einbauen, Spielstaende in Ruhe lassen."""
import os
import re
import subprocess

import pytest

from amidecomp import port
from test_features import boot_disk


@pytest.fixture(scope="module")
def exe(tmp_path_factory):
    p = tmp_path_factory.mktemp("lernen") / "spiel"
    port.build(p, [])                                       # nichts uebersetzt: alles laeuft im Interpreter
    return p


def play(exe, disk, home, *args):
    r = subprocess.run([str(exe), str(disk), "--frames", "60", *map(str, args)], capture_output=True, text=True, env={**os.environ, "XDG_DATA_HOME": str(home)})
    assert r.returncode == 0, r.stderr
    interp, native = map(int, re.search(r"Interpreterschritte (\d+), uebersetzte Aufrufe (\d+)", r.stdout).groups())
    return interp, native, r


def test_learns_and_rebuilds_once(exe, tmp_path):
    disk, home = boot_disk(tmp_path / "a.adf"), tmp_path / "daten"
    interp, native, r = play(exe, disk, home, "--keep-learning")
    assert interp > 1000 and not native and "Gelerntes" not in r.stdout
    folder = home / "amidecomp" / port.disk_id(disk)
    save, before = folder / "stand0.bin", exe.read_bytes()
    save.write_bytes(b"Spielstand")
    interp, native, r = play(exe, disk, home, "--keep-learning")
    assert "Befehle eingebaut" in r.stdout and native > 100 and interp < 50
    assert not list((folder / "gelernt" / "neu").glob("*.warten"))
    play(exe, disk, home, "--keep-learning")                # letzte Reste
    interp, native, r = play(exe, disk, home, "--keep-learning")
    assert interp == 0 and native > 100 and "Gelerntes" not in r.stdout      # nichts Neues, kein Bau
    assert save.read_bytes() == b"Spielstand" and exe.read_bytes() == before
    assert play(exe, disk, home)[1] == 0                    # ohne die Option bleibt der Messlauf unberuehrt


def test_failed_build_keeps_the_notes(exe, tmp_path):
    disk, home = boot_disk(tmp_path / "a.adf"), tmp_path / "daten"
    play(exe, disk, home, "--keep-learning")
    new = home / "amidecomp" / port.disk_id(disk) / "gelernt" / "neu"
    bin_ = tmp_path / "bin"
    bin_.mkdir()
    (bin_ / "python3").symlink_to("/usr/bin/python3")
    r = subprocess.run([str(exe), str(disk), "--frames", "5", "--keep-learning"], capture_output=True, text=True, env={"PATH": str(bin_), "XDG_DATA_HOME": str(home)})
    assert r.returncode == 0 and "gcc fehlt" in r.stdout and list(new.glob("*.warten"))
    play(exe, disk, home, "--keep-learning")
    play(exe, disk, home, "--keep-learning")
    assert not list(new.glob("*.warten"))
