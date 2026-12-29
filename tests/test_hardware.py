"""Feinheiten der Hardware, auf die einzelne Spiele und Kopierschutze angewiesen sind."""
import shutil
import struct
import subprocess

import pytest

from amidecomp import flux, port
from test_rawdisk import ext_adf

pytestmark = pytest.mark.skipif(not shutil.which("sdl2-config"), reason="SDL2 fehlt")
HEAD1 = "13fc007f00bfd100 13fc007300bfd100 43f900dff000 "       # Laufwerk 0, Motor an, Spur 1; a1 = Chips


@pytest.fixture(scope="module")
def exe(tmp_path_factory):
    p = tmp_path_factory.mktemp("bau") / "spiel"
    port.build(p, [])
    return p


def boot(code: str) -> bytes:
    return b"DOS\0" + bytes(8) + bytes.fromhex(code.replace(" ", ""))


def run(exe, tmp_path, disk: bytes, frames: int, *args) -> bytes:
    (tmp_path / "d.adf").write_bytes(disk)
    subprocess.run([str(exe), str(tmp_path / "d.adf"), "--frames", str(frames), "--dump", str(tmp_path / "ram"), *map(str, args)],
                   check=True, capture_output=True, timeout=60)
    return (tmp_path / "ram").read_bytes()


def test_trace_mode(exe, tmp_path):
    """Mit gesetztem T-Bit folgt auf jeden Befehl die Ausnahme 9; im Behandler ist sie aus."""
    code = ("41fa0008 21c80080 4e40 41fa001c 21c80024 42b85000 007c8000 4e71 4e71 7205 027c7fff 4e71 60fe"
            "52b85000 21ef00025004 4e73")
    ram = run(exe, tmp_path, boot(code).ljust(901120, b"\0"), 5)
    count, pc = struct.unpack(">2I", ram[0x5000:0x5008])
    assert count == 4                                           # nop, nop, moveq, andi
    assert ram[pc:pc + 4].hex() == "4e7160fe"                   # zuletzt nach dem andi


def test_density_and_index(exe, tmp_path):
    """Spur mit zwei Bitdichten: Bytes kommen verschieden schnell, der Indeximpuls genau am Spuranfang."""
    bits, sync = 100000, 60000
    raw = int.from_bytes(b"\xaa" * (bits // 8), "big")
    raw &= ~(0xFFFF << (bits - sync - 16))
    raw |= 0x8951 << (bits - sync - 16)
    track = raw.to_bytes(bits // 8, "big")
    timing = "303c01f3 7200 5281 4a29001a 6af8 51c8fff6 "       # Wartezeit fuer 500 Bytes zaehlen
    code = HEAD1 + ("337c8951007e 337c82100096 337c9500009e 337c80000024 337c80000024 08290004001a 67f8"
                    + timing + "23c100005000 0839000400bfdd00 7200"
                    "1029001a 6a02 5281 0839000400bfdd00 67ee 23c100005004" + timing + "23c100005008 60fe")
    tracks = [(b"", 0)] * 160
    zones = [2200] * 49 + [1800] * 49
    adf = flux.to_adf([(track, bits) if i == 1 else t for i, t in enumerate(tracks)], {1: zones})
    # Startspur als gewoehnliche Sektoren
    n = struct.unpack(">H", adf[10:12])[0]
    table, rest = bytearray(adf[12:12 + 12 * n]), adf[12 + 12 * n:]
    struct.pack_into(">HHII", table, 0, 0, 0, 5632, 5632 * 8)
    ram = run(exe, tmp_path, adf[:12] + bytes(table) + boot(code).ljust(5632, b"\0") + rest, 60)
    fast, count, slow = struct.unpack(">3I", ram[0x5000:0x500C])
    assert abs(count - ((bits - sync) // 8 - 500)) < 20
    assert 1.15 < slow / fast < 1.3                             # 2200 / 1800 = 1,22


def test_disk_dma_fills_buffer_gradually(exe, tmp_path):
    code = HEAD1 + ("337c9521007e 337c9500009e 337c82100096 337c0002009c 23fc0004000000dff020"
                    "337c90000024 337c90000024 4a7900040000 67f8 33f900041ffe00005000"
                    "08290001001f 67f8 33f900041ffe00005002 60fe")
    disk = ext_adf({0: (0, boot(code).ljust(5632, b"\0")), 1: (0x9521, b"\x55" * 0x2400)})
    ram = run(exe, tmp_path, disk, 60)
    assert ram[0x5000:0x5004].hex() == "00005555"               # erst leer, nach dem Ende voll


def test_copper_split_and_colour_position(exe, tmp_path):
    """BPL2MOD wird erst nach dem Abruf der Zeile verrechnet; Farbwechsel nach WAIT $xx3f treffen den Bildrand."""
    cop = [0x8E, 0x2C80, 0x90, 0xF4C1, 0x92, 0x30, 0x94, 0xD0, 0x102, 0, 0x104, 0, 0x108, 2, 0x10A, 2, 0x100, 0x2200,
           0x180, 0, 0x182, 0xF00, 0x184, 0xF00, 0x186, 0, 0xE0, 2, 0xE2, 0, 0xE4, 2, 0xE6, 0,
           0x2B3F, 0xFFFE, 0x180, 0x00F, 0x2BDF, 0xFFFE, 0x180, 0,
           0xCC01, 0xFF00, 0x102, 0, 0x100, 0x2200, 0x92, 0x38, 0x94, 0xD0, 0xE0, 2, 0xE2, 0x4000, 0xE4, 2, 0xE6, 0x4000,
           0xE8, 0, 0xEA, 0, 0xEC, 0, 0xEE, 0, 0x108, 0, 0x10A, 0, 0xFFFF, 0xFFFE]
    code = boot("41fa0200 43f900006000 303c03ff 22d8 51c8fffc 41f900020000 303c7fff 7201"      # Copperliste, dann Zufallsbilder
                "c2fc3619 5681 30c1 51c8fff6 23fc0000600000dff080 33c000dff088 33fc838000dff096 60fe")
    disk = bytearray(code.ljust(901120, b"\0"))
    at = 12 + 2 + 0x200
    disk[at:at + len(cop) * 2] = struct.pack(f">{len(cop)}H", *cop)
    (tmp_path / "b").mkdir()
    run(exe, tmp_path, bytes(disk), 30, "--shots", tmp_path / "b", "--every", 10)
    raw = sorted((tmp_path / "b").glob("*.ppm"))[-1].read_bytes()
    _, size, _, px = raw.split(b"\n", 3)
    w, h = map(int, size.split())
    rows = [px[y * w * 3:(y + 1) * w * 3] for y in range(h)]
    pixels = [[r[i:i + 3] for i in range(0, len(r), 3)] for r in rows]
    assert not any(p[0] > 200 and p[2] < 50 for r in pixels for p in r)          # beide Ebenen deckungsgleich
    bar = [[x for x, p in enumerate(r) if p[2] > 200] for r in pixels]
    bar = next(b for b in bar if b)
    assert (bar[0], bar[-1] + 1) == (62, 702)
