#ifndef AMIGA_H
#define AMIGA_H
#include <stdio.h>
#include "recomp.h"

#define LINE_CYC 454            /* CPU-Takte je Rasterzeile (PAL) */
#define LINES 313
#define FB_X0 0x61              /* erste sichtbare Spalte in Lores-Pixeln */
#define FB_W 752                /* Hires-Pixel */
#define FB_Y0 26
#define FB_H 286
#define AUDIO_RATE 48000

extern Cpu cpu;
extern u16 custom[256];
extern u32 framebuffer[FB_H][FB_W];
extern int frame_count;
extern int verbose;
extern int turbo_disk;
extern int no_picture;
extern int crashed;

/* Eingaben: Bits 0 hoch 1 runter 2 links 3 rechts 4 Feuer 5 zweiter Knopf */
extern u8 joy[4];                            /* Anschluss 1, 2 und die beiden am Vier-Spieler-Adapter */
extern u8 mouse_x, mouse_y;
extern u8 mouse2_x, mouse2_y, mouse2_on;     /* zweite Maus an Anschluss 2 */
void key_event(int amiga_code, int down);
int keys_get(u8 *v);                         /* Warteschlange und gehaltene Tasten, fuer die Aufzeichnung; liefert die Laenge */
void keys_put(const u8 *v);
u8 *disks_changes(size_t *n);                /* Beschriebenes wie in disketteN.dat, je Diskette Laenge (4 Bytes) und Inhalt */
void disks_change(const u8 *d, size_t n);    /* nach disks_fresh(1) */

/* In das Programm eingebaute Dateien (amidecomp bundle); Namen beginnen mit "@/" */
typedef struct { const char *name; const u8 *data, *end; } Embedded;
extern const Embedded embedded[];
extern const char *const embedded_args[];
FILE *res_open(const char *path, const char *mode);
int disk_insert(const char *path);
int disk_blank(void);                        /* leere Diskette fuer Spielstaende anhaengen */
int disk_count(void);
int disk_current(void);                      /* Nummer der Diskette in DF0 */
const char *disk_name(int k);
u8 *disk_image(int k, u64 id);               /* zum Aendern vor dem Start; 0: andere Diskette */
u32 disk_size(int k);
void disk_swap(int k);                       /* Diskette k nach DF0 */
void amiga_boot(void);
extern const unsigned long long build_id;    /* gleich nur bei gleicher Laufzeit und gleicher Uebersetzung */
int amiga_tick(int most);                    /* ein Bild; beim stummen Laden bis zu `most` weitere */
void amiga_frame(void);          /* rechnet genau ein Halbbild */
extern int fire_rate;                        /* Dauerfeuer von der Befehlszeile, Schuesse je Sekunde */
u8 fire_pulse(u8 stick, int rate);           /* gehaltenes Feuer (Bit 4) in Einzelschuesse zerlegen, einmal je Bild */
void sound_dump(const char *dir);            /* alles, was Paula abspielt, als WAV ablegen */
int audio_take(i16 *out, int max);   /* Stereo-Paare */

/* Grafikeingriffe (remaster.c) */
void rm_sprite(int n, int x, int y, u16 a, u16 b);
u64 now(void);
int hle_call(Cpu *c);
void hle_boot(void);
void hle_copper(u32 at);
int disk_read(int drive, u32 off, u8 *dst, u32 len);
int disk_write(int drive, u32 off, const u8 *src, u32 len);    /* ganze Sektoren; bleibt ueber das Programmende hinaus */
void disk_flush(void);                       /* Geschriebenes sofort ablegen */
int disk_written(void);                      /* hat das Spiel je geschrieben? */
extern int save_failed;                      /* Ablegen ging schief */
void disks_fresh(int apart);                 /* vor amiga_boot: unbeschriebene Disketten, dann eigene Spielstaende (apart 0) */
void disks_order(const char *s);             /* "132": Disketten 1, 3, 2 in DF0 bis DF2 */
int amiga_loading(void);
int amiga_dark(void);
extern int skipping;
int disk_sector(int k, u32 n, u8 *dst);      /* Sektor n der Diskette k, gleich in welchem Laufwerk */
int disk_in_drive(int n);                    /* -1: leer */
void irq_raise(int bit);
#endif
