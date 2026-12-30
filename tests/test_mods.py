"""Mods und Umzug von Spielstaenden."""
import io
import os
import subprocess
import wave
import zipfile

import pytest

from amidecomp import cli, mod, port
from test_features import boot_disk


@pytest.fixture(scope="module")
def exe(tmp_path_factory):
    p = tmp_path_factory.mktemp("mods") / "spiel"
    port.build(p, [])
    return p


def run(exe, disk, home, *args, ok=True):
    r = subprocess.run([str(exe), str(disk), *map(str, args)], capture_output=True, text=True, env={**os.environ, "XDG_DATA_HOME": str(home), "HOME": str(home)})
    assert (r.returncode == 0) == ok, r.stdout + r.stderr
    return r.stdout + r.stderr


def ram(exe, disk, tmp, *args):
    run(exe, disk, tmp / "h", "--frames", 20, "--dump", tmp / "ram", *args)
    return (tmp / "ram").read_bytes()


def make(root, disk, *lines):
    root.mkdir(exist_ok=True)
    (root / "mod.txt").write_text("\n".join([f"name {root.name}", f"disk {port.disk_id(disk)}", *lines]) + "\n")
    return root


# -- Speicher ---------------------------------------------------------------
def test_poke_patch_and_condition(exe, tmp_path):
    d = boot_disk(tmp_path / "a.adf")
    m = make(tmp_path / "m", d, "# Hinweis", "poke 20000 0102", "poke 20010 aa wenn 20000 0102", "poke 20020 bb wenn 20000 0909", "patch 20001 02 07")
    r = ram(exe, d, tmp_path, "--mod", m)
    at = 0 if r[0x20010] == 0xAA else None
    assert at == 0 and r[0x20000] == 1 and r[0x20020] == 0 and r[0x20001] in (2, 7)
    assert ram(exe, d, tmp_path)[0x20010] == 0


def test_changed_code_is_run(exe, tmp_path):
    """Programmcode auf der Diskette geaendert: der Zaehler landet woanders, das Original bleibt."""
    d = boot_disk(tmp_path / "a.adf")
    raw = bytearray(d.read_bytes())
    at = raw.index(bytes.fromhex("13f900bfe00100006100")) + 8
    raw[at:at + 2] = b"\x62\x00"
    new, before = tmp_path / "b.adf", d.read_bytes()
    new.write_bytes(raw)
    assert cli.main(["mod", str(tmp_path / "m"), "--disk", str(d), "--changed", str(new), "--zip"]) == 0
    patch = (tmp_path / "m" / "diskette1.patch").read_bytes()
    assert len(patch) == 16 + 8 + 1                                     # nur das eine geaenderte Byte
    r, o = ram(exe, d, tmp_path, "--mod", tmp_path / "m"), ram(exe, d, tmp_path)
    assert r[0x6200] and not r[0x6100] and o[0x6100] and not o[0x6200]
    assert d.read_bytes() == before
    assert sorted(zipfile.ZipFile(tmp_path / "m.zip").namelist()) == ["m/diskette1.patch", "m/mod.txt"]
    other = boot_disk(tmp_path / "c.adf", 1)
    assert "anderen Spiel" in run(exe, other, tmp_path / "h", "--frames", 1, "--mod", tmp_path / "m", ok=False)


@pytest.mark.parametrize("line", ["poke 20000 abc", "poke fffffff0 00", "patch 20000 01 0203", "poke 20000 01 wenn", "poke 20000"])
def test_bad_lines_are_named(exe, tmp_path, line):
    d = boot_disk(tmp_path / "a.adf")
    assert "Mod " in run(exe, d, tmp_path / "h", "--frames", 1, "--mod", make(tmp_path / "m", d, line), ok=False)


def test_broken_patch_is_refused(exe, tmp_path):
    d = boot_disk(tmp_path / "a.adf")
    m = make(tmp_path / "m", d)
    head = b"AMPATCH1" + int(port.disk_id(d), 16).to_bytes(8, "little")
    for bad in (b"", b"AMPATCH1", head + b"\xff" * 8, head + (0).to_bytes(4, "little") + (99).to_bytes(4, "little") + b"x", b"AMPATCH1" + bytes(8)):
        (m / "diskette1.patch").write_bytes(bad)
        assert "Diskettenänderung" in run(exe, d, tmp_path / "h", "--frames", 1, "--mod", m, ok=False)


