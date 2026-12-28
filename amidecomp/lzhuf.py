"""LZHUF-Entpacker (LZSS + adaptives Huffman nach Yoshizaki/Okumura)."""
from __future__ import annotations

N, F, THRESHOLD = 4096, 60, 2
N_CHAR = 256 - THRESHOLD + F
T = N_CHAR * 2 - 1
ROOT = T - 1
MAX_FREQ = 0x8000


def _position_tables() -> tuple[list[int], list[int]]:
    code, length = [], []
    # (Anzahl Codes, Codelaenge) fuer die oberen 6 Bits der Position
    value = 0
    for count, bits in ((1, 3), (3, 4), (8, 5), (12, 6), (24, 7), (16, 8)):
        for _ in range(count):
            code += [value] * (1 << (8 - bits))
            length += [bits] * (1 << (8 - bits))
            value += 1
    return code, length


D_CODE, D_LEN = _position_tables()


def decompress(src: bytes, size: int, fill: int = 0x20) -> bytes:
    """Entpackt genau `size` Bytes. Hinter dem Datenende werden Nullbits gelesen."""
    return decompress_ex(src, size, fill)[0]


def decompress_ex(src: bytes, size: int, fill: int = 0x20) -> tuple[bytes, int]:
    """Wie decompress, liefert zusaetzlich die Zahl der verbrauchten Bytes."""
    freq = [1] * N_CHAR + [0] * (T - N_CHAR) + [0xFFFF]
    son = [i + T for i in range(N_CHAR)] + [0] * (T - N_CHAR)
    prnt = [0] * (T + N_CHAR)
    for i in range(N_CHAR):
        prnt[i + T] = i
    i, j = 0, N_CHAR
    while j <= ROOT:
        freq[j] = freq[i] + freq[i + 1]
        son[j] = i
        prnt[i] = prnt[i + 1] = j
        i += 2
        j += 1

    pos = 0
    total = len(src) * 8

    def bits(n: int) -> int:
        nonlocal pos
        v = 0
        for _ in range(n):
            v <<= 1
            if pos < total:
                v |= src[pos >> 3] >> (7 - (pos & 7)) & 1
            pos += 1
        return v

    def rebuild() -> None:
        j = 0
        for i in range(T):
            if son[i] >= T:
                freq[j] = (freq[i] + 1) // 2
                son[j] = son[i]
                j += 1
        i = 0
        for j in range(N_CHAR, T):
            f = freq[i] + freq[i + 1]
            k = j - 1
            while f < freq[k]:
                k -= 1
            k += 1
            freq.insert(k, f)
            del freq[j + 1]
            son.insert(k, i)
            del son[j + 1]
            i += 2
        for i in range(T):
            k = son[i]
            prnt[k] = i
            if k < T:
                prnt[k + 1] = i

    def update(c: int) -> None:
        if freq[ROOT] == MAX_FREQ:
            rebuild()
        c = prnt[c + T]
        while True:
            freq[c] += 1
            k = freq[c]
            n = c + 1
            if k > freq[n]:
                while k > freq[n + 1]:
                    n += 1
                freq[c], freq[n] = freq[n], k
                a, b = son[c], son[n]
                prnt[a] = n
                if a < T:
                    prnt[a + 1] = n
                son[n] = a
                prnt[b] = c
                if b < T:
                    prnt[b + 1] = c
                son[c] = b
                c = n
            c = prnt[c]
            if c == 0:
                return

    out = bytearray([fill]) * (N - F)  # Vorbelegung des Fensters
    start = len(out)
    while len(out) - start < size:
        c = son[ROOT]
        while c < T:
            c = son[c + bits(1)]
        c -= T
        update(c)
        if c < 256:
            out.append(c)
            continue
        i = bits(8)
        extra = D_LEN[i] - 2
        low = i
        for _ in range(extra):
            low = low << 1 | bits(1)
        dist = (D_CODE[i] << 6 | low & 0x3F) + 1
        for _ in range(c - 255 + THRESHOLD):
            out.append(out[-dist] if dist <= len(out) else fill)
    return bytes(out[start:start + size]), (pos + 7) // 8
