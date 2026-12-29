"""AGA-Bauvariante: 68020-Befehle gegen Unicorn, Palette, Speicherverwaltung."""
import ctypes as C
import random
import shutil
import subprocess
import zlib
from pathlib import Path

import pytest

from amidecomp import m68k2c, port, recomp
from tests.test_recomp import RT, STUB, VALUES, Cpu

pytestmark = pytest.mark.skipif(not shutil.which("gcc"), reason="gcc fehlt")


@pytest.fixture(scope="module")
def lib(tmp_path_factory):
    units = {"interp.c": m68k2c.interpreter_source(), "code.c": recomp.Translator().source(), "stub.c": STUB,
             **{n: (RT / n).read_text() for n in ("cpu.c", "cpu020.c", "recomp.c")}}
    out = tmp_path_factory.mktemp("aga") / "lib.so"
    subprocess.run(["gcc", "-shared", "-o", str(out), *map(str, port.compile_all(units, ["-fPIC", "-DAGA=1"]))], check=True)
    return C.CDLL(str(out))


def candidate(rnd: random.Random) -> tuple[str, bytes]:
    w = lambda *v: b"".join((x & 0xFFFF).to_bytes(2, "big") for x in v)
    reg, dn, dm = rnd.randrange(7), rnd.randrange(8), rnd.randrange(8)
    kind = rnd.choice(["muldiv", "feld", "feldmem", "extb", "tst", "cmppc", "index", "lang", "linkl", "bcc"])
    if kind == "muldiv":
        div, signed, wide = rnd.random() < .5, rnd.getrandbits(1), rnd.random() < .3
        other = rnd.choice([r for r in range(8) if r != dn])
        return ("div" if div else "mul"), w((0x4C40 if div else 0x4C00) | dm, dn << 12 | signed << 11 | (0x400 if wide else 0) | (other if wide or div else dn))
    if kind in ("feld", "feldmem"):
        t = rnd.randrange(8)
        ext = dn << 12 | rnd.choice([rnd.randrange(32) << 6, 0x800 | rnd.randrange(8) << 6]) | rnd.choice([rnd.randrange(32), 0x20 | rnd.randrange(8)])
        if kind == "feld":
            return f"bf{t}", w(0xE8C0 | t << 8 | dm, ext)
        return f"bfm{t}", w(0xE8C0 | t << 8 | 0x10 | reg, ext & ~0x800)
    if kind == "extb":
        return kind, w(0x49C0 | dn)
    if kind == "tst":
        return kind, w(rnd.choice([0x4A48, 0x4A88]) | reg)
    if kind == "cmppc":
        return kind, w(*rnd.choice([(0x0C3A, rnd.getrandbits(8), 0x20), (0x0C7A, rnd.getrandbits(16), 0x20), (0x0CBA, rnd.getrandbits(16), rnd.getrandbits(16), 0x20)]))
    if kind == "index":        # move.l (d8,An,Dn*scale),Dm
        return kind, w(0x2030 | dm << 9 | reg, dn << 12 | rnd.randrange(4) << 9 | rnd.randrange(256))
    if kind == "lang":         # langes Erweiterungswort ohne Speicherindirektion, mit Wort- oder Langabstand
        size = rnd.choice([1, 2, 3])
        extra = [] if size == 1 else [rnd.getrandbits(14)] if size == 2 else [0, rnd.getrandbits(15)]
        return kind, w(0x41F0 | reg | rnd.randrange(7) << 9, dn << 12 | rnd.randrange(16) << 8 | 0x100 | rnd.choice([0, 0x40]) | size << 4, *extra)
    if kind == "linkl":
        return kind, w(0x4808 | reg, 0xFFFF, -rnd.randrange(1, 200) * 2)
    return "bcc", w(0x60FF | rnd.choice([0, *range(2, 16)]) << 8, 0, 6) + bytes.fromhex("7e01")      # springt ueber moveq #1,d7


