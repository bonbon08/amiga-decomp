#ifndef DOS_H
#define DOS_H
#include "amiga.h"
#include "state.h"
extern int dos_on;                           /* AmigaDOS-Ersatz ist aktiv (dos.c) */
extern int dos_more;                         /* weitere Prozesse laufen oder liefen */
void dos_boot(Cpu *c, int start);
int dos_interrupt(Cpu *c, int level);
int dos_trap(Cpu *c, u32 id);
int dos_exec(Cpu *c, int off, u32 id, u32 *r);
int dos_call(Cpu *c, int lib, int off, u32 id, u32 *r);
void dos_state(State *s);
void dos_frame(void);
void dos_key(int raw);
int dos_type(const char *text);              /* 0: niemand wartet auf Text */
void dos_picture(void);                      /* Textfenster ueber das Bild legen */
void gap_free(u32 a, u32 size);              /* Freiliste (hle.c) */
u32 gap_alloc(u32 size, u32 type);
u32 gap_avail(u32 type);
int gap_at(u32 a, u32 size);
void mkdir_quiet(const char *path);
#endif
