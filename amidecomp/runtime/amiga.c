/* Amiga-Hardware (OCS oder AGA, PAL): Zeitablauf, Copper, Bitplanes, Sprites, Blitter, Paula, CIA, Laufwerk.
 * Kennt kein einzelnes Spiel. Genauigkeit: Rasterzeile fuer die CPU, 8 Pixel fuer den Copper. */
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include "mods.h"
#include "platform.h"
#include "amiga.h"
#include "remaster.h"
#include "state.h"
#include "dos.h"
#include "profile.h"

Cpu cpu;
u16 custom[256];
u32 framebuffer[FB_H][FB_W];
int frame_count, verbose, turbo_disk = 1, no_picture;
u8 joy[4], mouse_x, mouse_y, mouse2_x, mouse2_y, mouse2_on;

enum { DMACONR = 0x002, VPOSR = 0x004, DSKPTH = 0x020, DSKLEN = 0x024, BLTCON0 = 0x040, BLTCON1 = 0x042,
       BLTAFWM = 0x044, BLTALWM = 0x046, BLTCPT = 0x048, BLTBPT = 0x04C, BLTAPT = 0x050, BLTDPT = 0x054,
       BLTSIZE = 0x058, BLTCMOD = 0x060, BLTBMOD = 0x062, BLTAMOD = 0x064, BLTDMOD = 0x066, BLTCDAT = 0x070,
       BLTBDAT = 0x072, BLTADAT = 0x074, DSKSYNC = 0x07E, COP1LC = 0x080, COP2LC = 0x084, DIWSTRT = 0x08E,
       DIWSTOP = 0x090, DDFSTRT = 0x092, DDFSTOP = 0x094, DMACON = 0x096, INTENA = 0x09A, INTREQ = 0x09C,
       ADKCON = 0x09E, AUD0 = 0x0A0, BPL1PT = 0x0E0, BPLCON0 = 0x100, BPLCON1 = 0x102, BPLCON2 = 0x104,
       BPL1MOD = 0x108, BPL2MOD = 0x10A, SPR0PT = 0x120, SPR0 = 0x140, COLOR = 0x180,
       BPLCON3 = 0x106, BPLCON4 = 0x10C, DIWHIGH = 0x1E4, FMODE = 0x1FC };
#define REG(r) custom[(r) >> 1]
#define PTR(r) ((u32)REG(r) << 16 | REG((r) + 2))
#define DMA(bit) ((REG(DMACON) & 0x200) && (REG(DMACON) >> (bit) & 1))
static inline void set_ptr(int r, u32 v) { REG(r) = v >> 16 & 0x1F; REG(r + 2) = v & 0xFFFE; }
static inline u16 chip16(u32 a) { a &= CHIP_SIZE - 2; return ram[a] << 8 | ram[a + 1]; }

/* -- Zeit ------------------------------------------------------------- */
static u64 slice_end;
static int vpos;
static u64 line_start;
u64 now(void) { return slice_end - (i64)(cpu.cyc + cpu.debt); }

/* -- Interrupts ------------------------------------------------------- */
static const u8 LEVEL[14] = {1, 1, 1, 2, 3, 3, 3, 4, 4, 4, 4, 5, 5, 6};
static u64 vblank_at;
static int irq_level(void) {
    u16 p = REG(INTENA) & REG(INTREQ) & 0x3FFF;
    if (!(REG(INTENA) & 0x4000)) return 0;
    for (int i = 13; i >= 0; i--) if (p >> i & 1) return LEVEL[i];
    return 0;
}
void irq_raise(int bit) {
    REG(INTREQ) |= 1 << bit;
    if (irq_level() > cpu.imask) cpu_break(&cpu);
}

/* -- CIA -------------------------------------------------------------- */
typedef struct { u8 pra, prb, ddra, ddrb, sdr, cra, crb, icr, mask; u16 ta, tb, la, lb; u32 tod, alarm, latch; u8 latched, stopped; u64 at; } Cia;
static Cia cia[2];
static void cia_irq(int n, int bit) {
    cia[n].icr |= 1 << bit;
    if (cia[n].mask >> bit & 1) { cia[n].icr |= 0x80; irq_raise(n ? 13 : 3); }
}
static void timer(int n, int which, u32 ticks) {
    Cia *t = &cia[n];
    u8 *cr = which ? &t->crb : &t->cra;
    u16 *val = which ? &t->tb : &t->ta, latch = which ? t->lb : t->la;
    if (!(*cr & 1)) return;
    while (ticks) {
        if (ticks <= *val) { *val -= ticks; return; }
        ticks -= *val + 1;
        *val = latch;
        cia_irq(n, which);
        if (!which && (t->crb & 0x61) == 0x41) {
            if (t->tb-- == 0) { t->tb = t->lb; cia_irq(n, 1); if (t->crb & 8) t->crb &= ~1; }
        }
        if (*cr & 8) { *cr &= ~1; return; }
        if (!latch) return;
    }
}
static void cia_sync(void) {
    u64 e = now() / 10;
    for (int n = 0; n < 2; n++) {
        u32 d = e > cia[n].at ? e - cia[n].at : 0;
        if (!d) continue;
        cia[n].at = e;
        if (!(cia[n].cra & 0x20)) timer(n, 0, d);
        if (!(cia[n].crb & 0x60)) timer(n, 1, d);
    }
}
static u64 cia_next(void) {        /* Takte bis zum naechsten Unterlauf */
    u64 m = LINE_CYC;
    for (int n = 0; n < 2; n++) {
        if ((cia[n].cra & 0x21) == 1 && (cia[n].ta + 1u) * 10 < m) m = (cia[n].ta + 1) * 10;
        if ((cia[n].crb & 0x61) == 1 && (cia[n].tb + 1u) * 10 < m) m = (cia[n].tb + 1) * 10;
    }
    return m;
}
static void tod_tick(int n) {
    if (cia[n].stopped) return;
    cia[n].tod = (cia[n].tod + 1) & 0xFFFFFF;
    if (cia[n].tod == cia[n].alarm) cia_irq(n, 2);
}

/* -- Tastatur --------------------------------------------------------- */
static u8 keys[32];
static int key_r, key_w, key_wait;
static u8 key_held[128];
void key_event(int code, int down) { key_held[code & 127] = down != 0; keys[key_w++ & 31] = code | (down ? 0 : 0x80); }
int keys_get(u8 *v) {
    memcpy(v, keys, 32); memcpy(v + 32, &key_w, 4); memset(v + 36, 0, 16);
    for (int c = 0; c < 128; c++) v[36 + c / 8] |= !!key_held[c] << c % 8;
    return 52;
}
void keys_put(const u8 *v) {
    memcpy(keys, v, 32); memcpy(&key_w, v + 32, 4);
    for (int c = 0; c < 128; c++) key_held[c] = v[36 + c / 8] >> c % 8 & 1;
}
static void key_poll(void) {
    if (key_wait) { key_wait--; return; }
    if (key_r == key_w) return;
    u8 k = keys[key_r++ & 31];
    cia[0].sdr = ~(k << 1 | k >> 7);
    cia_irq(0, 3);
    key_wait = 3;
}

/* -- Laufwerk --------------------------------------------------------- */
#define TRACK_BYTES 12668                /* AmigaDOS-Spur */
#define TRACK_MAX 16384
#define DISK_MAX 0x280000
#define DISKS 12
#define TRACKS 168
/* ext 1: "UAE--ADF" mit 160 Spuren; Marke 0 = Sektoren wie im ADF, sonst rohe MFM-Daten nach der Marke
   ext 2: "UAE-1ADF"; je Spur Sektoren oder bitgenaue MFM-Daten */
static struct { u8 *data; u32 size; int ext; char name[64]; } disk[DISKS];
static struct { u8 *data; u32 size; int cyl, motor, change, ext; } drive[4];
static int blank;                        /* Nummer der Spielstanddiskette, 0: keine */
static int n_disks, in_drive[4];         /* welche Diskette wo liegt */
static int dsk_armed, dsk_synced;
static int dsk_pos;                      /* Bitstelle unter dem Kopf zur Zeit dsk_pos_time */
static u64 dsk_done, dsk_pos_time;
static u8 track[TRACK_MAX];
static u32 track_len = TRACK_BYTES;
static u32 raw_bits;                     /* Laenge einer bitgenauen Spur, sonst 0 */
static u32 raw_seen, raw_shift, raw_count, raw_byte;      /* DSKBYTR: bis hierhin gelesen, Schieberegister */
static int track_key = -1;
int skipping;                            /* das Fenster spult gerade vor */
static int dark;                         /* so viele Bilder schwarz und still */
static int screen_dark(void) {
    if (REG(DMACON) & 15) return 0;
    for (int y = 0; y < FB_H; y++) for (int x = 0; x < FB_W; x++) if (framebuffer[y][x] & 0xF0F0F0) return 0;
    return 1;
}
static int loading;                      /* Bilder seit der letzten Uebertragung, abwaerts gezaehlt */
int save_failed;
static u64 disk_id;
u64 disk_hash(void) { return disk_id; }