def test_68020_matches_unicorn(lib):
    U = pytest.importorskip("unicorn")
    K = pytest.importorskip("unicorn.m68k_const")
    rnd, size = random.Random(3), 0x100000
    ram = (C.c_uint8 * size).in_dll(lib, "ram")
    first = rnd.randbytes(size)
    C.memmove(ram, first, size)
    D = [K.UC_M68K_REG_D0 + i for i in range(8)]
    A = [K.UC_M68K_REG_A0 + i for i in range(8)]
    bad, done, pc = {}, {}, 0x80000
    for n in range(30000):
        if n % 1000 == 0:                               # Unicorn regelmaessig frisch anlegen
            uc = U.Uc(U.UC_ARCH_M68K, U.UC_MODE_BIG_ENDIAN)
            uc.ctl_set_cpu_model(K.UC_CPU_M68K_M68020)
            uc.mem_map(0, size)
            uc.mem_write(0, bytes(ram))
        pc = pc + 64 if pc < 0xF0000 else 0x80000
        name, code = candidate(rnd)
        c = Cpu(pc=pc, s=1, imask=7)
        ccr = rnd.randrange(32)
        c.x, c.n, c.z, c.v, c.c = (ccr >> k & 1 for k in (4, 3, 2, 1, 0))
        uc.reg_write(K.UC_M68K_REG_SR, 0x2700 | ccr)
        for i in range(8):
            c.d[i] = rnd.choice(VALUES) if rnd.random() < .3 else rnd.getrandbits(32) >> rnd.choice((0, 8, 18, 24))
            if name in ("index", "lang"):
                c.d[i] = rnd.randrange(0x4000)
            c.a[i] = rnd.randrange(0x10000, 0x30000) * 2
            uc.reg_write(D[i], c.d[i])
            uc.reg_write(A[i], c.a[i])
        if name == "div" and c.d[code[1] & 7] in (0, 0xFFFFFFFF):       # durch -1 stuerzt Unicorn ab, siehe unten
            continue
        old = {i: c.d[i] for i in range(8)}
        block = code + bytes.fromhex("40f9000f8000")     # move sr,$f8000
        C.memmove(C.addressof(ram) + pc, block, len(block))
        uc.mem_write(pc, block)
        uc.emu_start(pc, pc + len(block))
        while c.pc < pc + len(code):
            lib.interp_step(C.byref(c))
        want = [uc.reg_read(r) for r in D + A]
        sr = uc.mem_read(0xF8001, 1)[0] & 31
        ram[0xF8000:0xF8002] = list(uc.mem_read(0xF8000, 2))
        mine, mask = [*c.d, *c.a], 31
        if name == "div" and c.v:                       # Ueberlauf: N und Z sind undefiniert
            mask = 0b10011
        done[name] = done.get(name, 0) + 1
        if mine != want or (sr ^ c.ccr()) & mask:
            bad.setdefault(name, []).append((code.hex(), old, [f"{i}:{m:x}/{v:x}" for i, (m, v) in enumerate(zip(mine, want)) if m != v], f"{c.ccr():05b}/{sr:05b}"))
    assert bytes(ram) == bytes(uc.mem_read(0, size)) or bad
    assert not bad, {k: (len(v), v[0]) for k, v in bad.items()}
    assert len(done) >= 20


def test_normal_build_rejects_68020(tmp_path):
    """Die OCS-Variante bleibt ein 68000."""
    units = {"interp.c": m68k2c.interpreter_source(), "code.c": recomp.Translator().source(), "stub.c": STUB,
             **{n: (RT / n).read_text() for n in ("cpu.c", "cpu020.c", "recomp.c")}}
    out = tmp_path / "lib.so"
    subprocess.run(["gcc", "-shared", "-o", str(out), *map(str, port.compile_all(units, ["-fPIC"]))], check=True)
    dll = C.CDLL(str(out))
    ram = (C.c_uint8 * 0x100000).in_dll(dll, "ram")
    ram[0x1000:0x1002] = list(bytes.fromhex("49c0"))
    ram[16:20] = list((0x2000).to_bytes(4, "big"))
    c = Cpu(pc=0x1000, s=1)
    c.a[7] = 0x8000
    dll.interp_step(C.byref(c))
    assert c.pc == 0x2000


def test_divide_by_minus_one(lib):
    ram = (C.c_uint8 * 0x100000).in_dll(lib, "ram")
    for a, q, v in ((100, -100, 0), (0x80000000, 0x80000000, 1), (0xFFFFFFF6, 10, 0)):
        c = Cpu(pc=0x1000, s=1)
        ram[0x1000:0x1004] = list(bytes.fromhex("4c410800"))    # divs.l d1,d0
        c.d[0], c.d[1] = a, 0xFFFFFFFF
        lib.interp_step(C.byref(c))
        assert (c.d[0], c.v, c.pc) == (q & 0xFFFFFFFF, v, 0x1004)


