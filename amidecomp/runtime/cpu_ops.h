/* Rechenoperationen mit 68000-Flags und die Makros des uebersetzten Codes */
#ifndef CPU_OPS_H
#define CPU_OPS_H
#include "cpu.h"

#define SET8(r, val) ((r) = ((r) & 0xFFFFFF00u) | (u8)(val))
#define SET16(r, val) ((r) = ((r) & 0xFFFF0000u) | (u16)(val))
#define PUSH32(v) do { u32 v__ = (v); c->a[7] -= 4; W32(c->a[7], v__); } while (0)

static inline u16 F16(Cpu *c) { u16 v = R16(c->pc); c->pc += 2; return v; }
static inline u32 F32(Cpu *c) { u32 v = R32(c->pc); c->pc += 4; return v; }
static inline u32 IDX(Cpu *c, u32 base, u16 e) {
    u32 r = e & 0x8000 ? c->a[e >> 12 & 7] : c->d[e >> 12 & 7];
    if (!(e & 0x800)) r = (u32)(i32)(i16)r;
#if AGA
    r <<= e >> 9 & 3;
    if (e & 0x100) {                        /* langes Erweiterungswort */
        u32 b = e & 0x80 ? 0 : base, bd = (e >> 4 & 3) == 2 ? (u32)(i32)(i16)F16(c) : (e >> 4 & 3) == 3 ? F32(c) : 0;
        int in = e & 7;
        if (e & 0x40) r = 0;
        if (!in) return b + bd + r;
        u32 od = (in & 3) == 2 ? (u32)(i32)(i16)F16(c) : (in & 3) == 3 ? F32(c) : 0;
        return in & 4 ? R32(b + bd) + r + od : R32(b + bd + r) + od;
    }
#endif
    return base + r + (i8)e;
}

