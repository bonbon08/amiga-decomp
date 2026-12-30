"""Mini-AmigaDOS der Laufzeit: Diskette mit Startdatei, Programm mit Relokation, Dateizugriff, Speicherstand."""
import os
import shutil
import struct
import subprocess

import pytest

from amidecomp import port
from mkadf import Builder

pytestmark = pytest.mark.skipif(not shutil.which("sdl2-config"), reason="SDL2 fehlt")
BOOT = bytes.fromhex("43fa00184eaeffa04a80670a20402068001670004e7570ff60fa") + b"dos.library\0"


@pytest.fixture(scope="module")
def exe(tmp_path_factory):
    p = tmp_path_factory.mktemp("bau") / "spiel"
    port.build(p, [])
    return p


def slot(name: str) -> int:
    h = len(name)
    for c in name.upper():
        h = h * 13 + ord(c) & 0x7FF
    return h % 72


def add(b: Builder, parent: int, name: str, data: bytes | None = None) -> int:
    return b.mkdir(parent, name, slot(name)) if data is None else b.file(parent, name, data, slot(name))


def hunk_program(code: bytes, data: bytes, fix: list[int]) -> bytes:
    """Code- und Datenteil; an den Stellen fix im Code steht ein Zeiger in den Datenteil."""
    code, data = (x + bytes(-len(x) % 4) for x in (code, data))
    head = struct.pack(">7I", 0x3F3, 0, 2, 0, 1, len(code) // 4, len(data) // 4)
    rel = struct.pack(">3I", 0x3EC, len(fix), 1) + struct.pack(f">{len(fix)}I", *fix) + bytes(4)
    return head + struct.pack(">2I", 0x3E9, len(code) // 4) + code + rel + struct.pack(">I", 0x3F2) \
        + struct.pack(">2I", 0x3EA, len(data) // 4) + data + struct.pack(">I", 0x3F2)


def disk(path, ffs: bool, script: bytes):
    data = b"dos.library\0" b"sub/inhalt\0" b"fehlt\0"
    code, fix = b"", []
    for part in ("2c780004 43f9", 0, "7000 4eaefdd8 2c40",              # OpenLibrary("dos.library")
                 "223c", 12, "243c000003ed 4eaeffe2 2800",              # Open("sub/inhalt")
                 "2204 243c00070000 263c00001000 4eaeffd6 23c000070ff0",  # Read
                 "2204 4eaeffdc",                                       # Close
                 "223c", 23, "243c000003ed 4eaeffe2 23c000070ff4",      # Open("fehlt")
                 "4eaeff7c 23c000070ff8",                               # IoErr
                 "52b900070ffc 60f8"):                                  # zaehlt endlos
        if isinstance(part, int):
            fix.append(len(code))
            code += struct.pack(">I", part)
        else:
            code += bytes.fromhex(part.replace(" ", ""))
    b = Builder(ffs)
    b.d[12:12 + len(BOOT)] = BOOT
    add(b, add(b, 880, "s"), "startup-sequence", script)
    add(b, 880, "Prog", hunk_program(code, data, fix))
    add(b, add(b, 880, "sub"), "inhalt", bytes(i * 7 & 0xFF for i in range(1500)))
    path.write_bytes(b.bytes())
    return path


def run(exe, *args):
    r = subprocess.run([str(exe), *map(str, args)], capture_output=True, text=True, timeout=60)
    assert r.returncode == 0, r.stderr


@pytest.mark.parametrize("ffs", [False, True])
def test_startup_sequence_runs_program(exe, tmp_path, ffs):
    d = disk(tmp_path / "a.adf", ffs, b"; Kommentar\nPROG\n")
    run(exe, d, "--frames", 120, "--dump", tmp_path / "ram")
    ram = (tmp_path / "ram").read_bytes()
    assert ram[0x70000:0x705DC] == bytes(i * 7 & 0xFF for i in range(1500))
    got, missing, err, count = struct.unpack(">4I", ram[0x70FF0:0x71000])
    assert (got, missing, err) == (1500, 0, 205) and count > 1000     # 205: Datei nicht gefunden


def test_state_with_dos(exe, tmp_path):
    d = disk(tmp_path / "a.adf", True, b"prog\n")
    run(exe, d, "--frames", 90, "--dump", tmp_path / "ganz")
    run(exe, d, "--frames", 60, "--save-state", tmp_path / "st")
    run(exe, d, "--frames", 30, "--load-state", tmp_path / "st", "--dump", tmp_path / "rest")
    assert (tmp_path / "ganz").read_bytes() == (tmp_path / "rest").read_bytes()


def test_user_copper_list(exe, tmp_path):
    """UCopperListInit, CWait, CMove, CBump: das Programm faerbt sein Bild ab Zeile 50 blau, ab 100 wieder schwarz."""
    view, vp, info, bm, ucl = 0x70000, 0x70100, 0x70200, 0x70300, 0x70400
    code, fix = bytes.fromhex("2c78000443f9"), [6]
    code += bytes(4) + bytes.fromhex("70004eaefdd82c40")                                     # OpenLibrary("graphics.library")

    def call(off: int, a0=None, a1=None, d0=None, d1=None) -> bytes:
        out = b""
        for op, v in ((0x207C, a0), (0x227C, a1), (0x203C, d0), (0x223C, d1)):
            out += struct.pack(">HI", op, v) if v is not None else b""
        return out + struct.pack(">Hh", 0x4EAE, off)

    def poke(size: int, at: int, v: int) -> bytes:
        return struct.pack(">HII", 0x23FC, v, at) if size == 4 else struct.pack(">HHI", 0x33FC, v, at)
    code += call(-360, a1=view) + call(-204, a0=vp) + poke(4, view, vp) + poke(4, vp + 36, info) + poke(4, info + 4, bm)
    code += poke(2, vp + 24, 320) + poke(2, vp + 26, 200) + poke(2, bm, 40) + poke(2, bm + 2, 200) + poke(2, bm + 4, 1) + poke(4, bm + 8, 0x60000)
    code += poke(4, ucl + 4, 0) + poke(4, vp + 20, ucl) + call(-594, a0=ucl, d0=20)
    for y, colour in ((50, 0x00F), (100, 0)):
        code += call(-378, a1=ucl, d0=y, d1=0) + call(-366, a1=ucl) + call(-372, a1=ucl, d0=0xDFF180, d1=colour) + call(-366, a1=ucl)
    code += call(-378, a1=ucl, d0=10000, d1=255) + call(-366, a1=ucl)
    code += call(-216, a0=view, a1=vp) + call(-210, a1=view) + call(-222, a1=view) + bytes.fromhex("60fe")
    b = Builder(True)
    b.d[12:12 + len(BOOT)] = BOOT
    add(b, add(b, 880, "s"), "startup-sequence", b"prog\n")
    add(b, 880, "prog", hunk_program(code, b"graphics.library\0", fix))
    (tmp_path / "a.adf").write_bytes(b.bytes())
    (tmp_path / "b").mkdir()
    run(exe, tmp_path / "a.adf", "--frames", 110, "--every", 100, "--shots", tmp_path / "b")
    _, size, _, px = sorted((tmp_path / "b").glob("*.ppm"))[-1].read_bytes().split(b"\n", 3)
    w, h = map(int, size.split())
    blue = [y for y in range(h) if px[(y * w + w // 2) * 3 + 2] > 200]
    assert len(blue) * 286 // h == 50 and blue == list(range(blue[0], blue[-1] + 1))


def test_files_persist(exe, tmp_path):
    """Schreiben, Umbenennen und Loeschen ueberdauern den Neustart; die Diskette selbst bleibt unveraendert."""
    names = b"dos.library\0", b"neu\0", b"Stand.sav\0", b"alt\0"
    at, data = {}, b""
    for n in names:
        at[n] = len(data)
        data += n
    data += bytes(len(data) % 2)
    text = len(data)
    data += b"GERETTET"
    code, fix = bytearray(), []

    def emit(h: str, ref: int | None = None):
        code.extend(bytes.fromhex(h))
        if ref is not None:
            fix.append(len(code))
            code.extend(struct.pack(">I", ref))

    emit("2c780004"); emit("43f9", at[names[0]]); emit("4eaefe68"); emit("2c40")            # OldOpenLibrary
    emit("223c", at[names[2]]); emit("243c000003ed4eaeffe2"); emit("4a806600")            # Open(Stand.sav, alt)
    skip = len(code) - 2
    code.extend(b"\0\0")
    skip = len(code) - 2
    emit("223c", at[names[1]]); emit("243c000003ee4eaeffe22e002207"); emit("243c", text); emit("76084eaeffd022074eaeffdc")   # neu schreiben
    emit("223c", at[names[1]]); emit("243c", at[names[2]]); emit("4eaeffb2")               # Rename
    emit("223c", at[names[3]]); emit("4eaeffb8")                                             # DeleteFile
    emit("70004e75")
    code[skip:skip + 2] = struct.pack(">H", len(code) - skip)
    emit("2e002207"); emit("243c00060000"); emit("76084eaeffd6")                             # zweiter Start: nach $60000 lesen
    emit("223c", at[names[3]]); emit("74fe4eaeffac23c000060010"); emit("70004e75")           # Lock(alt) muss fehlen
    b = Builder(True)
    b.d[12:12 + len(BOOT)] = BOOT
    s = add(b, 880, "s")
    add(b, s, "startup-sequence", b"prog\n")
    add(b, 880, "prog", hunk_program(bytes(code), data, fix))
    add(b, 880, "alt", b"weg damit")
    adf = tmp_path / "a.adf"
    adf.write_bytes(b.bytes())
    before = adf.read_bytes()
    env = {**os.environ, "XDG_DATA_HOME": str(tmp_path / "daten")}
    for i in range(2):
        r = subprocess.run([str(exe), str(adf), "--frames", "100", "--dump", str(tmp_path / f"{i}.ram")], env=env, capture_output=True, text=True)
        assert not r.returncode, r.stderr
    ram = (tmp_path / "1.ram").read_bytes()
    assert ram[0x60000:0x60008] == b"GERETTET"
    assert ram[0x60010:0x60014] == bytes(4)
    assert adf.read_bytes() == before


def program(tmp_path, code: bytes, data: bytes, fix: list[int], **files):
    b = Builder(True)
    b.d[12:12 + len(BOOT)] = BOOT
    add(b, add(b, 880, "s"), "startup-sequence", b"prog\n")
    add(b, 880, "prog", hunk_program(code, data, fix))
    for name, inhalt in files.items():
        add(b, 880, name, inhalt)
    (tmp_path / "a.adf").write_bytes(b.bytes())
    return tmp_path / "a.adf"


def open_lib(name_at: int, fix: list[int], code: bytes) -> bytes:
    fix.append(len(code) + 6)
    return code + bytes.fromhex("2c78000443f9") + struct.pack(">I", name_at) + bytes.fromhex("70004eaefdd82c40")


def test_bltclear_rows_and_close(exe, tmp_path):
    """BltClear zeilenweise nimmt nur 6 Bit Worte (sonst loescht Eye of the Beholder sich selbst); Close laesst d1 leer."""
    data, fix = b"dos.library\0graphics.library\0datei\0", []
    code = open_lib(0, fix, b"")
    fix.append(len(code) + 2)
    code += bytes.fromhex("223c") + struct.pack(">I", 29) + bytes.fromhex("243c000003ed4eaeffe2 2200 4eaeffdc 23c100070000".replace(" ", ""))
    code += bytes.fromhex("207c00060000 303c03ff 20fcffffffff 51c8fff8".replace(" ", ""))                 # 4096 Byte fuellen
    code = open_lib(12, fix, code)
    code += bytes.fromhex("227c00060000 203c0002e010 7202 4eaefed4 60fe".replace(" ", ""))
    run(exe, program(tmp_path, code, data, fix, datei=b"x"), "--frames", 60, "--dump", tmp_path / "ram")
    ram = (tmp_path / "ram").read_bytes()
    assert ram[0x70000:0x70004] == bytes(4)
    assert ram[0x60000:0x60020] == bytes(32) and ram[0x60020:0x61000] == b"\xff" * 0xFE0


def test_second_task_and_state(exe, tmp_path):
    """AddTask: der zweite Task kommt dran, waehrend der erste auf das Bild wartet, auch nach dem Laden eines Stands."""
    task, data, fix = 0x71000, b"graphics.library\0", []
    code = open_lib(0, fix, b"") + bytes.fromhex("2a4e")                                                # a5 = graphics
    for at, v in ((task + 54, 0x73000), (task + 58, 0x72000), (task + 62, 0x73000)):
        code += struct.pack(">HII", 0x23FC, v, at)
    code += bytes.fromhex("33fc0100") + struct.pack(">I", task + 8)                                       # ln_Type = Task, Pri 0
    code += bytes.fromhex("2c780004 227c00071000 45fa0016 97cb 4eaefee6 2c4d 52b900070000 4eaefef2 60f4".replace(" ", ""))
    code += bytes.fromhex("52b900070004 60f8".replace(" ", ""))                                         # der zweite zaehlt nur
    d = program(tmp_path, code, data, fix)
    run(exe, d, "--frames", 90, "--dump", tmp_path / "ganz")
    run(exe, d, "--frames", 60, "--save-state", tmp_path / "st")
    run(exe, d, "--frames", 30, "--load-state", tmp_path / "st", "--dump", tmp_path / "rest")
    ram = (tmp_path / "ganz").read_bytes()
    one, two = struct.unpack(">2I", ram[0x70000:0x70008])
    assert one > 30 and two > 1000
    assert ram == (tmp_path / "rest").read_bytes()


def test_skipped_copper_move_still_stops(exe, tmp_path):
    """Ein uebersprungener MOVE in ein gesperrtes Register haelt den Copper trotzdem an (Rainbow Islands)."""
    data, fix, cop = b"graphics.library\0", [], 0x70000
    words = [0x0180, 0x00F, 0x5001, 0xFFFE, 0x4001, 0xFFFF, 0x0020, 0, 0x0180, 0xF00, 0xFFFF, 0xFFFE]
    code = open_lib(0, fix, b"") + b"".join(struct.pack(">HHI", 0x33FC, w, cop + i * 2) for i, w in enumerate(words))
    code += struct.pack(">HII", 0x23FC, cop, 0xDFF080) + bytes.fromhex("33fc8380 00dff096 60fe".replace(" ", ""))
    d = program(tmp_path, code, data, fix)
    (tmp_path / "b").mkdir()
    run(exe, d, "--frames", 110, "--every", 100, "--shots", tmp_path / "b")
    _, size, _, px = sorted((tmp_path / "b").glob("*.ppm"))[-1].read_bytes().split(b"\n", 3)
    w, h = map(int, size.split())
    mid = [px[(y * w + w // 2) * 3:][:3] for y in (h // 4, h // 2, h - 20)]
    assert all(p[2] > 200 and p[0] < 50 for p in mid)


def test_initbitmap_uses_words(exe, tmp_path):
    """Breite und Hoehe sind Worte: Reste im oberen Halbregister duerfen nicht stoeren (Eye of the Beholder)."""
    data, fix = b"graphics.library\0", []
    code = open_lib(0, fix, b"") + bytes.fromhex("2c40 41f900070000 7005 223c00010010 243c00050010 4eaefe7a 60fe".replace(" ", ""))
    run(exe, program(tmp_path, code, data, fix), "--frames", 60, "--dump", tmp_path / "r")
    ram = (tmp_path / "r").read_bytes()
    assert struct.unpack(">HHBB", ram[0x70000:0x70006]) == (2, 16, 0, 5)


def test_softint_port(exe, tmp_path):
    """PutMsg an einen Port mit PA_SOFTINT ruft die Interruptroutine auf (Hanse)."""
    port_, irq, msg, fix = 0x70000, 0x70100, 0x70200, []
    code = b""
    for at, v in ((port_ + 20, port_ + 24), (port_ + 28, port_ + 20), (port_ + 16, irq), (irq + 14, 0x70300)):
        code += struct.pack(">HII", 0x23FC, v, at)
    code += struct.pack(">HHI", 0x33FC, 0x0100, port_ + 14)                    # mp_Flags = PA_SOFTINT
    code += bytes.fromhex("45fa001c 23ca") + struct.pack(">I", irq + 18) + bytes.fromhex("2c780004 41f9") + struct.pack(">I", port_)
    code += bytes.fromhex("43f9") + struct.pack(">I", msg) + bytes.fromhex("4eaefe92 60fe")
    at = code.index(bytes.fromhex("45fa001c"))
    code = code[:at + 2] + struct.pack(">H", len(code) - at - 2) + code[at + 4:] + bytes.fromhex("5291 4e75")     # addq.l #1,(a1); rts
    data, fix = b"x\0", []
    lead = open_lib(0, fix, b"")
    run(exe, program(tmp_path, lead + code, data, fix), "--frames", 60, "--dump", tmp_path / "r")
    assert struct.unpack(">I", (tmp_path / "r").read_bytes()[0x70300:0x70304])[0] == 1
