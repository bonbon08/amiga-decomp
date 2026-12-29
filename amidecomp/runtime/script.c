/* Eingaben aus einer Datei: Messlaeufe, Tests und die Vorfuehrung hinter dem Startmenue */
#include <stdio.h>
#include <string.h>
#include "amiga.h"
#include "net.h"
#include "script.h"

enum { S_JOY0, S_JOY1, S_KEY, S_POKE, S_DISK, S_MOUSE };
static struct { int frame, kind, a, b; } script[4096];
static int n, at, last;
static u8 now_stick[2];

int script_load(const char *path) {
    static const char *names[] = {"joy0", "joy1", "key", "poke", "disk", "mouse"};
    FILE *f = res_open(path, "r");
    char line[128], what[16];
    if (!f) return 0;
    n = at = last = 0;
    while (n < 4096 && fgets(line, sizeof line, f)) {
        int fr, a = 0, b = 0, got = sscanf(line, "%d %15s %i %i", &fr, what, &a, &b);
        if (got == 2 && !strcmp(what, "end")) { last = fr; continue; }
        if (got < 3) continue;
        for (int k = 0; k < 6; k++) if (!strcmp(what, names[k])) { script[n].frame = fr; script[n].kind = k; script[n].a = a; script[n++].b = b; break; }
    }
    fclose(f);
    return 1;
}
int script_end(void) { return last ? last : n ? script[n - 1].frame + 100 : 0; }
void script_seek(int frame) {
    now_stick[0] = now_stick[1] = 0;
    for (at = 0; at < n && script[at].frame < frame; at++) if (script[at].kind <= S_JOY1) now_stick[script[at].kind] = script[at].a;
}
void script_step(int frame, u8 stick[2]) {
    for (; at < n && script[at].frame <= frame; at++) {
        int a = script[at].a, b = script[at].b, net = net_state == NET_PLAYING;
        switch (script[at].kind) {
        case S_DISK: disk_swap(a - 1); break;
        case S_POKE: W8(a, b); break;
        case S_KEY: if (net) net_key(a, b); else key_event(a, b); break;
        case S_MOUSE: if (net) net_mouse(a, b); else mouse_x += a, mouse_y += b; break;
        default: now_stick[script[at].kind] = a;
        }
    }
    stick[0] = now_stick[0]; stick[1] = now_stick[1];
}
