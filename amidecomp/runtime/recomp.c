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

/* Grundstock des Programms und dazugeladene Teile (learn.c) in einer Tabelle */
static Chunk *all;
static Entry *ins;
static int n_all, n_ins;
static struct { const Chunk *c; const Entry *e; int nc, ne; } part[64];
static int n_parts, base_only;
int recomp_add(const Chunk *c, int nc, const Entry *e, int ne) {
    if (n_parts == 64 || nc < 0 || ne < 0) return 0;
    part[n_parts].c = c; part[n_parts].nc = nc; part[n_parts].e = e; part[n_parts++].ne = ne;
    return 1;
}
static void gather_parts(void) {
    int parts = base_only ? 0 : n_parts;
    n_all = n_chunks; n_ins = n_entries;
    for (int i = 0; i < parts; i++) n_all += part[i].nc, n_ins += part[i].ne;
    all = realloc(all, (n_all + 1) * sizeof *all); ins = realloc(ins, (n_ins + 1) * sizeof *ins);
    int c = 0, e = 0;
    for (int i = -1; i < parts; i++) {
        const Entry *from = i < 0 ? entries : part[i].e;
        int nc = i < 0 ? n_chunks : part[i].nc, ne = i < 0 ? n_entries : part[i].ne;
        memcpy(all + c, i < 0 ? chunks : part[i].c, nc * sizeof *all);
        for (int k = 0; k < ne; k++) ins[e + k] = (Entry){from[k].addr, from[k].chunk + c};
        c += nc; e += ne;
    }
}
void recomp_base_only(int on) { if (on != base_only) { base_only = on; if (n_parts) recomp_init(); } }
/* Grundstock fuer amidecomp/nachbau.py */
int recomp_describe(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    fwrite(&n_chunks, 4, 1, f);
    for (int i = 0; i < n_chunks; i++) {
        const Chunk *k = &chunks[i];
        u32 n = 0, head[3] = {k->start, k->end - k->start};
        while (k->var[n] != 0xFFFF) n++;
        head[2] = n;
        fwrite(head, 4, 3, f); fwrite(k->bytes, 1, head[1], f); fwrite(k->var, 2, n, f);
    }
    fwrite(entries, sizeof *entries, n_entries, f);
    return !fclose(f);
}

