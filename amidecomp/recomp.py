"""Statischer Uebersetzer: 68000-Maschinencode nach C.

Eingabe sind Codebilder (`Layer`): Bytes, Befehlsadressen und veraenderliche Bytes. Zur Laufzeit
gilt ein uebersetztes Stueck nur, solange der Speicher noch genau diese Bytes enthaelt; sonst
uebernimmt der Interpreter. Nachgeladener und selbstveraendernder Code braucht so keine Sonderfaelle.
"""
from __future__ import annotations

import re
from bisect import bisect_left
from collections.abc import Iterable
from dataclasses import dataclass, field, replace

from .m68k2c import ALL, CC, CC_READS, Illegal, Literal, Symbolic, emit, length020

SEEN = 10        # Bytes je Befehl im Protokoll
MAX_CHUNK = 300  # Befehle je C-Funktion, haelt den Compiler schnell


@dataclass
class Layer:
    mem: dict[int, int] = field(default_factory=dict)      # Adresse -> Byte
    insns: set[int] = field(default_factory=set)
    variable: set[int] = field(default_factory=set)        # zur Laufzeit gelesene Operandenbytes
    ahead: dict[int, set[int]] = field(default_factory=dict)  # Bytes, die hinter Befehlen gesehen wurden
    split: set[int] = field(default_factory=set)           # Bloecke, die fuer sich allein gelten sollen
    single: set[int] = field(default_factory=set)          # im Einzelschritt (Trace-Bit) gelaufen: genau ein Befehl je Stueck
    trap: set[int] = field(default_factory=set)            # ungueltige Befehle: loesen nur ihre Ausnahme aus
    aga: bool = False                                      # 68020

    def word(self, a: int) -> int:
        return self.mem[a] << 8 | self.mem[a + 1]


def _target(op: int, addr: int, word) -> int | None:
    if op >> 12 == 6:
        d = op & 0xFF
        if d:
            return addr + 2 + ((d ^ 0x80) - 0x80) & 0xFFFFFF
    elif op & 0xF0F8 != 0x50C8:
        return None
    return addr + 2 + ((word(addr + 2) ^ 0x8000) - 0x8000) & 0xFFFFFF


def _known(op: int) -> bool:
    try:
        emit(Symbolic(op))
        return True
    except Illegal:
        return False


def _emit(layer: Layer, addr: int, need: bool = True) -> Literal:
    x = _emit_any(layer, addr, need)
    if x.pos - addr > SEEN:
        raise Illegal      # laenger als das Protokoll: Interpreter
    return x


def _emit020(layer: Layer, x: Literal, op: int, addr: int) -> Literal:
    """Befehle, die nur der 68020 kennt: Aufruf der C-Routine mit festem Opcode"""
    size = length020(op, layer.word, addr)
    if size is None:
        raise Illegal
    x.out, x.n, x.pos, x.cycles = [], 0, addr + size, 0     # die Takte zaehlt op020
    x.flags(reads=ALL)
    x.add(f"c->pc = {addr + 2:#x}; if (!op020(c, {op:#x})) {{ c->pc = {addr:#x}; exception(c, 4); return; }}")
    x.add(f"if (c->pc != {x.pos:#x}) return;")
    x.ends = op == 0x4E74
    return x


def _emit_any(layer: Layer, addr: int, need: bool = True) -> Literal:
    op = layer.word(addr)
    if addr in layer.variable or addr + 1 in layer.variable:
        raise Illegal
    if layer.aga and op & 0xF0FF == 0x60FF:                 # bra.l, bsr.l, bcc.l
        if any(addr + i in layer.variable for i in range(2, 6)):
            raise Illegal
        t = addr + 2 + (layer.word(addr + 2) << 16 | layer.word(addr + 4)) & 0xFFFFFF
        if t & 1:
            raise Illegal
        x = Literal(op, addr, layer.word, layer.variable, t)
        x.cycles, x.need = 12, need
        k = op >> 8 & 15
        x.pos = addr + 6
        if k == 1:
            x.ends = True
            x.add(f"CALL({t:#x}, {x.pos:#x});")
        else:
            x.flags(reads=CC_READS[k])
            x.branch(None if k == 0 else CC[k], False)
        return x
    t = _target(op, addr, layer.word)
    if t is not None and (op & 0xFF == 0 or op >> 12 == 5) and (addr + 2 in layer.variable or addr + 3 in layer.variable):
        t = None       # veraendertes Sprungziel: wird zur Laufzeit gelesen
    if t is not None and t & 1:
        raise Illegal
    x = Literal(op, addr, layer.word, layer.variable, t)
    x.need, x.aga = need, layer.aga
    if addr in layer.trap:
        x.pos, x.cycles, x.ends = addr + 2, 34, True
        x.add(f"c->pc = {addr:#x}; exception(c, {10 if op >> 12 == 10 else 11 if op >> 12 == 15 else 4}); return;")
        return x
    try:
        emit(x)
    except Illegal:
        if not layer.aga:
            raise
        return _emit020(layer, x, op, addr)
    return x


