"""Erzeugt kleine synthetische ADFs, damit die Tests ohne geschuetzte Disks laufen."""
import struct

N = 1760


class Builder:
    def __init__(self, ffs: bool, name: str = "Test"):
        self.d = bytearray(N * 512)
        self.d[:4] = b"DOS" + bytes([int(ffs)])
        self.ffs, self.next = ffs, 882
        self._header(880, 1, name, 0)
        self.put(880, 12, 72)

    def put(self, blk, off, val):
        struct.pack_into(">I", self.d, blk * 512 + off, val & 0xFFFFFFFF)

    def get(self, blk, off):
        return struct.unpack_from(">I", self.d, blk * 512 + off)[0]

    def alloc(self):
        self.next += 1
        return self.next - 1

    def fix(self, blk):
        self.put(blk, 20, 0)
        self.put(blk, 20, -sum(struct.unpack_from(">128I", self.d, blk * 512)))

    def _header(self, blk, st, name, parent):
        self.put(blk, 0, 2)
        self.put(blk, 4, blk)
        raw = name.encode("latin-1")
        self.d[blk * 512 + 432] = len(raw)
        self.d[blk * 512 + 433:blk * 512 + 433 + len(raw)] = raw
        self.put(blk, 500, parent)
        self.put(blk, 508, st)
        self.fix(blk)

    def _link(self, parent, blk, slot):
        # slot frei waehlbar, um Hash-Kollisionen (Ketten) zu erzwingen
        self.put(blk, 496, self.get(parent, 24 + 4 * slot))
        self.put(parent, 24 + 4 * slot, blk)
        self.fix(blk)
        self.fix(parent)

    def mkdir(self, parent, name, slot=0):
        blk = self.alloc()
        self._header(blk, 2, name, parent)
        self._link(parent, blk, slot)
        return blk

    def hardlink(self, parent, name, real, slot=0):
        blk = self.alloc()
        self._header(blk, -4, name, parent)
        self.put(blk, 444, real)
        self._link(parent, blk, slot)

    def file(self, parent, name, data, slot=0):
        head = self.alloc()
        self._header(head, -3, name, parent)
        self.put(head, 324, len(data))
        step = 512 if self.ffs else 488
        chunks = [data[i:i + step] for i in range(0, len(data), step)]
        cur = head
        for i, c in enumerate(chunks):
            if i and i % 72 == 0:
                ext = self.alloc()
                self.put(ext, 0, 16)
                self.put(ext, 508, -3)
                self.put(cur, 504, ext)
                self.fix(cur)
                cur = ext
            b = self.alloc()
            if self.ffs:
                self.d[b * 512:b * 512 + len(c)] = c
            else:
                for off, v in ((0, 8), (4, head), (8, i + 1), (12, len(c))):
                    self.put(b, off, v)
                self.d[b * 512 + 24:b * 512 + 24 + len(c)] = c
                self.fix(b)
            self.put(cur, 308 - 4 * (i % 72), b)
            self.put(cur, 8, i % 72 + 1)
            self.fix(cur)
        self._link(parent, head, slot)
        return head

    def bytes(self):
        return bytes(self.d)
