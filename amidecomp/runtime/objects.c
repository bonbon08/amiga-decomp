/* Breitbild: Figuren und Schuesse in den Seitenstreifen, dazu Eingriffe ins Spiel laut Profil.
 * Das Spiel schneidet beides am alten Bildrand ab. Die Objektliste wird deshalb bei jedem fertigen Bild mitgelesen
 * und ausserhalb des alten Fensters nachgezeichnet.
 * Das Grafikformat ist das der Turrican-II-Routinen; alle Adressen kommen aus dem Profil. */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include "remaster.h"
#include "state.h"

static struct { u32 list, shots, n_shots, shot_table, fine_x, fine_y, ready, back, origin, drawn; int left; u32 bullets, n_bullets, bullet_gfx, jolt_x, jolt_y, jolt_xv, jolt_yv, ring; } o;
static struct { u32 a; int n, always; u8 old[32], neu[32]; } patch[24];
static int n_patch, patched;
/* Befehlsfolgen in nachgeladenem Levelcode: Adresse unbekannt, daher Suche im Bereich */
static struct { u8 old[32], neu[32]; int n; } find[24];
static struct { u32 a; int f; } hits[256];
static int n_find, n_hits;
static u32 find_lo, find_hi;

typedef struct { i32 x, y; u32 desc; u8 flash, shot, full; } Item;
typedef struct { Item it[128]; int n, x, y, ok, drawn, fine, slot; } Items;
static Items next, swapped, shown;           /* fertig gezeichnet; umgeschaltet; gerade auf dem Bildschirm */

static int hexbytes(const char *s, u8 *out) {
    int n = 0;
    unsigned v;
    while (n < 32 && s[0] && s[1] && sscanf(s, "%2x", &v) == 1) out[n++] = v, s += 2;
    return n;
}
int rm_objects_profile(const char *line) {
    char old[80], neu[80];
    unsigned a, b, c, d;
    if (sscanf(line, "objects %x", &a) == 1) { o.list = a; return 1; }
    if (sscanf(line, "shots %x %x %x", &a, &b, &c) == 3) { o.shots = a; o.n_shots = b; o.shot_table = c; return 1; }
    if (sscanf(line, "fine %x %x", &a, &b) == 2) { o.fine_x = a; o.fine_y = b; return 1; }
    if (sscanf(line, "frame %x %x %x", &a, &b, &c) == 3) { o.ready = a; o.back = b; o.origin = c; return 1; }
    if (sscanf(line, "bullets %x %x %x", &a, &b, &c) == 3 && b <= 32) { o.bullets = a; o.n_bullets = b; o.bullet_gfx = c; return 1; }
    if (sscanf(line, "ring %x", &a) == 1) { o.ring = a; return 1; }
    if (sscanf(line, "shake %x %x %x %x", &a, &b, &c, &d) == 4) { o.jolt_x = a; o.jolt_y = b; o.jolt_xv = c; o.jolt_yv = d; return 1; }
    if (sscanf(line, "drawn %x %x", &a, &b) == 2 && a < RAM_SIZE) { o.drawn = a; o.left = (i16)b; return 1; }
    if (sscanf(line, "level %x %x", &a, &b) == 2 && a < b && b < RAM_SIZE) { find_lo = a; find_hi = b; return 1; }
    if (sscanf(line, "find %79s %79s", old, neu) == 2 && n_find < 24) {
        find[n_find].n = hexbytes(old, find[n_find].old);
        if (hexbytes(neu, find[n_find].neu) == find[n_find].n && find[n_find].n >= 6) n_find++;
        else fprintf(stderr, "Profil: find %s ist unbrauchbar\n", old);
        return 1;
    }
    int code = sscanf(line, "code %x %79s", &a, neu) == 2;
    if (!code && sscanf(line, "patch %x %79s %79s", &a, old, neu) != 3) return 0;
    if (n_patch >= 24 || a >= RAM_SIZE - 64) return 1;
    patch[n_patch].a = a; patch[n_patch].always = code;
    patch[n_patch].n = hexbytes(neu, patch[n_patch].neu);
    if (!code && hexbytes(old, patch[n_patch].old) != patch[n_patch].n) { fprintf(stderr, "Profil: patch %x hat ungleiche Laengen\n", a); return 1; }
    n_patch++;
    return 1;
}
static void put(u32 a, const u8 *b, int n) { for (int i = 0; i < n; i++) W8(a + i, b[i]); }
/* Eingriffe nur, wenn alle erwarteten Originalbytes da sind; beim Abschalten zurueck */
static void level_patches(int on) {
    if (!on) {
        for (int i = 0; i < n_hits; i++) if (!memcmp(ram + hits[i].a, find[hits[i].f].neu, find[hits[i].f].n)) put(hits[i].a, find[hits[i].f].old, find[hits[i].f].n);
        n_hits = 0;
        return;
    }
    for (int f = 0; f < n_find; f++)
        for (u32 a = find_lo; a < find_hi;) {
            const u8 *h = memmem(ram + a, find_hi - a, find[f].old, find[f].n);
            if (!h) break;
            a = h - ram;
            if (!(a & 1)) {
                int i = 0;
                while (i < n_hits && (hits[i].a != a || hits[i].f != f)) i++;
                if (i == n_hits) { if (n_hits == 256) return; hits[n_hits].a = a; hits[n_hits++].f = f; }
                if (verbose) fprintf(stderr, "[breitbild] Levelcode %x angepasst (Muster %d)\n", a, f + 1);
                put(a, find[f].neu, find[f].n);
            }
            a++;
        }
}
/* level: ein Level laeuft. Waehrend des Ladens liegt im Suchbereich noch Gepacktes, das unberuehrt bleiben muss */
void rm_patches(int on, int level) {
    if (!on || level) level_patches(on);
    if (!n_patch) return;
    int fresh = 1, done = 1;
    for (int i = 0; i < n_patch; i++) {
        if (patch[i].always) continue;
        fresh &= !memcmp(ram + patch[i].a, patch[i].old, patch[i].n);
        done &= !memcmp(ram + patch[i].a, patch[i].neu, patch[i].n);
    }
    if (on && fresh) {
        for (int i = 0; i < n_patch; i++) if (patch[i].always) put(patch[i].a, patch[i].neu, patch[i].n);
        for (int i = 0; i < n_patch; i++) if (!patch[i].always) put(patch[i].a, patch[i].neu, patch[i].n);
        if (verbose && !patched) fprintf(stderr, "[breitbild] Eingriffe aktiv (Bild %d)\n", frame_count);
        patched = 1;
    } else if (!on && done) {
        for (int i = 0; i < n_patch; i++) if (!patch[i].always) put(patch[i].a, patch[i].old, patch[i].n);
        patched = 0;
    }
}

