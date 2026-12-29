"""68000-Befehle nach C. Dieselbe Beschreibung erzeugt uebersetzten Code und den Interpreter.

`Literal` kennt Register und Folgeworte als Konstanten (Uebersetzer), `Symbolic` liest sie zur
Laufzeit aus dem Opcode (Interpreter). Alles andere ist gemeinsam.
"""
from __future__ import annotations

CC = ["1", "0", "!c->c && !c->z", "c->c || c->z", "!c->c", "c->c", "!c->z", "c->z",
      "!c->v", "c->v", "!c->n", "c->n", "c->n == c->v", "c->n != c->v",
      "!c->z && c->n == c->v", "c->z || c->n != c->v"]
CC_READS = ["", "", "CZ", "CZ", "C", "C", "Z", "Z", "V", "V", "N", "N", "NV", "NV", "ZNV", "ZNV"]
BITS = {1: 8, 2: 16, 4: 32}
NZVC, ALL = "NZVC", "XNZVC"


class Illegal(Exception):
    pass


class Ea:
    def __init__(self, kind: str, expr: str):
        self.kind, self.expr = kind, expr  # d, a: Register; m: Adresse; i: Wert


class Base:
    """Gemeinsame Hilfen; `out` sammelt C-Anweisungen."""

    def __init__(self, op: int):
        self.op = op
        self.out: list[str] = []
        self.n = 0
        self.cycles = 4
        self.writes, self.reads = set(), set()
        self.need = True      # werden die Flags dieses Befehls gebraucht?
        self.ends = False

    def add(self, s: str) -> None:
        self.out.append(s)

    def var(self, expr: str, typ: str = "u32") -> str:
        name = "abcdefgh"[self.n] + "_"
        self.n += 1
        self.add(f"{typ} {name} = {expr};")
        return name

    def flags(self, writes: str = "", reads: str = "") -> None:
        self.writes |= set(writes)
        self.reads |= set(reads)

    # -- Adressierung ----------------------------------------------------
    def ea(self, mode: int, reg: int, size: int, r: str | None = None) -> Ea:
        r = r or self.ry()
        lng = 4 if size == 4 else 0
        if mode == 0:
            return Ea("d", f"c->d[{r}]")
        if mode == 1:
            return Ea("a", f"c->a[{r}]")
        step = 2 if size == 1 and reg == 7 else size
        if mode == 2:
            self.cycles += 4 + lng
            return Ea("m", f"c->a[{r}]")
        if mode == 3:
            self.cycles += 4 + lng
            v = self.var(f"c->a[{r}]")
            self.add(f"c->a[{r}] += {step};")
            return Ea("m", v)
        if mode == 4:
            self.cycles += 6 + lng
            self.add(f"c->a[{r}] -= {step};")
            return Ea("m", self.var(f"c->a[{r}]"))
        if mode == 5:
            self.cycles += 8 + lng
            return Ea("m", self.var(self.disp(f"c->a[{r}]")))
        if mode == 6:
            self.cycles += 10 + lng
            return Ea("m", self.var(self.index(f"c->a[{r}]")))
        if reg == 0:
            self.cycles += 8 + lng
            return Ea("m", self.const(self.abs16()))
        if reg == 1:
            self.cycles += 12 + lng
            return Ea("m", self.const(self.ext32()))
        if reg == 2:
            self.cycles += 8 + lng
            return Ea("m", self.const(self.pcdisp()))
        if reg == 3:
            self.cycles += 10 + lng
            return Ea("m", self.var(self.pcindex()))
        if reg == 4:
            self.cycles += 4 + lng
            return Ea("i", self.const(self.ext32() if size == 4 else self.ext16() if size == 2
                                      else self.ext8()))
        raise Illegal

    def const(self, s: str) -> str:
        """Konstanten bleiben im Ausdruck, Laufzeitwerte werden genau einmal gelesen."""
        return s if s.lstrip("-").startswith("0x") else self.var(s)

    def rd(self, e: Ea, size: int) -> str:
        if e.kind in "da":
            return e.expr if size == 4 else f"(u{BITS[size]}){e.expr}"
        return e.expr if e.kind == "i" else f"R{BITS[size]}({e.expr})"

    def wr(self, e: Ea, size: int, val: str) -> None:
        if e.kind == "d":
            self.add(f"{e.expr} = {val};" if size == 4 else f"SET{BITS[size]}({e.expr}, {val});")
        elif e.kind == "a":
            self.add(f"{e.expr} = {val};")
        else:
            self.add(f"W{BITS[size]}({e.expr}, {val});")

    def alu(self, fn: str, size: int, a: str, b: str, wr: str = ALL, rd: str = "") -> str:
        """Rechenoperation mit Flags, ohne Flags wenn niemand sie braucht."""
        self.flags(wr, rd)
        plain = {"add": "+", "sub": "-", "and": "&", "or": "|", "eor": "^"}
        if not self.need and fn in plain:
            return f"(u{BITS[size]})({a} {plain[fn]} {b})"
        return f"{fn}{BITS[size]}(c, {a}, {b})"

    def nz(self, size: int, v: str) -> None:
        self.flags(NZVC)
        if self.need:
            self.add(f"nz{BITS[size]}(c, {v});")


