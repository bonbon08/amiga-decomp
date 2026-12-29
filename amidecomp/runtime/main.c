#define _GNU_SOURCE
/* Startprogramm: Fenster und Ton ueber SDL2 oder ohne Fenster zum Messen und Pruefen */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "amiga.h"
#include "remaster.h"
#include "state.h"
#include "profile.h"
int window_main(const char *title, int scale);

static void shot(const char *dir, int n) {
    char name[512];
    snprintf(name, sizeof name, "%s/%06d.ppm", dir, n);
    FILE *f = fopen(name, "wb");
    if (!f) return;
    if (rm_scale) {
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
/* Eingabedatei: "bild befehl": joy1 <bits>, joy0 <bits>, key <hex> <0|1>, poke <adresse> <byte> */
static struct { int frame, kind, a, b; } script[4096];
static int n_script;
static void load_script(const char *path) {
    FILE *f = fopen(path, "r");
    char line[128], what[16];
    if (!f) { perror(path); exit(1); }
    while (n_script < 4096 && fgets(line, sizeof line, f)) {
        int fr, a, b = 0;
        if (sscanf(line, "%d %15s %i %i", &fr, what, &a, &b) < 3) continue;
        script[n_script].frame = fr; script[n_script].a = a; script[n_script].b = b;
        script[n_script++].kind = !strcmp(what, "disk") ? 4 : !strcmp(what, "mouse") ? 5 : !strcmp(what, "poke") ? 3 : !strcmp(what, "key") ? 2 : !strcmp(what, "joy0") ? 0 : 1;
    }
    fclose(f);
}
FILE *res_open(const char *path, const char *mode) {
    if (strncmp(path, "@/", 2)) return fopen(path, mode);
    for (const Embedded *e = embedded; e->name; e++)
        if (!strcmp(e->name, path)) return fmemopen((void *)e->data, e->end - e->data, "rb");
    return 0;
}
int main(int argc, char **given) {
    /* eingebaute Optionen zuerst, damit die eigenen sie ueberstimmen */
    int n_args = 0;
    while (embedded_args[n_args]) n_args++;
    char **argv = calloc(argc + n_args + 1, sizeof *argv);
    argv[0] = given[0];
    for (int i = 0; i < n_args; i++) argv[1 + i] = (char *)embedded_args[i];
    for (int i = 1; i < argc; i++) argv[n_args + i] = given[i];
    argc += n_args;
    int frames = 0, every = 0, scale = 1;
    const char *disk = 0, *shots = 0, *learn = 0, *wav = 0, *dump = 0, *gfx = 0, *from = 0, *to = 0, *sounds = 0;
    for (int i = 1; i < argc; i++) {
#define ARG(n) (!strcmp(argv[i], n) && i + 1 < argc)
        if (ARG("--frames")) frames = atoi(argv[++i]);
        else if (ARG("--shots")) shots = argv[++i];
        else if (ARG("--every")) every = atoi(argv[++i]);
        else if (ARG("--input")) load_script(argv[++i]);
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
        else if (!strcmp(argv[i], "--no-picture")) no_picture = 1;
        else if (ARG("--dump-sounds")) sounds = argv[++i];
        else if (!strcmp(argv[i], "--interpret")) use_translated = 0;
        else if (!strcmp(argv[i], "--real-disk")) turbo_disk = 0;
        else if (!strcmp(argv[i], "-v")) verbose = 1;
        else if (disk_insert(argv[i])) { if (!disk) disk = argv[i]; }       /* bis vier Laufwerke, weitere zum Wechseln */
        else { fprintf(stderr, "Diskette %s nicht lesbar\n", argv[i]); return 1; }
    }
    if (!disk) { fprintf(stderr, "Aufruf: %s DISK.adf [DISK2.adf ...] [Optionen]\n", argv[0]); return 1; }
    if (rm_scale < 0 || rm_scale > 6) { fprintf(stderr, "--hd 1 bis 6\n"); return 1; }
    if (rm_smooth & (rm_smooth - 1) || rm_smooth < 0 || rm_smooth > 16 || rm_smooth == 1) { fprintf(stderr, "--aa 0, 2, 4, 8 oder 16\n"); return 1; }
    if (fire_rate < 0 || fire_rate > 25) { fprintf(stderr, "--autofire 0 bis 25 (Schuesse je Sekunde)\n"); return 1; }
    if (game.blank) disk_blank();
    if (sounds) sound_dump(sounds);
    rm_init();
    recomp_init();
    if (learn) trace_start();
    disks_fresh(0);
    amiga_boot();
    if (from) { const char *e = state_load(from); if (e) { fprintf(stderr, "%s: %s\n", from, e); return 1; } }
    int rc = 0;
    if (!frames) rc = window_main(disk, scale);
    else {
        FILE *w = wav ? fopen(wav, "wb") : 0;
        u64 hash = 1469598103934665603ull;
        u32 total = 0;
        if (w) fseek(w, 44, SEEK_SET);
        int f0 = frame_count, s = 0;              /* nach --load-state zaehlt das Eingabeskript weiter */
        u8 stick[2] = {0, 0};                     /* wie im Fenster: Spieler 1 an Anschluss 2 */
        for (; s < n_script && script[s].frame < f0; s++) if (script[s].kind < 2) stick[script[s].kind] = script[s].a;
        for (int f = f0; f < f0 + frames; f++) {
            for (; s < n_script && script[s].frame <= f; s++) {
                if (script[s].kind == 4) disk_swap(script[s].a - 1);
                else if (script[s].kind == 3) W8(script[s].a, script[s].b);
                else if (script[s].kind == 2) key_event(script[s].a, script[s].b);
                else if (script[s].kind == 5) { mouse_x += script[s].a; mouse_y += script[s].b; }
                else stick[script[s].kind] = script[s].a;
            }
            joy[0] = stick[0]; joy[1] = fire_pulse(stick[1], fire_rate);
            amiga_frame();
            static i16 buf[8192][2];
            int n = audio_take(buf[0], 8192);
            total += n;
            if (w) fwrite(buf, 4, n, w);
            if (!no_picture) for (int i = 0; i < FB_H * FB_W; i += 1) hash = (hash ^ framebuffer[0][i]) * 1099511628211ull;
            if (shots && every && f % every == 0) shot(shots, f);
        }
        if (w) {
            u32 h[11] = {0x46464952, 36 + total * 4, 0x45564157, 0x20746D66, 16, 0x00020001, AUDIO_RATE, AUDIO_RATE * 4, 0x00100004, 0x61746164, total * 4};
            fseek(w, 0, SEEK_SET); fwrite(h, 4, 11, w); fclose(w);
        }
        printf("Bilder %d, Pruefsumme %016llx, pc %x, Interpreterschritte %llu, uebersetzte Aufrufe %llu\n", frames,
               (unsigned long long)hash, cpu.pc, (unsigned long long)n_interp, (unsigned long long)n_native);
    }
    disk_flush();
    if (verify_every) printf("Geprueft %llu Bloecke, %llu Abweichungen\n", (unsigned long long)n_verified, (unsigned long long)n_verify_bad);
    if (gfx) rm_dump_save(gfx);
    if (to) { const char *e = state_save(to); if (e) { fprintf(stderr, "%s: %s\n", to, e); return 1; } }
    if (learn) trace_save(learn);
    if (dump) { FILE *f = fopen(dump, "wb"); if (f) { fwrite(ram, 1, RAM_SIZE, f); fclose(f); } }
    return rc;
}