/* Animierte Kacheln (Wasser, Lichter) kopiert das Spiel jedes Bild in den verdeckten Puffer; je Puffer mitlesen */
#define TILE_BYTES 512
static u8 tile_copy[3][256][TILE_BYTES], tile_known[3][256];      /* 0 und 1: Puffer, 2: gezeigter Stand */
static u32 first_buffer;
static int slot_of(u32 back) { if (!first_buffer) first_buffer = back; return back != first_buffer; }
static struct { u32 d, base; int lines, step, cx, cy; u8 px[TILE_BYTES]; } copied[512];
static int n_copied;
void rm_tile_blit(u32 a, u32 d, int w, int h, int stride) {
    int tw = rm_tile_size();
    if (!o.ring || !tw || w * 16 != tw || h * w * 2 > TILE_BYTES || tw * tw / 2 > TILE_BYTES || stride < 48 || stride % 48 || n_copied == 512) return;
    u32 back = R32(o.back), base = R32(back + 4);
    if (d - base >= 48 * 4 * 256 || a - d == R32(back + 12)) return;   /* fremder Puffer; Wiederherstellen hinter Figuren */
    copied[n_copied].d = d; copied[n_copied].base = base; copied[n_copied].lines = h; copied[n_copied].step = stride / 48;
    rm_camera(&copied[n_copied].cx, &copied[n_copied].cy);
    for (int r = 0; r < h; r++) memcpy(copied[n_copied].px + r * w * 2, ram + d + r * stride, w * 2);
    n_copied++;
}
/* erst zuordnen, wenn das Bild fertig ist: waehrend des Scrollens passen Kamera und Puffer noch nicht zusammen */
static void tiles_resolve(void) {
    int tw = rm_tile_size(), wide = tw / 8, s = slot_of(R32(o.back)), cx, cy;
    u32 base = R32(R32(o.back) + 4);
    rm_camera(&cx, &cy);
    for (int i = 0; i < n_copied; i++) {
        u32 off = copied[i].d - base;
        if (copied[i].base != base || copied[i].cx != cx || copied[i].cy != cy || off % 48 * 8 % tw) continue;
        if (copied[i].step == 1 && off / 48 % 4) continue;        /* Nachbarspalte neben dem Ring */
        for (int l = 0; l < copied[i].lines; l++) {               /* manche Level erneuern nur einzelne Bitebenen */
            int line = off / 48 + l * copied[i].step, y = (line / 4 + R16(o.ring)) & 255;
            int t = line >= 1024 || y >= 224 ? -1 : rm_tile_at(cx + off % 48 * 8, cy + y);
            if (t < 0) continue;
            if (!tile_known[s][t]) {
                u32 from = R32(R32(rm_tile_table()) + t * 4);
                if (from >= RAM_SIZE - TILE_BYTES) continue;
                memcpy(tile_copy[s][t], ram + from, TILE_BYTES);
                tile_known[s][t] = 1;
            }
            memcpy(tile_copy[s][t] + (y % tw * 4 + line % 4) * wide, copied[i].px + l * wide, wide);
        }
    }
    n_copied = 0;
}
const u8 *rm_tile_data(int t) { return tile_known[2][t] ? tile_copy[2][t] : 0; }
void rm_tiles_forget(void) { memset(tile_known, 0, sizeof tile_known); n_copied = 0; }

