"""Rohabtastungen (SuperCard Pro, .scp) in erweitertes ADF ("UAE-1ADF") mit bitgenauen MFM-Spuren umwandeln.

Aufbau SCP: Kopf (16 Bytes), Tabelle mit 168 Spuradressen, je Spur "TRK" und je Umdrehung Dauer, Anzahl, Lage (little-endian);
Messwerte big-endian in 25-ns-Schritten, 0 = Ueberlauf. UAE-1ADF: Kennung, Spurzahl, je Spur Art/Bytes/Bits, dann die Daten.
"""
from __future__ import annotations

import struct
from array import array

CELL = 2000.0           # ns je MFM-Bit auf einer DD-Diskette
TRACKS = 160
MAX_BITS = 16384 * 8 - 64


class FluxError(Exception):
    pass


def _bits(times: array, unit: float) -> tuple[str, int]:
    """Flusswechsel nach Bits; ein einfacher Phasenregler folgt der Drehzahl. Dazu die Zahl der in MFM unzulaessigen Abstaende."""
    out, bad = [], 0
    cell, phase, carry = CELL, 0.0, 0
    ones = ["0" * n + "1" for n in range(16)]
    for v in times:
        if not v:
            carry += 65536
            continue
        t = (v + carry) * unit + phase
        carry = 0
        n = int(t / cell + 0.5) or 1
        err = t - n * cell
        phase = err * 0.5
        cell = min(CELL * 1.1, max(CELL * 0.9, cell + err / n * 0.05))
        bad += not 2 <= n <= 4
        out.append(ones[n - 1] if n <= 16 else "0" * (n - 1) + "1")
    return "".join(out), bad


def scp_tracks(data: bytes) -> list[tuple[bytes, int]]:
    """Je Spur (Bytes, Anzahl Bits) aus der saubersten Umdrehung; leere Spuren als (b"", 0)."""
    if data[:3] != b"SCP" or len(data) < 16 + 168 * 4:
        raise FluxError("keine SCP-Datei")
    if not data[5]:
        raise FluxError("SCP-Datei ohne Umdrehungen")
    if data[9] not in (0, 16):
        raise FluxError(f"SCP mit {data[9]} Bit je Messwert wird nicht unterstuetzt")
    unit = 25.0 * (data[11] + 1)
    tracks = []
    for t in range(TRACKS):
        at = struct.unpack_from("<I", data, 16 + t * 4)[0]
        if not at:
            tracks.append((b"", 0))
            continue
        if data[at:at + 3] != b"TRK":
            raise FluxError(f"Spur {t}: Kopf fehlt")
        best = None
        for rev in range(data[5]):
            _, count, off = struct.unpack_from("<3I", data, at + 4 + rev * 12)
            raw = data[at + off:at + off + count * 2]
            if len(raw) != count * 2:
                raise FluxError(f"Spur {t}: Datei ist abgeschnitten")
            bits, bad = _bits(array("H", struct.unpack(f">{count}H", raw)), unit)
            if best is None or bad < best[1]:
                best = bits[:MAX_BITS], bad
            if not bad:
                break
        bits = best[0]
        size = -(-len(bits) // 16) * 2
        tracks.append((int(bits.ljust(size * 8, "0"), 2).to_bytes(size, "big") if bits else b"", len(bits)))
    return tracks


def _merge(odd: bytes, even: bytes) -> bytes:
    n = len(odd)
    mask = int.from_bytes(b"\x55" * n, "big")
    return ((int.from_bytes(odd, "big") & mask) << 1 | int.from_bytes(even, "big") & mask).to_bytes(n, "big")


def _checksum(mfm: bytes) -> int:
    x = 0
    for v in struct.unpack(f">{len(mfm) // 4}I", mfm):
        x ^= v
    return x & 0x55555555


def dos_track(track: bytes, nbits: int, number: int) -> bytes | None:
    """Die 5632 Bytes einer fehlerfreien AmigaDOS-Spur; None, wenn die Spur irgendwie davon abweicht."""
    if nbits < 11 * 1088 * 8:
        return None
    bits = f"{int.from_bytes(track, 'big'):0{len(track) * 8}b}"[:nbits]
    bits += bits[:1088 * 8]                                     # ein Sektor darf ueber das Spurende laufen
    mark, found, pos = f"{0x44894489:032b}", {}, 0
    while (pos := bits.find(mark, pos)) >= 0 and pos < nbits:
        pos += 32
        raw = bits[pos:pos + 1080 * 8]
        if len(raw) < 1080 * 8:
            break
        m = int(raw, 2).to_bytes(1080, "big")
        info, label = _merge(m[0:4], m[4:8]), _merge(m[8:24], m[24:40])
        want_head, want_data = (int.from_bytes(_merge(m[a:a + 4], m[a + 4:a + 8]), "big") for a in (40, 48))
        if info[0] != 0xFF or info[1] != number or info[2] > 10 or any(label):
            return None
        if _checksum(m[:40]) != want_head or _checksum(m[56:]) != want_data:
            return None
        found[info[2]] = _merge(m[56:568], m[568:1080])
    return b"".join(found[i] for i in range(11)) if len(found) == 11 else None


def to_adf(tracks: list[tuple[bytes, int]]) -> bytes:
    """Gewoehnliches ADF, wenn alle Spuren AmigaDOS sind, sonst UAE-1ADF mit Rohdaten fuer die uebrigen."""
    dos = [dos_track(d, n, t) for t, (d, n) in enumerate(tracks)]
    if all(dos):
        return b"".join(dos)
    head = [b"UAE-1ADF", struct.pack(">HH", 0, len(tracks))]
    body = []
    for sectors, (raw, n) in zip(dos, tracks):
        body.append(sectors or raw)
        head.append(struct.pack(">HHII", 0, 0 if sectors else 1, len(body[-1]), len(body[-1]) * 8 if sectors else n))
    return b"".join(head + body)


def convert(data: bytes) -> bytes:
    return to_adf(scp_tracks(data))
