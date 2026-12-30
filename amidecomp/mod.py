"""Mods fuer fertige Spiele anlegen (docs/MODS.md): mod.txt, Diskettenaenderungen und das ZIP zum Weitergeben."""
import struct
import zipfile
from pathlib import Path

from .port import disk_id

GAP = 8          # so nahe Aenderungen werden zusammengefasst


def diff(old: bytes, new: bytes) -> list[tuple[int, bytes]]:
    if len(old) != len(new):
        raise ValueError(f"Original und geaenderte Diskette sind verschieden gross ({len(old)} und {len(new)} Bytes)")
    spans: list[list[int]] = []
    for block in range(0, len(old), 512):
        if old[block:block + 512] == new[block:block + 512]:
            continue
        for i in range(block, min(block + 512, len(old))):
            if old[i] != new[i]:
                if spans and i - spans[-1][1] <= GAP:
                    spans[-1][1] = i + 1
                else:
                    spans.append([i, i + 1])
    return [(a, new[a:b]) for a, b in spans]


def write_patch(old: Path, new: Path, out: Path) -> int:
    """Nur die geaenderten Bytes, nichts vom Original."""
    parts = diff(old.read_bytes(), new.read_bytes())
    out.write_bytes(b"AMPATCH1" + struct.pack("<Q", int(disk_id(old), 16)) + b"".join(struct.pack("<II", at, len(d)) + d for at, d in parts))
    return sum(len(d) for _, d in parts)


def create(root: Path, disks: list[Path], changed: list[Path], name: str | None = None, info: str | None = None) -> list[str]:
    """Legt den Ordner an und ergaenzt ihn; eine vorhandene mod.txt bleibt. changed: gleiche Reihenfolge wie disks."""
    if len(changed) > len(disks):
        raise ValueError("mehr geaenderte Disketten als Originale")
    (root / "klaenge").mkdir(parents=True, exist_ok=True)
    said = []
    text = root / "mod.txt"
    if not text.exists():
        text.write_text(f"name {name or root.name}\ninfo {info or 'Kurze Beschreibung'}\ndisk {disk_id(disks[0])}\n"
                        "# poke ADRESSE BYTES                       jedes Bild setzen, z. B. poke 7f2a1 09\n"
                        "# poke ADRESSE BYTES wenn ADRESSE BYTES    nur solange dort diese Bytes stehen\n"
                        "# patch ADRESSE ALT NEU                    ersetzen, sobald dort ALT steht\n")
        said.append(f"{text} angelegt")
    for k, (old, new) in enumerate(zip(disks, changed), 1):
        out = root / f"diskette{k}.patch"
        said.append(f"{out}: {write_patch(old, new, out)} Bytes geaendert")
    return said


def pack(root: Path) -> Path:
    out = root.with_name(root.name + ".zip")
    files = [root / "mod.txt", *sorted(root.glob("diskette*.patch")), *sorted((root / "klaenge").glob("*.wav")), root / "pack.bin"]
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for f in files:
            if f.is_file():
                z.write(f, f"{root.name}/{f.relative_to(root)}")
    return out
