#define _GNU_SOURCE
/* Startprogramm: Fenster und Ton ueber SDL2 oder ohne Fenster zum Messen und Pruefen */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "amiga.h"
#include "remaster.h"
#include "state.h"
#include "profile.h"
#include "script.h"
#include "net.h"
#include "dos.h"
#include "learn.h"
#include "mods.h"
#include "recomp.h"
#include "platform.h"
#include "record.h"
int window_main(const char *title, int scale);
int start_menu = 1, keep_learning = 1;
const char *demo_state, *demo_input;
const char *ui_script;
const char *capture, *replay;           /* in diese Datei aufzeichnen, diese abspielen */
extern int perf;
char **self_args;

static void shot(const char *dir, int n) {
    char name[512];
    snprintf(name, sizeof name, "%s/%06d.ppm", dir, n);
    FILE *f = fopen(name, "wb");
    if (!f) return;
    if (rm_scale) {
        rm_finish();
        fprintf(f, "P6\n%d %d\n255\n", rm_w, rm_h);
        for (int i = 0; i < rm_w * rm_h; i++) { u8 c[3] = {rm_out[i] >> 16, rm_out[i] >> 8, rm_out[i]}; fwrite(c, 1, 3, f); }
        fclose(f);
        return;
    }
    fprintf(f, "P6\n%d %d\n255\n", FB_W, FB_H * 2);
    static u8 row[FB_W * 3];
    for (int y = 0; y < FB_H * 2; y++) {
        for (int x = 0; x < FB_W; x++) { u32 v = framebuffer[y / 2][x]; row[x * 3] = v >> 16; row[x * 3 + 1] = v >> 8; row[x * 3 + 2] = v; }
        fwrite(row, 1, sizeof row, f);
    }
    fclose(f);
}
FILE *res_open(const char *path, const char *mode) {
    if (strncmp(path, "@/", 2)) return fopen(path, mode);
    for (const Embedded *e = embedded; e->name; e++)
        if (!strcmp(e->name, path)) return fmemopen((void *)e->data, e->end - e->data, "rb");
    return 0;
}
/* Netzwerkspiel ohne Fenster: das Eingabeskript zaehlt ab dem gemeinsamen Start */
static int net_headless(int frames, int others, const char *to, const char *shots, int every) {
    u8 stick[2] = {0, 0};
    const char *m;
    int done = 0;
#define TELL while ((m = net_message())) fprintf(stderr, "[netz] %s\n", m)
    if (!(to ? net_join(to) : net_host())) { TELL; return 1; }
    for (int waited = 0; net_state != NET_PLAYING; waited++) {
        usleep(2000);
        net_poll();
        TELL;
        if (net_state == NET_OFF || waited > 15000) return 1;
        if (net_state == NET_HOSTING && net_players() == others + 1) net_start((NetRules){.mouse = game.mouse > 0, .port1 = game.port1 > 0, .wide = rm_wide});
    }
    script_seek(0);
    while (done < frames && net_state == NET_PLAYING) {
        net_poll();
        TELL;
        script_step(done, stick);
        net_stick(stick[1], stick[0] & 16 ? 1 : 0);
        if (net_advance()) { static i16 buf[8192][2]; audio_take(buf[0], 8192); if (shots && every && done % every == 0) shot(shots, done); done++; } else usleep(300);
    }
    printf("Netz: Platz %d von %d, Bild %u, Verzoegerung %d, Abgleiche %d, Speicher %016llx\n", net_seat, net_players(), net_frame(), net_delay(), net_resyncs,
           (unsigned long long)fnv(ram, RAM_SIZE, FNV));
    fflush(stdout);
    for (int k = 0; k < 500 && net_state == NET_PLAYING; k++) { net_poll(); usleep(1000); }     /* die anderen fertig werden lassen */
    net_leave();
    return done == frames ? 0 : 1;
}
static int run(int argc, char **given);
int main(int argc, char **argv) {
    platform_start(argc, argv);
    int rc = run(argc, argv);
    platform_end();
    return rc;
}
static int run(int argc, char **given) {
    /* eingebaute Optionen zuerst, damit die eigenen sie ueberstimmen */
    int n_args = 0;
    while (embedded_args[n_args]) n_args++;
    char **argv = calloc(argc + n_args + 1, sizeof *argv);
    argv[0] = given[0];
    for (int i = 0; i < n_args; i++) argv[1 + i] = (char *)embedded_args[i];
    for (int i = 1; i < argc; i++) argv[n_args + i] = given[i];
    argc += n_args;
    const char *with[MODS], *save_out = 0, *save_in = 0, *install = 0;
    int n_with = 0, use_mods = 1;
    self_args = given;
    int frames = 0, every = 0, learn_headless = 0, scale = 1, net_wait = 0;
    const char *net_to = 0;
    const char *disk = 0, *shots = 0, *learn = 0, *wav = 0, *dump = 0, *gfx = 0, *from = 0, *to = 0, *sounds = 0;
    for (int i = 1; i < argc; i++) {
#define ARG(n) (!strcmp(argv[i], n) && i + 1 < argc)
        if (ARG("--frames")) frames = atoi(argv[++i]);
        else if (ARG("--shots")) shots = argv[++i];
        else if (ARG("--every")) every = atoi(argv[++i]);
        else if (ARG("--input")) { if (!script_load(argv[++i])) { perror(argv[i]); return 1; } }
        else if (ARG("--learn")) learn = argv[++i];
        else if (ARG("--wav")) wav = argv[++i];
        else if (ARG("--dump")) dump = argv[++i];
        else if (ARG("--verify")) verify_every = atoi(argv[++i]);
        else if (ARG("--scale")) scale = atoi(argv[++i]);
        else if (ARG("--hd")) rm_scale = atoi(argv[++i]);
        else if (ARG("--pack")) { if (!rm_pack(argv[++i])) { fprintf(stderr, "Paket %s nicht lesbar\n", argv[i]); return 1; } }
        else if (ARG("--profile")) { if (!rm_profile(argv[++i])) { fprintf(stderr, "Profil %s nicht lesbar\n", argv[i]); return 1; } }
        else if (ARG("--dump-gfx")) { gfx = argv[++i]; rm_dump_start(); }
        else if (!strcmp(argv[i], "--wide")) rm_wide = 1;
        else if (!strcmp(argv[i], "--smooth-sky")) rm_sky = 1;
        else if (!strcmp(argv[i], "--smooth")) rm_smooth = 4;
        else if (ARG("--aa")) rm_smooth = atoi(argv[++i]);
        else if (ARG("--autofire")) fire_rate = atoi(argv[++i]);
        else if (ARG("--load-state")) from = argv[++i];
        else if (ARG("--save-state")) to = argv[++i];
        else if (ARG("--keys")) ui_script = argv[++i];
        else if (ARG("--capture")) capture = argv[++i];
        else if (ARG("--replay")) replay = argv[++i];
        else if (!strcmp(argv[i], "--rec")) rec_auto = 1;
        else if (ARG("--fps")) { perf = atoi(argv[++i]); if (perf < 0 || perf > 2) perf = 1; }
        else if (ARG("--demo-state")) demo_state = argv[++i];
        else if (ARG("--demo-input")) demo_input = argv[++i];
        else if (!strcmp(argv[i], "--play")) start_menu = 0;
        else if (ARG("--net-host")) net_wait = atoi(argv[++i]);
        else if (ARG("--net-join")) net_to = argv[++i];
        else if (ARG("--net-port")) net_port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--no-picture")) no_picture = 1;
        else if (ARG("--dump-sounds")) sounds = argv[++i];
        else if (ARG("--mod")) { if (n_with == MODS) return 1; with[n_with++] = argv[++i]; }
        else if (ARG("--export-saves")) save_out = argv[++i];
        else if (ARG("--import-saves")) save_in = argv[++i];
        else if (ARG("--install-mod")) install = argv[++i];
        else if (!strcmp(argv[i], "--no-mods")) use_mods = 0;
        else if (!strcmp(argv[i], "--no-learn")) keep_learning = 0;
        else if (!strcmp(argv[i], "--keep-learning")) learn_headless = 1;
        else if (!strcmp(argv[i], "--interpret")) use_translated = 0;
        else if (!strcmp(argv[i], "--real-disk")) turbo_disk = 0;
        else if (!strcmp(argv[i], "-v")) verbose++;
        else if (disk_insert(argv[i])) { if (!disk) disk = argv[i]; }       /* bis vier Laufwerke, weitere zum Wechseln */
        else { fprintf(stderr, "Diskette %s nicht lesbar\n", argv[i]); return 1; }
    }
    if (!disk) { fprintf(stderr, "Aufruf: %s DISK.adf [DISK2.adf ...] [Optionen]\n", argv[0]); return 1; }
    if (rm_scale < 0 || rm_scale > 6) { fprintf(stderr, "--hd 1 bis 6\n"); return 1; }
    if (rm_smooth & (rm_smooth - 1) || rm_smooth < 0 || rm_smooth > 16 || rm_smooth == 1) { fprintf(stderr, "--aa 0, 2, 4, 8 oder 16\n"); return 1; }
    if (fire_rate < 0 || fire_rate > 25) { fprintf(stderr, "--autofire 0 bis 25 (Schuesse je Sekunde)\n"); return 1; }
    if (game.blank) disk_blank();
    if (save_out || save_in || install) {
        char what[200] = "";
        const char *err = save_out ? saves_export(save_out) : save_in ? saves_import(save_in, what, sizeof what) : mod_install(install, what, sizeof what);
        if (err) { fprintf(stderr, "%s: %s\n", save_out ? save_out : save_in ? save_in : install, err); return 1; }
        printf(save_out ? "Spielstände gespeichert: %s\n" : save_in ? "Eingespielt: %s\n" : "Mod eingerichtet und eingeschaltet: %s\n", save_out ? save_out : what);
        return 0;
    }
    for (int i = 0; i < n_with; i++) { const char *err = mod_load(with[i]); if (err) { fprintf(stderr, "Mod %s: %s\n", with[i], err); return 1; } }
    if (!frames && use_mods && !n_with) mods_load();
    if (sounds) sound_dump(sounds);
    rm_init();
    recomp_init();
    if (learn) trace_start(), keep_learning = 0;
    if (frames && !learn_headless) keep_learning = 0;
    if (frames && keep_learning) {
        char text[300] = "";
        if (learn_needed() && learn_build()) { while (learn_poll(text, sizeof text)) usleep(5000); printf("Gelerntes: %s\n", text); }
        learn_load();
        learn_begin();
    }
    disks_fresh(0);
    amiga_boot();
    if (from) { const char *e = state_load(from); if (e) { fprintf(stderr, "%s: %s\n", from, e); return 1; } }
    int rc = 0;
    if (learn || from || capture || replay) start_menu = 0;
    if (!frames) rc = window_main(disk, scale);
    else if (net_wait || net_to) rc = net_headless(frames, net_wait, net_to, shots, every);
    else {
        FILE *w = wav ? fopen(wav, "wb") : 0;
        u64 hash = 1469598103934665603ull;
        u32 total = 0;
        if (w) fseek(w, 44, SEEK_SET);
        int f0 = frame_count;                     /* nach --load-state zaehlt das Eingabeskript weiter */
        u8 stick[2] = {0, 0};                     /* wie im Fenster: Spieler 1 an Anschluss 2 */
        script_seek(f0);
        if (capture || replay) recomp_base_only(1);
        const char *no = capture ? rec_start(capture) : replay ? play_start(replay) : 0;
        if (no) { fprintf(stderr, "%s: %s\n", capture ? capture : replay, no); return 1; }
        for (int f = f0; f < f0 + frames; f++) {
            script_step(f, stick);
            joy[0] = stick[0]; joy[1] = fire_pulse(stick[1], fire_rate);
            if (!rec_frame()) { frames = f - f0; break; }
            amiga_frame();
            static i16 buf[8192][2];
            int n = audio_take(buf[0], 8192);
            total += n;
            if (w) fwrite(buf, 4, n, w);
            if (!no_picture && rm_scale) rm_finish();
            if (!no_picture) for (int i = 0; i < FB_H * FB_W; i += 1) hash = (hash ^ framebuffer[0][i]) * 1099511628211ull;
            if (shots && every && f % every == 0) shot(shots, f);
        }
        if (w) {
            u32 h[11] = {0x46464952, 36 + total * 4, 0x45564157, 0x20746D66, 16, 0x00020001, AUDIO_RATE, AUDIO_RATE * 4, 0x00100004, 0x61746164, total * 4};
            fseek(w, 0, SEEK_SET); fwrite(h, 4, 11, w); fclose(w);
        }
        rec_stop();
        if (replay) { printf("%s: %d Bilder\n", play_result(), frames); if (play_differs()) rc = 4; }
        printf("Bilder %d, Pruefsumme %016llx, pc %x, Interpreterschritte %llu, uebersetzte Aufrufe %llu\n", frames,
               (unsigned long long)hash, cpu.pc, (unsigned long long)n_interp, (unsigned long long)n_native);
    }
    disk_flush();
    if (verify_every) printf("Geprueft %llu Bloecke, %llu Abweichungen\n", (unsigned long long)n_verified, (unsigned long long)n_verify_bad);
    if (gfx) rm_dump_save(gfx);
    if (to) { const char *e = state_save(to); if (e) { fprintf(stderr, "%s: %s\n", to, e); return 1; } }
    if (learn) trace_save(learn, 1);
    if (keep_learning) learn_save();
    if (dump) { FILE *f = fopen(dump, "wb"); if (f) { fwrite(ram, 1, RAM_SIZE, f); fclose(f); } }
    return rc;
}
