/* Eingabe: frei belegbare Tastatur und Controller, Einstellungsdatei */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "ui.h"
#include "state.h"

const char *action_name[A_N] = {"Hoch / Springen", "Runter", "Links", "Rechts", "Feuer", "Zweiter Knopf", "Amiga: Leertaste", "Amiga: Escape",
                                "Amiga: Return", "Linke Maustaste", "Dauerfeuer (halten)", "Stand speichern", "Stand laden", "Dieses Menü"};
static const char *action_id[A_N] = {"hoch", "runter", "links", "rechts", "feuer", "feuer2", "leer", "escape", "return", "maus", "dauerfeuer", "sichern", "laden", "menue"};
Settings set;
Pad pads[8];
int n_pads;
static PadMap maps[32];
static int n_maps, last_pad, swallow;
static u8 key_down[128], act_down[A_N];
static u64 latched;                          /* Aktionen, die seit dem letzten Bild kurz gedrueckt wurden */

/* -- Belegungen -------------------------------------------------------- */
void keys_default(void) {
    static const int d[A_N][2] = {{SDL_SCANCODE_UP}, {SDL_SCANCODE_DOWN}, {SDL_SCANCODE_LEFT}, {SDL_SCANCODE_RIGHT},
        {SDL_SCANCODE_LCTRL, SDL_SCANCODE_RETURN}, {SDL_SCANCODE_LALT}, {SDL_SCANCODE_SPACE}, {SDL_SCANCODE_ESCAPE}, {SDL_SCANCODE_KP_ENTER}, {0}, {SDL_SCANCODE_LSHIFT}, {SDL_SCANCODE_F5}, {SDL_SCANCODE_F9}, {0}};
    for (int a = 0; a < A_N; a++) for (int s = 0; s < 2; s++) set.key[a][s] = (Bind){d[a][s] ? B_KEY : B_NONE, d[a][s]};
}
void pad_default(PadMap *m) {
    memset(m->b, 0, sizeof m->b);
#define P(a, s, k, i) m->b[a][s] = (Bind){k, i}
    for (int i = 0; i < 4; i++) {
        static const int axis[4] = {3, 2, 1, 0};           /* hoch runter links rechts */
        P(i, 0, m->raw ? B_HAT : B_BUTTON, m->raw ? i : SDL_CONTROLLER_BUTTON_DPAD_UP + i);
        P(i, 1, B_AXIS, axis[i]);
    }
    if (m->raw) { P(A_FIRE, 0, B_BUTTON, 0); P(A_SPACE, 0, B_BUTTON, 1); P(A_FIRE2, 0, B_BUTTON, 2); P(A_MENU, 0, B_BUTTON, 9); P(A_AUTO, 0, B_BUTTON, 5); return; }
    P(A_FIRE, 0, B_BUTTON, SDL_CONTROLLER_BUTTON_A); P(A_FIRE, 1, B_BUTTON, SDL_CONTROLLER_BUTTON_X);
    P(A_SPACE, 0, B_BUTTON, SDL_CONTROLLER_BUTTON_B); P(A_FIRE2, 0, B_BUTTON, SDL_CONTROLLER_BUTTON_Y);
    P(A_ESC, 0, B_BUTTON, SDL_CONTROLLER_BUTTON_BACK); P(A_MENU, 0, B_BUTTON, SDL_CONTROLLER_BUTTON_START);
    P(A_MENU, 1, B_BUTTON, SDL_CONTROLLER_BUTTON_GUIDE); P(A_AUTO, 0, B_BUTTON, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
}
void bind_set(Bind t[A_N][2], int action, int slot, Bind b) {
    if (b.kind) for (int a = 0; a < A_N; a++) for (int s = 0; s < 2; s++)     /* nichts doppelt belegen */
        if (t[a][s].kind == b.kind && t[a][s].id == b.id) t[a][s] = (Bind){0};
    t[action][slot] = b;
}
void bind_name(const Bind *b, const Pad *p, char *out, int max) {
    static const char *dir[4] = {"hoch", "runter", "links", "rechts"};
    static const char *btn[] = {"A", "B", "X", "Y", "Back", "Guide", "Start", "Stick L", "Stick R", "LB", "RB", "Kreuz hoch", "Kreuz runter", "Kreuz links", "Kreuz rechts"};
    static const char *axis[] = {"Stick rechts", "Stick links", "Stick runter", "Stick hoch", "R-Stick rechts", "R-Stick links", "R-Stick runter", "R-Stick hoch", "LT", "LT-", "RT", "RT-"};
    int raw = p && p->map && p->map->raw;
    switch (b->kind) {
    case B_KEY: {
        const char *n = SDL_GetKeyName(SDL_GetKeyFromScancode(b->id));
        static const struct { int s; const char *n; } de[] = {{SDL_SCANCODE_UP, "Pfeil hoch"}, {SDL_SCANCODE_DOWN, "Pfeil runter"}, {SDL_SCANCODE_LEFT, "Pfeil links"},
            {SDL_SCANCODE_RIGHT, "Pfeil rechts"}, {SDL_SCANCODE_LCTRL, "Strg links"}, {SDL_SCANCODE_RCTRL, "Strg rechts"}, {SDL_SCANCODE_LSHIFT, "Umschalt links"},
            {SDL_SCANCODE_RSHIFT, "Umschalt re."}, {SDL_SCANCODE_LALT, "Alt"}, {SDL_SCANCODE_RALT, "AltGr"}, {SDL_SCANCODE_SPACE, "Leertaste"}, {SDL_SCANCODE_RETURN, "Enter"},
            {SDL_SCANCODE_KP_ENTER, "Enter (Ziffern)"}, {SDL_SCANCODE_ESCAPE, "Esc"}, {SDL_SCANCODE_BACKSPACE, "Rücktaste"}, {SDL_SCANCODE_DELETE, "Entf"}};
        for (unsigned i = 0; i < sizeof de / sizeof *de; i++) if (de[i].s == b->id) n = de[i].n;
        if (n && *n) snprintf(out, max, "%s", n); else snprintf(out, max, "Taste %d", b->id);
        break; }
    case B_BUTTON: if (!raw && b->id < 15) snprintf(out, max, "%s", btn[b->id]); else snprintf(out, max, "Knopf %d", b->id + 1); break;
    case B_AXIS: if (!raw && b->id < 12) snprintf(out, max, "%s", axis[b->id]); else snprintf(out, max, "Achse %d%c", b->id / 2 + 1, b->id & 1 ? '-' : '+'); break;
    case B_HAT: snprintf(out, max, "Kreuz %s", dir[b->id & 3]); break;
    default: snprintf(out, max, "–");
    }
}
static PadMap *map_for(const char *guid, int raw) {
    for (int i = 0; i < n_maps; i++) if (!strcmp(maps[i].guid, guid) && maps[i].raw == raw) return &maps[i];
    PadMap *m = &maps[n_maps < 32 ? n_maps++ : 31];
    snprintf(m->guid, sizeof m->guid, "%s", guid);
    m->raw = raw;
    pad_default(m);
    return m;
}

/* Dateien aus aelteren Versionen kennen neue Aktionen nicht: deren Vorgabe weicht einer schon vergebenen Taste */
static void yield(Bind t[A_N][2], int action, Bind b) {
    static const int fresh[] = {A_AUTO, A_SAVE, A_LOAD};
    for (int i = 0; i < 3; i++) for (int s = 0; s < 2; s++)
        if (fresh[i] != action && b.kind && t[fresh[i]][s].kind == b.kind && t[fresh[i]][s].id == b.id) t[fresh[i]][s] = (Bind){0};
}

/* -- Einstellungsdatei ------------------------------------------------- */
static void config_path(char *out, int max) {
    const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
    char dir[400];
    if (x && *x) snprintf(dir, sizeof dir, "%s", x); else snprintf(dir, sizeof dir, "%s/.config", h ? h : ".");
    mkdir(dir, 0755);
    snprintf(out, max, "%s/amidecomp", dir);
    mkdir(out, 0755);
    snprintf(out, max, "%s/amidecomp/einstellungen.txt", dir);
}
static struct { const char *name; int *v, lo, hi; } numbers[] = {
    {"vollbild", &set.fullscreen, 0, 1}, {"seitenverhaeltnis", &set.aspect, 0, ASPECT_N - 1}, {"ganzzahlig", &set.integer, 0, 1},
    {"lautstaerke", &set.volume, 0, 100}, {"port1", &set.port1, 0, 1}, {"eingabe", &set.source, 0, 2}, {"breitbild", &set.wide, -1, 1},
    {"verlauf", &set.sky, -1, 1}, {"glaetten", &set.smooth, -1, 16}, {"dauerfeuer", &set.autofire, 0, 3}, {"platz", &set.slot, 1, SLOTS}, {"hd", &set.scale, -1, 4}};
#define N_NUMBERS (int)(sizeof numbers / sizeof *numbers)
void settings_load(void) {
    char path[512], line[300], a[40], guid[40];
    set = (Settings){.volume = 100, .slot = 1, .wide = -1, .sky = -1, .smooth = -1, .scale = -1};
    keys_default();
    config_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        int v, s, k, i, raw;
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "audio ", 6)) { snprintf(set.audio, sizeof set.audio, "%s", line + 6); continue; }
        if (!strncmp(line, "controller ", 11)) { snprintf(set.guid, sizeof set.guid, "%.39s", line + 11); continue; }
        if (!strncmp(line, "controllername ", 15)) { snprintf(set.pad_name, sizeof set.pad_name, "%.79s", line + 15); continue; }
        if (sscanf(line, "taste %39s %d %d %d", a, &s, &k, &i) == 4 && (s & ~1) == 0) {
            for (int n = 0; n < A_N; n++) if (!strcmp(a, action_id[n]) && i >= 0 && i < SDL_NUM_SCANCODES) { set.key[n][s] = (Bind){k == B_KEY ? B_KEY : B_NONE, i}; yield(set.key, n, set.key[n][s]); }
        } else if (sscanf(line, "pad %39s %d %39s %d %d %d", guid, &raw, a, &s, &k, &i) == 6 && (s & ~1) == 0) {
            PadMap *m = map_for(guid, !!raw);
            for (int n = 0; n < A_N; n++) if (!strcmp(a, action_id[n]) && k >= 0 && k != B_KEY && k <= B_HAT && i >= 0 && i < 256) { m->b[n][s] = (Bind){k, i}; yield(m->b, n, m->b[n][s]); }
        } else if (sscanf(line, "%39s %d", a, &v) == 2)
            for (int n = 0; n < N_NUMBERS; n++) if (!strcmp(a, numbers[n].name) && v >= numbers[n].lo && v <= numbers[n].hi) *numbers[n].v = v;
    }
    fclose(f);
    if (set.smooth == 1 || (set.smooth > 0 && set.smooth & (set.smooth - 1))) set.smooth = 4;   /* frueher nur an/aus */
}
void settings_save(void) {
    char path[512], tmp[520];
    config_path(path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.neu", path);
    FILE *f = fopen(tmp, "w");
    if (!f) { perror(tmp); return; }
    for (int n = 0; n < N_NUMBERS; n++) fprintf(f, "%s %d\n", numbers[n].name, *numbers[n].v);
    if (*set.audio) fprintf(f, "audio %s\n", set.audio);
    if (*set.guid) fprintf(f, "controller %s\ncontrollername %s\n", set.guid, set.pad_name);
    for (int a = 0; a < A_N; a++) for (int s = 0; s < 2; s++) fprintf(f, "taste %s %d %d %d\n", action_id[a], s, set.key[a][s].kind, set.key[a][s].id);
    for (int m = 0; m < n_maps; m++) for (int a = 0; a < A_N; a++) for (int s = 0; s < 2; s++)
        fprintf(f, "pad %s %d %s %d %d %d\n", maps[m].guid, maps[m].raw, action_id[a], s, maps[m].b[a][s].kind, maps[m].b[a][s].id);
    if (fclose(f) || rename(tmp, path)) perror(path);
}

/* -- Controller -------------------------------------------------------- */
void pad_rest(Pad *p) {
    SDL_JoystickUpdate();
    for (int i = 0; i < 16; i++) p->rest[i] = p->gc ? (i < SDL_CONTROLLER_AXIS_MAX ? SDL_GameControllerGetAxis(p->gc, i) : 0) : i < SDL_JoystickNumAxes(p->j) ? SDL_JoystickGetAxis(p->j, i) : 0;
}
void pads_event(const SDL_Event *e) {
    if (e->type == SDL_JOYDEVICEADDED && n_pads < 8) {
        Pad p = {0};
        int i = e->jdevice.which;
        SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(i);
        for (int k = 0; k < n_pads; k++) if (pads[k].id == id) return;
        if (SDL_IsGameController(i) && (p.gc = SDL_GameControllerOpen(i))) p.j = SDL_GameControllerGetJoystick(p.gc);
        else p.j = SDL_JoystickOpen(i);
        if (!p.j) return;
        if (!p.gc && SDL_JoystickNumButtons(p.j) < 1) { SDL_JoystickClose(p.j); return; }
        char guid[40];
        SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(p.j), guid, sizeof guid);
        const char *n = p.gc ? SDL_GameControllerName(p.gc) : SDL_JoystickName(p.j);
        snprintf(p.name, sizeof p.name, "%s", n ? n : "Controller");
        p.id = SDL_JoystickInstanceID(p.j);
        p.map = map_for(guid, !p.gc);
        pads[n_pads] = p;
        pad_rest(&pads[n_pads++]);
    } else if (e->type == SDL_JOYDEVICEREMOVED) {
        for (int k = 0; k < n_pads; k++) if (pads[k].id == e->jdevice.which) {
            if (pads[k].gc) SDL_GameControllerClose(pads[k].gc); else SDL_JoystickClose(pads[k].j);
            memmove(pads + k, pads + k + 1, (--n_pads - k) * sizeof *pads);
            last_pad = 0;
            return;
        }
    }
}
static int bound(const Pad *p, Bind b) {
    if (b.kind == B_BUTTON) return p->gc ? b.id < SDL_CONTROLLER_BUTTON_MAX && SDL_GameControllerGetButton(p->gc, b.id) : SDL_JoystickGetButton(p->j, b.id);
    if (b.kind == B_HAT) { static const int m[4] = {SDL_HAT_UP, SDL_HAT_DOWN, SDL_HAT_LEFT, SDL_HAT_RIGHT}; return b.id / 4 < SDL_JoystickNumHats(p->j) && SDL_JoystickGetHat(p->j, b.id / 4) & m[b.id & 3]; }
    if (b.kind != B_AXIS) return 0;
    int n = b.id / 2, v = p->gc ? (n < SDL_CONTROLLER_AXIS_MAX ? SDL_GameControllerGetAxis(p->gc, n) : 0) : SDL_JoystickGetAxis(p->j, n);
    return b.id & 1 ? v < -13000 : v > 13000;
}
static int used(const Pad *p) { return set.source == SRC_ALL || (set.source == SRC_PAD && !strcmp(p->map->guid, set.guid)); }
Pad *pad_current(void) {
    if (set.source == SRC_PAD) for (int k = 0; k < n_pads; k++) if (used(&pads[k])) return &pads[k];
    return n_pads ? &pads[last_pad < n_pads ? last_pad : 0] : 0;
}
int pad_capture(Pad *p, Bind *out) {
    int nb = p->gc ? SDL_CONTROLLER_BUTTON_MAX : SDL_JoystickNumButtons(p->j), na = p->gc ? SDL_CONTROLLER_AXIS_MAX : SDL_JoystickNumAxes(p->j);
    for (int i = 0; i < nb; i++) if (bound(p, (Bind){B_BUTTON, i})) { *out = (Bind){B_BUTTON, i}; return 1; }
    if (!p->gc) for (int i = 0; i < SDL_JoystickNumHats(p->j) * 4; i++) if (bound(p, (Bind){B_HAT, i})) { *out = (Bind){B_HAT, i}; return 1; }
    for (int i = 0; i < na && i < 16; i++) {
        int v = p->gc ? SDL_GameControllerGetAxis(p->gc, i) : SDL_JoystickGetAxis(p->j, i);
        if (abs(v - p->rest[i]) > 18000 && abs(v) > 13000) { *out = (Bind){B_AXIS, i * 2 + (v < 0)}; return 1; }
    }
    return 0;
}
int pad_nav(void) {
    int v = 0;
    for (int k = 0; k < n_pads; k++) {          /* feste Bedienung, damit eine kaputte Belegung reparierbar bleibt */
        PadMap d = {.raw = !pads[k].gc};
        pad_default(&d);
        for (int i = 0; i < 4; i++) if (bound(&pads[k], d.b[i][0]) || bound(&pads[k], d.b[i][1])) v |= 1 << i;
        if (bound(&pads[k], (Bind){B_BUTTON, 0})) v |= 16;
        if (bound(&pads[k], (Bind){B_BUTTON, 1})) v |= 32;
        if (bound(&pads[k], d.b[A_MENU][0]) || bound(&pads[k], d.b[A_MENU][1])) v |= 64;
        if (v) last_pad = k;
    }
    return v;
}

