#define _GNU_SOURCE
/* Speicherstaende: kompletter Zustand von CPU, Speicher und Chips, immer an einer Bildgrenze */
#include <ftw.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include "amiga.h"
#include "dos.h"
#include "platform.h"
#include "remaster.h"
#include "state.h"

#define VERSION (1u | (u32)dos_on << 8 | (u32)(dos_on ? dos_more : 0) << 9)          /* mit AmigaDOS-Ersatz ist der Zustand laenger */
typedef struct { char magic[8]; u32 version, size; u64 disk, patches, check; } Head;

void st(State *s, void *p, size_t n) {
    if (s->mode == ST_SAVE) memcpy(s->buf + s->pos, p, n);
    if (s->mode == ST_LOAD) memcpy(p, s->buf + s->pos, n);
    s->pos += n;
}
u64 fnv(const void *p, size_t n, u64 h) {
    for (const u8 *b = p; n--; b++) h = (h ^ *b) * 1099511628211ull;
    return h;
}
static size_t all(State *s) {
    s->pos = 0;
    ST(s, cpu); st(s, ram, RAM_SIZE);
    amiga_state(s); hle_state(s); rm_objects_state(s); rm_state(s);
    return s->pos;
}
const char *state_pack(u8 **out, size_t *n) {
    if (crashed) return "Das Spiel ist abgestürzt";
    amiga_before_save();
    State s = {ST_SIZE};
    Head h = {"AMISTAND", VERSION, all(&s), disk_hash(), rm_patch_hash()};
    u8 *data = calloc(1, sizeof h + h.size);
    if (!data) return "Kein Speicher frei";
    s.buf = data + sizeof h;
    s.mode = ST_SAVE;
    all(&s);
    h.check = fnv(s.buf, h.size, FNV);
    memcpy(data, &h, sizeof h);
    *out = data; *n = sizeof h + h.size;
    return 0;
}
const char *state_save(const char *path) {
    char tmp[1100];
    u8 *data;
    size_t n;
    const char *err = state_pack(&data, &n);
    if (err) return err;
    snprintf(tmp, sizeof tmp, "%s.neu", path);         /* erst fertig schreiben, dann ersetzen */
    FILE *f = fopen(tmp, "wb");
    int ok = f && fwrite(data, n, 1, f) == 1;
    if (f && fclose(f)) ok = 0;
    if (ok && file_replace(tmp, path)) ok = 0;
    if (!ok && f) remove(tmp);
    free(data);
    return ok ? 0 : "Datei nicht schreibbar";
}
/* Aendert nur dann etwas, wenn die Daten vollstaendig passen */
const char *state_unpack(const u8 *data, size_t n) {
    Head h;
    State s = {ST_SIZE};
    int dos_was = dos_on, more_was = dos_more;
    const char *err = 0;
    if (n < sizeof h || memcmp(data, "AMISTAND", 8)) return "Kein Speicherstand";
    memcpy(&h, data, sizeof h);
    dos_on = h.version >> 8 & 1; dos_more = h.version >> 9 & 3;
    size_t want = all(&s);
    s.buf = (u8 *)data + sizeof h;
    if (h.version != VERSION || h.size != want) err = "Von einer anderen Programmversion";
    else if (h.disk != disk_hash()) err = "Gehört zu einer anderen Diskette";
    else if (n < sizeof h + want || fnv(s.buf, want, FNV) != h.check) err = "Datei ist beschädigt";
    else if (h.patches != rm_patch_hash() && rm_state_patched(s.buf + want)) err = "Mit einem anderen Profil gespeichert";
    if (err) { dos_on = dos_was; dos_more = more_was; return err; }
    s.mode = ST_LOAD;
    all(&s);
    crashed = 0;
    recomp_flush();
    rm_state_loaded();
    amiga_state_loaded();
    return 0;
}
const char *state_load(const char *path) {
    FILE *f = res_open(path, "rb");
    if (!f) return "Platz ist leer";
    size_t n = 0, room = 1 << 24;
    u8 *data = malloc(room);
    if (data) n = fread(data, 1, room, f);
    fclose(f);
    const char *err = data ? state_unpack(data, n) : "Kein Speicher frei";
    free(data);
    return err;
}
/* -- Ordner fuer Beschriebenes ------------------------------------------ */
static char apart_dir[200];
static int drop(const char *p, const struct stat *i, int kind, struct FTW *w) { (void)i; (void)kind; (void)w; return remove(p); }
static void apart_end(void) { if (*apart_dir) nftw(apart_dir, drop, 8, FTW_DEPTH | FTW_PHYS); *apart_dir = 0; }
void save_apart(int on) {
    static int once;
    if (!once++) atexit(apart_end);
    apart_end();
    if (!on) return;
    const char *t = getenv("TMPDIR");
    snprintf(apart_dir, sizeof apart_dir, "%.150s/amidecomp.XXXXXX", t && *t ? t : "/tmp");
    if (!mkdtemp(apart_dir)) { perror(apart_dir); strcpy(apart_dir, "/dev/null/x"); }
}
void save_base(char *out, int max) {
    if (*apart_dir) { snprintf(out, max, "%s", apart_dir); return; }
    state_path(1, out, max);
    *strrchr(out, '/') = 0;
}
void mkdir_quiet(const char *path) { mkdir(path, 0755); }
void state_path(int slot, char *out, int max) {
    const char *x = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
    char dir[900];
    int n;
    if (x && *x) n = snprintf(dir, sizeof dir, "%s", x);
    else {
        n = snprintf(dir, sizeof dir, "%s/.local", home ? home : ".");
        mkdir(dir, 0755);
        n += snprintf(dir + n, sizeof dir - n, "/share");
    }
    if (n > 800) n = 800, dir[n] = 0;
    mkdir(dir, 0755);
    n += snprintf(dir + n, sizeof dir - n, "/amidecomp"); mkdir(dir, 0755);
    n += snprintf(dir + n, sizeof dir - n, "/%016llx", (unsigned long long)disk_hash()); mkdir(dir, 0755);
    snprintf(out, max, "%s/stand%d.bin", dir, slot);
}
void state_label(int slot, char *out, int max) {
    char path[1000], when[40];
    struct stat i;
    state_path(slot, path, sizeof path);
    if (stat(path, &i)) { snprintf(out, max, "%d (leer)", slot); return; }
    if (!slot) { strftime(out, max, "%d.%m.%y %H:%M", localtime(&i.st_mtime)); return; }
    strftime(when, sizeof when, "%d.%m.%y %H:%M", localtime(&i.st_mtime));
    snprintf(out, max, "%d (%s)", slot, when);
}
int state_exists(int slot) {
    char path[1000];
    struct stat i;
    state_path(slot, path, sizeof path);
    return !stat(path, &i);
}
