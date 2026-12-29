/* Kleines AmigaDOS: startet Programme von Disketten, deren Bootblock die dos.library verlangt.
 * Nachgebildet ist, was Spiele brauchen: ein Prozess, Startskript, Dateien, Listen, Ports, Interrupts. Kein ROM noetig.
 * Geschriebene Dateien landen neben den Speicherstaenden auf dem Rechner und verdecken die der Diskette. */
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <strings.h>
#include <unistd.h>
#include "dos.h"
#include "ui.h"
#include "profile.h"
#include "font.h"

#define EXEC 0x0C00u
#define ROM 0xF00000u
#define FILES 32
enum { L_EXEC, L_OLD, L_DOS, L_GFX, L_INT, L_CIAA, L_CIAB, L_MISC, LIBS };
#define T_EXIT 0x9100u            /* Ruecksprung eines Programms */
#define T_IRQ 0x9108u             /* Ruecksprung einer Interruptroutine */
#define T_IDLE 0x9118u            /* Startskript zu Ende */
#define BADDR(p) ((p) << 2)

int dos_on;
static struct {
    u32 base[LIBS], proc, cli, cur, seg, stack, stack_size, err, gap_n;
    char script[4096];
    int len, pos, rc, depth, skip, idle;
    struct { u8 used, host, mode; i32 disk; u32 header, pos, size, ext_n, ext; char path[128]; } fh[FILES];
    struct { u32 regs[15], call[20][3]; i32 n, i, bit, last; } irq[8];
    i32 n_irq;
    struct { u32 io, due; } timer[16];
    u32 icr[2][5], key_ints, vol[12];
    u32 sig_alloc, until, events, n_ev, handler[8], n_handler, soft[16], n_soft;
    u32 sprite[8], sprites, blank;               /* belegte Sprites, leeres Sprite */
    i32 mx, my, ptr_x, ptr_y, ptr_h, qual, buttons;
    u16 mouse_was;
    char con[18][50], con_in[84];
    i32 con_x, con_y, con_n, con_esc, con_wait;
} D;

void dos_state(State *s) {
    ST(s, dos_on); ST(s, D);
    if (s->mode == ST_LOAD) mouse_x = D.mouse_was, mouse_y = D.mouse_was >> 8;      /* sonst springt der Zeiger */
}

