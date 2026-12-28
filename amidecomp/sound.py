"""Musik und Klaenge herausholen: ProTracker-Module, IFF 8SVX, TFMX und die Stuecke von Turrican II.

Module und Samples werden in beliebigen Daten gesucht. Fuer Turrican II laeuft zusaetzlich der
Original-Abspieler des Spiels in der eigenen Laufzeit und wird als WAV aufgenommen.
"""
from __future__ import annotations

import array
import hashlib
import re
import struct
import subprocess
import sys
import tempfile
import wave
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field
from pathlib import Path

from . import emu, port, turrican2

PAULA = 3546895                     # Takt der PAL-Tonausgabe
FRAME = 313 * 227 / PAULA           # Dauer eines Bildes in Sekunden
RATE = 48000


class SoundError(Exception):
    pass


@dataclass
class Sample:
    name: str
    data: bytes                     # 8 Bit mit Vorzeichen
    rate: int


@dataclass
class Found:
    """Ein Fund: Originaldateien (Endung -> Daten) und einzelne Klaenge."""
    kind: str
    offset: int
    title: str = ""
    files: dict[str, bytes] = field(default_factory=dict)
    samples: list[Sample] = field(default_factory=list)


def _text(raw: bytes) -> str:
    return "".join(chr(c) for c in raw.split(b"\0")[0] if 32 <= c < 127).strip()


def write_sample(path: Path, s: Sample) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(path), "wb") as w:
        w.setparams((1, 1, s.rate, 0, "NONE", ""))
        w.writeframes(bytes(b ^ 0x80 for b in s.data))


# -- ProTracker --------------------------------------------------------------
MOD_TAGS = {b"M.K.": 4, b"M!K!": 4, b"FLT4": 4, b"4CHN": 4, b"6CHN": 6, b"8CHN": 8, b"FLT8": 8, b"CD81": 8}


