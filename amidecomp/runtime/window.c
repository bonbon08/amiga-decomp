/* Fenster, Tonausgabe und Spielschleife */
#include <math.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include "ui.h"
#include "state.h"
#include "profile.h"
#include "net.h"
#include "script.h"
#include "learn.h"
#include "recomp.h"
#include "platform.h"

static SDL_AudioDeviceID dev;
static i16 mix[8192][2];

static void audio_open(void) {
    SDL_AudioSpec want = {.freq = AUDIO_RATE, .format = AUDIO_S16SYS, .channels = 2, .samples = 512};
#ifdef HANDHELD
    want.callback = old_callback();
#endif
    if (dev) SDL_CloseAudioDevice(dev);
    dev = SDL_OpenAudioDevice(*set.audio ? set.audio : 0, 0, &want, 0, 0);
    if (!dev && *set.audio) {                 /* gespeichertes Geraet nicht da: Standardgeraet nehmen */
        fprintf(stderr, "Ton: %s nicht verfuegbar, nehme das Standardgeraet\n", set.audio);
        dev = SDL_OpenAudioDevice(0, 0, &want, 0, 0);
    }
    audio_ok = dev != 0;
    if (!dev) fprintf(stderr, "Ton: %s\n", SDL_GetError()); else SDL_PauseAudioDevice(dev, 0);
}
static void audio_frame(int mute) {
    int n = audio_take(mix[0], 8192);
    if (!dev || mute) return;
    int queued = SDL_GetQueuedAudioSize(dev) / 4;
    if (queued > AUDIO_RATE / 6) return;      /* Rueckstand begrenzen, sonst hinkt der Ton nach */
    if (!queued) { static const i16 gap[AUDIO_RATE / 20][2]; SDL_QueueAudio(dev, gap, sizeof gap); }
    int gain = set.volume * set.volume * 256 / 10000 / (starting ? 3 : 1);
    for (int i = 0; i < n * 2; i++) mix[0][i] = mix[0][i] * gain >> 8;
    SDL_QueueAudio(dev, mix, n * 4);
}
static void audio_tone(void) {
    if (!dev) return;
    static i16 t[AUDIO_RATE / 3][2];
    int n = AUDIO_RATE / 3;
    for (int i = 0; i < n; i++) {
        float fade = i < 500 ? i / 500.0f : i > n - 2000 ? (n - i) / 2000.0f : 1;
        t[i][0] = t[i][1] = sinf(i * 6.2831853f * 440 / AUDIO_RATE) * 9000 * fade * set.volume * set.volume / 10000;
    }
    SDL_ClearQueuedAudio(dev);
    SDL_QueueAudio(dev, t, sizeof t);
}
static SDL_FRect picture(SDL_Renderer *r, int tw, int th) {
    static const float ratio[ASPECT_N] = {0, 4 / 3.0f, 16 / 10.0f, 16 / 9.0f, 21 / 9.0f, 0};
    int w, h;
    SDL_GetRendererOutputSize(r, &w, &h);
    if (set.aspect == ASPECT_FILL) return (SDL_FRect){0, 0, w, h};
    float a = set.aspect ? ratio[set.aspect] : (float)tw / th, ph = h, pw = h * a;
    if (pw > w) pw = w, ph = w / a;
    if (set.integer) {                        /* Hoehe als ganzes Vielfaches der Amiga-Zeilen */
        int lines = rm_scale ? th / rm_scale : FB_H, k = ph / lines;
        if (k > 0) ph = k * lines, pw = ph * a;
    }
    return (SDL_FRect){(int)((w - pw) / 2), (int)((h - ph) / 2), pw, ph};
}
static void apply_window(SDL_Window *w) {
#ifdef __SWITCH__                               /* fuellt immer den Bildschirm; SDLs Vollbild zeigt dort nur einen Ausschnitt */
    (void)w;
    return;
#endif
    if (SDL_SetWindowFullscreen(w, set.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0)) fprintf(stderr, "Vollbild: %s\n", SDL_GetError());
}
/* Meldung unten im Bild */
static char toast[200];
static int toast_left;
static int unsaved, played;                  /* neu begonnenes Spiel; Bilder seit dem Start */
/* Beim Verlassen von selbst sichern. Ein kurzer Blick in ein neues Spiel ueberschreibt den letzten Stand nicht */
static void keep_state(void) {
    char path[1000];
    if (starting || net_state == NET_PLAYING || !played || crashed || (unsaved && played < 1500 && state_exists(0))) return;
    state_path(0, path, sizeof path);
    const char *err = state_save(path);
    if (err) fprintf(stderr, "Stand zum Weitermachen: %s\n", err);
    played = 0;
}
static int state_action(int save, int slot) {
    char path[1000];
    state_path(slot, path, sizeof path);
    const char *err = save ? state_save(path) : state_load(path);
    if (!save && !err) unsaved = 0, played = 1;
    if (!slot) snprintf(toast, sizeof toast, err ? "Weitermachen geht nicht: %s" : "Weiter geht's", err);
    else if (err) snprintf(toast, sizeof toast, "Platz %d: %s", slot, err);
    else snprintf(toast, sizeof toast, "Platz %d %s", slot, save ? "gespeichert" : "geladen");
    toast_left = 100;
    if (!save && !err && dev) SDL_ClearQueuedAudio(dev);
    return !err;
}
/* -- Vorfuehrung hinter dem Startmenue: gespeicherter Anfang und Eingabeskript, sonst laeuft der Vorspann des Spiels -- */
extern const char *demo_state, *demo_input;
extern int start_menu;
static int demo_on;
extern int no_picture;
static void demo_begin(void) {
    disks_order(0);
    disks_fresh(1);
    amiga_boot();
    memset(joy, 0, 4);
    mouse2_on = 0;
    demo_on = demo_input && script_load(demo_input);
    if (demo_on && demo_state) { const char *e = state_load(demo_state); if (e) { fprintf(stderr, "Vorfuehrung: %s\n", e); demo_on = 0; amiga_boot(); } }
    if (demo_on) script_seek(frame_count);
}
static void demo_frame(void) {
    if (crashed || (demo_on && frame_count >= script_end())) demo_begin();
    for (int k = 0; k < 4; k++) {
        u8 stick[2] = {0, 0};
        static i16 skip[8192][2];
        if (k) audio_take(skip[0], 8192);
        if (demo_on) { script_step(frame_count, stick); joy[0] = stick[0]; joy[1] = stick[1]; }
        skipping = k > 0;
        amiga_frame();
        skipping = 0;
        if (!amiga_loading()) break;
    }
}
static int view[4];                           /* eigene Bildeinstellungen; im Netzwerkspiel gibt der Gastgeber das Breitbild vor */
static void own_view(void) { if (rm_wide != view[1] || rm_scale != view[0]) rm_set(view[0], view[1], view[2], view[3]); }
/* Vor dem Spiel: einbauen, was der Interpreter beim letzten Mal ausfuehren musste. Liefert 0, wenn das Fenster geschlossen wurde */
extern int keep_learning;
extern char **self_args;
static int learn_screen(SDL_Renderer *r) {
    if (!learn_needed() || !learn_build()) return 1;
    char text[300] = "Suche Neues", line[400];
    u64 t0 = SDL_GetTicks64();
    while (learn_poll(text, sizeof text)) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            pads_event(&e);
            if (e.type == SDL_QUIT) { learn_stop(); return 0; }
            if (e.type == SDL_KEYDOWN && e.key.keysym.scancode == SDL_SCANCODE_ESCAPE) { learn_stop(); return 1; }
        }
        int w, h;
        SDL_GetRendererOutputSize(r, &w, &h);
        SDL_SetRenderDrawColor(r, 20, 26, 40, 255);
        SDL_RenderClear(r);
        const char *head = "Neu Gelerntes wird eingebaut";
        float k = h / 20.0f / FONT_H;
        if (k * FONT_W * 60 > w) k = w / 60.0f / FONT_W;
        ui_text(r, (w - ui_columns(head) * FONT_W * k) / 2, h / 2 - 2 * FONT_H * k, k, 0xE0A030, head);
        snprintf(line, sizeof line, "%s · %d s", text, (int)((SDL_GetTicks64() - t0) / 1000));
        ui_text(r, (w - ui_columns(line) * FONT_W * k) / 2, h / 2, k, 0xC8D0DC, line);
        ui_banner(r, "Esc: überspringen, beim nächsten Start geht es weiter");
        SDL_RenderPresent(r);
        SDL_Delay(30);
    }
    fprintf(stderr, "Gelerntes: %s\n", text);
    if (!strncmp(text, "Einbauen ging", 13)) snprintf(toast, sizeof toast, "%s", text), toast_left = 300;
    return 1;
}
int window_main(const char *disk, int scale) {
#ifdef SDL_HINT_APP_NAME
    SDL_SetHint(SDL_HINT_APP_NAME, "amidecomp");
#endif
#ifdef __SWITCH__
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
#endif
    if (SDL_Init(SDL_INIT_VIDEO)) { SDL_Log("%s", SDL_GetError()); return 1; }
    if (SDL_InitSubSystem(SDL_INIT_AUDIO)) fprintf(stderr, "Ton: %s\n", SDL_GetError());
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER)) fprintf(stderr, "Controller: %s\n", SDL_GetError());
    settings_load();
    pads_start();
    if (set.scale >= 0 || set.wide >= 0) {
#define SAVED(f, now) (set.f >= 0 ? set.f : now)
        int s = rm_has_pack() ? rm_scale : SAVED(scale, rm_scale);
        rm_set(s, SAVED(wide, rm_wide) && rm_has_profile(), SAVED(sky, rm_sky), SAVED(smooth, rm_smooth));
    }
