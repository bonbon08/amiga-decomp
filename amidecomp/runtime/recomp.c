/* Verteiler: waehlt je Adresse uebersetzten Code oder den Interpreter */
#include <stdio.h>
#include <stdlib.h>
#include "recomp.h"
#include "remaster.h"

enum { UNKNOWN, VALID, STALE };
int use_translated = 1;
u64 n_interp, n_native;
static u8 *state;
static i32 first[RAM_SIZE >> 1];    /* Einsprung + 1, mehrere Fassungen je Adresse sind verkettet */
static i32 *next;
static u8 codemap[RAM_SIZE + 8];
static i32 page_first[(RAM_SIZE >> 8) + 1];
static struct { i32 chunk, next; } *page_list;

void recomp_init(void) {
    int refs = 0;
    state = calloc(n_chunks + 1, 1);
    next = calloc(n_entries + 1, sizeof *next);
    for (int i = n_entries - 1; i >= 0; i--) {
        u32 a = entries[i].addr >> 1;
        if (a >= RAM_SIZE >> 1) continue;
        next[i] = first[a];
        first[a] = i + 1;
    }
    for (int i = 0; i < n_chunks; i++) refs += (chunks[i].end >> 8) - (chunks[i].start >> 8) + 1;
    page_list = calloc(refs + 1, sizeof *page_list);
    int n = 0;
    for (int i = 0; i < n_chunks; i++) {
        const Chunk *k = &chunks[i];
        if (k->end > RAM_SIZE) continue;
        const u16 *v = k->var;
        for (u32 a = k->start; a < k->end; a++) {
            if (a - k->start == *v) v++;
            else codemap[a] = 1;
        }
        for (u32 p = k->start >> 8; p <= (k->end - 1) >> 8; p++) {
            codepage[p] |= 1;
            page_list[++n].chunk = i;
            page_list[n].next = page_first[p];
            page_first[p] = n;
        }
    }
}
void recomp_flush(void) { memset(state, UNKNOWN, n_chunks); }

void cpu_break(Cpu *c) { c->debt += c->cyc; c->cyc = 0; }

extern Cpu cpu;
void code_written(u32 a, int size) {
    int hit = 0;
    if (codepage[a >> 8] & 2 && rm_shadow && !rm_blitting) rm_clear(a, size);
    for (int i = 0; i < size; i++) hit |= codemap[a + i];
    if (!hit) return;
    for (u32 p = a >> 8; p <= (a + size - 1) >> 8; p++)
        for (i32 n = page_first[p]; n; n = page_list[n].next) {
            const Chunk *k = &chunks[page_list[n].chunk];
            if (a < k->end && a + size > k->start) state[page_list[n].chunk] = UNKNOWN;
        }
    cpu_break(&cpu);
}
static int check(int i) {
    const Chunk *k = &chunks[i];
    const u16 *v = k->var;
    u32 pos = 0, len = k->end - k->start;
    int ok = 1;
    while (ok && pos < len) {          /* veraenderliche Bytes auslassen */
        u32 stop = *v < len ? *v : len;
        ok = !memcmp(ram + k->start + pos, k->bytes + pos, stop - pos);
        pos = stop + 1;
        if (*v != 0xFFFF) v++;
    }
    return state[i] = ok ? VALID : STALE;
}

/* Protokoll ausgefuehrter, noch nicht uebersetzter Befehle: bis zu 8 Fassungen je Adresse */
typedef struct { u8 n, b[8][10]; } Seen;
static Seen **seen;
void trace_start(void) { seen = calloc(RAM_SIZE >> 1, sizeof *seen); }
static void trace(u32 a) {
    Seen *s = seen[a >> 1];
    if (!s) s = seen[a >> 1] = calloc(1, sizeof *s);
    for (int i = 0; i < s->n; i++) if (!memcmp(s->b[i], ram + a, 10)) return;
    if (s->n < 8) memcpy(s->b[s->n++], ram + a, 10);
}
int trace_save(const char *path) {
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    for (u32 a = 0; a < RAM_SIZE >> 1; a++) if (seen[a])
        for (int i = 0; i < seen[a]->n; i++) {
            fprintf(f, "%x ", a * 2);
            for (int k = 0; k < 10; k++) fprintf(f, "%02x", seen[a]->b[i][k]);
            fputc('\n', f);
        }
    return !fclose(f);
}

