"""68000 nach C: Interpreter gegen Unicorn, uebersetzter Code gegen Interpreter."""
import collections
import ctypes as C
import os
import random
import shutil
import subprocess
import time
from pathlib import Path

import pytest

from amidecomp import m68k2c, port, recomp

RT = Path(m68k2c.__file__).parent / "runtime"
STUB = '''#include "cpu.h"
Cpu cpu; u32 hw_read(u32 a, int s) { return 0; } void hw_write(u32 a, u32 v, int s) {}
void hw_reset(Cpu *c) {} int hle_call(Cpu *c) { return 0; }
u32 *rm_shadow; int rm_blitting; void rm_clear(u32 a, int n) {}
'''
pytestmark = pytest.mark.skipif(not shutil.which("gcc"), reason="gcc fehlt")
SIZE = 0x100000


class Cpu(C.Structure):
    _fields_ = [("d", C.c_uint32 * 8), ("a", C.c_uint32 * 8), ("pc", C.c_uint32),
                *((k, C.c_uint8) for k in ("x", "n", "z", "v", "c", "s", "imask", "stopped")),
                ("usp", C.c_uint32), ("ssp", C.c_uint32), ("cyc", C.c_int32), ("debt", C.c_int32)]

    def ccr(self):
        return self.x << 4 | self.n << 3 | self.z << 2 | self.v << 1 | self.c


def build(path: Path, translated: str) -> C.CDLL:
    units = {"interp.c": m68k2c.interpreter_source(), "code.c": translated, "stub.c": STUB,
             **{n: (RT / n).read_text() for n in ("cpu.c", "recomp.c")}}
    lib = path / "lib.so"
    subprocess.run(["gcc", "-shared", "-o", str(lib), *map(str, port.compile_all(units, ["-fPIC"]))], check=True)
    dll = C.CDLL(str(lib))
    dll.recomp_init()
    return dll


@pytest.fixture(scope="module")
def lib(tmp_path_factory):
    return build(tmp_path_factory.mktemp("rt"), recomp.Translator().source())


def usable(op: int) -> str | None:
    """Text der Befehlsform, wenn sie ohne Sprung oder Sonderfall einzeln laufen kann."""
    x = m68k2c.Symbolic(op)
    try:
        m68k2c.emit(x)
    except m68k2c.Illegal:
        return None
    text = " ".join(x.out)
    if any(k in text for k in ("c->pc =", "exception(", "hw_reset", "PRIV", "set_sr", "get_sr(c));")):
        return None
    if op & 0xFFC0 in (0x40C0, 0x44C0) or op & 0xF1C0 == 0x4180:
        return None
    return text


def known(op: int, a7: bool) -> bool:
    """Undefinierte Ergebnisse oder nachweisliche Fehler von Unicorn/QEMU 5."""
    return (op & 0xF0C0 == 0x80C0                                  # DIV: N/Z bei Ueberlauf
            or op & 0xB1F0 == 0x8100 or op & 0xFFC0 == 0x4800      # BCD: eigener Test
            or op == 0x4E5F                                        # unlk a7
            or op & 0xF8C0 == 0xE0C0                               # Schieben im Speicher
            or op & 0xFFB8 == 0x48A0                               # movem mit eigenem Register
            or (a7 and op & 0xB1F8 == 0x9108 and op & 0xC0 == 0))  # addx.b/subx.b -(a7)


VALUES = [0, 1, 0x7F, 0x80, 0xFF, 0x7FFF, 0x8000, 0xFFFF, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF]


