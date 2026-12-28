import struct

import pytest

from amidecomp import gfx


def ck(cid, body):
    return cid + struct.pack(">I", len(body)) + body + b"\0" * (len(body) & 1)


def ilbm(w, h, depth, body, cmap=b"", camg=0, comp=0, masking=0, form=b"ILBM"):
    d = form + ck(b"BMHD", struct.pack(">HHhhBBBBHBBHH", w, h, 0, 0, depth, masking, comp, 0, 0, 10, 11, w, h))
    if cmap:
        d += ck(b"CMAP", cmap)
    return ck(b"FORM", d + ck(b"CAMG", struct.pack(">I", camg)) + ck(b"BODY", body))


def rgb(pic):
    return list(pic.image.convert("RGB").get_flattened_data())


def test_planes_both_layouts():
    # Pixelwerte 0,1,2,3 in Zeile 0; 3,2,1,0 in Zeile 1
    p0, p1 = (b"\x50\0", b"\xa0\0"), (b"\x30\0", b"\xc0\0")
    want = bytes([0, 1, 2, 3, 3, 2, 1, 0])
    assert gfx.decode_planes(p0[0] + p0[1] + p1[0] + p1[1], 4, 2, 2) == want
    assert gfx.decode_planes(p0[0] + p1[0] + p0[1] + p1[1], 4, 2, 2, interleaved=True) == want


def test_byterun1():
    assert gfx.unpack_byterun1(bytes([2, 1, 2, 3, 0x80, 0xFE, 9]), 6) == bytes([1, 2, 3, 9, 9, 9])
    assert gfx.unpack_byterun1(b"\x05ab", 6) == b"ab\0\0\0\0"


def test_ilbm_indexed_compressed():
    pic = gfx.decode_iff(ilbm(8, 1, 1, bytes([1, 0b10100000, 0]), b"\0\0\0\xf0\0\xf0", comp=1))
    assert rgb(pic)[:4] == [(255, 0, 255), (0, 0, 0), (255, 0, 255), (0, 0, 0)]


def test_ehb_halves_colors():
    body = b"".join([b"\x80\0"] + [b"\0\0"] * 4 + [b"\x80\0"])  # Index 33
    pic = gfx.decode_iff(ilbm(8, 1, 6, body, bytes([0, 0, 0, 200, 100, 51]) + bytes(90), camg=0x80))
    assert rgb(pic)[0] == (100, 50, 25)


def test_ham6():
    # Pixel 0: Farbe 1; Pixel 1: Rot := 15
    vals = [1, 0b101111]
    planes = [bytes([sum((v >> p & 1) << (7 - i) for i, v in enumerate(vals)), 0]) for p in range(6)]
    pic = gfx.decode_iff(ilbm(2, 1, 6, b"".join(planes), bytes([0, 0, 0, 17, 34, 51]), camg=0x800))
    assert rgb(pic) == [(17, 34, 51), (255, 34, 51)]


def test_find_embedded():
    raw = b"muell" + ilbm(8, 1, 1, b"\x80\0", b"\0\0\0\xff\xff\xff") + b"FORM"
    assert [o for o, _ in gfx.find_iff(raw)] == [5]


def test_copperlist():
    cop = struct.pack(">12H", 0x100, 0x2200, 0x180, 0, 0x182, 0xF00, 0x184, 0x0F0, 0x186, 0x00F, 0xFFFF, 0xFFFE)
    (c,) = gfx.find_copperlists(b"\xff" * 6 + cop + b"\xff" * 6)
    assert (c.offset, c.depth) == (6, 2)
    assert c.palette == [(0, 0, 0), (255, 0, 0), (0, 255, 0), (0, 0, 255)]


@pytest.mark.parametrize("bad", [b"", b"FORM", ilbm(0, 5, 1, b""), ilbm(8, 1, 1, b"", comp=7)])
def test_bad_input(bad):
    with pytest.raises(gfx.GfxError):
        gfx.decode_iff(bad)


def test_lzhuf_literals_and_archive():
    # Strom aus Nullbits: laut Startbaum immer gueltig, Ergebnis hat exakte Laenge
    assert len(gfx.lzhuf.decompress(bytes(40), 200)) == 200
    table = struct.pack(">5I", 2, 20, 3, 23, 1)
    assert gfx.split_archive(table + b"abcd") == [b"abc", b"d"]
    assert gfx.split_archive(b"\0\0\0\x02" + bytes(40)) is None


def test_viewer_escapes():
    from amidecomp import viewer
    page = viewer.build(b"\x01\x02", "<script>x")
    assert "&lt;script&gt;x" in page and "AQI=" in page