#define OPS(B, S, W)                                                                                \
static inline void nz##B(Cpu *c, u##B v) { c->n = v >> (B - 1); c->z = !v; c->v = c->c = 0; }        \
static inline u##B and##B(Cpu *c, u##B a, u##B b) { a &= b; nz##B(c, a); return a; }                 \
static inline u##B or##B(Cpu *c, u##B a, u##B b) { a |= b; nz##B(c, a); return a; }                  \
static inline u##B eor##B(Cpu *c, u##B a, u##B b) { a ^= b; nz##B(c, a); return a; }                 \
static inline u##B add##B(Cpu *c, u##B a, u##B b) {                                                 \
    u##B r = a + b; c->n = r >> (B - 1); c->z = !r; c->x = c->c = r < a;                            \
    c->v = (u##B)((a ^ r) & (b ^ r)) >> (B - 1); return r; }                                        \
static inline void cmp##B(Cpu *c, u##B a, u##B b) {                                                 \
    u##B r = a - b; c->n = r >> (B - 1); c->z = !r; c->c = a < b;                                   \
    c->v = (u##B)((a ^ b) & (a ^ r)) >> (B - 1); }                                                  \
static inline u##B sub##B(Cpu *c, u##B a, u##B b) { cmp##B(c, a, b); c->x = c->c; return a - b; }    \
static inline u##B addx##B(Cpu *c, u##B a, u##B b) {                                                \
    u64 t = (u64)a + b + c->x; u##B r = (u##B)t; c->n = r >> (B - 1); if (r) c->z = 0;              \
    c->x = c->c = t >> B & 1; c->v = (u##B)((a ^ r) & (b ^ r)) >> (B - 1); return r; }              \
static inline u##B subx##B(Cpu *c, u##B a, u##B b) {                                                \
    u64 t = (u64)a - b - c->x; u##B r = (u##B)t; c->n = r >> (B - 1); if (r) c->z = 0;              \
    c->x = c->c = t >> B & 1; c->v = (u##B)((a ^ b) & (a ^ r)) >> (B - 1); return r; }              \
static inline u##B lsl##B(Cpu *c, u##B a, u32 n) {                                                  \
    if (n) { c->x = c->c = n <= B ? (u64)a >> (B - n) & 1 : 0; a = n < B ? (u##B)(a << n) : 0; }    \
    else c->c = 0;                                                                                  \
    c->n = a >> (B - 1); c->z = !a; c->v = 0; return a; }                                           \
static inline u##B lsr##B(Cpu *c, u##B a, u32 n) {                                                  \
    if (n) { c->x = c->c = n <= B ? a >> (n - 1) & 1 : 0; a = n < B ? a >> n : 0; } else c->c = 0;  \
    c->n = a >> (B - 1); c->z = !a; c->v = 0; return a; }                                           \
static inline u##B asr##B(Cpu *c, u##B a, u32 n) {                                                  \
    if (n) { u32 k = n < B ? n : B - 1; u32 l = (u32)((i64)(i##B)a >> (n < B ? n - 1 : B - 1)) & 1; \
        c->x = c->c = l; a = (u##B)((i##B)a >> k); if (n >= B) a = l ? (u##B)-1 : 0; }              \
    else c->c = 0;                                                                                  \
    c->n = a >> (B - 1); c->z = !a; c->v = 0; return a; }                                           \
static inline u##B asl##B(Cpu *c, u##B a, u32 n) {                                                  \
    u8 v = 0; c->c = 0;                                                                             \
    while (n--) { c->x = c->c = a >> (B - 1); a = (u##B)(a << 1); v |= c->c ^ (u8)(a >> (B - 1)); } \
    c->n = a >> (B - 1); c->z = !a; c->v = v; return a; }                                           \
static inline u##B rol##B(Cpu *c, u##B a, u32 n) {                                                  \
    u32 k = n % B; if (k) a = (u##B)(a << k | a >> (B - k));                                        \
    c->c = n ? a & 1 : 0; c->n = a >> (B - 1); c->z = !a; c->v = 0; return a; }                     \
static inline u##B ror##B(Cpu *c, u##B a, u32 n) {                                                  \
    u32 k = n % B; if (k) a = (u##B)(a >> k | a << (B - k));                                        \
    c->n = a >> (B - 1); c->c = n ? c->n : 0; c->z = !a; c->v = 0; return a; }                      \
static inline u##B roxl##B(Cpu *c, u##B a, u32 n) {                                                 \
    while (n--) { u8 o = a >> (B - 1); a = (u##B)(a << 1 | c->x); c->x = o; }                       \
    c->c = c->x; c->n = a >> (B - 1); c->z = !a; c->v = 0; return a; }                              \
static inline u##B roxr##B(Cpu *c, u##B a, u32 n) {                                                 \
    while (n--) { u8 o = a & 1; a = (u##B)(a >> 1 | (u##B)c->x << (B - 1)); c->x = o; }             \
    c->c = c->x; c->n = a >> (B - 1); c->z = !a; c->v = 0; return a; }
OPS(8, 0, 0) OPS(16, 0, 0) OPS(32, 0, 0)

static inline u8 abcd8(Cpu *c, u8 a, u8 b) {
    u32 lo = (a & 15) + (b & 15) + c->x, r = a + b + c->x, base = r;
    if (lo > 9) r += 6;
    c->c = c->x = r > 0x9F || (base > 0xFF);
    if (c->c) r += 0x60;
    c->v = (~base & r) >> 7 & 1; c->n = r >> 7 & 1; if ((u8)r) c->z = 0;
    return (u8)r;
}
static inline u8 sbcd8(Cpu *c, u8 a, u8 b) {
    i32 r = a - b - c->x, base = r, bcd = 0;
    if ((a & 15) - (b & 15) - c->x < 0) bcd = 6;
    if (base < 0) r -= 0x60;
    c->c = c->x = base - bcd < 0;
    r -= bcd;
    c->v = (base & ~r) >> 7 & 1; c->n = r >> 7 & 1; if ((u8)r) c->z = 0;
    return (u8)r;
}
static inline void divu(Cpu *c, int r, u16 v) {
    u32 q = c->d[r] / v, m = c->d[r] % v;
    c->c = 0;
    if (q > 0xFFFF) { c->v = 1; c->n = 1; c->z = 0; return; }
    c->d[r] = m << 16 | q; c->n = q >> 15; c->z = !q; c->v = 0;
}
static inline void divs(Cpu *c, int r, u16 v) {
    i64 a = (i32)c->d[r], q = a / (i16)v, m = a % (i16)v;
    c->c = 0;
    if (q != (i16)q) { c->v = 1; c->n = 1; c->z = 0; return; }
    c->d[r] = (u32)m << 16 | (u16)q; c->n = q < 0; c->z = !q; c->v = 0;
}
static inline u16 get_sr(Cpu *c) {
    return (cpu_trace ? 0x8000 : 0) | c->s << 13 | c->imask << 8 | c->x << 4 | c->n << 3 | c->z << 2 | c->v << 1 | c->c;
}
static inline void set_ccr(Cpu *c, u32 v) {
    c->x = v >> 4 & 1; c->n = v >> 3 & 1; c->z = v >> 2 & 1; c->v = v >> 1 & 1; c->c = v & 1;
}
void set_sr(Cpu *c, u32 v);
void do_rte(Cpu *c);
static inline void chk16(Cpu *c, u32 d, u16 v) {
    if ((i16)d < 0 || (i16)d > (i16)v) { c->n = (i16)d < 0; exception(c, 6); }
}
static inline void movem_store(Cpu *c, u16 m, u32 a, int size, int dir, int r) {
    for (int i = 0; i < 16; i++) if (m >> i & 1) {
        int k = dir < 0 ? 15 - i : i;
        u32 v = k < 8 ? c->d[k] : c->a[k - 8];
        if (dir < 0) a -= size;
        if (size == 4) W32(a, v); else W16(a, v);
        if (dir >= 0) a += size;
        c->cyc -= CYC(2 * size);
    }
    if (dir < 0) c->a[r] = a;
}
static inline void movem_load(Cpu *c, u16 m, u32 a, int size, int dir, int r) {
    for (int i = 0; i < 16; i++) if (m >> i & 1) {
        u32 v = size == 4 ? R32(a) : (u32)(i32)(i16)R16(a);
        if (i < 8) c->d[i] = v; else c->a[i - 8] = v;
        a += size; c->cyc -= CYC(2 * size);
    }
    if (dir > 0) c->a[r] = a;
}

/* Kontrollfluss des uebersetzten Codes. Rueckkehradressen liegen wie im Original auf dem
 * emulierten Stack, deshalb funktionieren auch Stack-Tricks der Originalprogramme. */
#define PRIV(at) do { if (!c->s) { c->pc = (at); exception(c, 8); return; } } while (0)
#define JUMP(t) do { c->pc = (t); return; } while (0)
#define CALL(t, ret) do { u32 t__ = (t); PUSH32(ret); c->pc = t__; return; } while (0)
#define RTS() do { c->pc = R32(c->a[7]); c->a[7] += 4; return; } while (0)
/* Blockanfang: bei faelligem Ereignis (Interrupt, Rasterzeile) hier unterbrechen */
#define BLOCK(at, n) do { if (c->cyc <= 0) { c->pc = (at); return; } c->cyc -= (n); } while (0)
#endif
