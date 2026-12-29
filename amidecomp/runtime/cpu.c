#include "cpu_ops.h"

u8 ram[RAM_SIZE + 8];
u8 codepage[(RAM_SIZE >> 8) + 1];

u8 cpu_trace, cpu_vector;

void set_sr(Cpu *c, u32 v) {
    cpu_trace = v >> 15 & 1;
    u8 s = v >> 13 & 1;
    if (s != c->s) {
        if (c->s) { c->ssp = c->a[7]; c->a[7] = c->usp; }
        else { c->usp = c->a[7]; c->a[7] = c->ssp; }
        c->s = s;
    }
    c->imask = v >> 8 & 7;
    set_ccr(c, v);
}
void exception(Cpu *c, int vec) {
    u16 sr = get_sr(c);
    set_sr(c, (sr | 0x2000) & 0x7FFF);
    cpu_vector = vec;
    if (AGA) { c->a[7] -= 2; W16(c->a[7], vec * 4); }     /* Rahmenformat 0 */
    c->a[7] -= 4; W32(c->a[7], c->pc);
    c->a[7] -= 2; W16(c->a[7], sr);
    c->pc = R32(vec * 4);
    c->stopped = 0;
}
void do_rte(Cpu *c) {
    u16 sr = R16(c->a[7]);
    c->pc = R32(c->a[7] + 2);
    c->a[7] += AGA ? 8 : 6;
    set_sr(c, sr);
}