def test_interpreter_matches_unicorn(lib):
    U = pytest.importorskip("unicorn")
    K = pytest.importorskip("unicorn.m68k_const")
    rnd = random.Random(int(os.environ.get("FUZZ_SEED", 1)))
    ram = (C.c_uint8 * SIZE).in_dll(lib, "ram")
    libc = C.CDLL(None)
    libc.memcmp.argtypes = [C.c_void_p, C.c_void_p, C.c_size_t]
    other = (C.c_uint8 * (SIZE + 4096))()
    mem = C.addressof(other) + 4095 & ~4095
    base = C.addressof(ram)
    forms = {op: t for op in range(0x10000) if (t := usable(op))}
    ops = list(forms)
    D = [K.UC_M68K_REG_D0 + i for i in range(8)]
    A = [K.UC_M68K_REG_A0 + i for i in range(8)]
    bad, n, end, uc = collections.OrderedDict(), 0, time.time() + float(os.environ.get("FUZZ_SECS", 6)), None
    first = rnd.randbytes(SIZE)
    C.memmove(base, first, SIZE)
    C.memmove(mem, first, SIZE)
    while time.time() < end:
        if uc is None or n % 1500 == 0:
            uc = U.Uc(U.UC_ARCH_M68K, U.UC_MODE_BIG_ENDIAN)
            uc.ctl_set_cpu_model(K.UC_CPU_M68K_M68000)
            uc.mem_map_ptr(0, SIZE, U.UC_PROT_ALL, mem)
            pc = 0x80000
        pc += 32
        op = rnd.choice(ops)
        text = forms[op]
        words = [rnd.choice((rnd.randrange(0x40) * 2, rnd.getrandbits(16) & 0xF8FE)) for _ in range(4)]
        if "F32" in text:
            words = [rnd.randrange(2, 7), rnd.getrandbits(15) * 2] * 2
        size = 2 + 2 * text.count("F16(c)") + 4 * text.count("F32(c)")
        code = b"".join(w.to_bytes(2, "big") for w in [op, *words])[:size] + bytes.fromhex("40f9000f8000")
        c = Cpu(pc=pc, s=1, imask=7)
        ccr = rnd.randrange(32)
        c.x, c.n, c.z, c.v, c.c = (ccr >> k & 1 for k in (4, 3, 2, 1, 0))
        uc.reg_write(K.UC_M68K_REG_SR, 0x2700 | ccr)
        for i in range(8):
            c.d[i] = rnd.choice(VALUES) if rnd.random() < .4 else rnd.getrandbits(32) >> rnd.choice((0, 0, 16))
            c.a[i] = rnd.randrange(0x10000, 0x30000) * 2
            uc.reg_write(D[i], c.d[i])
            uc.reg_write(A[i], c.a[i])
        for m in (base, mem):
            C.memmove(m + pc, code, len(code))
        n += 1
        try:
            uc.emu_start(pc, pc + len(code))
        except U.UcError:  # Adressfehler ausserhalb des RAM, Division durch 0
            C.memmove(base, mem, SIZE)
            uc = None
            continue
        lib.interp_step(C.byref(c))
        diff = [f"{r}{i} {mine[i]:x} statt {v:x}" for r, mine, ids in (("d", c.d, D), ("a", c.a, A))
                for i in range(8) if (v := uc.reg_read(ids[i])) != mine[i]]
        if (f := other[mem - C.addressof(other) + 0xF8001] & 31) != c.ccr():
            diff.append(f"ccr {c.ccr():05b} statt {f:05b}")
        if c.pc != pc + size:
            diff.append("Laenge")
        C.memmove(base + 0xF8000, mem + 0xF8000, 2)
        if libc.memcmp(base, mem, SIZE):
            diff.append("Speicher")
            C.memmove(base, mem, SIZE)
        if diff and not known(op, 7 in (op & 7, op >> 9 & 7)):
            bad[f"{op:04x} {code[2:size].hex()} ccr={ccr:05b}"] = diff
    print(n, "Befehle geprueft")
    assert not bad, f"{len(bad)} von {n}: {list(bad.items())[:12]}"
    assert n > 5000


def bcd(v):
    return v // 10 << 4 | v % 10


def run(lib, code: str, c: Cpu, steps=1):
    ram = (C.c_uint8 * SIZE).in_dll(lib, "ram")
    raw = bytes.fromhex(code)
    ram[0x1000:0x1000 + len(raw)] = raw
    c.pc, c.s = 0x1000, 1
    for _ in range(steps):
        lib.interp_step(C.byref(c))
    return c


def test_bcd_all_values(lib):
    for x in (0, 1):
        for a in range(100):
            for b in range(100):
                c = Cpu(x=x, z=1)
                c.d[0], c.d[1] = bcd(a), bcd(b)
                run(lib, "c101", c)       # abcd d1,d0
                s = a + b + x
                assert (c.d[0], c.x, c.c, c.z) == (bcd(s % 100), s > 99, s > 99, s % 100 == 0)
                c = Cpu(x=x, z=1)
                c.d[0], c.d[1] = bcd(a), bcd(b)
                run(lib, "8101", c)       # sbcd d1,d0
                s = a - b - x
                assert (c.d[0], c.x, c.c, c.z) == (bcd(s % 100), s < 0, s < 0, s % 100 == 0)


