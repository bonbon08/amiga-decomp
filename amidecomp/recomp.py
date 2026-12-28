"""Statischer Uebersetzer: 68000-Maschinencode nach C.

Eingabe sind Codebilder (`Layer`): Bytes, Befehlsadressen und veraenderliche Bytes. Zur Laufzeit
gilt ein uebersetztes Stueck nur, solange der Speicher noch genau diese Bytes enthaelt; sonst
uebernimmt der Interpreter. Nachgeladener und selbstveraendernder Code braucht so keine Sonderfaelle.
"""
from __future__ import annotations

from collections.abc import Iterable
from dataclasses import dataclass, field

from .m68k2c import Illegal, Literal, emit

MAX_CHUNK = 300  # Befehle je C-Funktion, haelt den Compiler schnell


@dataclass
class Layer:
    mem: dict[int, int] = field(default_factory=dict)      # Adresse -> Byte
    insns: set[int] = field(default_factory=set)
    variable: set[int] = field(default_factory=set)        # zur Laufzeit gelesene Operandenbytes
    ahead: dict[int, set[int]] = field(default_factory=dict)  # Bytes, die hinter Befehlen gesehen wurden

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


def _emit(layer: Layer, addr: int, need: bool = True) -> Literal:
    op = layer.word(addr)
    if addr in layer.variable or addr + 1 in layer.variable:
        raise Illegal
    t = _target(op, addr, layer.word)
    if t is not None and (t & 1 or (addr + 2 in layer.variable and (op & 0xFF == 0 or op >> 12 == 5))):
        raise Illegal  # veraendertes Sprungziel: Interpreter
    x = Literal(op, addr, layer.word, layer.variable, t)
    x.need = need
    emit(x)
    return x


def load_trace(text: str) -> list[Layer]:
    """Liest das Protokoll der Laufzeit: je Zeile Adresse und 10 Bytes ab dem ausgefuehrten Befehl."""
    seen: dict[int, dict[bytes, None]] = {}
    for line in text.splitlines():
        a, _, b = line.partition(" ")
        if b:
            seen.setdefault(int(a, 16), {})[bytes.fromhex(b)] = None
    layers: list[Layer] = []
    for addr in sorted(seen):
        forms: dict[int, list[bytes]] = {}
        for b in seen[addr]:
            forms.setdefault(b[0] << 8 | b[1], []).append(b)
        for op, variants in forms.items():
            probe = Layer(dict(enumerate(variants[0], addr)))
            try:
                size = _emit(probe, addr).pos - addr
            except Illegal:
                continue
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
                lay = Layer()
                layers.append(lay)
            for v in variants:
                for i in range(size, len(v)):
                    lay.ahead.setdefault(addr + i, set()).add(v[i])
            lay.mem.update(enumerate(data, addr))
            lay.insns.add(addr)
            lay.variable |= var
    return layers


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
        # ueberlappende Befehle: der fruehere gewinnt
        order, last = [], -1
        for a in sorted(items):
            if a >= last:
                order.append(a)
                last = items[a].pos
            else:
                self.skipped += 1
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
                if s.startswith("CALL(0x"):
                    leaders.add(int(s[5:].split(",")[0], 16))
        for run in runs:
            self._chunk(layer, items, run, leaders & have)

    def _chunk(self, layer: Layer, items: dict, run: list[int], leaders: set[int]) -> None:
        n = len(self.chunks)
        inside = set(run) & leaders
        blocks: list[list[int]] = []
        for a in run:
            if a in inside:
                blocks.append([])
            blocks[-1].append(a)
        body = []
        for block in blocks:
            live, text = set("XNZVC"), []
            for a in reversed(block):
                x = items[a]
                if x.writes and not x.writes & live:
                    x = _emit(layer, a, need=False)
                live = (live - x.writes) | x.reads
                text.append(self._statement(x, inside, run))
            cost = sum(items[a].cycles for a in block)
            body.append(f"L{block[0]:x}: BLOCK({block[0]:#x}, {cost});")
            body += reversed(text)
        end = items[run[-1]].pos
        start = run[0]
        cases = " ".join(f"case {a:#x}: goto L{a:x};" for a in sorted(inside))
        self.code.append(f"static void f{n}(Cpu *c) {{ /* {start:#x}-{end:#x} */\nswitch (c->pc) {{ {cases} default: return; }}\n"
                         + "\n".join(body) + f"\nc->pc = {end:#x};\n}}")
        data = ",".join(str(layer.mem[a]) for a in range(start, end))
        self.code.append(f"static const u8 b{n}[] = {{{data}}};")
        var = sorted(a - start for a in range(start, end) if a in layer.variable)
        self.code.append(f"static const u16 v{n}[] = {{{','.join(map(str, [*var, 0xFFFF]))}}};")
        self.chunks.append(f"{{{start:#x},{end:#x},f{n},b{n},v{n}}}")
        self.entries += [f"{{{a:#x},{n}}}" for a in sorted(inside)]
        self.count += len(run)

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

    def source(self) -> str:
        return "\n".join([
            "/* Automatisch uebersetzt von amidecomp, nicht bearbeiten */", '#include "cpu_ops.h"', '#include "recomp.h"',
            *self.code,
            "const Chunk chunks[] = {" + ",\n".join([*self.chunks, "{0,0,0,0,0}"]) + "};",
            f"const int n_chunks = {len(self.chunks)};",
            "const Entry entries[] = {" + ",".join([*self.entries, "{0,0}"]) + "};",
            f"const int n_entries = {len(self.entries)};", ""])