# -- Klaenge ----------------------------------------------------------------
def sound_disk(path):
    """Spielt ab $30000 128 Bytes Rechteck in einer Schleife."""
    code = bytes.fromhex("41f900030000 303c003f 20fc7f7f8080 51c8fff8 33fc820100dff096".replace(" ", "")[:0]
                         + "41f900030000" "701f" "20fc7f7f8080" "51c8fff8"
                         "23fc0003000000dff0a0" "33fc004000dff0a4" "33fc010000dff0a6" "33fc004000dff0a8" "33fc820100dff096" "60fe")
    disk = bytearray(901120)
    disk[:12 + len(code)] = b"DOS\0" + bytes(8) + code
    path.write_bytes(disk)
    return path


def loud(path):
    with wave.open(str(path)) as w:
        d = memoryview(w.readframes(w.getnframes())).cast("h")
    return max(map(abs, d[len(d) // 2:]))


def test_replaced_sound(exe, tmp_path):
    d = sound_disk(tmp_path / "a.adf")
    run(exe, d, tmp_path / "h", "--frames", 30, "--wav", tmp_path / "o.wav", "--dump-sounds", tmp_path / "k")
    found = list((tmp_path / "k").glob("*.wav"))
    assert len(found) == 1 and loud(tmp_path / "o.wav") > 1000
    m = make(tmp_path / "m", d)
    (m / "klaenge").mkdir()
    for ch, width in ((1, 2), (2, 1)):
        with wave.open(str(m / "klaenge" / found[0].name), "wb") as w:
            w.setnchannels(ch); w.setsampwidth(width); w.setframerate(44100)
            w.writeframes((b"\0" if width == 2 else b"\x80") * 2000 * ch * width)
        run(exe, d, tmp_path / "h", "--frames", 30, "--mod", m, "--wav", tmp_path / "n.wav")
        assert loud(tmp_path / "n.wav") < 20
    (m / "klaenge" / found[0].name).write_bytes(b"RIFF" + bytes(60))
    assert "WAV" in run(exe, d, tmp_path / "h", "--frames", 1, "--mod", m, ok=False)


# -- Einrichten -------------------------------------------------------------
def test_install_from_zip_and_folder(exe, tmp_path):
    d, home = boot_disk(tmp_path / "a.adf"), tmp_path / "h"
    m = make(tmp_path / "Mein Mod", d, "poke 20000 01")
    root = home / "amidecomp" / port.disk_id(d) / "mods"
    assert "Mein Mod" in run(exe, d, home, "--install-mod", mod.pack(m))
    assert (root / "Mein_Mod" / "mod.txt").read_text() == (m / "mod.txt").read_text()
    assert (root / "aktiv.txt").read_text() == "Mein_Mod\n"
    make(m, d, "poke 20000 02")
    run(exe, d, home, "--install-mod", m)                                # neue Fassung ersetzt die alte
    assert "02" in (root / "Mein_Mod" / "mod.txt").read_text() and (root / "aktiv.txt").read_text() == "Mein_Mod\n"
    assert sorted(p.name for p in root.iterdir()) == ["Mein_Mod", "aktiv.txt"]


def test_zip_cannot_leave_its_folder(exe, tmp_path):
    d, home = boot_disk(tmp_path / "a.adf"), tmp_path / "h"
    z = tmp_path / "boese.zip"
    with zipfile.ZipFile(z, "w") as f:
        f.writestr("mod.txt", "name x\n")
        for n in ("../raus.txt", "/tmp/raus_amidecomp.txt", "a/../../raus.txt", ".versteckt", "a\\..\\raus.txt"):
            f.writestr(n, "x")
    run(exe, d, home, "--install-mod", z)
    assert sorted(p.name for p in home.rglob("*") if p.is_file()) == ["aktiv.txt", "mod.txt"]
    assert not (tmp_path / "raus.txt").exists() and not os.path.exists("/tmp/raus_amidecomp.txt")
    z.write_bytes(z.read_bytes()[:-30])
    run(exe, d, home, "--install-mod", z, ok=False)
    with zipfile.ZipFile(z, "w") as f:
        f.writestr("liesmich.txt", "x")
    assert "mod.txt fehlt" in run(exe, d, home, "--install-mod", z, ok=False)


# -- Spielstaende -----------------------------------------------------------
def test_saves_move_to_another_computer(exe, tmp_path):
    d, a, b, z = boot_disk(tmp_path / "a.adf"), tmp_path / "h1", tmp_path / "h2", tmp_path / "s.zip"
    name = port.disk_id(d)
    assert "noch keine" in run(exe, d, a, "--export-saves", z, ok=False) and not z.exists()
    one, two = a / "amidecomp" / name, b / "amidecomp" / name
    run(exe, d, a, "--frames", 5, "--save-state", tmp_path / "st")
    state = (tmp_path / "st").read_bytes()
    (one / "dateien").mkdir(parents=True, exist_ok=True)
    (one / "stand3.bin").write_bytes(state)
    (one / "dateien" / "0_880_Score").write_bytes(b"100")
    (one / "gelernt").mkdir(exist_ok=True)
    (one / "gelernt" / "x.txt").write_text("Code")
    run(exe, d, a, "--export-saves", z)
    assert sorted(zipfile.ZipFile(z).namelist()) == ["amidecomp-spielstaende.txt", "dateien/0_880_Score", "stand3.bin"]
    assert zipfile.ZipFile(z).testzip() is None
    (two / "dateien").mkdir(parents=True)
    (two / "stand5.bin").write_bytes(state)
    (two / "dateien" / "0_880_Alt").write_bytes(b"alt")
    assert "Eingespielt" in run(exe, d, b, "--import-saves", z)
    assert (two / "stand3.bin").read_bytes() == state and (two / "stand5.bin").exists()
    assert [p.name for p in (two / "dateien").iterdir()] == ["0_880_Score"]
    saved = list(two.glob("sicherung-*.zip"))
    assert len(saved) == 1 and "dateien/0_880_Alt" in zipfile.ZipFile(saved[0]).namelist()


def test_foreign_and_damaged_saves_change_nothing(exe, tmp_path):
    d, home, z = boot_disk(tmp_path / "a.adf"), tmp_path / "h", tmp_path / "s.zip"
    folder = home / "amidecomp" / port.disk_id(d)
    run(exe, d, home, "--frames", 5, "--save-state", tmp_path / "st")
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "stand1.bin").write_bytes((tmp_path / "st").read_bytes())
    run(exe, d, home, "--export-saves", z)
    good = z.read_bytes()
    other = boot_disk(tmp_path / "b.adf", 1)
    assert "anderen Spiel" in run(exe, other, home, "--import-saves", z, ok=False)
    bad = bytearray(good)
    bad[len(bad) // 2] ^= 1
    z.write_bytes(bad)
    assert "beschädigt" in run(exe, d, home, "--import-saves", z, ok=False)
    label = zipfile.ZipFile(io.BytesIO(good)).read("amidecomp-spielstaende.txt")
    with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED) as f:             # von Hand neu gepackt, mit Unfug darin
        f.writestr("amidecomp-spielstaende.txt", label)
        f.writestr("stand2.bin", b"Unsinn" * 9)
    assert "beschädigt" in run(exe, d, home, "--import-saves", z, ok=False)
    assert [p.name for p in folder.glob("*.*")] == ["stand1.bin"]
    with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED) as f:
        f.writestr("amidecomp-spielstaende.txt", label)
        f.writestr("../stand2.bin", b"x")
        f.writestr("stand2.bin", (tmp_path / "st").read_bytes())
    run(exe, d, home, "--import-saves", z)                               # Deflate wird gelesen
    assert (folder / "stand2.bin").read_bytes() == (tmp_path / "st").read_bytes()


def test_mod_changes_translated_code(exe, tmp_path):
    d, h = boot_disk(tmp_path / "a.adf"), tmp_path / "h"
    for _ in range(3):
        out = run(exe, d, h, "--frames", 40, "--keep-learning", "--dump", tmp_path / "ram")
    assert "Interpreterschritte 0," in out
    r = (tmp_path / "ram").read_bytes()
    at = r.index(bytes.fromhex("13f900bfe00100006100")) + 8
    out = run(exe, d, h, "--frames", 40, "--keep-learning", "--mod", make(tmp_path / "m", d, f"patch {at:x} 6100 6200"), "--dump", tmp_path / "ram")
    assert (tmp_path / "ram").read_bytes()[0x6200]
