#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "remaster.h"
#include "state.h"
#include "profile.h"
#include <unistd.h>

int rm_scale, rm_wide, rm_sky, rm_smooth, rm_blitting;
u32 *rm_shadow, *rm_out;
int rm_w, rm_h;

#define POS_BITS 19
#define MAX_ASSETS (1 << (32 - POS_BITS))
#define LW 512

/* -- Herkunft: welche Quellgrafik steckt hinter jedem Pixel? ---------- */
typedef struct { u64 hash; int w, h; i32 pack; u32 *seen; int lines; } Asset;
static Asset assets[MAX_ASSETS];
static int n_assets = 1, dumping;
static i32 table[1 << 15];

typedef struct { u64 hash; u32 w, h; const u8 *ref, *hd; } PackItem;
static PackItem *pack;
static int n_pack, pack_scale;

static int asset_id(u32 src, int w, int h, int mod) {
    if ((u64)w * 16 * h >= 1u << POS_BITS) return 0;
    u64 k = 1469598103934665603ull ^ (u64)w << 32 ^ h;
    int any = 0;
    for (int y = 0; y < h; y++, src += w * 2 + mod)
        for (int x = 0; x < w; x++) { u16 v = R16((src + x * 2) & (RAM_SIZE - 2)); any |= v; k = (k ^ v) * 1099511628211ull; }
    if (!any) return 0;
    for (u32 i = k >> 40 & 0x7FFF;; i = (i + 1) & 0x7FFF) {
        if (!table[i]) {
            if (n_assets >= MAX_ASSETS) return 0;
            Asset *a = &assets[n_assets];
            a->hash = k; a->w = w * 16; a->h = h; a->pack = -1;
            for (int p = 0; p < n_pack; p++) if (pack[p].hash == k) a->pack = p;
            return table[i] = n_assets++;
        }
        if (assets[table[i]].hash == k) return table[i];
    }
}
void rm_clear(u32 a, int size) {
    memset(rm_shadow + (size_t)a * 8, 0, (size_t)size * 32);
}

/* Aus den Minterms ablesen, welcher Kanal das Ausgabepixel liefert: route[a << 2 | b << 1 | c].
 * Ein Kanal dient als Maske und waehlt zwischen den beiden anderen, sich selbst (gesetzt) und nichts. */
static u8 route[8];
static struct { int desc, as, bs, w, h, ia, ib; } bl;
static void find_route(int lf) {
    static int last = -1;
    if (lf == last) return;
    last = lf;
    int copy = lf == 0xF0 ? 'A' : lf == 0xCC ? 'B' : lf == 0xAA ? 'C' : 0;
    memset(route, copy, 8);
    if (copy) return;
    for (int m = 2; m >= 0; m--) {          /* Maskenkanal: Bit 2 = A, 1 = B, 0 = C */
        int p = m == 2 ? 1 : 2, q = m == 0 ? 1 : 0, ok = 1;
        u8 src[2] = {0, 0};
        for (int v = 0; v < 2; v++) {
            int f = 0;
            for (int i = 0; i < 4; i++) f |= (lf >> (v << m | (i >> 1) << p | (i & 1) << q) & 1) << i;
            if (f == 12) src[v] = 'C' - p; else if (f == 10) src[v] = 'C' - q;
            else if (f == 15) src[v] = 'C' - m; else if (f) ok = 0;
        }
        if (!ok) continue;
        for (int i = 0; i < 8; i++) route[i] = src[i >> m & 1];
        return;
    }
}
static int graphic(u32 a, int w, int h, int mod) {   /* 0, wenn die Quelle selbst ein Bildpuffer ist */
    return codepage[(a & (RAM_SIZE - 1)) >> 8] & 2 ? 0 : asset_id(a, w, h, mod);
}
void rm_blit_begin(u16 c0, int desc, int as, int bs, int w, int h, u32 a, int am, u32 b, int bm) {
    int use = c0 >> 8 & 15;
    find_route(c0 & 255);
    bl.desc = desc; bl.as = as; bl.bs = bs; bl.w = w; bl.h = h; bl.ia = bl.ib = 0;
    int needs_a = 0, needs_b = 0;
    for (int i = 0; i < 8; i++) needs_a |= route[i] == 'A', needs_b |= route[i] == 'B';
    if (desc) { a -= (w * 2 + am) * (h - 1) + (w - 1) * 2; b -= (w * 2 + bm) * (h - 1) + (w - 1) * 2; }
    if (needs_a && use & 8) bl.ia = graphic(a, w, h, am);
    if (needs_b && use & 4) bl.ib = graphic(b, w, h, bm);
}
static u32 origin(u32 cur, u32 old, int sh, int p, int id, int x, int y) {
    int q = bl.desc ? p + sh : p - sh, px = (bl.desc ? bl.w - 1 - x : x) * 16 + q;
    u32 addr = q < 0 ? old + 0 : q > 15 ? old : cur;
    u32 have = rm_shadow[(size_t)(addr & (RAM_SIZE - 2)) * 8 + (q & 15)];
    if (have) return have;
    if (!id || px < 0 || px >= bl.w * 16) return 0;
    return (u32)id << POS_BITS | ((bl.desc ? bl.h - 1 - y : y) * bl.w * 16 + px);
}
void rm_blit_word(u32 d, int x, int y, u16 av, u16 bv, u16 cv, u32 a, u32 aold, u32 b, u32 bold, u32 c) {
    u32 res[16];
    d &= RAM_SIZE - 2;
    if (!av && !bv && route[0] == 'C' && route[1] == 'C') memcpy(res, rm_shadow + (size_t)(c & (RAM_SIZE - 2)) * 8, sizeof res);
    else if (!bl.as && !memcmp(route, "AAAAAAAA", 8)) {
        const u32 *from = rm_shadow + (size_t)(a & (RAM_SIZE - 2)) * 8;
        u32 pos = bl.ia ? (u32)bl.ia << POS_BITS | ((bl.desc ? bl.h - 1 - y : y) * bl.w + (bl.desc ? bl.w - 1 - x : x)) * 16 : 0;
        for (int p = 0; p < 16; p++) res[p] = from[p] ? from[p] : pos ? pos + p : 0;
    } else for (int p = 0; p < 16; p++) {
        int r = route[(av >> (15 - p) & 1) << 2 | (bv >> (15 - p) & 1) << 1 | (cv >> (15 - p) & 1)];
        res[p] = r == 'A' ? origin(a, aold, bl.as, p, bl.ia, x, y) : r == 'B' ? origin(b, bold, bl.bs, p, bl.ib, x, y)
               : r == 'C' ? rm_shadow[(size_t)(c & (RAM_SIZE - 2)) * 8 + p] : 0;
    }
    memcpy(rm_shadow + (size_t)d * 8, res, sizeof res);
    codepage[d >> 8] |= 2;                  /* CPU-Schreibzugriffe loeschen die Herkunft */
}