void recomp_init(void) {
    int refs = 0;
    gather_parts();
    memset(first, 0, sizeof first); memset(page_first, 0, sizeof page_first); memset(codemap, 0, sizeof codemap);
    for (u32 p = 0; p < RAM_SIZE >> 8; p++) codepage[p] &= ~1;
    free(state); free(next); free(page_list);
    state = calloc(n_all + 1, 1);
    next = calloc(n_ins + 1, sizeof *next);
    for (int i = n_ins - 1; i >= 0; i--) {
        u32 a = ins[i].addr >> 1;
        if (a >= RAM_SIZE >> 1) continue;
        next[i] = first[a];
        first[a] = i + 1;
    }
    for (int i = 0; i < n_all; i++) refs += (all[i].end >> 8) - (all[i].start >> 8) + 1;
    page_list = calloc(refs + 1, sizeof *page_list);
    int n = 0;
    for (int i = 0; i < n_all; i++) {
        const Chunk *k = &all[i];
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
void recomp_flush(void) { memset(state, UNKNOWN, n_all); }

void cpu_break(Cpu *c) { c->debt += c->cyc; c->cyc = 0; }

extern Cpu cpu;
void code_written(u32 a, int size) {
    int hit = 0;
    if (codepage[a >> 8] & 2 && rm_shadow && !rm_blitting) rm_clear(a, size);
    for (int i = 0; i < size; i++) hit |= codemap[a + i];
    if (!hit) return;
    for (u32 p = a >> 8; p <= (a + size - 1) >> 8; p++)
        for (i32 n = page_first[p]; n; n = page_list[n].next) {
            const Chunk *k = &all[page_list[n].chunk];
            if (a < k->end && a + size > k->start) state[page_list[n].chunk] = UNKNOWN;
        }
    cpu_break(&cpu);
}
static int check(int i) {
    const Chunk *k = &all[i];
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
typedef struct { u8 n, stale, step, (*b)[10]; } Seen;
static Seen **seen;
static FILE *snap;                  /* Abbilder der Seiten rund um neuen Code, fuer amidecomp/explore.py */
static u8 *snap_was, *snap_near;
static int snap_new;
int trace_count, trace_limit = 200 << 20;
void trace_start(void) {
    seen = calloc(RAM_SIZE >> 1, sizeof *seen);
    snap = tmpfile(); snap_was = calloc(RAM_SIZE, 1); snap_near = calloc(RAM_SIZE >> 8, 1);
}
static void trace(u32 a, int stale) {
    Seen *s = seen[a >> 1];
    if (!s) {
        s = seen[a >> 1] = calloc(1, sizeof *s);
        snap_new = 1;
        for (int p = (int)(a >> 8) - 16; p <= (int)(a >> 8) + 16; p++) if (p >= 0 && p < RAM_SIZE >> 8) snap_near[p] |= 1;
    }
    s->stale |= stale;
    for (int i = 0; i < s->n; i++) if (!memcmp(s->b[i], ram + a, 10)) return;
    if (s->n == 64) return;
    if (!(s->n & s->n - 1)) s->b = realloc(s->b, (s->n ? s->n * 2 : 1) * 10);
    memcpy(s->b[s->n++], ram + a, 10);
    trace_count++;
}
/* Nur geaenderte Seiten; je Bild hoechstens einmal, wenn neuer Code dazukam */
void trace_snapshot(void) {
    if (!snap_new || !snap || ftell(snap) > trace_limit) return;
    snap_new = 0;
    for (u32 p = 0; p < RAM_SIZE >> 8; p++) if (snap_near[p] && (!(snap_near[p] & 2) || memcmp(snap_was + (p << 8), ram + (p << 8), 256))) {
        snap_near[p] |= 2;
        memcpy(snap_was + (p << 8), ram + (p << 8), 256);
        fwrite(&p, 4, 1, snap); fwrite(ram + (p << 8), 256, 1, snap);
    }
    fwrite(&(u32){0xFFFFFFFF}, 4, 1, snap);
}
int trace_save(const char *path, int images) {
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    for (u32 a = 0; a < RAM_SIZE >> 1; a++) if (seen[a])
        for (int i = 0; i < seen[a]->n; i++) {
            fprintf(f, "%x ", a * 2);
            for (int k = 0; k < 10; k++) fprintf(f, "%02x", seen[a]->b[i][k]);
            fputc('\n', f);
        }
    for (u32 a = 0; a < RAM_SIZE >> 1; a++) if (seen[a] && seen[a]->stale) fprintf(f, "! %x\n", a * 2);
    for (u32 a = 0; a < RAM_SIZE >> 1; a++) if (seen[a] && seen[a]->step) fprintf(f, "* %x\n", a * 2);
    if (!images) return !fclose(f);
    snap_new = 1;
    trace_snapshot();
    char name[1100];
    snprintf(name, sizeof name, "%s", path);
    char *dot = strrchr(name, '.');
    if (snap && dot && !strcmp(dot, ".txt")) {
        strcpy(dot, ".ram");
        FILE *o = fopen(name, "wb");
        static u8 buf[1 << 16];
        size_t n;
        rewind(snap);
        while (o && (n = fread(buf, 1, sizeof buf, snap))) fwrite(buf, 1, n, o);
        if (o) fclose(o);
        fseek(snap, 0, SEEK_END);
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
    all[k].fn(c);                   /* genau ein Block: der naechste Anfang bricht ab */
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
/* Uebersetztes Stueck aus genau einem Befehl, etwa fuer Kopierschutz, der sich schrittweise entschluesselt */
static int native_step(Cpu *c, u32 pc) {
    if (!use_translated || pc >= RAM_SIZE - 8 || pc & 1) return 0;
    for (i32 e = first[pc >> 1]; e; e = next[e - 1]) {
        int k = ins[e - 1].chunk;
        if (all[k].single && (state[k] == VALID || (state[k] == UNKNOWN && check(k) == VALID))) { n_native++; all[k].fn(c); return 1; }
    }
    return 0;
}
/* Einzelschritt: nach dem Befehl folgt Ausnahme 9, ausser er wurde gar nicht erst ausgefuehrt */
static void traced_step(Cpu *c) {
    u32 pc = c->pc;
    cpu_vector = 0;
    if (!(pc >= 0xF00000 && pc < 0xF10000 && hle_call(c)) && !native_step(c, pc)) {
        n_interp++;
        if (seen && pc < RAM_SIZE - 10 && !(pc & 1)) { trace(pc, 0); seen[pc >> 1]->step = 1; }
        interp_step(c);
    }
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
                    int k = ins[e - 1].chunk;
                    if (state[k] == VALID || (state[k] == UNKNOWN && check(k) == VALID)) {
                        n_native++;
                        if (verify_every && n_native % verify_every == 0) verify(c, k);
                        else all[k].fn(c);
                        break;
                    }
                }
                if (e) continue;
            }
            if (seen) trace(pc, first[pc >> 1] != 0 && use_translated);
        } else if (pc >= 0xF00000 && pc < 0xF10000 && hle_call(c)) continue;
        n_interp++;
        interp_step(c);
    }
}
