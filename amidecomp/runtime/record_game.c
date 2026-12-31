/* Aufzeichnung der Bewegungen: was am Amiga dazugehoert. Neben dem Speicherstand die Zaehler des Profils, das Breitbild und beschriebene Disketten */
#include <stdlib.h>
#include <sys/stat.h>
#include "amiga.h"
#include "net.h"
#include "profile.h"
#include "record.h"
#include "remaster.h"
#include "state.h"
const double rec_rate = 50;
u64 rec_game(void) { return disk_hash(); }
u64 rec_build(void) { return net_id(); }
int rec_folder(char *out, size_t max) {
    state_path(1, out, max - 20);
    strcpy(strrchr(out, '/'), "/aufnahmen");
    mkdir(out, 0755);
    strcat(out, "/spiel");
    return 1;
}
typedef struct { u32 state, wide; int rules[PROFILE_COUNTERS]; } Head;
int rec_pack(u8 **out, size_t *n) {
    Head h = {.wide = rm_wide};
    u8 *d, *w;
    size_t k, at;
    disk_flush();
    if (state_pack(&d, &k)) return 0;
    profile_counters(h.rules, 0);
    w = disks_changes(&at);
    h.state = k;
    if ((*out = malloc(*n = sizeof h + k + at))) {
        memcpy(*out, &h, sizeof h); memcpy(*out + sizeof h, d, k);
        if (at) memcpy(*out + sizeof h + k, w, at);
    }
    free(d); free(w);
    return *out != 0;
}
int rec_unpack(const u8 *d, size_t n, int foreign) {
    Head h;
    if (n < sizeof h) return 0;
    memcpy(&h, d, sizeof h);
    if (h.state > n - sizeof h) return 0;
    if (foreign) {
        disks_fresh(1);                      /* Geschriebenes landet in einem Wegwerfordner */
        disks_change(d + sizeof h + h.state, n - sizeof h - h.state);
    }
    memset(joy, 0, 4);
    mouse_x = mouse_y = mouse2_x = mouse2_y = mouse2_on = 0;
    if (rm_wide != (int)h.wide) rm_set(rm_scale, h.wide, rm_sky, rm_smooth);
    const char *err = state_unpack(d + sizeof h, h.state);
    if (err) { fprintf(stderr, "Aufzeichnung: %s\n", err); return 0; }
    profile_counters(h.rules, 1);
    return 1;
}
int rec_input_get(u8 *v) {
    u8 more[] = {joy[0], joy[1], joy[2], joy[3], mouse_x, mouse_y, mouse2_x, mouse2_y, mouse2_on, disk_current() + 1, rm_wide, turbo_disk};
    memcpy(v, more, sizeof more);
    return sizeof more + keys_get(v + sizeof more);
}
void rec_input_set(const u8 *v) {
    memcpy(joy, v, 4);
    mouse_x = v[4]; mouse_y = v[5]; mouse2_x = v[6]; mouse2_y = v[7]; mouse2_on = v[8];
    if (v[9] && v[9] != disk_current() + 1) disk_swap(v[9] - 1);
    if (rm_wide != v[10]) rm_set(rm_scale, v[10], rm_sky, rm_smooth);
    turbo_disk = v[11];
    keys_put(v + 12);
}
u64 rec_hash(void) { return rec_sum(ram, RAM_SIZE, rec_sum(cpu.d, sizeof cpu.d + sizeof cpu.a + sizeof cpu.pc, 1)); }
