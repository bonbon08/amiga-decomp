"""Fuehrt einzelne 68000-Routinen im Emulator (Unicorn) aus, etwa spieleigene Entpacker.

Es laeuft nur die CPU mit flachem Speicher: Kickstart und Custom-Chips gibt es nicht,
Zugriffe auf Hardware-Register landen wirkungslos im Speicher.
"""
from __future__ import annotations


class EmuError(Exception):
    pass


RAM = 0x200000
STOP = 0x1FF000   # Ruecksprungadresse, an der die Emulation endet
STACK = 0x1FE000


def call(image: dict[int, bytes], entry: int, regs: dict[str, int],
         max_seconds: float = 20.0) -> "Machine":
    """Laedt `image` (Adresse -> Bytes), ruft `entry` auf und kehrt beim passenden rts zurueck."""
    m = Machine()
    for addr, data in image.items():
        m.write(addr, data)
    m.call(entry, regs, max_seconds)
    return m


class Machine:
    def __init__(self) -> None:
        try:
            import unicorn
            from unicorn import m68k_const as k
        except ImportError as e:
            raise EmuError("Dafuer wird das Paket 'unicorn' benoetigt: pip install unicorn") from e
        self._uc_mod, self._k = unicorn, k
        self.uc = unicorn.Uc(unicorn.UC_ARCH_M68K, unicorn.UC_MODE_BIG_ENDIAN)
        self.uc.ctl_set_cpu_model(k.UC_CPU_M68K_M68000)
        self.uc.mem_map(0, RAM)
        self.uc.mem_map(0xBF0000, 0x10000)
        self.uc.mem_map(0xDF0000, 0x10000)

    def reg(self, name: str) -> int:
        return getattr(self._k, "UC_M68K_REG_" + name.upper())

    def write(self, addr: int, data: bytes) -> None:
        if addr < 0 or addr + len(data) > STACK - 0x4000:
            raise EmuError(f"Daten passen nicht in den emulierten Speicher (0x{addr:x})")
        self.uc.mem_write(addr, bytes(data))

    def read(self, addr: int, size: int) -> bytes:
        return bytes(self.uc.mem_read(addr, size))

    def call(self, entry: int, regs: dict[str, int], max_seconds: float = 20.0) -> None:
        self.uc.mem_write(STACK, STOP.to_bytes(4, "big"))
        self.uc.reg_write(self.reg("a7"), STACK)
        for name, value in regs.items():
            self.uc.reg_write(self.reg(name), value & 0xFFFFFFFF)
        try:
            self.uc.emu_start(entry, STOP, timeout=int(max_seconds * 1_000_000))
        except self._uc_mod.UcError as e:
            pc = self.uc.reg_read(self.reg("pc"))
            raise EmuError(f"Absturz bei 0x{pc:x}: {e}") from e
        if self.uc.reg_read(self.reg("pc")) != STOP:
            raise EmuError(f"Routine 0x{entry:x} kam nicht zum Ende")