@pytest.mark.skipif(not shutil.which("sdl2-config"), reason="SDL2 fehlt")
def test_palette_and_extra_drive(tmp_path):
    """24-Bit-Farbe ueber BPLCON3.LOCT; DF1 meldet sich bei stehendem Motor, DF2 ohne Diskette nicht."""
    code = bytes.fromhex(
        "33fc000000dff106 33fc0a5000dff180 33fc020000dff106 33fc030700dff180"      # Farbe 0 = $a35007
        "13fc00ff00bfd100 13fc00ef00bfd100 13f900bfe00100006100"                    # DF1 waehlen, CIA-A lesen
        "13fc00ff00bfd100 13fc00df00bfd100 13f900bfe00100006101 60fe".replace(" ", ""))
    disk = tmp_path / "a.adf"
    disk.write_bytes((b"DOS\0" + bytes(8) + code).ljust(901120, b"\0"))
    exe = tmp_path / "spiel"
    port.build(exe, [], aga=True)
    subprocess.run([str(exe), str(disk), str(disk), "--frames", "4", "--every", "3", "--shots", str(tmp_path), "--dump", str(tmp_path / "ram")],
                   check=True, capture_output=True)
    ram = (tmp_path / "ram").read_bytes()
    assert not ram[0x6100] & 32 and ram[0x6101] & 32
    assert (tmp_path / "000003.ppm").read_bytes()[-3:] == bytes.fromhex("a35007")


def test_translated_68020_matches_interpreter(tmp_path):
    """Dieselben Befehlsformen uebersetzt und interpretiert, samt Taktzahl."""
    rnd = random.Random(9)
    lay, places, at = recomp.Layer(aga=True), [], 0x40000
    for _ in range(1500):
        name, code = candidate(rnd)
        full = code + b"\x4e\x71\x4e\x75"
        lay.mem.update(enumerate(full, at))
        lay.insns |= {at, at + len(code) - (2 if name == "bcc" else 0), at + len(code), at + len(code) + 2}
        places.append((name, at, full))
        at += len(full)
    tr = recomp.Translator()
    tr.add(lay)
    assert tr.skipped == 0
    units = {"interp.c": m68k2c.interpreter_source(), "code.c": tr.source(), "stub.c": STUB, **{n: (RT / n).read_text() for n in ("cpu.c", "cpu020.c", "recomp.c")}}
    out = tmp_path / "lib.so"
    subprocess.run(["gcc", "-shared", "-o", str(out), *map(str, port.compile_all(units, ["-fPIC", "-DAGA=1"]))], check=True)
    dll = C.CDLL(str(out))
    dll.recomp_init()
    ram, use = (C.c_uint8 * 0xA00000).in_dll(dll, "ram"), C.c_int.in_dll(dll, "use_translated")
    native = C.c_uint64.in_dll(dll, "n_native")
    image = rnd.randbytes(0x100000)
    data = memoryview(ram)[0x100000:0x200000]
    for _, pc, code in places:
        C.memmove(C.addressof(ram) + pc, code, len(code))
    dll.recomp_flush()
    for name, pc, code in places:
        regs = [rnd.choice(VALUES) if rnd.random() < .3 else rnd.getrandbits(32) >> rnd.choice((0, 8, 18, 24)) for _ in range(8)]
        if name in ("index", "lang"):
            regs = [r & 0xFFFF for r in regs]
        addrs, ccr, got = [rnd.randrange(0x80000, 0x90000) * 2 for _ in range(8)], [rnd.randrange(2) for _ in range(5)], []
        for mode in (0, 1):
            C.memmove(C.addressof(ram) + 0x100000, image, 0x100000)
            c = Cpu(pc=pc, s=1, imask=7)
            c.d[:], c.a[:] = regs, addrs
            c.a[7] = 0x1F0000
            ram[0x1F0000:0x1F0004] = b"\0\x20\0\0"
            c.x, c.n, c.z, c.v, c.c = ccr
            use.value, used = mode, 0
            for _ in range(12):
                if c.pc in (0x200000, 0) or c.pc > 0x90000:
                    break
                c.cyc, c.debt = 1, 0
                dll.cpu_run(C.byref(c))
                used += 1 - c.cyc
            got.append((c.pc, list(c.d), list(c.a), c.ccr(), used, zlib.crc32(data)))
        assert got[0] == got[1], (name, code.hex())
    assert native.value > len(places)
