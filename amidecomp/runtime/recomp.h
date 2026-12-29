#ifndef RECOMP_H
#define RECOMP_H
#include "cpu.h"
typedef struct { u32 start, end; void (*fn)(Cpu *); const u8 *bytes; const u16 *var; u8 single; /* genau ein Befehl */ } Chunk;
typedef struct { u32 addr; u32 chunk; } Entry;
extern const Chunk chunks[];
extern const int n_chunks;
extern const Entry entries[];
extern const int n_entries;

extern int use_translated;          /* 0: alles interpretieren (zum Vergleichen) */
extern u64 n_interp, n_native;      /* Schritte im Interpreter, Aufrufe uebersetzter Stuecke */
extern int verify_every, hw_touched;
extern u64 n_verified, n_verify_bad;
void recomp_init(void);
void recomp_flush(void);            /* Speicher wurde an W8/W16/W32 vorbei geaendert */
void cpu_run(Cpu *c);               /* laeuft bis c->cyc <= 0 */
void cpu_break(Cpu *c);             /* am naechsten Blockanfang zur Hauptschleife zurueck */
void trace_start(void);
void trace_snapshot(void);           /* einmal je Bild, solange gelernt wird */
int trace_save(const char *path);
#endif