/* Pruefmodus: jeden n-ten Block uebersetzt und interpretiert rechnen und vergleichen.
 * Bloecke mit Hardwarezugriff werden ausgelassen, weil der sich nicht wiederholen laesst. */
int verify_every;
u64 n_verified, n_verify_bad;
int hw_touched;
static int verify(Cpu *c, int k) {
    static u8 before[RAM_SIZE], after[RAM_SIZE];
    Cpu start = *c, got;
    memcpy(before, ram, RAM_SIZE);
    hw_touched = 0;
    c->cyc = 1; c->debt = 0;
    chunks[k].fn(c);                   /* genau ein Block: der naechste Anfang bricht ab */
    got = *c;
    if (hw_touched) { c->cyc = start.cyc + c->cyc + c->debt - 1; c->debt = start.debt; return 1; }
    memcpy(after, ram, RAM_SIZE);
    memcpy(ram, before, RAM_SIZE);
    *c = start;
    /* Der Block kann sein Ende mehrmals durchlaufen (pea auf den naechsten Befehl ... rts): dann zaehlt der passende Durchgang */
    int n = 0, same = 0;
    do {
        do { c->cyc = 1; c->debt = 0; interp_step(c); n++; } while (c->pc != got.pc && n < 2000 && !hw_touched);
        same = !memcmp(c->d, got.d, sizeof c->d + sizeof c->a) && c->pc == got.pc && c->x == got.x && c->n == got.n &&
               c->z == got.z && c->v == got.v && c->c == got.c && !memcmp(ram, after, RAM_SIZE);
    } while (!same && n < 2000 && !hw_touched);
    n_verified++;
    if (!same && n_verify_bad++ < 10) fprintf(stderr, "ABWEICHUNG im Block %x bis %x\n", start.pc, got.pc);
    memcpy(ram, after, RAM_SIZE);
    *c = got;
    c->cyc = start.cyc + got.cyc + got.debt - 1; c->debt = start.debt;
    return 1;
}

int hle_call(Cpu *c);
/* Einzelschritt: nach dem Befehl folgt Ausnahme 9, ausser er wurde gar nicht erst ausgefuehrt */
static void traced_step(Cpu *c) {
    u32 pc = c->pc;
    cpu_vector = 0;
    n_interp++;
    if (!(pc >= 0xF00000 && pc < 0xF10000 && hle_call(c))) interp_step(c);
    if (cpu_vector != 4 && cpu_vector != 8 && cpu_vector != 10 && cpu_vector != 11) { exception(c, 9); c->cyc -= CYC(34); }
}
void cpu_run(Cpu *c) {
    while (c->cyc > 0) {
        u32 pc = c->pc &= 0xFFFFFF;
        if (cpu_trace) { traced_step(c); continue; }
        if (pc < RAM_SIZE - 8 && !(pc & 1)) {
            if (use_translated) {
                i32 e = first[pc >> 1];
                for (; e; e = next[e - 1]) {
                    int k = entries[e - 1].chunk;
                    if (state[k] == VALID || (state[k] == UNKNOWN && check(k) == VALID)) {
                        n_native++;
                        if (verify_every && n_native % verify_every == 0) verify(c, k);
                        else chunks[k].fn(c);
                        break;
                    }
                }
                if (e) continue;
            }
            if (seen) trace(pc);
        } else if (pc >= 0xF00000 && pc < 0xF10000 && hle_call(c)) continue;
        n_interp++;
        interp_step(c);
    }
}