/* Kameralage, Figuren und Schuesse so festhalten, wie das Spiel sie gerade fertig gezeichnet hat */
static void snapshot(Items *s) {
    int cx, cy, n = 0;
    rm_camera(&cx, &cy);
    int dx = cx - (i16)R16(o.fine_x), dy = cy - (i16)R16(o.fine_y);
    s->x = dx + o.origin; s->y = dy + o.origin;
    u32 a = o.list ? R32(o.list) : 0;
    for (int k = 0; k < 64 && a && a < RAM_SIZE - 64; k++, a = R32(a)) {
        if (!R8(a + 0x1C)) continue;
        u32 t = R32(a + 0x12) + (i32)(i16)R16(a + 0xC) * 4;
        if (t >= RAM_SIZE - 4) continue;
        s->it[n++] = (Item){(i16)R16(a + 0x18) + dx, (i16)R16(a + 0x1A) + dy, R32(t), R8(a + 0x20) != 0, 0, o.drawn && (i16)R16(a + 0x18) < o.left};
    }
    if (o.shots) for (int k = 0, left = (i16)R16(o.n_shots); left > 0 && k < 60; k++) {
        u32 q = o.shots + k * 8;
        int type = (i16)R16(q);
        if (!type) continue;
        left--;
        s->it[n++] = (Item){(i16)R16(q + 2) + dx, (i16)R16(q + 4) + dy, o.shot_table + type * 4, 0, 1, 0};
    }
    for (u32 k = 0; k < o.n_bullets; k++) {
        u32 q = o.bullets + k * 8;
        if (R16(q)) s->it[n++] = (Item){(i16)R16(q) + dx, (i16)R16(q + 2) + dy, o.bullet_gfx, 0, 1, 0};
    }
    s->n = n; s->ok = 1; s->fine = (i16)R16(o.fine_x);
    s->slot = slot_of(R32(o.back));
    if (o.ring && rm_tile_size()) tiles_resolve();
    /* Bei Tod und Ueberblendung zeichnet das Spiel keine Figuren mehr, behaelt aber die Liste */
    s->drawn = !o.drawn || !patched || R8(o.drawn);
    if (o.drawn && patched) W8(o.drawn, 0);
    if (!s->drawn) s->n = 0;
}
static int swap_jx, swap_jy, was, jx, jy;
static u32 last;
/* patched steht am Ende des Zustands (rm_state_patched) */
void rm_objects_state(State *s) {
    ST(s, next); ST(s, swapped); ST(s, shown); ST(s, tile_copy); ST(s, tile_known); ST(s, first_buffer); ST(s, copied); ST(s, n_copied);
    ST(s, swap_jx); ST(s, swap_jy); ST(s, was); ST(s, jx); ST(s, jy); ST(s, last); ST(s, hits); ST(s, n_hits);
}
void rm_state_tail(State *s) { ST(s, patched); }
int rm_state_patched(const u8 *end) { int v; memcpy(&v, end - sizeof v, sizeof v); return v; }
u64 rm_patch_hash(void) { return fnv(find, sizeof find, fnv(patch, sizeof patch, FNV)); }
/* Jede Bildzeile: Das Spiel meldet ein fertiges Bild (ready) und tauscht dann im Bildwechsel die Puffer (back).
 * So gehoert der festgehaltene Stand immer genau zum gezeigten Bild, auch wenn das Spiel ruckelt oder pausiert. */