/* -- Zeilen einsammeln ------------------------------------------------ */
typedef struct { u8 idx[LW], spr[LW]; u32 src[LW], pal[64], plane0; int open, hs, he, inter, planes, hires; } Line;
static Line lines[LINES];
void rm_fetch(int n, u32 p0, int x0, int words, int hires, int planes, int inter) {
    Line *l = &lines[n];
    l->plane0 = p0; l->inter = inter; l->planes = planes; l->hires = hires;
    if (hires || !rm_shadow) return;
    for (int i = 0; i < words * 16; i++) {
        int x = x0 / 2 + i;
        if (x < LW) l->src[x] = rm_shadow[(size_t)((p0 + i / 16 * 2) & (RAM_SIZE - 2)) * 8 + (i & 15)];
    }
}
void rm_line(int n, const u8 *pix, const u16 *spr, const u32 *palette, int open, int hs, int he) {
    Line *l = &lines[n];
    for (int x = 0; x < LW; x++) { l->idx[x] = pix[x * 2]; l->spr[x] = spr[x] != 0; }
    memcpy(l->pal, palette, sizeof l->pal);
    l->open = open; l->hs = hs; l->he = he;
}

/* -- Paketdatei: "AMPK", Massstab, Anzahl; je Eintrag Hash, b, h, Original-RGB, HD-RGBA ----- */
int rm_pack(const char *path) {
    FILE *f = res_open(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    u8 *d = malloc(size + 1);
    rewind(f);
    u32 head[3];
    if (size < 12 || fread(d, 1, size, f) != (size_t)size || memcmp(d, "AMPK", 4)) { fclose(f); return 0; }
    fclose(f);
    memcpy(head, d, 12);
    pack_scale = head[1];
    if (pack_scale < 1 || pack_scale > 8 || head[2] > MAX_ASSETS) return 0;
    n_pack = 0;                              /* ein Mod ersetzt das eingebaute Paket */
    pack = calloc(head[2] + 1, sizeof *pack);
    size_t pos = 12;
    for (u32 i = 0; i < head[2]; i++) {
        if (pos + 16 > (size_t)size) return 0;
        PackItem *p = &pack[i];
        memcpy(&p->hash, d + pos, 8); memcpy(&p->w, d + pos + 8, 4); memcpy(&p->h, d + pos + 12, 4);
        if (p->w > 4096 || p->h > 4096) return 0;
        size_t n = (size_t)p->w * p->h;
        p->ref = d + pos + 16; p->hd = p->ref + n * 3;
        pos += 16 + n * 3 + n * 4 * pack_scale * pack_scale;
        if (pos > (size_t)size) return 0;
        n_pack++;
    }
    return n_pack;
}
void rm_dump_start(void) { dumping = 1; }
int rm_dump_save(const char *path) {        /* "AMDP", Anzahl; Hash, b, h, RGBA wie auf dem Bildschirm gesehen */
    FILE *f = fopen(path, "wb");
    u32 n = 0;
    if (!f) return 0;
    fwrite("AMDP", 1, 4, f); fwrite(&n, 4, 1, f);
    for (int i = 1; i < n_assets; i++) {
        Asset *a = &assets[i];
        if (!a->seen) continue;
        u32 dim[2] = {a->w, a->lines};
        fwrite(&a->hash, 8, 1, f); fwrite(dim, 4, 2, f);
        fwrite(a->seen, 4, (size_t)a->w * a->lines, f);
        n++;
    }
    fseek(f, 4, SEEK_SET); fwrite(&n, 4, 1, f);
    return !fclose(f);
}

/* -- Breitbild: Kachelkarte laut Profil -------------------------------- */
static struct { u32 match, map_ptr, tiles_ptr, map_w, map_h, cam_col, cam_row, tile_w, tile_h, planes, lo, hi; u8 bytes[32]; int n, ok; } prof;
int rm_has_profile(void) { return prof.ok; }
int rm_profile(const char *path) {
    FILE *f = res_open(path, "r");
    char line[400], key[32], hex[96];
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) {
        u32 a = 0, b = 0;
        profile_hash = fnv(line, strlen(line), profile_hash);
        if (profile_line(line)) {
        } else if (sscanf(line, "match %x %95s", &a, hex) == 2) {
            prof.match = a;
            for (prof.n = 0; prof.n < 32 && sscanf(hex + prof.n * 2, "%2x", &b) == 1; prof.n++) { prof.bytes[prof.n] = b; if (!hex[prof.n * 2 + 2]) { prof.n++; break; } }
        } else if (rm_objects_profile(line)) {
        } else if (sscanf(line, "%31s %x %x", key, &a, &b) >= 2 && key[0] != '#') {
#define K(name) if (!strcmp(key, #name)) prof.name = a
            K(map_ptr); K(tiles_ptr); K(map_w); K(map_h); K(cam_col); K(cam_row); K(tile_w); K(tile_h); K(planes);
            if (!strcmp(key, "screens")) prof.lo = a, prof.hi = b;
        }
    }
    fclose(f);
    prof.ok = prof.n && prof.map_ptr && prof.tiles_ptr && prof.tile_w && prof.tile_h && prof.planes;
    return 1;
}
static struct { u32 map, tiles; int w, h, x, y, valid, score; } world;
int rm_tile_size(void) { return prof.ok && prof.planes == 4 && prof.tile_w == prof.tile_h ? prof.tile_w : 0; }
u32 rm_tile_table(void) { return prof.tiles_ptr; }
int rm_tile_at(int x, int y) {
    u32 map = R32(prof.map_ptr);
    int w = R16(prof.map_w), h = R16(prof.map_h);
    x /= (int)prof.tile_w; y /= (int)prof.tile_h;
    return x < 0 || y < 0 || x >= w || y >= h || map >= RAM_SIZE - 0x10000 ? -1 : R8(map + x * h + y);
}
static int world_pixel(int x, int y) {
    int tw = prof.tile_w, th = prof.tile_h;
    if (x < 0 || y < 0 || x >= world.w * tw || y >= world.h * th) return -1;
    int t = R8(world.map + x / tw * world.h + y / th);
    u32 p = R32(world.tiles + t * 4) + (y % th) * prof.planes * (tw / 8) + x % tw / 8;
    if (p >= RAM_SIZE - 64) return -1;
    const u8 *live = rm_tile_data(t), *q = live ? live + (y % th) * prof.planes * (tw / 8) + x % tw / 8 : ram + p;
    int v = 0, bit = 7 - (x & 7);
    for (u32 i = 0; i < prof.planes; i++) v |= (q[i * (tw / 8)] >> bit & 1) << i;
    return v;
}
/* Jenseits des Levelrands gespiegelt weiter, statt schwarz */
static int beyond(int x) {
    int w = world.w * (int)prof.tile_w;
    return x < 0 ? -1 - x : x >= w ? 2 * w - 1 - x : x;
}
static int playfield(const Line *l) { return l->open && l->plane0 >= prof.lo && l->plane0 < prof.hi; }