def load_trace(text: str, aga: bool = False) -> list[Layer]:
    """Liest das Protokoll der Laufzeit: je Zeile Adresse und 10 Bytes ab dem ausgefuehrten Befehl.
    "! Adresse": hier war das uebersetzte Stueck veraltet, weil sich Bytes in seiner Nachbarschaft geaendert hatten."""
    seen: dict[int, dict[bytes, None]] = {}
    split: set[int] = set()
    single: set[int] = set()
    for line in text.splitlines():
        a, _, b = line.partition(" ")
        if a == "!":
            split.add(int(b, 16))
        elif a == "*":
            single.add(int(b, 16))
        elif b:
            seen.setdefault(int(a, 16), {})[bytes.fromhex(b)] = None
    layers: list[Layer] = []
    for addr in sorted(seen):
        forms: dict[int, list[bytes]] = {}
        for b in seen[addr]:
            forms.setdefault(b[0] << 8 | b[1], []).append(b)
        for op, variants in forms.items():
            probe = Layer(dict(enumerate(variants[0], addr)), aga=aga)
            try:
                size = _emit(probe, addr).pos - addr
            except KeyError:                     # laenger als die mitgeschriebenen Bytes
                continue
            except Illegal:
                if _known(op) or (aga and (op & 0xF0FF == 0x60FF or length020(op, lambda a: 0, addr) is not None)):
                    continue
                probe.trap.add(addr)
                size = 2
            data = variants[0][:size]
            var = {addr + i for i in range(size) if len({v[i] for v in variants}) > 1}
            # Folgebytes frueherer Befehle zeigen, zu welcher Fassung des Speichers dieser gehoert
            best, rank = None, -1
            for lay in layers:
                if any(lay.mem.get(addr + i, v) != v and addr + i not in var for i, v in enumerate(data)):
                    continue
                seen_ahead = [lay.ahead.get(addr + i) for i in range(size)]
                if any(h and data[i] not in h and addr + i not in var for i, h in enumerate(seen_ahead)):
                    continue
                r = sum(1 for h in seen_ahead if h)
                if r > rank:
                    best, rank = lay, r
            lay = best
            if lay is None:
                lay = Layer(aga=aga)
                layers.append(lay)
            for v in variants:
                for i in range(size, len(v)):
                    lay.ahead.setdefault(addr + i, set()).add(v[i])
            lay.mem.update(enumerate(data, addr))
            lay.insns.add(addr)
            lay.trap |= probe.trap
            lay.variable |= var
    for lay in layers:
        lay.split, lay.single = split, single
    _isolate(layers)
    return layers


def _isolate(layers: list[Layer]) -> None:
    """Selbstveraendernder Code: Hat ein Befehl mehrere Fassungen, seine Nachbarn aber nicht, bekommt er ein eigenes Stueck."""
    where: dict[int, list[Layer]] = {}
    for lay in layers:
        for a in lay.insns:
            where.setdefault(a, []).append(lay)
    alone: set[int] = set()
    for a, group in where.items():
        if len(group) < 2:
            continue
        for lay in group:
            near = [lay.mem.get(a + d) for d in (-2, -1)]
            if None in near:
                continue
            if any(other is not lay and all(other.mem.get(a + d, n) == n for d, n in zip((-2, -1), near)) for other in group):
                alone.add(a)
                break
    for lay in layers:
        lay.split = lay.split | alone


def from_analysis(data: bytes, base: int, addrs: Iterable[int], variable: Iterable[int] = ()) -> Layer:
    lay = Layer(dict(enumerate(data, base)), set(addrs), set(variable))
    return lay


