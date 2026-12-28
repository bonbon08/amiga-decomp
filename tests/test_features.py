"""Speicherstaende, Dauerfeuer und Kantenglaettung der Laufzeit."""
import os
import shutil
import struct
import subprocess
from pathlib import Path

import pytest

from amidecomp import port

ADF = os.environ.get("TURRICAN_ADF")
RT = Path(port.RUNTIME)
pytestmark = pytest.mark.skipif(not shutil.which("sdl2-config"), reason="SDL2 fehlt")


@pytest.fixture(scope="module")
def exe(tmp_path_factory):
    p = tmp_path_factory.mktemp("bau") / "spiel"
    port.build(p, [])
    return p


def boot_disk(path: Path, mark: int = 0) -> Path:
    """Programm zaehlt in Speicher, Farbe und Ton und schreibt den Joystick mit."""
    code = bytes.fromhex("203c00000000 41f900003000 5280 20c0 b1fc00006000 6602 41e8d000"    # Ring $3000-$5fff
                         "33c000dff180 33c000dff0a8 13f900bfe00100006100 60de".replace(" ", ""))
    disk = bytearray(901120)
    disk[:12 + len(code)] = b"DOS\0" + bytes(8) + code
    disk[2000] = mark
    path.write_bytes(disk)
    return path


def run(exe, *args, ok=True):
    r = subprocess.run([str(exe), *map(str, args)], capture_output=True, text=True)
    assert (r.returncode == 0) == ok, r.stderr
    return r


def test_state_continues_exactly(exe, tmp_path):
    d = boot_disk(tmp_path / "a.adf")
    keys = tmp_path / "in.txt"
    keys.write_text("5 joy1 16\n30 joy1 0\n")
    run(exe, d, "--frames", 40, "--input", keys, "--dump", tmp_path / "ganz")
    run(exe, d, "--frames", 23, "--input", keys, "--save-state", tmp_path / "st", "--dump", tmp_path / "halb")
    run(exe, d, "--frames", 17, "--input", keys, "--load-state", tmp_path / "st", "--dump", tmp_path / "rest")
    whole, half = (tmp_path / "ganz").read_bytes(), (tmp_path / "halb").read_bytes()
    assert whole != half and whole == (tmp_path / "rest").read_bytes()


def test_bad_states_are_refused(exe, tmp_path):
    d = boot_disk(tmp_path / "a.adf")
    st = tmp_path / "st"
    run(exe, d, "--frames", 5, "--save-state", st)
    assert "anderen Diskette" in run(exe, boot_disk(tmp_path / "b.adf", 1), "--frames", 1, "--load-state", st, ok=False).stderr
    raw = bytearray(st.read_bytes())
    raw[5000] ^= 1
    st.write_bytes(raw)
    assert "beschädigt" in run(exe, d, "--frames", 1, "--load-state", st, ok=False).stderr
    st.write_bytes(raw[:9000])
    assert "beschädigt" in run(exe, d, "--frames", 1, "--load-state", st, ok=False).stderr
    assert "leer" in run(exe, d, "--frames", 1, "--load-state", tmp_path / "fehlt", ok=False).stderr


def test_autofire_and_old_settings(tmp_path):
    (tmp_path / "t.c").write_text('''#include <assert.h>
#include "ui.h"
#include "state.h"
u8 joy[2]; void key_event(int c, int d) {}
int main(void) {
    int shots = 0, last = 0;
    assert(fire_pulse(16 | 8, 5) == (16 | 8));                 /* erster Schuss sofort, Richtung bleibt */
    fire_pulse(0, 5);
    for (int i = 0; i < 100; i++) { int f = fire_pulse(16 | 1, 5); assert(f & 1); shots += (f & 16) && !last; last = f & 16; }
    assert(shots == 10);
    for (int i = 0; i < 20; i++) assert(fire_pulse(16, 0) == 16);
    settings_load();
    assert(set.smooth == 4 && set.slot == 1 && !set.autofire);
    assert(set.key[A_FIRE][0].id == SDL_SCANCODE_LSHIFT && set.key[A_AUTO][0].kind == B_NONE);
    assert(set.key[A_SAVE][0].id == SDL_SCANCODE_F5);
    return 0;
}''')
    cfg = tmp_path / "cfg" / "amidecomp"
    cfg.mkdir(parents=True)
    (cfg / "einstellungen.txt").write_text("glaetten 1\ntaste feuer 0 1 225\n")     # Datei der Vorversion
    flags = subprocess.run(["sdl2-config", "--cflags", "--libs"], capture_output=True, text=True, check=True).stdout.split()
    subprocess.run(["gcc", "-w", f"-I{RT}", str(tmp_path / "t.c"), str(RT / "input.c"), "-o", str(tmp_path / "t"), *flags], check=True)
    subprocess.run([str(tmp_path / "t")], check=True, env={**os.environ, "XDG_CONFIG_HOME": str(tmp_path / "cfg")})


def ppm(path):
    raw = path.read_bytes().split(b"\n", 3)
    w, h = map(int, raw[1].split())
    return w, [raw[3][i:i + 3] for i in range(0, w * h * 3, 3)]


def scale2x(img):
    h, w, out = len(img), len(img[0]), []
    for y in range(h):
        up, dn, rows = img[max(y - 1, 0)], img[min(y + 1, h - 1)], ([], [])
        for x in range(w):
            e, b, g, d, f = img[y][x], up[x], dn[x], img[y][max(x - 1, 0)], img[y][min(x + 1, w - 1)]
            k = b != g and d != f
            rows[0].extend((d if k and d == b else e, f if k and b == f else e))
            rows[1].extend((d if k and d == g else e, f if k and g == f else e))
        out.extend(rows)
    return out


@pytest.mark.skipif(not ADF, reason="TURRICAN_ADF nicht gesetzt")
@pytest.mark.parametrize("aa,hd", [(2, 4), (8, 4), (16, 4), (16, 2)])
def test_smoothing_matches_reference(exe, tmp_path, aa, hd):
    shots = {}
    for name, args in (("roh", ["--hd", 1]), ("glatt", ["--hd", hd, "--aa", aa])):
        (tmp_path / name).mkdir()
        run(exe, ADF, "--frames", 301, "--every", 300, "--shots", tmp_path / name, *args)
        shots[name] = ppm(tmp_path / name / "000300.ppm")
    w, raw = shots["roh"]
    n, rim = 40, 4
    at = max(((x, y) for y in range(20, 240, 40) for x in range(20, w - 60, 40)),
             key=lambda p: sum(raw[(p[1] + j) * w + p[0] + i] != raw[(p[1] + j) * w + p[0] + i + 1] for j in range(n) for i in range(n)))
    img = [[raw[(at[1] + j) * w + at[0] + i] for i in range(n)] for j in range(n)]
    assert len({p for r in img for p in r}) > 1
    size = 1
    while size < aa:
        img, size = scale2x(img), size * 2
    for y in range(rim * hd, (n - rim) * hd, 3):
        for x in range(rim * hd, (n - rim) * hd, 3):
            got = shots["glatt"][1][(at[1] * hd + y) * w * hd + at[0] * hd + x]
            k = max(1, aa // hd)
            part = [img[y * aa // hd + j][x * aa // hd + i] for j in range(k) for i in range(k)]
            assert tuple(got) == tuple((sum(p[c] for p in part) + k * k // 2) // (k * k) for c in range(3))