class Symbolic(Base):
    """Interpreter: Felder kommen aus op, Folgeworte aus dem Speicher ab c->pc."""
    literal = False

    def rx(self): return "X"
    def ry(self): return "Y"
    def quick(self): return "QUICK"
    def imm8(self): return "(u32)(i8)op"
    def vec(self): return "(op & 15)"
    def ext16(self): return "F16(c)"
    def ext8(self): return "(u8)F16(c)"
    def ext32(self): return "F32(c)"
    def abs16(self): return "(u32)(i16)F16(c)"
    def disp(self, b): return f"{b} + (i16)F16(c)"
    def index(self, b): return f"IDX(c, {b}, F16(c))"

    def pcdisp(self):
        v = self.var("c->pc")
        return f"{v} + (i16)F16(c)"

    def pcindex(self):
        v = self.var("c->pc")
        return f"IDX(c, {v}, F16(c))"

    def branch(self, cond: str | None, size8: bool) -> None:
        b = self.var("c->pc")
        d = "(i8)op" if size8 else self.var("(i16)F16(c)", "i32")
        self.add(f"c->pc = {b} + {d};" if cond is None else f"if ({cond}) c->pc = {b} + {d};")

    def bsr(self, size8: bool) -> None:
        b = self.var("c->pc")
        d = "(i8)op" if size8 else self.var("(i16)F16(c)", "i32")
        self.add(f"PUSH32(c->pc); c->pc = {b} + {d};")

    def jump(self, e: Ea) -> None:
        self.add(f"c->pc = {e.expr};")

    def call(self, e: Ea) -> None:
        t = self.var(e.expr)
        self.add(f"PUSH32(c->pc); c->pc = {t};")

    def stop_flow(self, stmt: str) -> None:
        self.add(stmt)

    def here(self) -> str:
        return "(c->pc - 2)"


class Literal(Base):
    """Uebersetzer: alles ist bekannt. `code(addr)` liefert ein Wort des Programms."""
    literal = True

    def __init__(self, op, addr, word, variable, target):
        super().__init__(op)
        self.addr, self.pos = addr, addr + 2
        self.word, self.variable, self.target = word, variable, target
        self.volatile: list[int] = []
        self.aga = False      # 68020: skalierte und lange Indexformen

    def rx(self): return str(self.op >> 9 & 7)
    def ry(self): return str(self.op & 7)
    def quick(self): return str(self.op >> 9 & 7 or 8)
    def imm8(self): return hex((self.op & 0xFF ^ 0x80) - 0x80 & 0xFFFFFFFF)
    def vec(self): return str(self.op & 15)

    def _w(self) -> tuple[int, bool]:
        p = self.pos
        self.pos += 2
        var = p in self.variable or p + 1 in self.variable
        if var:
            self.volatile.append(p)
        return self.word(p), var

    def ext16(self):
        v, var = self._w()
        return f"R16({self.pos - 2:#x})" if var else hex(v)

    def ext8(self):
        v, var = self._w()
        return f"R8({self.pos - 1:#x})" if var else hex(v & 0xFF)

    def ext32(self):
        a, va = self._w()
        b, vb = self._w()
        return f"R32({self.pos - 4:#x})" if va or vb else hex(a << 16 | b)

    def _s16(self) -> tuple[int, bool]:
        v, var = self._w()
        return (v ^ 0x8000) - 0x8000, var

    def abs16(self):
        v, var = self._s16()
        return f"(u32)(i16)R16({self.pos - 2:#x})" if var else hex(v & 0xFFFFFFFF)

    def disp(self, b):
        v, var = self._s16()
        return f"{b} + (i16)R16({self.pos - 2:#x})" if var else f"{b} {'-' if v < 0 else '+'} {abs(v):#x}"

    def index(self, b):
        v, var = self._w()
        if self.aga and (var or v & 0x100):
            if var:
                raise Illegal                    # Laenge des Befehls unbekannt
            self.add(f"c->pc = {self.pos:#x};")  # IDX liest Abstaende von dort, sie gehoeren zu den geprueften Bytes
            self.pos += index_words(v) * 2
            return f"IDX(c, {b}, {v:#x})"
        if var:
            return f"IDX(c, {b}, R16({self.pos - 2:#x}))"
        r = f"c->{'da'[v >> 15]}[{v >> 12 & 7}]"
        d = (v & 0xFF ^ 0x80) - 0x80
        if self.aga and v >> 9 & 3:
            return f"{b} + ((u32){'' if v & 0x800 else '(i32)(i16)'}{r} << {v >> 9 & 3})" + (f" {'-' if d < 0 else '+'} {abs(d):#x}" if d else "")
        return f"{b} + {r if v & 0x800 else '(i16)' + r}" + (f" {'-' if d < 0 else '+'} {abs(d):#x}" if d else "")

    def pcdisp(self):
        b = self.pos
        v, var = self._s16()
        return f"{b:#x} + (i16)R16({b:#x})" if var else hex(b + v & 0xFFFFFFFF)

    def pcindex(self):
        return self.index(hex(self.pos))

    def go(self) -> str:
        """Sprung zum Ziel; eine zur Laufzeit veraenderte Sprungweite wird aus dem Speicher gelesen."""
        if self.target is None:
            return f"JUMP({self.addr + 2:#x} + (i16)R16({self.addr + 2:#x}))"
        return f"GO({self.target:#x})"

    def branch(self, cond, size8):
        self.ends = cond is None
        go = self.go()
        self.add(f"{go};" if cond is None else f"if ({cond}) {go};")

    def bsr(self, size8):
        self.ends = True
        self.pos = self.addr + (2 if size8 else 4)
        to = f"{self.addr + 2:#x} + (i16)R16({self.addr + 2:#x})" if self.target is None else hex(self.target)
        self.add(f"CALL({to}, {self.pos:#x});")

    def jump(self, e):
        self.ends = True
        try:
            self.add(f"GO({int(e.expr, 16):#x});")
        except ValueError:
            self.add(f"JUMP({e.expr});")

    def call(self, e):
        self.ends = True
        self.add(f"CALL({e.expr}, {self.pos:#x});")

    def stop_flow(self, stmt):
        self.ends = True
        self.add(f"c->pc = {self.pos:#x}; {stmt} return;")

    def here(self) -> str:
        return hex(self.addr)