static u32 be32(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
/* Lage einer Spur im Abbild; liefert die vorhandenen Bytes */
static u32 track_at(int n, int t, u32 *off, u16 *sync, u32 *len) {
    *sync = 0; *len = 5632; *off = (u32)t * 5632;
    if (drive[n].ext == 2) {             /* sync 1: bitgenau */
        const u8 *h = drive[n].data;
        int count = h[10] << 8 | h[11];
        if (t >= count || 12 + count * 12u > drive[n].size) return 0;
        *off = 12 + count * 12;
        for (int i = 0; i < t; i++) *off += be32(h + 12 + i * 12 + 4);
        *sync = h[12 + t * 12 + 3] == 1;
        *len = be32(h + 12 + t * 12 + 4);
    } else if (drive[n].ext) {
        if (t >= 160) return 0;
        const u8 *h = drive[n].data + 8;
        *off = 648;
        for (int i = 0; i < t; i++) *off += h[i * 4 + 2] << 8 | h[i * 4 + 3];
        *sync = h[t * 4] << 8 | h[t * 4 + 1];
        *len = h[t * 4 + 2] << 8 | h[t * 4 + 3];
    }
    if (*off >= drive[n].size) return 0;
    return drive[n].size - *off < *len ? drive[n].size - *off : *len;
}
static u8 *untouched[DISKS];              /* Abbild vor dem ersten Schreiben */
static void keep(int k) { if (!untouched[k] && (untouched[k] = malloc(DISK_MAX))) memcpy(untouched[k], disk[k].data, DISK_MAX); }
/* Vom Spiel beschriebene Spuren. Sektoren stehen gleich im Abbild (nur im Speicher), eigene Formate bitgenau in over */
static struct { u8 *bits; u32 n; } over[DISKS][TRACKS];
static u8 changed[DISKS][TRACKS];
static u64 disk_own[DISKS];              /* Kennung des unveraenderten Abbilds */
static int save_wait;                    /* Bilder bis zum Ablegen; laeuft nach jedem Schreiben neu an */
static void drive_load(int n, int k) {
    in_drive[n] = k;
    drive[n].data = disk[k].data; drive[n].size = disk[k].size; drive[n].ext = disk[k].ext;
    drive[n].change = 1;
    track_key = -1;
}
/* Diskette laden; die ersten vier liegen in DF0 bis DF3, weitere kommen per disk_swap ins Laufwerk */
int disk_insert(const char *path) {
    if (n_disks == DISKS) return 0;
    FILE *f = res_open(path, "rb");
    if (!f) return 0;
    int k = n_disks;
    disk[k].data = calloc(1, DISK_MAX);
    disk[k].size = fread(disk[k].data, 1, DISK_MAX, f);
    fclose(f);
    disk[k].ext = disk[k].size <= 648 ? 0 : !memcmp(disk[k].data, "UAE--ADF", 8) ? 1 : !memcmp(disk[k].data, "UAE-1ADF", 8) ? 2 : 0;
    if (!disk[k].ext && disk[k].size < 901120) { free(disk[k].data); return 0; }
    const char *name = strrchr(path, '/');
    snprintf(disk[k].name, sizeof disk[k].name, "%s", name ? name + 1 : path);
    disk_own[k] = fnv(disk[k].data, disk[k].size, FNV);
    if (!k) disk_id = disk_own[k];
    n_disks++;
    if (k < 4) drive_load(k, k);
    return 1;
}
/* Leere, formatierte Diskette fuer Spielstaende; liegt in keinem Laufwerk, bis ein Profil sie einlegt */
static void put32(u8 *p, u32 v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static u32 block_sum(const u8 *b) { u32 s = 0; for (int i = 0; i < 128; i++) s -= be32(b + i * 4); return s; }
static void format(u8 *d, const char *name) {       /* leere AmigaDOS-Diskette: Hauptverzeichnis und Belegungsplan */
    u8 *root = d + 880 * 512, *map = root + 512;
    memcpy(d, "DOS", 4);
    put32(root, 2); put32(root + 12, 72); put32(root + 0x138, ~0u); put32(root + 0x13C, 881);
    root[0x1B0] = strlen(name); memcpy(root + 0x1B1, name, strlen(name));
    put32(root + 0x1FC, 1);
    put32(root + 20, block_sum(root));
    for (int b = 2; b < 1760; b++) if (b != 880 && b != 881) { u8 *w = map + 4 + (b - 2) / 32 * 4; put32(w, be32(w) | 1u << (b - 2) % 32); }
    put32(map, block_sum(map));
}
int disk_blank(void) {
    if (n_disks == DISKS || !n_disks) return 0;
    int k = n_disks;
    if (!(disk[k].data = calloc(1, DISK_MAX))) return 0;
    disk[k].size = 901120; disk[k].ext = 0;
    snprintf(disk[k].name, sizeof disk[k].name, "Spielstände");
    format(disk[k].data, "Save");
    disk_own[k] = 1;
    n_disks++; blank = k;
    return 1;
}
int disk_count(void) { return n_disks; }
int disk_current(void) { return in_drive[0]; }
const char *disk_name(int k) { return disk[k].name; }
u8 *disk_image(int k, u64 id) { return k < n_disks && disk_own[k] == id ? disk[k].data : 0; }
u32 disk_size(int k) { return disk[k].size; }
void disk_swap(int k) {                  /* Diskette k nach DF0; lag sie in einem anderen Laufwerk, wird getauscht */
    if (k < 0 || k >= n_disks || k == in_drive[0]) return;
    int old = in_drive[0];
    for (int i = 1; i < 4 && i < n_disks - !!blank; i++) if (in_drive[i] == k) drive_load(i, old);
    drive_load(0, k);
}
static int order[4] = {0, 1, 2, 3};       /* welche Diskette beim Einschalten in welchem Laufwerk liegt */
void disks_order(const char *s) { for (int i = 0; i < 4; i++) order[i] = s && s[i] > '0' && s[i] <= '0' + n_disks && (int)strlen(s) > i ? s[i] - '1' : i; }
static void disks_reset(void) { for (int i = 0; i < 4 && i < n_disks - !!blank; i++) if (in_drive[i] != order[i]) drive_load(i, order[i]); }
int disk_read(int n, u32 off, u8 *dst, u32 len) {
    if (n < 0 || n > 3 || !drive[n].data) return 0;
    while (len) {
        u32 at, size, in = off % 5632, part = 5632 - in < len ? 5632 - in : len;
        u16 sync;
        if (track_at(n, off / 5632, &at, &sync, &size) < in + part || sync) return 0;
        memcpy(dst, drive[n].data + at + in, part);
        off += part; dst += part; len -= part;
    }
    return 1;
}
int disk_sector(int k, u32 n, u8 *dst) {
    if (k < 0 || k >= n_disks) return 0;
    if (!disk[k].ext) { if ((n + 1) * 512 > disk[k].size) return 0; memcpy(dst, disk[k].data + n * 512, 512); return 1; }
    __typeof__(drive[0]) was = drive[0];
    drive[0].data = disk[k].data; drive[0].size = disk[k].size; drive[0].ext = disk[k].ext;
    int ok = disk_read(0, n * 512, dst, 512);
    drive[0] = was;
    return ok;
}
/* -- Beschriebene Disketten ablegen: <Datenordner>/<Kennung>/diskette<n>.dat -------
   "AMISPUR1", Kennung des Abbilds, dann je Spur: Nummer, Bits (0: 11 Sektoren zu 512 Bytes), Daten */
static void save_path(int k, char *out, int max) {
    char dir[1000];
    save_base(dir, sizeof dir);
    snprintf(out, max, "%s/diskette%d.dat", dir, k + 1);
}
static int track_place(int k, int t, u32 *at) {     /* Spur mit AmigaDOS-Sektoren im Abbild? */
    __typeof__(drive[0]) was = drive[0];
    u32 size; u16 sync;
    drive[0].data = disk[k].data; drive[0].size = disk[k].size; drive[0].ext = disk[k].ext;
    int ok = track_at(0, t, at, &sync, &size) >= 5632 && !sync;
    drive[0] = was;
    return ok;
}
void disk_flush(void) {
    save_wait = 0;
    for (int k = 0; k < n_disks; k++) {
        char path[1100], tmp[1110];
        int any = 0;
        for (int t = 0; t < TRACKS; t++) any |= changed[k][t] & 2;
        if (!any) continue;
        save_path(k, path, sizeof path);
        snprintf(tmp, sizeof tmp, "%s.neu", path);
        FILE *f = fopen(tmp, "wb");
        int ok = f && fwrite("AMISPUR1", 8, 1, f) == 1 && fwrite(&disk_own[k], 8, 1, f) == 1;
        for (int t = 0; ok && t < TRACKS; t++) if (changed[k][t]) {
            u32 head[2] = {t, over[k][t].n}, at = 0;
            const u8 *from = over[k][t].bits;
            if (!from) { if (!track_place(k, t, &at)) continue; from = disk[k].data + at; }
            ok = fwrite(head, 8, 1, f) == 1 && fwrite(from, head[1] ? (head[1] + 7) / 8 : 5632, 1, f) == 1;
        }
        if (f && fclose(f)) ok = 0;
        if (ok && file_replace(tmp, path)) ok = 0;
        if (!ok) { perror(path); if (f) remove(tmp); save_failed = 1; }
        else for (int t = 0; t < TRACKS; t++) if (changed[k][t]) changed[k][t] = 1;
    }
}
static void disk_restore(void) {
    for (int k = 0; k < n_disks; k++) {
        if (k == blank && k) keep(k);
        char path[1100], magic[8];
        u64 id;
        u32 head[2], at;
        save_path(k, path, sizeof path);
        FILE *f = fopen(path, "rb");
        if (!f) continue;
        if (fread(magic, 8, 1, f) != 1 || memcmp(magic, "AMISPUR1", 8) || fread(&id, 8, 1, f) != 1 || id != disk_own[k]) { fclose(f); continue; }
        while (fread(head, 8, 1, f) == 1 && head[0] < TRACKS && head[1] <= TRACK_MAX * 8) {
            int t = head[0];
            u8 *buf = calloc(1, TRACK_MAX);
            if (!buf || fread(buf, head[1] ? (head[1] + 7) / 8 : 5632, 1, f) != 1) { free(buf); break; }
            if (head[1]) { free(over[k][t].bits); over[k][t].bits = buf; over[k][t].n = head[1]; changed[k][t] = 1; }
            else { if (track_place(k, t, &at)) { keep(k); memcpy(disk[k].data + at, buf, 5632); changed[k][t] = 1; } free(buf); }
        }
        fclose(f);
    }
    track_key = -1;
}
/* Disketten wie frisch eingelegt. apart 1: Vorfuehrung und Netzwerkspiel; Geschriebenes landet in einem Wegwerfordner */
void disks_fresh(int apart) {
    if (save_wait) disk_flush();
    save_apart(apart);
    for (int k = 0; k < n_disks; k++) {
        if (untouched[k]) memcpy(disk[k].data, untouched[k], DISK_MAX);
        for (int t = 0; t < TRACKS; t++) { free(over[k][t].bits); over[k][t].bits = 0; over[k][t].n = 0; changed[k][t] = 0; }
    }
    track_key = -1;
    if (!apart) disk_restore();
}
u8 *disks_changes(size_t *n) {
    u8 *out = 0;
    *n = 0;
    disk_flush();
    for (int k = 0; k < n_disks; k++) {
        char path[1100];
        int any = 0;
        for (int t = 0; t < TRACKS; t++) any |= changed[k][t];
        save_path(k, path, sizeof path);
        FILE *f = any ? fopen(path, "rb") : 0;
        if (f) fseek(f, 0, SEEK_END);
        long size = f ? ftell(f) : 0;
        u32 len = size > 0 ? size : 0;
        u8 *more = realloc(out, *n + 4 + len);
        if (more) {
            out = more;
            if (f) rewind(f);
            if (len && fread(out + *n + 4, 1, len, f) != len) len = 0;
            memcpy(out + *n, &len, 4);
            *n += 4 + len;
        }
        if (f) fclose(f);
        if (!more) break;
    }
    return out;
}
void disks_change(const u8 *d, size_t n) {
    for (int k = 0; k < n_disks && n >= 4; k++) {
        char path[1100];
        u32 len;
        memcpy(&len, d, 4); d += 4; n -= 4;
        if (len > n) return;
        if (len) {
            save_path(k, path, sizeof path);
            FILE *f = fopen(path, "wb");
            if (!f || fwrite(d, len, 1, f) != 1) perror(path);
            if (f) fclose(f);
        }
        d += len; n -= len;
    }
    disk_restore();
}
int disk_written(void) {
    for (int k = 0; k < n_disks; k++) for (int t = 0; t < TRACKS; t++) if (changed[k][t]) return 1;
    return 0;
}
static void touched(int k, int t) { changed[k][t] = 2; save_wait = 25; track_key = -1; }
int disk_write(int n, u32 off, const u8 *src, u32 len) {
    if (n < 0 || n > 3 || !drive[n].data || off & 511 || len & 511) return 0;
    int k = in_drive[n];
    for (; len; off += 512, src += 512, len -= 512) {
        u32 at, t = off / 5632;
        if (t >= TRACKS || !track_place(k, t, &at)) return 0;
        keep(k);
        memcpy(disk[k].data + at + off % 5632, src, 512);
        free(over[k][t].bits); over[k][t].bits = 0; over[k][t].n = 0;
        touched(k, t);
    }
    return 1;
}
int disk_in_drive(int n) { return n < 4 && n < n_disks - !!blank ? in_drive[n] : -1; }
static void put_mfm(u8 *out, const u8 *in, int n, u8 *prev) { /* ungerade, dann gerade Bits */
    for (int half = 0; half < 2; half++)
        for (int i = 0; i < n; i++) {
            u8 d = (half ? in[i] : in[i] >> 1) & 0x55;
            u8 clock = ~(d << 1 | d >> 1 | *prev << 7) & 0xAA;
            *prev = *out++ = d | clock;
        }
}
#define RAW_BIT 14                       /* CPU-Takte je MFM-Bit (2 Mikrosekunden) */
/* Stelle unter dem Kopf. Waehrend einer Uebertragung laeuft die Diskette schneller (turbo_disk), dazwischen in echter
   Geschwindigkeit: viele Lader lesen erst einen Sektorkopf und erwarten danach genau den naechsten Sektor. */
/* Kopierschutzspuren mit wechselnder Bitdichte (Anhang DICHTE01): Zeitpunkt in Takten zu Beginn je 1024 Bits */
static u32 dens_at[TRACK_MAX / 128 + 2], dens_n;
static u32 bit_time(u32 p) { return dens_at[p >> 10] + (u64)(dens_at[(p >> 10) + 1] - dens_at[p >> 10]) * (p & 1023) / 1024; }
static u32 time_bit(u32 t) {
    u32 k = 0;
    t %= bit_time(raw_bits);
    while (dens_at[k + 1] <= t) k++;
    return (k * 1024 + (u64)(t - dens_at[k]) * 1024 / (dens_at[k + 1] - dens_at[k])) % raw_bits;
}
static void load_density(int n, int t) {
    const u8 *d = drive[n].data, *h = d;
    u32 count = h[10] << 8 | h[11], at = 12 + count * 12;
    dens_n = 0;
    for (u32 i = 0; i < count && 24 + i * 12 < drive[n].size; i++) at += be32(h + 12 + i * 12 + 4);
    if (at + 8 > drive[n].size || memcmp(d + at, "DICHTE01", 8)) return;
    for (at += 8; at + 4 <= drive[n].size;) {
        u32 k = d[at] << 8 | d[at + 1], m = d[at + 2] << 8 | d[at + 3];
        at += 4;
        if (at + m * 2 > drive[n].size) return;
        if ((int)k == t && m) {
            for (u32 i = 0; i < TRACK_MAX / 128 + 1; i++) {
                u32 v = i < m ? d[at + i * 2] << 8 | d[at + i * 2 + 1] : 2000;
                if (v < 1000 || v > 4000) v = 2000;
                dens_at[i + 1] = dens_at[i] + v * 1024 * RAW_BIT / 2000;
            }
            dens_n = m;
            return;
        }
        at += m * 2;
    }
}
static u32 disk_pos(void) {
    u32 bits = raw_bits ? raw_bits : track_len * 8;
    u64 t = now();
    if (raw_bits && dens_n) return time_bit(bit_time(dsk_pos % bits) + (t > dsk_pos_time ? (t - dsk_pos_time) % bit_time(bits) : 0));
    return (dsk_pos + (t > dsk_pos_time ? (t - dsk_pos_time) / RAW_BIT : 0)) % bits;
}
static u32 dsk_from;                     /* Beginn der laufenden Uebertragung, fuer einen Abbruch */
static u64 dsk_since;
static void disk_moved(u32 from, u32 bit) { dsk_from = from; dsk_since = now(); dsk_pos = bit; dsk_pos_time = dsk_done; }
static void disk_abort(void) {           /* Kopf steht dort, wo die Uebertragung gerade war */
    u64 t = now();
    if (!dsk_done || t >= dsk_done) return;
    if (raw_bits && dens_n) dsk_pos = time_bit(bit_time(dsk_from % raw_bits) + (t - dsk_since) % bit_time(raw_bits));
    else dsk_pos = dsk_from + (t - dsk_since) * 2 / (turbo_disk ? raw_bits ? 4 : 3 : 2 * RAW_BIT);
    dsk_pos_time = t;
}
/* Indeximpuls (FLG an CIA B) auf Spuren mit Dichtetabelle: genau dann, wenn der Spuranfang unter dem Kopf vorbeikommt */
static u64 index_seen;
static void index_sync(void) {
    if (!raw_bits || !dens_n || !drive[track_key >> 8 & 3].motor) return;
    u64 t = now(), turn = bit_time(raw_bits), at;
    if (dsk_done && t < dsk_done) at = (bit_time(dsk_from % raw_bits) + (t - dsk_since)) % turn;
    else at = (bit_time(dsk_pos % raw_bits) + (t > dsk_pos_time ? t - dsk_pos_time : 0)) % turn;
    if (index_seen > t) index_seen = 0;                             /* aelterer Speicherstand geladen */
    if (t >= at && t - at > index_seen + turn / 2) { index_seen = t - at; cia_irq(1, 4); }
}
static inline int raw_at(u32 p) { return track[p >> 3] >> (~p & 7) & 1; }
static void build_track(int n, int t) {
    if (track_key == (n << 8 | t)) return;
    track_key = n << 8 | t;
    if (verbose > 1) fprintf(stderr, "[spur] %d DF%d Diskette %d Spur %d\n", frame_count, n, in_drive[n] + 1, t);
    memset(track, 0xAA, sizeof track);
    track_len = TRACK_BYTES;
    raw_bits = 0;
    if (!drive[n].data) return;
    if (t < TRACKS && over[in_drive[n]][t].bits) {
        raw_bits = over[in_drive[n]][t].n; dens_n = 0;
        memcpy(track, over[in_drive[n]][t].bits, (raw_bits + 7) / 8);
        return;
    }
    u32 at, size;
    u16 sync;
    u32 have = track_at(n, t, &at, &sync, &size);
    if (sync && drive[n].ext == 2) {
        u32 bits = be32(drive[n].data + 12 + t * 12 + 8), got = have < TRACK_MAX ? have : TRACK_MAX;
        memcpy(track, drive[n].data + at, got);
        raw_bits = bits < got * 8 ? bits : got * 8;
        load_density(n, t);
        if (raw_bits < 64) { raw_bits = 0; memset(track, 0xAA, sizeof track); }
        return;
    }
    if (sync) {
        if (size + 2 > TRACK_MAX) size = TRACK_MAX - 2;
        track[0] = sync >> 8; track[1] = sync;
        memcpy(track + 2, drive[n].data + at, have < size ? have : size);
        track_len = (size + 2) & ~1u;
        return;
    }
    if (have < 5632) return;
    for (int s = 0; s < 11; s++) {
        u8 *p = track + s * 1088, prev = 0, head[20] = {0xFF, t, s, 11 - s}, sum[4];
        const u8 *data = drive[n].data + at + s * 512;
        p[4] = p[6] = 0x44; p[5] = p[7] = 0x89;
        prev = 0x89;
        put_mfm(p + 8, head, 4, &prev);
        put_mfm(p + 16, head + 4, 16, &prev);
        for (int part = 0; part < 2; part++) {
            u8 *from = part ? p + 64 : p + 8;
            int len = part ? 1024 : 40;
            if (part) { prev = p[63]; put_mfm(p + 64, data, 512, &prev); }
            memset(sum, 0, 4);
            for (int i = 0; i < len; i++) sum[i & 3] ^= from[i] & 0x55;
            /* Pruefsumme steht als Langwort in Bitpaaren: oberes Langwort ungerade, unteres gerade Bits */
            u8 *q = part ? p + 56 : p + 48, last = q[-1];
            for (int i = 0; i < 8; i++) {
                u8 d = i < 4 ? 0 : sum[i - 4];
                last = q[i] = d | (~(d << 1 | d >> 1 | last << 7) & 0xAA);
            }
        }
        if (!(p[63] & 1)) p[64] |= p[64] & 0x40 ? 0 : 0x80; else p[64] &= 0x7F;
    }
}
static int selected(void) { for (int i = 0; i < 4; i++) if (!(cia[1].prb >> (3 + i) & 1)) return i; return -1; }
static int cur_track(int d) { return drive[d].cyl * 2 + !(cia[1].prb & 4); }
static void ciab_prb(u8 v) {
    u8 old = cia[1].prb;
    cia[1].prb = v;
    for (int i = 0; i < 4; i++) {
        if (v >> (3 + i) & 1) continue;
        if (old >> (3 + i) & 1) drive[i].motor = !(v & 0x80);
        if ((old & 1) == 0 && (v & 1)) {
            drive[i].cyl += v & 2 ? -1 : 1;
            if (drive[i].cyl < 0) drive[i].cyl = 0;
            if (drive[i].cyl > 81) drive[i].cyl = 81;
            /* Frisch eingelegt laeuft die Diskette erst hoch: /RDY bleibt noch kurz aus (Flashback wartet genau darauf) */
            if (drive[i].data) { if (drive[i].change && drive[i].motor) drive[i].motor = frame_count + 7; drive[i].change = 0; }
        }
    }
}
static u8 ciaa_pra(void) {
    u8 v = 0xFF;
    int d = selected();
    if (d >= 0) {
        if (drive[d].change || !drive[d].data) v &= ~4;
        if (!drive[d].cyl) v &= ~16;
        if ((drive[d].motor ? drive[d].motor <= frame_count + 1 : d) && drive[d].data) v &= ~32;       /* DF1 bis DF3 melden bei stehendem Motor ihre Kennung */
    }
    if ((joy[0] | auto_joy[0]) & 16) v &= ~64;
    if ((joy[1] | auto_joy[1]) & 16) v &= ~128;
    return (v & ~cia[0].ddra) | (cia[0].pra & cia[0].ddra);
}
/* Die Woerter kommen nach und nach an: manche Lader lesen waehrend der Uebertragung mit und brechen sie ab */
static struct { u16 w; u32 at; } feed[0x4000];
static int feed_n, feed_put;
static u32 feed_dst;
static u64 feed_since;
static void disk_feed(u64 t) {
    while (feed_put < feed_n && feed_since + feed[feed_put].at <= t) { W16(feed_dst & (CHIP_SIZE - 2), feed[feed_put++].w); feed_dst += 2; }
}
void amiga_before_save(void) { disk_feed(~0ull); }
/* Bitgenaue Spur: Paula richtet sich an jeder Marke neu aus */
static void raw_dma(int words) {
    int sync = REG(ADKCON) & 0x400, on = !sync, n = 0;
    u32 p = disk_pos(), from = p, dst = PTR(DSKPTH), wait = 0, sh = 0;
    u64 used = 0, spent = 0;
    feed_dst = dst; feed_since = now();
    while (words) {
        sh = (sh << 1 | raw_at(p)) & 0xFFFF;
        if (++p == raw_bits) { p = 0; if (dens_n) spent += bit_time(raw_bits); }
        used++;
        if (on && ++n == 16) { feed[feed_n].w = sh; feed[feed_n++].at = dens_n ? spent + bit_time(p) - bit_time(from) : used * (turbo_disk ? 2 : RAW_BIT); dst += 2; n = 0; words--; }
        if (sync && sh == REG(DSKSYNC) && used >= 16) { if (!on) { on = 1; irq_raise(12); } n = 0; }
        if (!on && ++wait > raw_bits + 16) { dsk_done = 0; return; }       /* Marke fehlt: DMA beginnt nie */
    }
    set_ptr(DSKPTH, dst);
    dsk_done = now() + (dens_n ? spent + bit_time(p) - bit_time(from) : used * (turbo_disk ? 2 : RAW_BIT)) + 200;
    disk_moved(from, p);
}
static u16 raw_dskbytr(void) {
    u32 to = disk_pos(), n = (to + raw_bits - raw_seen % raw_bits) % raw_bits;
    u16 s = 0;
    if (n > 64) { n = 64; raw_seen = (to + raw_bits - 64) % raw_bits; }
    while (n--) {
        raw_shift = (raw_shift << 1 | raw_at(raw_seen)) & 0xFFFF;
        raw_seen = (raw_seen + 1) % raw_bits;
        if (++raw_count == 8) { raw_count = 0; raw_byte = 0x8000 | (raw_shift & 0xFF); }
        if (raw_shift == REG(DSKSYNC)) { s = 0x1000; if (REG(ADKCON) & 0x400) raw_count = 0; }
    }
    s |= raw_byte;
    raw_byte &= 0xFF;
    return s;
}
/* -- Schreiben: der MFM-Strom aus dem Speicher kommt auf die Spur unter dem Kopf ---------- */
static u32 mfm_long(const u8 *in, u32 at) {        /* 64 MFM-Bits ab Bitstelle at: erst ungerade, dann gerade Bits */
    u32 v[2] = {0, 0};
    for (int i = 0; i < 64; i++) v[i >> 5] = v[i >> 5] << 1 | (in[(at + i) >> 3] >> (~(at + i) & 7) & 1);
    return (v[0] & 0x55555555) << 1 | (v[1] & 0x55555555);
}
static u32 mfm_sum(const u8 *in, u32 at, int longs) {
    u32 sum = 0;
    for (int i = 0; i < longs; i++) {
        u32 v = 0;
        for (int b = 0; b < 32; b++, at++) v = v << 1 | (in[at >> 3] >> (~at & 7) & 1);
        sum ^= v;
    }
    return sum & 0x55555555;
}
static void track_write(int d, int t, const u8 *in, u32 bits) {
    int k = in_drive[d], good = 0, marks = 0;
    u8 data[11][512];
    u32 have = 0, at, sh = 0;
    if (t >= TRACKS) return;
    for (u32 p = 0; p < bits; p++) {
        sh = sh << 1 | (in[p >> 3] >> (~p & 7) & 1);
        if (sh != 0x44894489) continue;
        marks++;
        u32 q = p + 1;
        if (q + 1080 * 8 > bits) continue;
        u32 head = mfm_long(in, q);
        int s = head >> 8 & 255;
        if (head >> 24 != 0xFF || (int)(head >> 16 & 255) != t || s > 10) continue;
        if (mfm_long(in, q + 320) != mfm_sum(in, q, 10) || mfm_long(in, q + 384) != mfm_sum(in, q + 448, 256)) continue;
        for (int i = 0; i < 128; i++) {
            u32 hi = 0, lo = 0;
            for (int b = 0; b < 32; b++) {
                u32 a = q + 448 + i * 32 + b, c = a + 4096;
                hi = hi << 1 | (in[a >> 3] >> (~a & 7) & 1); lo = lo << 1 | (in[c >> 3] >> (~c & 7) & 1);
            }
            u32 v = (hi & 0x55555555) << 1 | (lo & 0x55555555);
            data[s][i * 4] = v >> 24; data[s][i * 4 + 1] = v >> 16; data[s][i * 4 + 2] = v >> 8; data[s][i * 4 + 3] = v;
        }
        have |= 1u << s; good++;
    }
    if (verbose) fprintf(stderr, "[diskette] schreibe %d Spur %d: %u Bits, %d von %d Marken sind AmigaDOS\n", k + 1, t, bits, good, marks);
    if (good && good == marks && track_place(k, t, &at) && (have == 0x7FF || !over[k][t].bits)) {
        for (int s = 0; s < 11; s++) if (have >> s & 1) memcpy(disk[k].data + at + s * 512, data[s], 512);
        free(over[k][t].bits); over[k][t].bits = 0; over[k][t].n = 0;
        touched(k, t);
        return;
    }
    /* eigenes Format: wie auf der Scheibe an der Stelle des Kopfs ueber das Alte schreiben */
    build_track(d, t);
    u32 pos = disk_pos(), n = raw_bits ? raw_bits : TRACK_BYTES * 8;
    u8 *ring = malloc(TRACK_MAX);
    if (!ring) return;
    memcpy(ring, track, TRACK_MAX);
    if (bits > n) { in += (bits - n) / 8; bits = n; }      /* laenger als eine Umdrehung: der Anfang wird wieder ueberschrieben */
    for (u32 i = 0; i < bits; i++) {
        u32 p = (pos + i) % n, one = in[i >> 3] >> (~i & 7) & 1;
        ring[p >> 3] = (ring[p >> 3] & ~(0x80 >> (p & 7))) | (one ? 0x80 >> (p & 7) : 0);
    }
    free(over[k][t].bits);
    over[k][t].bits = ring; over[k][t].n = n;
    touched(k, t);
}
static void disk_start(u16 v) {
    disk_feed(now());
    if (!(v & 0x8000)) { disk_abort(); dsk_armed = 0; dsk_done = 0; feed_n = feed_put = 0; return; }
    if (!dsk_armed) { dsk_armed = 1; return; }
    dsk_armed = 0;
    feed_n = feed_put = 0;
    int words = v & 0x3FFF, d = selected();
    int cost = turbo_disk ? 24 : 16 * RAW_BIT;
    dsk_done = now() + (u64)words * cost + 200;
    if (words) loading = 5;
    if (d < 0 || !drive[d].data) return;
    if (v & 0x4000) {
        static u8 out[0x8000];
        u32 from = PTR(DSKPTH);
        for (int i = 0; i < words; i++) { u16 w = chip16(from + i * 2); out[i * 2] = w >> 8; out[i * 2 + 1] = w; }
        set_ptr(DSKPTH, from + words * 2);
        track_write(d, cur_track(d), out, words * 16);
        return;
    }
    build_track(d, cur_track(d));
    if (raw_bits) { raw_dma(words); return; }
    u32 p = disk_pos() / 16 * 2 % track_len, from = p * 8, dst = PTR(DSKPTH);
    if (REG(ADKCON) & 0x400) {
        u16 sync = REG(DSKSYNC);
        u32 i;
        for (i = 0; i < track_len / 2; i++) {
            p = (p + 2) % track_len;
            if ((track[p] << 8 | track[p + 1]) == sync) break;
        }
        if (i == track_len / 2) { dsk_done = 0; return; }   /* Marke fehlt: DMA beginnt nie */
        p = (p + 2) % track_len;
        dsk_done += (u64)i * cost;
        irq_raise(12);
    }
    feed_dst = dst; feed_since = dsk_done - 200 - (u64)words * cost;
    for (int i = 0; i < words; i++) {
        feed[feed_n].w = track[p] << 8 | track[p + 1]; feed[feed_n++].at = (i + 1) * cost;
        dst += 2;
        p = (p + 2) % track_len;
    }
    set_ptr(DSKPTH, dst);
    disk_moved(from, p * 8);
}

/* -- Blitter ---------------------------------------------------------- */
static u64 blit_done;
static inline void chipw(u32 a, u16 v) { W16(a & (CHIP_SIZE - 2), v); }
static u16 minterm(u8 m, u16 a, u16 b, u16 c) {
    u16 r = 0;
    if (m & 0x80) r |= a & b & c;
    if (m & 0x40) r |= a & b & ~c;
    if (m & 0x20) r |= a & ~b & c;
    if (m & 0x10) r |= a & ~b & ~c;
    if (m & 0x08) r |= ~a & b & c;
    if (m & 0x04) r |= ~a & b & ~c;
    if (m & 0x02) r |= ~a & ~b & c;
    if (m & 0x01) r |= ~a & ~b & ~c;
    return r;
}
static void blit_line(int len) {
    u16 c0 = REG(BLTCON0), c1 = REG(BLTCON1), pat = REG(BLTBDAT);
    u32 cpt = PTR(BLTCPT), dpt = PTR(BLTDPT);
    i16 err = PTR(BLTAPT), am = REG(BLTAMOD), bm = REG(BLTBMOD);
    int sh = c0 >> 12, bs = c1 >> 12, sign = c1 >> 6 & 1, once = 0, zero = 1;
    i16 cm = REG(BLTCMOD);
    while (len--) {
        u16 a = (REG(BLTADAT) & REG(BLTAFWM)) >> sh, b = pat >> bs & 1 ? 0xFFFF : 0, c = chip16(cpt);
        if (c1 & 2) { if (once) a = 0; once = 1; }
        u16 d = minterm(c0, a, b, c);
        if (d) zero = 0;
        if (c0 & 0x100) chipw(dpt, d);
        int dx = 0, dy = 0;
        if (c1 & 0x10) {
            if (!sign) dy = c1 & 8 ? -1 : 1;
            dx = c1 & 4 ? -1 : 1;
        } else {
            if (!sign) dx = c1 & 8 ? -1 : 1;
            dy = c1 & 4 ? -1 : 1;
        }
        err += sign ? bm : am;
        sign = err < 0;
        if (dx > 0 && ++sh == 16) { sh = 0; cpt += 2; }
        if (dx < 0 && --sh < 0) { sh = 15; cpt -= 2; }
        if (dy) { cpt += dy * cm; once = 0; }
        dpt = cpt;
        bs = (bs - 1) & 15;
    }
    REG(BLTCON0) = (c0 & 0xFFF) | sh << 12;
    REG(BLTCON1) = (c1 & 0x0FBF) | bs << 12 | sign << 6;
    set_ptr(BLTCPT, cpt); set_ptr(BLTDPT, dpt);
    REG(BLTAPT + 2) = err;
    REG(DMACONR) = zero ? 0x2000 : 0;
}
static void blit(int h, int w) {
    u16 c0 = REG(BLTCON0), c1 = REG(BLTCON1);
    int use = c0 >> 8 & 15, chans = __builtin_popcount(use);
    u64 cost = (u64)h * w * 4 * (c1 & 1 ? 2 : chans < 2 ? 1 : chans > 3 ? 2 : chans == 3 ? 2 : 1);
    blit_done = now() + cost;
    if (c1 & 1) { blit_line(h); return; }
    int desc = c1 >> 1 & 1, as = c0 >> 12, bs = c1 >> 12, step = desc ? -2 : 2, fill = c1 >> 3 & 3, zero = 1;
    u32 a = PTR(BLTAPT), b = PTR(BLTBPT), c = PTR(BLTCPT), d = PTR(BLTDPT);
    u32 a0 = a, d0 = d;
    int am = (i16)REG(BLTAMOD), bm = (i16)REG(BLTBMOD), cm = (i16)REG(BLTCMOD), dm = (i16)REG(BLTDMOD);
    if (desc) am = -am, bm = -bm, cm = -cm, dm = -dm;
    u16 ad = REG(BLTADAT), bd = REG(BLTBDAT), cd = REG(BLTCDAT), aold = 0, bold = 0;
    u16 bhold = desc ? bd << bs : bd >> bs;
    u32 pa = a, pb = b;
    if (rm_shadow && use & 1) rm_blit_begin(c0, desc, as, bs, w, h, a, desc ? -am : am, b, desc ? -bm : bm);
    for (int y = 0; y < h; y++) {
        int carry = c1 >> 2 & 1;
        for (int x = 0; x < w; x++) {
            u32 ca = a, cb = b, cc = c;
            if (use & 8) { ad = chip16(a); a += step; }
            if (use & 4) {
                bd = chip16(b); b += step;
                bhold = desc ? (u16)((bd << 16 | bold) >> (16 - bs)) : (u16)((bold << 16 | bd) >> bs);
                bold = bd;
            }
            if (use & 2) { cd = chip16(c); c += step; }
            u16 m = ad;
            if (!x) m &= REG(BLTAFWM);
            if (x == w - 1) m &= REG(BLTALWM);
            u16 ah = desc ? (u16)(((u32)m << 16 | aold) >> (16 - as)) : (u16)(((u32)aold << 16 | m) >> as);
            aold = m;
            u16 r = minterm(c0, ah, bhold, cd);
            if (fill) {
                u16 o = 0;
                for (int i = 0; i < 16; i++) {
                    int bit = r >> i & 1;
                    if (fill & 2) o |= (carry ^ bit) << i, carry ^= bit;        /* exklusiv */
                    else o |= (carry | bit) << i, carry ^= bit;
                }
                r = o;
            }
            if (r) zero = 0;
            if (use & 1) {
                rm_blitting = 1;               /* Herkunft des Ziels wird gleich noch gelesen */
                chipw(d, r);
                rm_blitting = 0;
                if (rm_shadow) rm_blit_word(d, x, y, ah, bhold, cd, ca, pa, cb, pb, cc);
                d += step;
            }
            pa = ca; pb = cb;
        }
        a += am * !!(use & 8); b += bm * !!(use & 4); c += cm * !!(use & 2); d += dm * (use & 1);
    }
    REG(BLTADAT) = ad; REG(BLTBDAT) = bd; REG(BLTCDAT) = cd;
    if (use & 8) set_ptr(BLTAPT, a);
    if (use & 4) set_ptr(BLTBPT, b);
    if (use & 2) set_ptr(BLTCPT, c);
    if (use & 1) set_ptr(BLTDPT, d);
    REG(DMACONR) = zero ? 0x2000 : 0;
    if (rm_wide && use == 9 && (c0 & 0xF0FF) == 0xF0 && !desc) rm_tile_blit(a0, d0, w, h, w * 2 + dm);
}

/* -- Paula ------------------------------------------------------------ */
static struct { u32 pt; u16 len, dat; int left, half, on; double phase; i8 out; } aud[4];
static struct { const ModSound *s; u32 at, len, pos; } alt[4];      /* Ersatzklang aus einem Mod */
static i16 abuf[8192][2];
static int afill;
static double afrac, lp[2];
/* Mitschnitt: jeder Klang einmal, benannt nach seinem Inhalt */
static const char *snd_dir;
static u64 snd_seen[4096];
static int snd_new[4], n_snd;
static u32 snd_pt[4], snd_len[4];
void sound_dump(const char *dir) { snd_dir = dir; mkdir(dir, 0755); }
static void sound_save(int n) {
    int per = REG(AUD0 + n * 16 + 6), i = 0;
    u32 pt = snd_pt[n] & (CHIP_SIZE - 2), len = snd_len[n] * 2;
    snd_new[n] = 0;
    if (len < 64 || pt + len > RAM_SIZE || per < 113 || !(REG(AUD0 + n * 16 + 8) & 127)) return;
    u64 h = fnv(ram + pt, len, FNV);
    while (i < n_snd && snd_seen[i] != h) i++;
    if (i < n_snd || n_snd == 4096) return;
    snd_seen[n_snd++] = h;
    char path[600];
    snprintf(path, sizeof path, "%s/%04d_%016llx.wav", snd_dir, n_snd, (unsigned long long)h);
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); return; }
    u32 rate = 3546895 / per, w[11] = {0x46464952, 36 + len, 0x45564157, 0x20746D66, 16, 0x00010001, rate, rate, 0x00080001, 0x61746164, len};
    fwrite(w, 4, 11, f);
    for (u32 k = 0; k < len; k++) fputc(ram[pt + k] ^ 0x80, f);
    fclose(f);
}
static void aud_reload(int n) {
    int r = AUD0 + n * 16;
    aud[n].pt = PTR(r); aud[n].len = REG(r + 4);
    irq_raise(7 + n);
}
static void aud_dma(void) {
    for (int n = 0; n < 4; n++) {
        int on = DMA(n);
        if (on && !aud[n].on) { aud_reload(n); aud[n].half = 0; aud[n].phase = 0; aud[n].left = 1; snd_new[n] = 1; snd_pt[n] = aud[n].pt; snd_len[n] = aud[n].len; alt[n].s = mod_sound(aud[n].pt & (CHIP_SIZE - 2), aud[n].len * 2); alt[n].at = aud[n].pt & (CHIP_SIZE - 2); alt[n].len = aud[n].len * 2; }
        if (!on && aud[n].on) aud[n].left = 0, alt[n].s = 0;
        aud[n].on = on;
    }
}
static void aud_next(int n) {      /* naechstes 8-Bit-Sample */
    if (!aud[n].half) {
        if (aud[n].on) {
            aud[n].dat = chip16(aud[n].pt);
            alt[n].pos = (aud[n].pt & (CHIP_SIZE - 2)) - alt[n].at;
            aud[n].pt += 2;
            aud[n].left = 1;
        } else {
            if (!aud[n].left) return;
            aud[n].left = 0;
            irq_raise(7 + n);
        }
        aud[n].out = aud[n].dat >> 8;
        aud[n].half = 1;
    } else {
        aud[n].out = (i8)aud[n].dat;
        aud[n].half = 0;
        if (aud[n].on && --aud[n].len == 0) aud_reload(n);
    }
}
static void audio_line(void) {
    const double step = 3546895.0 / AUDIO_RATE;
    afrac += LINE_CYC / 2.0;
    if (snd_dir) for (int n = 0; n < 4; n++) if (snd_new[n] && REG(AUD0 + n * 16 + 8) & 127) sound_save(n);
    while (afrac >= step) {
        afrac -= step;
        double mix[2] = {0, 0};
        for (int n = 0; n < 4; n++) {
            int r = AUD0 + n * 16, per = REG(r + 6), vol = REG(r + 8) & 127;
            if (per < 113) per = per ? 113 : 65536;
            if (vol > 64) vol = 64;
            double rest = step, sum = 0;
            for (;;) {             /* Mittelwert ueber die Dauer eines Ausgabesamples */
                if (aud[n].phase >= rest) { sum += aud[n].out * rest; aud[n].phase -= rest; break; }
                sum += aud[n].out * aud[n].phase;
                rest -= aud[n].phase;
                aud[n].phase = per;
                aud_next(n);
            }
            if (alt[n].s && aud[n].on && alt[n].pos < alt[n].len) {        /* laeuft mit dem Original mit, nur feiner aufgeloest */
                const ModSound *m = alt[n].s;
                double at = (alt[n].pos + !aud[n].half + 1 - aud[n].phase / per) * m->n / alt[n].len;
                int i = at < 0 ? 0 : at >= m->n ? m->n - 1 : (int)at;
                sum = (m->data[i] + (m->data[i + 1] - m->data[i]) * (at - i)) / 256.0 * step;
            }
            mix[n == 1 || n == 2] += sum / step * vol;
        }
        for (int s = 0; s < 2; s++) lp[s] += (mix[s] - lp[s]) * 0.6;
        if (afill < 8192) {
            abuf[afill][0] = (lp[0] * 0.8 + lp[1] * 0.2) * 1.9;
            abuf[afill++][1] = (lp[1] * 0.8 + lp[0] * 0.2) * 1.9;
        }
    }
}
int audio_take(i16 *out, int max) {
    int n = afill < max ? afill : max;
    memcpy(out, abuf, n * 4);
    memmove(abuf, abuf + n, (afill - n) * 4);
    afill -= n;
    return n;
}

