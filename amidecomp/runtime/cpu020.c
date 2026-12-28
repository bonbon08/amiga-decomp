/* Zusaetzliche Befehle des 68020, nur in der AGA-Bauvariante. Alles andere erledigt interp.c. */
#include "cpu_ops.h"
#if AGA
static u32 cacr;

/* Adresse eines Speicheroperanden; size zaehlt bei (An)+ und -(An) */
static u32 ea(Cpu *c, int mode, int r, int size) {
    u32 a;
    switch (mode) {
    case 2: return c->a[r];
    case 3: a = c->a[r]; c->a[r] += size == 1 && r == 7 ? 2 : size; return a;
    case 4: return c->a[r] -= size == 1 && r == 7 ? 2 : size;
    case 5: a = c->a[r]; return a + (i16)F16(c);
    case 6: a = c->a[r]; { u16 e = F16(c); return IDX(c, a, e); }
    }
    a = c->pc;
    if (r == 0) return (u32)(i16)F16(c);
    if (r == 1) return F32(c);
    if (r == 2) return a + (i16)F16(c);
    u16 e = F16(c);
    return IDX(c, a, e);
}
static u32 load(Cpu *c, int op, int size) {
    int mode = op >> 3 & 7, r = op & 7;
    if (mode < 2) return mode ? c->a[r] : c->d[r];
    if (mode == 7 && r == 4) return size == 4 ? F32(c) : size == 2 ? F16(c) : (u8)F16(c);
    u32 a = ea(c, mode, r, size);
    return size == 4 ? R32(a) : size == 2 ? R16(a) : R8(a);
}
static int cond(Cpu *c, int k) {
    int v;
    switch (k >> 1) {
    case 0: v = 1; break;
    case 1: v = !c->c && !c->z; break;
    case 2: v = !c->c; break;
    case 3: v = !c->z; break;
    case 4: v = !c->v; break;
    case 5: v = !c->n; break;
    case 6: v = c->n == c->v; break;
    default: v = !c->z && c->n == c->v;
    }
    return v ^ (k & 1);
}
void bcc_long(Cpu *c, u16 op) {
    u32 base = c->pc, d = F32(c);
    int k = op >> 8 & 15;
    c->cyc -= CYC(12);
    if (k == 1) PUSH32(c->pc);
    if (k < 2 || cond(c, k)) c->pc = base + d;
}
static void muldiv(Cpu *c, u16 op) {
    u16 e = F16(c);
    u32 v = load(c, op, 4), *q = &c->d[e >> 12 & 7], *h = &c->d[e & 7];
    int sign = e & 0x800, wide = e & 0x400;
    c->cyc -= CYC(op & 0x40 ? 90 : 48);
    if (!(op & 0x40)) {
        u64 r = sign ? (u64)((i64)(i32)v * (i32)*q) : (u64)v * *q;
        if (wide) { *h = r >> 32; *q = (u32)r; c->n = r >> 63; c->z = !r; c->v = 0; }
        else { c->v = sign ? (i64)r != (i32)r : r >> 32 != 0; *q = (u32)r; c->n = *q >> 31; c->z = !*q; }
        c->c = 0;
        return;
    }
    if (!v) { exception(c, 5); return; }
    c->c = 0;
    u32 quo, rem;
    if (sign) {
        i64 a = wide ? (i64)((u64)*h << 32 | *q) : (i32)*q, b = (i32)v;
        if (b == -1 ? a == INT64_MIN || -a != (i32)-a : a / b != (i32)(a / b)) { c->v = 1; return; }
        quo = (u32)(b == -1 ? -a : a / b); rem = (u32)(b == -1 ? 0 : a % b);
    } else {
        u64 a = wide ? (u64)*h << 32 | *q : *q;
        if (a / v >> 32) { c->v = 1; return; }
        quo = a / v; rem = a % v;
    }
    *h = rem; *q = quo;                 /* bei gleichem Register bleibt der Quotient */
    c->v = 0; c->n = quo >> 31; c->z = !quo;
}
static int bitfield(Cpu *c, u16 op) {
    int mode = op >> 3 & 7, r = op & 7, type = op >> 8 & 7;
    if (mode == 1 || mode == 3 || mode == 4 || (mode == 7 && r > 3)) return 0;
    u16 e = F16(c);
    i32 off = e & 0x800 ? (i32)c->d[e >> 6 & 7] : e >> 6 & 31;
    int w = (e & 0x20 ? c->d[e & 7] : e) & 31, bit = 0, bytes = 0;
    u32 *dn = &c->d[e >> 12 & 7], at = 0, f, mask;
    u64 raw = 0;
    if (!w) w = 32;
    mask = w == 32 ? ~0u : (1u << w) - 1;
    if (!mode) {
        int o = off & 31;
        f = (o ? c->d[r] << o | c->d[r] >> (32 - o) : c->d[r]) >> (32 - w);
    } else {
        at = ea(c, mode, r, 4) + (off >> 3);
        bit = off & 7; bytes = (bit + w + 7) / 8;
        for (int i = 0; i < bytes; i++) raw |= (u64)R8(at + i) << (32 - i * 8);
        f = (u32)(raw >> (40 - bit - w)) & mask;
    }
    c->cyc -= CYC(24);
    u32 put = f;
    if (type == 7) f = put = *dn & mask;
    c->n = f >> (w - 1) & 1; c->z = !f; c->v = c->c = 0;
    switch (type) {
    case 1: *dn = f; return 1;
    case 3: *dn = c->n ? f | ~mask : f; return 1;
    case 5: *dn = (mode ? off : off & 31) + (f ? __builtin_clz(f) - (32 - w) : w); return 1;
    case 0: return 1;
    case 2: put = ~f & mask; break;
    case 4: put = 0; break;
    case 6: put = mask; break;
    }
    if (!mode) {
        int o = off & 31, s = 32 - w;
        u32 m = mask << s, p = put << s;
        if (o) { m = m >> o | m << (32 - o); p = p >> o | p << (32 - o); }
        c->d[r] = (c->d[r] & ~m) | p;
    } else {
        int s = 40 - bit - w;
        raw = (raw & ~((u64)mask << s)) | (u64)put << s;
        for (int i = 0; i < bytes; i++) W8(at + i, (u8)(raw >> (32 - i * 8)));
    }
    return 1;
}
/* 1: ausgefuehrt; 0: auch auf dem 68020 ungueltig oder nicht nachgebildet */
int op020(Cpu *c, u16 op) {
    int r = op & 7, mode = op >> 3 & 7;
    if ((op & 0xF8C0) == 0xE8C0) return bitfield(c, op);
    if ((op & 0xFF80) == 0x4C00) { if (mode == 1) return 0; muldiv(c, op); return 1; }
    if ((op & 0xFFF8) == 0x49C0) { c->d[r] = (u32)(i8)c->d[r]; nz32(c, c->d[r]); c->cyc -= CYC(4); return 1; }
    if ((op & 0xFFF8) == 0x4808) {
        u32 d = F32(c);
        c->a[7] -= 4; W32(c->a[7], c->a[r]); c->a[r] = c->a[7]; c->a[7] += d;
        c->cyc -= CYC(16);
        return 1;
    }
    if (op == 0x4E74) { i16 d = F16(c); c->pc = R32(c->a[7]); c->a[7] += 4 + d; c->cyc -= CYC(16); return 1; }
    if (op == 0x4E7A || op == 0x4E7B) {
        if (!c->s) return 0;
        u16 e = F16(c);
        u32 *x = e & 0x8000 ? &c->a[e >> 12 & 7] : &c->d[e >> 12 & 7];
        int k = e & 0xFFF;
        if (op & 1) { if (k == 2) cacr = *x & 3; else if (k == 0x800) c->usp = *x; }
        else *x = k == 2 ? cacr : k == 0x800 ? c->usp : 0;      /* VBR bleibt 0 */
        c->cyc -= CYC(12);
        return 1;
    }
    int s = op >> 6 & 3, size = 1 << s;
    if (s < 3 && ((op & 0xFF00) == 0x4A00 || (op & 0xFF00) == 0x0C00)) {    /* TST/CMPI mit An, PC-relativ, # */
        if ((mode == 1 && s == 0) || (mode == 7 && r > 4)) return 0;
        u32 im = 0, v;
        if (op < 0x4000) { if (mode == 1 || (mode == 7 && r == 4)) return 0; im = s == 2 ? F32(c) : F16(c); }
        v = load(c, op, size);
        if (op < 0x4000) { if (s == 2) cmp32(c, v, im); else if (s) cmp16(c, v, im); else cmp8(c, v, im); }
        else if (s == 2) nz32(c, v); else if (s) nz16(c, v); else nz8(c, v);
        c->cyc -= CYC(8);
        return 1;
    }
    return 0;
}
#endif
