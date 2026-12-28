import os
import struct
import subprocess
import wave
from pathlib import Path

import pytest

from amidecomp import port, sound, turrican2

ADF = os.environ.get("TURRICAN_ADF")


def make_mod() -> bytes:
    head = b"Testlied".ljust(20, b"\0")
    head += struct.pack(">22sHBBHH", b"Bass 1", 50, 0, 64, 0, 1) + struct.pack(">22sHBBHH", b"", 0, 0, 0, 0, 1) * 30
    head += bytes([2, 127, 0, 1]) + bytes(126) + b"M.K."
    return head + bytes(2 * 1024) + bytes(range(100))


def test_mod_inside_other_data(tmp_path):
    mod = make_mod()
    found = sound.scan(b"\1" * 333 + mod + b"\2" * 77)
    assert [(f.kind, f.offset, f.title) for f in found] == [("mod", 333, "Testlied")]
    assert found[0].files[".mod"] == mod
    assert sound.save(found[0], tmp_path / "x") == 1
    with wave.open(str(tmp_path / "x_samples" / "01_Bass_1.wav")) as w:
        assert w.readframes(200) == bytes(b ^ 0x80 for b in range(100))


def test_damaged_mod_is_ignored():
    mod = bytearray(make_mod())
    assert not sound.scan(bytes(mod[:-1]))           # letztes Sample unvollstaendig
    mod[20 + 25] = 65                                # Lautstaerke ueber 64
    assert not sound.scan(bytes(mod))


@pytest.mark.parametrize("packed,body,want", [(0, bytes([1, 255, 3, 4]), bytes([1, 255, 3, 4])),
                                              (1, bytes([0, 10, 0x9F]), bytes([11, 32]))])
def test_8svx(packed, body, want):
    vhdr = struct.pack(">IIIHBBI", len(want), 0, 0, 11025, 1, packed, 65536)
    chunks = b"VHDR" + struct.pack(">I", len(vhdr)) + vhdr + b"BODY" + struct.pack(">I", len(body)) + body + bytes(len(body) & 1)
    found = sound.scan(b"xx" + b"FORM" + struct.pack(">I", len(chunks) + 4) + b"8SVX" + chunks)
    assert len(found) == 1 and found[0].samples[0].data == want and found[0].samples[0].rate == 11025


def test_tfmx_macro_samples():
    mdat = bytearray(0x400)
    mdat[:10] = b"TFMX-SONG "
    struct.pack_into(">I", mdat, 0x1D8, 0x200)
    struct.pack_into(">II", mdat, 0x200, 0x300, 0)
    struct.pack_into(">IIII", mdat, 0x300, 0x02000010, 0x03000028, 0x091E0000, 0x07000000)
    smpl = bytes(range(200))
    s, = sound.tfmx_samples(bytes(mdat), smpl)
    assert s.data == smpl[0x10:0x10 + 0x50] and s.rate == round(sound.PAULA / 428)


@pytest.mark.skipif(not ADF, reason="TURRICAN_ADF nicht gesetzt")
def test_turrican_player(tmp_path):
    pytest.importorskip("unicorn")
    files = {f.name: f.data for f in turrican2.extract(Path(ADF).read_bytes())}
    code = files["MAIN"][sound.CODE - turrican2.MAIN_BASE:]
    mdat, smpl = sound.split_music(files["MUS1"])
    port.build(tmp_path / "p", [])
    pcm = sound._record(tmp_path / "p", tmp_path, sound.player_disk(code, mdat, smpl, 3, None), 8)
    assert max(pcm) > 4000 and len(sound._trim(pcm)) > 6 * 2 * sound.RATE
    assert len(sound._trim(sound._record(tmp_path / "p", tmp_path, sound.player_disk(code, mdat, smpl, None, 2), 3))) > 2000


@pytest.mark.skipif(not ADF, reason="TURRICAN_ADF nicht gesetzt")
def test_turrican_song_lengths(monkeypatch):
    pytest.importorskip("unicorn")
    files = {f.name: f.data for f in turrican2.extract(Path(ADF).read_bytes())}
    mdat, smpl = sound.split_music(files["MUS1"])
    only = bytearray(mdat)                            # nur die kurzen Stuecke 1, 3 und 4 lassen
    for n in set(range(32)) - {1, 3, 4}:
        struct.pack_into(">H", only, 0x140 + n * 2, 0x1FF)
    songs = sound.measure(files["MAIN"][sound.CODE - turrican2.MAIN_BASE:], bytes(only), smpl)
    assert [(s.number, s.ticks, s.loops) for s in songs] == [(1, 1536, True), (3, 1536, True), (4, 1152, True)]