/* -- Bild ------------------------------------------------------------- */
static u32 palette[AGA ? 256 : 64];
static int diw_high;                 /* DIWHIGH gilt, bis DIWSTRT/DIWSTOP neu geschrieben werden */
static u8 pix[2 * 512 + 64];         /* Farbnummer je Hires-Pixel der Zeile */
static u16 sprbuf[512];              /* je Lores-Pixel: Bits 0-3 Farbe, 4-7 Paar + 1 */
static int drawn, fetched, diw_open;
#if AGA
typedef u64 SprBits;                 /* Bilddaten linksbuendig, bis 64 Pixel */
#else
typedef u16 SprBits;
#endif
#define SPR_TOP ((int)sizeof(SprBits) * 8 - 1)
static struct { u16 pos, ctl; SprBits a, b; int armed, vstart, vstop, dma; } spr[8];
static u32 ham;

static u32 rgb(u16 v) { return (v >> 8 & 15) * 0x110000 | (v >> 4 & 15) * 0x1100 | (v & 15) * 0x11; }

static int mod_due;                      /* Bitebenen, deren Zeiger am Zeilenende noch das Modulo bekommen */
static void add_modulo(void) {
    for (int p = 0; p < mod_due; p++) set_ptr(BPL1PT + p * 4, PTR(BPL1PT + p * 4) + (i16)REG(p & 1 ? BPL2MOD : BPL1MOD));
    mod_due = 0;
}
static u64 spread[256], spread2[16];         /* Bits eines Bytes auf acht Bytes verteilt; spread2: vier Bits, jedes doppelt */
static void spread_init(void) {
    for (int b = 0; b < 256; b++) { u8 v[8]; for (int i = 0; i < 8; i++) v[i] = b >> (7 - i) & 1; memcpy(&spread[b], v, 8); }
    for (int b = 0; b < 16; b++) { u8 v[8]; for (int i = 0; i < 8; i++) v[i] = b >> (3 - i / 2) & 1; memcpy(&spread2[b], v, 8); }
}
static void fetch_line(void) {
    fetched = 1;
    u16 con = REG(BPLCON0);
    int planes = con >> 12 & 7, hires = con >> 15, fetch = 1;
    if (AGA) {
        static const u8 width[4] = {1, 2, 2, 4};
        if (con & 16) planes = 8;
        fetch = width[REG(FMODE) & 3];
    } else if (planes > 6) planes = 6;
    if (!DMA(8) || !planes || !diw_open) return;
    int start = REG(DDFSTRT) & 0xFC, stop = REG(DDFSTOP) & 0xFC;
    if (start < 0x18) start = 0x18;
    if (stop > 0xD8) stop = 0xD8;
    if (stop < start) return;
    int unit = hires ? (fetch == 4 ? 16 : 8) : 8 * fetch;       /* Takte je Abrufgruppe */
    int words = AGA ? ((stop - start + unit - 1) / unit + 1) * unit / 8 * (hires ? 2 : 1) : hires ? ((stop - start + 7) / 8 + 1) * 2 : (stop - start + 7) / 8 + 1;
    int x0 = hires ? (start * 2 + 9) * 2 : (start * 2 + 17) * 2;
    if (rm_scale) rm_fetch(vpos, PTR(BPL1PT), x0 + (REG(BPLCON1) & 15) * 2, words, hires, planes,
                           planes > 1 && PTR(BPL1PT + 4) - PTR(BPL1PT) <= 128 && REG(BPL1MOD) >= (planes - 1) * words);
    for (int p = 0; p < planes; p++) {
        u32 pt = PTR(BPL1PT + p * 4);
        int delay = REG(BPLCON1) >> (p & 1 ? 4 : 0) & 15;
        if (AGA) { delay |= (REG(BPLCON1) >> (p & 1 ? 14 : 10) & 3) << 4; delay &= 16 * fetch - 1; pt &= ~(u32)(fetch * 2 - 1); }
        int x = x0 + delay * 2;
        if (AGA) {                   /* Ausgabe beginnt, sobald der Zeilenzaehler im Raster der Abrufbreite auf delay steht */
            int raster = hires ? 8 * fetch : 16 * fetch, first = x0 / 2;
            x = (first + ((129 + delay - first) & (raster - 1))) * 2;
        }
        for (int w = 0; w < words; w++) {
            u16 d = chip16(pt);
            pt += 2;
            if (x + 32 <= 1024) {    /* je Byte acht Bildpunkte auf einmal; lores doppelt breit */
                u64 q;
                if (hires) for (int k = 0; k < 2; k++, x += 8) { memcpy(&q, pix + x, 8); q |= spread[k ? d & 255 : d >> 8] << p; memcpy(pix + x, &q, 8); }
                else for (int k = 12; k >= 0; k -= 4, x += 8) { memcpy(&q, pix + x, 8); q |= spread2[d >> k & 15] << p; memcpy(pix + x, &q, 8); }
            } else if (hires) {
                for (int i = 0; i < 16; i++, x++) if (d << i & 0x8000 && x < 1024) pix[x] |= 1 << p;
            } else {
                for (int i = 0; i < 16; i++, x += 2) if (d << i & 0x8000 && x < 1023) pix[x] |= 1 << p, pix[x + 1] |= 1 << p;
            }
        }
        set_ptr(BPL1PT + p * 4, pt);
    }
    mod_due = planes;
}
static void sprite_draw(int n, int x) {
    int att = n & 1 ? spr[n].ctl >> 7 & 1 : spr[n + 1].ctl >> 7 & 1;
    for (int i = 0; i <= SPR_TOP && x + i < 512; i++) {
        int c = (spr[n].a >> (SPR_TOP - i) & 1) | (spr[n].b >> (SPR_TOP - i) & 1) << 1;
        if (!c) continue;
        u16 *q = &sprbuf[x + i];
        int pair = n / 2 + 1, have = *q >> 4 & 15;   /* ohne das Bit fuer gekoppelte Sprites */
        if (att) {
            if (have && have < pair) continue;
            *q = (have == pair ? *q : pair << 4) | (n & 1 ? c << 2 : c) | 0x100;
        } else if (!have || have > pair || (have == pair && !(n & 1))) *q = pair << 4 | c | (AGA && n & 1 ? 0x200 : 0);
    }
}
static void draw_span(int from, int x);
/* zeichnet die Zeile bis Lores-Spalte x mit den jetzt gueltigen Registern */
static void draw_to(int x) {
    if (x > 512) x = 512;
    if (x <= drawn) return;
    for (int n = 7; n >= 0; n--) if (spr[n].armed) {
        int sx = (spr[n].pos & 0xFF) * 2 + (spr[n].ctl & 1) + 1;
        if (sx >= drawn && sx < x) sprite_draw(n, sx);
    }
    int y = vpos - FB_Y0, con = REG(BPLCON0), from = drawn;
    drawn = x;
    if (y < 0 || y >= FB_H) return;
    if ((con & 0x800) || (AGA && (con & 0x410 || con & 1 || REG(BPLCON4) >> 8 || (con >> 12 & 7) == 6))) { draw_span(from, x); return; }
    /* Ueblicher Fall: Flaechen ohne Sprites am Stueck */
    if (from < FB_X0) from = FB_X0;
    if (x > FB_X0 + FB_W / 2) x = FB_X0 + FB_W / 2;
    if (from >= x) return;
    int hs = REG(DIWSTRT) & 0xFF, he = (REG(DIWSTOP) & 0xFF) | 0x100;
    if (diw_high) { hs |= (REG(DIWHIGH) & 0x20) << 3; he = (he & 0xFF) | (REG(DIWHIGH) & 0x2000) >> 5; }
    if (!diw_open || he <= from || hs >= x) hs = he = x;
    if (hs < from) hs = from;
    if (he > x) he = x;
    u32 *out = framebuffer[y] - FB_X0 * 2, back = palette[0], two[64];
    const u32 *tab = palette;
    for (int i = from * 2; i < hs * 2; i++) out[i] = back;
    if (con & 0x400 && he > hs) {
        if (he - hs < 24) { draw_span(hs, he); hs = he; }
        else for (int v = 0; v < 64; v++) {
            int a = (v & 1) | (v >> 1 & 2) | (v >> 2 & 4), b = (v >> 1 & 1) | (v >> 2 & 2) | (v >> 3 & 4);
            two[v] = (REG(BPLCON2) & 0x40 ? b : !a && b) ? palette[8 + b] : palette[a];
            tab = two;
        }
    }
    for (int px = hs; px < he;) {
        u64 any = 0;
        int n = he - px < 4 ? he - px : 4;
        memcpy(&any, sprbuf + px, n * 2);
        if (any) draw_span(px, px + n);
        else for (int i = px * 2; i < (px + n) * 2; i++) out[i] = tab[pix[i]];
        px += n;
    }
    for (int i = he * 2; i < x * 2; i++) out[i] = back;
}
static void draw_span(int from, int x) {
    int y = vpos - FB_Y0;
    {
        u16 con = REG(BPLCON0), con2 = REG(BPLCON2);
        int hs = REG(DIWSTRT) & 0xFF, he = (REG(DIWSTOP) & 0xFF) | 0x100;
        if (diw_high) { hs |= (REG(DIWHIGH) & 0x20) << 3; he = (he & 0xFF) | (REG(DIWHIGH) & 0x2000) >> 5; }
        int mode_ham = (con & 0x8800) == 0x800 && (con >> 12 & 7) >= 5, dual = con & 0x400;
#if AGA
        if (con & 0x810 && con & 0x800) mode_ham = 1;
        int ham8 = mode_ham && con & 16, flip = REG(BPLCON4) >> 8, half = !(con & 0x8C10) && (con >> 12 & 7) == 6 && !(con2 & 0x200);
        int even = (REG(BPLCON4) >> 4 & 15) * 16, odd = (REG(BPLCON4) & 15) * 16;
        static const u8 shift[8] = {0, 2, 4, 8, 16, 32, 64, 128};
        int second = shift[REG(BPLCON3) >> 10 & 7];
#endif
        int pf1 = con2 & 7, pf2 = con2 >> 3 & 7;
        for (int px = from; px < x; px++) {
            int in = diw_open && px >= hs && px < he;
            u16 s = sprbuf[px];
            for (int h = 0; h < 2; h++) {
                int fx = (px - FB_X0) * 2 + h;
                u8 v = in ? pix[px * 2 + h] : 0;
                u32 col;
                int prio = pf2, solid = v;
#if AGA
                if (ham8) {
                    u32 d = v & 0xFC;
                    if (!in) ham = palette[0];
                    else if (!h) switch (v & 3) {
                        case 0: ham = palette[(v >> 2) ^ flip]; break;
                        case 1: ham = (ham & 0xFFFF03) | d; break;
                        case 2: ham = (ham & 0x03FFFF) | d << 16; break;
                        case 3: ham = (ham & 0xFF03FF) | d << 8; break;
                    }
                    col = ham;
                } else if (dual) {
                    int a = (v & 1) | (v >> 1 & 2) | (v >> 2 & 4) | (v >> 3 & 8), b = (v >> 1 & 1) | (v >> 2 & 2) | (v >> 3 & 4) | (v >> 4 & 8);
                    if (con2 & 0x40 ? b : !a && b) col = palette[(second + b) ^ flip & 255];
                    else { col = palette[a ^ flip]; prio = pf1; }
                } else if (!mode_ham) {
                    col = !in ? palette[0] : half ? palette[(v & 31) ^ flip] >> (v >> 5) & (v & 32 ? 0x7F7F7F : 0xFFFFFF) : palette[v ^ flip];
                } else
#endif
                if (mode_ham) {
                    int d = (v & 15) * 0x11;
                    if (!in) ham = palette[0];
                    else if (!h) switch (v >> 4) {
                        case 0: ham = palette[v & 15]; break;
                        case 1: ham = (ham & 0xFFFF00) | d; break;
                        case 2: ham = (ham & 0x00FFFF) | d << 16; break;
                        case 3: ham = (ham & 0xFF00FF) | d << 8; break;
                    }
                    col = ham;
                } else if (dual) {
                    int a = (v & 1) | (v >> 1 & 2) | (v >> 2 & 4), b = (v >> 1 & 1) | (v >> 2 & 2) | (v >> 3 & 4);
                    int back = con2 & 0x40;
                    if (back ? b : !a && b) { col = palette[8 + b]; prio = pf2; }
                    else { col = palette[a]; prio = pf1; }
                } else col = palette[v];
                if (s && in) {
                    int pair = (s >> 4 & 15) - 1;
                    if (!solid || pair < prio) {
                        int c = s & 15;
#if AGA
                        col = palette[s & 0x100 ? odd + c : (s & 0x200 ? odd : even) + pair * 4 + (c & 3)];
#else
                        col = palette[s & 0x100 ? 16 + c : 16 + pair * 4 + (c & 3)];
#endif
                    }
                }
                if (AGA && !in && con & 1 && REG(BPLCON3) & 0x20) col = 0;        /* Rand schwarz */
                if (fx >= 0 && fx < FB_W) framebuffer[y][fx] = col;
            }
        }
    }
}

