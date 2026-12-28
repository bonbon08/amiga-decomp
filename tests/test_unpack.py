import struct

import pytest

from amidecomp import turrican2, unpack


def pp20(parts, size):
    """Baut einen PP20-Strom aus (Wert, Bitzahl)-Feldern in Lesereihenfolge."""
    bits = "".join(f"{v:0{n}b}" for v, n in parts)
    skip = -len(bits) % 32
    bits = "0" * skip + bits
    # Der Entpacker liest Langworte von hinten, Bits ab dem niedrigsten
    words = [int(bits[i:i + 32][::-1], 2) for i in range(0, len(bits), 32)]
    return b"PP20\x09\x0a\x0b\x0b" + b"".join(struct.pack(">I", w) for w in reversed(words)) \
        + size.to_bytes(3, "big") + bytes([skip])


def test_powerpacker_literals_and_copy():
    # Literale "cba" (rueckwaerts), dann 4 Bytes mit Abstand 3 kopieren
    lit = [(0, 1), (2, 2)] + [(ord(c), 8) for c in "cba"]
    data = pp20(lit + [(2, 2), (2, 11)], 7)
    assert unpack.unpack(data) == (b"cabcabc", ["PowerPacker"])


def test_powerpacker_damaged():
    data = pp20([(0, 1), (2, 2)] + [(1, 8)] * 3, 40)
    with pytest.raises(unpack.UnpackError):
        unpack.unpack_powerpacker(data)
    with pytest.raises(unpack.UnpackError, match="Passwort"):
        unpack.unpack(b"PX20" + bytes(20))


def imp(payload, literals, extra=b""):
    """Nur Literale: 12 Kopfbytes sind umsortiert, Daten werden von hinten gelesen."""
    s = payload[::1]
    end = len(s)
    assert end >= 12 and end % 2 == 0
    d = b"IMP!" + struct.pack(">II", len(s), end) + s[12:] + s[8:12] + s[4:8] + s[0:4]
    d += struct.pack(">I", literals) + b"\x80\x80" + bytes(28)
    return d + struct.pack(">I", 7 + sum(struct.unpack(f">{len(d) // 2}H", d)))


def test_imploder_literals_and_checksum():
    text = b"Hallo Amiga, hier ist Text"
    data = imp(text, len(text))
    assert unpack.unpack(data) == (text, ["Imploder"])
    bad = data[:20] + bytes([data[20] ^ 1]) + data[21:]
    with pytest.raises(unpack.UnpackError, match="Pruefsumme"):
        unpack.unpack(bad)


def test_other_data_untouched():
    for d in (b"", b"PP20", b"PARA Text, keine Imploder-Datei, nur ein Skript mit Text", bytes(100)):
        assert unpack.unpack(d) == (d, [])


def test_emulator_call():
    emu = pytest.importorskip("amidecomp.emu")
    pytest.importorskip("unicorn")
    # move.b (a0)+,(a1)+ ; subq.w #1,d0 ; bne ; rts
    m = emu.call({0x1000: bytes.fromhex("12d8534066fa4e75"), 0x2000: b"abc"}, 0x1000,
                 {"a0": 0x2000, "a1": 0x3000, "d0": 3})
    assert m.read(0x3000, 3) == b"abc"
    with pytest.raises(emu.EmuError):
        emu.call({0x1000: bytes.fromhex("60fe")}, 0x1000, {}, max_seconds=0.2)


def test_turrican_not_detected():
    assert not turrican2.detect(bytes(901_120))