def test_conditions_and_flow(lib):
    want = [
        lambda n, z, v, c: 1, lambda n, z, v, c: 0, lambda n, z, v, c: not c and not z, lambda n, z, v, c: c or z,
        lambda n, z, v, c: not c, lambda n, z, v, c: c, lambda n, z, v, c: not z, lambda n, z, v, c: z,
        lambda n, z, v, c: not v, lambda n, z, v, c: v, lambda n, z, v, c: not n, lambda n, z, v, c: n,
        lambda n, z, v, c: n == v, lambda n, z, v, c: n != v, lambda n, z, v, c: not z and n == v,
        lambda n, z, v, c: z or n != v]
    for cc in range(16):
        for f in range(16):
            n, z, v, k = (f >> i & 1 for i in (3, 2, 1, 0))
            t = bool(want[cc](n, z, v, k))
            c = run(lib, f"5{cc:x}c0", Cpu(n=n, z=z, v=v, c=k))
            assert c.d[0] == (0xFF if t else 0)
            if cc != 1:
                assert run(lib, f"6{cc:x}10", Cpu(n=n, z=z, v=v, c=k)).pc == (0x1012 if t else 0x1002)
                assert run(lib, f"6{cc:x}00fff0", Cpu(n=n, z=z, v=v, c=k)).pc == (0xFF2 if t else 0x1004)
            for count in (0, 5):
                c = Cpu(n=n, z=z, v=v, c=k)
                c.d[0] = 0x70000 | count
                run(lib, f"5{cc:x}c8fffc", c)
                assert (c.pc, c.d[0]) == ((0x1004, 0x70000 | count) if t else
                                          (0x1004, 0x7FFFF) if count == 0 else (0xFFE, 0x70004))
    c = Cpu()
    c.a[7], c.a[0] = 0x8000, 0x2000
    run(lib, "6106", c)
    assert c.pc == 0x1008 and c.a[7] == 0x7FFC
    run(lib, "4e75", c)
    assert (c.pc, c.a[7]) == (0x1002, 0x8000)
    assert run(lib, "4ed0", c).pc == 0x2000
    assert run(lib, "4ea80010", c).pc == 0x2010 and c.a[7] == 0x7FFC


def test_translation_matches_interpreter(tmp_path):
    """Zufaellige Befehlsfolgen: uebersetzt und interpretiert muss dasselbe herauskommen."""
    rnd = random.Random(7)
    forms = {op: t for op in range(0x10000) if (t := usable(op)) and "div" not in t}
    groups = collections.defaultdict(list)
    for op in forms:
        groups[op >> 6].append(op)
    keys, lay, starts, pc = list(groups), recomp.Layer(), [], 0x40000
    code = bytearray()
    while pc + len(code) < 0x46000:
        starts.append(pc + len(code))
        for _ in range(rnd.randrange(3, 12)):
            op = rnd.choice(groups[rnd.choice(keys)])
            t = forms[op]
            at = pc + len(code)
            lay.insns.add(at)
            w = [rnd.getrandbits(16) & 0xF8FE for _ in range(t.count("F16(c)"))]
            for _ in range(t.count("F32(c)")):
                w += [rnd.randrange(8, 14), rnd.getrandbits(15) * 2]
            if "F32" in t and "F16" in t:
                w = [9, 0x1234, 9, 0x1234][:len(w)]
            if w and rnd.random() < .1:
                lay.variable |= {at + 2, at + 3}
            code += b"".join(x.to_bytes(2, "big") for x in [op, *w])
        lay.insns.add(pc + len(code))
        code += b"\x4e\x75"
    lay.mem = dict(enumerate(code, pc))
    tr = recomp.Translator()
    tr.add(lay)
    assert tr.skipped == 0 and tr.count == len(lay.insns)
    lib = build(tmp_path, tr.source())
    ram = (C.c_uint8 * SIZE).in_dll(lib, "ram")
    use = C.c_int.in_dll(lib, "use_translated")
    native = C.c_uint64.in_dll(lib, "n_native")
    image = bytearray(rnd.randbytes(SIZE))
    image[pc:pc + len(code)] = code
    done = 0
    for s in starts:
        regs = [rnd.getrandbits(32) for _ in range(8)] + [rnd.randrange(0x40000, 0x70000) * 2 for _ in range(8)]
        ccr = [rnd.randrange(2) for _ in range(5)]
        got = []
        for mode in (0, 1):
            C.memmove(ram, bytes(image), SIZE)
            lib.recomp_flush()
            c = Cpu(pc=s, s=1, imask=7, cyc=1)
            c.d[:], c.a[:] = regs[:8], regs[8:]
            c.x, c.n, c.z, c.v, c.c = ccr
            ram[regs[15]:regs[15] + 4] = b"\0\xf8\0\0"
            use.value = mode
            for _ in range(200):
                if c.pc >= 0x80000 or c.pc < 0x40000:
                    break
                c.cyc, c.debt = 1, 0
                lib.cpu_run(C.byref(c))
            got.append((c.pc, list(c.d), list(c.a), c.ccr(), hash(bytes(ram))))
        # Folgen, die sich selbst oder ihre Ruecksprungadresse zerstoeren, laufen beliebig weiter
        if got[0][0] == 0xF80000:
            assert got[0] == got[1], hex(s)
            done += 1
    assert done > len(starts) * .5 and native.value >= done


