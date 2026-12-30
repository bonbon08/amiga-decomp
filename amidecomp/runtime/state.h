#ifndef STATE_H
#define STATE_H
#include <stddef.h>
#include "cpu.h"
/* Jedes Modul nennt seine Variablen einmal; dieselbe Liste dient zum Messen, Sichern und Laden */
enum { ST_SIZE, ST_SAVE, ST_LOAD };
typedef struct { int mode; u8 *buf; size_t pos; } State;
#define ST(s, v) st(s, &(v), sizeof(v))
#define FNV 1469598103934665603ull
#define SLOTS 9                               /* dazu Platz 0: beim Schliessen von selbst gesichert */
void st(State *s, void *p, size_t n);
u64 fnv(const void *p, size_t n, u64 h);
void amiga_state(State *s);
void amiga_state_loaded(void);
void amiga_before_save(void);
void hle_state(State *s);
void rm_objects_state(State *s);
void rm_state(State *s);
void rm_state_tail(State *s);
int rm_state_patched(const u8 *end);          /* liest den Merker am Ende des Zustands */
u64 rm_patch_hash(void);
void rm_state_loaded(void);
u64 disk_hash(void);

/* liefern 0 oder den Grund, warum es nicht ging */
const char *state_save(const char *path);
const char *state_load(const char *path);
const char *state_pack(u8 **out, size_t *n);  /* dasselbe im Speicher (malloc) */
const char *state_unpack(const u8 *data, size_t n);
void save_base(char *out, int max);           /* Ordner fuer Geschriebenes */
void save_apart(int on);                      /* Wegwerfordner statt der eigenen Spielstaende */
void state_path(int slot, char *out, int max);
int state_exists(int slot);
void state_label(int slot, char *out, int max);
#endif