def index_words(ext: int) -> int:
    """Worte hinter einem langen Erweiterungswort des 68020"""
    size = (0, 0, 1, 2)
    return size[ext >> 4 & 3] + (size[ext & 3] if ext & 7 else 0)


def length020(op: int, word, addr: int) -> int | None:
    """Laenge der Befehle, die nur der 68020 kennt (cpu020.c); None: keiner davon"""
    mode, reg = op >> 3 & 7, op & 7

    def ea(at: int, size: int) -> int:
        if mode == 5 or (mode == 7 and reg in (0, 2)):
            return 2
        if mode == 6 or (mode == 7 and reg == 3):
            e = word(at)
            return 2 + (index_words(e) * 2 if e & 0x100 else 0)
        return 4 if mode == 7 and (reg == 1 or size == 4) else 2 if mode == 7 else 0

    if op & 0xF8C0 == 0xE8C0:
        return None if mode in (1, 3, 4) or (mode == 7 and reg > 3) else 4 + ea(addr + 4, 4)
    if op & 0xFF80 == 0x4C00:
        return None if mode == 1 or (mode == 7 and reg > 4) else 4 + ea(addr + 4, 4)
    if op & 0xFFF8 == 0x49C0:
        return 2
    if op & 0xFFF8 == 0x4808:
        return 6
    if op in (0x4E74, 0x4E7A, 0x4E7B):
        return 4
    s = op >> 6 & 3
    if s < 3 and op & 0xFF00 in (0x4A00, 0x0C00) and not (mode == 1 and s == 0) and not (mode == 7 and reg > 4):
        if op < 0x4000:
            if mode == 1 or (mode == 7 and reg == 4):
                return None
            im = 4 if s == 2 else 2
            return 2 + im + ea(addr + 2 + im, 1 << s)
        return 2 + ea(addr + 2, 1 << s)
    return None


def _valid(mode: int, reg: int, allow: str) -> None:
    """allow: d a m(emory alterable) p(c-relativ) i(mmediate); c = nur Control-Modi"""
    if mode == 0:
        ok = "d" in allow
    elif mode == 1:
        ok = "a" in allow
    elif mode in (3, 4) and "c" in allow:
        ok = False
    elif mode < 7 or reg < 2:
        ok = "m" in allow
    elif reg < 4:
        ok = "p" in allow
    else:
        ok = reg == 4 and "i" in allow
    if not ok:
        raise Illegal


def emit(x: Base) -> None:
    """Erzeugt C fuer x.op, wirft Illegal bei ungueltigen Befehlen."""
    op = x.op
    [_g0, _move, _move, _move, _g4, _g5, _g6, _g7, _g8, _g9d, _illegal, _gb, _gc, _g9d, _ge, _illegal][op >> 12](x, op)


def _illegal(x, op):
    raise Illegal


def _size(op: int) -> int:
    s = op >> 6 & 3
    if s == 3:
        raise Illegal
    return 1 << s