def find_mods(data: bytes) -> list[Found]:
    out = []
    for m in re.finditer(b"|".join(re.escape(t) for t in MOD_TAGS), data):
        start = m.start() - 1080
        if start < 0 or not 1 <= data[start + 950] <= 128:
            continue
        size = 1084 + (max(data[start + 952:start + 1080]) + 1) * 256 * MOD_TAGS[m.group()]
        found = Found("mod", start, _text(data[start:start + 20]))
        for i in range(31):
            name, words, fine, volume, _, _ = struct.unpack_from(">22sHBBHH", data, start + 20 + i * 30)
            if volume > 64 or fine > 15:
                break
            if words > 1:
                found.samples.append(Sample(_text(name) or f"sample{i + 1:02}", data[start + size:start + size + words * 2], PAULA // 428))
            size += words * 2
        else:
            if start + size <= len(data) and max(data[start + 952:start + 1080]) < 128:
                found.files[".mod"] = data[start:start + size]
                out.append(found)
    return out


# -- IFF 8SVX ----------------------------------------------------------------
def _fibonacci(body: bytes) -> bytes:
    steps = (-34, -21, -13, -8, -5, -3, -2, -1, 0, 1, 2, 3, 5, 8, 13, 21)
    value, out = body[1] if len(body) > 1 else 0, bytearray()
    for b in body[2:]:
        for code in (b >> 4, b & 15):
            value = value + steps[code] & 255
            out.append(value)
    return bytes(out)


def find_8svx(data: bytes) -> list[Found]:
    out = []
    for m in re.finditer(rb"FORM....8SVX", data, re.S):
        end = min(len(data), m.start() + 8 + struct.unpack_from(">I", data, m.start() + 4)[0])
        pos, rate, packed, name, body = m.start() + 12, 0, 0, "", b""
        while pos + 8 <= end:
            tag, size = struct.unpack_from(">4sI", data, pos)
            chunk = data[pos + 8:min(end, pos + 8 + size)]
            if tag == b"VHDR" and len(chunk) >= 16:
                rate, packed = struct.unpack_from(">H", chunk, 12)[0], chunk[15]
            elif tag == b"NAME":
                name = _text(chunk)
            elif tag == b"BODY":
                body = chunk
            pos += 8 + size + (size & 1)
        if rate and body and packed < 2:
            out.append(Found("8svx", m.start(), name, samples=[Sample(name or "klang", _fibonacci(body) if packed else body, rate)]))
    return out


# -- TFMX --------------------------------------------------------------------
def tfmx_samples(mdat: bytes, smpl: bytes) -> list[Sample]:
    """Samples aus den Klangmakros: Anfang (02), Laenge (03) und, falls fest, die Tonhoehe (09)."""
    long = lambda a: struct.unpack_from(">I", mdat, a)[0] if 0 <= a <= len(mdat) - 4 else -1
    table, seen, out = long(0x1D8), set(), []
    if table < 0:
        return []
    for macro in range(128):
        at = long(table + macro * 4)
        if not 0x200 <= at < len(mdat) - 4:
            break
        begin, note, parts = None, None, []
        for step in range(at, min(at + 1024, len(mdat) - 3), 4):
            op, arg = mdat[step] & 0x3F, long(step) & 0xFFFFFF
            if op == 0x07:                                  # Ende
                break
            if op == 0x02:
                begin = arg
            elif op == 0x03 and begin is not None:
                parts.append((begin, (arg & 0xFFFF) * 2))
            elif op == 0x09 and note is None:
                note = arg >> 16 & 0x3F
        # Note 0x1E entspricht Periode 428 (C-2 bei ProTracker)
        rate = round(PAULA / 428 * 2 ** ((note - 0x1E) / 12)) if note else PAULA // 214
        for start, size in parts:
            if size >= 64 and start + size <= len(smpl) and (start, size) not in seen:
                seen.add((start, size))
                out.append(Sample(f"makro{macro:02x}_{start:05x}", smpl[start:start + size], min(rate, 48000)))
    return out


def find_tfmx(data: bytes) -> list[Found]:
    """Turrican-Fassung: erst die Samples, direkt dahinter die Noten (TFMX-SONG ...)."""
    out = []
    for m in re.finditer(rb"TFMX-SONG ", data):
        mdat, smpl = data[m.start():], data[:m.start()]
        samples = tfmx_samples(mdat, smpl)
        files = {".mdat": mdat}
        if samples:
            files[".smpl"] = smpl
        out.append(Found("tfmx", m.start(), files=files, samples=samples))
    return out


def scan(data: bytes) -> list[Found]:
    return find_mods(data) + find_8svx(data) + find_tfmx(data)


def _filename(text: str) -> str:
    return re.sub(r"[^A-Za-z0-9._-]+", "_", text).strip("._") or "klang"


def save(found: Found, base: Path) -> int:
    """Schreibt base.mod usw. und die Klaenge nach base_samples/; liefert die Zahl der Klaenge."""
    base.parent.mkdir(parents=True, exist_ok=True)
    for ext, data in found.files.items():
        base.with_name(base.name + ext).write_bytes(data)
    if found.kind == "8svx":
        write_sample(base.with_name(base.name + ".wav"), found.samples[0])
        return 1
    for i, s in enumerate(found.samples, 1):
        write_sample(base.with_name(base.name + "_samples") / f"{i:02}_{_filename(s.name)}.wav", s)
    return len(found.samples)


# -- Turrican II: der Abspieler des Spiels -----------------------------------
INIT, TICK, STOP, SONG, EFFECT = 0x1F024, 0x1F014, 0x1F018, 0x1F01C, 0x1F04C
CODE, POSITION, STATE = 0x1F000, 0x20462, 0x201DC
PLAYER = bytes.fromhex("60000fb4600000566000 0fac".replace(" ", ""))   # Sprungtabelle ab INIT-0x14
MDAT, SMPL = 0x30000, 0x40000
# Titelmusik (MUS0, nur auf dem Original): eigener siebenstimmiger Abspieler hinter den Noten, laeuft nur an fester Adresse
TITLE_BASE, TITLE_MIX, TITLE_RATE = 0x27000, 0x47D66, 0x12      # Ladeadresse der Datei, Mischpuffer, Mischrate
TITLE = {"INIT": 0x3F536, "TICK": 0x3F526, "STOP": 0x3F522, "SONG": 0x3F52E, "RATE": 0x3F582, "IRQ": 0x3FE00}
TITLE_PLAYING, TITLE_POSITION = 0x40C16, 0x41158
TITLE_CODE = bytes.fromhex("600013c66000005e600013be")
EFFECTS = 0x200                     # Effekttabelle in den Noten, 8 Bytes je Eintrag


@dataclass
class Song:
    number: int
    ticks: int                      # Laenge bis zum Wiederholen oder bis zum letzten Schritt
    loops: bool


def split_music(data: bytes) -> tuple[bytes, bytes]:
    at = data.find(b"TFMX-SONG ")
    if at < 0:
        raise SoundError("keine TFMX-Musik")
    return data[at:], data[:at]


def has_title_player(data: bytes) -> bool:
    return data[TITLE["STOP"] - TITLE_BASE:][:len(TITLE_CODE)] == TITLE_CODE


def measure(code: bytes, mdat: bytes, smpl: bytes) -> list[Song]:
    """Laesst jedes Stueck im 68000-Emulator durchlaufen und sucht den Ruecksprung."""
    word = lambda a: struct.unpack_from(">H", mdat, a)[0]
    table = struct.unpack_from(">I", mdat, 0x1D0)[0]
    patterns = struct.unpack_from(">I", mdat, 0x1D4)[0]
    rows = (struct.unpack_from(">I", mdat, patterns)[0] - table) // 16     # danach beginnen die Notenmuster
    songs, seen = [], set()
    for n in range(32):
        first, last, speed = (word(b + n * 2) for b in (0x100, 0x140, 0x180))
        if first > last or last >= 0x1FF or (first, last, speed) in seen or last >= rows:
            continue
        command = lambda r: tuple(word(table + r * 16 + k * 2) for k in range(4))
        if (first, last) == (0, 0) or command(first)[:2] in ((0xEFFE, 0), (0xEFFE, 1)):   # Rest einer Vorlage
            continue
        seen.add((first, last, speed))
        m = emu.Machine()
        title = has_title_player(smpl + mdat)
        if title:
            m.write(TITLE_BASE, smpl + mdat)
            m.call(TITLE["INIT"], {"d0": TITLE_BASE + len(smpl), "d1": TITLE_BASE, "d2": TITLE_MIX})
            m.call(TITLE["SONG"], {"d0": n})
        else:
            for addr, data in ((CODE, code), (MDAT, mdat), (SMPL, smpl)):
                m.write(addr, data)
            m.call(INIT, {"d0": MDAT, "d1": SMPL}); m.call(STOP, {}); m.call(SONG, {"d0": n})
        playing = lambda: m.read(TITLE_PLAYING, 1)[0] if title else not m.read(STATE + 14, 1)[0] & 0x80

        def enter(row: int) -> int:                        # Tempo- und Lautstaerkezeilen laufen sofort durch
            while row <= last and command(row)[0] == 0xEFFE and command(row)[1] in ((2, 3, 4) if title else (2, 4)):
                row += 1
            return row

        def jump(row: int) -> int | None:                 # wohin geht es nach dieser Zeile endlos weiter?
            row = enter(row + 1)
            while row <= last:
                c = command(row)
                if c[0] != 0xEFFE or c[1] != 1:
                    return None if c[0] != 0xEFFE else -1
                if c[3] in (0, 0xFF00):
                    return enter(c[2])
                row = enter(row + 1)                       # gezaehlte Wiederholung: danach geht es darunter weiter
            return enter(first)

        tick = changed = 0
        pos, loops = -1, False
        while tick - changed < 1500 and tick < 40000:
            m.call(TITLE["TICK"] if title else TICK, {})
            now = int.from_bytes(m.read(TITLE_POSITION if title else POSITION, 2), "big")
            if not playing():            # Stueck hat sich selbst beendet
                changed = tick
                break
            if now != pos:
                if now <= pos and jump(pos) == now:
                    changed, loops = tick, True
                    break
                pos, changed = now, tick
            tick += 1
        songs.append(Song(n, changed, loops))
    return songs


def _loop(disk: bytearray, boot: bytearray, tick: bytes) -> bytes:
    boot += bytes.fromhex("303900dff01e 08000005 67f4 33fc002000dff09c".replace(" ", "")) + tick + bytes.fromhex("60e4")
    disk[:len(boot)] = boot
    return bytes(disk)


def player_disk(code: bytes, mdat: bytes, smpl: bytes, song: int | None, effect: int | None) -> bytes:
    """Startdiskette, die nur den Abspieler laedt und einmal je Bild aufruft."""
    disk, boot = bytearray(901120), bytearray(b"DOS\0" + bytes(8))
    at = 1024
    title = song is not None and has_title_player(smpl + mdat)      # Effekte spielt auch der gewoehnliche Abspieler
    for dst, data in ((TITLE_BASE, smpl + mdat),) if title else ((CODE, code), (MDAT, mdat), (SMPL, smpl)):
        disk[at:at + len(data)] = data
        size = len(data) + 511 & ~511
        boot += struct.pack(">HHH HIH HIH HIH HH", 0x337C, 2, 28, 0x237C, size, 36, 0x237C, dst, 40, 0x237C, at, 44, 0x4EAE, 0xFE38)
        at += size
    jsr = lambda a: struct.pack(">HI", 0x4EB9, a)
    tick = TITLE["TICK"] if title else TICK
    if title:
        boot += struct.pack(">HIH", 0x21FC, TITLE["IRQ"], 0x70) + bytes.fromhex("33fc002000dff09a")   # nur Bildende sperren
        boot += struct.pack(">HIHIHI", 0x203C, TITLE_BASE + len(smpl), 0x223C, TITLE_BASE, 0x243C, TITLE_MIX) + jsr(TITLE["INIT"])
        boot += struct.pack(">H", 0x7000 | TITLE_RATE) + jsr(TITLE["RATE"])
        boot += struct.pack(">HH", 0x303C, song or 0) + jsr(TITLE["SONG"])
        boot += bytes.fromhex("33fcc00000dff09a")
        return _loop(disk, boot, jsr(tick))
    boot += bytes.fromhex("33fc400000dff09a")               # Interrupts aus, das Bildende wird abgefragt
    boot += struct.pack(">HIHI", 0x203C, MDAT, 0x223C, SMPL) + jsr(INIT) + jsr(STOP)
    boot += struct.pack(">HH", 0x303C, 0xFF if song is None else song) + jsr(SONG)
    if effect is not None:
        boot += struct.pack(">HH", 0x303C, effect) + jsr(EFFECT)
    return _loop(disk, boot, jsr(tick))


def _record(exe: Path, work: Path, disk: bytes, seconds: float) -> array.array:
    with tempfile.TemporaryDirectory(dir=work) as t:
        adf, wav = Path(t) / "a.adf", Path(t) / "a.wav"
        adf.write_bytes(disk)
        r = subprocess.run([str(exe), str(adf), "--frames", str(int(seconds / FRAME) + 2), "--wav", str(wav), "--no-picture"], capture_output=True, text=True)
        if r.returncode or not wav.exists():
            raise SoundError(f"Aufnahme gescheitert: {(r.stderr or r.stdout)[-300:]}")
        out = array.array("h", wav.read_bytes()[44:])
    if sys.byteorder == "big":
        out.byteswap()
    return out


def _trim(pcm: array.array, head: bool = True) -> array.array:
    loud = 24
    end = next((i for i in range(len(pcm) - 1, -1, -1) if abs(pcm[i]) > loud), -1) + 1
    start = next((i for i in range(end) if abs(pcm[i]) > loud), 0) if head else 0
    return pcm[start & ~1:min(len(pcm), (end | 1) + 1 + RATE // 20 * 2)] if end else array.array("h")


def _fade(pcm: array.array, seconds: float) -> None:
    n = min(len(pcm) // 2, int(seconds * RATE))
    for i in range(n):
        for c in (0, 1):
            k = len(pcm) - 2 * n + 2 * i + c
            pcm[k] = pcm[k] * (n - i) // n


def _write_stereo(path: Path, pcm: array.array) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    data = array.array("h", pcm)
    if sys.byteorder == "big":
        data.byteswap()
    with wave.open(str(path), "wb") as w:
        w.setparams((2, 2, RATE, 0, "NONE", ""))
        w.writeframes(data.tobytes())


def turrican(disk: bytes, out: Path, log=print) -> int:
    """Alle Stuecke, Effekte und Samples der Turrican-II-Disk."""
    files = {f.name: f for f in turrican2.extract(disk)}
    code = files["MAIN"].data[CODE - turrican2.MAIN_BASE:]
    if code[INIT - 0x14 - CODE:][:len(PLAYER)] != PLAYER:
        raise SoundError("Abspieler nicht an der erwarteten Stelle, andere Turrican-II-Version?")
    count, effects = 0, {}
    with tempfile.TemporaryDirectory() as t, ThreadPoolExecutor(3) as pool:
        work = Path(t)
        exe = work / "abspieler"
        port.build(exe, [])
        for name in sorted(n for n in files if re.fullmatch(r"MUS\d", n)):
            if b"TFMX-SONG " not in files[name].data:
                log(f"{name}: keine lesbaren Musikdaten auf dieser Disk")
                continue
            mdat, smpl = split_music(files[name].data)
            world = out / f"welt{name[3]}"
            n = save(find_tfmx(files[name].data)[0], world / "musik")
            log(f"{world}: {n} Samples")
            count += n

            def song(s: Song) -> str | None:
                seconds = s.ticks * FRAME + (6 if s.loops else 30)
                pcm = _record(exe, work, player_disk(code, mdat, smpl, s.number, None), seconds)
                quiet = _trim(pcm)
                if len(quiet) < RATE:                       # leer oder unter einer halben Sekunde
                    return None
                if s.loops or len(quiet) >= len(pcm) - RATE // 2:
                    _fade(quiet, 5)
                path = world / f"lied{s.number:02}.wav"
                _write_stereo(path, quiet)
                length = len(quiet) // 2 // RATE
                return f"{path}: {length // 60}:{length % 60:02}" + (" (wiederholt sich, am Ende ausgeblendet)" if s.loops else "")

            def effect(i: int) -> tuple[int, array.array]:
                pcm = _record(exe, work, player_disk(code, mdat, smpl, None, i), 5)
                quiet = _trim(pcm)
                if len(quiet) >= len(pcm) - RATE // 2:
                    _fade(quiet, 1)
                return i, quiet

            for line in pool.map(song, measure(code, mdat, smpl)):
                if line:
                    log(line)
                    count += 1
            entries = (struct.unpack_from(">I", mdat, 0x1D0)[0] - EFFECTS) // 8
            wanted = [i for i in range(min(entries, 128)) if any(mdat[EFFECTS + i * 8:EFFECTS + i * 8 + 8])]
            fresh = 0
            for i, pcm in pool.map(effect, wanted):
                key = hashlib.sha256(pcm.tobytes()).digest()
                if len(pcm) < 200 or key in effects:        # viele Effekte sind in allen Welten gleich
                    continue
                effects[key] = i
                _write_stereo(world / "effekte" / f"effekt{i:02}.wav", pcm)
                fresh += 1
            log(f"{world / 'effekte'}: {fresh} neue Effekte")
            count += fresh
    return count