def test_self_modifying_code_falls_back(tmp_path):
    # 1000: move.w #$7005,$1008   1008: moveq #1,d0   100a: rts
    code = bytes.fromhex("33fc700500001008" "7001" "4e75")
    lay = recomp.from_analysis(code, 0x1000, [0x1000, 0x1008, 0x100A])
    tr = recomp.Translator()
    tr.add(lay)
    lib = build(tmp_path, tr.source())
    ram = (C.c_uint8 * SIZE).in_dll(lib, "ram")
    ram[0x1000:0x100C] = code
    ram[0x8000:0x8004] = b"\0\0\x20\0"
    for want in (None, 5):  # zweiter Lauf: Stueck passt nicht mehr, Interpreter uebernimmt
        c = Cpu(pc=0x1000, s=1, cyc=1)
        c.a[7] = 0x8000
        while c.pc != 0x2000:
            c.cyc = 1
            lib.cpu_run(C.byref(c))
        if want:
            assert c.d[0] == want
    lines = "1008 7001" + "00" * 8 + "\n1008 7005" + "00" * 8 + "\n1000 33fc70050000100870" + "01\n1000 33fc70060000100870" + "05\n"
    layers = recomp.load_trace(lines)
    assert len(layers) == 2 and layers[0].variable == {0x1002 + 1}


@pytest.mark.skipif("TURRICAN_ADF" not in os.environ, reason="TURRICAN_ADF zeigt auf keine Diskette")
def test_translated_depacker_on_turrican(tmp_path):
    """Der nach C uebersetzte Entpacker muss alle Dateien wie der Emulator entpacken."""
    from amidecomp import turrican2 as t2
    disk = Path(os.environ["TURRICAN_ADF"]).read_bytes()
    files = t2.extract(disk)
    main = next(f for f in files if f.name == "MAIN").data
    packed = [f for f in files if f.status == "entpackt"]
    buf, stop, work = 0x30000, 0x2000, 0xF0000

    def depack(lib, raw, trace=False):
        ram = (C.c_uint8 * SIZE).in_dll(lib, "ram")
        total = int.from_bytes(raw[:4], "big")
        at = buf + total - len(raw)
        C.memset(ram, 0, SIZE)
        ram[t2.MAIN_BASE:t2.MAIN_BASE + 0x1400] = main[:0x1400]   # Bereich um den Entpacker
        ram[at:at + len(raw)] = raw
        ram[stop:stop + 2] = b"\x60\xfe"                       # bra.s auf sich selbst
        ram[0xEF000:0xEF004] = stop.to_bytes(4, "big")
        lib.recomp_flush()
        c = Cpu(pc=t2.DEPACK, s=1, imask=7)
        c.a[0], c.a[1], c.a[2], c.a[7] = at, buf, work, 0xEF000
        while c.pc != stop:
            c.cyc, c.debt = 100_000, 0
            lib.cpu_run(C.byref(c))
        return bytes(ram[buf:buf + total])

    raws = {f.name: disk[f.offset:f.offset + f.size] for f in packed}
    (tmp_path / "a").mkdir()
    (tmp_path / "b").mkdir()
    lib = build(tmp_path / "a", recomp.Translator().source())
    lib.trace_start()
    small = min(raws, key=lambda n: len(raws[n]))
    depack(lib, raws[small])
    lib.trace_save(str(tmp_path / "t.txt").encode())
    tr = recomp.Translator()
    for lay in recomp.load_trace((tmp_path / "t.txt").read_text()):
        tr.add(lay)
    lib = build(tmp_path / "b", tr.source())
    good = [f.name for f in packed if depack(lib, raws[f.name]) == f.data]
    native, interp = (C.c_uint64.in_dll(lib, n).value for n in ("n_native", "n_interp"))
    print(len(good), "Dateien gleich,", native, "uebersetzte Bloecke,", interp, "Interpreterschritte")
    assert good == [f.name for f in packed] and len(good) == 16