def _g0(x, op):
    mode, reg = op >> 3 & 7, op & 7
    if op & 0x100 or op >> 8 == 8:
        if op & 0x100 and mode == 1:  # MOVEP
            a = x.var(x.disp(f"c->a[{x.ry()}]"))
            d = f"c->d[{x.rx()}]"
            t = op >> 6 & 3
            x.cycles = 24 if t & 1 else 16
            if t == 0:
                x.add(f"SET16({d}, R8({a}) << 8 | R8({a} + 2));")
            elif t == 1:
                x.add(f"{d} = (u32)R8({a}) << 24 | R8({a} + 2) << 16 | R8({a} + 4) << 8 | R8({a} + 6);")
            elif t == 2:
                x.add(f"W8({a}, {d} >> 8); W8({a} + 2, {d});")
            else:
                x.add(f"W8({a}, {d} >> 24); W8({a} + 2, {d} >> 16); W8({a} + 4, {d} >> 8); W8({a} + 6, {d});")
            return
        typ = op >> 6 & 3
        _valid(mode, reg, "dmp" + ("i" if op & 0x100 else "") if typ == 0 else "dm")
        num = f"c->d[{x.rx()}]" if op & 0x100 else x.const(x.ext16())
        size = 4 if mode == 0 else 1
        e = x.ea(mode, reg, size)
        x.cycles += (0 if op & 0x100 else 4) + (2 if mode == 0 else 4 if typ else 0)
        m = f"(1u << ({num} & {31 if mode == 0 else 7}))"
        if x.literal and not op & 0x100 and num.startswith("0x"):
            m = hex(1 << (int(num, 16) & (31 if mode == 0 else 7)))
        x.flags("Z")
        if typ == 0:
            x.add(f"c->z = !({x.rd(e, size)} & {m});")
            return
        mv, v = x.var(m), x.var(x.rd(e, size))
        if x.need:
            x.add(f"c->z = !({v} & {mv});")
        x.wr(e, size, f"{v} {['', '^', '& ~', '|'][typ]}{'' if typ == 2 else ' '}{mv}")
        return
    kind = {0: "or", 1: "and", 2: "sub", 3: "add", 5: "eor", 6: "cmp"}.get(op >> 9 & 7)
    if kind is None:
        raise Illegal
    if op & 0x3F == 0x3C and kind in ("or", "and", "eor") and op >> 6 & 3 < 2:  # CCR/SR
        x.cycles = 20
        v = x.ext16()
        o = {"or": "|", "and": "&", "eor": "^"}[kind]
        x.flags(ALL, ALL)
        if op & 0x40:
            x.add("PRIV(" + x.here() + ");")
            x.stop_flow(f"set_sr(c, get_sr(c) {o} {v});")
        else:
            x.add(f"set_ccr(c, get_sr(c) {o} {v});")
        return
    size = _size(op)
    _valid(mode, reg, "dm")
    v = x.const(x.ext32() if size == 4 else x.ext16() if size == 2 else x.ext8())
    e = x.ea(mode, reg, size)
    x.cycles += 4 + (4 if size == 4 else 0) + (0 if kind == "cmp" else (4 if size == 4 else 0) if mode == 0 else 4 * (1 + (size == 4)))
    if kind == "cmp":
        x.flags(NZVC)
        x.add(f"cmp{BITS[size]}(c, {x.rd(e, size)}, {v});")
    else:
        x.wr(e, size, x.alu(kind, size, x.rd(e, size), v, NZVC if kind in ("or", "and", "eor") else ALL))


def _move(x, op):
    size = {1: 1, 2: 4, 3: 2}[op >> 12]
    mode, reg, dm, dr = op >> 3 & 7, op & 7, op >> 6 & 7, op >> 9 & 7
    _valid(mode, reg, "dampi" if size > 1 else "dmpi")
    s = x.ea(mode, reg, size)
    if dm == 1:
        if size == 1:
            raise Illegal
        v = x.rd(s, size)
        x.add(f"c->a[{x.rx()}] = {v};" if size == 4 else f"c->a[{x.rx()}] = (i16){v};")
        return
    _valid(dm, dr, "dm")
    if dm == 0:
        if x.need or s.kind != "d":
            v = x.var(x.rd(s, size), f"u{BITS[size]}") if s.kind != "i" or not x.literal else s.expr
        else:
            v = x.rd(s, size)
        x.wr(Ea("d", f"c->d[{x.rx()}]"), size, v)
        x.nz(size, v)
        return
    v = s.expr if s.kind == "i" else x.var(x.rd(s, size), f"u{BITS[size]}")
    before = x.cycles
    d = x.ea(dm, dr, size, x.rx())
    if dm == 4:
        x.cycles = before + (8 if size == 4 else 4)
    x.nz(size, v)
    x.wr(d, size, v)


