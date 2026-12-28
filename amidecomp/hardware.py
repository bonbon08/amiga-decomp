"""Namen der Custom-Chip- und CIA-Register sowie der OS-Funktionen."""
from __future__ import annotations

import json
from pathlib import Path

CUSTOM_BASE = 0xDFF000

_LOW = """BLTDDAT DMACONR VPOSR VHPOSR DSKDATR JOY0DAT JOY1DAT CLXDAT ADKCONR POT0DAT POT1DAT POTINP
SERDATR DSKBYTR INTENAR INTREQR DSKPTH DSKPTL DSKLEN DSKDAT REFPTR VPOSW VHPOSW COPCON SERDAT SERPER
POTGO JOYTEST STREQU STRVBL STRHOR STRLONG BLTCON0 BLTCON1 BLTAFWM BLTALWM BLTCPTH BLTCPTL BLTBPTH
BLTBPTL BLTAPTH BLTAPTL BLTDPTH BLTDPTL BLTSIZE BLTCON0L BLTSIZV BLTSIZH BLTCMOD BLTBMOD BLTAMOD
BLTDMOD - - - - BLTCDAT BLTBDAT BLTADAT - SPRHDAT BPLHDAT LISAID DSKSYNC COP1LCH COP1LCL COP2LCH
COP2LCL COPJMP1 COPJMP2 COPINS DIWSTRT DIWSTOP DDFSTRT DDFSTOP DMACON CLXCON INTENA INTREQ ADKCON""".split()

CUSTOM: dict[int, str] = {i * 2: n for i, n in enumerate(_LOW) if n != "-"}
for _i in range(4):
    for _j, _n in enumerate(("LCH", "LCL", "LEN", "PER", "VOL", "DAT")):
        CUSTOM[0xA0 + _i * 16 + _j * 2] = f"AUD{_i}{_n}"
for _i in range(8):
    CUSTOM[0xE0 + _i * 4] = f"BPL{_i + 1}PTH"
    CUSTOM[0xE2 + _i * 4] = f"BPL{_i + 1}PTL"
    CUSTOM[0x110 + _i * 2] = f"BPL{_i + 1}DAT"
    CUSTOM[0x120 + _i * 4] = f"SPR{_i}PTH"
    CUSTOM[0x122 + _i * 4] = f"SPR{_i}PTL"
    for _j, _n in enumerate(("POS", "CTL", "DATA", "DATB")):
        CUSTOM[0x140 + _i * 8 + _j * 2] = f"SPR{_i}{_n}"
for _i, _n in enumerate(("BPLCON0", "BPLCON1", "BPLCON2", "BPLCON3", "BPL1MOD", "BPL2MOD", "BPLCON4", "CLXCON2")):
    CUSTOM[0x100 + _i * 2] = _n
for _i in range(32):
    CUSTOM[0x180 + _i * 2] = f"COLOR{_i:02d}"
CUSTOM.update({0x1DC: "BEAMCON0", 0x1E4: "DIWHIGH", 0x1FC: "FMODE"})

_CIA = ("PRA", "PRB", "DDRA", "DDRB", "TALO", "TAHI", "TBLO", "TBHI",
        "TODLO", "TODMID", "TODHI", "", "SDR", "ICR", "CRA", "CRB")


def register_name(addr: int) -> str | None:
    addr &= 0xFFFFFF
    if CUSTOM_BASE <= addr < CUSTOM_BASE + 0x200:
        name = CUSTOM.get(addr - CUSTOM_BASE & ~1)
        return name + ("+1" if addr & 1 else "") if name else None
    for base, chip in ((0xBFE001, "CIAA"), (0xBFD000, "CIAB")):
        off = addr - base
        if 0 <= off < 0x1000 and off & 0xFF == 0 and _CIA[off >> 8]:
            return f"{chip}_{_CIA[off >> 8]}"
    return None


LVO: dict[str, dict[int, tuple[str, list[str]]]] = {
    lib: {int(o): (v[0], v[1]) for o, v in funcs.items()}
    for lib, funcs in json.loads(
        (Path(__file__).parent / "lvo.json").read_text(encoding="utf-8")).items()
}
# Funktionen, die jede Library bzw. jedes Device besitzt
STANDARD = {6: "Open", 12: "Close", 18: "Expunge", 24: "Reserved", 30: "BeginIO", 36: "AbortIO"}


def lvo_name(lib: str, offset: int) -> tuple[str, list[str]] | None:
    """offset ist positiv (jsr -offset(a6))."""
    hit = LVO.get(lib, {}).get(offset)
    if hit:
        return hit
    if offset <= 24 or lib.endswith(".device"):
        name = STANDARD.get(offset)
        return (name, []) if name else None
    return None