/* Herkunft eines Kartenpixels, damit Paketgrafiken auch in den Raendern erscheinen */
static u32 world_source(int x, int y) {
    static int cached[256], stamp[256];
    int tw = prof.tile_w, th = prof.tile_h, t = R8(world.map + x / tw * world.h + y / th);
    if (stamp[t] != frame_count + 1) { stamp[t] = frame_count + 1; cached[t] = asset_id(R32(world.tiles + t * 4), tw / 16, th * prof.planes, 0); }
    return cached[t] && !rm_tile_data(t) ? (u32)cached[t] << POS_BITS | ((y % th) * prof.planes * tw + x % tw) : 0;
}

/* Lage der Kamera durch Vergleich des Bildes mit der Karte finden */
static int match_score(int wx, int wy, int top, int bottom, int hs, int he) {
    int hit = 0, all = 0;
    for (int y = top + 3; y < bottom; y += 13)
        for (int x = hs + 5 + y % 7; x < he - 4; x += 17) {
            if (lines[y].spr[x]) continue;
            int want = world_pixel(wx + x - hs, wy + y - top), is = lines[y].idx[x];
            if (want <= 0 && !is) continue;
            all++; hit += want == is;
        }
    return all < 20 ? -1 : hit * 1000 / all;
}
void rm_camera(int *x, int *y) { *x = (i16)R16(prof.cam_col) * (int)prof.tile_w; *y = (i16)R16(prof.cam_row) * (int)prof.tile_h; }
static int px, py, rest;                     /* letzte sichere Lage */
static void track(int top, int bottom, int hs, int he) {
    world.valid = 0;
    if (!prof.ok || top < 0 || memcmp(ram + prof.match, prof.bytes, prof.n)) return;
    if (world.map != R32(prof.map_ptr) || world.tiles != R32(prof.tiles_ptr)) rm_tiles_forget();
    world.map = R32(prof.map_ptr); world.tiles = R32(prof.tiles_ptr);
    world.w = R16(prof.map_w); world.h = R16(prof.map_h);
    if (world.map >= RAM_SIZE || world.tiles >= RAM_SIZE || !world.w || !world.h || world.w * world.h > 0x10000) return;
    int best = 0, bx = 0, by = 0, cx, cy;
    if (rm_objects_camera(&cx, &cy)) {             /* Lage ist bekannt; der Vergleich klaert nur, ob der Level zu sehen ist */
        best = match_score(cx, cy, top, bottom, hs, he);
        world.x = px = cx; world.y = py = cy; world.score = best;
        world.valid = best < 0 || best >= 200 || !rm_objects_drawn();
        return;
    }
    for (int r = 0; r <= 8 && best < 1000; r++)     /* zuerst nah an der letzten Lage */
        for (int dy = -r; dy <= r; dy++)
            for (int dx = -r; dx <= r; dx++) {
                if (abs(dx) != r && abs(dy) != r) continue;
                int s = match_score(px + dx, py + dy, top, bottom, hs, he);
                if (s > best) best = s, bx = px + dx, by = py + dy;
            }
    if (best < 600 && ++rest % 5 == 1) {           /* sonst weitraeumig um die Spielkamera */
        int cx = (i16)R16(prof.cam_col) * (int)prof.tile_w, cy = (i16)R16(prof.cam_row) * (int)prof.tile_h;
        for (int dy = -48; dy <= 48; dy++) for (int dx = -48; dx <= 48; dx++) {
            int s = match_score(cx + dx, cy + dy, top, bottom, hs, he);
            if (s > best) best = s, bx = cx + dx, by = cy + dy;
        }
    }
    if (best >= 550) { px = bx; py = by; world.x = bx; world.y = by; world.valid = 1; rest = 0; }
    if (verbose && frame_count % 50 == 0) fprintf(stderr, "[breitbild] Bild %d Lage %d,%d Treffer %d\n", frame_count, bx, by, best);
}

