/* Speicherstaende: kompletter Zustand von CPU, Speicher und Chips, immer an einer Bildgrenze */
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include "amiga.h"
#include "dos.h"
#include "remaster.h"
#include "state.h"

#define VERSION (1u | (u32)dos_on << 8)          /* mit AmigaDOS-Ersatz ist der Zustand laenger */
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
const char *state_save(const char *path) {
    char tmp[1100];
    if (crashed) return "Das Spiel ist abgestürzt";
    amiga_before_save();
    State s = {ST_SIZE};
    Head h = {"AMISTAND", VERSION, all(&s), disk_hash(), rm_patch_hash()};
    s.buf = malloc(h.size);
    if (!s.buf) return "Kein Speicher frei";
    s.mode = ST_SAVE;
    all(&s);
    h.check = fnv(s.buf, h.size, FNV);
    snprintf(tmp, sizeof tmp, "%s.neu", path);         /* erst fertig schreiben, dann ersetzen */
    FILE *f = fopen(tmp, "wb");
    int ok = f && fwrite(&h, sizeof h, 1, f) == 1 && fwrite(s.buf, h.size, 1, f) == 1;
    if (f && fclose(f)) ok = 0;
    if (ok && rename(tmp, path)) ok = 0;
    if (!ok && f) remove(tmp);
    free(s.buf);
    return ok ? 0 : "Datei nicht schreibbar";
}
/* Aendert nur dann etwas, wenn die Datei vollstaendig passt */
const char *state_load(const char *path) {
    Head h;
    State s = {ST_SIZE};
    size_t want = 0;
    int dos_was = dos_on;
    const char *err = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return "Platz ist leer";
    if (fread(&h, sizeof h, 1, f) != 1 || memcmp(h.magic, "AMISTAND", 8)) err = "Kein Speicherstand";
    else if (dos_on = h.version >> 8 & 1, want = all(&s), h.version != VERSION || h.size != want) err = "Von einer anderen Programmversion";
    else if (h.disk != disk_hash()) err = "Gehört zu einer anderen Diskette";
    else if (!(s.buf = malloc(want))) err = "Kein Speicher frei";
    else if (fread(s.buf, want, 1, f) != 1 || fnv(s.buf, want, FNV) != h.check) err = "Datei ist beschädigt";
    else if (h.patches != rm_patch_hash() && rm_state_patched(s.buf + want)) err = "Mit einem anderen Profil gespeichert";
    fclose(f);
    if (!err) {
        s.mode = ST_LOAD;
        all(&s);
        crashed = 0;
        recomp_flush();
        rm_state_loaded();
        amiga_state_loaded();
    }
    if (err) dos_on = dos_was;
    free(s.buf);
    return err;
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
    strftime(when, sizeof when, "%d.%m.%y %H:%M", localtime(&i.st_mtime));
    snprintf(out, max, "%d (%s)", slot, when);
}
