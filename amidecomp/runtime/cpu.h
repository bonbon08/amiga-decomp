/* 68000-Zustand und Speicherzugriff fuer uebersetzten Code und Interpreter */
#ifndef CPU_H
#define CPU_H
#include <stdint.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t i8; typedef int16_t i16; typedef int32_t i32; typedef int64_t i64;

typedef struct Cpu {
    u32 d[8], a[8], pc;
    u8 x, n, z, v, c;      /* Flags als 0/1 */
    u8 s, imask, stopped;
    u32 usp, ssp;
    i32 cyc;               /* verbleibende Takte bis zum naechsten Ereignis */
    i32 debt;              /* zurueckgelegte Takte nach cpu_break() */
} Cpu;

/* AGA=1: Bauvariante wie ein Amiga 1200 mit 68020, 2 MB Chip-RAM und 8 MB Fast-RAM direkt dahinter */
#ifndef AGA
#define AGA 0
#endif
#if AGA
#define RAM_SIZE 0xA00000u
#define CHIP_SIZE 0x200000u
#define CYC(n) ((n) / 4)       /* 68020 mit Fast-RAM gegenueber dem 68000 */
void bcc_long(Cpu *c, u16 op);
int op020(Cpu *c, u16 op);
#else
#define RAM_SIZE 0x100000u /* 1 MB Chip-RAM */
#define CHIP_SIZE RAM_SIZE
#define CYC(n) (n)
#define op020(c, op) 0
#endif
extern u8 ram[RAM_SIZE + 8];
extern u8 codepage[(RAM_SIZE >> 8) + 1]; /* 1: Seite enthaelt uebersetzten Code */

u32 hw_read(u32 a, int size);
void hw_write(u32 a, u32 v, int size);
void code_written(u32 a, int size);
extern u8 cpu_trace, cpu_vector;         /* Trace-Bit im Statusregister; Nummer der letzten Ausnahme */
void hw_reset(Cpu *c);
void interp_step(Cpu *c);
void exception(Cpu *c, int vec);
void set_sr(Cpu *c, u32 v);
void do_rte(Cpu *c);

static inline u8 R8(u32 a) {
    a &= 0xFFFFFF;
    return a < RAM_SIZE ? ram[a] : (u8)hw_read(a, 1);
}
static inline u16 R16(u32 a) {
    a &= 0xFFFFFF;
    if (a < RAM_SIZE) { u16 v; memcpy(&v, ram + a, 2); return __builtin_bswap16(v); }
    return (u16)hw_read(a, 2);
}
static inline u32 R32(u32 a) {
    a &= 0xFFFFFF;
    if (a < RAM_SIZE - 2) { u32 v; memcpy(&v, ram + a, 4); return __builtin_bswap32(v); }
    return hw_read(a, 2) << 16 | hw_read(a + 2, 2);
}
static inline void W8(u32 a, u32 v) {
    a &= 0xFFFFFF;
    if (a < RAM_SIZE) { ram[a] = (u8)v; if (codepage[a >> 8]) code_written(a, 1); }
    else hw_write(a, v & 0xFF, 1);
}
static inline void W16(u32 a, u32 v) {
    a &= 0xFFFFFF;
    if (a < RAM_SIZE) {
        u16 t = __builtin_bswap16((u16)v); memcpy(ram + a, &t, 2);
        if (codepage[a >> 8]) code_written(a, 2);
    } else hw_write(a, v & 0xFFFF, 2);
}
static inline void W32(u32 a, u32 v) {
    a &= 0xFFFFFF;
    if (a < RAM_SIZE - 2) {
        u32 t = __builtin_bswap32(v); memcpy(ram + a, &t, 4);
        if (codepage[a >> 8] | codepage[(a + 3) >> 8]) code_written(a, 4);
    } else { hw_write(a, v >> 16, 2); hw_write(a + 2, v & 0xFFFF, 2); }
}
#endif
