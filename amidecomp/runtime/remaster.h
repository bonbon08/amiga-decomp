#ifndef REMASTER_H
#define REMASTER_H
#include "amiga.h"
/* Remaster-Schicht: HD-Ausgabe, Grafikpakete, Breitbild. Aus, solange rm_scale 0 ist. */
extern int rm_scale, rm_wide, rm_sky, rm_smooth;
extern u32 *rm_shadow;                       /* je Bit im Chip-RAM: Grafik << 19 | Pixel, 0 = unbekannt */
extern int rm_blitting;
extern u32 *rm_out;
extern int rm_w, rm_h;

int rm_profile(const char *path);
int rm_pack(const char *path);
void rm_dump_start(void);
int rm_dump_save(const char *path);
void rm_init(void);
void rm_set(int scale, int wide, int sky, int smooth);
int rm_has_profile(void);
int rm_has_pack(void);
void rm_clear(u32 a, int size);
void rm_blit_begin(u16 c0, int desc, int as, int bs, int w, int h, u32 a, int am, u32 b, int bm);
void rm_blit_word(u32 d, int x, int y, u16 av, u16 bv, u16 cv, u32 a, u32 aold, u32 b, u32 bold, u32 c);
void rm_fetch(int line, u32 plane0, int x0, int words, int hires, int planes, int interleaved);
void rm_line(int line, const u8 *pix, const u16 *spr, const u32 *palette, int open, int hs, int he);
void rm_frame(void);
void rm_finish(void);                        /* rechnet rm_out fertig; vor dem Ansehen aufrufen */
int rm_changed(int *from, int *to);          /* Ausgabezeilen, die sich seit dem letzten Aufruf geaendert haben */
void rm_camera(int *x, int *y);              /* Kachelkamera des Spiels in Pixeln */
/* objects.c */
int rm_objects_profile(const char *line);
void rm_tile_blit(u32 src, u32 dst, int words, int lines, int stride);
const u8 *rm_tile_data(int tile);
void rm_tiles_forget(void);
int rm_tile_size(void);
u32 rm_tile_table(void);
int rm_tile_at(int x, int y);
void rm_objects_poll(void);
void rm_objects_frame(void);
void rm_objects_forget(void);
int rm_objects_camera(int *x, int *y);
void rm_objects_draw(int x0, int x1, void (*plot)(int x, int y, int v, int full));
int rm_objects_drawn(void);
void rm_patches(int on, int level);
#endif