def _movem(x, op):
    mode, reg = op >> 3 & 7, op & 7
    size = 4 if op & 0x40 else 2
    load = op & 0x400
    if mode == (4 if load else 3):
        raise Illegal
    if mode not in (3, 4):
        _valid(mode, reg, "cmp" if load else "cm")
    mask = x.const(x.ext16())
    x.cycles = 12 if load else 8
    if mode in (3, 4):
        r = f"c->a[{x.ry()}]"
        addr = r
    else:
        addr = x.ea(mode, reg, 2).expr
    b = BITS[size]
    if not (x.literal and mask.startswith("0x")):
        x.add(f"movem_{'load' if load else 'store'}(c, {mask}, {addr}, {size}, "
              f"{ {3: 1, 4: -1}.get(mode, 0)}, {x.ry()});")
        return
    m = int(mask, 16)
    a = x.var(addr)
    cnt = 0
    for i in range(16):
        if not m >> i & 1:
            continue
        n = 15 - i if mode == 4 else i
        name = f"c->{'da'[n >> 3]}[{n & 7}]"
        off = f" + {cnt * size}" if cnt else ""
        if mode == 4:
            x.add(f"W{b}({a} - {(cnt + 1) * size}, {name});")
        elif load:
            x.add(f"{name} = " + (f"R32({a}{off});" if size == 4 else f"(i16)R16({a}{off});"))
        else:
            x.add(f"W{b}({a}{off}, {name});")
        cnt += 1
    x.cycles += cnt * (8 if size == 4 else 4)
    if mode == 3:
        x.add(f"{r} = {a} + {cnt * size};")
    elif mode == 4:
        x.add(f"{r} = {a} - {cnt * size};")


def _g4(x, op):
    mode, reg = op >> 3 & 7, op & 7
    if op & 0x1C0 == 0x1C0:  # LEA
        _valid(mode, reg, "cmp")
        e = x.ea(mode, reg, 2)
        x.cycles = max(4, x.cycles - 4)
        x.add(f"c->a[{x.rx()}] = {e.expr};")
        return
    if op & 0x1C0 == 0x180:  # CHK
        _valid(mode, reg, "dmpi")
        e = x.ea(mode, reg, 2)
        x.cycles += 6
        v = x.var(x.rd(e, 2), "u16")
        x.flags(NZVC)
        x.stop_flow(f"chk16(c, c->d[{x.rx()}], {v});")
        return
    if op & 0x100:
        raise Illegal
    top = op >> 6 & 0x3F
    if top == 3:  # MOVE SR,ea (auf dem 68000 nicht privilegiert)
        _valid(mode, reg, "dm")
        e = x.ea(mode, reg, 2)
        x.cycles += 2
        x.flags("", ALL)
        x.wr(e, 2, "get_sr(c)")
        return
    if top in (0x13, 0x1B):
        _valid(mode, reg, "dmpi")
        if top == 0x1B:
            x.add("PRIV(" + x.here() + ");")
        e = x.ea(mode, reg, 2)
        x.cycles += 8
        x.flags(ALL)
        v = x.rd(e, 2)
        x.stop_flow(f"set_sr(c, {v});") if top == 0x1B else x.add(f"set_ccr(c, {v});")
        return
    if top >> 2 in (0, 1, 2, 3 + 1 - 1) or top >> 2 == 2:
        pass
    kind = op >> 8 & 0xF
    if kind in (0, 2, 4, 6) and op >> 6 & 3 != 3:
        size = _size(op)
        _valid(mode, reg, "dm")
        e = x.ea(mode, reg, size)
        x.cycles += (2 if size == 4 else 0) if mode == 0 else (8 if size == 4 else 4)
        b = BITS[size]
        if kind == 0:
            x.flags(ALL, "XZ")
            x.wr(e, size, f"subx{b}(c, 0, {x.rd(e, size)})")
        elif kind == 2:
            x.wr(e, size, "0")
            x.flags(NZVC)
            if x.need:
                x.add("c->n = c->v = c->c = 0; c->z = 1;")
        elif kind == 4:
            x.wr(e, size, x.alu("sub", size, "0", x.rd(e, size)))
        else:
            v = x.var(f"~{x.rd(e, size)}", f"u{b}")
            x.wr(e, size, v)
            x.nz(size, v)
        return
    if op & 0xFFC0 == 0x4800:
        _valid(mode, reg, "dm")
        e = x.ea(mode, reg, 1)
        x.cycles += 4
        x.flags(ALL, "XZ")
        x.wr(e, 1, f"sbcd8(c, 0, {x.rd(e, 1)})")
        return
    if op & 0xFFF8 == 0x4840:
        r = f"c->d[{x.ry()}]"
        x.add(f"{r} = {r} << 16 | {r} >> 16;")
        x.nz(4, r)
        return
    if op & 0xFFC0 == 0x4840:
        _valid(mode, reg, "cmp")
        e = x.ea(mode, reg, 2)
        x.cycles += 4
        x.add(f"PUSH32({e.expr});" if x.literal else f"u32 t_ = {e.expr}; PUSH32(t_);")
        return
    if op & 0xFFB8 == 0x4880:
        r = f"c->d[{x.ry()}]"
        if op & 0x40:
            x.add(f"{r} = (i16){r};")
            x.nz(4, r)
        else:
            x.add(f"SET16({r}, (i8){r});")
            x.nz(2, r)
        return
    if op & 0xFB80 == 0x4880:
        return _movem(x, op)
    if op == 0x4AFC:
        raise Illegal
    if op & 0xFF00 == 0x4A00:
        if op >> 6 & 3 == 3:  # TAS
            _valid(mode, reg, "dm")
            e = x.ea(mode, reg, 1)
            x.cycles += 0 if mode == 0 else 6
            v = x.var(x.rd(e, 1), "u8")
            x.nz(1, v)
            x.wr(e, 1, f"{v} | 0x80")
            return
        size = _size(op)
        _valid(mode, reg, "dm")
        e = x.ea(mode, reg, size)
        x.nz(size, x.rd(e, size))
        return
    if op & 0xFFF0 == 0x4E40:
        x.cycles = 34
        x.flags("", ALL)
        x.stop_flow(f"exception(c, 32 + {x.vec()});")
        return
    if op & 0xFFF8 == 0x4E50:
        r = f"c->a[{x.ry()}]"
        x.cycles = 16
        x.add(f"PUSH32({r}{' - 4' if reg == 7 else ''}); {r} = c->a[7];")
        d = x.disp("c->a[7]")
        x.add(f"c->a[7] = {d};")
        return
    if op & 0xFFF8 == 0x4E58:
        r = f"c->a[{x.ry()}]"
        x.cycles = 12
        x.add(f"c->a[7] = {r}; {r} = R32(c->a[7]);" + ("" if reg == 7 else " c->a[7] += 4;"))
        return
    if op & 0xFFF0 == 0x4E60:
        x.add("PRIV(" + x.here() + ");")
        x.add(f"c->a[{x.ry()}] = c->usp;" if op & 8 else f"c->usp = c->a[{x.ry()}];")
        return
    if op == 0x4E70:
        x.cycles = 132
        x.add("PRIV(" + x.here() + "); hw_reset(c);")
        return
    if op == 0x4E71:
        return
    if op == 0x4E72:
        x.add("PRIV(" + x.here() + ");")
        v = x.ext16()
        x.flags(ALL)
        x.stop_flow(f"set_sr(c, {v}); c->stopped = 1;")
        return
    if op == 0x4E73:
        x.cycles = 20
        x.flags(ALL)
        x.add("PRIV(" + x.here() + ");")
        x.ends = True
        x.add("do_rte(c);" + (" return;" if x.literal else ""))
        return
    if op in (0x4E75, 0x4E77):
        x.cycles = 16
        if op == 0x4E77:
            x.cycles = 20
            x.flags(ALL)
            x.add("set_ccr(c, R16(c->a[7])); c->a[7] += 2;")
        x.ends = True
        x.add("RTS();" if x.literal else "c->pc = R32(c->a[7]); c->a[7] += 4;")
        return
    if op == 0x4E76:
        x.flags("", "V")
        x.stop_flow("if (c->v) exception(c, 7);")
        return
    if op & 0xFF80 == 0x4E80:
        _valid(mode, reg, "cmp")
        e = x.ea(mode, reg, 2)
        x.cycles += 0 if op & 0x40 else 8
        x.jump(e) if op & 0x40 else x.call(e)
        return
    raise Illegal


