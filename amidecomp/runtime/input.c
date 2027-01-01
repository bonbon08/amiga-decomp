/* Eingabe: frei belegbare Tastatur und Controller, Einstellungsdatei */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "ui.h"
#include "state.h"
#include "profile.h"
#include "net.h"
#include "platform.h"

const char *action_name[A_N] = {"Hoch / Springen", "Runter", "Links", "Rechts", "Feuer", "Zweiter Knopf", "Amiga: Leertaste", "Amiga: Escape",
                                "Amiga: Return", "Linke Maustaste", "Dauerfeuer (halten)", "Stand speichern", "Stand laden", "Dieses Menü", "Eingabe umschalten", "Umschalt links", "Umschalt rechts"};
static const char *action_id[A_N] = {"hoch", "runter", "links", "rechts", "feuer", "feuer2", "leer", "escape", "return", "maus", "dauerfeuer", "sichern", "laden", "menue", "umschalten", "shiftlinks", "shiftrechts"};
Settings set;
Pad pads[PADS];
int n_pads;
static PadMap maps[32];
static int n_maps, last_pad, swallow;
static u8 key_down[128], act_down[A_N];
static u64 latched2;                         /* dasselbe fuer die zweite Tastaturbelegung */
static u64 latched;                          /* Aktionen, die seit dem letzten Bild kurz gedrueckt wurden */

/* -- Belegungen -------------------------------------------------------- */
void keys_default(void) {
#ifdef HANDHELD                                 /* RG350M: Knoepfe melden sich als Tasten. A Strg, B Alt, X Leer, Y Umschalt, L1 Tab, R1 Rueck, L2/R2 Bild auf/ab */
    static const int d[A_N][2] = {{SDL_SCANCODE_UP}, {SDL_SCANCODE_DOWN}, {SDL_SCANCODE_LEFT}, {SDL_SCANCODE_RIGHT},
        {SDL_SCANCODE_LCTRL}, {SDL_SCANCODE_LALT}, {SDL_SCANCODE_SPACE}, {SDL_SCANCODE_ESCAPE}, {0}, {0}, {SDL_SCANCODE_LSHIFT}, {SDL_SCANCODE_PAGEUP}, {SDL_SCANCODE_PAGEDOWN}, {SDL_SCANCODE_RETURN, SDL_SCANCODE_HOME}, {0},
        {SDL_SCANCODE_TAB}, {SDL_SCANCODE_BACKSPACE}};
#else
    static const int d[A_N][2] = {{SDL_SCANCODE_UP}, {SDL_SCANCODE_DOWN}, {SDL_SCANCODE_LEFT}, {SDL_SCANCODE_RIGHT},
        {SDL_SCANCODE_LCTRL, SDL_SCANCODE_RETURN}, {SDL_SCANCODE_LALT}, {SDL_SCANCODE_SPACE}, {SDL_SCANCODE_ESCAPE}, {SDL_SCANCODE_KP_ENTER}, {0}, {SDL_SCANCODE_LSHIFT}, {SDL_SCANCODE_F5}, {SDL_SCANCODE_F9}, {0}, {SDL_SCANCODE_SCROLLLOCK}};
#endif
    for (int a = 0; a < A_N; a++) for (int s = 0; s < 2; s++) set.key[a][s] = (Bind){d[a][s] ? B_KEY : B_NONE, d[a][s]};
}
void keys2_default(void) {
#ifdef HANDHELD
    memset(set.key2, 0, sizeof set.key2);
    return;
#endif
    static const int d[A_STICK] = {SDL_SCANCODE_W, SDL_SCANCODE_S, SDL_SCANCODE_A, SDL_SCANCODE_D, SDL_SCANCODE_TAB, SDL_SCANCODE_Q};
    for (int a = 0; a < A_STICK; a++) set.key2[a] = (Bind){B_KEY, d[a]};
}
void pad_default(PadMap *m) {
    memset(m->b, 0, sizeof m->b);
#define P(a, s, k, i) m->b[a][s] = (Bind){k, i}
#ifdef HANDHELD                                 /* nur der Analogknueppel, alle Knoepfe sind Tasten */
    if (m->raw) { for (int i = 0; i < 4; i++) P(i, 0, B_AXIS, 3 - i); return; }
#endif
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
    P(A_LSHIFT, 0, B_AXIS, SDL_CONTROLLER_AXIS_TRIGGERLEFT * 2); P(A_RSHIFT, 0, B_AXIS, SDL_CONTROLLER_AXIS_TRIGGERRIGHT * 2);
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
            {SDL_SCANCODE_KP_ENTER, "Enter (Ziffern)"}, {SDL_SCANCODE_ESCAPE, "Esc"}, {SDL_SCANCODE_BACKSPACE, "Rücktaste"}, {SDL_SCANCODE_DELETE, "Entf"}, {SDL_SCANCODE_SCROLLLOCK, "Rollen"}, {SDL_SCANCODE_TAB, "Tab"}};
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
    static const int fresh[] = {A_AUTO, A_SAVE, A_LOAD, A_KBD, A_LSHIFT, A_RSHIFT};
    for (int i = 0; i < 6; i++) for (int s = 0; s < 2; s++)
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
static int old_source, old_port1;            /* spielunabhaengig; gelten fuer Spiele ohne eigene Zeile */
static struct { const char *name; int *v, lo, hi; } numbers[] = {
    {"vollbild", &set.fullscreen, 0, 1}, {"vsync", &set.vsync, 0, 1}, {"seitenverhaeltnis", &set.aspect, 0, ASPECT_N - 1}, {"ganzzahlig", &set.integer, 0, 1},
    {"lautstaerke", &set.volume, 0, 100}, {"port1", &old_port1, 0, 1}, {"eingabe", &old_source, 0, 2}, {"breitbild", &set.wide, -1, 1},
    {"verlauf", &set.sky, -1, 1}, {"glaetten", &set.smooth, -1, 16}, {"dauerfeuer", &set.autofire, 0, 3}, {"platz", &set.slot, 1, SLOTS}, {"hd", &set.scale, -1, 4}, {"startmenue", &set.start, 0, 1}, {"leistungsanzeige", &set.perf, -1, 2}, {"aufzeichnen", &set.record, -1, 1}, {"weiterlernen", &set.learn, 0, 1}};
