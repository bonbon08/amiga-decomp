/* Spielprofile: Name, Bedienung, Hinweise und Dinge, die von selbst geschehen (Vorspann bestaetigen, Diskette wechseln).
   Alle Regeln gelten nur, solange der Prozessor in einem Bereich arbeitet und dort die genannten Bytes liegen. */
#include <stdio.h>
#include <string.h>
#include "amiga.h"
#include "dos.h"
#include "profile.h"

enum { R_HINT, R_PRESS, R_INSERT, R_BORROW, R_TYPE };
#define RULES 32
static struct { int kind; u32 lo, hi; int n; u8 bytes[32]; int joy, bit, key, wait, count, hold, disk; char text[200]; } rule[RULES];
static int n_rules, hint_rule = -1, hint_left;
Game game = {.input = -1, .port1 = -1, .players = -1, .mouse = -1};
u8 auto_joy[2];

/* Steht der Prozessor im Bereich oder in einem Unterprogramm, das von dort gerufen wurde? */
static int inside(u32 lo, u32 hi) {
    if (cpu.pc >= lo && cpu.pc < hi) return 1;
    for (u32 a = cpu.a[7] & 0xFFFFFE, i = 0; i < 256 && a + 4 <= RAM_SIZE; i++, a += 2) { u32 v = R32(a); if (v > lo && v < hi) return 1; }
    return 0;
}
static int hex_bytes(const char *h, u8 *out, int max) {
    int n = 0;
    for (unsigned b; n < max && h[0] && h[1] && sscanf(h, "%2x", &b) == 1; h += 2) out[n++] = b;
    return n;
}
static void copy(char *out, int max, const char *in) { snprintf(out, max, "%s", in); out[strcspn(out, "\r\n")] = 0; }
int profile_line(const char *line) {
    static const struct { const char *name; int joy, bit, key; } what[] = {
        {"maus", 0, 16, -1}, {"maus2", 0, 32, -1}, {"feuer", 1, 16, -1}, {"leer", 0, 0, 0x40}, {"return", 0, 0, 0x44}, {"escape", 0, 0, 0x45}};
    char hex[96], word[16];
    unsigned lo, hi, from;
    int used = 0, a = 0, b = 0;
    if (!strncmp(line, "name ", 5)) copy(game.name, sizeof game.name, line + 5);
    else if (!strncmp(line, "info ", 5)) copy(game.info, sizeof game.info, line + 5);
    else if (!strncmp(line, "nowide ", 7)) copy(game.no_wide, sizeof game.no_wide, line + 7);
    else if (!strncmp(line, "disk ", 5)) ;                       /* Kennung: wertet nur der Bauvorgang aus */
    else if (!strncmp(line, "os", 2) && line[2] <= 32) game.os = 1;
    else if (!strncmp(line, "nodisks", 7)) game.auto_disk = 2;
    else if (!strncmp(line, "blankdisk", 9)) game.blank = 1;
    else if (game.n_variants < 4 && sscanf(line, "variant %7[1-9] %n", game.variant[game.n_variants].order, &used) == 1 && used) copy(game.variant[game.n_variants++].name, sizeof game.variant->name, line + used);
    else if (!strncmp(line, "savedisk ", 9)) copy(game.save_disk, sizeof game.save_disk, line + 9);
    else if (n_rules < RULES && !strncmp(line, "type ", 5)) {        /* Antwort auf die erste Frage im Textfenster */
        rule[n_rules].kind = R_TYPE;
        copy(rule[n_rules++].text, sizeof rule->text, line + 5);
    } else if (sscanf(line, "input %15s", word) == 1) {
        if (!strcmp(word, "joystick")) game.input = 0, game.mouse = 0;
        else if (!strcmp(word, "mouse")) game.input = 0, game.mouse = 1;
        else if (!strcmp(word, "keys")) game.input = 3, game.mouse = 0;
        else return 0;
    } else if (sscanf(line, "port %d", &a) == 1 && (a == 1 || a == 2)) game.port1 = a == 1;
    else if (sscanf(line, "players %d", &a) == 1 && a >= 1 && a <= 4) game.players = a;
    else if (n_rules < RULES && sscanf(line, "hint %x %x %95s %n", &lo, &hi, hex, &used) == 3 && used) {
        rule[n_rules].kind = R_HINT;
        copy(rule[n_rules].text, sizeof rule->text, line + used);
        goto add;
    } else if (n_rules < RULES && sscanf(line, "press %x %x %95s %15s %d", &lo, &hi, hex, word, &a) == 5) {
        for (unsigned i = 0; i < sizeof what / sizeof *what; i++) if (!strcmp(word, what[i].name)) {
            rule[n_rules].kind = R_PRESS; rule[n_rules].joy = what[i].joy; rule[n_rules].bit = what[i].bit; rule[n_rules].key = what[i].key; rule[n_rules].wait = a;
            goto add;
        }
        return 0;
    } else if (n_rules < RULES && sscanf(line, "insert %x %x %95s @%x %d", &lo, &hi, hex, &from, &b) >= 4) {      /* die Nummer steht im Speicher */
        rule[n_rules].kind = R_INSERT; rule[n_rules].disk = -(int)(from % RAM_SIZE) - 2; rule[n_rules].wait = b ? b : 25;
        goto add;
    } else if (n_rules < RULES && sscanf(line, "insert %x %x %95s %d %d", &lo, &hi, hex, &a, &b) >= 4) {
        rule[n_rules].kind = R_INSERT; rule[n_rules].disk = a - 1; rule[n_rules].wait = b ? b : 25;
        goto add;
    } else if (n_rules < RULES && sscanf(line, "borrow %x %x %95s %d", &lo, &hi, hex, &a) == 4) {
        rule[n_rules].kind = R_BORROW; rule[n_rules].disk = a - 1;
        goto add;
    } else return 0;
    return 1;
add:
    rule[n_rules].lo = lo; rule[n_rules].hi = hi;
    rule[n_rules].n = hex_bytes(hex, rule[n_rules].bytes, 32);
    if (rule[n_rules].n && lo < hi && hi <= RAM_SIZE) n_rules++; else memset(&rule[n_rules], 0, sizeof *rule);
    return 1;
}
u64 profile_hash = 1469598103934665603ull;
void profile_counters(int v[PROFILE_COUNTERS], int set) {
    for (int i = 0; i < RULES; i++) { if (set) rule[i].count = v[i * 2], rule[i].hold = v[i * 2 + 1]; else v[i * 2] = rule[i].count, v[i * 2 + 1] = rule[i].hold; }
    if (set) { auto_joy[0] = v[64]; auto_joy[1] = v[65]; hint_rule = -1; hint_left = 0; } else v[64] = auto_joy[0], v[65] = auto_joy[1];
}
void profile_reset(void) { for (int i = 0; i < n_rules; i++) rule[i].count = rule[i].hold = 0; }
void profile_frame(void) {
    auto_joy[0] = auto_joy[1] = 0;
    if (hint_left && !--hint_left) hint_rule = -1;
    for (int i = 0; i < n_rules; i++) {
        if (rule[i].kind == R_TYPE) {            /* je Start einmal */
            if (!rule[i].hold && dos_type(rule[i].text)) rule[i].hold = 1;
            continue;
        }
        int there = !memcmp(ram + rule[i].lo, rule[i].bytes, rule[i].n), in = there && inside(rule[i].lo, rule[i].hi);
        if (rule[i].kind == R_BORROW) {          /* hold: die zuvor eingelegte Diskette + 1 */
            if (in && !rule[i].hold) { rule[i].hold = disk_current() + 1; disk_swap(rule[i].disk); }
            rule[i].count = in ? 0 : rule[i].count + 1;
            if (rule[i].hold && rule[i].count > 25) { disk_swap(rule[i].hold - 1); rule[i].hold = 0; }
            continue;
        }
        if (rule[i].kind == R_HINT) { if (in) hint_rule = i, hint_left = 10; continue; }
        if (rule[i].hold) {                      /* Knopf bleibt kurz gedrueckt, danach beginnt das Warten von vorn */
            if (rule[i].bit) auto_joy[rule[i].joy] |= rule[i].bit;
            if (!--rule[i].hold && rule[i].key >= 0) key_event(rule[i].key, 0);
            continue;
        }
        if (!there) rule[i].count = 0;
        if (!in || ++rule[i].count < rule[i].wait) continue;
        rule[i].count = 0;
        if (rule[i].kind == R_INSERT) { int d = rule[i].disk; if (d < -1) { d = ram[-d - 2]; d = d > '0' && d <= '9' ? d - '1' : d - 1; } disk_swap(d); }
        else {
            rule[i].hold = 6;
            if (rule[i].key >= 0) key_event(rule[i].key, 1);
        }
    }
}
const char *profile_hint(void) { return hint_rule >= 0 ? rule[hint_rule].text : 0; }
