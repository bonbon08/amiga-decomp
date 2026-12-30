/* Ersatz fuer den kleinen Teil von Kickstart, den Bootbloecke und Lader brauchen. Kein ROM noetig. */
#include <stdio.h>
#include "amiga.h"
#include "state.h"
#include "dos.h"
#include "profile.h"

#define EXEC 0x0C00u
#define FAKE 0x1C00u              /* gemeinsame Basis aller uebrigen Bibliotheken */
#define ROM 0xF00000u
#define IOREQ 0x2400u
/* Bootblock und Startstapel liegen wie bei Kickstart unten: Lader benutzen das obere Ende des Chip-RAMs sofort selbst */
#define BOOT 0x2800u
#define BOOT_STACK 0x4000u
/* Freispeicher: oberes Halbmegabyte zuerst, wie bei einem A500 mit Erweiterung */
static struct { u32 low, high; } heap[2];
#define FAST_AT (AGA ? CHIP_SIZE : 0x80000u)
/* Groessere Programme geben laufend Speicher zurueck: Freiliste, nach Adresse sortiert, Nachbarn verschmolzen */
static struct { u32 at, size; } gap[4096];
static int n_gap;
void gap_free(u32 a, u32 size) {
    size = (size + (a & 7) + 7) & ~7u; a &= ~7u;
    if (!size) return;
    int i = 0;
    while (i < n_gap && gap[i].at < a) i++;
    if (i && gap[i - 1].at + gap[i - 1].size == a) { gap[--i].size += size; }
    else {
        if (n_gap == 4096) return;
        memmove(gap + i + 1, gap + i, (n_gap++ - i) * sizeof *gap);
        gap[i].at = a; gap[i].size = size;
    }
    if (i + 1 < n_gap && gap[i].at + gap[i].size == gap[i + 1].at) {
        gap[i].size += gap[i + 1].size;
        memmove(gap + i + 1, gap + i + 2, (--n_gap - i - 1) * sizeof *gap);
    }
}
u32 gap_alloc(u32 size, u32 type) {           /* 2 Chip, 4 Fast, sonst erst Fast */
    size = (size + 7) & ~7u;
    if (!size) return 0;
    for (int chip = type & 2 ? 1 : 0; chip <= (type & 4 ? 0 : 1); chip++)
        for (int i = 0; i < n_gap; i++) if ((gap[i].at < FAST_AT) == chip && gap[i].size >= size) {
            u32 a = gap[i].at;
            gap[i].at += size; gap[i].size -= size;
            if (!gap[i].size) memmove(gap + i, gap + i + 1, (--n_gap - i) * sizeof *gap);
            return a;
        }
    return 0;
}
u32 gap_avail(u32 type) {
    u32 sum = 0, max = 0;
    for (int i = 0; i < n_gap; i++) {
        if ((type & 2 && gap[i].at >= FAST_AT) || (type & 4 && gap[i].at < FAST_AT)) continue;
        sum += gap[i].size;
        if (gap[i].size > max) max = gap[i].size;
    }
    return type & 0x20000 ? max : sum;
}
int gap_at(u32 a, u32 size) {                        /* bestimmten Bereich belegen */
    size = (size + (a & 7) + 7) & ~7u; a &= ~7u;
    for (int i = 0; i < n_gap; i++) if (gap[i].at <= a && a + size <= gap[i].at + gap[i].size) {
        u32 at = gap[i].at, end = at + gap[i].size;
        memmove(gap + i, gap + i + 1, (--n_gap - i) * sizeof *gap);
        gap_free(at, a - at); gap_free(a + size, end - a - size);
        return 1;
    }
    return 0;
}
static u32 alloc(u32 size, u32 type) {   /* 4: Fast-RAM, das ist hier die Erweiterung ab $80000 */
    size = (size + 7) & ~7u;
    for (int i = 0; i < (type & 4 ? 1 : 2); i++) if (size && heap[i].low + size <= heap[i].high) { heap[i].low += size; return heap[i].low - size; }
    return 0;
}
static void release(u32 a, u32 size) {          /* nur der jeweils letzte Block wird wieder frei */
    size = (size + 7) & ~7u;
    for (int i = 0; i < 2; i++) if (a && a + size == heap[i].low) heap[i].low = a;
}
static u8 warned[8 * 512];
void hle_state(State *s) {
    ST(s, heap);
    if (AGA || dos_on) { ST(s, gap); ST(s, n_gap); }
    if (dos_on) dos_state(s);
}
int crashed;                      /* Fenster startet die Diskette dann neu */