/* -- Copper ----------------------------------------------------------- */
static struct { u32 pc; int run, wait; u16 w1, w2; } cop;
static void reg_write(int r, u16 v, int copper);

static int cop_locked(int r) { return r < 0x40 || (r < 0x80 && !(REG(0x02E) & 2)); }
static void copper_line(void) {
    int h = 0;
    while (cop.run && h < 0xE4) {
        if (!DMA(7)) return;
        if (cop.wait) {
            int vm = (cop.w2 >> 8 & 0x7F) | 0x80, hm = cop.w2 & 0xFE;
            int y = vpos & vm & 0xFF, want = cop.w1 >> 8 & vm, wh = cop.w1 & hm;
            if (y < want) return;
            if (y == want) {
                while (h < 0xE4 && (h & hm) < wh) h += 2;
                if (h >= 0xE4) return;
            }
            cop.wait = 0;
            h += 2;
        }
        u16 a = chip16(cop.pc), b = chip16(cop.pc + 2);
        cop.pc += 4;
        if (!(a & 1)) {
            int r = a & 0x1FE;
            if (cop_locked(r)) { cop.run = 0; return; }
            h += 4;
            /* geschrieben wird im zweiten Zugriff des Befehls, also bei h - 4; der Farbwechsel ist bei Spalte 2 * (h - 4) zu sehen */
            if (!fetched && h - 4 > (REG(DDFSTRT) & 0xFC)) fetch_line();
            if (mod_due && (h - 4 > (REG(DDFSTOP) & 0xFC) + 8 || (r >= BPL1PT && r < BPL1PT + 32))) add_modulo();
            if (r >= 0x8E) draw_to(h * 2 - 8);
            reg_write(r, b, 1);
        } else {
            cop.w1 = a; cop.w2 = b;
            h += 4;
            if (b & 1) {           /* SKIP */
                int vm = (b >> 8 & 0x7F) | 0x80, y = vpos & vm & 0xFF, want = a >> 8 & vm;
                if (y > want || (y == want && (h & b & 0xFE) >= (a & b & 0xFE))) {
                    u16 next = chip16(cop.pc);       /* ein uebersprungenes Schreiben auf gesperrte Register haelt trotzdem an */
                    cop.pc += 4;
                    if (!(next & 1) && cop_locked(next & 0x1FE)) { cop.run = 0; return; }
                }
            } else if (a == 0xFFFF && b == 0xFFFE) { cop.run = 0; return; }
            else cop.wait = 1;
        }
    }
}