/* -- Dauerfeuer --------------------------------------------------------- */
const int fire_rates[4] = {0, 5, 8, 12};
int fire_rate;
u8 fire_pulse(u8 stick, int rate) {
    static int held;
    if (!(stick & 16) || rate <= 0) { held = 0; return stick; }
    int period = 50 / rate < 2 ? 2 : 50 / rate;
    return held++ % period < (period + 1) / 2 ? stick : stick & ~16;    /* erster Schuss sofort */
}

/* -- Spiel ------------------------------------------------------------- */
static int amiga_key(SDL_Scancode s) {
    static const u8 az[26] = {0x20, 0x35, 0x33, 0x22, 0x12, 0x23, 0x24, 0x25, 0x17, 0x26, 0x27, 0x28, 0x37,
                              0x36, 0x18, 0x19, 0x10, 0x13, 0x21, 0x14, 0x16, 0x34, 0x11, 0x32, 0x15, 0x31};
    if (s >= SDL_SCANCODE_A && s <= SDL_SCANCODE_Z) return az[s - SDL_SCANCODE_A];
    if (s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_0) return 1 + s - SDL_SCANCODE_1;
    if (s >= SDL_SCANCODE_F1 && s <= SDL_SCANCODE_F10) return 0x50 + s - SDL_SCANCODE_F1;
    switch (s) {
    case SDL_SCANCODE_SPACE: return 0x40; case SDL_SCANCODE_BACKSPACE: return 0x41; case SDL_SCANCODE_TAB: return 0x42;
    case SDL_SCANCODE_KP_ENTER: return 0x43; case SDL_SCANCODE_RETURN: return 0x44; case SDL_SCANCODE_ESCAPE: return 0x45; case SDL_SCANCODE_DELETE: return 0x46;
    case SDL_SCANCODE_UP: return 0x4C; case SDL_SCANCODE_DOWN: return 0x4D; case SDL_SCANCODE_RIGHT: return 0x4E;
    case SDL_SCANCODE_LEFT: return 0x4F; case SDL_SCANCODE_LSHIFT: return 0x60; case SDL_SCANCODE_RSHIFT: return 0x61;
    default: return -1;
    }
}
static int keyboard_used(void) {              /* fehlt der gewaehlte Controller, springt die Tastatur ein */
    if (set.source != SRC_PAD) return 1;
    for (int k = 0; k < n_pads; k++) if (used(&pads[k])) return 0;
    return 1;
}
static void send_key(int code, int down) { if (key_down[code] != down) { key_down[code] = down; key_event(code, down); } }
void input_key(const SDL_KeyboardEvent *k) {
    if (k->repeat) return;
    int down = k->type == SDL_KEYDOWN, code = amiga_key(k->keysym.scancode);
    if (keyboard_used()) for (int a = 0; a < A_N; a++) for (int s = 0; s < 2; s++)
        if (set.key[a][s].kind && set.key[a][s].id == (int)k->keysym.scancode) { if (down) latched |= 1 << a; return; }
    if (code >= 0) send_key(code, down);     /* alles Unbelegte geht als Amiga-Taste ans Spiel */
}
void input_release(void) {
    for (int c = 0; c < 128; c++) if (key_down[c]) send_key(c, 0);
    memset(act_down, 0, sizeof act_down);
    joy[0] = joy[1] = fire_pulse(0, 0);
    latched = 0;
    swallow = 1;
}
int input_poll(void) {
    static const int code[A_N] = {[A_SPACE] = 0x40, [A_ESC] = 0x45, [A_RETURN] = 0x44};
    const u8 *k = SDL_GetKeyboardState(0);
    u8 now_down[A_N] = {0};
    int any = 0, todo = DO_NOTHING;
    if (keyboard_used()) for (int a = 0; a < A_N; a++) for (int s = 0; s < 2; s++) if (set.key[a][s].kind && k[set.key[a][s].id]) now_down[a] = 1;
    for (int p = 0; p < n_pads; p++) for (int a = 0; a < A_N; a++) for (int s = 0; s < 2; s++)
        if ((used(&pads[p]) || a == A_MENU) && bound(&pads[p], pads[p].map->b[a][s])) now_down[a] = 1, last_pad = p;
    int mouse = SDL_GetMouseState(0, 0) & SDL_BUTTON_LMASK;
    for (int a = 0; a < A_N; a++) any |= now_down[a];
    if (swallow) { if (any || mouse) return 0; swallow = 0; }
    for (int a = 0; a < A_N; a++) now_down[a] |= latched >> a & 1;
    latched = 0;
#define PRESSED(a) (now_down[a] && !act_down[a])
    if (PRESSED(A_LOAD)) todo = DO_LOAD;
    if (PRESSED(A_SAVE)) todo = DO_SAVE;
    if (PRESSED(A_MENU)) todo = DO_MENU;
    for (int a = 0; a < A_N; a++) if (code[a] && now_down[a] != act_down[a]) send_key(code[a], now_down[a]);
    memcpy(act_down, now_down, sizeof act_down);
    u8 j = 0;
    for (int a = A_UP; a <= A_FIRE2; a++) j |= now_down[a] << a;
    int rate = set.autofire ? fire_rates[set.autofire] : fire_rate;
    if (now_down[A_AUTO]) j |= 16, rate = rate ? rate : fire_rates[2];
    joy[!set.port1] = fire_pulse(j, rate);
    joy[set.port1] = 0;
    if (mouse || now_down[A_MOUSE]) joy[0] |= 16;
    return todo;
}
