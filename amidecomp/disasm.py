"""68000-Disassembler: Code per Kontrollfluss finden, benennen und ausgeben."""
from __future__ import annotations

import math
import re
from bisect import bisect_left
from collections import Counter, deque
from dataclasses import dataclass, field

import capstone

from .hardware import lvo_name, register_name
from .hunk import Program

_md = capstone.Cs(capstone.CS_ARCH_M68K, capstone.CS_MODE_BIG_ENDIAN | capstone.CS_MODE_M68K_000)

RTS = {0x4E73, 0x4E75, 0x4E77}
EXEC = "exec.library"


def s16(v: int) -> int:
    return v - 0x10000 if v & 0x8000 else v


def s8(v: int) -> int:
    return v - 0x100 if v & 0x80 else v


@dataclass
class Insn:
    addr: int
    size: int
    op: int
    mnemonic: str
    text: str
    target: int | None = None    # Sprungziel (Bcc, BSR, JMP, JSR)
    call: bool = False
    ends: bool = False           # Kontrollfluss laeuft nicht weiter
    pcref: int | None = None     # PC-relative Datenadresse
    indirect: bool = False


# Werte im Datenfluss: ("addr", n), ("lib", name) und ("lib?", name) fuer
# Zeiger aus Strukturfeldern, deren Herkunft nur ueber den Offset erraten ist
State = dict[str, tuple]


@dataclass
class Analysis:
    prog: Program
    insns: dict[int, Insn] = field(default_factory=dict)
    functions: set[int] = field(default_factory=set)
    labels: dict[int, str] = field(default_factory=dict)
    comments: dict[int, str] = field(default_factory=dict)
    xrefs: dict[int, set[int]] = field(default_factory=dict)
    tables: dict[int, tuple[int, int]] = field(default_factory=dict)  # Adresse -> (Basis, Anzahl)
    libvars: dict[int, str | None] = field(default_factory=dict)
    guessed: set[int] = field(default_factory=set)
    calls: dict[int, tuple[str, int]] = field(default_factory=dict)  # OS-Aufruf -> (Library, Offset)
    bcpl: bool = False
    a4: int | None = None        # Small-Data-Basis, falls eindeutig
    os_calls: int = 0
    named_calls: int = 0


def ea_size(mode: int, reg: int, size: int) -> int:
    """Laenge der Erweiterungsworte einer Adressierungsart."""
    if mode in (5, 6):
        return 2
    if mode == 7:
        return {0: 2, 1: 4, 2: 2, 3: 2, 4: 4 if size == 4 else 2}.get(reg, 0)
    return 0


def decode(prog: Program, addr: int) -> Insn | None:
    raw = prog.read(addr, 10)
    if addr & 1 or len(raw) < 2 or raw[:4] == bytes(4):
        return None  # 0000 0000 waere ori.b #0,d0, ist praktisch immer Leerraum
    c = next(_md.disasm(raw, addr, 1), None)
    if c is None or c.mnemonic == "dc.w" or c.size > len(raw):
        return None
    op = int.from_bytes(raw[:2], "big")
    w1 = int.from_bytes(raw[2:4], "big") if len(raw) >= 4 else 0
    i = Insn(addr, c.size, op, c.mnemonic, c.op_str.replace(", ", ","))
    i.text = re.sub(r",(d|a)(\d)\.(w|l)\)", r",\1\2.\3)", i.text)
    hi = op >> 12
    if hi == 6:
        d = s8(op & 0xFF)
        if d == 0:
            d = s16(w1)
        elif d == -1:
            return None  # 68020: 32-Bit-Sprung
        i.target = addr + 2 + d
        i.call = op >> 8 == 0x61
        i.ends = op >> 8 == 0x60
    elif op & 0xF0F8 == 0x50C8:
        i.target = addr + 2 + s16(w1)
    elif op & 0xFF80 == 0x4E80:  # JSR/JMP
        i.call = not op & 0x40
        i.ends = not i.call
        mode, reg = op >> 3 & 7, op & 7
        if mode == 7 and reg == 0:
            i.target = s16(w1) & 0xFFFFFFFF
        elif mode == 7 and reg == 1:
            i.target = int.from_bytes(raw[2:6], "big")
        elif mode == 7 and reg == 2:
            i.target = addr + 2 + s16(w1)
        else:
            i.indirect = True
            if mode == 7 and reg == 3:
                i.pcref = addr + 2 + s8(w1 & 0xFF)
    elif op in RTS or op == 0x4AFC:
        i.ends = True
    elif op & 0x3F in (0x3A, 0x3B) and hi != 7:
        # Capstone verrechnet sich, wenn vor dem Displacement ein weiteres Wort steht
        ext = 4 if op & 0xFF80 == 0x4C80 or op & 0xFF00 == 0x0800 else 2
        w = int.from_bytes(raw[ext:ext + 2], "big")
        d = s16(w) if op & 1 == 0 else s8(w & 0xFF)
        i.pcref = addr + ext + d
        i.text = re.sub(r"\$[0-9a-f]+\(pc", f"${i.pcref & 0xFFFFFFFF:x}(pc", i.text)
    return i