static SprBits spr_fetch(u32 p, int words) {
    SprBits v = 0;
    for (int i = 0; i < words; i++) v |= (SprBits)chip16(p + i * 2) << (SPR_TOP - 15 - i * 16);
    return v;
}
static void sprites_line(void) {
    static const u8 width[4] = {1, 2, 2, 4};
    int w = AGA ? width[REG(FMODE) >> 2 & 3] : 1;
    for (int n = 0; n < 8; n++) {
        if (!DMA(5)) { spr[n].dma = 0; continue; }
        int pt = SPR0PT + n * 4;
        if (vpos == 25) spr[n].dma = 1;
        else if (!spr[n].dma) continue;
        if (vpos == 25 || (vpos == spr[n].vstop && spr[n].dma == 2)) {
            u32 p = PTR(pt);
            reg_write(SPR0 + n * 8, chip16(p), 1);
            reg_write(SPR0 + n * 8 + 2, chip16(p + w * 2), 1);
            set_ptr(pt, p + w * 4);
            spr[n].dma = 1;
        }
        if (vpos == spr[n].vstart && spr[n].vstop != spr[n].vstart) spr[n].dma = 2;
        if (spr[n].dma == 2 && vpos != spr[n].vstop) {
            u32 p = PTR(pt);
            spr[n].a = spr_fetch(p, w); spr[n].b = spr_fetch(p + w * 2, w);
            spr[n].armed = 1;
            set_ptr(pt, p + w * 4);
        }
    }
}