/* -- Dateisystem ------------------------------------------------------- */
typedef struct { int disk; u32 block; i32 type; u32 size; char name[32]; char key[128]; } Node;
static u32 b32(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static int block(int k, u32 n, u8 *b) { return n < 1760 && disk_sector(k, n, b); }
static int host_path(const char *key, char *out, int max) {
    char p[1000];
    state_path(1, p, sizeof p);
    char *e = strrchr(p, '/');
    int n = snprintf(e + 1, sizeof p - (e + 1 - p), "dateien");
    if (n < 0) return 0;
    mkdir_quiet(p);
    return snprintf(out, max, "%s/%s", p, key) < max;
}
/* Vom Spiel angelegte Dateien liegen nur auf dem Rechner ("<disk>_<Ordnerblock>_<name>") und bekommen eine gedachte
   Blocknummer, damit Sperren und Verzeichnislisten sie wie Diskettendateien behandeln. "<key>.weg": vom Spiel geloescht */
#define HOST_BLOCK 0x100000u
static u32 host_block(const char *key) { return HOST_BLOCK | (fnv(key, strlen(key), FNV) & 0xFFFFF); }
static i64 host_size(const char *key) {
    char p[1200];
    struct stat st;
    return host_path(key, p, sizeof p) && !stat(p, &st) ? (i64)st.st_size : -1;
}
static int host_gone(const char *key) { char k[140]; snprintf(k, sizeof k, "%s.weg", key); return host_size(k) >= 0; }
static int host_node(const char *from, Node *o) {
    char key[128];                               /* from darf in o liegen */
    snprintf(key, sizeof key, "%s", from);
    i64 size = host_size(key);
    const char *name = strchr(key, '_');
    if (size < 0 || !name || !(name = strchr(name + 1, '_'))) return 0;
    memset(o, 0, sizeof *o);
    o->disk = atoi(key); o->block = host_block(key); o->type = -3; o->size = size;
    snprintf(o->name, sizeof o->name, "%.30s", name + 1);
    snprintf(o->key, sizeof o->key, "%s", key);
    return 1;
}
/* naechste angelegte Datei des Ordners (dir) oder die mit Blocknummer want */
static u32 host_scan(int k, u32 dir, u32 want, u32 after, Node *o) {
    char p[1200], head[40];
    u32 best = 0;
    if (!host_path("", p, sizeof p)) return 0;
    snprintf(head, sizeof head, "%d_%u_", k, dir);
    DIR *d = opendir(p);
    if (!d) return 0;
    for (struct dirent *e; (e = readdir(d));) {
        int l = strlen(e->d_name);
        u32 b = host_block(e->d_name);
        if (l > 127 || (l > 4 && !strcmp(e->d_name + l - 4, ".weg"))) continue;
        if (want ? b != want : strncmp(e->d_name, head, strlen(head)) || strchr(e->d_name + strlen(head), '_') || b <= after || (best && b >= best)) continue;
        if (host_node(e->d_name, o)) best = b;
    }
    closedir(d);
    if (best && !want) host_scan(k, dir, best, 0, o);
    return best;
}
/* Spielstanddisketten gibt es hier nicht: der Name fuehrt auf einen gedachten Datentraeger, dessen Dateien auf dem Rechner liegen */
#define SAVE_DISK 11
static char save_name[32];
static int save_volume(const char *name) {
    char low[64];
    int i = 0;
    for (; name[i] && i < 63; i++) low[i] = tolower((u8)name[i]);
    low[i] = 0;
    if (disk_count() > SAVE_DISK || !(strcasecmp(name, game.save_disk) ? strstr(low, "save") != 0 : 1)) return 0;
    snprintf(save_name, sizeof save_name, "%.30s", name);
    return 1;
}
static int node_at(int k, u32 n, Node *o) {
    u8 b[512];
    if (k == SAVE_DISK && n == 880 && disk_count() <= SAVE_DISK) {
        memset(o, 0, sizeof *o);
        o->disk = k; o->block = n; o->type = 1;
        snprintf(o->name, sizeof o->name, "%s", save_name);
        return 1;
    }
    if (n >= HOST_BLOCK) return host_scan(k, 0, n, 0, o) != 0;
    if (!block(k, n, b) || b32(b) != 2) return 0;
    o->disk = k; o->block = n; o->type = (i32)b32(b + 0x1FC); o->size = b32(b + 0x144);
    int l = b[0x1B0] > 30 ? 30 : b[0x1B0];
    memcpy(o->name, b + 0x1B1, l); o->name[l] = 0;
    return 1;
}
static int child(const Node *dir, const char *name, Node *o) {
    u8 b[512];
    u32 h = strlen(name);
    for (const char *p = name; *p; p++) h = (h * 13 + toupper((u8)*p)) & 0x7FF;
    if (dir->type < 0 || !block(dir->disk, dir->block, b)) return 0;
    u32 n = b32(b + 24 + h % 72 * 4);
    for (int i = 0; n && i < 1760; i++) {
        if (!node_at(dir->disk, n, o) || !block(dir->disk, n, b)) return 0;
        if (!strcasecmp(o->name, name)) return 1;
        n = b32(b + 0x1F0);
    }
    return 0;
}
static void lock_node(u32 lock, Node *o) {
    u32 p = BADDR(lock);
    if (!p || !node_at(R32(p + 12), R32(p + 4), o)) node_at(0, 880, o);
    char key[40];
    snprintf(key, sizeof key, "%d_%u", o->disk, o->block);
    if (o->type < 0 && o->block < HOST_BLOCK && host_size(key) >= 0) o->size = host_size(key);
}
/* Pfad aufloesen. key benennt die Datei eindeutig fuer die Ablage auf dem Rechner, auch wenn sie noch nicht existiert.
 * Liefert 1 gefunden, 0 fehlt (Fehler in D.err) */
static int resolve_at(const char *path, u32 cur, Node *o) {
    Node at;
    char buf[256], *p = buf, *colon;
    snprintf(buf, sizeof buf, "%s", path);
    lock_node(cur, &at);
    memset(o, 0, sizeof *o);
    if ((colon = strchr(buf, ':'))) {
        *colon = 0; p = colon + 1;
        int k = -1;
        static const char *dirs[] = {"s", "c", "l", "libs", "devs", "fonts"};
        if (!*buf) k = at.disk;
        else if (!strcasecmp(buf, "sys")) k = 0;
        else if (!strncasecmp(buf, "df", 2) && buf[2] >= '0' && buf[2] <= '3' && !buf[3]) k = disk_in_drive(buf[2] - '0');
        if (k < 0) for (int i = 0; i < disk_count(); i++) { Node r; if (node_at(i, 880, &r) && !strcasecmp(r.name, buf)) { k = i; break; } }
        if (k < 0 && save_volume(buf)) k = SAVE_DISK;
        if (k >= 0) { if (!node_at(k, 880, &at)) { D.err = 225; return 0; } }
        else {
            int i = 0;
            while (i < 6 && strcasecmp(buf, dirs[i])) i++;
            node_at(0, 880, &at);
            if (i < 6) { Node d; if (child(&at, dirs[i], &d)) at = d; }
            else if (strcasecmp(buf, "ram") && strcasecmp(buf, "t")) { D.err = 218; return 0; }
        }
    }
    int ok = 1;
    snprintf(o->key, sizeof o->key, "%d_%u", at.disk, at.block);
    while (*p) {
        char *e = strchr(p, '/'), name[108];
        int n = e ? (int)(e - p) : (int)strlen(p);
        if (n > 107) n = 107;
        memcpy(name, p, n); name[n] = 0;
        p += e ? n + 1 : (int)strlen(p);
        if (!n) {                                /* "/" am Anfang: ein Verzeichnis hoeher */
            u8 b[512];
            if (ok && block(at.disk, at.block, b) && b32(b + 0x1F4)) node_at(at.disk, b32(b + 0x1F4), &at);
        } else {
            Node d;
            if (ok && child(&at, name, &d)) at = d; else ok = 0;
        }
        if (ok) snprintf(o->key, sizeof o->key, "%d_%u", at.disk, at.block);
        else {
            int l = strlen(o->key);
            snprintf(o->key + l, sizeof o->key - l, "_");
            for (int i = 0; name[i] && ++l < (int)sizeof o->key - 1; i++) o->key[l] = isalnum((u8)name[i]) || name[i] == '.' ? tolower((u8)name[i]) : '-', o->key[l + 1] = 0;
        }
    }
    if (!ok) { if (host_node(o->key, o)) return 1; D.err = 205; return 0; }
    if (at.type < 0) {
        if (host_gone(o->key)) { D.err = 205; return 0; }
        i64 size = host_size(o->key);
        if (size >= 0) at.size = size;
    }
    char key[128];
    memcpy(key, o->key, sizeof key);
    *o = at;
    memcpy(o->key, key, sizeof key);
    return 1;
}
/* Alle Disketten liegen gleichzeitig ein. Programme, die das merken, halten sich fuer auf
   Festplatte installiert und nennen keine Diskette mehr: dann ueberall suchen */
static int resolve(const char *path, u32 cur, Node *o) {
    if (resolve_at(path, cur, o)) return 1;
    if (!*path || strchr(path, ':') || disk_count() < 2) return 0;
    Node miss = *o, r, hit;
    int err = D.err;
    char full[300];
    for (int i = 0; i < disk_count(); i++) {
        if (!node_at(i, 880, &r)) continue;
        snprintf(full, sizeof full, "%s:%s", r.name, path);
        if (resolve_at(full, cur, &hit)) { *o = hit; return 1; }
    }
    *o = miss; D.err = err;
    return 0;
}
static u32 file_read(int i, u8 *dst, u32 len) {
    u32 done = 0;
    if (D.fh[i].host) {
        char p[1200];
        FILE *f = host_path(D.fh[i].path, p, sizeof p) ? fopen(p, "rb") : 0;
        if (!f) return 0;
        fseek(f, D.fh[i].pos, SEEK_SET);
        done = fread(dst, 1, len, f);
        fclose(f);
        D.fh[i].pos += done;
        return done;
    }
    u8 b[512], h[512];
    u32 have = ~0u;
    int ofs = block(D.fh[i].disk, 0, b) && !(b[3] & 1), per = ofs ? 488 : 512;
    while (done < len && D.fh[i].pos < D.fh[i].size) {
        u32 n = D.fh[i].pos / per, in = D.fh[i].pos % per, part = per - in, e = n / 72;
        if (part > len - done) part = len - done;
        if (part > D.fh[i].size - D.fh[i].pos) part = D.fh[i].size - D.fh[i].pos;
        if (e < D.fh[i].ext_n || !D.fh[i].ext) { D.fh[i].ext = D.fh[i].header; D.fh[i].ext_n = 0; }
        while (D.fh[i].ext_n < e) {
            if (!block(D.fh[i].disk, D.fh[i].ext, h) || !(D.fh[i].ext = b32(h + 0x1F8))) return done;
            D.fh[i].ext_n++;
        }
        if (have != D.fh[i].ext) { if (!block(D.fh[i].disk, D.fh[i].ext, h)) return done; have = D.fh[i].ext; }
        if (!block(D.fh[i].disk, b32(h + 0x134 - n % 72 * 4), b)) return done;
        memcpy(dst + done, b + (ofs ? 24 : 0) + in, part);
        done += part; D.fh[i].pos += part;
    }
    return done;
}
static int open_file(const char *name, u32 cur, int fresh) {
    int i = 0;
    while (i < FILES && D.fh[i].used) i++;
    if (i == FILES) { D.err = 103; return -1; }
    memset(&D.fh[i], 0, sizeof D.fh[i]);
    if (!strncasecmp(name, "con:", 4) || !strncasecmp(name, "raw:", 4) || !strncasecmp(name, "nil:", 4) || *name == '*') {
        D.fh[i].used = 2;
        return i;
    }
    Node n;
    char p[1200];
    int ok = resolve(name, cur, &n);
    if (!n.key[0]) return -1;
    if (!host_path(n.key, p, sizeof p)) return -1;
    if (fresh) {
        FILE *f = fopen(p, "wb");
        if (!f) { D.err = 214; return -1; }
        fclose(f);
        char gone[1210];
        snprintf(gone, sizeof gone, "%s.weg", p);
        remove(gone);
    }
    FILE *f = fopen(p, "rb");
    if (f) {
        fseek(f, 0, SEEK_END); D.fh[i].size = ftell(f); fclose(f);
        D.fh[i].host = 1;
    } else if (!ok) return -1;
    else if (n.type > 0) { D.err = 212; return -1; }
    else { D.fh[i].disk = n.disk; D.fh[i].header = n.block; D.fh[i].size = n.size; }
    snprintf(D.fh[i].path, sizeof D.fh[i].path, "%s", n.key);
    D.fh[i].used = 1;
    return i;
}
static void con_put(char ch);
/* Antwort in ein wartendes Textfenster tippen */
int dos_type(const char *text) {
    if (!dos_on || !D.con_wait || D.con_n) return 0;
    for (; *text; text++) if (D.con_n < 80) { con_put(*text); D.con_in[D.con_n++] = *text; }
    con_put('\n'); D.con_in[D.con_n++] = '\n';
    return 1;
}
static u32 file_write(int i, const u8 *src, u32 len) {
    char p[1200];
    if (!host_path(D.fh[i].path, p, sizeof p)) return ~0u;
    if (!D.fh[i].host) {                         /* Datei der Diskette wird geaendert: erst vollstaendig uebernehmen */
        u8 *all = malloc(D.fh[i].size + 1);
        u32 pos = D.fh[i].pos;
        D.fh[i].pos = 0;
        u32 n = file_read(i, all, D.fh[i].size);
        FILE *f = fopen(p, "wb");
        if (f) { fwrite(all, 1, n, f); fclose(f); }
        free(all);
        D.fh[i].host = 1; D.fh[i].pos = pos;
    }
    FILE *f = fopen(p, "r+b");
    if (!f) { D.err = 214; return ~0u; }
    fseek(f, D.fh[i].pos, SEEK_SET);
    u32 n = fwrite(src, 1, len, f);
    fclose(f);
    D.fh[i].pos += n;
    if (D.fh[i].pos > D.fh[i].size) D.fh[i].size = D.fh[i].pos;
    return n;
}

/* -- Speicher und Listen ----------------------------------------------- */
static u32 get(u32 size, u32 type) {
    u32 a = gap_alloc(size, type);
    if (a) { memset(ram + a, 0, size); recomp_flush(); }
    return a;
}
static void str_at(u32 a, char *out, int max) { int i = 0; while (i < max - 1 && (out[i] = R8(a + i))) i++; out[i] = 0; }
static void new_list(u32 l) { W32(l, l + 4); W32(l + 4, 0); W32(l + 8, l); }
static void insert(u32 pred, u32 node) {
    u32 succ = R32(pred);
    W32(node, succ); W32(node + 4, pred); W32(succ + 4, node); W32(pred, node);
}
static void unlink_node(u32 node) { u32 s = R32(node), p = R32(node + 4); W32(p, s); W32(s + 4, p); }
static u32 first_of(u32 l) { u32 n = R32(l); return n && R32(n) ? n : 0; }
static void enqueue(u32 l, u32 node) {
    u32 at = l;
    for (u32 n = R32(l); R32(n) && (i8)R8(n + 9) >= (i8)R8(node + 9); n = R32(n)) at = n;
    insert(at, node);
}
static u32 find_name(u32 l, const char *name) {
    char b[64];
    for (u32 n = R32(l); n && R32(n); n = R32(n)) if (R32(n + 10)) { str_at(R32(n + 10), b, sizeof b); if (!strcmp(b, name)) return n; }
    return 0;
}
static void signal_task(u32 mask) { W32(D.proc + 0x1A, R32(D.proc + 0x1A) | mask); }
static void put_msg(u32 port, u32 msg) {
    W8(msg + 8, 5);
    insert(R32(port + 0x1C), msg);
    if (!(R8(port + 14) & 3)) signal_task(1u << (R8(port + 15) & 31));
}
static void reply(u32 msg) { u32 p = R32(msg + 14); if (p) { put_msg(p, msg); W8(msg + 8, 7); } }

/* -- Programme laden --------------------------------------------------- */
static u32 load_seg(const char *name, u32 cur) {
    int f = open_file(name, cur, 0);
    if (f < 0 || D.fh[f].used != 1) return 0;
    u32 size = D.fh[f].size, first = 0, n = 0;
    u8 *b = calloc(size + 16, 1), *p = b, *end = b + size;
    u32 hunk[256], len[256];
    file_read(f, b, size); D.fh[f].used = 0;
#define NEXT (p + 4 <= end ? (p += 4, b32(p - 4)) : 0)
    if (NEXT != 0x3F3) goto bad;
    for (u32 l; (l = NEXT);) p += l * 4;
    n = NEXT; first = NEXT; NEXT;
    if (!n || n > 256 || first) { n = 0; goto bad; }
    for (u32 i = 0; i < n; i++) hunk[i] = 0;
    for (u32 i = 0; i < n; i++) {
        u32 s = NEXT, type = s >> 30 == 1 ? 2 : s >> 30 == 2 ? 4 : 0;
        if (s >> 30 == 3) NEXT;
        len[i] = (s & 0x3FFFFFFF) * 4;
        hunk[i] = get(len[i] + 8, type);
        if (!hunk[i]) { D.err = 103; goto bad; }
        W32(hunk[i], len[i] + 8);
    }
    for (u32 i = 0; i < n; i++) W32(hunk[i] + 4, i + 1 < n ? (hunk[i + 1] + 4) >> 2 : 0);
    for (u32 i = 0, l; i < n && p < end;) {
        u32 at = hunk[i] + 8;
        switch (NEXT & 0x3FFFFFFF) {
        case 0x3E9: case 0x3EA:
            l = NEXT * 4;
            if (l > len[i] || p + l > end) goto bad;
            memcpy(ram + at, p, l); p += l; break;
        case 0x3EB: NEXT; break;
        case 0x3EC:
            while ((l = NEXT)) { u32 t = NEXT; if (t >= n) goto bad; while (l--) { u32 o = NEXT; if (o + 4 > len[i]) goto bad; W32(at + o, R32(at + o) + hunk[t] + 8); } }
            break;
        case 0x3F7: case 0x3FC: {
            u8 *s = p;
            while ((l = p[0] << 8 | p[1])) {
                u32 t = p[2] << 8 | p[3];
                p += 4;
                if (t >= n || p + l * 2 > end) goto bad;
                while (l--) { u32 o = p[0] << 8 | p[1]; p += 2; if (o + 4 > len[i]) goto bad; W32(at + o, R32(at + o) + hunk[t] + 8); }
            }
            p += 2; if ((p - s) & 2) p += 2;
            break; }
        case 0x3F0: while ((l = NEXT)) p += (l & 0xFFFFFF) * 4 + 4; break;
        case 0x3F1: l = NEXT; p += l * 4; break;
        case 0x3F2: i++; break;
        default: goto bad;
        }
    }
    free(b);
    recomp_flush();
    if (verbose) for (u32 i = 0; i < n; i++) fprintf(stderr, "[dos] %s Hunk %u: %x, %x Bytes\n", name, i, hunk[i] + 8, len[i]);
    return (hunk[0] + 4) >> 2;
bad:
    for (u32 i = 0; i < n; i++) if (hunk[i]) gap_free(hunk[i], len[i] + 8);
    free(b);
    D.err = D.err ? D.err : 121;
    return 0;
}
static void unload_seg(u32 seg) {
    while (seg) { u32 a = BADDR(seg) - 4, next = R32(a + 4); gap_free(a, R32(a)); seg = next; }
}
static void bstr(u32 a, const char *s) { int n = strlen(s); W8(a, n); for (int i = 0; i <= n; i++) W8(a + 1 + i, s[i]); }

/* -- Startskript ------------------------------------------------------- */
static int start(Cpu *c, const char *name, const char *args) {
    char path[160];
    D.err = 0;
    u32 seg = load_seg(name, D.cur);
    if (!seg && !strpbrk(name, ":/")) { snprintf(path, sizeof path, "c:%s", name); seg = load_seg(path, D.cur); }
    if (!seg) return 0;
    if (verbose) fprintf(stderr, "[dos] starte %s %s\n", name, args);
    D.seg = seg; D.stack_size = 16384; D.stack = get(D.stack_size, 0);
    u32 a = get(512, 0);
    int n = snprintf(path, sizeof path, "%s\n", args);
    for (int i = 0; i <= n; i++) W8(a + i, path[i]);
    bstr(a + 256, name);
    W32(D.cli + 0x10, (a + 256) >> 2); W32(D.cli + 0x3C, seg); W32(D.cli + 0x34, D.stack_size / 4);
    W32(D.proc + 0x3A, D.stack); W32(D.proc + 0x3E, D.stack + D.stack_size); W32(D.proc + 0x84, D.stack_size);
    memset(c->d, 0, sizeof c->d); memset(c->a, 0, sizeof c->a - 4);
    u32 sp = D.stack + D.stack_size - 8;
    W32(sp + 4, D.stack_size); W32(sp, ROM + T_EXIT);
    if (c->s) { c->usp = sp; set_sr(c, 0); }
    c->a[7] = sp; c->a[0] = a; c->d[0] = n;
    c->a[6] = D.base[L_DOS];
    c->pc = BADDR(seg) + 4;
    return 1;
}
static int is(const char *a, const char *b) { return !strcasecmp(a, b); }
static void next_command(Cpu *c) {
    while (D.pos < D.len) {
        char line[256], word[128];
        int n = 0, q = 0;
        while (D.pos < D.len && D.script[D.pos] != '\n') { if (n < 255) line[n++] = D.script[D.pos]; D.pos++; }
        D.pos++;
        line[n] = 0;
        for (int i = 0; i < n; i++) { if (line[i] == '"') q ^= 1; if (line[i] == ';' && !q) line[i] = 0; if (line[i] == '\r' || line[i] == '\t') line[i] = ' '; }
        char *p = line, *w = word;
        while (*p == ' ') p++;
        if (*p == '"') { p++; while (*p && *p != '"' && w < word + 127) *w++ = *p++; if (*p) p++; }
        else while (*p && *p != ' ' && *p != '>' && w < word + 127) *w++ = *p++;
        *w = 0;
        while (*p == ' ') p++;
        if (*p == '>') { while (*p && *p != ' ') p++; while (*p == ' ') p++; }
        if (!*word) continue;
        if (is(word, "endif")) { if (D.depth) D.depth--; if (D.skip > D.depth) D.skip = 0; continue; }
        if (is(word, "else")) { if (D.skip == D.depth) D.skip = 0; else if (!D.skip) D.skip = D.depth; continue; }
        if (is(word, "if")) {
            D.depth++;
            if (D.skip) continue;
            int no = 0, yes = 0;
            char *t = strtok(p, " ");
            if (t && is(t, "not")) { no = 1; t = strtok(0, " "); }
            if (t && is(t, "warn")) yes = D.rc >= 5;
            else if (t && is(t, "error")) yes = D.rc >= 10;
            else if (t && is(t, "fail")) yes = D.rc >= 20;
            else if (t && is(t, "exists")) { Node x; t = strtok(0, " "); yes = t && resolve(t, D.cur, &x); }
            if (yes == no) D.skip = D.depth;
            continue;
        }
        if (D.skip) continue;
        if (is(word, "run")) { char *t = strtok(p, " "); if (!t) continue; snprintf(word, sizeof word, "%s", t); p = strtok(0, ""); if (!p) p = ""; }
        if (is(word, "ask")) { D.rc = 5; continue; }              /* Rueckfragen des Startskripts: ja */
        static const char *skip[] = {"echo", "endcli", "loadwb", "mount", "setpatch", "setmap", "failat", "stack", "path", "wait",
            "assign", "addbuffers", "binddrivers", "setclock", "resident", "makedir", "copy", "prompt", "fastmemfirst", "newcli", "quit", "endskip", "date", "type", "delete"};
        int known = 0;
        for (u32 i = 0; i < sizeof skip / sizeof *skip; i++) known |= is(word, skip[i]);
        if (known) continue;
        if (is(word, "cd")) { Node x; if (resolve(p, D.cur, &x)) { u32 l = get(24, 0); W32(l + 4, x.block); W32(l + 12, x.disk); W32(l + 16, D.vol[x.disk] >> 2); D.cur = l >> 2; W32(D.proc + 0x98, D.cur); } continue; }
        if (is(word, "execute")) {
            int f = open_file(strtok(p, " ") ? p : "", D.cur, 0);
            if (f >= 0) { D.len = file_read(f, (u8 *)D.script, sizeof D.script); D.pos = 0; D.fh[f].used = 0; }
            continue;
        }
        if (start(c, word, p)) return;
        fprintf(stderr, "Startskript: %s laesst sich nicht starten (Fehler %d)\n", word, D.err);
        D.rc = 20;
    }
    fprintf(stderr, "Startskript beendet, Bild %d\n", frame_count);
    D.idle = 1; c->pc = ROM + T_IDLE; c->stopped = 1; c->cyc = 0; c->imask = 0;
}
static void finish(Cpu *c, u32 rc) {
    if (verbose) fprintf(stderr, "[dos] Programm beendet, Rueckgabewert %d, Bild %d\n", (int)rc, frame_count);
    D.rc = rc;
    unload_seg(D.seg); gap_free(D.stack, D.stack_size);
    next_command(c);
}

static void library(int k, u32 pos, const char *name, int version) {
    u32 a = get(1040 + pos + 32, 0) + 1040, s = a + pos;
    D.base[k] = a;
    for (int i = 1; i <= 170; i++) { W16(a - i * 6, 0x4EF9); W32(a - i * 6 + 2, ROM + k * 0x1000 + i * 8); }
    for (int i = 0; name[i]; i++) W8(s + i, name[i]);
    W8(a + 8, 9); W32(a + 10, s); W16(a + 16, 1020); W16(a + 18, pos); W16(a + 20, version); W16(a + 32, 1);
}
/* Der Bootblock hat die dos.library gefunden und springt sie an */
void dos_boot(Cpu *c) {
    static const char *names[] = {"dos.library", "graphics.library", "intuition.library", "ciaa.resource", "ciab.resource", "andere"};
    static const int size[] = {0x40, 0x200, 0x100, 0x40, 0x40, 0x100};
    memset(&D, 0, sizeof D);
    dos_on = 1;
    D.base[L_EXEC] = EXEC;
    for (int k = L_DOS; k <= L_MISC; k++) library(k, size[k - L_DOS], names[k - L_DOS], 34);
    u32 g = D.base[L_GFX];
    /* Wie im echten System: COP1 springt nur weiter, der Bildinterrupt haengt GfxBase->LOFlist als COP2 ein */
    hle_copper(0x430);
    hw_write(0xDFF084, 0, 2); hw_write(0xDFF086, 0x430, 2);
    W32(g + 0x32, 0x430); W32(g + 0x36, 0x430); W16(g + 0xCE, 4); W16(g + 0xD4, 625); W16(g + 0xD8, 256); W16(g + 0xDA, 640);
    static const u16 lists[] = {0x142, 0x150, 0x15E, 0x16C, 0x17A, 0x188, 0x196, 0x1A4};
    for (int i = 0; i < 8; i++) new_list(EXEC + lists[i]);
    for (int k = L_DOS; k <= L_INT; k++) insert(R32(EXEC + 0x17A + 8), D.base[k]);
    W8(EXEC + 0x126, 0xFF); W8(EXEC + 0x127, 0xFF);
    W32(EXEC + 0x36, EXEC); W32(EXEC + 0x3E, 0x80000); W32(EXEC + 0x4E, 0);
    for (int k = 0; k < disk_count() && k < 12; k++) {       /* Datentraegerliste */
        Node r;
        if (!node_at(k, 880, &r)) continue;
        u32 v = get(0x2C + 40, 0);
        bstr(v + 0x2C, r.name); W32(v + 4, 2); W32(v + 0x28, (v + 0x2C) >> 2); W32(v + 0x20, 0x444F5300);
        D.vol[k] = v;
    }
    if (*game.save_disk && disk_count() <= SAVE_DISK) {
        u32 v = get(0x2C + 40, 0);
        save_volume(game.save_disk);
        bstr(v + 0x2C, save_name); W32(v + 4, 2); W32(v + 0x28, (v + 0x2C) >> 2); W32(v + 0x20, 0x444F5300);
        D.vol[SAVE_DISK] = v;
    }
    D.events = get(16 * 24, 0); D.blank = get(16, 2);
    u32 cop1 = get(80, 2);                       /* Startliste: Sprites leeren, dann zur Liste der Anzeige */
    for (int i = 0; i < 8; i++) { W32(cop1 + i * 8, (0x120u + i * 4) << 16 | D.blank >> 16); W32(cop1 + i * 8 + 4, (0x122u + i * 4) << 16 | (D.blank & 0xFFFF)); }
    W32(cop1 + 64, 0x008A0000); W32(cop1 + 68, 0xFFFFFFFE);
    W32(D.base[L_GFX] + 0x26, cop1);
    hw_write(0xDFF080, cop1 >> 16, 2); hw_write(0xDFF082, cop1, 2);
    D.proc = get(0x100, 0); D.cli = get(0x40, 0);
    W8(D.proc + 8, 13); W8(D.proc + 15, 2);
    u32 nm = get(16, 0);
    memcpy(ram + nm, "Initial CLI", 12); W32(D.proc + 10, nm);
    W32(D.proc + 0x12, 0xFFFF); D.sig_alloc = 0xFFFF;
    new_list(D.proc + 0x4A); new_list(D.proc + 0x5C + 20);
    W8(D.proc + 0x5C + 8, 4); W8(D.proc + 0x5C + 15, 8); W32(D.proc + 0x5C + 16, D.proc);
    W32(D.proc + 0xAC, D.cli >> 2); W32(EXEC + 0x114, D.proc);
    u32 lock = get(24, 0);
    W32(lock + 4, 880); W32(lock + 8, ~1u); W32(lock + 16, D.vol[0] >> 2);
    D.cur = lock >> 2; W32(D.proc + 0x98, D.cur);
    for (int i = 0; i < 2; i++) {                /* Ein- und Ausgabe des Kommandofensters */
        int f = open_file("*", 0, 0);
        u32 h = get(48, 0);
        W32(h + 0x24, f + 1); W32(D.proc + 0x9C + i * 4, h >> 2); W32(D.cli + 0x1C + i * 12, h >> 2);
    }
    int f = open_file("s:startup-sequence", 0, 0);
    if (f >= 0) { D.len = file_read(f, (u8 *)D.script, sizeof D.script); D.fh[f].used = 0; }
    hw_write(0xDFF09A, 0xC000 | 0x2008 | 0x20, 2);
    hw_write(0xBFED01, 0x88, 1);
    c->imask = 0;
    next_command(c);
}

/* -- Interrupts -------------------------------------------------------- */
static void irq_step(Cpu *c) {
    int k = D.n_irq - 1;
    u32 *r = D.irq[k].regs;
    if (D.irq[k].i < D.irq[k].n) {
        u32 *q = D.irq[k].call[D.irq[k].i++];
        c->a[7] -= 4; W32(c->a[7], ROM + T_IRQ);
        c->d[0] = 0; c->d[1] = 1u << D.irq[k].bit; c->a[0] = q[2] ? q[2] : 0xDFF000; c->a[1] = q[1]; c->a[5] = q[0]; c->a[6] = EXEC;
        c->pc = q[0];
        return;
    }
    if (D.irq[k].last) hw_write(0xDFF09C, 1u << D.irq[k].bit, 2);
    memcpy(c->d, r, 32); memcpy(c->a, r + 8, 28);
    D.n_irq--;
    do_rte(c);
}
static void icr_calls(int n, int k) {
    u8 v = hw_read(n ? 0xBFDD00 : 0xBFED01, 1);
    if (!n && v & 8) {
        u8 raw = hw_read(0xBFEC01, 1);
        hw_write(0xBFEE01, hw_read(0xBFEE01, 1) | 0x40, 1);
        if (!D.icr[0][3]) hw_write(0xBFEE01, hw_read(0xBFEE01, 1) & ~0x40, 1);
        raw = ~raw; raw = raw >> 1 | raw << 7;
        dos_key(raw);
    }
    for (int i = 0; i < 5; i++) if (v >> i & 1 && D.icr[n][i]) {
        D.irq[k].call[D.irq[k].n][0] = R32(D.icr[n][i] + 18);
        D.irq[k].call[D.irq[k].n++][1] = R32(D.icr[n][i] + 14);
    }
}
int dos_interrupt(Cpu *c, int level) {
    static const u8 from[8] = {0, 0, 3, 4, 7, 11, 13, 14}, to[8] = {0, 2, 3, 6, 10, 12, 13, 14};
    u16 on = hw_read(0xDFF01C, 2) & hw_read(0xDFF01E, 2);
    int bit = to[level];
    while (bit >= from[level] && !(on >> bit & 1)) bit--;
    if (bit < from[level] || D.n_irq == 8) { do_rte(c); return 1; }
    int k = D.n_irq++;
    memcpy(D.irq[k].regs, c->d, 32); memcpy(D.irq[k].regs + 8, c->a, 28);
    memset(D.irq[k].call, 0, sizeof D.irq[k].call);
    D.irq[k].n = D.irq[k].i = 0; D.irq[k].bit = bit; D.irq[k].last = 1;
    u32 v = EXEC + 0x54 + bit * 12;
    if (R32(v + 4)) { D.irq[k].call[0][0] = R32(v + 4); D.irq[k].call[0][1] = R32(v); D.irq[k].n = 1; D.irq[k].last = 0; }
    else {
        if (bit == 5) dos_frame();
        if (bit == 3 || bit == 13) icr_calls(bit == 13, k);
        if (bit == 2) {                          /* Cause: vorgemerkte Software-Interrupts */
            hw_write(0xDFF09C, 4, 2);
            D.irq[k].last = 0;
            for (u32 i = 0; i < D.n_soft; i++) { u32 *q = D.irq[k].call[D.irq[k].n++]; q[0] = R32(D.soft[i] + 18); q[1] = R32(D.soft[i] + 14); W8(D.soft[i] + 8, 2); }
            D.n_soft = 0;
        }
        for (u32 s = R32(v + 8) ? R32(R32(v + 8)) : 0; s && R32(s) && D.irq[k].n < 20; s = R32(s)) {
            D.irq[k].call[D.irq[k].n][0] = R32(s + 18); D.irq[k].call[D.irq[k].n++][1] = R32(s + 14);
        }
        if (bit == 5 && D.n_ev) {                /* gesammelte Eingaben an die Handler der input.device */
            for (u32 i = 0; i < D.n_ev; i++) W32(D.events + i * 24, i + 1 < D.n_ev ? D.events + (i + 1) * 24 : 0);
            for (u32 i = 0; i < D.n_handler && D.irq[k].n < 20; i++) {
                u32 *q = D.irq[k].call[D.irq[k].n++];
                q[0] = R32(D.handler[i] + 18); q[1] = R32(D.handler[i] + 14); q[2] = D.events;
            }
            D.n_ev = 0;
        }
    }
    irq_step(c);
    return 1;
}
/* Textfenster: erscheint, solange ein Programm auf eine Eingabe wartet */
#define CON_W 50
#define CON_H 18
#define FONT_AT(i) (font_bits[(i) / 2] >> ((i) & 1 ? 0 : 4) & 15)
static void event(int class, int code, int x, int y);
static void mouse_poll(void);
static int wait_frames(Cpu *c, u32 id, int n);
static void con_put(char ch) {
    if (D.con_esc) { if (isalpha((u8)ch)) D.con_esc = 0; return; }
    if (ch == 27 || ch == (char)0x9B) { D.con_esc = 1; return; }
    if (ch == 8) { if (D.con_x) D.con[D.con_y][--D.con_x] = 0; return; }
    if (ch >= 32 && D.con_x < CON_W) D.con[D.con_y][D.con_x++] = ch;
    if (ch == '\n') { D.con_x = 0; if (++D.con_y == CON_H) { memmove(D.con[0], D.con[1], sizeof D.con - sizeof D.con[0]); D.con_y--; } memset(D.con[D.con_y], 0, sizeof D.con[0]); }
}
void dos_picture(void) {
    if (!D.con_wait) return;
    for (int y = 0; y < FB_H; y++) for (int x = 0; x < FB_W; x++) framebuffer[y][x] = 0x0055AA;
    for (int l = 0; l < CON_H; l++) for (int i = 0; i <= CON_W; i++) {
        int ch = l == D.con_y && i == D.con_x ? '_' : i < CON_W ? (u8)D.con[l][i] : 0, k = 0;
        while (k < FONT_N && font_chars[k] != ch) k++;
        if (!ch || k == FONT_N) continue;
        for (int y = 0; y < FONT_H; y += 2) for (int x = 0; x < FONT_W; x++) {
            int at = (k * FONT_H + y) * FONT_W + x;
            if (FONT_AT(at) > 7) framebuffer[16 + l * 14 + y / 2][24 + i * FONT_W + x] = 0xFFFFFF;
        }
    }
}
static char ascii(int raw) {
    static const char low[] = "`1234567890-=\\" "\000" "0" "qwertyuiop[]" "\000" "123" "asdfghjkl;'" "\000\000" "456"
        "\000" "zxcvbnm,./" "\000" ".789" " \010\t\n\n\033\177";
    return raw < (int)sizeof low - 1 ? low[raw] : 0;
}
void dos_key(int raw) {
    static const u16 q[8] = {1, 2, 4, 8, 0x10, 0x20, 0x40, 0x80};
    int key = raw & 127, bit = key >= 0x60 && key < 0x68 ? q[key - 0x60] : 0;
    char ch = raw & 0x80 ? 0 : ascii(raw);
    if (bit) D.qual = raw & 0x80 ? D.qual & ~bit : D.qual | bit;
    event(1, raw, 0, 0);
    if (!D.con_wait || !ch) return;
    if (ch == 8 ? D.con_n > 0 : D.con_n < 80) { con_put(ch); if (ch == 8) D.con_n--; else D.con_in[D.con_n++] = ch; }
}
static void io_done(u32 io, u32 err) { W8(io + 31, err); if (!(R8(io + 30) & 1)) reply(io); }
void dos_frame(void) {
    u32 cop = R32(D.base[L_GFX] + 0x32);
    hw_write(0xDFF084, cop >> 16, 2); hw_write(0xDFF086, cop, 2);
    mouse_poll();
    if (D.n_handler) event(6, 0, 0, 0);
    for (int i = 0; i < 16; i++) if (D.timer[i].io && (i32)(frame_count - D.timer[i].due) >= 0) { u32 io = D.timer[i].io; D.timer[i].io = 0; W8(io + 30, R8(io + 30) & ~1); io_done(io, 0); }
}
/* Ruecksprungstellen im ROM-Bereich */
int dos_trap(Cpu *c, u32 id) {
    if (id == T_EXIT) { finish(c, c->d[0]); return 1; }
    if (id == T_IDLE) { c->stopped = 1; c->debt += c->cyc; c->cyc = 0; return 1; }
    if (id == T_IRQ) { irq_step(c); return 1; }
    return 0;
}

/* -- Geraete ----------------------------------------------------------- */
enum { DEV_NONE, DEV_DISK, DEV_TIMER, DEV_INPUT, DEV_CONSOLE, DEV_OTHER };
static u32 open_device(const char *name, u32 unit, u32 io) {
    int d = !strcmp(name, "trackdisk.device") ? DEV_DISK : !strcmp(name, "timer.device") ? DEV_TIMER : !strcmp(name, "input.device") ? DEV_INPUT : !strcmp(name, "console.device") ? DEV_CONSOLE : DEV_OTHER;
    W32(io + 0x14, D.base[L_MISC]); W32(io + 0x18, d << 8 | (unit & 15)); W8(io + 31, 0);
    if (d == DEV_DISK && (int)unit >= (disk_count() > 4 ? 4 : disk_count())) { W32(io + 0x14, ~0u); W8(io + 31, 0xFF); return ~0u; }
    if (d == DEV_OTHER) {
        fprintf(stderr, "Geraet %s nur als Attrappe\n", name);
        if (!strcmp(name, "narrator.device") || !strcmp(name, "printer.device") || !strcmp(name, "serial.device") || !strcmp(name, "parallel.device")) { W8(io + 31, 0xFF); return ~0u; }
    }
    return 0;
}
static void place_pointer(void);
static u32 begin_io(u32 io, int quick) {
    u32 unit = R32(io + 0x18), cmd = R16(io + 0x1C) & 0x7FFF, len = R32(io + 0x24), dst = R32(io + 0x28) & 0xFFFFFF, off = R32(io + 0x2C), err = 0;
    W8(io + 31, 0);
    if (!quick) W8(io + 30, R8(io + 30) & ~1);
    if (unit >> 8 == DEV_DISK) {
        W32(io + 0x20, 0);
        if (cmd == 2) {
            if (verbose) fprintf(stderr, "[dos] trackdisk %u: %x Bytes ab %x nach %x\n", unit & 15, len, off, dst);
            if (dst + len > RAM_SIZE || !disk_read(unit & 15, off, ram + dst, len)) err = 20;
            else W32(io + 0x20, len);
            recomp_flush();
        } else if (cmd == 3 || cmd == 11) {
            if (dst + len > RAM_SIZE || !disk_write(unit & 15, off, ram + dst, len)) err = 20;
            else W32(io + 0x20, len);
        }
        else if (cmd == 13) W32(io + 0x20, 1);              /* Wechselzaehler */
    } else if (unit >> 8 == DEV_TIMER) {
        if (cmd == 9) {
            u32 f = R32(io + 0x20) * 50 + (R32(io + 0x24) + 19999) / 20000;
            for (int i = 0; i < 16; i++) if (!D.timer[i].io) { D.timer[i].io = io; D.timer[i].due = frame_count + (f ? f : 1); W8(io + 8, 5); return ~0u; }
        } else if (cmd == 10) { W32(io + 0x20, frame_count / 50); W32(io + 0x24, frame_count % 50 * 20000); }
    } else if (unit >> 8 == DEV_INPUT) {
        if (cmd == 9 && D.n_handler < 8) {       /* Handler nach Rang einreihen */
            u32 h = dst; int i = D.n_handler++;
            while (i && (i8)R8(D.handler[i - 1] + 9) < (i8)R8(h + 9)) { D.handler[i] = D.handler[i - 1]; i--; }
            D.handler[i] = h;
        } else if (cmd == 10) {
            u32 k = 0;
            for (u32 i = 0; i < D.n_handler; i++) if (D.handler[i] != dst) D.handler[k++] = D.handler[i];
            D.n_handler = k;
        } else if (cmd == 11) {
            int x = (i16)R16(dst + 10), y = (i16)R16(dst + 12);
            if (R8(dst + 4) == 4) {              /* Zeiger setzen */
                if (R16(dst + 8) & 0x8000) { D.mx += x; D.my += y; } else { D.mx = x; D.my = y; }
                D.mx = D.mx < 0 ? 0 : D.mx > 639 ? 639 : D.mx; D.my = D.my < 0 ? 0 : D.my > 511 ? 511 : D.my;
                place_pointer();
                event(4, 0, D.mx, D.my);
            } else event(R8(dst + 4), R16(dst + 6), x, y);
        }
    }
    if (!quick) { W8(io + 8, 5); reply(io); }
    return err ? (W8(io + 31, err), err) : 0;
}
static void wait_again(Cpu *c, u32 id) { c->pc = ROM + id; c->debt += c->cyc; c->cyc = 0; c->a[7] = c->a[7]; if (c->imask) set_sr(c, c->s << 13); }

/* -- exec --------------------------------------------------------------- */
static u32 raw_do_fmt(Cpu *c) {
    /* Zeichen werden fast immer mit "move.b d0,(a3)+" abgelegt */
    char f[256]; u32 arg = c->a[1], out = c->a[3];
    str_at(c->a[0], f, sizeof f);
    for (char *p = f; ; p++) {
        if (*p != '%' || p[1] == '%') { if (*p == '%') p++; W8(out++, *p); if (!*p) break; continue; }
        char spec[16] = "%", t[128], s[100]; int n = 1, l = 0;
        for (p++; *p && !isalpha((u8)*p) && n < 12; p++) spec[n++] = *p;
        if (*p == 'l') { l = 1; p++; }
        if (!*p) break;
        if (*p == 's' || *p == 'b') { u32 q = R32(arg); arg += 4; str_at(*p == 'b' ? BADDR(q) + 1 : q, s, sizeof s); spec[n++] = 's'; spec[n] = 0; snprintf(t, sizeof t, spec, s); }
        else { i32 v = l ? (i32)R32(arg) : *p == 'd' ? (i16)R16(arg) : R16(arg); arg += l ? 4 : 2; spec[n++] = *p == 'x' ? 'X' : *p; spec[n] = 0; snprintf(t, sizeof t, spec, v); }
        for (char *q = t; *q; q++) W8(out++, *q);
    }
    return arg;
}
static u32 open_library(u32 a) {
    char n[64];
    str_at(a, n, sizeof n);
    if (!strcmp(n, "dos.library")) return D.base[L_DOS];
    if (!strcmp(n, "graphics.library")) return D.base[L_GFX];
    if (!strcmp(n, "intuition.library")) return D.base[L_INT];
    if (!strcmp(n, "exec.library")) return EXEC;
    if (!strcmp(n, "ciaa.resource")) return D.base[L_CIAA];
    if (!strcmp(n, "ciab.resource")) return D.base[L_CIAB];
    fprintf(stderr, "Bibliothek %s nur als Attrappe\n", n);
    return D.base[L_MISC];
}
/* 1: erledigt mit Ergebnis in *r, 2: Programmzaehler bereits gesetzt, 0: unbekannt */
int dos_exec(Cpu *c, int off, u32 id, u32 *r) {
    u32 *d = c->d, *a = c->a;
    char s[64];
    *r = d[0];
    switch (off) {
    case 96: str_at(a[1], s, sizeof s); *r = 0; return 1;
    case 102: return 1;
    case 108: fprintf(stderr, "Alert %x\n", d[7]); return 1;
    case 132: case 138: *r = d[0]; return 1;     /* Forbid, Permit */
    case 114: return 1;
    case 180:                                    /* Cause */
        if (R8(a[1] + 8) != 11 && D.n_soft < 16) { W8(a[1] + 8, 11); D.soft[D.n_soft++] = a[1]; }
        hw_write(0xDFF09C, 0x8004, 2); hw_write(0xDFF09A, 0x8004, 2);
        return 1;
    case 162: { u32 v = EXEC + 0x54 + d[0] * 12; *r = R32(v + 8); W32(v + 8, a[1]); W32(v, a[1] ? R32(a[1] + 14) : 0); W32(v + 4, a[1] ? R32(a[1] + 18) : 0); return 1; }
    case 168: case 174: {                        /* AddIntServer, RemIntServer */
        if (off == 174) { unlink_node(a[1]); return 1; }
        u32 v = EXEC + 0x54 + d[0] * 12;
        if (!R32(v + 8)) { u32 l = get(16, 0); new_list(l); W32(v + 8, l); }
        enqueue(R32(v + 8), a[1]);
        hw_write(0xDFF09A, 0x8000 | 1u << d[0], 2);
        return 1; }
    case 186: {                                  /* Allocate: eigener Vorrat des Programms */
        u32 want = (d[0] + 7) & ~7u, prev = a[0] + 16;
        *r = 0;
        for (u32 m = R32(prev); m && want; prev = m, m = R32(m)) if (R32(m + 4) >= want) {
            if (R32(m + 4) == want) W32(prev, R32(m));
            else { W32(m + want, R32(m)); W32(m + want + 4, R32(m + 4) - want); W32(prev, m + want); }
            W32(a[0] + 28, R32(a[0] + 28) - want);
            *r = m; break;
        }
        return 1; }
    case 192: {                                  /* Deallocate */
        u32 size = (d[0] + (a[1] & 7) + 7) & ~7u, b = a[1] & ~7u, prev = a[0] + 16, m;
        if (!d[0]) return 1;
        for (m = R32(prev); m && m < b; prev = m, m = R32(m)) ;
        W32(b, m); W32(b + 4, size); W32(prev, b); W32(a[0] + 28, R32(a[0] + 28) + size);
        if (m && b + size == m) { W32(b, R32(m)); W32(b + 4, size + R32(m + 4)); }
        if (prev != a[0] + 16 && prev + R32(prev + 4) == b) { W32(prev, R32(b)); W32(prev + 4, R32(prev + 4) + R32(b + 4)); }
        return 1; }
    case 198: *r = gap_alloc(d[0], d[1]); if (*r && d[1] & 0x10000) { memset(ram + *r, 0, d[0]); recomp_flush(); }
        if (verbose) fprintf(stderr, "[dos] AllocMem(%x, %x) = %x\n", d[0], d[1], *r);
        return 1;
    case 204: *r = gap_at(a[1], d[0]) ? a[1] : 0; return 1;
    case 210: if (a[1]) gap_free(a[1], d[0]); return 1;
    case 216: *r = gap_avail(d[1]); return 1;
    case 222: {                                  /* AllocEntry */
        int n = R16(a[0] + 14); u32 l = get(16 + n * 8, 0);
        W16(l + 14, n);
        for (int i = 0; i < n; i++) { u32 e = a[0] + 16 + i * 8, m = gap_alloc(R32(e + 4), R32(e)); if (!m) { *r = 0x80000000 | R32(e); return 1; } if (R32(e) & 0x10000) memset(ram + m, 0, R32(e + 4)); W32(l + 16 + i * 8, m); W32(l + 20 + i * 8, R32(e + 4)); }
        recomp_flush(); *r = l; return 1; }
    case 228: { int n = R16(a[0] + 14); for (int i = 0; i < n; i++) gap_free(R32(a[0] + 16 + i * 8), R32(a[0] + 20 + i * 8)); gap_free(a[0], 16 + n * 8); return 1; }
    case 234: insert(a[2] ? a[2] : a[0], a[1]); return 1;
    case 240: insert(a[0], a[1]); return 1;
    case 246: insert(R32(a[0] + 8), a[1]); return 1;
    case 252: unlink_node(a[1]); return 1;
    case 258: *r = first_of(a[0]); if (*r) unlink_node(*r); return 1;
    case 264: *r = first_of(a[0]) ? R32(a[0] + 8) : 0; if (*r) unlink_node(*r); return 1;
    case 270: enqueue(a[0], a[1]); return 1;
    case 276: str_at(a[1], s, sizeof s); *r = find_name(a[0], s); return 1;
    case 282: fprintf(stderr, "Weiterer Prozess verlangt, nicht nachgebildet\n"); return 1;
    case 288: if (!a[1] || a[1] == D.proc) { finish(c, 0); return 2; } return 1;
    case 294: *r = a[1] ? 0 : D.proc; return 1;
    case 300: *r = 0; return 1;
    case 306: *r = R32(D.proc + 0x1A); W32(D.proc + 0x1A, (*r & ~d[1]) | (d[0] & d[1])); return 1;
    case 318: *r = R32(D.proc + 0x1A) & d[0]; if (!*r) { wait_again(c, id); return 2; } W32(D.proc + 0x1A, R32(D.proc + 0x1A) & ~*r); return 1;
    case 324: signal_task(d[0]); return 1;
    case 330: { int n = (i8)d[0]; if (n < 0) for (n = 31; n >= 0 && D.sig_alloc >> n & 1; n--) ; if (n >= 0) { D.sig_alloc |= 1u << n; W32(D.proc + 0x1A, R32(D.proc + 0x1A) & ~(1u << n)); } *r = n; return 1; }
    case 336: if ((i8)d[0] >= 0) D.sig_alloc &= ~(1u << (d[0] & 31)); return 1;
    case 354: new_list(a[1] + 20); enqueue(EXEC + 0x188, a[1]); return 1;
    case 360: unlink_node(a[1]); return 1;
    case 366: put_msg(a[0], a[1]); return 1;
    case 372: *r = first_of(a[0] + 20); if (*r) unlink_node(*r); return 1;
    case 378: reply(a[1]); return 1;
    case 384: *r = first_of(a[0] + 20); if (!*r) { wait_again(c, id); return 2; } return 1;
    case 390: str_at(a[1], s, sizeof s); *r = find_name(EXEC + 0x188, s); return 1;
    case 408: case 552: *r = open_library(a[1]); return 1;
    case 498: str_at(a[1], s, sizeof s); *r = open_library(a[1]); return 1;
    case 414: return 1;
    case 444: str_at(a[0], s, sizeof s); *r = open_device(s, d[0], a[1]); return 1;
    case 450: return 1;
    case 456: *r = begin_io(a[1], 1); if (*r == ~0u) { c->a[7] -= 0; W8(a[1] + 30, 0); c->pc = ROM + 474 / 6 * 8; return 2; } return 1;
    case 462: begin_io(a[1], 0); return 1;
    case 468: *r = R8(a[1] + 8) == 5 && R8(a[1] + 30) == 0 ? 0 : a[1]; return 1;
    case 474:
        if (R8(a[1] + 30) & 1) { *r = R8(a[1] + 31); return 1; }
        if (R8(a[1] + 8) == 5) { wait_again(c, id); return 2; }
        if (R8(a[1] + 8) == 7 && R32(a[1] + 14)) { unlink_node(a[1]); W8(a[1] + 8, 0); }
        *r = R8(a[1] + 31); return 1;
    case 480: for (int i = 0; i < 16; i++) if (D.timer[i].io == a[1]) { D.timer[i].io = 0; io_done(a[1], 0xFE); } *r = 0; return 1;
    case 522: *r = raw_do_fmt(c); return 1;
    case 534: *r = a[1] < 0x80000 ? 3 : a[1] < RAM_SIZE ? 5 : 0; return 1;
    case 558: memset(ram + a[0], 0, 46); new_list(a[0] + 16); return 1;
    case 564: case 570: return 1;
    case 576: *r = 1; return 1;
    case 654: { u32 m = get(d[0], 0); W32(m + 14, a[0]); W16(m + 18, d[0]); W8(m + 8, 7); *r = m; return 1; }
    case 660: if (a[0]) gap_free(a[0], R16(a[0] + 18)); return 1;
    case 666: { u32 p = get(34, 0); int n = 31; while (n > 16 && D.sig_alloc >> n & 1) n--; D.sig_alloc |= 1u << n; W8(p + 8, 4); W8(p + 15, n); W32(p + 16, D.proc); new_list(p + 20); *r = p; return 1; }
    case 672: if (a[0]) { D.sig_alloc &= ~(1u << (R8(a[0] + 15) & 31)); gap_free(a[0], 34); } return 1;
    case 624: case 630: memmove(ram + (a[1] & 0xFFFFF), ram + (a[0] & 0xFFFFF), d[0]); recomp_flush(); return 1;
    }
    return 0;
}

/* -- dos ---------------------------------------------------------------- */
static int handle(u32 b) { u32 i = b ? R32(BADDR(b) + 0x24) - 1 : FILES; return i < FILES && D.fh[i].used ? (int)i : -1; }
static u32 make_lock(const Node *n) {
    u32 l = get(24, 0);
    W32(l + 4, n->block); W32(l + 8, ~1u); W32(l + 12, n->disk); W32(l + 16, D.vol[n->disk] >> 2);
    return l >> 2;
}
static void fill_info(const Node *n, u32 f, u32 next) {
    u8 b[512];
    W32(f, next); W32(f + 4, n->type); W32(f + 0x78, n->type); W32(f + 0x7C, n->type < 0 ? n->size : 0); W32(f + 0x80, (n->size + 511) / 512);
    for (int i = 0; i < 32; i++) W8(f + 8 + i, i < (int)strlen(n->name) ? n->name[i] : 0);
    W32(f + 0x74, 0); W8(f + 0x90, 0);
    if (block(n->disk, n->block, b)) { W32(f + 0x74, b32(b + 0x140)); for (int i = 0; i < 3; i++) W32(f + 0x84 + i * 4, b32(b + 0x1A4 + i * 4)); }
}
static u32 next_entry(const Node *dir, u32 last, Node *o) {      /* Reihenfolge der Hashtabelle; last = Block des vorigen Eintrags */
    u8 b[512], e[512];
    int slot = 0;
    if (dir->disk == SAVE_DISK && disk_count() <= SAVE_DISK) return host_scan(dir->disk, dir->block, 0, last >= HOST_BLOCK ? last : 0, o);
    if (!block(dir->disk, dir->block, b)) return 0;
    if (last >= HOST_BLOCK) return host_scan(dir->disk, dir->block, 0, last, o);
    if (last && last != dir->block) {
        Node n;
        if (!block(dir->disk, last, e) || !node_at(dir->disk, last, &n)) return 0;
        u32 h = strlen(n.name), chain = b32(e + 0x1F0);
        if (chain) return node_at(dir->disk, chain, o) ? chain : 0;
        for (char *p = n.name; *p; p++) h = (h * 13 + toupper((u8)*p)) & 0x7FF;
        slot = h % 72 + 1;
    }
    for (; slot < 72; slot++) { u32 n = b32(b + 24 + slot * 4); if (n) return node_at(dir->disk, n, o) ? n : 0; }
    return host_scan(dir->disk, dir->block, 0, 0, o);
}
static int host_delete(const char *name) {
    Node n;
    char p[1210];
    int there = resolve(name, D.cur, &n);
    if (!there) return 0;
    if (n.type > 0) { D.err = 216; return 0; }
    if (host_path(n.key, p, sizeof p - 4)) remove(p);
    if (n.block < HOST_BLOCK) { strcat(p, ".weg"); FILE *f = fopen(p, "wb"); if (!f) { D.err = 214; return 0; } fclose(f); }
    return 1;
}
static int host_rename(const char *from, const char *to) {
    Node n;
    if (resolve(to, D.cur, &n)) { D.err = 203; return 0; }
    int a = open_file(from, D.cur, 0), ok = 0;
    if (a < 0) return 0;
    int b = D.fh[a].used == 1 ? open_file(to, D.cur, 1) : -1;
    u8 *all = malloc(D.fh[a].size + 1);
    if (b >= 0 && all) { u32 n = file_read(a, all, D.fh[a].size); ok = file_write(b, all, n) == n && n == D.fh[a].size; }
    free(all);
    D.fh[a].used = 0;
    if (b >= 0) D.fh[b].used = 0;
    return ok && host_delete(from);
}
static int dos_lib(Cpu *c, int off, u32 id, u32 *r) {
    u32 *d = c->d;
    char s[256], p[1200];
    Node n;
    int i;
    *r = 0;
    switch (off) {
    case 30:                                     /* Open */
        str_at(d[1], s, sizeof s);
        i = open_file(s, D.cur, d[2] == 1006);
        if (verbose) fprintf(stderr, "[dos] Open(%s, %d) = %d (%d)\n", s, d[2], i, i < 0 ? D.err : 0);
        if (i >= 0) { u32 h = get(48, 0); W32(h + 0x24, i + 1); *r = h >> 2; }
        return 1;
    case 36: if ((i = handle(d[1])) >= 0) { D.fh[i].used = 0; gap_free(BADDR(d[1]), 48); } *r = ~0u; return 1;
    case 42:                                     /* Read */
        if ((i = handle(d[1])) < 0) { D.err = 211; *r = ~0u; return 1; }
        if (D.fh[i].used == 2) {                 /* ganze Zeile aus dem Textfenster */
            D.con_wait = 1;
            if (!D.con_n || D.con_in[D.con_n - 1] != '\n') { wait_again(c, id); return 2; }
            u32 k = 0;
            while (k < d[3] && k < (u32)D.con_n) { W8(d[2] + k, D.con_in[k]); k++; }
            D.con_n = D.con_wait = 0;
            *r = k; return 1;
        }
        if ((d[2] & 0xFFFFFF) + d[3] <= RAM_SIZE) *r = file_read(i, ram + (d[2] & 0xFFFFFF), d[3]);
        else { u32 k = D.fh[i].size - D.fh[i].pos; if (k > d[3]) k = d[3]; *r = (d[2] & 0xFFFFFF) + k <= RAM_SIZE ? file_read(i, ram + (d[2] & 0xFFFFFF), k) : ~0u; }
        recomp_flush();
        c->cyc -= *r / 2;
        return 1;
    case 48:
        if ((i = handle(d[1])) < 0) { D.err = 211; *r = ~0u; return 1; }
        if (D.fh[i].used == 2) { for (u32 k = 0; k < d[3] && k < 400; k++) { con_put(R8(d[2] + k)); if (verbose) fputc(R8(d[2] + k), stderr); } *r = d[3]; return 1; }
        *r = (d[2] & 0xFFFFFF) + d[3] <= RAM_SIZE ? file_write(i, ram + (d[2] & 0xFFFFFF), d[3]) : ~0u;
        return 1;
    case 54: case 60: *r = R32(D.proc + (off == 54 ? 0x9C : 0xA0)); return 1;
    case 66: {                                   /* Seek */
        if ((i = handle(d[1])) < 0) { D.err = 211; *r = ~0u; return 1; }
        i64 at = (i32)d[2] + (d[3] == ~0u ? 0 : d[3] ? (i64)D.fh[i].size : (i64)D.fh[i].pos);
        if (at < 0 || at > D.fh[i].size) { D.err = 219; *r = ~0u; return 1; }
        *r = D.fh[i].pos; D.fh[i].pos = at;
        return 1; }
    case 72: str_at(d[1], s, sizeof s); *r = host_delete(s) ? ~0u : 0; return 1;
    case 78: str_at(d[1], s, sizeof s); str_at(d[2], p, 256); *r = host_rename(s, p) ? ~0u : 0; return 1;
    case 84:                                     /* Lock */
        str_at(d[1], s, sizeof s);
        if (resolve(s, D.cur, &n)) *r = make_lock(&n);
        if (verbose) fprintf(stderr, "[dos] Lock(%s) = %x\n", s, *r);
        return 1;
    case 90: if (d[1]) gap_free(BADDR(d[1]), 24); return 1;
    case 96: lock_node(d[1], &n); *r = d[1] ? make_lock(&n) : 0; return 1;
    case 102: lock_node(d[1], &n); fill_info(&n, d[2], n.block); *r = ~0u; return 1;
    case 108: { Node e; u32 k; lock_node(d[1], &n); k = R32(d[2]);
        char key[40];
        do k = next_entry(&n, k, &e), snprintf(key, sizeof key, "%d_%u", e.disk, k); while (k && k < HOST_BLOCK && e.type < 0 && host_gone(key));
        if (k && k < HOST_BLOCK && host_size(key) >= 0) e.size = host_size(key);
        if (k) { fill_info(&e, d[2], k); *r = ~0u; } else D.err = 232; return 1; }
    case 114: { u32 v = d[2]; memset(ram + (v & 0xFFFFF), 0, 36); lock_node(d[1], &n); W32(v + 8, 82); W32(v + 12, 1758); W32(v + 16, 1000); W32(v + 20, 488); W32(v + 24, 0x444F5300); W32(v + 28, D.vol[n.disk] >> 2); *r = ~0u; return 1; }
    case 126: *r = D.cur; D.cur = d[1]; W32(D.proc + 0x98, d[1]); return 1;
    case 132: *r = D.err; return 1;
    case 144: finish(c, d[1]); return 2;
    case 150: str_at(d[1], s, sizeof s); D.err = 0; *r = load_seg(s, D.cur); return 1;
    case 156: unload_seg(d[1]); *r = ~0u; return 1;
    case 186: case 180: case 120: *r = ~0u; return 1;
    case 192: W32(d[1], 5000); W32(d[1] + 4, frame_count / 3000); W32(d[1] + 8, frame_count % 3000); *r = d[1]; return 1;
    case 198:                                    /* Delay */
        return wait_frames(c, id, d[1] ? d[1] : 1);
    case 204: *r = 0; return 1;
    case 210: lock_node(d[1], &n); { u8 b[512]; if (block(n.disk, n.block, b) && b32(b + 0x1F4) && node_at(n.disk, b32(b + 0x1F4), &n)) *r = make_lock(&n); } return 1;
    case 216: *r = ~0u; return 1;                /* IsInteractive */
    }
    return 0;
}

/* -- graphics, intuition ----------------------------------------------- */
/* Bildschirm: ViewPorts werden zu einer Copperliste, der Mauszeiger ist Sprite 0 */
#define COP_WORDS 1024
static u32 cop_at, cop_end; static int cop_past;      /* cop_past: Warten auf Zeile 255 ist schon eingetragen */
static void cmove(int reg, u32 v) { if (cop_at + 4 <= cop_end) { W16(cop_at, reg); W16(cop_at + 2, v); cop_at += 4; } }
static void cwait_at(int y, int h) {
    if (cop_at + 8 > cop_end) return;
    if (y > 255 && !cop_past) { W32(cop_at, 0xFFDFFFFE); cop_at += 4; cop_past = 1; }
    W16(cop_at, (y & 255) << 8 | (h & 0xFE) | 1); W16(cop_at + 2, 0xFFFE); cop_at += 4;
}
static void cwait(int y) { cwait_at(y, 0); }
/* Copperliste des Programms (UCopperListInit, CMove, CWait, CBump): CopIns zu 6 Bytes, Art 0 = Schreiben, 1 = Warten */
static void ucop_init(u32 u, int n) {
    u32 l = R32(u + 4);
    if (n < 1) n = 1;
    if (l && R16(l + 30) < n) { gap_free(R32(l + 12), R16(l + 30) * 6); gap_free(l, 34); l = 0; }
    if (!l) {
        if (!(l = get(34, 0))) return;
        u32 b = get(n * 6, 0);
        if (!b) { gap_free(l, 34); return; }
        W32(l + 12, b); W16(l + 30, n); W32(u + 4, l);
    }
    W32(u + 8, l); W32(l + 16, R32(l + 12)); W16(l + 28, 0);
}
static void ucop_put(u32 u, int kind, u32 a, u32 b) {
    if (!R32(u + 4)) ucop_init(u, 128);
    u32 l = R32(u + 8);
    if (!l || R16(l + 28) >= R16(l + 30)) return;
    u32 at = R32(l + 16);
    W16(at, kind); W16(at + 2, a); W16(at + 4, b);
}
static void ucop_bump(u32 u) {
    u32 l = R32(u + 8);
    if (!l || R16(l + 28) >= R16(l + 30)) return;
    W16(l + 28, R16(l + 28) + 1); W32(l + 16, R32(l + 16) + 6);
}
static void ucop_free(u32 vp) {
    u32 u = R32(vp + 20), l = u ? R32(u + 4) : 0;
    if (l) { gap_free(R32(l + 12), R16(l + 30) * 6); gap_free(l, 34); }
    if (u) { W32(u + 4, 0); W32(u + 8, 0); W32(vp + 20, 0); }
}
static void ucop_merge(u32 vp, int vs, int h, int lace) {
    u32 u = R32(vp + 20), l = u ? R32(u + 4) : 0;
    if (!l) return;
    for (int i = 0, n = R16(l + 28); i < n; i++) {
        u32 at = R32(l + 12) + i * 6;
        int a = (i16)R16(at + 2), b = R16(at + 4);
        if (!R16(at)) { cmove(a & 0x1FE, b); continue; }
        if (lace) a /= 2;
        if (a >= h) return;
        cwait_at(vs + a, b);
    }
}
static u32 colour(u32 vp, int i) { u32 cm = R32(vp + 4); return cm && i < R16(cm + 2) ? R16(R32(cm + 4) + i * 2) : 0; }
static void build_view(u32 view) {
    u32 cl = R32(view + 4);
    if (!cl) { cl = get(16, 0); W32(cl + 4, get(COP_WORDS * 2, 2)); W32(view + 4, cl); }
    cop_past = 0; cop_at = R32(cl + 4); cop_end = cop_at + COP_WORDS * 2 - 4;
    for (int i = 0; i < 8; i++) { u32 p = D.sprite[i] ? D.sprite[i] : D.blank; cmove(0x120 + i * 4, p >> 16); cmove(0x122 + i * 4, p); }
    for (u32 vp = R32(view); vp; vp = R32(vp)) {
        u32 ri = R32(vp + 36), bm = ri ? R32(ri + 4) : 0;
        if (!bm) continue;
        int modes = R16(vp + 32), hi = modes >> 15, w = R16(vp + 24), h = R16(vp + 26), row = R16(bm), depth = R8(bm + 5);
        int hs = 0x81 + (hi ? (i16)R16(vp + 28) / 2 : (i16)R16(vp + 28)), vs = 0x2C + (i16)R16(vp + 30), lace = modes >> 2 & 1;
        int sx = (i16)R16(ri + 8), sy = (i16)R16(ri + 10), fine = hi ? 0 : -sx & 15, words = w / 16;
        if (lace) h /= 2;
        if (vs < 0x1A) vs = 0x1A;
        cwait(vs - 1);
        cmove(0x100, 0x0200);
        for (int i = 0; i < 32; i++) cmove(0x180 + i * 2, colour(vp, i));
        cmove(0x08E, (vs & 255) << 8 | (hs & 255)); cmove(0x090, ((vs + h) & 255) << 8 | ((hs + (hi ? w / 2 : w)) & 255));
        int ddf = hi ? (hs - 9) / 2 : (hs - 17) / 2;
        cmove(0x092, (ddf - (fine ? 8 : 0)) & 0xFC); cmove(0x094, (ddf + (hi ? 4 * (words - 2) : 8 * (words - 1))) & 0xFC);
        int mod = row - words * 2 - (fine ? 2 : 0) + (lace ? row : 0);
        cmove(0x108, mod); cmove(0x10A, mod);
        cmove(0x102, fine * 0x11); cmove(0x104, 0x24);
        for (int i = 0; i < depth && i < 6; i++) {
            u32 p = R32(bm + 8 + i * 4) + sy * row + (sx >> 4) * 2;
            cmove(0x0E0 + i * 4, p >> 16); cmove(0x0E2 + i * 4, p);
        }
        cwait(vs);
        cmove(0x100, (modes & 0x8C00) | (depth & 7) << 12 | 0x200);
        ucop_merge(vp, vs, h, lace);
        cwait(vs + h);
        cmove(0x100, 0x0200);
    }
    W32(cop_at, 0xFFFFFFFE);
    W32(cl + 8, (cop_at - R32(cl + 4)) / 4 + 1);
}
static void load_view(u32 view) {
    u32 g = D.base[L_GFX];
    W32(g + 0x22, view);
    W32(g + 0x32, view && R32(view + 4) ? R32(R32(view + 4) + 4) : 0x430); W32(g + 0x36, R32(g + 0x32));
}
static void refresh_view(void) { u32 v = R32(D.base[L_GFX] + 0x22); if (v && R32(v + 4)) build_view(v); }
static void place_sprite(u32 data, int height, int x, int y) {
    int hs = 0x80 + x, vs = 0x2C + y, ve = vs + height;
    if (!data) return;
    W16(data, (vs & 255) << 8 | (hs >> 1 & 255)); W16(data + 2, (ve & 255) << 8 | (vs >> 8 & 1) << 2 | (ve >> 8 & 1) << 1 | (hs & 1));
}
static void place_pointer(void) {
    u32 ib = D.base[L_INT];
    W16(ib + 0x44, D.my); W16(ib + 0x46, D.mx);
    for (u32 sc = R32(ib + 0x3C); sc; sc = R32(sc)) {
        int x = R16(sc + 0x4C) & 0x8000 ? D.mx : D.mx / 2, y = R16(sc + 0x4C) & 4 ? D.my : D.my / 2;
        W16(sc + 0x10, y); W16(sc + 0x12, x);
        for (u32 w = R32(sc + 4); w; w = R32(w)) { W16(w + 12, y - (i16)R16(w + 6)); W16(w + 14, x - (i16)R16(w + 4)); }
    }
    if (D.sprite[0]) place_sprite(D.sprite[0], D.ptr_h, D.mx / 2 + D.ptr_x, D.my / 2 + D.ptr_y);
}
/* Ereignisse fuer die Handler der input.device; ausgeliefert wird einmal je Bild */
static void event(int class, int code, int x, int y) {
    if (D.n_ev == 16 || !D.events) return;
    u32 e = D.events + D.n_ev++ * 24;
    memset(ram + e, 0, 24);
    W8(e + 4, class); W16(e + 6, code); W16(e + 8, D.qual); W16(e + 10, x); W16(e + 12, y);
    W32(e + 14, frame_count / 50); W32(e + 18, frame_count % 50 * 20000);
}
static void mouse_poll(void) {
    u16 now_at = hw_read(0xDFF00A, 2), pot = hw_read(0xDFF016, 2);
    int dx = (i8)((now_at & 255) - (D.mouse_was & 255)), dy = (i8)((now_at >> 8) - (D.mouse_was >> 8));
    int b = !(hw_read(0xBFE001, 1) & 0x40) | (pot & 0x400 ? 0 : 2);
    if (joy[0] & 15) dx = dy = 0; else D.mouse_was = now_at;
    if (dx || dy) {
        D.mx += dx * 2; D.my += dy * 2;
        D.mx = D.mx < 0 ? 0 : D.mx > 639 ? 639 : D.mx; D.my = D.my < 0 ? 0 : D.my > 511 ? 511 : D.my;
        event(2, 0xFF, dx, dy);
    }
    for (int i = 0; i < 2; i++) if ((b ^ D.buttons) >> i & 1) {
        int down = b >> i & 1, q = i ? 0x2000 : 0x4000;
        D.qual = down ? D.qual | q : D.qual & ~q;
        event(2, 0x68 + i + (down ? 0 : 0x80), 0, 0);
    }
    D.buttons = b;
    place_pointer();
}
static void blit_bitmap(Cpu *c) {
    u32 src = c->a[0], dst = c->a[1];
    int sx = (i16)c->d[0], sy = (i16)c->d[1], dx = (i16)c->d[2], dy = (i16)c->d[3], w = (i16)c->d[4], h = (i16)c->d[5], f = c->d[6] & 255, mask = c->d[7] & 255;
    int srow = R16(src), drow = R16(dst), n = R8(dst + 5);
    if (R8(src + 5) < n) n = R8(src + 5);
    if (w <= 0 || h <= 0 || w > 2048 || h > 2048) return;
    if (dx < 0) { w += dx; sx -= dx; dx = 0; }
    if (dy < 0) { h += dy; sy -= dy; dy = 0; }
    if (dx + w > drow * 8) w = drow * 8 - dx;
    if (w <= 0 || h <= 0) return;
    static u8 buf[2048][260];
    int from = sx >> 3, bytes = ((sx + w - 1) >> 3) - from + 1, shift = (sx & 7) - (dx & 7), d0 = dx >> 3, d1 = (dx + w - 1) >> 3;
    for (int k = 0; k < n; k++) {
        if (!(mask >> k & 1)) continue;
        u32 sp = R32(src + 8 + k * 4), dp = R32(dst + 8 + k * 4);
        for (int y = 0; y < h; y++) {
            memset(buf[y], !sp ? 0 : sp == ~0u ? 255 : 0, 260);
            if (sp && sp != ~0u) for (int i = 0; i < bytes; i++) buf[y][i + 1] = R8(sp + (sy + y) * srow + from + i);
        }
        for (int y = 0; y < h; y++) for (int i = d0; i <= d1; i++) {
            int q = i - d0 + 1, b = shift >= 0 ? (buf[y][q] << 8 | buf[y][q + 1]) >> (8 - shift) & 255 : (buf[y][q - 1] << 8 | buf[y][q]) >> -shift & 255;
            u32 at = dp + (dy + y) * drow + i;
            int old = R8(at), m = 255, v = 0;
            if (i == d0) m &= 255 >> (dx & 7);
            if (i == d1) m &= 255 << (7 - ((dx + w - 1) & 7));
            if (f & 0x80) v |= b & old;
            if (f & 0x40) v |= b & ~old;
            if (f & 0x20) v |= ~b & old;
            if (f & 0x10) v |= ~b & ~old;
            W8(at, (old & ~m) | (v & m & 255));
        }
        c->cyc -= (w / 16 + 1) * h * 12;
    }
}
static void plot(u32 rp, int x, int y) {
    u32 bm = R32(rp + 4);
    int mode = R8(rp + 28), pen = mode & 4 ? R8(rp + 26) : R8(rp + 25);
    if (!bm || x < 0 || y < 0 || x >= R16(bm) * 8 || y >= R16(bm + 2)) return;
    for (int p = 0; p < R8(bm + 5); p++) {
        u32 at = R32(bm + 8 + p * 4) + y * R16(bm) + x / 8;
        int bit = 128 >> (x & 7), old = R8(at);
        if (R8(rp + 24) >> p & 1) W8(at, mode & 2 ? (pen >> p & 1 ? old ^ bit : old) : pen >> p & 1 ? old | bit : old & ~bit);
    }
}
static void draw_line(u32 rp, int x1, int y1) {
    int x = (i16)R16(rp + 36), y = (i16)R16(rp + 38), dx = abs(x1 - x), dy = -abs(y1 - y), sx = x < x1 ? 1 : -1, sy = y < y1 ? 1 : -1, e = dx + dy;
    for (int n = 0; n < 4096; n++) {
        plot(rp, x, y);
        if (x == x1 && y == y1) break;
        int e2 = 2 * e;
        if (e2 >= dy) { e += dy; x += sx; }
        if (e2 <= dx) { e += dx; y += sy; }
    }
    W16(rp + 36, x1); W16(rp + 38, y1);
}
static void draw_text(u32 rp, u32 str, int n) {
    u32 bm = R32(rp + 4);
    int x = (i16)R16(rp + 36), y = (i16)R16(rp + 38) - 6, fg = R8(rp + 25), bg = R8(rp + 26), mode = R8(rp + 28);
    if (!bm) return;
    for (int i = 0; i < n; i++, x += 8) {
        int ch = R8(str + i), k = 0;
        while (k < FONT_N && font_chars[k] != ch) k++;
        if (k == FONT_N) k = 0;
        for (int yy = 0; yy < 8; yy++) for (int xx = 0; xx < 8; xx++) {
            int px = x + xx, py = y + yy, on = FONT_AT((k * FONT_H + 3 + yy * 3) * FONT_W + xx * 13 / 8 + 1) > 7;
            if (px < 0 || py < 0 || px >= R16(bm) * 8 || py >= R16(bm + 2) || (!on && !(mode & 1))) continue;
            for (int p = 0; p < R8(bm + 5); p++) {
                u32 at = R32(bm + 8 + p * 4) + py * R16(bm) + px / 8;
                int bit = 128 >> (px & 7);
                W8(at, (on ? fg : bg) >> p & 1 ? R8(at) | bit : R8(at) & ~bit);
            }
        }
    }
    W16(rp + 36, x);
}
static void set_colour(u32 vp, int i, int v) { u32 cm = R32(vp + 4); if (cm && i >= 0 && i < R16(cm + 2)) W16(R32(cm + 4) + i * 2, v); }
static u32 new_colours(int n) { u32 m = get(8 + n * 2, 0); W16(m + 2, n); W32(m + 4, m + 8); return m; }
static void init_rastport(u32 rp) { memset(ram + (rp & (RAM_SIZE - 1)), 0, 100); W8(rp + 24, 0xFF); W8(rp + 25, 0xFF); W8(rp + 27, 0xFF); W8(rp + 28, 1); W16(rp + 34, 0xFFFF); }
static int wait_frames(Cpu *c, u32 id, int n) {
    if (!D.until) D.until = frame_count + n;
    if (frame_count < (int)D.until) { wait_again(c, id); return 2; }
    D.until = 0;
    return 1;
}
static int gfx_lib(Cpu *c, int off, u32 id, u32 *r) {
    u32 *d = c->d, *a = c->a;
    *r = 0;
    switch (off) {
    case 30: blit_bitmap(c); *r = R8(a[1] + 5); return 1;
    case 60: draw_text(a[1], a[0], d[0] & 0xFFFF); return 1;
    case 192: for (int i = 0; i < (int)d[0]; i++) set_colour(a[0], i, R16(a[1] + i * 2)); refresh_view(); return 1;
    case 198: init_rastport(a[1]); return 1;
    case 204: memset(ram + (a[0] & (RAM_SIZE - 1)), 0, 40); W8(a[0] + 34, 0x24); return 1;
    case 210: build_view(a[1]); return 1;
    case 216: return 1;                          /* MakeVPort: erledigt MrgCop mit */
    case 222: load_view(a[1]); hw_write(0xDFF096, 0x83A0, 2); return 1;
    case 228: *r = d[0]; return 1;               /* WaitBlit */
    case 240: W16(a[1] + 36, d[0]); W16(a[1] + 38, d[1]); return 1;
    case 246: draw_line(a[1], (i16)d[0], (i16)d[1]); return 1;
    case 270: return wait_frames(c, id, 1);
    case 306:                                    /* RectFill */
        for (int y = (i16)d[1]; y <= (i16)d[3]; y++) for (int x = (i16)d[0]; x <= (i16)d[2]; x++) plot(a[1], x, y);
        return 1;
    case 318: *r = 0; { u32 bm = R32(a[1] + 4); int x = (i16)d[0], y = (i16)d[1]; if (bm) for (int p = 0; p < R8(bm + 5); p++) *r |= (u32)(R8(R32(bm + 8 + p * 4) + y * R16(bm) + x / 8) >> (7 - (x & 7)) & 1) << p; } return 1;
    case 324: plot(a[1], (i16)d[0], (i16)d[1]); return 1;
    case 288: set_colour(a[0], d[0], (d[1] & 15) << 8 | (d[2] & 15) << 4 | (d[3] & 15)); refresh_view(); return 1;
    case 300:                                    /* BltClear */
        for (u32 i = 0, n = d[1] & 2 ? (d[0] >> 16) * (d[0] & 0xFFFF) : d[0]; i < n; i++) W8(a[1] + i, 0);
        return 1;
    case 342: W8(a[1] + 25, d[0]); return 1;
    case 348: W8(a[1] + 26, d[0]); return 1;
    case 354: W8(a[1] + 28, d[0]); return 1;
    case 360: memset(ram + (a[1] & (RAM_SIZE - 1)), 0, 18); W16(a[1] + 12, 0x2C); W16(a[1] + 14, 0x81); return 1;
    case 390: { u32 w = (d[1] + 15) / 16 * 2; W16(a[0], w); W16(a[0] + 2, d[2]); W8(a[0] + 4, 0); W8(a[0] + 5, d[0]); W16(a[0] + 6, 0); return 1; }
    case 402: return 1;                          /* WaitBOVP */
    case 408: {                                  /* GetSprite */
        int n = (i16)d[0];
        if (n < 0) for (n = 1; n < 8 && D.sprites >> n & 1; n++) ;
        if (n > 7 || D.sprites >> n & 1) n = -1; else { D.sprites |= 1 << n; W16(a[0] + 10, n); }
        *r = n; return 1; }
    case 414: D.sprites &= ~(1 << (d[0] & 7)); D.sprite[d[0] & 7] = 0; refresh_view(); return 1;
    case 420: case 426: {                        /* ChangeSprite, MoveSprite */
        int n = R16(a[1] + 10) & 7;
        if (off == 420) W32(a[1], a[2]); else { W16(a[1] + 6, d[0]); W16(a[1] + 8, d[1]); }
        int vx = a[0] ? (i16)R16(a[0] + 28) : 0, vy = a[0] ? (i16)R16(a[0] + 30) : 0;
        place_sprite(R32(a[1]), R16(a[1] + 4), (i16)R16(a[1] + 6) + vx, (i16)R16(a[1] + 8) + vy);
        if (D.sprite[n] != R32(a[1])) { D.sprite[n] = R32(a[1]); refresh_view(); }
        return 1; }
    case 456: case 462: *r = d[0]; return 1;     /* OwnBlitter, DisownBlitter: aendern kein Register */
    case 492: *r = gap_alloc((d[0] + 15) / 16 * 2 * d[1], 2); return 1;
    case 498: gap_free(a[0], (d[0] + 15) / 16 * 2 * d[1]); return 1;
    case 366: ucop_bump(a[1]); return 1;
    case 372: ucop_put(a[1], 0, d[0] & 0x1FE, d[1]); return 1;
    case 378: ucop_put(a[1], 1, d[0], d[1]); return 1;
    case 594: ucop_init(a[0], d[0] & 0xFFFF); *r = R32(a[0] + 4); return 1;
    case 540: ucop_free(a[0]); return 1;
    case 564: if (a[0]) { if (R32(D.base[L_GFX] + 0x32) == R32(a[0] + 4)) load_view(0); gap_free(R32(a[0] + 4), COP_WORDS * 2); gap_free(a[0], 16); } return 1;
    case 570: *r = new_colours(d[0]); return 1;
    case 576: if (a[0]) gap_free(a[0], 8 + R16(a[0] + 2) * 2); return 1;
    case 582: *r = a[0] && d[0] < R16(a[0] + 2) ? R16(R32(a[0] + 4) + d[0] * 2) : ~0u; return 1;
    }
    return 0;
}
static u32 open_screen(u32 ns) {
    u32 s = get(360, 0), vp = s + 0x2C, bm = s + 0xB8, ib = D.base[L_INT], cm = new_colours(32), ri = get(12, 0);
    static const u16 base[4] = {0x05A, 0xFFF, 0x002, 0xF80};
    for (int i = 0; i < 8; i += 2) W16(s + 8 + i, R16(ns + i));
    int w = R16(ns + 4), h = R16(ns + 6), depth = R16(ns + 8);
    W16(s + 0x14, R16(ns + 14)); W32(s + 0x16, R32(ns + 20));
    if (R16(ns + 14) & 0x40 && R32(ns + 28)) for (int i = 0; i < 40; i += 4) W32(bm + i, R32(R32(ns + 28) + i));
    else {
        W16(bm, (w + 15) / 16 * 2); W16(bm + 2, h); W8(bm + 5, depth);
        for (int i = 0; i < depth; i++) { u32 p = get((w + 15) / 16 * 2 * h, 2); if (!p) return 0; W32(bm + 8 + i * 4, p); }
        W16(s + 0x14, R16(s + 0x14) & ~0x40);
    }
    for (int i = 0; i < 32; i++) W16(cm + 8 + i * 2, base[i & 3]);
    init_rastport(s + 0x54); W32(s + 0x58, bm);
    W32(vp + 4, cm); W16(vp + 24, w); W16(vp + 26, h); W16(vp + 28, R16(ns)); W16(vp + 30, R16(ns + 2)); W16(vp + 32, R16(ns + 12)); W8(vp + 34, 0x24);
    W32(vp + 36, ri); W32(ri + 4, bm);
    u32 view = ib + 0x22;
    W32(s, R32(ib + 0x3C)); W32(vp, R32(view)); W32(ib + 0x3C, s); W32(ib + 0x38, s);
    W32(vp, 0); W32(view, vp); W16(view + 12, 0x2C); W16(view + 14, 0x81);
    build_view(view); load_view(view);
    hw_write(0xDFF096, 0x83A0, 2);
    return s;
}
static int int_lib(Cpu *c, int off, u32 id, u32 *r) {
    u32 *d = c->d, *a = c->a, ib = D.base[L_INT], view = ib + 0x22;
    (void)id;
    *r = 0;
    switch (off) {
    case 60: D.sprite[0] = 0; refresh_view(); return 1;
    case 66: {                                   /* CloseScreen */
        u32 s = a[0], p = ib + 0x3C, bm = s + 0xB8;
        while (R32(p) && R32(p) != s) p = R32(p);
        if (R32(p)) W32(p, R32(s));
        if (!(R16(s + 0x14) & 0x40)) for (int i = 0; i < R8(bm + 5); i++) gap_free(R32(bm + 8 + i * 4), R16(bm) * R16(bm + 2));
        u32 top = R32(ib + 0x3C);
        W32(view, top ? top + 0x2C : 0); W32(ib + 0x38, top);
        build_view(view);
        gap_free(R32(s + 0x30), 72); gap_free(R32(s + 0x50), 12); gap_free(s, 360);
        return 1; }
    case 72: { u32 p = R32(a[0] + 0x2E) + 4; while (R32(p) && R32(p) != a[0]) p = R32(p); if (R32(p)) W32(p, R32(a[0])); gap_free(a[0], 140); return 1; }
    case 78: case 210: *r = 1; return 1;         /* CloseWorkBench, OpenWorkBench */
    case 90: *r = 1; return 1;                   /* DisplayAlert */
    case 198: *r = open_screen(a[0]); return 1;
    case 204: {                                  /* OpenWindow */
        u32 w = get(140, 0), sc = R32(a[0] + 0x1E);
        if (!sc) sc = R32(ib + 0x3C);
        if (!sc) return 1;
        for (int i = 0; i < 8; i += 2) W16(w + 4 + i, R16(a[0] + i));
        W32(w + 0x18, R32(a[0] + 14)); W32(w + 0x2E, sc); W32(w + 0x32, sc + 0x54); W32(w + 0x52, R32(a[0] + 10));
        W32(w, R32(sc + 4)); W32(sc + 4, w); W32(ib + 0x34, w);
        *r = w; return 1; }
    case 252: case 246: case 282: case 450: case 162: return 1;
    case 270:                                    /* SetPointer */
        D.sprite[0] = a[1]; D.ptr_h = d[0]; D.ptr_x = (i8)d[2]; D.ptr_y = (i8)d[3];
        place_pointer(); refresh_view(); return 1;
    case 294: *r = view; return 1;
    case 300: *r = R32(a[0] + 0x2E) + 0x2C; return 1;
    case 348: *r = 0; return 1;                  /* AutoRequest */
    case 378: case 384: case 390: build_view(view); load_view(view); return 1;
    }
    return 0;
}
/* console.device: RawKeyConvert */
static int misc_lib(Cpu *c, int off, u32 *r) {
    u32 *d = c->d, *a = c->a;
    if (off != 48) return 0;
    *r = 0;
    if (R8(a[0] + 4) != 1 || R16(a[0] + 6) & 0x80) return 1;
    int raw = R16(a[0] + 6) & 127, q = R16(a[0] + 8);
    char ch = ascii(raw);
    if (raw >= 0x4C && raw <= 0x4F && d[1] >= 2) { W8(a[1], 0x9B); W8(a[1] + 1, "ABCD"[raw - 0x4C]); *r = 2; return 1; }
    if (raw >= 0x50 && raw <= 0x59 && d[1] >= 3) { W8(a[1], 0x9B); W8(a[1] + 1, '0' + raw - 0x50); W8(a[1] + 2, '~'); *r = 3; return 1; }
    if (!ch || !d[1]) return 1;
    if (raw == 0x44) ch = 13;
    if (q & 7) { static const char lo[] = "`1234567890-=\\[];',./", up[] = "~!@#$%^&*()_+|{}:\"<>?"; char *p = strchr(lo, ch); if (p) ch = up[p - lo]; else if (ch >= 'a' && ch <= 'z') ch -= 32; }
    W8(a[1], ch); *r = 1;
    return 1;
}
static int cia_lib(Cpu *c, int n, int off, u32 *r) {
    u32 *d = c->d, *a = c->a, port = n ? 0xBFDD00 : 0xBFED01;
    *r = 0;
    switch (off) {
    case 6: { int b = d[0] & 7; if (b > 4) return 1; if (D.icr[n][b]) { *r = D.icr[n][b]; return 1; } D.icr[n][b] = a[1]; hw_write(port, 0x80 | 1 << b, 1); hw_write(0xDFF09A, n ? 0xA000 : 0x8008, 2); return 1; }
    case 12: if ((d[0] & 7) < 5) { D.icr[n][d[0] & 7] = 0; if (n || (d[0] & 7) != 3) hw_write(port, 1 << (d[0] & 7), 1); } return 1;
    case 18: hw_write(port, d[0], 1); return 1;
    case 24: return 1;
    }
    return 0;
}
int dos_call(Cpu *c, int lib, int off, u32 id, u32 *r) {
    switch (lib) {
    case L_DOS: return dos_lib(c, off, id, r);
    case L_GFX: return gfx_lib(c, off, id, r);
    case L_INT: return int_lib(c, off, id, r);
    case L_CIAA: case L_CIAB: return cia_lib(c, lib == L_CIAB, off, r);
    case L_MISC: return misc_lib(c, off, r);
    }
    return 0;
}