void rm_objects_poll(void) {
    if (!o.ready) return;
    int now = R8(o.ready) != 0;
    u32 back = R32(o.back);
    if (now && !was) snapshot(&next);
    if (back != last) {
        if (!next.ok) snapshot(&next);
        swapped = next; next.ok = 0; last = back; swap_jx = jx; swap_jy = jy;
    }
    was = now;
    jx = o.jolt_x && R8(o.jolt_x); jy = o.jolt_y && R8(o.jolt_y);
}
/* Bildanfang: Der Copper laedt die Bildadressen, bevor das Spiel umschaltet; ein Tausch wirkt also erst im naechsten Bild */
void rm_objects_frame(void) {
    /* Erschuetterung: Das Spiel wuerfelt beim Umschalten eine Verschiebung aus */
    if (swap_jx) swapped.x += (swapped.fine & 15) - (R16(o.jolt_xv) & 15);
    if (swap_jy) swapped.y += (i16)R16(o.jolt_yv);
    swap_jx = swap_jy = 0;
    shown = swapped;
    memcpy(tile_copy[2], tile_copy[shown.slot], sizeof tile_copy[2]);
    memcpy(tile_known[2], tile_known[shown.slot], sizeof tile_known[2]);
}
void rm_objects_forget(void) { shown.ok = swapped.ok = next.ok = 0; }
int rm_objects_camera(int *x, int *y) { *x = shown.x; *y = shown.y; return shown.ok; }
int rm_objects_drawn(void) { return !shown.ok || shown.drawn; }
static int bit(u32 a, int x) { a += x / 8; return a < RAM_SIZE ? ram[a] >> (7 - (x & 7)) & 1 : 0; }
/* ruft plot(Welt-x, Welt-y, Farbnummer) fuer jedes gesetzte Pixel im Bereich [x0, x1) */
void rm_objects_draw(int x0, int x1, void (*plot)(int x, int y, int v, int full)) {
    if (!shown.ok) return;
    for (int i = 0; i < shown.n; i++) {
        const Item *it = &shown.it[i];
        u32 d = it->desc;
        if (d >= RAM_SIZE - 32 || d & 1) continue;
        int flip = !it->shot && R8(d + 0xD), size = R16(d + (it->shot ? 8 : 10)), h = size >> 6, w = (size & 63) - 1;
        if (w < 1 || w > 12 || !h || h > 400 || it->x >= x1 || it->x + w * 16 <= x0) continue;
        u32 data = R32(flip ? d + 0x10 : d), mask = R32(flip ? d + 0x14 : d + 4);
        int step = flip ? (w + 1) * 2 + (i16)R16(d + 0xE) : w * 2;
        if (it->shot) h /= 4;
        for (int y = 0; y < h; y++) for (int x = 0; x < w * 16; x++) {
            if (it->x + x < x0 || it->x + x >= x1) continue;
            int v = 0, hit = 0;
            for (int p = 0; p < 4; p++) {
                int k = flip ? 3 - p : p;             /* der wievielte Blit diese Ebene zeichnet */
                u32 off = it->shot ? (u32)((y * 4 + p) * step) : (u32)(y * step);
                if (!bit(mask + off, x)) continue;
                hit = 1;
                int white = it->flash && (flip ? k > 0 : k > 1);
                v |= (white ? 1 : bit(it->shot ? data + off : data + (u32)((k * h + y) * step), x)) << p;
            }
            if (hit) plot(it->x + x, it->y + y, v, it->full);
        }
    }
}