static void begin_line(void) {
    if (vpos == 0) {
        irq_raise(5); vblank_at = line_start;
        cop.pc = PTR(COP1LC); cop.run = 1; cop.wait = 0;
        tod_tick(0);
        key_poll();
        for (int n = 0; n < 8; n++) spr[n].armed = spr[n].dma = 0;
    }
    int vs = REG(DIWSTRT) >> 8, ve = REG(DIWSTOP) >> 8;
    if (!(ve & 0x80)) ve |= 0x100;
    if (diw_high) { vs |= (REG(DIWHIGH) & 7) << 8; ve = (ve & 0xFF) | (REG(DIWHIGH) & 0x700); }
    diw_open = vpos >= vs && vpos < ve;
    if (no_picture) {                /* nur Ton: Copper rechnet weiter, gezeichnet wird nichts */
        fetched = 1; drawn = 1 << 20;
        copper_line(); audio_line(); tod_tick(1);
        return;
    }
    memset(pix, 0, sizeof pix);
    memset(sprbuf, 0, sizeof sprbuf);
    drawn = FB_X0 - 32; fetched = 0; ham = palette[0];
    if (vpos >= 25) sprites_line();
    copper_line();
    /* DIW kann vom Copper in dieser Zeile gesetzt worden sein */
    if (!fetched) fetch_line();
    add_modulo();
    draw_to(512);
    if (rm_scale) rm_line(vpos, pix, sprbuf, palette, diw_open, REG(DIWSTRT) & 0xFF, (REG(DIWSTOP) & 0xFF) | 0x100);
    audio_line();
    tod_tick(1);
}