def test_pack_roundtrip(tmp_path):
    from PIL import Image

    from amidecomp import pack
    px = [(200, 10, 20, 255)] * 256
    px[0] = (0, 0, 0, 0)
    raw = b"".join(bytes((b, g, r, a)) for r, g, b, a in px)
    key = 0x1234567890ABCDEF
    (tmp_path / "d.bin").write_bytes(b"AMDP" + (1).to_bytes(4, "little") + key.to_bytes(8, "little")
                                     + (16).to_bytes(4, "little") * 2 + raw)
    assert pack.extract([tmp_path / "d.bin"], tmp_path / "orig") == 1
    img = Image.open(tmp_path / "orig" / f"{key:016x}.png")
    assert img.getpixel((5, 5)) == (200, 10, 20, 255) and img.getpixel((0, 0))[3] == 0
    assert pack.upscale(tmp_path / "orig", tmp_path / "hd") == 1
    assert pack.build(tmp_path / "orig", tmp_path / "hd", tmp_path / "p.bin") == (1, 4)
    data = (tmp_path / "p.bin").read_bytes()
    assert data[:4] == b"AMPK" and len(data) == 12 + 16 + 256 * 3 + 256 * 16 * 4
    assert data[12 + 16 + 256 * 3 + 3] == 0  # ungesehenes Pixel bleibt durchsichtig
    Image.new("RGBA", (30, 30)).save(tmp_path / "hd" / f"{key:016x}.png")
    with pytest.raises(pack.PackError):
        pack.build(tmp_path / "orig", tmp_path / "hd", tmp_path / "p.bin")
    with pytest.raises(pack.PackError):
        pack.read_dump(b"AMDP" + (1).to_bytes(4, "little") + b"kurz")


def test_settings_roundtrip(tmp_path):
    """Belegungen ueberleben Speichern und Laden, und keine Taste liegt doppelt."""
    if not shutil.which("sdl2-config"):
        pytest.skip("SDL2 fehlt")
    prog = tmp_path / "t.c"
    prog.write_text('''#include <assert.h>
#include "ui.h"
#include "profile.h"
u8 joy[4], mouse_x, mouse_y, mouse2_x, mouse2_y, mouse2_on; Game game = {.input = -1, .port1 = -1, .players = -1, .mouse = -1}; u64 disk_hash(void) { return 7; } void key_event(int c, int d) {} int net_state; void net_key(int c, int d) {} void net_stick(u8 s, u8 b) {}
int main(int n, char **v) {
    settings_load();
    if (n == 1) {
        assert(set.volume == 100 && set.key[A_FIRE][0].id == SDL_SCANCODE_LCTRL);
        bind_set(set.key, A_FIRE, 0, (Bind){B_KEY, SDL_SCANCODE_UP});
        set.volume = 30; set.aspect = ASPECT_16_10; snprintf(set.audio, sizeof set.audio, "Mein Geraet 2");
        settings_save();
    } else {
        assert(set.volume == 30 && set.aspect == ASPECT_16_10 && !strcmp(set.audio, "Mein Geraet 2"));
        assert(set.key[A_FIRE][0].id == SDL_SCANCODE_UP && set.key[A_UP][0].kind == B_NONE);
        keys_default();
        assert(set.key[A_UP][0].id == SDL_SCANCODE_UP);
    }
    return 0;
}''')
    flags = subprocess.run(["sdl2-config", "--cflags", "--libs"], capture_output=True, text=True, check=True).stdout.split()
    subprocess.run(["gcc", "-w", f"-I{RT}", "-include", "stdio.h", "-include", "string.h", str(prog), str(RT / "input.c"), str(RT / "platform.c"), "-o", str(tmp_path / "t"), *flags], check=True)
    env = {**os.environ, "XDG_CONFIG_HOME": str(tmp_path / "cfg")}
    for args in ([], ["2"]):
        subprocess.run([str(tmp_path / "t"), *args], check=True, env=env)


def test_embedded_files(tmp_path):
    """Eingebaute Dateien und Optionen stehen unveraendert im Programm."""
    from amidecomp import port
    data = bytes(range(256)) * 5
    (tmp_path / "d.bin").write_bytes(data)
    (tmp_path / "e.c").write_text(port._embed_source({'@/Spiel "ä".adf': tmp_path / "d.bin"}, ["--hd", "4"]) + '''
#include <stdio.h>
#include <string.h>
int main(void) {
    fwrite(embedded[0].data, 1, embedded[0].end - embedded[0].data, stdout);
    return strcmp(embedded[0].name, "@/Spiel \\"ä\\".adf") || embedded[1].name || strcmp(embedded_args[1], "4") || embedded_args[2];
}''')
    subprocess.run(["gcc", "-w", f"-I{RT}", str(tmp_path / "e.c"), "-o", str(tmp_path / "e")], check=True)
    assert subprocess.run([str(tmp_path / "e")], capture_output=True, check=True).stdout == data
