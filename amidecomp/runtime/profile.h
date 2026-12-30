#ifndef PROFILE_H
#define PROFILE_H
#include "cpu.h"
/* Angaben eines Profils, die nicht den Breitbildmodus betreffen (profile.c) */
typedef struct {
    char name[60];               /* Spielname fuer den Fenstertitel */
    char info[200];              /* Bedienung in einem Satz, steht nach dem Start unten im Bild */
    char no_wide[160];           /* warum es hier kein Breitbild gibt */
    char save_disk[32];          /* Name der Spielstanddiskette, die das Spiel verlangt */
    struct { char order[8], name[40]; } variant[4];  /* waehlbare Diskettenreihenfolgen, wenn das Spiel je nach Diskette anderes anbietet */
    int n_variants;
    int input, port1, players, mouse;        /* Vorgaben der Steuerung, -1: keine; players: so viele kennt das Spiel gleichzeitig */
    int blank;                   /* zusaetzliche leere Diskette fuer Spielstaende */
    int os;                      /* Bootprogramm braucht das ganze System (Tasks, Interrupts, Grafik) */
    int auto_disk;               /* 2: niemand muss je eine Diskette wechseln */
} Game;
extern Game game;
int profile_line(const char *line);          /* 1: Zeile verstanden */
extern u64 profile_hash;                      /* Pruefsumme der Profildatei */
#define PROFILE_COUNTERS 66
void profile_counters(int v[PROFILE_COUNTERS], int set);     /* Zaehler der Regeln, fuer das Netzwerkspiel */
void profile_reset(void);                    /* Neustart */
void profile_frame(void);                    /* einmal je Bild: Hinweise, Tastendruecke, Diskettenwechsel */
const char *profile_hint(void);              /* 0: gerade keiner */
extern u8 auto_joy[2];                       /* selbsttaetig gedrueckt, wirkt zusaetzlich zu joy */
#endif