/* -- Register --------------------------------------------------------- */
static void setclr(int r, u16 v) { if (v & 0x8000) REG(r) |= v & 0x7FFF; else REG(r) &= ~v; }

static void reg_write(int r, u16 v, int copper) {
    (void)copper;
    r &= 0x1FE;
    switch (r) {
    case DMACON: setclr(r, v); aud_dma(); return;
    case INTENA: case INTREQ: setclr(r, v); if (irq_level() > cpu.imask) cpu_break(&cpu); return;
    case ADKCON: setclr(r, v); return;
    case DSKLEN: REG(r) = v; disk_start(v); cpu_break(&cpu); return;
    case BLTSIZE: REG(r) = v; blit(v >> 6 ? v >> 6 : 1024, v & 63 ? v & 63 : 64); cpu_break(&cpu); return;
#if AGA
    case 0x05A: REG(BLTCON0) = (REG(BLTCON0) & 0xFF00) | (v & 0xFF); return;
    case 0x05E: REG(r) = v; blit(REG(0x05C) & 0x7FFF ? REG(0x05C) & 0x7FFF : 32768, v & 0x7FF ? v & 0x7FF : 2048); cpu_break(&cpu); return;
    case DIWSTRT: case DIWSTOP: diw_high = 0; break;
    case DIWHIGH: diw_high = 1; break;
#endif
    case BLTBDAT: REG(r) = v; return;
    case 0x088: cop.pc = PTR(COP1LC); cop.run = 1; cop.wait = 0; return;
    case 0x08A: cop.pc = PTR(COP2LC); cop.run = 1; cop.wait = 0; return;
    case DMACONR: case VPOSR: case 0x006: case 0x00A: case 0x00C: case 0x010: case 0x01C: case 0x01E: return;
    }
    REG(r) = v;
    if (r >= COLOR && r < COLOR + 64) {
        int i = (r - COLOR) / 2;
        if (AGA) {
            u32 *q = &palette[(REG(BPLCON3) >> 13) * 32 + i], x = rgb(v);
            *q = REG(BPLCON3) & 0x200 ? (*q & 0xF0F0F0) | (x & 0x0F0F0F) : x;
            return;
        }
        palette[i] = rgb(v);
        palette[i + 32] = palette[i] >> 1 & 0x7F7F7F;
    } else if (r >= SPR0 && r < SPR0 + 64) {
        int n = (r - SPR0) >> 3;
        switch (r & 6) {
        case 0: spr[n].pos = v; spr[n].vstart = v >> 8 | (spr[n].ctl & 4) << 6; break;
        case 2: spr[n].ctl = v; spr[n].armed = 0;
            spr[n].vstart = spr[n].pos >> 8 | (v & 4) << 6; spr[n].vstop = v >> 8 | (v & 2) << 7; break;
        case 4: spr[n].a = (SprBits)v << (SPR_TOP - 15); spr[n].armed = 1; break;
        case 6: spr[n].b = (SprBits)v << (SPR_TOP - 15); break;
        }
    } else if (r >= AUD0 && r < AUD0 + 64 && (r & 15) == 10) {
        int n = (r - AUD0) >> 4;
        if (!aud[n].on) { aud[n].dat = v; aud[n].left = 1; }
    }
}
static u16 joydat(int n) {
    if (!n && !(joy[0] & 15)) return mouse_y << 8 | mouse_x;
    if (n && mouse2_on && !(joy[1] & 15)) return mouse2_y << 8 | mouse2_x;
    int u = joy[n] & 1, d = joy[n] >> 1 & 1, l = joy[n] >> 2 & 1, r = joy[n] >> 3 & 1;
    return (l << 1 | (l ^ u)) << 8 | r << 1 | (r ^ d);
}
static u16 reg_read(int r) {
    r &= 0x1FE;
    u32 h = (u32)(now() - line_start) / 2;
    int v = vpos;
    if (h > 226) { h -= 227; v = (v + 1) % LINES; }
    switch (r) {
    case DMACONR: return (REG(DMACON) & 0x7FF) | (REG(DMACONR) & 0x2000) | (now() < blit_done ? 0x4000 : 0);
    case 0x07C: return AGA ? 0x00F8 : 0xFFFF;                /* Lisa */
    case VPOSR: return (AGA ? 0xA200 : 0x8000) | (v >> 8 & 1);
    case 0x006: return (v & 0xFF) << 8 | (h & 0xFF);
    case 0x00A: return joydat(0);
    case 0x00C: return joydat(1);
    case 0x010: return REG(ADKCON);
    case 0x016: return 0xFF00 & ~((joy[0] | auto_joy[0]) & 32 ? 0x400 : 0) & ~(joy[1] & 32 ? 0x4000 : 0);
    case 0x018: return 0x3000 | (REG(0x030) & 0x1FF);
    case 0x01A: {
        int d = selected();
        u16 s = 0;
        if (d >= 0 && drive[d].motor) {
            build_track(d, cur_track(d));
            if (raw_bits) return raw_dskbytr() | (dsk_done ? 0x4000 : 0);
            u32 p = disk_pos() / 8;
            s = 0x8000 | track[p];
            if ((track[p & ~1] << 8 | track[p | 1]) == REG(DSKSYNC)) s |= 0x1000;
        }
        return s | (dsk_done ? 0x4000 : 0);
    }
    case 0x01C: return REG(INTENA);
    case 0x01E: return REG(INTREQ);
    }
    return 0xFFFF;
}