def _src_ea(prog: Program, i: Insn, state: State, size: int):
    return _ea(prog, i.addr, i.op >> 3 & 7, i.op & 7, i.addr + 2, state, size)


def _ea(prog, addr, mode, reg, ext, state, size):
    """('reg', name) | ('mem', Adresse) | ('imm', Wert) | None"""
    if mode == 0:
        return "reg", f"d{reg}"
    if mode == 1:
        return "reg", f"a{reg}"
    if mode in (2, 3):
        v = state.get(f"a{reg}")
        return ("mem", v[1]) if v and v[0] == "addr" else None
    if mode == 5:
        v, w = state.get(f"a{reg}"), prog.u16(ext)
        return ("mem", v[1] + s16(w)) if v and v[0] == "addr" and w is not None else None
    if mode == 7:
        w, l = prog.u16(ext), prog.u32(ext)
        if reg == 0 and w is not None:
            return "mem", s16(w) & 0xFFFFFFFF
        if reg == 1 and l is not None:
            return "mem", l
        if reg == 2 and w is not None:
            return "mem", ext + s16(w)
        if reg == 4 and size == 4 and l is not None:
            return "imm", l
    return None


def cstring(prog: Program, addr: int, minlen: int = 4) -> str | None:
    s = prog.segment(addr)
    if s is None or addr - s.base >= s.initialized:
        return None
    raw = bytes(s.data[addr - s.base:min(addr - s.base + 400, s.initialized)])
    end = raw.find(0)
    if end < minlen or not all(32 <= b < 127 or b in (9, 10, 13, 27) or b >= 0xA0 for b in raw[:end]):
        return None
    return raw[:end].decode("latin-1")


