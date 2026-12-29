"""Rohabtastungen (SCP) und Laden mehrerer Disketten."""
import shutil
import struct
import subprocess

import pytest

from amidecomp import flux, port


def mfm(data: bytes, prev: int = 0) -> str:
    out = []
    for b in data:
        for i in range(7, -1, -1):
            bit = b >> i & 1
            out.append(f"{int(not prev and not bit)}{bit}")
            prev = bit
    return "".join(out)


def dos_bits(track: int, data: bytes) -> str:
    """AmigaDOS-Spur als MFM-Bits, unabhaengig von der Laufzeit geschrieben."""
    def split(d):                                       # ungerade, dann gerade Bits; Takte folgen spaeter
        n, v = len(d), int.from_bytes(d, "big")
        m = int.from_bytes(b"\x55" * n, "big")
        return (v >> 1 & m).to_bytes(n, "big") + (v & m).to_bytes(n, "big")

    def xor(d):
        x = 0
        for (v,) in struct.iter_unpack(">I", d):
            x ^= v
        return struct.pack(">I", x)

    bits = ""
    for s in range(11):
        head = split(bytes([0xFF, track, s, 11 - s])) + split(bytes(16))
        body = split(data[s * 512:s * 512 + 512])
        raw = head + split(xor(head)) + split(xor(body)) + body
        pure = "".join(f"{b:08b}"[1::2] for b in raw)            # nur Datenbits
        coded, prev = [], 1
        for c in pure:
            coded.append(f"{int(not prev and c == '0')}{c}")
            prev = int(c)
        bits += mfm(b"\0\0") + f"{0x44894489:032b}" + "".join(coded)
    return bits + mfm(bytes(350))


