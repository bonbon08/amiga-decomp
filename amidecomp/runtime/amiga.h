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
extern u8 joy[2];
extern u8 mouse_x, mouse_y;
void key_event(int amiga_code, int down);

/* In das Programm eingebaute Dateien (amidecomp bundle); Namen beginnen mit "@/" */
typedef struct { const char *name; const u8 *data, *end; } Embedded;
extern const Embedded embedded[];
extern const char *const embedded_args[];
FILE *res_open(const char *path, const char *mode);
int disk_insert(const char *path);
int disk_count(void);
int disk_current(void);                      /* Nummer der Diskette in DF0 */
const char *disk_name(int k);
void disk_swap(int k);                       /* Diskette k nach DF0 */
void amiga_boot(void);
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
int disk_read(int drive, u32 off, u8 *dst, u32 len);
int disk_sector(int k, u32 n, u8 *dst);      /* Sektor n der Diskette k, gleich in welchem Laufwerk */
int disk_in_drive(int n);                    /* -1: leer */
void irq_raise(int bit);
#endif