class Analyzer:
    def __init__(self, prog: Program, entry_state: State | None = None):
        self.p = prog
        self.a = Analysis(prog)
        self.entry_state = entry_state or {}
        self.cache: dict[int, Insn | None] = {}
        self.a.libvars[4] = EXEC
        self.a4: int | None = None
        self.fields: dict[int, str | None] = {}  # Strukturoffset -> Library
        self.inits: set[int] = set()  # LibInit-Funktionen: a6 ist SysBase

    def insn(self, addr: int) -> Insn | None:
        if addr not in self.cache:
            self.cache[addr] = decode(self.p, addr)
        return self.cache[addr]

    # -- Einstiege -------------------------------------------------------
    def in_code(self, addr: int) -> bool:
        s = self.p.segment(addr)
        return s is not None and s.kind == "CODE" and addr - s.base < s.initialized and not addr & 1

    def _romtags(self) -> list[int]:
        """Libraries, Devices: Einstiege aus Resident-Strukturen (RTC_MATCHWORD)."""
        p, found = self.p, []
        for s in p.segments:
            pos = s.data.find(b"\x4a\xfc")
            while pos >= 0:
                tag = s.base + pos
                if not pos & 1 and p.u32(tag + 2) == tag and pos + 26 <= len(s.data):
                    flags, init = s.data[pos + 10], p.u32(tag + 22)
                    self.a.labels[tag] = "RomTag"
                    for off, n in ((14, "RomTag_Name"), (18, "RomTag_IdString")):
                        if p.segment(p.u32(tag + off)):
                            self.a.labels.setdefault(p.u32(tag + off), n)
                    name = cstring(p, p.u32(tag + 14)) or ""
                    if flags & 0x80 and p.segment(init):
                        self.a.labels[init] = "InitTable"
                        found += self._functable(p.u32(init + 4), name)
                        fn = p.u32(init + 12)
                        if fn and self.in_code(fn):
                            self.a.labels.setdefault(fn, "LibInit")
                            self.inits.add(fn)
                            found.append(fn)
                    elif self.in_code(init):
                        self.a.labels.setdefault(init, "Init")
                        self.inits.add(init)
                        found.append(init)
                pos = s.data.find(b"\x4a\xfc", pos + 2)
        return found

    def _bcpl(self) -> list[int]:
        """BCPL-Segmente (AmigaDOS 1.x): Laenge am Anfang, am Ende rueckwaerts gelesen
        die hoechste globale Nummer und (Nummer, Offset)-Paare bis zu einer Null."""
        p, out = self.p, []
        for s in p.segments:
            n = s.initialized
            if s.kind != "CODE" or n < 24 or not 0 < p.u32(s.base) * 4 <= n or n - p.u32(s.base) * 4 > 8:
                continue
            size = p.u32(s.base) * 4
            pos, highest, found = s.base + size - 4, p.u32(s.base + size - 4), []
            while pos - 8 > s.base:
                off, num = p.u32(pos - 4), p.u32(pos - 8)
                if off == 0 and found or not 0 < num <= highest or off >= size or not self.in_code(s.base + off):
                    break
                found.append((s.base + off, num))
                pos -= 8
            if found and p.u32(pos - 4) == 0:
                self.a.bcpl = True
                self.a.labels[s.base] = f"bcpl_{s.base:x}"
                for addr, num in found:
                    self.a.labels.setdefault(addr, "bcpl_start" if num == 1 else f"bcpl_global_{num}")
                    out.append(addr)
        return out

    def _functable(self, tab: int | None, lib: str) -> list[int]:
        out: list[int] = []
        if tab is None or not self.p.segment(tab):
            return out
        self.a.labels[tab] = "FuncTable"
        relative = self.p.u16(tab) == 0xFFFF
        pos = tab + 2 if relative else tab
        for n in range(1, 500):
            if relative:
                w = self.p.u16(pos)
                if w is None or w == 0xFFFF:
                    break
                fn, pos = tab + s16(w), pos + 2
            else:
                fn = self.p.u32(pos)
                if fn is None or fn == 0xFFFFFFFF:
                    break
                pos += 4
            if not self.in_code(fn):
                break
            hit = lvo_name(lib, n * 6)
            self.a.labels.setdefault(fn, hit[0] if hit else f"LibFunc_{n * 6}")
            out.append(fn)
        if relative and pos > tab + 2:
            self.a.tables[tab + 2] = (tab, (pos - tab - 2) // 2)
        return out

    def plausible(self, addr: int, strict: bool = False) -> bool:
        """Sieht die Stelle wie Code aus? Bis zum ersten Ende ohne Fehler dekodierbar."""
        if not self.in_code(addr) or cstring(self.p, addr, 6):
            return False
        n = 0
        while n < 400:
            i = self.insn(addr)
            if i is None or i.op == 0 or i.op == 0x4AFC:
                return False
            if any(r in self.p.relocs for r in (addr, addr - 2)) and n:
                return False
            if i.target is not None and i.target != 4 and not self.in_code(i.target):
                return False
            n += 1
            if i.ends:
                return n >= (2 if strict else 1)
            addr += i.size
            if addr in self.a.insns:
                return True
        return True

    # -- Hauptschleife -----------------------------------------------------
    def run(self) -> Analysis:
        p, a = self.p, self.a
        entries = [e for e in p.entries if self.in_code(e)]
        entries += self._romtags() + self._bcpl()
        for addr, name in p.symbols.items():
            a.labels[addr] = name
            if self.in_code(addr) and self.plausible(addr):
                entries.append(addr)
        entries = list(dict.fromkeys(entries))
        for _ in range(12):
            before = (len(a.insns), dict(a.libvars), dict(self.fields), self.a4)
            self._flow(entries)
            for g in self._candidates():
                # nicht in schon erkannte Befehle hineinspringen
                i = self.insn(g)
                body = i.target if i and i.op == 0x6000 else g
                if g not in self.covered and self.plausible(body, True):
                    entries.append(g)
                    a.guessed.add(g)
                    self._flow_more(g)
            if (len(a.insns), a.libvars, self.fields, self.a4) == before:
                break
        a.a4 = self.a4
        self._annotate()
        return a

    def _flow(self, entries: list[int]) -> None:
        a = self.a
        a.insns.clear()
        a.functions = set(entries)
        self.states: dict[int, State] = {}
        self.covered: set[int] = set()
        self.a4_values: set = set()
        self.a4_start: int | None = None
        work = deque()
        for e in entries:
            st = dict(self.entry_state) if e in self.p.entries else self._fresh()
            if e in self.inits:
                st["a6"] = ("lib", EXEC)
            work.append((e, st))
        self._drain(work)
        if self.a4_start is not None:
            self.a4 = self.a4_start
        else:
            self.a4 = self.a4_values.pop() if len(self.a4_values) == 1 else None

    def _flow_more(self, addr: int) -> None:
        self.a.functions.add(addr)
        self._drain(deque([(addr, self._fresh())]))

    def _fresh(self) -> State:
        """Zustand am Anfang einer Funktion ohne bekannten Aufrufer."""
        return {"a4": ("addr", self.a4)} if self.a4 is not None else {}

    def _drain(self, work: deque) -> None:
        a = self.a
        while work:
            addr, st = work.popleft()
            while True:
                old = self.states.get(addr)
                if old is not None:
                    new = {k: v for k, v in old.items() if st.get(k) == v}
                    if len(new) == len(old):
                        break
                    st = new
                elif addr in self.covered:
                    break  # mitten in einem anderen Befehl
                i = self.insn(addr)
                if i is None or not self.in_code(addr):
                    break
                self.states[addr] = dict(st)
                a.insns[addr] = i
                self.covered.update(range(addr, addr + i.size))
                st = self._step(i, dict(st))
                if i.target is not None and self.in_code(i.target):
                    if i.call:
                        a.functions.add(i.target)
                        # Nur Adressen und Libraries in Adressregistern erreichen die Funktion
                        work.append((i.target, self._fresh() | {k: v for k, v in st.items() if k[0] == "a"}))
                    else:
                        work.append((i.target, dict(st)))
                if i.indirect and i.op & 0xFFFF == 0x4EFB:
                    for t in self._jumptable(i):
                        work.append((t, dict(st)))
                if i.call:
                    self._clobber(i, st)
                if i.ends:
                    break
                addr += i.size

    def _jumptable(self, i: Insn) -> list[int]:
        """jmp x(pc,dn.w): Tabelle aus Sprungbefehlen oder aus Wort-Offsets."""
        base = i.pcref
        if not self.in_code(base):
            return []
        prev = [self.a.insns.get(i.addr - n) for n in (4, 2, 6, 8)]
        for q in prev:
            # move.w tabelle(pc,dn.w),dm unmittelbar davor
            if q and q.op & 0xF1FF == 0x303B and q.pcref is not None:
                out, pos, stop = [], q.pcref, None
                while len(out) < 1024 and (stop is None or pos < stop):
                    w = self.p.u16(pos)
                    if w is None or pos in self.a.insns:
                        break
                    t = base + s16(w)
                    if not self.in_code(t) or self.insn(t) is None:
                        break
                    if t > pos:
                        stop = t if stop is None else min(stop, t)
                    out.append(t)
                    pos += 2
                if out:
                    self.a.tables[q.pcref] = (base, len(out))
                return out
        out, pos = [], base
        while len(out) < 1024:
            j = self.insn(pos)
            if j is None or not (j.op >> 8 == 0x60 or j.op in (0x4EFA, 0x4EF9)):
                break
            out.append(pos)
            pos += j.size
        return out

    def _candidates(self) -> list[int]:
        """Moegliche Funktionen, die der Kontrollfluss nicht erreicht hat."""
        p, out = self.p, []
        for r in sorted(p.relocs):
            v = p.u32(r)
            if v is not None and self.in_code(v) and v not in self.a.insns:
                out.append(v)
        for i in list(self.a.insns.values()):
            if i.pcref is not None and i.op & 0xF1C0 == 0x41C0 or i.op == 0x487A and i.pcref is not None:
                if self.in_code(i.pcref) and i.pcref not in self.a.insns:
                    out.append(i.pcref)
        # Prologe hinter einem Funktionsende
        for s in p.segments:
            if s.kind != "CODE":
                continue
            for off in range(0, s.initialized - 3, 2):
                w = s.data[off] << 8 | s.data[off + 1]
                if s.base + off in self.covered:
                    continue
                # Einzelne bra.w ausserhalb von Code: Sprungtabelle eines Moduls
                if w == 0x6000 and self.in_code(s.base + off + 2 + s16(p.u16(s.base + off + 2))):
                    out.append(s.base + off)
                if w & 0xFFF8 == 0x4E50 or w in (0x48E7, 0x2F0E, 0x2F0A, 0x2F0B, 0x2F02, 0x2F07):
                    prev = {int.from_bytes(s.data[off - k:off - k + 2], "big") for k in (2, 4) if off >= k}
                    if prev & RTS or s.base + off - 2 in self.covered:
                        out.append(s.base + off)
        return out

    # -- Datenfluss --------------------------------------------------------
    def _load(self, ea, st: State):
        if ea is None:
            return None
        kind, v = ea
        if kind == "reg":
            return st.get(v)
        if kind == "imm":
            return ("addr", v)
        lib = self.a.libvars.get(v)
        return ("lib", lib) if lib else None

    def _step(self, i: Insn, st: State) -> State:
        op, hi = i.op, i.op >> 12
        if hi == 2 or hi in (1, 3):  # MOVE
            size = {1: 1, 2: 4, 3: 2}[hi]
            src = _src_ea(self.p, i, st, size)
            val = self._load(src, st) if size == 4 else None
            dm, dr = op >> 6 & 7, op >> 9 & 7
            if src is None and size == 4 and dm == 1 and dr == 6 and op >> 3 & 7 in (2, 5):
                lib = self.fields.get(s16(self.p.u16(i.addr + 2)) if op >> 3 & 7 == 5 else 0)
                val = ("lib?", lib) if lib else None
            if dm == 1 and dr == 6:  # merken, woher a6 kommt, falls spaeter klar wird, was es ist
                if src and src[0] == "mem" and size == 4:
                    st["a6src"] = ("var", src[1])
                elif src is None and op >> 3 & 7 in (2, 5):
                    st["a6src"] = ("field", s16(self.p.u16(i.addr + 2)) if op >> 3 & 7 == 5 else 0)
                else:
                    st.pop("a6src", None)
            sreg = op >> 3 & 7, op & 7
            for m, r in (sreg, (dm, dr)):
                if m in (3, 4):
                    st.pop(f"a{r}", None)
            if dm in (0, 1):
                self._set(st, f"{'da'[dm]}{dr}", val)
            elif size == 4 and val:
                ext = i.addr + 2 + ea_size(*sreg, 4)
                dst = _ea(self.p, i.addr, dm, dr, ext, st, 4)
                if dst and dst[0] == "mem" and val[0] == "lib" and dst[1] != 4:
                    have = self.a.libvars.get(dst[1], val[1])
                    self.a.libvars[dst[1]] = val[1] if have == val[1] else None
                elif dst is None and val[0] == "lib" and dm in (2, 5) and dr != 7:
                    off = s16(self.p.u16(ext)) if dm == 5 else 0
                    have = self.fields.get(off, val[1])
                    self.fields[off] = val[1] if have == val[1] else None
        elif op & 0xF1C0 == 0x41C0:  # LEA
            ea = _src_ea(self.p, i, st, 4)
            r = f"a{op >> 9 & 7}"
            if op == 0x49EC and "a4" in st:  # lea x(a4),a4: vorher war es ein Zwischenwert
                self.a4_values.discard(st["a4"][1])
            self._set(st, r, ("addr", ea[1]) if ea and ea[0] == "mem" else None)
            if r == "a4" and r in st:
                self.a4_values.add(st[r][1])
                # C-Startcode laedt die Small-Data-Basis mit einer relozierten Adresse
                if op == 0x49F9 and i.addr + 2 in self.p.relocs and self.p.entries \
                        and 0 <= i.addr - self.p.entries[0] < 64:
                    self.a4_start = st[r][1]
        elif op & 0xFFF8 in (0x4E50, 0x4E58):  # LINK/UNLK
            st.pop(f"a{op & 7}", None)
        elif op & 0xFF80 == 0x4C80:  # MOVEM aus dem Speicher
            mask = self.p.u16(i.addr + 2) or 0
            for n in range(16):
                if mask >> n & 1:
                    st.pop(f"{'da'[n >> 3]}{n & 7}", None)
        elif op & 0xF1F8 in (0xC140, 0xC148, 0xC188):  # EXG
            f = op & 0x1F8
            x = f"{'a' if f == 0x148 else 'd'}{op >> 9 & 7}"
            y = f"{'d' if f == 0x140 else 'a'}{op & 7}"
            vx, vy = st.get(x), st.get(y)
            self._set(st, x, vy)
            self._set(st, y, vx)
        elif hi in (9, 0xD) and op >> 6 & 3 == 3:  # SUBA/ADDA
            st.pop(f"a{op >> 9 & 7}", None)
        elif hi == 5 and op >> 6 & 3 != 3 and op >> 3 & 7 == 1:  # ADDQ/SUBQ an
            st.pop(f"a{op & 7}", None)
        elif not (i.target or i.call or i.ends or op & 0xFFC0 in (0x4A80, 0x4A40, 0x4A00)):
            # Datenregister: im Zweifel vergessen; Vorinkrement aendert Adressregister
            if op >> 3 & 7 in (3, 4):
                st.pop(f"a{op & 7}", None)
            if hi in (0, 4, 5, 0xE) and op >> 3 & 7 == 0 or hi == 0xE:
                st.pop(f"d{op & 7}", None)
            if hi in (7, 8, 9, 0xC, 0xD):
                st.pop(f"d{op >> 9 & 7}", None)
                if op >> 3 & 7 == 0:
                    st.pop(f"d{op & 7}", None)
        return st

    @staticmethod
    def _set(st: State, reg: str, val) -> None:
        if val:
            st[reg] = val
        else:
            st.pop(reg, None)

    def _lvo(self, i: Insn, st: State) -> int | None:
        """Offset bei jsr/jmp -n(a6)."""
        if i.op in (0x4EAE, 0x4EEE):
            d = s16(self.p.u16(i.addr + 2))
            if d < 0 and d % 6 == 0:
                return -d
        return None

    def _clobber(self, i: Insn, st: State) -> None:
        """Wirkung eines Aufrufs: d0/d1/a0/a1 sind danach unbekannt."""
        result = None
        off = self._lvo(i, st)
        a1 = st.get("a1")
        if off in (408, 552) and a1 and a1[0] == "addr":  # OldOpenLibrary, OpenLibrary
            name = cstring(self.p, a1[1])
            if name and name.endswith(".library"):
                result = ("lib", name)
                if "a6" not in st and "a6src" in st:  # dann muss a6 SysBase sein
                    kind, where = st["a6src"]
                    (self.fields if kind == "field" else self.a.libvars).setdefault(where, EXEC)
        elif off is None:
            result = self._wrapper_result(i)
        for r in ("d0", "d1", "a0", "a1"):
            st.pop(r, None)
        if result:
            st["d0"] = result

    def _wrapper_result(self, i: Insn):
        """OpenLibrary ueber eine C-Huelle: kurz vorher wird 'x.library' auf den Stack gelegt."""
        addr = i.addr
        for back in range(2, 22, 2):
            q = self.a.insns.get(addr - back)
            if q is None:
                continue
            if q.call or q.ends:
                return None
            ref = q.pcref if q.op == 0x487A else self.p.u32(q.addr + 2) if q.op in (0x4879, 0x2F3C) else None
            if q.op == 0x486C and self.a4 is not None:
                ref = self.a4 + s16(self.p.u16(q.addr + 2))
            if ref is not None:
                name = cstring(self.p, ref)
                if name and name.endswith(".library"):
                    return ("lib", name)
        return None

    # -- Beschriftung ------------------------------------------------------
    def _annotate(self) -> None:
        a, p = self.a, self.p
        labels = a.labels
        for e in p.entries:
            labels.setdefault(e, "start")
        for f in sorted(a.functions):
            labels.setdefault(f, f"sub_{f:x}")
        for lv, name in a.libvars.items():
            if name and p.segment(lv):
                labels.setdefault(lv, name.split(".")[0].capitalize() + "Base")
        for i in a.insns.values():
            for t in (i.target, i.pcref):
                if t is not None and p.segment(t):
                    a.xrefs.setdefault(t, set()).add(i.addr)
        for r in p.relocs:
            v = p.u32(r)
            if v is not None and p.segment(v):
                a.xrefs.setdefault(v, set()).add(r)
        for t, (base, n) in a.tables.items():
            labels.setdefault(t, f"tab_{t:x}")
            labels.setdefault(base, f"loc_{base:x}")
            for k in range(n):
                v = base + s16(p.u16(t + 2 * k))
                labels.setdefault(v, f"loc_{v:x}")
        for addr, i in a.insns.items():
            c = self._comment(i, self.states.get(addr, {}))
            if c:
                a.comments[addr] = c
        for t in a.xrefs:
            if t in a.insns:
                labels.setdefault(t, f"loc_{t:x}")
            elif cstring(p, t):
                labels.setdefault(t, f"str_{t:x}")
            else:
                labels.setdefault(t, f"dat_{t:x}")
        seen: dict[str, int] = {}
        for addr in sorted(labels):  # doppelte Namen eindeutig machen
            n = re.sub(r"[^\w.@]", "_", labels[addr]) or "_"
            labels[addr] = n if seen.setdefault(n, addr) == addr else f"{n}_{addr:x}"

    def _describe(self, addr: int) -> str | None:
        reg = register_name(addr)
        if reg:
            return reg
        if addr == 4:
            return "SysBase"
        text = cstring(self.p, addr)
        if text and addr not in self.a.insns:
            return '"' + "".join(c if c.isprintable() else "." for c in text[:48]) + '"'
        return self.a.labels.get(addr)

    def _comment(self, i: Insn, st: State) -> str | None:
        off = self._lvo(i, st)
        if off:
            self.a.os_calls += 1
            v = st.get("a6")
            if v and v[0] in ("lib", "lib?"):
                hit = lvo_name(v[1], off)
                if hit:
                    self.a.named_calls += 1
                    self.a.calls[i.addr] = (v[1], off)
                    mark = " ?" if v[0] == "lib?" else ""
                    return f"{v[1].split('.')[0]}/{hit[0]}({', '.join(hit[1])}){mark}"
                if v[0] == "lib":
                    return f"{v[1]} LVO -{off}"
            return f"LVO -{off} (Library unbekannt)"
        if i.target is not None:
            return None
        out = []
        for ea in self._operands(i, st):
            if ea[0] == "mem" or ea[0] == "imm" and i.addr + 2 in self.p.relocs:
                d = self._describe(ea[1])
                if d and d not in out:
                    out.append(d)
        return ", ".join(out) or None

    def _operands(self, i: Insn, st: State):
        op, hi = i.op, i.op >> 12
        mode, reg = op >> 3 & 7, op & 7
        size = 4
        if hi in (1, 2, 3):
            size = {1: 1, 2: 4, 3: 2}[hi]
            ext2 = i.addr + 2 + ea_size(mode, reg, size)
            eas = [_ea(self.p, i.addr, mode, reg, i.addr + 2, st, size),
                   _ea(self.p, i.addr, op >> 6 & 7, op >> 9 & 7, ext2, st, size)]
        elif hi in (0, 4, 5, 8, 9, 0xB, 0xC, 0xD, 0xE):
            if hi == 0 and not op & 0x100:  # Immediate steht vor der Adresse
                size = {0: 1, 1: 2, 2: 4, 3: 2}[op >> 6 & 3]
                ext = i.addr + (6 if size == 4 and op >> 8 != 8 else 4)
            else:
                ext = i.addr + (4 if op & 0xFB80 == 0x4880 and mode else 2)
            if hi == 0xE and op >> 6 & 3 != 3:
                return []
            eas = [_ea(self.p, i.addr, mode, reg, ext, st, 2)]
        else:
            return []
        return [e for e in eas if e and e[0] != "reg"]


def analyze(prog: Program, entry_state: State | None = None) -> Analysis:
    return Analyzer(prog, entry_state).run()


# -- Ausgabe ---------------------------------------------------------------

def _operand_text(a: Analysis, i: Insn) -> str:
    text = i.text
    if i.target is not None:
        name = a.labels.get(i.target)
        if name:
            head, sep, _ = text.rpartition(",")
            suffix = "(pc)" if i.op in (0x4EBA, 0x4EFA) else ""
            text = head + sep + name + suffix
        return text
    if i.pcref is not None and i.pcref in a.labels:
        text = re.sub(r"\$[0-9a-f]+\(pc", lambda _: a.labels[i.pcref] + "(pc", text)
    for r in range(i.addr + 2, i.addr + i.size - 3, 2):
        if r in a.prog.relocs:
            v = a.prog.u32(r)
            if v in a.labels:
                text = re.sub(rf"\${v:x}(\.l)?(?![0-9a-f])", lambda _: a.labels[v], text, count=1)
    return text


def _db_string(raw: bytes) -> str:
    out, cur = [], ""
    for b in raw:
        if 32 <= b < 127 and b != 34:
            cur += chr(b)
        else:
            if cur:
                out.append(f'"{cur}"')
                cur = ""
            out.append(str(b))
    if cur:
        out.append(f'"{cur}"')
    return ",".join(out)


def looks_packed(p: Program) -> bool:
    """Komprimierte Daten haben fast 8 Bit Entropie pro Byte, 68000-Code etwa 5 bis 6,5."""
    raw = b"".join(bytes(s.data[:s.initialized]) for s in p.segments)
    if len(raw) < 4096:
        return False
    n = len(raw)
    return -sum(c / n * math.log2(c / n) for c in Counter(raw).values()) > 7.6


def listing(a: Analysis, title: str = "") -> str:
    p = a.prog
    out: list[str] = []
    ncode = sum(i.size for i in a.insns.values())
    total = sum(s.initialized for s in p.segments if s.kind == "CODE")
    out.append(f"; {title}")
    out.append(f"; {len(a.functions)} Funktionen, {ncode} von {total} Bytes der Code-Hunks als Code erkannt")
    out.append(f"; {a.named_calls} von {a.os_calls} OS-Aufrufen benannt")
    out += [f"; Warnung: {w}" for w in p.warnings]
    if a.bcpl:
        out.append("; BCPL-Programm: Aufrufe laufen ueber a5 (Aufruf) und a2 (globaler Vektor)")
    if looks_packed(p):
        out.append("; Warnung: Inhalt ist vermutlich gepackt, hier steht dann nur der Entpacker")

    def line(addr: int, body: str, comment: str | None = None) -> None:
        text = f"\t{body}"
        pad = max(1, 44 - len(body))
        note = f"{addr:06x}" + (f"  {comment}" if comment else "")
        out.append(f"{text}{' ' * pad}; {note}")

    code = sorted(a.insns)
    for n, s in enumerate(p.segments):
        mem = f",{s.memory}" if s.memory else ""
        out += ["", f"\tSECTION hunk{n},{s.kind}{mem}", ""]
        marks = sorted(x for x in a.labels if s.base <= x <= s.end)
        stops = sorted({*marks, *(r for r in p.relocs if s.base <= r < s.end),
                        *(t for t in a.tables if s.base <= t < s.end), s.end})
        k, addr = 0, s.base
        while addr < s.end:
            if addr in a.labels:
                if addr in a.functions:
                    callers = sorted(x for x in a.xrefs.get(addr, ()) if x in a.insns)
                    out.append("")
                    out.append("; " + "-" * 60)
                    if callers:
                        more = f" und {len(callers) - 6} weitere" if len(callers) > 6 else ""
                        out.append("; aufgerufen von " + ", ".join(f"{c:x}" for c in callers[:6]) + more)
                    if addr in a.guessed:
                        out.append("; vermutet: kein direkter Aufruf gefunden")
                out.append(f"{a.labels[addr]}:")
            i = a.insns.get(addr)
            if i:
                # Marken mitten im Befehl (selbstmodifizierender Code)
                for m in range(addr + 1, addr + i.size):
                    if m in a.labels:
                        out.append(f"{a.labels[m]} EQU *+{m - addr}")
                line(addr, f"{i.mnemonic}\t{_operand_text(a, i)}".rstrip(), a.comments.get(addr))
                addr += i.size
                continue
            while k < len(stops) and stops[k] <= addr:
                k += 1
            end = stops[k] if k < len(stops) else s.end
            j = bisect_left(code, addr)
            if j < len(code):
                end = min(end, code[j])
            if addr in a.tables:
                base, cnt = a.tables[addr]
                for _ in range(cnt):
                    v = base + s16(p.u16(addr))
                    line(addr, f"dc.w\t{a.labels.get(v, hex(v))}-{a.labels[base]}")
                    addr += 2
                    if addr in a.labels or addr in a.insns:
                        break
                continue
            if addr in p.relocs:
                v = p.u32(addr)
                line(addr, f"dc.l\t{a.labels.get(v, f'${v:x}')}")
                addr += 4
                continue
            if addr - s.base >= s.initialized:
                line(addr, f"ds.b\t{end - addr}")
                addr = end
                continue
            end = min(end, s.base + s.initialized)
            text = cstring(p, addr)
            if text and addr + len(text) + 1 <= end:
                raw = text.encode("latin-1") + b"\0"
                for o in range(0, len(raw), 60):
                    line(addr + o, "dc.b\t" + _db_string(raw[o:o + 60]))
                addr += len(raw)
                continue
            raw = p.read(addr, min(16 - addr % 16, end - addr))
            if not addr & 1 and len(raw) % 2 == 0:
                body = "dc.w\t" + ",".join(f"${raw[x]:02x}{raw[x + 1]:02x}" for x in range(0, len(raw), 2))
            else:
                body = "dc.b\t" + ",".join(f"${b:02x}" for b in raw)
            asc = "".join(chr(b) if 32 <= b < 127 else "." for b in raw)
            line(addr, body, asc)
            addr += len(raw)
        if s.end in a.labels and not p.segment(s.end):
            out.append(f"{a.labels[s.end]}:")
    return "\n".join(out) + "\n"