/* Steuerung je Spiel: "spiel <Kennung> eingabe port1 spieler maus geraete..."; Zeilen anderer Spiele bleiben stehen */
static char others[200][120];
static int n_others;
static int game_line(const char *line) {
    unsigned long long id;
    int v[4], w[DEVICES], used = 0;
    if (sscanf(line, "spiel %llx %d %d %d %d%n", &id, v, v + 1, v + 2, v + 3, &used) != 5) return 0;
    if (id != disk_hash()) { if (n_others < 200) snprintf(others[n_others++], sizeof *others, "%s", line); return 0; }
    for (int i = 0; i < DEVICES; i++) { int n = 0; if (sscanf(line + used, "%d%n", &w[i], &n) != 1 || w[i] < 0 || w[i] > WHO_OFF) return 0; used += n; }
    if (v[0] < 0 || v[0] > SRC_RAW || v[1] & ~1 || v[2] < 0 || v[2] > 4 || v[3] & ~1) return 0;
    set.source = v[0]; set.port1 = v[1]; set.players = v[2]; set.mouse = v[3];
    memcpy(set.who, w, sizeof set.who);
    return 1;
}
#define N_NUMBERS (int)(sizeof numbers / sizeof *numbers)
static void game_defaults(void) {
    set.source = old_source; set.port1 = old_port1;
    if (game.input >= 0 && set.source != SRC_PAD) set.source = game.input == SRC_ALL ? set.source : game.input;
    if (game.port1 >= 0) set.port1 = game.port1;
    if (game.mouse >= 0) set.mouse = game.mouse;
}
void settings_load(void) {
    char path[512], line[300], a[40], guid[40];
    set = (Settings){.volume = 100, .vsync = 1, .slot = 1, .start = 1, .perf = -1, .record = -1, .learn = 1, .wide = -1, .sky = -1, .smooth = -1, .scale = -1};
    keys_default();
    keys2_default();
    n_others = old_source = old_port1 = 0;
    int own = 0;
    config_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f) { game_defaults(); return; }
    while (fgets(line, sizeof line, f)) {
        int v, s, k, i, raw;
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "spiel ", 6)) { if (game_line(line)) own = 1; continue; }
        if (sscanf(line, "taste2 %39s %d %d", a, &k, &i) == 3) {
            for (int n = 0; n < A_STICK; n++) if (!strcmp(a, action_id[n]) && i >= 0 && i < SDL_NUM_SCANCODES) set.key2[n] = (Bind){k == B_KEY ? B_KEY : B_NONE, i};
            continue;
        }
        if (!strncmp(line, "audio ", 6)) { snprintf(set.audio, sizeof set.audio, "%s", line + 6); continue; }
        if (!strncmp(line, "netz ", 5)) { snprintf(set.address, sizeof set.address, "%.63s", line + 5); continue; }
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
    if (!own) game_defaults();
    if (set.smooth == 1 || (set.smooth > 0 && set.smooth & (set.smooth - 1))) set.smooth = 4;   /* frueher nur an/aus */
}
void settings_save(void) {
    char path[512], tmp[520];
    config_path(path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.neu", path);
    FILE *f = fopen(tmp, "w");
    if (!f) { perror(tmp); return; }
    fprintf(f, "spiel %016llx %d %d %d %d", (unsigned long long)disk_hash(), set.source, set.port1, set.players, set.mouse);
    for (int i = 0; i < DEVICES; i++) fprintf(f, " %d", set.who[i]);
    fprintf(f, "\n");
    for (int i = 0; i < n_others; i++) fprintf(f, "%s\n", others[i]);
    for (int n = 0; n < N_NUMBERS; n++)
        fprintf(f, "%s %d\n", numbers[n].name, *numbers[n].v);
    for (int a = 0; a < A_STICK; a++) fprintf(f, "taste2 %s %d %d\n", action_id[a], set.key2[a].kind, set.key2[a].id);
    if (*set.audio) fprintf(f, "audio %s\n", set.audio);
    if (*set.address) fprintf(f, "netz %s\n", set.address);
    if (*set.guid) fprintf(f, "controller %s\ncontrollername %s\n", set.guid, set.pad_name);
    for (int a = 0; a < A_N; a++) for (int s = 0; s < 2; s++) fprintf(f, "taste %s %d %d %d\n", action_id[a], s, set.key[a][s].kind, set.key[a][s].id);
    for (int m = 0; m < n_maps; m++) for (int a = 0; a < A_N; a++) for (int s = 0; s < 2; s++)
        fprintf(f, "pad %s %d %s %d %d %d\n", maps[m].guid, maps[m].raw, action_id[a], s, maps[m].b[a][s].kind, maps[m].b[a][s].id);
    if (fclose(f) || file_replace(tmp, path)) perror(path);
}

/* -- Controller -------------------------------------------------------- */
void pad_rest(Pad *p) {
    SDL_JoystickUpdate();
    for (int i = 0; i < 16; i++) p->rest[i] = p->gc ? (i < SDL_CONTROLLER_AXIS_MAX ? SDL_GameControllerGetAxis(p->gc, i) : 0) : i < SDL_JoystickNumAxes(p->j) ? SDL_JoystickGetAxis(p->j, i) : 0;
}
/* SDL meldet auf der Switch keinen Controller als angesteckt: alle acht Plaetze stehen von Anfang an bereit und werden hier geoeffnet */
void pads_start(void) {
#ifdef __SWITCH__
    for (int i = 0; i < SDL_NumJoysticks(); i++) { SDL_Event e = {0}; e.type = SDL_JOYDEVICEADDED; e.jdevice.which = i; pads_event(&e); }
    fprintf(stderr, "Controller: %d Plaetze\n", n_pads);
#endif
}
void pads_event(const SDL_Event *e) {
    if (e->type == SDL_JOYDEVICEADDED && n_pads < PADS) {
        Pad p = {0};
        int i = e->jdevice.which;
        SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(i);
        for (int k = 0; k < n_pads; k++) if (id >= 0 && pads[k].id == id) return;
        if (SDL_IsGameController(i) && (p.gc = SDL_GameControllerOpen(i))) p.j = SDL_GameControllerGetJoystick(p.gc);
        else p.j = SDL_JoystickOpen(i);
        if (!p.j) return;
#ifndef HANDHELD
        if (!p.gc && SDL_JoystickNumButtons(p.j) < 1) { SDL_JoystickClose(p.j); return; }
#endif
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
#ifdef __SWITCH__                               /* SDL nennt den unteren Knopf A, auf der Switch steht dort B: im Menue gilt die Aufschrift */
        enum { YES = SDL_CONTROLLER_BUTTON_B, NO = SDL_CONTROLLER_BUTTON_A };
#else
        enum { YES = SDL_CONTROLLER_BUTTON_A, NO = SDL_CONTROLLER_BUTTON_B };
#endif
        if (bound(&pads[k], (Bind){B_BUTTON, YES})) v |= 16;
        if (bound(&pads[k], (Bind){B_BUTTON, NO})) v |= 32;
        if (bound(&pads[k], d.b[A_MENU][0]) || bound(&pads[k], d.b[A_MENU][1])) v |= 64;
        if (v) last_pad = k;
    }
    return v;
}

/* -- Dauerfeuer --------------------------------------------------------- */
const int fire_rates[4] = {0, 5, 8, 12};
int fire_rate;
static u8 pulse(int who, u8 stick, int rate) {
    static int held[4];
    if (!(stick & 16) || rate <= 0) { held[who] = 0; return stick; }
    int period = 50 / rate < 2 ? 2 : 50 / rate;
    return held[who]++ % period < (period + 1) / 2 ? stick : stick & ~16;    /* erster Schuss sofort */
}
u8 fire_pulse(u8 stick, int rate) { return pulse(0, stick, rate); }

/* -- Wer steuert wen? --------------------------------------------------- */
const char *source_name(int source) {
    static const char *n[] = {"Tastatur + Controller", "Nur Tastatur (Joystick)", "Nur Controller", "Amiga-Tastatur, kein Joystick"};
    return n[source & 3];
}
static int keyboard_used(void) {              /* fehlt der gewaehlte Controller, springt die Tastatur ein */
    if (set.source == SRC_RAW) return 0;
    if (set.source != SRC_PAD) return 1;
    for (int k = 0; k < n_pads; k++) if (used(&pads[k])) return 0;
    return 1;
}
/* Automatisch: mehrere Spieler erst, wenn das Spiel sie kennt und mindestens zwei Controller da sind; sonst steuern alle Geraete Spieler 1 */
int players_now(void) {
    if (net_state == NET_PLAYING) return 1;      /* alle Geraete hier sind ein Mitspieler */
    if (set.players) return set.players;
    int most = game.players > 0 ? game.players : 1;
    if (set.source != SRC_ALL || n_pads < 2) return 1;
    return n_pads < most ? n_pads : most;
}
/* Geraet 0 Tastatur, 1 zweite Belegung, ab 2 Controller. Ohne feste Zuordnung bekommen die Controller der Reihe nach
   einen Spieler; reichen sie nicht fuer alle, uebernimmt die Tastatur die uebrigen Plaetze */
int device_player(int dev) {
    int pad = dev - 2, w = set.who[dev], players = players_now();
    if (pad >= n_pads || (pad >= 0 && !used(&pads[pad])) || (pad < 0 && !keyboard_used()) || w == WHO_OFF) return -1;
    if (w) return w - 1;
    if (players < 2) return dev == 1 ? -1 : 0;
    int n = set.source == SRC_ALL ? n_pads : set.source == SRC_PAD ? 1 : 0;
    if (set.source == SRC_PAD) return 0;
    if (n >= players) return pad >= 0 ? pad % players : dev ? -1 : 0;
    return pad >= 0 ? pad + 1 : !dev ? 0 : n + 1 < players ? n + 1 : -1;
}

/* -- Spiel ------------------------------------------------------------- */
static int amiga_key(const SDL_Keysym *k) {
    static const u8 az[26] = {0x20, 0x35, 0x33, 0x22, 0x12, 0x23, 0x24, 0x25, 0x17, 0x26, 0x27, 0x28, 0x37,
                              0x36, 0x18, 0x19, 0x10, 0x13, 0x21, 0x14, 0x16, 0x34, 0x11, 0x32, 0x15, 0x31};
    static const struct { short s, c; } more[] = {
        {SDL_SCANCODE_GRAVE, 0x00}, {SDL_SCANCODE_MINUS, 0x0B}, {SDL_SCANCODE_EQUALS, 0x0C}, {SDL_SCANCODE_BACKSLASH, 0x0D}, {SDL_SCANCODE_LEFTBRACKET, 0x1A},
        {SDL_SCANCODE_RIGHTBRACKET, 0x1B}, {SDL_SCANCODE_SEMICOLON, 0x29}, {SDL_SCANCODE_APOSTROPHE, 0x2A}, {SDL_SCANCODE_NONUSHASH, 0x2B},
        {SDL_SCANCODE_NONUSBACKSLASH, 0x30}, {SDL_SCANCODE_COMMA, 0x38}, {SDL_SCANCODE_PERIOD, 0x39}, {SDL_SCANCODE_SLASH, 0x3A},
        {SDL_SCANCODE_KP_0, 0x0F}, {SDL_SCANCODE_KP_1, 0x1D}, {SDL_SCANCODE_KP_2, 0x1E}, {SDL_SCANCODE_KP_3, 0x1F}, {SDL_SCANCODE_KP_4, 0x2D},
        {SDL_SCANCODE_KP_5, 0x2E}, {SDL_SCANCODE_KP_6, 0x2F}, {SDL_SCANCODE_KP_7, 0x3D}, {SDL_SCANCODE_KP_8, 0x3E}, {SDL_SCANCODE_KP_9, 0x3F},
        {SDL_SCANCODE_KP_PERIOD, 0x3C}, {SDL_SCANCODE_KP_MINUS, 0x4A}, {SDL_SCANCODE_KP_PLUS, 0x5E}, {SDL_SCANCODE_KP_MULTIPLY, 0x5D}, {SDL_SCANCODE_KP_DIVIDE, 0x5C},
        {SDL_SCANCODE_SPACE, 0x40}, {SDL_SCANCODE_BACKSPACE, 0x41}, {SDL_SCANCODE_TAB, 0x42}, {SDL_SCANCODE_KP_ENTER, 0x43}, {SDL_SCANCODE_RETURN, 0x44},
        {SDL_SCANCODE_ESCAPE, 0x45}, {SDL_SCANCODE_DELETE, 0x46}, {SDL_SCANCODE_UP, 0x4C}, {SDL_SCANCODE_DOWN, 0x4D}, {SDL_SCANCODE_RIGHT, 0x4E},
        {SDL_SCANCODE_LEFT, 0x4F}, {SDL_SCANCODE_INSERT, 0x5F}, {SDL_SCANCODE_HELP, 0x5F}, {SDL_SCANCODE_LSHIFT, 0x60}, {SDL_SCANCODE_RSHIFT, 0x61},
        {SDL_SCANCODE_CAPSLOCK, 0x62}, {SDL_SCANCODE_LCTRL, 0x63}, {SDL_SCANCODE_RCTRL, 0x63}, {SDL_SCANCODE_LALT, 0x64}, {SDL_SCANCODE_RALT, 0x65},
        {SDL_SCANCODE_LGUI, 0x66}, {SDL_SCANCODE_RGUI, 0x67}};
    int s = k->scancode;
    if (k->sym >= SDLK_a && k->sym <= SDLK_z) return az[k->sym - SDLK_a];       /* Buchstaben nach Beschriftung, damit Y und Z stimmen */
    if (s >= SDL_SCANCODE_A && s <= SDL_SCANCODE_Z) return az[s - SDL_SCANCODE_A];
    if (s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_0) return 1 + s - SDL_SCANCODE_1;
    if (s >= SDL_SCANCODE_F1 && s <= SDL_SCANCODE_F10) return 0x50 + s - SDL_SCANCODE_F1;
    for (unsigned i = 0; i < sizeof more / sizeof *more; i++) if (more[i].s == s) return more[i].c;
    return -1;
}
static void send_key(int code, int down) { if (key_down[code] != down) { key_down[code] = down; if (net_state == NET_PLAYING) net_key(code, down); else key_event(code, down); } }
static int is_key(int action, int scancode) { return (set.key[action][0].kind && set.key[action][0].id == scancode) || (set.key[action][1].kind && set.key[action][1].id == scancode); }
void input_key(const SDL_KeyboardEvent *k) {
    if (k->repeat) return;
    int down = k->type == SDL_KEYDOWN, code = amiga_key(&k->keysym), s = k->keysym.scancode;
    if (device_player(1) >= 0) for (int a = 0; a < A_STICK; a++) if (set.key2[a].kind && set.key2[a].id == s) {
        if (down) latched2 |= 1 << a;
        if (k->keysym.sym >= SDLK_a && k->keysym.sym <= SDLK_z && code >= 0) send_key(code, down);     /* Woerter und Namen lassen sich weiter tippen */
        return;
    }
    for (int a = 0; a < A_N; a++) {
        if (a < A_STICK ? device_player(0) < 0 : a != A_KBD && a != A_MENU && !keyboard_used()) continue;
        if (is_key(a, s)) { if (down) latched |= 1 << a; return; }
    }
    if (code >= 0) send_key(code, down);     /* alles Unbelegte geht als Amiga-Taste ans Spiel */
}
static void sticks_clear(void) {
    if (net_state == NET_PLAYING) net_stick(0, 0); else memset(joy, 0, 4);
    for (int p = 0; p < 4; p++) pulse(p, 0, 0);
}
static int tap_code, tap_left;
void input_tap(int code) { tap_code = code; tap_left = 12; }        /* erst eine kurze Pause, dann sechs Bilder gedrueckt */
void input_release(void) {
    for (int c = 0; c < 128; c++) if (key_down[c]) send_key(c, 0);
    memset(act_down, 0, sizeof act_down);
    sticks_clear();
    latched = latched2 = 0;
    swallow = 1;
}
/* Richtungen bewegen den Mauszeiger, erst langsam, gehalten schneller */
static int held[2];
static void steer(int p, u8 stick, u8 *x, u8 *y) {
    if (!(stick & 15)) { held[p] = 0; return; }
    int v = 1 + held[p]++ / 5;
    if (v > 7) v = 7;
    *x += (stick & 8 ? v : 0) - (stick & 4 ? v : 0);
    *y += (stick & 2 ? v : 0) - (stick & 1 ? v : 0);
}
/* Spieler 1 sitzt ueblicherweise an Anschluss 2, Spieler 3 und 4 am Vier-Spieler-Adapter; im Mausbetrieb Spieler 1 an der Maus */
static void to_ports(const u8 stick[4], int mouse, int port1) {
    int swap = port1 || mouse;
    memset(joy, 0, 4);
    for (int p = 0; p < 4; p++) {
        u8 j = stick[p];
        if (mouse && p < 2) {
            if (p) steer(1, j, &mouse2_x, &mouse2_y); else steer(0, j, &mouse_x, &mouse_y);
            j &= 48;
        }
        joy[p > 1 ? p : swap ? p : !p] = j;
    }
}
void input_net_reset(void) { memset(held, 0, sizeof held); }
void input_net(const NetInput in[NET_MAX], int n, const NetRules *r) {
    int seats = game.players > 1 ? game.players : 1;     /* kennt das Spiel nur einen, steuern alle gemeinsam */
    u8 stick[4] = {0};
    int two = r->mouse && n > 1 && seats > 1, left = 0, right = 0;
    for (int k = 0; k < NET_MAX; k++) {
        int p = k % seats;
        stick[p] |= in[k].stick;
        for (int i = 0; i < in[k].n_keys; i++) key_event(in[k].keys[i] & 127, !(in[k].keys[i] & 128));
        if (p == 0 || !two) { mouse_x += in[k].dx; mouse_y += in[k].dy; left |= in[k].buttons & 1; right |= in[k].buttons & 2; }
        else if (p == 1) {
            mouse2_x += in[k].dx; mouse2_y += in[k].dy;
            if (in[k].buttons & 1) stick[1] |= 16;
            if (in[k].buttons & 2) stick[1] |= 32;
        }
    }
    to_ports(stick, r->mouse, r->port1);
    mouse2_on = two;
    if (left) joy[0] |= 16;
    if (right) joy[0] |= 32;
}
int input_poll(void) {
    if (tap_left) { tap_left--; if (tap_left == 6) send_key(tap_code, 1); if (!tap_left) send_key(tap_code, 0); }
    static const int code[A_N] = {[A_SPACE] = 0x40, [A_ESC] = 0x45, [A_RETURN] = 0x44, [A_LSHIFT] = 0x60, [A_RSHIFT] = 0x61};
    const u8 *k = SDL_GetKeyboardState(0);
    u8 now_down[A_N] = {0}, stick[4] = {0}, turbo[4] = {0};
    int any = 0, todo = DO_NOTHING, kb = keyboard_used(), p1 = device_player(0), p2 = device_player(1);
    for (int a = 0; a < A_N; a++) for (int s = 0; s < 2; s++) {
        if (!set.key[a][s].kind || !k[set.key[a][s].id]) continue;
        int taken = 0;                       /* die zweite Belegung geht vor */
        for (int i = 0; p2 >= 0 && i < A_STICK; i++) taken |= set.key2[i].kind && set.key2[i].id == set.key[a][s].id;
        if (taken) continue;
        if (a < A_STICK) { if (p1 >= 0) stick[p1] |= 1 << a, any = 1; }
        else if (a == A_AUTO) { if (p1 >= 0) turbo[p1] = 1, any = 1; }
        else if (kb || a == A_KBD || a == A_MENU) now_down[a] = 1;
    }
    if (p2 >= 0) for (int a = 0; a < A_STICK; a++) if (set.key2[a].kind && k[set.key2[a].id]) stick[p2] |= 1 << a, any = 1;
    for (int p = 0; p < n_pads; p++) {
        int who = device_player(2 + p), off = set.source == SRC_KEYBOARD || set.source == SRC_RAW;     /* dann zaehlt auch die Menuetaste nicht */
        if (!off) for (int a = 0; a < A_N; a++) for (int s = 0; s < 2; s++) if ((who >= 0 || a == A_MENU) && bound(&pads[p], pads[p].map->b[a][s])) {
            last_pad = p;
            if (a < A_STICK) stick[who] |= 1 << a, any = 1;
            else if (a == A_AUTO) turbo[who] = 1, any = 1;
            else now_down[a] = 1;
        }
    }
    int buttons = SDL_GetMouseState(0, 0);
    for (int a = 0; a < A_N; a++) any |= now_down[a];
    if (swallow) { if (any || buttons & (SDL_BUTTON_LMASK | SDL_BUTTON_RMASK)) return 0; swallow = 0; }
    for (int a = 0; a < A_N; a++) if (latched >> a & 1) {      /* zwischen zwei Bildern nur kurz gedrueckt */
        if (a < A_STICK) { if (p1 >= 0) stick[p1] |= 1 << a; } else if (a == A_AUTO) { if (p1 >= 0) turbo[p1] = 1; } else now_down[a] = 1;
    }
    if (p2 >= 0) stick[p2] |= latched2;
    latched = latched2 = 0;
#define PRESSED(a) (now_down[a] && !act_down[a])
    if (PRESSED(A_KBD)) todo = DO_SOURCE;
    if (PRESSED(A_LOAD)) todo = DO_LOAD;
    if (PRESSED(A_SAVE)) todo = DO_SAVE;
    if (PRESSED(A_MENU)) todo = DO_MENU;
    for (int a = 0; a < A_N; a++) if (code[a] && now_down[a] != act_down[a]) send_key(code[a], now_down[a]);
    memcpy(act_down, now_down, sizeof act_down);
    for (int p = 0; p < 4; p++) {
        int rate = set.autofire ? fire_rates[set.autofire] : fire_rate;
        if (turbo[p]) stick[p] |= 16, rate = rate ? rate : fire_rates[2];
        stick[p] = pulse(p, stick[p], rate);
    }
    if (net_state == NET_PLAYING) {
        net_stick(stick[0], (buttons & SDL_BUTTON_LMASK || now_down[A_MOUSE] ? 1 : 0) | (buttons & SDL_BUTTON_RMASK ? 2 : 0));
        return todo;
    }
    to_ports(stick, set.mouse, set.port1);
    mouse2_on = set.mouse && players_now() > 1;
    if (buttons & SDL_BUTTON_LMASK || now_down[A_MOUSE]) joy[0] |= 16;
    if (buttons & SDL_BUTTON_RMASK) joy[0] |= 32;
    return todo;
}