def scp(tracks: list[str], damage: int | None = None, speed=lambda t, i: 1.02) -> bytes:
    """Zwei Umdrehungen je Spur; in der ersten fehlt auf Wunsch ab `damage` ein Flusswechsel. speed: Zeit je Bit (Spur, Stelle)."""
    head = bytearray(b"SCP" + bytes([0, 4, 2, 0, len(tracks) - 1, 1, 0, 0, 0]) + bytes(4))
    table, body = [], b""
    for t, bits in enumerate(tracks):
        def times(skip):
            out, last = [], -1
            for i, c in enumerate(bits):
                if c == "1" and not (skip is not None and skip <= i < skip + 40):
                    out.append(round((i - last) * 80 * speed(t, i)))      # im Normalfall 2 % zu langsames Laufwerk
                    last = i
            return struct.pack(f">{len(out)}H", *out)
        table.append(16 + 168 * 4 + len(body))
        a, b = times(damage), times(None)
        body += b"TRK" + bytes([t]) + struct.pack("<6I", 0, len(a) // 2, 28, 0, len(b) // 2, 28 + len(a)) + a + b
    return bytes(head) + struct.pack("<168I", *table, *[0] * (168 - len(table))) + body


def test_flux_to_sectors(monkeypatch):
    monkeypatch.setattr(flux, "TRACKS", 2)
    data = bytes((i * 7 + i // 512) & 255 for i in range(11264))
    bits = [dos_bits(t, data[t * 5632:][:5632]) for t in range(2)]
    assert flux.convert(scp(bits)) == data
    assert flux.convert(scp(bits, damage=5000)) == data          # die saubere Umdrehung gewinnt


def test_protected_track_stays_raw(monkeypatch):
    monkeypatch.setattr(flux, "TRACKS", 2)
    data = bytes(5632)
    odd = f"{0x9521:016b}" + mfm(bytes(range(256)) * 20)
    out = flux.convert(scp([dos_bits(0, data), odd]))
    assert out[:12] == b"UAE-1ADF\0\0\0\2"
    kind0, len0, _ = struct.unpack_from(">2xHII", out, 12)
    kind1, len1, bits1 = struct.unpack_from(">2xHII", out, 24)
    assert (kind0, len0, kind1) == (0, 5632, 1)
    raw = out[36 + len0:]
    assert len(raw) == len1
    assert odd[20:4000] in f"{int.from_bytes(raw, 'big'):0{len1 * 8}b}"[:bits1]


def test_uneven_density_is_kept(monkeypatch):
    """Nur absichtliche Dichtewechsel landen im Anhang; eine gleichmaessige Schutzspur und Sektorspuren nicht."""
    monkeypatch.setattr(flux, "TRACKS", 3)
    odd = f"{0x9521:016b}" + mfm(bytes(range(256)) * 24)
    tracks = [dos_bits(0, bytes(5632)), odd, odd]
    assert b"DICHTE01" not in flux.convert(scp(tracks))
    out = flux.convert(scp(tracks, speed=lambda t, i: 1 if t < 2 else 0.95 if 20000 < i < 40000 else 1.05 if 50000 < i < 70000 else 1))
    t, n = struct.unpack_from(">HH", tail := out.split(b"DICHTE01")[1])
    v = struct.unpack_from(f">{n}H", tail, 4)
    assert (t, len(tail)) == (2, 4 + 2 * n) and abs(v[30] - 1900) < 15 and abs(v[60] - 2100) < 15 and abs(v[10] - 2000) < 15


@pytest.mark.parametrize("bad", [b"", b"SCP" + bytes(700), b"ABC" + bytes(2000)])
def test_broken_flux(bad):
    with pytest.raises(flux.FluxError):
        flux.convert(bad)


@pytest.mark.skipif(not shutil.which("sdl2-config"), reason="SDL2 fehlt")
def test_disk_swap(tmp_path):
    """Wechsel in DF0: das Spiel sieht CHNG und liest danach die andere Diskette, auch aus einer bitgenauen Spur."""
    # DF0 mit Motor waehlen, einen Schritt nach aussen; dann immer wieder Spur 0 ab $4489 nach $20000 lesen, Zustand sichern
    start = bytes.fromhex(
        "33fc821000dff096 33fc7fff00dff09e 33fc950000dff09e 33fc448900dff07e"
        "13fc007f00bfd100 13fc007700bfd100 13fc007600bfd100 13fc007700bfd100".replace(" ", ""))
    loop = bytes.fromhex(
        "33fc000200dff09c 23fc0002000000dff020 33fc990000dff024 33fc990000dff024"
        "0839000100dff01f 67f6 33fc400000dff024 13f900bfe00100006100".replace(" ", ""))
    code = start + loop + bytes([0x60, 256 - len(loop) - 2])
    disks = []
    for n, mark in enumerate((b"\x11" * 512, b"\x22" * 512)):
        d = bytearray((b"DOS\0" + bytes(8) + code).ljust(901120, b"\0"))
        d[2 * 512:3 * 512] = mark
        disks.append(d)
    a = tmp_path / "a.adf"
    a.write_bytes(disks[0])
    b = tmp_path / "b.adf"
    raw = dos_bits(0, bytes(disks[1][:5632]))
    raw = raw[1005:] + raw[:1005]                                 # Marken liegen nicht auf Wortgrenzen
    track = int(raw.ljust(-(-len(raw) // 16) * 16, "0"), 2).to_bytes(-(-len(raw) // 16) * 2, "big")
    b.write_bytes(b"UAE-1ADF" + struct.pack(">HH", 0, 1) + struct.pack(">HHII", 0, 1, len(track), len(raw)) + track)
    script = tmp_path / "in.txt"
    script.write_text("50 disk 2 0\n")
    exe = tmp_path / "spiel"
    port.build(exe, [])
    seen = []
    for frames in (40, 100):
        subprocess.run([str(exe), str(a), str(b), "--frames", str(frames), "--input", str(script), "--dump", str(tmp_path / "ram")],
                       check=True, capture_output=True)
        ram = (tmp_path / "ram").read_bytes()
        got, at = {}, 0x20000
        while (at := ram.find(b"\x44\x89", at, 0x22200)) >= 0:
            at += 2
            if ram[at:at + 2] != b"\x44\x89" and at + 1080 <= 0x23200:
                info = flux._merge(ram[at:at + 4], ram[at + 4:at + 8])
                got[info[2]] = flux._merge(ram[at + 56:at + 568], ram[at + 568:at + 1080])
        seen.append(got.get(2, b"")[:4])
        assert bool(ram[0x6100] & 4) is (frames == 40)            # nach dem Wechsel meldet das Laufwerk CHNG
    assert seen == [b"\x11" * 4, b"\x22" * 4]
