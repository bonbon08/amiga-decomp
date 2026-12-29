#ifndef SCRIPT_H
#define SCRIPT_H
#include "cpu.h"
/* Eingabedatei: je Zeile "bild befehl": joy1 <bits>, joy0 <bits>, key <code> <0|1>, mouse <dx> <dy>, disk <n> 0, poke <adresse> <byte>, end */
int script_load(const char *path);           /* 0: nicht lesbar */
void script_seek(int frame);                 /* Vorfuehrung ab diesem Bild, gehaltene Richtungen eingeschlossen */
void script_step(int frame, u8 stick[2]);    /* alles bis zu diesem Bild ausfuehren */
int script_end(void);                        /* Bild aus "end" oder hinter dem letzten Befehl */
#endif