/* -- CIA-Register ----------------------------------------------------- */
static u8 cia_read(int n, int r) {
    Cia *t = &cia[n];
    cia_sync();
    if (n && r == 13) index_sync();
    switch (r) {
    /* Adapter fuer Joystick 3 und 4 am Druckeranschluss: Richtungen an CIA A Port B, Feuer an CIA B Port A Bit 2 und 0 */
    case 0: return n ? (t->pra | ~t->ddra) & ~((joy[2] & 16) >> 2 & ~t->ddra) & ~((joy[3] & 16) >> 4 & ~t->ddra) : ciaa_pra();
    case 1: return n ? t->prb : (t->prb | ~t->ddrb) & ~(((joy[2] & 15) | (joy[3] & 15) << 4) & ~t->ddrb);
    case 2: return t->ddra;
    case 3: return t->ddrb;
    case 4: return t->ta; case 5: return t->ta >> 8;
    case 6: return t->tb; case 7: return t->tb >> 8;
    case 8: { u32 v = t->latched ? t->latch : t->tod; t->latched = 0; return v; }
    case 9: return (t->latched ? t->latch : t->tod) >> 8;
    case 10: t->latched = 1; t->latch = t->tod; return t->tod >> 16;
    case 12: return t->sdr;
    case 13: { u8 v = t->icr; t->icr = 0; return v; }
    case 14: return t->cra; case 15: return t->crb;
    }
    return 0xFF;
}
static void cia_write(int n, int r, u8 v) {
    Cia *t = &cia[n];
    cia_sync();
    switch (r) {
    case 0: t->pra = v; break;
    case 1: if (n) ciab_prb(v); else t->prb = v; break;
    case 2: t->ddra = v; break;
    case 3: t->ddrb = v; break;
    case 4: t->la = (t->la & 0xFF00) | v; break;
    case 5: t->la = (t->la & 0xFF) | v << 8; if (!(t->cra & 1)) t->ta = t->la; if (t->cra & 8) t->ta = t->la, t->cra |= 1; break;
    case 6: t->lb = (t->lb & 0xFF00) | v; break;
    case 7: t->lb = (t->lb & 0xFF) | v << 8; if (!(t->crb & 1)) t->tb = t->lb; if (t->crb & 8) t->tb = t->lb, t->crb |= 1; break;
    case 8: if (t->crb & 0x80) t->alarm = (t->alarm & 0xFFFF00) | v; else t->tod = (t->tod & 0xFFFF00) | v, t->stopped = 0; break;
    case 9: if (t->crb & 0x80) t->alarm = (t->alarm & 0xFF00FF) | v << 8; else t->tod = (t->tod & 0xFF00FF) | v << 8; break;
    case 10: if (t->crb & 0x80) t->alarm = (t->alarm & 0xFFFF) | v << 16; else t->tod = (t->tod & 0xFFFF) | v << 16, t->stopped = 1; break;
    case 12: t->sdr = v; break;
    case 13:
        if (v & 0x80) t->mask |= v & 31; else t->mask &= ~v;
        if (t->icr & t->mask & 31) { t->icr |= 0x80; irq_raise(n ? 13 : 3); }
        break;
    case 14: if (v & 16) t->ta = t->la; t->cra = v & ~16; break;
    case 15: if (v & 16) t->tb = t->lb; t->crb = v & ~16; break;
    }
    if (r >= 4 && r != 12) cpu_break(&cpu);
}

u32 hw_read(u32 a, int size) {
    hw_touched = 1;
    if (a >= 0xDFF000 && a < 0xE00000) {
        u16 v = reg_read(a & 0x1FE);
        return size == 2 ? v : a & 1 ? v & 0xFF : v >> 8;
    }
    if (a >= 0xBF0000 && a < 0xC00000) {
        int r = a >> 8 & 15;
        /* CIA-A: A12 = 0, ungerade Adressen; CIA-B: A13 = 0, gerade Adressen */
        u8 hi = 0xFF, lo = 0xFF;
        if (!(a & 0x2000) && (size == 2 || !(a & 1))) hi = cia_read(1, r);
        if (!(a & 0x1000) && (size == 2 || a & 1)) lo = cia_read(0, r);
        if (size == 1) return a & 1 ? lo : hi;
        return hi << 8 | lo;
    }
    return 0;
}
void hw_write(u32 a, u32 v, int size) {
    hw_touched = 1;
    if (a >= 0xDFF000 && a < 0xE00000) reg_write(a & 0x1FE, size == 1 ? v << 8 | v : v, 0);
    else if (a >= 0xBF0000 && a < 0xC00000) {
        int r = a >> 8 & 15;
        if (!(a & 0x2000)) cia_write(1, r, size == 2 ? v >> 8 : v);
        if (!(a & 0x1000)) cia_write(0, r, v);
    }
}
void hw_reset(Cpu *c) {
    (void)c;
    spread_init();
    memset(custom, 0, sizeof custom);
    memset(cia, 0, sizeof cia);
    cia[1].prb = 0xFF;
    cia[0].la = cia[0].lb = cia[1].la = cia[1].lb = 0xFFFF;
    cop.run = 0;
    REG(DSKSYNC) = 0x4489;
    if (AGA) { REG(BPLCON3) = 0x0C00; REG(BPLCON4) = 0x0011; diw_high = 0; }
}

/* -- Hauptschleife ---------------------------------------------------- */
static void run_until(u64 end) {
    u64 t = slice_end;
    while (t < end) {
        u64 stop = end, n = t + cia_next();
        if (n < stop) stop = n;
        if (blit_done > t && blit_done < stop) stop = blit_done;
        if (dsk_done > t && dsk_done < stop) stop = dsk_done;
        int lvl = irq_level();
        /* Unter AmigaDOS fragen Spiele den Bildwechsel auch direkt in INTREQ ab: der Interrupt kommt erst einen Moment spaeter */
        int soon = dos_on && lvl == 3 && REG(INTREQ) & 0x20 && t < vblank_at + 60;
        if (soon) { if (vblank_at + 60 < stop) stop = vblank_at + 60; }
        else if (lvl > cpu.imask || lvl == 7) {
            u8 old = lvl;
            exception(&cpu, 24 + lvl);
            cpu.imask = old;
            t += 44;
        }
        if (stop <= t) stop = t + 1;
        slice_end = stop;
        cpu.cyc = stop - t; cpu.debt = 0;
        if (!cpu.stopped) cpu_run(&cpu);
        else cpu.cyc = 0;
        t = now();                     /* kann wegen angefangener Bloecke etwas spaeter sein */
        slice_end = t; cpu.cyc = cpu.debt = 0;
        cia_sync();
        if (blit_done && t >= blit_done) { blit_done = 0; irq_raise(6); }
        if (feed_put < feed_n) disk_feed(t);
        if (dsk_done && t >= dsk_done) { dsk_done = 0; irq_raise(1); }
        cpu.cyc = cpu.debt = 0;
    }
}
static u64 line_clock;
void amiga_state(State *s) {
    ST(s, custom); ST(s, cia); ST(s, keys); ST(s, key_held); ST(s, key_r); ST(s, key_w); ST(s, key_wait);
    ST(s, slice_end); ST(s, line_start); ST(s, line_clock); ST(s, vpos); ST(s, frame_count); ST(s, blit_done);
    for (int i = 0; i < 4; i++) { ST(s, drive[i].cyl); ST(s, drive[i].motor); ST(s, drive[i].change); }
    ST(s, dsk_armed); ST(s, dsk_pos); ST(s, dsk_synced); ST(s, dsk_done); ST(s, dsk_pos_time);
    ST(s, aud); ST(s, afrac); ST(s, lp); ST(s, palette); ST(s, spr); ST(s, cop);
    if (AGA) ST(s, diw_high);
    if (n_disks > 1) {
        int was[4];
        memcpy(was, in_drive, sizeof was);
        ST(s, in_drive);
        if (s->mode == ST_LOAD) for (int i = 0; i < 4 && i < n_disks; i++) {
            int k = in_drive[i], change = drive[i].change;
            if (k < 0 || k >= n_disks) k = was[i];
            drive_load(i, k);
            drive[i].change = change;
        }
    }
}
void amiga_state_loaded(void) {
    track_key = -1; afill = 0; feed_n = feed_put = 0; cpu_trace = 0; loading = dark = 0;
    for (int c = 0; c < 128; c++) if (key_held[c]) key_event(c, 0);     /* beim Sichern gehaltene Tasten loslassen */
}
void amiga_frame(void) {
    profile_frame();
    mods_frame();
    if (rm_wide) rm_objects_frame();
    for (vpos = 0; vpos < LINES; vpos++) {
        line_start = line_clock;
        begin_line();
        cpu.cyc = cpu.debt = 0;
        line_clock += LINE_CYC;
        run_until(line_clock);
        index_sync();
        if (rm_wide) rm_objects_poll();
    }
    vpos = 0;
    if (!raw_bits || !dens_n) if (frame_count % 10 == 0) for (int i = 0; i < 4; i++) if (drive[i].motor) cia_irq(1, 4);
    if (rm_scale && !(skipping && dark && !rm_wide)) rm_frame();
    if (dos_on) dos_picture();
    if (loading) loading--;
    dark = screen_dark() ? dark + 1 : 0;
    if (save_wait && !--save_wait) disk_flush();
    frame_count++;
    if (frame_count % 10 == 0) trace_snapshot();
}
/* Das Spiel laedt gerade, ohne dass Ton laeuft: das Fenster darf vorspulen. Ebenso, wenn es bei schwarzem Bild still rechnet (Entpacken) */
int amiga_loading(void) { return (loading && !(REG(DMACON) & 15)) || amiga_dark(); }
int amiga_dark(void) { return dark > 25; }
int amiga_tick(int most) {
    int n = 1;
    amiga_frame();
    skipping = 1;
    for (; n <= most && amiga_loading(); n++) { static i16 skip[8192][2]; audio_take(skip[0], 8192); amiga_frame(); }
    skipping = 0;
    return n;
}
void amiga_boot(void) {
    profile_reset();
    memset(&cpu, 0, sizeof cpu);
    memset(ram, 0, RAM_SIZE);
    disks_reset();
    recomp_flush();
    cpu.s = 1; cpu.imask = 7;
    hw_reset(&cpu);
    hle_boot();
}
