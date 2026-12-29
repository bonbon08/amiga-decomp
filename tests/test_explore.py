"""Einstieg an jeder Stelle, veraenderte Sprungweiten, Einzelschritte und das Finden nie gelaufenen Codes."""
import ctypes as C
import shutil
import struct
import subprocess
from pathlib import Path

import pytest

from amidecomp import explore, recomp
from test_recomp import SIZE, Cpu, build

pytestmark = pytest.mark.skipif(not shutil.which("gcc"), reason="gcc fehlt")


def machine(tmp_path, tr, code, base=0x1000):
    lib = build(tmp_path, tr.source())
    ram = (C.c_uint8 * SIZE).in_dll(lib, "ram")
    ram[base:base + len(code)] = code
    ram[0x8000:0x8004] = b"\0\0\x20\0"
    return lib, ram, C.c_uint64.in_dll(lib, "n_native"), C.c_uint64.in_dll(lib, "n_interp")


def go(lib, pc, **kw):
    c = Cpu(pc=pc, s=1, **kw)
    c.a[7] = 0x8000
    used = 0
    while c.pc != 0x2000:
        c.cyc = 1
        lib.cpu_run(C.byref(c))
        used += 1 - c.cyc
    return c, used


def test_every_instruction_is_an_entry(tmp_path):
    # moveq #1,d0  addq.l #2,d0  lsl.l #3,d0  move.l d0,d1  rts
    code = bytes.fromhex("7001" "5480" "e788" "2200" "4e75")
    tr = recomp.Translator()
    tr.add(recomp.from_analysis(code, 0x1000, range(0x1000, 0x100A, 2)))
    lib, _, native, interp = machine(tmp_path, tr, code)
    use = C.c_int.in_dll(lib, "use_translated")
    for start in range(0x1000, 0x100A, 2):
        got = []
        for mode in (0, 1):
            use.value = mode
            before = interp.value
            c, used = go(lib, start)
            got.append((c.d[0], c.d[1], used))
        assert got[0] == got[1], hex(start)          # auch die Takte: nur der Rest des Blocks zaehlt
        assert interp.value == before
    assert native.value == 5


def test_changed_branch_distance_is_read_at_run_time(tmp_path):
    # 1000: bra.w (Ziel veraenderlich)  1004: moveq #1,d0; rts  1008: moveq #2,d0; rts
    code = bytes.fromhex("60000002" "7001" "4e75" "7002" "4e75")
    lines = "".join(f"{a:x} {(b + bytes(10))[:10].hex()}\n" for a, b in (
        (0x1000, code), (0x1000, b"\x60\0\0\x06" + code[4:]), (0x1004, code[4:]), (0x1006, code[6:]), (0x1008, code[8:]), (0x100A, code[10:])))
    tr = recomp.Translator()
    for lay in recomp.load_trace(lines):
        tr.add(lay)
    lib, ram, _, interp = machine(tmp_path, tr, code)
    assert go(lib, 0x1000)[0].d[0] == 1
    ram[0x1003] = 6
    assert go(lib, 0x1000)[0].d[0] == 2
    assert interp.value == 0


def test_single_steps_get_their_own_piece():
    code = bytes.fromhex("7001" "7002" "4e75")
    lines = "".join(f"{0x1000 + i:x} {(code[i:] + bytes(10))[:10].hex()}\n" for i in (0, 2, 4))
    def pieces(text):
        tr = recomp.Translator()
        for lay in recomp.load_trace(text):
            tr.add(lay)
        return len(tr.chunks)
    assert pieces(lines) == 1 and pieces(lines + "* 1002\n") == 3


def test_finds_code_that_never_ran(tmp_path):
    ram = bytearray(0x2000)
    # gelaufen: tst.w d0; beq 1010; rts -- nie gelaufen: 1010 ruft 1020 auf; 1030 steht nur als Zeiger in einer Tabelle
    ram[0x1000:0x1006] = bytes.fromhex("4a40" "670c" "4e75")
    ram[0x1010:0x1016] = bytes.fromhex("6100000e" "4e75")
    ram[0x1020:0x1024] = bytes.fromhex("7005" "4e75")
    ram[0x1030:0x1034] = bytes.fromhex("7207" "4e75")
    ram[0x1040:0x1044] = struct.pack(">I", 0x1030)
    ram[0x1050:0x1054] = struct.pack(">I", 0x1031)   # ungerade: kein Code
    seen = "".join(f"{a:x} {bytes(ram[a:a + 10]).hex()}\n" for a in (0x1000, 0x1002, 0x1004))
    image = tmp_path / "x.ram"
    image.write_bytes(b"".join(struct.pack("<I", p) + ram[p * 256:p * 256 + 256] for p in range(0x0F, 0x12)) + b"\xff" * 4)
    found = {int(z.split()[0], 16) for z in explore.explore(seen, [image]).splitlines()}
    assert found == {0x1010, 0x1014, 0x1020, 0x1022, 0x1030, 0x1032}


def test_split_units_compile_to_the_same_program(tmp_path):
    from amidecomp import port
    code = bytes.fromhex("7001" "4e75" "7002" "4e75")
    tr = recomp.Translator()
    for at in (0x1000, 0x3000, 0x5000):
        tr.add(recomp.from_analysis(code, at, [at, at + 2, at + 4, at + 6]))
    units = tr.units(size=100)
    assert len(units) >= 3 and set(units) >= {"code.c", "code0.c", "code1.c"}
    assert len(port.compile_all(units, [])) == len(units)
