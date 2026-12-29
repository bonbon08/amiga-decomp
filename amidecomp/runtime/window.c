/* Fenster, Tonausgabe und Spielschleife */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "ui.h"
#include "state.h"
#include "profile.h"

static SDL_AudioDeviceID dev;
static i16 mix[8192][2];

static void audio_open(void) {
    SDL_AudioSpec want = {.freq = AUDIO_RATE, .format = AUDIO_S16SYS, .channels = 2, .samples = 512};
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
    int gain = set.volume * set.volume * 256 / 10000;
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
    if (SDL_SetWindowFullscreen(w, set.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0)) fprintf(stderr, "Vollbild: %s\n", SDL_GetError());
}
/* Meldung unten im Bild */
static char toast[200];
static int toast_left;
static void state_action(int save) {
    char path[1000];
    state_path(set.slot, path, sizeof path);
    const char *err = save ? state_save(path) : state_load(path);
    if (err) snprintf(toast, sizeof toast, "Platz %d: %s", set.slot, err);
    else snprintf(toast, sizeof toast, "Platz %d %s", set.slot, save ? "gespeichert" : "geladen");
    toast_left = 100;
    if (!save && !err && dev) SDL_ClearQueuedAudio(dev);
}
int window_main(const char *disk, int scale) {
    SDL_SetHint(SDL_HINT_APP_NAME, "amidecomp");
    if (SDL_Init(SDL_INIT_VIDEO)) { SDL_Log("%s", SDL_GetError()); return 1; }
    if (SDL_InitSubSystem(SDL_INIT_AUDIO)) fprintf(stderr, "Ton: %s\n", SDL_GetError());
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER)) fprintf(stderr, "Controller: %s\n", SDL_GetError());
    settings_load();
    if (set.scale >= 0 || set.wide >= 0) {
#define SAVED(f, now) (set.f >= 0 ? set.f : now)
        int s = rm_has_pack() ? rm_scale : SAVED(scale, rm_scale);
        rm_set(s, SAVED(wide, rm_wide) && rm_has_profile(), SAVED(sky, rm_sky), SAVED(smooth, rm_smooth));
    }
    const char *name = strrchr(disk, '/');
    char title[300];
    snprintf(title, sizeof title, "%s - F12: Einstellungen", *game.name ? game.name : name ? name + 1 : disk);
    SDL_Window *w = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, (rm_wide ? 1152 : FB_W) * scale, (rm_wide ? 648 : FB_H * 2) * scale, SDL_WINDOW_RESIZABLE);
    SDL_Renderer *r = w ? SDL_CreateRenderer(w, -1, 0) : 0;
    if (!r) { SDL_Log("%s", SDL_GetError()); return 1; }
    ui_init(r);
    if (set.fullscreen) apply_window(w);
    audio_open();
    SDL_Texture *t = 0;
    int tw = 0, th = 0, shown = 0, mouse_seen = 0;
    u64 start = SDL_GetTicks64(), n = 0;
    for (int run = 1; run;) {
        SDL_Event e;
        int todo = DO_NOTHING, step = 0;
#define DO(what) do { \
        switch (what) { \
        case DO_CLOSE: menu_open = 0; input_release(); break; \
        case DO_RESTART: menu_open = 0; input_release(); amiga_boot(); break; \
        case DO_QUIT: run = 0; break; \
        case DO_STEP: step = 1; break; \
        case DO_AUDIO: audio_open(); audio_tone(); break; \
        case DO_TONE: audio_tone(); break; \
        case DO_WINDOW: apply_window(w); break; \
        case DO_MENU: input_release(); menu_show(); if (dev) SDL_ClearQueuedAudio(dev); break; \
        case DO_SAVE: menu_open = 0; state_action(1); input_release(); break; \
        case DO_LOAD: menu_open = 0; input_release(); state_action(0); break; \
        case DO_SOURCE: \
            input_release(); \
            set.source = set.source == SRC_ALL ? SRC_KEYBOARD : set.source == SRC_KEYBOARD ? SRC_RAW : SRC_ALL; \
            snprintf(toast, sizeof toast, "Eingabe: %s", source_name(set.source)); toast_left = 100; settings_save(); break; \
        } } while (0)
        while (SDL_PollEvent(&e)) {
            pads_event(&e);
            if (e.type == SDL_QUIT) run = 0;
            else if (e.type == SDL_KEYDOWN && !e.key.repeat && e.key.keysym.scancode == SDL_SCANCODE_F11) { set.fullscreen ^= 1; apply_window(w); settings_save(); }
            else if (menu_open) { todo = menu_event(&e); DO(todo); }
            else if (e.type == SDL_KEYDOWN && e.key.keysym.scancode == SDL_SCANCODE_F12) { if (!e.key.repeat) DO(DO_MENU); }
            else if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) input_key(&e.key);
            else if (e.type == SDL_MOUSEMOTION) { mouse_x += e.motion.xrel; mouse_y += e.motion.yrel; mouse_seen = 100; }
        }
        if (menu_open) { todo = menu_tick(); DO(todo); }
        else { todo = input_poll(); DO(todo); }
        if (mouse_seen) mouse_seen--;
        SDL_ShowCursor(menu_open || mouse_seen ? SDL_ENABLE : SDL_DISABLE);
        if (!menu_open || step || !t) {       /* im Menue steht das Spiel still */
            amiga_frame();
            /* Laden ohne Ton: vorspulen, solange es in dieses Bild passt */
            skipping = 1;
            for (u64 t0 = SDL_GetTicks64(); !step && amiga_loading() && SDL_GetTicks64() - t0 < 12;) { static i16 skip[8192][2]; audio_take(skip[0], 8192); amiga_frame(); }
            skipping = 0;
            if (save_failed) { save_failed = 0; snprintf(toast, sizeof toast, "Speichern auf Diskette ging nicht: Ordner nicht beschreibbar"); toast_left = 200; }
            if (crashed && ++crashed > 100) amiga_boot();
            audio_frame(menu_open);
            int nw = rm_scale ? rm_w : FB_W, nh = rm_scale ? rm_h : FB_H;
            if (!t || nw != tw || nh != th) {
                if (t) SDL_DestroyTexture(t);
                SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
                t = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_STREAMING, tw = nw, th = nh);
            }
            SDL_UpdateTexture(t, 0, rm_scale ? (void *)rm_out : (void *)framebuffer, tw * 4);
            shown++;
        }
        SDL_FRect dst = picture(r, tw, rm_scale ? th : th * 2);
        SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
        SDL_RenderClear(r);
        SDL_RenderCopyF(r, t, 0, &dst);
        if (menu_open) menu_draw(r);
        else if (toast_left) { toast_left--; ui_banner(r, toast); }
        else if (profile_hint()) ui_banner(r, profile_hint());
        else if (amiga_dark() && shown > 150) ui_banner(r, "Lädt ...");
        else if (shown < 500 && *game.info) ui_banner(r, game.info);
        else if (shown < 400) ui_banner(r, "Pfeile: bewegen · Strg oder Enter: Feuer · Leertaste · F5/F9: Stand sichern/laden · F11: Vollbild · F12: Einstellungen");
        SDL_RenderPresent(r);
        i64 wait = (i64)(start + ++n * 20) - (i64)SDL_GetTicks64();
        if (wait > 0) SDL_Delay(wait); else if (wait < -200) start = SDL_GetTicks64(), n = 0;
    }
    if (dev) SDL_CloseAudioDevice(dev);
    SDL_Quit();
    return 0;
}