class Translator:
    def __init__(self) -> None:
        self.code: list[str] = []
        self.chunks: list[str] = []
        self.entries: list[str] = []
        self.count = self.skipped = 0

    def add(self, layer: Layer) -> None:
        items: dict[int, Literal] = {}
        for a in sorted(layer.insns):
            try:
                if a & 1:
                    raise Illegal
                items[a] = _emit(layer, a)
            except (Illegal, KeyError):
                self.skipped += 1
        # ueberlappende Befehle (Sprung mitten in einen anderen): der spaetere kommt in ein eigenes Stueck
        order, last, inner = [], -1, set()
        for a in sorted(items):
            if a >= last:
                order.append(a)
                last = items[a].pos
            else:
                inner.add(a)
        have = set(order)
        leaders = {x.target for a in order if (x := items[a]).target is not None}
        runs: list[list[int]] = []
        for a in order:
            if not runs or items[runs[-1][-1]].pos != a or len(runs[-1]) >= MAX_CHUNK:
                runs.append([])
            runs[-1].append(a)
        for run in runs:
            leaders.add(run[0])
            leaders |= {items[a].pos for a in run if items[a].ends or items[a].target is not None}
        # Ziele von jsr/lea/Rueckkehradressen sind ohnehin Blockanfaenge oder landen im Interpreter;
        # jede bekannte Einsprungadresse aus Konstanten wird deshalb zusaetzlich Anfang.
        for a in order:
            for s in items[a].out:
                if m := re.match(r"CALL\((0x[0-9a-f]+),", s):
                    leaders.add(int(m.group(1), 16))
        for run in runs:
            for part in self._parts(layer, run, leaders):
                leaders.add(part[0])
                self._chunk(layer, items, part, leaders & have)
        if inner:
            self.add(replace(layer, insns=inner))

    @staticmethod
    def _parts(layer: Layer, run: list[int], leaders: set[int]) -> list[list[int]]:
        """Trennt Bloecke ab, die fuer sich allein gelten sollen."""
        blocks: list[list[int]] = []
        for a in run:
            if not blocks or a in leaders or a in layer.split or a in layer.single or blocks[-1][-1] in layer.single or blocks[-1][-1] in layer.split:
                blocks.append([])
            blocks[-1].append(a)
        parts: list[list[int]] = []
        glue = False
        for b in blocks:
            single = any(a in layer.split or a in layer.single for a in b)
            if glue and not single:
                parts[-1] += b
            else:
                parts.append(b)
            glue = not single
        return parts

    def _chunk(self, layer: Layer, items: dict, run: list[int], leaders: set[int]) -> None:
        n = len(self.chunks)
        inside = set(run) & leaders
        blocks: list[list[int]] = []
        for a in run:
            if a in inside:
                blocks.append([])
            blocks[-1].append(a)
        body, middle = [], []
        for block in blocks:
            live, text = set("XNZVC"), []
            for a in reversed(block):
                x = items[a]
                if x.writes and not x.writes & live:
                    x = _emit(layer, a, need=False)
                live = (live - x.writes) | x.reads
                text.append((f"I{a:x}: " if a != block[0] else "") + self._statement(x, inside, run))
            takte = (lambda a: items[a].cycles // 4) if layer.aga else (lambda a: items[a].cycles)     # wie CYC in cpu.h
            cost = rest = sum(map(takte, block))
            for a in block[1:]:                   # auch mitten im Block einsteigen: nur die restlichen Takte zaehlen
                rest -= takte(self._before(block, a))
                middle.append(f"case {a:#x}: c->cyc -= {rest}; goto I{a:x};")
            body.append(f"L{block[0]:x}: BLOCK({block[0]:#x}, {cost});")
            body += reversed(text)
        end = items[run[-1]].pos
        start = run[0]
        cases = " ".join([*(f"case {a:#x}: goto L{a:x};" for a in sorted(inside)), *middle])
        self.code.append(f"void f{n}(Cpu *c) {{ /* {start:#x}-{end:#x} */\nswitch (c->pc) {{ {cases} default: return; }}\n"
                         + "\n".join(body) + f"\nc->pc = {end:#x};\n}}")
        data = ",".join(str(layer.mem[a]) for a in range(start, end))
        self.code.append(f"const u8 b{n}[] = {{{data}}};")
        var = sorted(a - start for a in range(start, end) if a in layer.variable)
        self.code.append(f"const u16 v{n}[] = {{{','.join(map(str, [*var, 0xFFFF]))}}};")
        self.chunks.append(f"{{{start:#x},{end:#x},f{n},b{n},v{n},{int(len(run) == 1)}}}")
        self.entries += [f"{{{a:#x},{n}}}" for a in run]
        self.count += len(run)

    @staticmethod
    def _before(block: list[int], a: int) -> int:
        return block[bisect_left(block, a) - 1]

    @staticmethod
    def _statement(x: Literal, inside: set[int], run: list[int]) -> str:
        out = []
        for s in x.out:
            i = s.find("GO(")
            if i >= 0:
                t = int(s[i + 3:s.index(")", i)], 16)
                s = s[:i] + (f"goto L{t:x}" if t in inside else f"JUMP({t:#x})") + s[s.index(")", i) + 1:]
            out.append(s)
        return f"/* {x.addr:x} */ {{ {' '.join(out)} }}"

    def units(self, size: int = 600_000) -> dict[str, str]:
        """Dieselbe Quelle in Stuecken, die sich gleichzeitig uebersetzen lassen."""
        head = '#include "cpu_ops.h"\n#include "recomp.h"\n'
        parts, length = [[]], 0
        for i in range(0, len(self.code), 3):
            text = self.code[i:i + 3]
            if length > size:
                parts.append([])
                length = 0
            parts[-1] += text
            length += sum(map(len, text))
        out = {f"code{i}.c": head + "\n".join(p) + "\n" for i, p in enumerate(parts)}
        full = Translator()
        full.chunks, full.entries = self.chunks, self.entries
        full.code = [f"void f{n}(Cpu *c); extern const u8 b{n}[]; extern const u16 v{n}[];" for n in range(len(self.chunks))]
        out["code.c"] = full.source()
        return out

    def source(self) -> str:
        return "\n".join([
            "/* Automatisch uebersetzt von amidecomp, nicht bearbeiten */", '#include "cpu_ops.h"', '#include "recomp.h"',
            *self.code,
            "const Chunk chunks[] = {" + ",\n".join([*self.chunks, "{0,0,0,0,0,0}"]) + "};",
            f"const int n_chunks = {len(self.chunks)};",
            "const Entry entries[] = {" + ",".join([*self.entries, "{0,0}"]) + "};",
            f"const int n_entries = {len(self.entries)};", ""])
