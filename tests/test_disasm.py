import struct

import pytest

from amidecomp import disasm, hunk
from amidecomp.hardware import lvo_name, register_name


def L(*v):
    return struct.pack(f">{len(v)}I", *(x & 0xFFFFFFFF for x in v))


def pad(b):
    return b + bytes(-len(b) % 4)


def exe(code, data=b"", relocs=(), bss=0, symbols=()):
    """relocs: (Offset im Code, Zielhunk)"""
    code, data = pad(code), pad(data)
    out = L(0x3F3, 0, 3, 0, 2, len(code) // 4, len(data) // 4 | 1 << 30, bss)
    out += L(0x3E9, len(code) // 4) + code
    for off, target in relocs:
        out += L(0x3EC, 1, target, off, 0)
    if symbols:
        out += L(0x3F0)
        for off, name in symbols:
            n = pad(name.encode())
            out += L(len(n) // 4) + n + L(off)
        out += L(0)
    return out + L(0x3F2, 0x3EA, len(data) // 4) + data + L(0x3F2, 0x3EB, bss, 0x3F2)


def h(s):
    return bytes.fromhex(s.replace(" ", ""))


def run(code, **kw):
    p = hunk.load(exe(h(code), **kw))
    return p, disasm.analyze(p)


def test_hunk_load_and_reloc():
    p = hunk.load(exe(h("41f9 00000002 4e75"), b"\0\0hallo\0", [(2, 1)], bss=4, symbols=[(0, "main")]))
    assert [(s.kind, s.memory, len(s.data)) for s in p.segments] == [("CODE", "", 8), ("DATA", "CHIP", 8), ("BSS", "", 16)]
    assert p.u32(p.segments[0].base + 2) == p.segments[1].base + 2
    assert p.symbols == {p.segments[0].base: "main"}


def test_truncated():
    data = exe(h("4e75"))
    for n in range(4, 36, 4):
        with pytest.raises(hunk.HunkError):
            hunk.load(data[:n])


def test_library_tracking():
    # move.l 4.w,a6; lea dos(pc),a1; jsr OpenLibrary; move.l d0,var; move.l var,a6; jsr Output; rts
    code = "2c78 0004 43fa 0018 4eae fdd8 23c0 00000000 2c79 00000000 4eae ffc4 4e75" + "646f732e6c69627261727900"
    p, a = run(code, bss=1, relocs=[(14, 2), (20, 2)])
    assert (a.named_calls, a.os_calls) == (2, 2)
    text = disasm.listing(a)
    assert "exec/OpenLibrary(a1:libName, d0:version)" in text and "dos/Output()" in text
    assert "move.l\td0,DosBase" in text and '"dos.library",0' in text


def test_pc_relative_after_extra_word():
    # Capstone rechnet hier ohne Korrektur um zwei Bytes falsch
    p, a = run("083a 0001 0006 4cfa 0003 0002 4e75 1234 5678")
    b = p.entries[0]
    assert a.insns[b].pcref == b + 4 + 6
    assert a.insns[b + 6].pcref == b + 10 + 2


def test_word_jump_table():
    # move.w tab(pc,d0.w),d0; jmp base(pc,d0.w); tab: 2 Offsets; a: rts; b: nop, rts
    p, a = run("303b 0006 4efb 0002 0004 0006 4e75 4e71 4e75")
    b = p.entries[0]
    assert a.tables == {b + 8: (b + 8, 2)}
    assert {b + 12, b + 14, b + 16} <= set(a.insns)
    assert "dc.w\tloc_1000c-" in disasm.listing(a)


def test_data_is_not_code():
    p, a = run("4e75 ffff ffff 4afc")
    assert list(a.insns) == [p.entries[0]]


def test_listing_covers_every_byte():
    code = "6004 1122 3344 4eb9 00000000 4e75 41 42 43"
    p, a = run(code, relocs=[(8, 0)], bss=2)
    addrs = [int(l.rsplit("; ", 1)[1].split()[0], 16) for l in disasm.listing(a).splitlines()
             if l.startswith("\t") and "SECTION" not in l]
    assert addrs == sorted(set(addrs)) and addrs[0] == p.entries[0]


def test_names():
    assert register_name(0xDFF180) == "COLOR00"
    assert register_name(0xDFF09A) == "INTENA" and register_name(0xDFF058) == "BLTSIZE"
    assert register_name(0xDFF0E0) == "BPL1PTH" and register_name(0xDFF07E) == "DSKSYNC"
    assert register_name(0xDFF096) == "DMACON" and register_name(0xDFF080) == "COP1LCH"
    assert register_name(0xDFF040) == "BLTCON0" and register_name(0xDFF066) == "BLTDMOD"
    assert register_name(0xDFF036) == "JOYTEST" and register_name(0xDFF024) == "DSKLEN"
    assert register_name(0xBFE001) == "CIAA_PRA" and register_name(0xBFD100) == "CIAB_PRB"
    assert lvo_name("exec.library", 552)[0] == "OpenLibrary"
    assert lvo_name("dos.library", 30)[0] == "Open"
    assert lvo_name("graphics.library", 270)[0] == "WaitTOF"


def test_bcpl_entries():
    # Laenge, rts bei 4, rts bei 8, dann 0, (1, 4), (7, 8), hoechste Nummer 9
    seg = L(10) + h("4e754e71 4e754e71") + L(0, 0, 1, 4, 7, 8, 9)
    p, a = run(seg.hex())
    b = p.entries[0]
    assert a.bcpl and a.labels[b + 4] == "bcpl_start" and a.labels[b + 8] == "bcpl_global_7"


def test_small_data_base_from_startup():
    # start: lea daten,a4; bsr f; lea 0(pc),a4; rts    f: move.l 4(a4),d0; rts
    p, a = run("49f9 00000000 6106 49fa 0000 4e75 202c 0004 4e75", data=bytes(4) + b"hallo\0", relocs=[(2, 1)])
    assert a.a4 == p.segments[1].base
    assert a.comments[p.entries[0] + 14] == '"hallo"'


def test_branch_table_and_zero_fill():
    # rts; zwei bra.w-Eintraege (nicht direkt erreichbar); Ziele: nop, rts / Leerraum
    p, a = run("4e75 0000 6000 0006 6000 0008 4e71 4e75 0000 0000 0000 0000")
    b = p.entries[0]
    assert {b + 4, b + 12, b + 14} <= set(a.insns)
    assert not any(x >= b + 16 for x in a.insns) and b + 8 not in a.insns
