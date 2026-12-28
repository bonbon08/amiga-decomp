/* Breitbild: Figuren und Schuesse in den Seitenstreifen, dazu Eingriffe ins Spiel laut Profil.
 * Das Spiel schneidet beides am alten Bildrand ab. Die Objektliste wird deshalb beim Zeichnen mitgelesen
 * (je Bildpuffer, damit der Stand zum gezeigten Bild passt) und ausserhalb des alten Fensters nachgezeichnet.
 * Das Grafikformat ist das der Turrican-II-Routinen; alle Adressen kommen aus dem Profil. */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include "remaster.h"

static struct { u32 list, shots, n_shots, shot_table, fine_x, fine_y, buf, buf_size, n_buf; } o;
static struct { u32 a; int n, always; u8 old[32], neu[32]; } patch[24];
static int n_patch, patched;
/* Befehlsfolgen in nachgeladenem Levelcode: Adresse unbekannt, daher Suche im Bereich */
static struct { u8 old[32], neu[32]; int n; } find[24];
static struct { u32 a; int f; } hits[256];
static int n_find, n_hits;
static u32 find_lo, find_hi;

typedef struct { i32 x, y; u32 desc; u8 flash, shot; } Item;
typedef struct { Item it[128]; int n; } Items;
static Items seen[4], shown;                 /* je Puffer gezeichnet; gerade auf dem Bildschirm */
static int shown_frame = -1;

static int hexbytes(const char *s, u8 *out) {
    int n = 0;
    unsigned v;
    while (n < 32 && s[0] && s[1] && sscanf(s, "%2x", &v) == 1) out[n++] = v, s += 2;
    return n;
}
int rm_objects_profile(const char *line) {
    char old[80], neu[80];
    unsigned a, b, c;
    if (sscanf(line, "objects %x", &a) == 1) { o.list = a; return 1; }
    if (sscanf(line, "shots %x %x %x", &a, &b, &c) == 3) { o.shots = a; o.n_shots = b; o.shot_table = c; return 1; }
    if (sscanf(line, "fine %x %x", &a, &b) == 2) { o.fine_x = a; o.fine_y = b; return 1; }
    if (sscanf(line, "buffers %x %x %x", &a, &b, &c) == 3 && b && c <= 4) { o.buf = a; o.buf_size = b; o.n_buf = c; return 1; }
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

static int buffer_of(u32 a) {
    u32 i = a < o.buf || !o.buf_size ? 99 : (a - o.buf) / o.buf_size;
    return i < o.n_buf ? (int)i : -1;
}
/* bei jedem Maskenblit in einen Bildpuffer; der letzte Stand vor dem Anzeigen gilt */
void rm_objects_blit(u32 dst) {
    int b = buffer_of(dst);
    if (b < 0 || !o.list) return;
    int cx, cy;
    rm_camera(&cx, &cy);
    int dx = cx - (i16)R16(o.fine_x), dy = cy - (i16)R16(o.fine_y), n = 0;
    u32 a = R32(o.list);
    for (int k = 0; k < 64 && a && a < RAM_SIZE - 64; k++, a = R32(a)) {
        if (!R8(a + 0x1C)) continue;
        u32 t = R32(a + 0x12) + (i32)(i16)R16(a + 0xC) * 4;
        if (t >= RAM_SIZE - 4) continue;
        seen[b].it[n++] = (Item){(i16)R16(a + 0x18) + dx, (i16)R16(a + 0x1A) + dy, R32(t), R8(a + 0x20) != 0, 0};
    }
    if (o.shots) for (int k = 0, left = (i16)R16(o.n_shots); left > 0 && k < 60; k++) {
        u32 s = o.shots + k * 8;
        int type = (i16)R16(s);
        if (!type) continue;
        left--;
        seen[b].it[n++] = (Item){(i16)R16(s + 2) + dx, (i16)R16(s + 4) + dy, o.shot_table + type * 4, 0, 1};
    }
    seen[b].n = n;
}
/* Das Spiel malt oft schon in den Puffer weiter, waehrend das Bild noch laeuft: Stand bei der ersten Zeile festhalten */
void rm_objects_show(u32 plane0) {
    int b;
    if (shown_frame == frame_count || (b = buffer_of(plane0)) < 0) return;
    shown_frame = frame_count;
    shown.n = seen[b].n;
    memcpy(shown.it, seen[b].it, seen[b].n * sizeof *shown.it);
}
static int bit(u32 a, int x) { a += x / 8; return a < RAM_SIZE ? ram[a] >> (7 - (x & 7)) & 1 : 0; }
/* ruft plot(Welt-x, Welt-y, Farbnummer) fuer jedes gesetzte Pixel im Bereich [x0, x1) */
void rm_objects_draw(int x0, int x1, void (*plot)(int x, int y, int v)) {
    if (shown_frame != frame_count) return;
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
            if (hit) plot(it->x + x, it->y + y, v);
        }
    }
}