static void vectors(u32 base, u32 rom) {
    for (int i = 1; i <= 170; i++) {
        u32 a = base - i * 6;
        W16(a, 0x4EF9); W32(a + 2, rom + i * 8);
    }
}
/* Copperliste des leeren Systembilds: setzt wie die echte in jedem Bild Zeilenversatz und Feinverschiebung zurueck.
   Manche Entpacker flackern mit diesen Registern und lassen irgendeinen Wert darin stehen */
void hle_copper(u32 at) { W32(at, 0x01080000); W32(at + 4, 0x010A0000); W32(at + 8, 0x01020000); W32(at + 12, 0xFFFFFFFE); }
/* MemList: manche Lader suchen sich ihren Speicher anhand der Liste selbst */
static void mem_list(void) {
    static const char *names[] = {"expansion memory", "chip memory"};
    u32 list = EXEC + 0x142, at = EXEC + 0x280, prev = list, low[] = {FAST_AT, 0x400}, high[] = {RAM_SIZE, FAST_AT};
    for (int i = 0; i < 2; i++, at += 64) {
        W32(prev, at); W32(at + 4, prev); W8(at + 8, 10); W8(at + 9, i ? 0xF6 : 0); W32(at + 10, at + 32);
        W16(at + 14, i ? 3 : 5); W32(at + 20, low[i]); W32(at + 24, high[i]); W32(at + 28, high[i] - low[i]);
        for (int k = 0; names[i][k]; k++) W8(at + 32 + k, names[i][k]);
        prev = at;
    }
    W32(prev, list + 4); W32(list + 4, 0); W32(list + 8, prev);
}
static void os_memory(void) {
    n_gap = 0;
    gap_free(BOOT_STACK, 0x80000 - BOOT_STACK - 0x100); gap_free(0x80000, CHIP_SIZE - 0x80000 - 0x1000);
#if AGA
    gap_free(CHIP_SIZE, RAM_SIZE - CHIP_SIZE - 0x1000);
#endif
}
void hle_boot(void) {
    heap[0].low = 0x80000; heap[0].high = 0xFF000;
    heap[1].low = BOOT_STACK; heap[1].high = 0x6FF00;
#if AGA
    n_gap = 0;
    gap_free(BOOT_STACK, 0x6C000 - 0x100); gap_free(0x80000, CHIP_SIZE - 0x80000 - 0x1000); gap_free(CHIP_SIZE, RAM_SIZE - CHIP_SIZE - 0x1000);
#endif
    crashed = 0; dos_on = 0; cpu_trace = 0;
    /* Standard-Ausnahmevektoren: sofort zurueckkehren */
    for (int i = 2; i < 64; i++) W32(i * 4, ROM + 0x8000 + i * 8);
    vectors(EXEC, ROM); vectors(FAKE, ROM + 0x1000);
    W32(4, EXEC);
    W32(EXEC + 0x26, ~EXEC);                    /* ChkBase */
    W32(EXEC + 0x3E, RAM_SIZE); W32(EXEC + 0x4E, 0);
    W16(EXEC + 0x14, 34); W16(FAKE + 0x14, 34);
    W32(FAKE + 0x26, 0x420); W32(FAKE + 0x32, 0x420);  /* GfxBase: Copperlisten */
    hle_copper(0x420);
    W8(EXEC + 0x212, 50); W8(EXEC + 0x213, 50);
    if (AGA) { W32(EXEC + 0x3E, CHIP_SIZE); W32(EXEC + 0x4E, RAM_SIZE); W16(EXEC + 0x128, 3); W8(FAKE + 0xEC, 15); W16(EXEC + 0x14, 39); W16(FAKE + 0x14, 39); }
    mem_list();
    if (!disk_read(0, 0, ram + BOOT, 1024)) { fprintf(stderr, "Keine Diskette\n"); return; }
    if (memcmp(ram + BOOT, "DOS", 3)) fprintf(stderr, "Diskette ist nicht bootfaehig\n");
    recomp_flush();
    hw_write(0xBFD100, 0x77, 1); hw_write(0xBFE201, 3, 1); hw_write(0xBFD300, 0xFF, 1); hw_write(0xBFD200, 0xC0, 1);
    hw_write(0xDFF096, 0x83F0, 2);
    hw_write(0xDFF09A, 0xC000, 2);
    cpu.a[7] = 0x7FFF0; cpu.usp = BOOT_STACK;
    cpu.a[6] = EXEC; cpu.a[1] = IOREQ;
    W32(IOREQ + 0x14, FAKE); W32(IOREQ + 0x18, FAKE);
    /* So hinterlaesst Kickstart den Block nach dem Lesen des Bootblocks; manche Lader bauen darauf */
    W16(IOREQ + 0x1C, 2); W32(IOREQ + 0x24, 1024); W32(IOREQ + 0x28, BOOT);
    /* Bootcode laeuft im Benutzermodus mit freigegebenen Interrupts */
    cpu.usp -= 4; W32(cpu.usp, ROM + 0x9000);
    set_sr(&cpu, 0);
    cpu.pc = BOOT + 12;
    if (game.os) { os_memory(); dos_boot(&cpu, 0); }
}
static u32 do_io(u32 io) {
    int cmd = R16(io + 0x1C) & 0xFF;
    u32 len = R32(io + 0x24), dst = R32(io + 0x28), off = R32(io + 0x2C);
    W8(io + 0x1F, 0); W32(io + 0x20, len);
    if (cmd == 2) {
        if (verbose) fprintf(stderr, "[boot] lese %x Bytes ab %x nach %x\n", len, off, dst);
        if ((dst & 0xFFFFFF) + len > RAM_SIZE || !disk_read(0, off, ram + (dst & 0xFFFFFF), len)) { W8(io + 0x1F, 20); return 20; }
        recomp_flush();
    } else if (cmd == 3 || cmd == 11) {
        if ((dst & 0xFFFFFF) + len > RAM_SIZE || !disk_write(0, off, ram + (dst & 0xFFFFFF), len)) { W8(io + 0x1F, 20); return 20; }
    } else if (cmd == 9) hw_write(0xBFD100, R32(io + 0x24) ? 0x77 : 0xF7, 1);
    return 0;
}
int hle_call(Cpu *c) {
    u32 id = c->pc - ROM, *d = c->d, *a = c->a;
    if (verbose > 1 && id < 0x7000) fprintf(stderr, "[ruf] %d %x -%d d0 %x d1 %x a0 %x a1 %x von %x\n", frame_count, id >> 12, (id & 0xFFF) / 8 * 6, d[0], d[1], a[0], a[1], a[7] < RAM_SIZE - 4 ? R32(a[7]) : 0);
    if (id >= 0x8000 && id < 0x9000) {          /* unbehandelter Vektor */
        int v = (id - 0x8000) / 8;
        if (dos_on && v >= 25 && v <= 31) return dos_interrupt(c, v - 24);
        if (v >= 25 && v <= 31) {
            static const u16 m[8] = {0, 7, 8, 0x70, 0x780, 0x1800, 0x2000, 0};
            hw_write(0xDFF09C, m[v - 24], 2);
            if (v == 26) hw_read(0xBFED01, 1);
            if (v == 30) hw_read(0xBFDD00, 1);
        } else {
            fprintf(stderr, "Ausnahme %d bei %x, Bild %d\n", v, R32(a[7] + 2), frame_count);
            c->cyc = c->debt = 0; c->stopped = 1; c->imask = 7;
            crashed = 1;
            return 1;
        }
        do_rte(c);
        c->cyc -= 60;
        return 1;
    }
    if (dos_on && id >= 0x9100 && dos_trap(c, id)) return 1;
    if (id == 0x9010 && !dos_on) {               /* RomTag der dos.library: ab hier uebernimmt der AmigaDOS-Ersatz */
        os_memory();
        dos_boot(c, 1);
        return 1;
    }
    if (id == 0x9000 && !d[0] && (a[0] && a[0] < RAM_SIZE || a[0] == ROM + 0x9010)) {   /* Bootblock nennt in a0 die Startadresse */
        a[7] -= 4; W32(a[7], ROM + 0x9008);
        c->pc = a[0];
        return 1;
    }
    if (id >= 0x9000) { fprintf(stderr, "Bootcode ist zurueckgekehrt (d0=%x a0=%x)\n", d[0], a[0]); c->stopped = 1; c->cyc = 0; return 1; }
    int lib = id >> 12, n = (id & 0xFFF) / 8, off = n * 6;
    c->cyc -= 200;
    if (dos_on) {
        u32 res;
        int how = lib ? dos_call(c, lib, off, id, &res) : dos_exec(c, off, id, &res);
        if (how == 2) return 1;
        if (how) { d[0] = res; c->z = !res; c->n = res >> 31; c->pc = R32(a[7]); a[7] += 4; return 1; }
    }
    if (!lib && off == 30) {                    /* Supervisor(a5) */
        u16 sr = c->s << 13 | c->imask << 8;
        u32 ret = R32(a[7]);
        a[7] += 4;
        set_sr(c, sr | 0x2000);
        if (AGA) { a[7] -= 2; W16(a[7], 0); }
        a[7] -= 4; W32(a[7], ret);
        a[7] -= 2; W16(a[7], sr);
        c->pc = a[5];
        return 1;
    }
    u32 r = 0;
    if (!lib) switch (off) {
        case 96: {                              /* FindResident: nur die dos.library */
            static const char name[] = "dos.library";
            int i = 0;
            while (i < 12 && R8(a[1] + i) == (u8)name[i]) i++;
            if (i == 12) { W16(0x2700, 0x4AFC); W32(0x2700 + 22, ROM + 0x9010); r = 0x2700; }
            break; }
        case 120: hw_write(0xDFF09A, 0x4000, 2); r = d[0]; break;
        case 126: hw_write(0xDFF09A, 0xC000, 2); r = d[0]; break;
        case 132: case 138: r = d[0]; break;
        case 150: {                             /* SuperState */
            u32 ret = R32(a[7]), usp = a[7] + 4;
            if (!c->s) { set_sr(c, 0x2000 | c->imask << 8); a[7] = usp; a[7] -= 4; W32(a[7], ret); r = c->ssp; }
            break; }
        case 156: { u32 ret = R32(a[7]); c->ssp = d[0]; c->usp = a[7] + 4; set_sr(c, 0); a[7] = c->usp - 4; W32(a[7], ret); break; }
        case 198: case 204: {                   /* AllocMem, AllocAbs */
            if (off == 204) { r = a[1]; break; }
#if AGA
            r = gap_alloc(d[0], d[1]);
#else
            r = alloc(d[0], d[1]);
#endif
            if (r && d[1] & 0x10000) for (u32 i = 0; i < d[0]; i += 4) W32(r + i, 0);
            if (verbose) fprintf(stderr, "[boot] AllocMem(%x, %x) = %x\n", d[0], d[1], r);
            break; }
#if AGA
        case 210: if (a[1]) gap_free(a[1], d[0]); break;
        case 216: r = gap_avail(d[1]); break;
        case 534: r = a[1] < CHIP_SIZE ? 3 : a[1] < RAM_SIZE ? 5 : 0; break;     /* TypeOfMem */
#else
        case 210: release(a[1], d[0]); break;
        case 216: {                             /* AvailMem: Summe oder groesster Block */
            u32 x = heap[0].high - heap[0].low, y = heap[1].high - heap[1].low;
            r = d[1] & 4 ? x : d[1] & 0x20000 ? (x > y ? x : y) : x + y;
            break; }
#endif
        case 294: r = a[1] ? 0 : 0x2600; break; /* FindTask: nur der eigene Task */
        case 414: case 288: break;                        /* RemTask */
        case 354: case 360: r = d[0]; break;              /* AddPort, RemPort: Auftraege sind sofort fertig */
        case 408: case 552: case 498: r = FAKE; break;
        case 444: W32(a[1] + 0x14, FAKE); break;
        case 456: case 462: case 474: r = do_io(a[1]); break;
        case 468: r = a[1]; break;
        case 624: case 630: for (u32 i = 0; i < d[0]; i++) W8(a[1] + i, R8(a[0] + i)); break;
        case 636: case 642: break;
        default: goto unknown;
    } else {
unknown:
        if (n < 512 && !warned[lib * 512 + n]) { warned[lib * 512 + n] = 1; fprintf(stderr, "%s -%d nicht nachgebildet, liefert 0 (von %x)\n", lib == 2 ? "dos" : lib == 3 ? "graphics" : lib == 4 ? "intuition" : lib ? "Bibliothek" : "exec", off, R32(a[7])); }
    }
    d[0] = r; c->z = !r; c->n = r >> 31;            /* viele Aufrufer fragen gleich die Flags ab */
    c->pc = R32(a[7]); a[7] += 4;
    return 1;
}