def _g5(x, op):
    mode, reg = op >> 3 & 7, op & 7
    if op >> 6 & 3 == 3:
        cc = op >> 8 & 15
        x.flags("", CC_READS[cc])
        if mode == 1:  # DBcc
            r = f"c->d[{x.ry()}]"
            x.cycles = 10
            if not x.literal:
                b = x.var("c->pc")
                d = x.var("(i16)F16(c)", "i32")
                x.add(f"if (!({CC[cc]})) {{ SET16({r}, {r} - 1); if ((u16){r} != 0xFFFF) c->pc = {b} + {d}; }}")
            else:
                x.pos += 2
                body = f"SET16({r}, {r} - 1); if ((u16){r} != 0xFFFF) {x.go()};"
                x.add(body if cc == 1 else f"if (!({CC[cc]})) {{ {body} }}")
            return
        _valid(mode, reg, "dm")
        e = x.ea(mode, reg, 1)
        x.cycles += 0 if mode == 0 else 4
        x.wr(e, 1, "0xFF" if cc == 0 else "0" if cc == 1 else f"{CC[cc]} ? 0xFF : 0")
        return
    size = _size(op)
    _valid(mode, reg, "dam" if size > 1 else "dm")
    fn = "sub" if op & 0x100 else "add"
    if mode == 1:
        x.cycles = 8
        x.add(f"c->a[{x.ry()}] {'-' if op & 0x100 else '+'}= {x.quick()};")
        return
    e = x.ea(mode, reg, size)
    x.cycles += (4 if size == 4 else 0) if mode == 0 else (8 if size == 4 else 4)
    x.wr(e, size, x.alu(fn, size, x.rd(e, size), x.quick()))