/* -- Ausgabe ---------------------------------------------------------- */
void rm_init(void) {
    if (AGA) { rm_scale = rm_wide = rm_sky = rm_smooth = 0; return; }      /* kennt nur OCS-Bilder */
    if (pack && !rm_scale) rm_scale = pack_scale;
    if (pack && rm_scale != pack_scale) { fprintf(stderr, "Paket hat Massstab %d, nutze diesen\n", pack_scale); rm_scale = pack_scale; }
    if (!rm_scale && (rm_wide || rm_sky || rm_smooth || dumping)) rm_scale = rm_smooth ? 4 : 1;
    if (pack || dumping) rm_shadow = calloc((size_t)RAM_SIZE * 8, sizeof *rm_shadow);
    if (rm_scale) rm_out = calloc((size_t)456 * 286 * rm_scale * rm_scale, sizeof *rm_out);
}
void rm_state(State *s) {
    int wide = rm_wide;
    ST(s, world); ST(s, px); ST(s, py); ST(s, rest); ST(s, wide);
    if (s->mode == ST_LOAD && !wide) { rm_objects_forget(); rm_tiles_forget(); world.valid = 0; }
    rm_state_tail(s);
}
void rm_state_loaded(void) {
    if (rm_shadow) memset(rm_shadow, 0, (size_t)RAM_SIZE * 32);
    if (!rm_wide && prof.ok && !memcmp(ram + prof.match, prof.bytes, prof.n)) rm_patches(0, 0);
}
int rm_has_pack(void) { return pack != 0; }
/* Umschalten im laufenden Spiel; wirkt ab dem naechsten Bild */
void rm_set(int scale, int wide, int sky, int smooth) {
    if (AGA) return;
    if (pack) scale = pack_scale;
    if (!scale && (wide || sky || smooth || dumping)) scale = smooth ? 4 : 1;
    if (scale > 6) scale = 6;
    if (!wide && prof.ok && !memcmp(ram + prof.match, prof.bytes, prof.n)) rm_patches(0, 0);
    if (scale > rm_scale || !rm_out) {
        u32 *o = calloc((size_t)456 * 286 * (scale ? scale * scale : 1), sizeof *o);
        if (!o) return;
        free(rm_out);
        rm_out = o;
    }
    if (wide && !rm_wide) rm_objects_forget();
    rm_scale = scale; rm_wide = wide; rm_sky = sky; rm_smooth = smooth;
}
static u32 src_px[290][460], base[290][460];
static u8 is_bg[290][460];
static struct { int x, y, cw, ch, y0, ptop, pbottom, x0; } at;
static void plot_object(int wx, int wy, int v, int full) {      /* Weltlage nach Bildlage; im alten Fenster nur, was das Spiel nicht zeichnet */
    int x = wx + at.x, y = wy + at.y;
    if (x < 0 || x >= at.cw || y < 0 || y >= at.ch) return;
    const Line *l = &lines[at.y0 + y];
    int px = x + at.x0;
    if (at.y0 + y < at.ptop || at.y0 + y >= at.pbottom || !playfield(l)) return;
    if (px >= l->hs && px < l->he && (!full || l->spr[px])) return;
    base[y][x] = l->pal[v]; is_bg[y][x] = 0; src_px[y][x] = 0;
}
/* Ueberblendung am Fensterrand: 0 Level sichtbar, 1 gemustert (Kachel wiederholen), 2 etwas anderes (schwarz) */
static int edge_state(const Line *l, int x0, int inward, int wx, int wy) {
    int same = 0, rep = 0;
    for (int x = x0; x < x0 + 16; x++) {
        int v = world_pixel(wx + x, wy);
        same += l->spr[x] || (v < 0 ? 0 : v) == l->idx[x];
        rep += l->idx[x] == l->idx[x + inward];
    }
    return same >= 12 ? 0 : rep >= 14 ? 1 : world.score < 0 || world.score >= 300 ? 0 : 2;
}
static int mod(int hd, int cur, int ref) {   /* Blenden und Blitze des Spiels auf die HD-Farbe uebertragen */
    if (cur == ref) return hd;
    int v = cur < ref ? hd * cur / ref : 255 - (255 - hd) * (255 - cur) / (256 - ref);
    return v < 0 ? 0 : v > 255 ? 255 : v;
}
/* Kantenglaettung: rm_smooth (2 bis 16) ist das Raster, auf dem Schraegen nachgezogen werden (Scale2x, mehrfach).
 * Ist es feiner als die Ausgabe, wird gemittelt. Himmel laeuft als eigene Farbe mit, damit auch Kanten davor weich werden. */