#ifdef HANDHELD                                 /* Vergroessern und Glaetten schafft das Geraet nicht; den Bildschirm fuellt der Grafikchip */
    if (!rm_has_pack()) rm_set(rm_wide || rm_sky, rm_wide, rm_sky, 0);
#endif
    const char *name = strrchr(disk, '/');
    char title[300];
    snprintf(title, sizeof title, "%s - " MENU_KEY ": Einstellungen", *game.name ? game.name : name ? name + 1 : disk);
    int across = (rm_wide ? 1152 : FB_W) * scale, down = (rm_wide ? 648 : FB_H * 2) * scale;
    platform_window(&across, &down);
    SDL_Window *w = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, across, down, SDL_WINDOW_RESIZABLE);
    SDL_Renderer *r = w ? SDL_CreateRenderer(w, -1, 0) : 0;
    if (!r) { SDL_Log("%s", SDL_GetError()); return 1; }
    ui_init(r);
#ifdef HANDHELD
    set.fullscreen = 1;
#endif
    if (set.fullscreen) apply_window(w);
    if (keep_learning && set.learn) {
        if (!learn_screen(r)) { SDL_Quit(); return 0; }
        learn_load();
        learn_begin();
    }
    audio_open();
    SDL_Texture *t = 0;
    int tw = 0, th = 0, t_scale = -1, shown = 0, mouse_seen = 0;
    u64 start = SDL_GetTicks64(), n = 0;
    int was = net_state, late = 0, reload = 0, dropped = 0;        /* dropped: nicht gezeichnete Bilder in Folge */
    unsaved = 1;
    if (start_menu && set.start) { menu_start(); demo_begin(); }
    for (int run = 1; run;) {
        SDL_Event e;
        int todo = DO_NOTHING, step = 0;
#define DO(what) do { \
        switch (what) { \
        case DO_CLOSE: menu_open = 0; input_release(); break; \
        case DO_RESTART: \
            menu_open = 0; input_release(); \
            unsaved = 1; played = 0; \
            if (net_state == NET_PLAYING) net_start((NetRules){0}); else { if (net_state == NET_OFF) disks_fresh(0); amiga_boot(); } \
            break; \
        case DO_PLAY: input_release(); unsaved = 1; played = 0; menu_open = starting = shown = 0; disks_order(menu_variant()); disks_fresh(0); amiga_boot(); if (dev) SDL_ClearQueuedAudio(dev); break; \
        case DO_TITLE: input_release(); keep_state(); net_leave(); recomp_base_only(0); was = NET_OFF; own_view(); menu_start(); demo_begin(); if (dev) SDL_ClearQueuedAudio(dev); break; \
        case DO_NET: disks_order(menu_variant()); net_start((NetRules){.mouse = set.mouse, .port1 = set.port1, .wide = rm_wide}); break; \
        case DO_QUIT: run = 0; break; \
        case DO_RELOAD: run = 0; reload = 1; break; \
        case DO_STEP: step = 1; break; \
        case DO_AUDIO: audio_open(); audio_tone(); break; \
        case DO_TONE: audio_tone(); break; \
        case DO_WINDOW: apply_window(w); break; \
        case DO_MENU: input_release(); menu_show(); if (dev) SDL_ClearQueuedAudio(dev); break; \
        case DO_SAVE: case DO_LOAD: case DO_CONTINUE: \
            if (net_state == NET_PLAYING) { snprintf(toast, sizeof toast, "Speicherstände gehen im Netzwerkspiel nicht"); toast_left = 100; break; } \
            if (starting) { \
                disks_fresh(0); amiga_boot(); input_release(); \
                if (state_action(0, (what) == DO_CONTINUE ? 0 : set.slot)) menu_open = starting = 0, shown = 1000; else { demo_begin(); menu_note(toast); toast_left = 0; } \
                break; \
            } \
            menu_open = 0; input_release(); state_action((what) == DO_SAVE, set.slot); break; \
        case DO_SOURCE: \
            input_release(); \
            set.source = set.source == SRC_ALL ? SRC_KEYBOARD : set.source == SRC_KEYBOARD ? SRC_RAW : SRC_ALL; \
            snprintf(toast, sizeof toast, "Eingabe: %s", source_name(set.source)); toast_left = 100; settings_save(); break; \
        } } while (0)
        while (SDL_PollEvent(&e)) {
            pads_event(&e);
            if (e.type == SDL_QUIT) run = 0;
            else if (e.type == SDL_DROPFILE) {
                if (starting && net_state == NET_OFF) { todo = menu_drop(e.drop.file); DO(todo); }
                else { snprintf(toast, sizeof toast, "Spielstände und Mods nimmt das Startmenü an: " MENU_KEY ", „Zum Startmenü“"); toast_left = 250; }
                SDL_free(e.drop.file);
            }
            else if (e.type == SDL_KEYDOWN && !e.key.repeat && e.key.keysym.scancode == SDL_SCANCODE_F11) { set.fullscreen ^= 1; apply_window(w); settings_save(); }
            else if (menu_open) { todo = menu_event(&e); DO(todo); }
            else if (e.type == SDL_KEYDOWN && e.key.keysym.scancode == SDL_SCANCODE_F12) { if (!e.key.repeat) DO(DO_MENU); }
            else if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) input_key(&e.key);
            else if (e.type == SDL_MOUSEMOTION) { if (net_state == NET_PLAYING) net_mouse(e.motion.xrel, e.motion.yrel); else mouse_x += e.motion.xrel, mouse_y += e.motion.yrel; mouse_seen = 100; }
        }
        if (menu_open) { todo = menu_tick(); DO(todo); }
        else { todo = input_poll(); DO(todo); }
        if (mouse_seen) mouse_seen--;
        SDL_ShowCursor(menu_open || mouse_seen ? SDL_ENABLE : SDL_DISABLE);
        if (net_state != NET_PLAYING) view[0] = rm_scale, view[1] = rm_wide, view[2] = rm_sky, view[3] = rm_smooth;
        net_poll();
        if (net_state == NET_PLAYING && was != NET_PLAYING) {        /* es geht los */
            net_search_end();
            recomp_base_only(1);
            menu_open = starting = shown = 0;
            input_release();
            if (dev) SDL_ClearQueuedAudio(dev);
            snprintf(toast, sizeof toast, "Netzwerkspiel: du bist Spieler %d von %d · " MENU_KEY ": Menü", net_seat + 1, net_players());
            toast_left = 250;
        }
        const char *news = net_message();
        if (news) { snprintf(toast, sizeof toast, "%s", news); toast_left = 200; }
        if (was == NET_PLAYING && net_state != NET_PLAYING) { recomp_base_only(0); input_release(); own_view(); menu_start(); demo_begin(); }
        if (menu_open && news) { menu_note(news); toast_left = 0; }
        was = net_state;
        int moved = 0;
        if (net_state == NET_PLAYING) {       /* laeuft auch bei offenem Menue weiter, sonst staenden alle */
            if (menu_open) net_stick(0, 0);
            late = net_behind() > net_delay() / 2 + 2 ? late + 1 : 0;
            moved = net_advance();
            if (late > 25 && moved) { static i16 skip[8192][2]; late = 0; audio_take(skip[0], 8192); net_advance(); }
            if (crashed && !net_seat && ++crashed > 100) net_start((NetRules){0});
        } else if (starting) { demo_frame(); moved = 1; }
        else if (!menu_open || step || !t) {  /* im Menue steht das Spiel still */
            amiga_frame();
            /* Laden ohne Ton: vorspulen, solange es in dieses Bild passt */
            skipping = 1;
            for (u64 t0 = SDL_GetTicks64(); !step && amiga_loading() && SDL_GetTicks64() - t0 < 12;) { static i16 skip[8192][2]; audio_take(skip[0], 8192); amiga_frame(); }
            skipping = 0;
            if (crashed && ++crashed > 100) amiga_boot();
            moved = 1;
            played++;
        }
        if (moved) learn_tick();
        if (moved || !t) {
            if (save_failed) { save_failed = 0; snprintf(toast, sizeof toast, "Speichern auf Diskette ging nicht: Ordner nicht beschreibbar"); toast_left = 200; }
            audio_frame(menu_open && !starting && net_state != NET_PLAYING);
            if (!no_picture) {
            int nw = rm_scale ? rm_w : FB_W, nh = rm_scale ? rm_h : FB_H;
            int fresh = !t || nw != tw || nh != th;
            if (fresh) {
                if (t) SDL_DestroyTexture(t);
                SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
                t = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_STREAMING, tw = nw, th = nh);
            }
            if (rm_scale) {                   /* nur geaenderte Zeilen zur Grafikkarte schicken */
                int from, to;
                rm_finish();
                int some = rm_changed(&from, &to);
                if (fresh || t_scale != rm_scale) from = 0, to = th, some = 1;
                if (to > th) to = th;
                if (some && to > from) SDL_UpdateTexture(t, &(SDL_Rect){0, from, tw, to - from}, rm_out + (size_t)from * tw, tw * 4);
            } else SDL_UpdateTexture(t, 0, framebuffer, tw * 4);
            t_scale = rm_scale;
            shown++;
        }
        }
        if (!no_picture) {
        SDL_FRect dst = picture(r, tw, rm_scale ? th : th * 2);
        SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
        SDL_RenderClear(r);
        SDL_RenderCopyF(r, t, 0, &dst);
        if (menu_open) menu_draw(r);
        else if (toast_left) { toast_left--; ui_banner(r, toast); }
        else if (net_lag() > 700) ui_banner(r, "Warte auf die Mitspieler ...");
        else if (profile_hint()) ui_banner(r, profile_hint());
        else if (amiga_dark() && shown > 150) ui_banner(r, "Lädt ...");
        else if (shown < 500 && *game.info) ui_banner(r, game.info);
        else if (shown < 400) ui_banner(r,
#ifdef __SWITCH__
            "Kreuz: bewegen · B: Feuer · " MENU_KEY ": Menü, dort auch Amiga-Tasten und Speichern"
#elif defined(HANDHELD)
            "Kreuz: bewegen · A: Feuer · " MENU_KEY ": Menü, dort auch Amiga-Tasten und Speichern"
#else
            "Pfeile: bewegen · Strg oder Enter: Feuer · Leertaste · F5/F9: Stand sichern/laden · F11: Vollbild · F12: Einstellungen"
#endif
            );
        SDL_RenderPresent(r);
        }
        i64 wait = (i64)(start + ++n * 20) - (i64)SDL_GetTicks64();
        if (wait > 0) SDL_Delay(wait); else if (wait < -200) start = SDL_GetTicks64(), n = 0;
        /* Rechner zu langsam: Bilder auslassen statt das Spiel zu bremsen, hoechstens drei hintereinander */
        no_picture = wait < -20 && dropped < 3 && t && !menu_open && net_state == NET_OFF;
        dropped = no_picture ? dropped + 1 : 0;
    }
    keep_state();
    net_leave();
    if (dev) SDL_CloseAudioDevice(dev);
    SDL_Quit();
    if (reload) {                             /* Mods wirken von Anfang an: Programm noch einmal beginnen */
        if (keep_learning) learn_save();
        platform_again(self_args);
        perror("Neuladen");
    }
    return 0;
}
