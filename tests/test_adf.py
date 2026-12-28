import gzip
import random

import pytest

from amidecomp.adf import Adf, AdfError, safe_relpath
from mkadf import Builder

BIG = random.Random(1).randbytes(100_003)  # braucht Erweiterungsbloecke


@pytest.fixture(params=[False, True], ids=["ofs", "ffs"])
def disk(request):
    b = Builder(request.param, "Mein Volume")
    c = b.mkdir(880, "c")
    b.file(c, "gross", BIG)
    f = b.file(880, "klein", b"hallo")
    b.file(880, "leer", b"")  # gleicher Slot wie klein: Hash-Kette
    b.hardlink(880, "link", f, slot=5)
    return b


def test_read(disk):
    a = Adf(disk.bytes())
    assert a.has_filesystem and a.volume_name == "Mein Volume"
    assert [e.path for e in a.walk()] == ["c", "c/gross", "klein", "leer", "link"]
    assert a.read("C/GROSS") == BIG
    assert a.read("klein") == a.read("link") == b"hallo"
    assert a.read("leer") == b""
    assert a.warnings == []


def test_extract(disk, tmp_path):
    a = Adf(gzip.compress(disk.bytes()))
    assert len(a.extract(tmp_path)) == 4
    assert (tmp_path / "c/gross").read_bytes() == BIG


def test_extract_cannot_escape(tmp_path):
    b = Builder(True)
    d = b.mkdir(880, "..")
    b.file(d, "..", b"x")
    b.file(d, "a\\b", b"y")
    dest = tmp_path / "ziel"
    Adf(b.bytes()).extract(dest)
    assert [p.name for p in tmp_path.iterdir()] == ["ziel"]
    assert ".." not in safe_relpath("../../etc/passwd").parts


def test_cycle_and_corruption():
    b = Builder(True)
    f = b.file(880, "a", b"x")
    b.put(f, 496, f)
    b.fix(f)
    a = Adf(b.bytes())
    assert [e.path for e in a.walk()] == ["a"]
    assert any("Schleife" in w for w in a.warnings)


def test_no_filesystem():
    a = Adf(b"DOS\0" + bytes(901_116))
    assert not a.has_filesystem
    with pytest.raises(AdfError):
        list(a.walk())
    with pytest.raises(AdfError):
        Adf(b"kurz")