def _g6(x, op):
    cc = op >> 8 & 15
    short = op & 0xFF != 0
    x.cycles = 10
    if op & 0xFF == 0xFF and x.literal and x.target is None:
        raise Illegal
    if cc == 1:
        x.cycles = 18
        x.bsr(short)
    else:
        x.flags("", CC_READS[cc])
        x.branch(None if cc == 0 else CC[cc], short)
        if x.literal and not short:
            x.pos += 2


def _g7(x, op):
    if op & 0x100:
        raise Illegal
    r = f"c->d[{x.rx()}]"
    x.add(f"{r} = {x.imm8()};")
    x.nz(4, r)


def _bcd(x, op, fn):
    if op & 8:
        a = x.ea(4, op & 7, 1)
        b = x.ea(4, op >> 9 & 7, 1, x.rx())
        x.cycles = 18
    else:
        a, b = Ea("d", f"c->d[{x.ry()}]"), Ea("d", f"c->d[{x.rx()}]")
        x.cycles = 6
    x.flags(ALL, "XZ")
    v = x.var(x.rd(a, 1))
    x.wr(b, 1, f"{fn}(c, {x.rd(b, 1)}, {v})")


def _binary(x, op, fn, src="dampi"):
    """or/and/add/sub/cmp: <ea>,Dn oder Dn,<ea>"""
    mode, reg, size = op >> 3 & 7, op & 7, _size(op)
    d = Ea("d", f"c->d[{x.rx()}]")
    wr = ALL if fn in ("add", "sub") else NZVC
    if not op & 0x100:
        _valid(mode, reg, src if size > 1 else src.replace("a", ""))
        e = x.ea(mode, reg, size)
        x.cycles += 2 if size == 4 else 0
        if fn == "cmp":
            x.flags(NZVC)
            x.add(f"cmp{BITS[size]}(c, {x.rd(d, size)}, {x.rd(e, size)});")
        else:
            x.wr(d, size, x.alu(fn, size, x.rd(d, size), x.rd(e, size), wr))
    else:
        e = x.ea(mode, reg, size)
        x.cycles += (4 if size == 4 else 0) if mode == 0 else (8 if size == 4 else 4)
        x.wr(e, size, x.alu(fn, size, x.rd(e, size), x.rd(d, size), wr))


def _muldiv(x, op, name):
    mode, reg = op >> 3 & 7, op & 7
    _valid(mode, reg, "dmpi")
    e = x.ea(mode, reg, 2)
    v = x.var(x.rd(e, 2), "u16")
    r = f"c->d[{x.rx()}]"
    x.flags(NZVC)
    if name.startswith("mul"):
        x.cycles += 50
        x.add(f"{r} = " + (f"(u32)(u16){r} * {v};" if name == "mulu" else f"(u32)((i32)(i16){r} * (i16){v});"))
        x.nz(4, r)
    else:
        x.cycles += 136 if name == "divu" else 154
        if x.literal:
            x.add(f"if (!{v}) {{ c->pc = {x.pos:#x}; exception(c, 5); return; }}")
            x.add(f"{name}(c, {x.rx()}, {v});")
        else:
            x.add(f"if (!{v}) exception(c, 5); else {name}(c, {x.rx()}, {v});")


def _g8(x, op):
    t = op >> 6 & 7
    if t == 3 or t == 7:
        return _muldiv(x, op, "divu" if t == 3 else "divs")
    if op & 0x1F0 == 0x100:
        return _bcd(x, op, "sbcd8")
    if op & 0x100:
        _valid(op >> 3 & 7, op & 7, "m")
    _binary(x, op, "or", "dmpi")


def _addr_op(x, op, fn):
    mode, reg = op >> 3 & 7, op & 7
    size = 4 if op & 0x100 else 2
    _valid(mode, reg, "dampi")
    e = x.ea(mode, reg, size)
    x.cycles += 4 if size == 2 else 2
    v = x.rd(e, size) if size == 4 else f"(i16){x.rd(e, 2)}"
    r = f"c->a[{x.rx()}]"
    if fn == "cmp":
        x.flags(NZVC)
        x.add(f"cmp32(c, {r}, {v});")
    else:
        x.add(f"{r} {'+' if fn == 'add' else '-'}= {v};")


def _g9d(x, op):
    fn = "sub" if op >> 12 == 9 else "add"
    if op >> 6 & 3 == 3:
        return _addr_op(x, op, fn)
    if op & 0x130 == 0x100:  # ADDX/SUBX
        size = _size(op)
        if op & 8:
            a = x.ea(4, op & 7, size)
            v = x.var(x.rd(a, size))
            b = x.ea(4, op >> 9 & 7, size, x.rx())
            x.cycles = 30 if size == 4 else 18
        else:
            v = x.rd(Ea("d", f"c->d[{x.ry()}]"), size)
            b = Ea("d", f"c->d[{x.rx()}]")
            x.cycles = 8 if size == 4 else 4
        x.flags(ALL, "XZ")
        x.wr(b, size, f"{fn}x{BITS[size]}(c, {x.rd(b, size)}, {v})")
        return
    if op & 0x100:
        _valid(op >> 3 & 7, op & 7, "m")
    _binary(x, op, fn)