#define SKY 0x01000000u
#define FW 456
#if defined(__x86_64__) && defined(__GNUC__) && !defined(__clang__)
#define FAST __attribute__((target_clones("avx2", "default"), optimize("O3")))
#else
#define FAST
#endif
static u32 flat[290][FW + 2], shade[290 * 6];
/* Gerechnet wird in Kacheln. Eine Ausgabekachel haengt nur von ihren Pixeln und zwei Nachbarn je Seite ab:
 * Unveraenderte Kacheln bleiben stehen, einfarbige werden gefuellt, nur der Rest laeuft durch die Glaettung. */
#define TW 24
#define TH 13
#define MARGIN 2
#define PW (TW + 2 * MARGIN)
#define PH (TH + 2 * MARGIN)
typedef struct { u32 row[4][4][PW * 8 + 2], src[PH][PW + 2]; int tag[4][4], h; } Fine;
static struct { int w, h, S, aa, level, keep; } job;
FAST static void expand(const u32 *restrict b, const u32 *restrict e, const u32 *restrict g, int w, u32 *restrict o, u32 *restrict q) {
    for (int x = 0; x < w; x++) {
        u32 m = e[x], d = e[x - 1], f = e[x + 1], up = b[x], dn = g[x];
        u32 k = -(u32)((up != dn) & (d != f)), l0 = k & -(u32)(d == up), r0 = k & -(u32)(up == f), l1 = k & -(u32)(d == dn), r1 = k & -(u32)(dn == f);
        o[2 * x] = (d & l0) | (m & ~l0); o[2 * x + 1] = (f & r0) | (m & ~r0);
        q[2 * x] = (d & l1) | (m & ~l1); q[2 * x + 1] = (f & r1) | (m & ~r1);
    }
}
/* Zeile y der Stufe lev (0 = Original) eines Ausschnitts; nur die letzten vier Zeilen je Stufe liegen bereit */
static const u32 *fine(Fine *f, int lev, int y) {
    if (!lev) return f->src[y] + 1;
    int s = y & 3, src = y >> 1, w = PW << (lev - 1), h = f->h << (lev - 1);
    if (f->tag[lev][s] != y) {
        const u32 *e = fine(f, lev - 1, src), *b = src ? fine(f, lev - 1, src - 1) : e, *g = src < h - 1 ? fine(f, lev - 1, src + 1) : e;
        u32 *o = f->row[lev][s & 2] + 1, *q = f->row[lev][s | 1] + 1;
        expand(b, e, g, w, o, q);
        o[-1] = o[0]; q[-1] = q[0]; o[w * 2] = o[w * 2 - 1]; q[w * 2] = q[w * 2 - 1];
        f->tag[lev][s & 2] = y & ~1; f->tag[lev][s | 1] = y | 1;
    }
    return f->row[lev][s] + 1;
}
/* letzte Verdopplung und Mittelung ueber 2x2 in einem Schritt, ohne die feinste Stufe je abzulegen */
FAST static void gather(const u32 *restrict b, const u32 *restrict e, const u32 *restrict g, int w, u32 *restrict rb, u32 *restrict gk) {
    for (int x = 0; x < w; x++) {
        u32 m = e[x], d = e[x - 1], f = e[x + 1], up = b[x], dn = g[x], k = -(u32)((up != dn) & (d != f));
        u32 dm = d ^ m, fm = f ^ m;
        u32 p0 = m ^ (dm & k & -(u32)(d == up)), p1 = m ^ (fm & k & -(u32)(up == f)), p2 = m ^ (dm & k & -(u32)(d == dn)), p3 = m ^ (fm & k & -(u32)(dn == f));
        rb[x] += (p0 & 0xFF00FF) + (p1 & 0xFF00FF) + (p2 & 0xFF00FF) + (p3 & 0xFF00FF);
        gk[x] += (p0 >> 8 & 0xFF00FF) + (p1 >> 8 & 0xFF00FF) + (p2 >> 8 & 0xFF00FF) + (p3 >> 8 & 0xFF00FF);
    }
}
FAST static void halve(const u32 *restrict in, int n, u32 *restrict out) { for (int x = 0; x < n; x++) out[x] = in[2 * x] + in[2 * x + 1]; }
FAST static void settle(const u32 *restrict rb, const u32 *restrict gk, int n, int sh, u32 c, u32 *restrict o) {
    u32 half = 1u << sh >> 1, R = c >> 16 & 255, G = c >> 8 & 255, B = c & 255;
    for (int x = 0; x < n; x++) {
        u32 k = gk[x] >> 16;
        o[x] = ((rb[x] >> 16) + k * R + half) >> sh << 16 | ((gk[x] & 0xFFFF) + k * G + half) >> sh << 8 | ((rb[x] & 0xFFFF) + k * B + half) >> sh;
    }
}
static u32 was_flat[290][FW + 2], was_shade[290 * 6];
static int tile_y0, tile_y1;                 /* geaenderte Quellzeilen */
/* Kachel ab Pixel tx, ty mit tw x th Pixeln; liefert 0, wenn sie schon richtig dasteht */
static int smooth_tile(Fine *f, int tx, int ty, int tw, int th) {
    static __thread u32 rb[2][PW * 8], gk[2][PW * 8];
    int S = job.S, aa = job.aa, W = job.w * S;
    int xa = tx < MARGIN ? 0 : tx - MARGIN, xb = tx + tw + MARGIN > job.w ? job.w : tx + tw + MARGIN;
    int ya = ty < MARGIN ? 0 : ty - MARGIN, yb = ty + th + MARGIN > job.h ? job.h : ty + th + MARGIN;
    int same = job.keep, plain = 1;
    u32 c = flat[ty][tx + 1];
    for (int y = ya; y < yb && (same || plain); y++) {
        const u32 *r = flat[y] + 1;
        if (same) same = !memcmp(r + xa, was_flat[y] + 1 + xa, (xb - xa) * 4);
        if (plain) { u32 d = 0; for (int x = xa; x < xb; x++) d |= r[x] ^ c; plain = !d; }
    }
    if (same && rm_sky) same = !memcmp(shade + ty * S, was_shade + ty * S, th * S * 4);
    if (same) return 0;
    u32 *out = rm_out + (size_t)ty * S * W + tx * S;
    int n = tw * S;
    if (plain) {
        for (int y = 0; y < th * S; y++, out += W) { u32 v = c == SKY ? shade[ty * S + y] : c; for (int x = 0; x < n; x++) out[x] = v; }
        return 1;
    }
    /* Ausschnitt mit Rand; jenseits des Bildes wiederholt sich der aeusserste Pixel */
    int left = tx - MARGIN, top = ty - MARGIN;
    f->h = th + 2 * MARGIN;
    for (int y = 0; y < f->h; y++) {
        int sy = top + y < 0 ? 0 : top + y >= job.h ? job.h - 1 : top + y;
        u32 *r = f->src[y] + 1;
        if (left >= 0 && left + PW <= job.w) memcpy(r, flat[sy] + 1 + left, PW * 4);
        else for (int x = 0; x < PW; x++) { int sx = left + x; r[x] = flat[sy][1 + (sx < 0 ? 0 : sx >= job.w ? job.w - 1 : sx)]; }
        r[-1] = r[0]; r[PW] = r[PW - 1];
    }
    memset(f->tag, 0xFF, sizeof f->tag);
    if (aa <= S) {
        int rep = S / aa;
        for (int y = 0; y < th * aa; y++) {
            const u32 *p = fine(f, job.level, y + MARGIN * aa) + MARGIN * aa;
            for (int k = 0; k < rep; k++, out += W) {
                u32 *o = out, sk = shade[ty * S + y * rep + k];
                for (int x = 0; x < tw * aa; x++) { u32 v = p[x] == SKY ? sk : p[x]; for (int i = 0; i < rep; i++) *o++ = v; }
            }
        }
        return 1;
    }
    int k = aa / S / 2, lev = job.level - 1, skip = MARGIN << lev, m0 = tw << lev;
    for (int y = 0; y < th * S; y++, out += W) {
        int cur = 0, sh = 2;
        memset(rb[0], 0, m0 * 4); memset(gk[0], 0, m0 * 4);
        for (int r = y * k + skip; r < y * k + k + skip; r++) gather(fine(f, lev, r - 1) + skip, fine(f, lev, r) + skip, fine(f, lev, r + 1) + skip, m0, rb[0], gk[0]);
        for (int m = m0, c = k; c > 1; c /= 2, m /= 2, cur ^= 1, sh += 2) { halve(rb[cur], m / 2, rb[!cur]); halve(gk[cur], m / 2, gk[!cur]); }
        settle(rb[cur], gk[cur], n, sh, shade[ty * S + y], out);
    }
    return 1;
}
/* Helfer bleiben am Leben und holen sich Kachelreihen, bis keine mehr da ist */
static Fine *fines[4];
static int n_helpers, next_row, busy, round_no;
static pthread_mutex_t pool = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER, ready = PTHREAD_COND_INITIALIZER;
static void smooth_work(Fine *f) {
    for (int row; (row = __atomic_fetch_add(&next_row, 1, __ATOMIC_RELAXED)) * TH < job.h;) {
        int ty = row * TH, th = ty + TH > job.h ? job.h - ty : TH, any = 0;
        for (int tx = 0; tx < job.w; tx += TW) any |= smooth_tile(f, tx, ty, tx + TW > job.w ? job.w - tx : TW, th);
        if (!any) continue;
        pthread_mutex_lock(&pool);
        if (ty < tile_y0) tile_y0 = ty;
        if (ty + th > tile_y1) tile_y1 = ty + th;
        pthread_mutex_unlock(&pool);
    }
}
static void *smooth_helper(void *a) {
    int seen = 0;
    pthread_mutex_lock(&pool);
    for (;;) {
        while (round_no == seen) pthread_cond_wait(&wake, &pool);
        seen = round_no;
        pthread_mutex_unlock(&pool);
        smooth_work(a);
        pthread_mutex_lock(&pool);
        if (!--busy) pthread_cond_signal(&ready);
    }
    return 0;
}
static int rows_from, rows_to;               /* seit rm_changed() geaenderte Ausgabezeilen */
int rm_changed(int *from, int *to) { *from = rows_from; *to = rows_to; rows_from = 1 << 30; rows_to = 0; return *to > *from; }
static void smooth(int w, int h) {
    static int kw, kh, kS, kaa;
    static const u32 *kout;
    job.w = w; job.h = h; job.S = rm_scale; job.aa = 1; job.level = 0;
    if (rm_smooth && (rm_smooth % rm_scale == 0 || rm_scale % rm_smooth == 0)) while (job.aa < rm_smooth) job.aa *= 2, job.level++;
    job.keep = kw == w && kh == h && kS == job.S && kaa == job.aa && kout == rm_out && !pack;      /* Pakete malen in die Ausgabe */
    kw = w; kh = h; kS = job.S; kaa = job.aa; kout = rm_out;
    if (!fines[0]) {
        long cores = sysconf(_SC_NPROCESSORS_ONLN);
        int most = cores > 4 ? 4 : cores < 1 ? 1 : cores;
        for (int i = 0; i < most; i++) {
            if (posix_memalign((void **)&fines[i], 64, sizeof(Fine))) { fines[i] = 0; break; }
            pthread_t t;
            if (i && !pthread_create(&t, 0, smooth_helper, fines[i])) pthread_detach(t), n_helpers++;
        }
        if (!fines[0]) return;
    }
    tile_y0 = h; tile_y1 = 0;
    __atomic_store_n(&next_row, 0, __ATOMIC_RELAXED);
    int help = job.aa >= 4 ? n_helpers : 0;
    if (help) { pthread_mutex_lock(&pool); busy = help; round_no++; pthread_cond_broadcast(&wake); pthread_mutex_unlock(&pool); }
    smooth_work(fines[0]);
    if (help) { pthread_mutex_lock(&pool); while (busy) pthread_cond_wait(&ready, &pool); pthread_mutex_unlock(&pool); }
    if (pack) tile_y0 = 0, tile_y1 = h;
    if (tile_y1 > tile_y0) {
        if (tile_y0 * job.S < rows_from) rows_from = tile_y0 * job.S;
        if (tile_y1 * job.S > rows_to) rows_to = tile_y1 * job.S;
    }
    memcpy(was_flat, flat, sizeof flat); memcpy(was_shade, shade, sizeof shade);
}
static void sky(int h) {                     /* Farbstufen des Coppers zu einem Verlauf glaetten: Farbe je Ausgabezeile */
    static u32 col[290]; static int has[290];
    for (int y = 0; y < h; y++) { has[y] = 0; for (int x = 0; x < rm_w / rm_scale && !has[y]; x++) if (is_bg[y][x]) col[y] = base[y][x], has[y] = 1; }
    int S = rm_scale;
    for (int y = 0; y < h; y++) if (has[y]) for (int s = 0; s < S; s++) {
        double sum[3] = {0, 0, 0}, wsum = 0, pos = y + (s + 0.5) / S - 0.5;
        for (int k = y - 9; k <= y + 9; k++) {
            if (k < 0 || k >= h || !has[k]) continue;
            int far = 0;
            for (int j = k < y ? k : y; j < (k < y ? y : k); j++) {
                if (!has[j] || !has[j + 1]) { far = 1; break; }
                for (int c = 0; c < 24; c += 8) if (abs((int)(col[j] >> c & 255) - (int)(col[j + 1] >> c & 255)) > 0x22) far = 1;
            }
            double w = 9.5 - (pos > k ? pos - k : k - pos);
            if (far || w <= 0) continue;
            for (int c = 0; c < 3; c++) sum[c] += w * (col[k] >> c * 8 & 255);
            wsum += w;
        }
        u32 v = 0;
        for (int c = 0; c < 3; c++) v |= (u32)(sum[c] / wsum + 0.5) << c * 8;
        shade[y * S + s] = v;
    }
    /* Zeilen ohne eigenen Himmel: naechste Farbe, sie faerbt dort nur Kantenanteile */
    int seen = -1;
    for (int y = 0; y < h; y++) {
        if (has[y]) { if (seen < 0) for (int i = 0; i < y * S; i++) shade[i] = shade[y * S]; seen = y; }
        else if (seen >= 0) for (int s = 0; s < S; s++) shade[y * S + s] = shade[seen * S + S - 1];
    }
}
static int due, due_w, due_h;
void rm_frame(void) {
    int top = -1, bottom = 0, hs = 0x81, he = 0x1C1, ptop = -1, pbottom = 0, widest = 0;
    for (int y = FB_Y0; y < LINES - 1; y++) {
        const Line *l = &lines[y];
        if (!l->open || !l->planes) continue;
        if (top < 0) top = y;
        bottom = y + 1;
        if (l->he - l->hs > widest) widest = l->he - l->hs, hs = l->hs, he = l->he;
        if (playfield(l)) { if (ptop < 0) ptop = y; pbottom = y + 1; }
    }
    if (top < 0) top = 44, bottom = 256;
    static int ch = 216;
    if (rm_wide) ch = bottom - top > 216 ? 256 : 216; else ch = 286;
    int cw = rm_wide ? (ch == 216 ? 384 : 456) : 376, S = rm_scale;
    rm_w = cw * S; rm_h = ch * S;
    int y0 = rm_wide ? (top + bottom - ch) / 2 : FB_Y0, x0 = rm_wide ? (hs + he - cw) / 2 : FB_X0;
    if (y0 < FB_Y0) y0 = FB_Y0;
    if (y0 + ch > FB_Y0 + FB_H) y0 = FB_Y0 + FB_H - ch;
    /* Verlaufsfarbe: das Register, das der Copper am haeufigsten von Zeile zu Zeile aendert */
    int grad = 0, most = 7;
    for (int i = 0; i < 32; i++) {
        int n = 0;
        for (int y = top + 1; y < bottom; y++) n += lines[y].pal[i] != lines[y - 1].pal[i];
        if (n > most) most = n, grad = i;
    }
    if (rm_wide) track(ptop, pbottom, hs, he);
    if (prof.ok && !memcmp(ram + prof.match, prof.bytes, prof.n)) rm_patches(rm_wide, world.valid);

    for (int y = 0; y < ch; y++) {
        const Line *l = &lines[y0 + y];
        int pf = playfield(l) && world.valid, fade = pf && !rm_objects_drawn(), side[2] = {0, 0};
        if (fade) for (int k = 0; k < 2; k++) side[k] = edge_state(l, k ? l->he - 16 : l->hs, k ? -16 : 16, world.x - hs, world.y + y0 + y - ptop);
        for (int x = 0; x < cw; x++) {
            int px = x0 + x, fx = (px - FB_X0) * 2;
            u32 c = fx >= 0 && fx < FB_W ? framebuffer[y0 + y - FB_Y0][fx] : 0;
            int inside = l->open && px >= l->hs && px < l->he;
            is_bg[y][x] = inside && l->idx[px] == grad && !l->spr[px];
            src_px[y][x] = 0;
            if (inside) src_px[y][x] = l->spr[px] || l->idx[px] == grad ? 0 : l->src[px];
            else if (pf && (px < l->hs || px >= l->he)) {
                int v = world_pixel(beyond(world.x + px - hs), world.y + y0 + y - ptop);
                int s = side[px >= l->he];
                if (s == 1) v = l->idx[(px < l->hs ? l->hs : l->he - 16) + ((px - l->hs) % 16 + 16) % 16];
                if (s == 2) v = -1;
                c = v < 0 ? 0 : l->pal[v];
                is_bg[y][x] = v == grad;
                if (pack && !s && v >= 0 && v != grad) src_px[y][x] = world_source(beyond(world.x + px - hs), world.y + y0 + y - ptop);
            }
            base[y][x] = c;
        }
    }
    if (rm_wide && world.valid) {
        at.x = hs - x0 - world.x; at.y = ptop - y0 - world.y; at.cw = cw; at.ch = ch; at.y0 = y0; at.x0 = x0; at.ptop = ptop; at.pbottom = pbottom;
        rm_objects_draw(world.x + x0 - hs, world.x + x0 - hs + cw, plot_object);
    }
    /* beobachtete Grafiken fuer Pakete sammeln */
    for (int y = 0; y < ch; y++) for (int x = 0; x < cw; x++) {
        u32 s = src_px[y][x];
        if (!s) continue;
        Asset *a = &assets[s >> POS_BITS];
        const Line *l = &lines[y0 + y];
        int P = l->inter ? l->planes : 1, pos = s & ((1 << POS_BITS) - 1), ax = pos % a->w, ay = pos / a->w / P;
        if (dumping && a->h / P > 0) {
            if (!a->seen) { a->lines = a->h / P; a->seen = calloc((size_t)a->w * a->lines, 4); }
            if (ay < a->lines && !a->seen[ay * a->w + ax]) a->seen[ay * a->w + ax] = 0xFF000000 | base[y][x];
        }
        src_px[y][x] = a->pack >= 0 && ax < (int)pack[a->pack].w && ay < (int)pack[a->pack].h ? (u32)(a->pack + 1) << POS_BITS | (ay * pack[a->pack].w + ax) : 0;
    }
    due = 1; due_w = cw; due_h = ch;
    for (int y = 0; y < LINES; y++) { lines[y].planes = 0; lines[y].plane0 = 0; memset(lines[y].src, 0, sizeof lines[y].src); }
}
/* Die Vergroesserung laeuft erst, wenn jemand das Bild ansieht: beim Vorspulen also nicht fuer jedes Bild */
void rm_finish(void) {
    if (!due || !rm_out) return;
    int cw = due_w, ch = due_h, S = rm_scale;
    due = 0;
    if (rm_w != cw * S || rm_h != ch * S) return;                  /* Einstellung gerade geaendert: naechstes Bild */
    for (int y = 0; y < ch; y++) {
        u32 *r = flat[y] + 1;
        if (rm_sky) for (int x = 0; x < cw; x++) r[x] = is_bg[y][x] ? SKY : base[y][x]; else memcpy(r, base[y], cw * 4);
        r[-1] = r[0]; r[cw] = r[cw - 1];
    }
    if (rm_sky) sky(ch);
    smooth(cw, ch);
    if (pack) for (int y = 0; y < ch; y++) for (int x = 0; x < cw; x++) if (src_px[y][x]) {
        const PackItem *p = &pack[(src_px[y][x] >> POS_BITS) - 1];
        int pos = src_px[y][x] & ((1 << POS_BITS) - 1), ax = pos % p->w, ay = pos / p->w;
        const u8 *ref = p->ref + pos * 3;
        u32 cur = base[y][x];
        if (cur == ((u32)ref[0] << 16 | ref[1] << 8 | ref[2])) {
            const u8 *h = p->hd + ((size_t)ay * S * p->w * S + ax * S) * 4;
            u32 *o = rm_out + (size_t)y * S * rm_w + x * S;
            for (int j = 0; j < S; j++, h += p->w * S * 4, o += rm_w)
                for (int i = 0; i < S; i++) if (h[i * 4 + 3] >= 128) o[i] = h[i * 4] << 16 | h[i * 4 + 1] << 8 | h[i * 4 + 2];
            continue;
        }
        for (int j = 0; j < S; j++) for (int i = 0; i < S; i++) {
            const u8 *h = p->hd + ((size_t)(ay * S + j) * p->w * S + ax * S + i) * 4;
            if (h[3] < 128) continue;
            rm_out[(y * S + j) * rm_w + x * S + i] = mod(h[0], cur >> 16 & 255, ref[0]) << 16 | mod(h[1], cur >> 8 & 255, ref[1]) << 8 | mod(h[2], cur & 255, ref[2]);
        }
    }
}