def _gb(x, op):
    if op >> 6 & 3 == 3:
        return _addr_op(x, op, "cmp")
    if op & 0x138 == 0x108:  # CMPM
        size = _size(op)
        a = x.ea(3, op & 7, size)
        v = x.var(x.rd(a, size))
        b = x.ea(3, op >> 9 & 7, size, x.rx())
        x.cycles = 20 if size == 4 else 12
        x.flags(NZVC)
        x.add(f"cmp{BITS[size]}(c, {x.rd(b, size)}, {v});")
        return
    if op & 0x100:
        _valid(op >> 3 & 7, op & 7, "dm")
        return _binary(x, op, "eor")
    _binary(x, op, "cmp")


def _gc(x, op):
    t = op >> 6 & 7
    if t == 3 or t == 7:
        return _muldiv(x, op, "mulu" if t == 3 else "muls")
    if op & 0x1F0 == 0x100:
        return _bcd(x, op, "abcd8")
    f = op & 0x1F8
    if f in (0x140, 0x148, 0x188):
        a = f"c->{'a' if f == 0x148 else 'd'}[{x.rx()}]"
        b = f"c->{'d' if f == 0x140 else 'a'}[{x.ry()}]"
        x.cycles = 6
        v = x.var(a)
        x.add(f"{a} = {b}; {b} = {v};")
        return
    if op & 0x100:
        _valid(op >> 3 & 7, op & 7, "m")
    _binary(x, op, "and", "dmpi")


def _ge(x, op):
    names = ["as", "ls", "rox", "ro"]
    d = "l" if op & 0x100 else "r"
    if op >> 6 & 3 == 3:
        if op & 0x800:
            raise Illegal
        mode, reg = op >> 3 & 7, op & 7
        _valid(mode, reg, "m")
        k = names[op >> 9 & 3]
        e = x.ea(mode, reg, 2)
        x.cycles += 4
        x.flags(NZVC if k == "ro" else ALL, "X" if k == "rox" else "")
        x.wr(e, 2, f"{k}{d}16(c, {x.rd(e, 2)}, 1)")
        return
    size = _size(op)
    k = names[op >> 3 & 3]
    r = Ea("d", f"c->d[{x.ry()}]")
    b = BITS[size]
    x.cycles = 8 if size == 4 else 6
    if op & 0x20:
        n = f"c->d[{x.rx()}] & 63"
        x.cycles += 8  # Mittelwert, die genaue Zahl haengt vom Zaehler ab
        x.flags(NZVC, "X")  # bei Anzahl 0 bleibt X erhalten
    else:
        n = x.quick()
        x.cycles += 2 * (op >> 9 & 7 or 8) if x.literal else 6
        x.flags(NZVC if k == "ro" else ALL, "X" if k == "rox" else "")
    if not x.need and not op & 0x20 and k == "ls":
        x.wr(r, size, f"{x.rd(r, size)} {'<<' if d == 'l' else '>>'} {n}")
    else:
        x.wr(r, size, f"{k}{d}{b}(c, {x.rd(r, size)}, {n})")


def interpreter_source() -> str:
    """C-Quelltext mit einer Funktion je Befehlsform und einer Tabelle fuer alle 65536 Opcodes."""
    bodies: dict[str, int] = {}
    table = []
    for op in range(0x10000):
        x = Symbolic(op)
        try:
            emit(x)
            text = " ".join(x.out) + f" c->cyc -= CYC({x.cycles});"
        except Illegal:
            text = f"if (op020(c, op)) return; c->pc -= 2; exception(c, {10 if op >> 12 == 10 else 11 if op >> 12 == 15 else 4}); c->cyc -= 34;"
        table.append(bodies.setdefault(text, len(bodies)))
    out = ["/* Automatisch erzeugt von amidecomp.m68k2c, nicht bearbeiten */", '#include "cpu_ops.h"',
           "#define X (op >> 9 & 7)", "#define Y (op & 7)", "#define QUICK ((op >> 9 & 7) ? (u32)(op >> 9 & 7) : 8u)"]
    out += [f"static void op_{n}(Cpu *c, u16 op) {{ {t} }}" for t, n in bodies.items()]
    out.append("static void (*const T[])(Cpu *, u16) = {" + ",".join(f"op_{n}" for n in range(len(bodies))) + "};")
    out.append("static const u16 IX[65536] = {" + ",".join(map(str, table)) + "};")
    out += ["void interp_step(Cpu *c) {", "u16 op = F16(c);", "#if AGA", "if ((op & 0xF0FF) == 0x60FF) { bcc_long(c, op); return; }", "#endif", "T[IX[op]](c, op); }"]
    return "\n".join(out) + "\n"
