/* graphics.library, intuition.library, audio.device: der Teil von dos.c, der zeichnet, Fenster fuehrt und Toene spielt.
 * Fenster liegen direkt im Bildspeicher des Bildschirms; was sie verdecken, wird beim Schliessen zurueckgelegt. */
/* Bildschirm: ViewPorts werden zu einer Copperliste, der Mauszeiger ist Sprite 0 */
#define COP_WORDS 1024
static u32 cop_at, cop_end; static int cop_past;      /* cop_past: Warten auf Zeile 255 ist schon eingetragen */
static void cmove(int reg, u32 v) { if (cop_at + 4 <= cop_end) { W16(cop_at, reg); W16(cop_at + 2, v); cop_at += 4; } }
static void cwait_at(int y, int h) {
    if (cop_at + 8 > cop_end) return;
    if (y > 255 && !cop_past) { W32(cop_at, 0xFFDFFFFE); cop_at += 4; cop_past = 1; }
    W16(cop_at, (y & 255) << 8 | (h & 0xFE) | 1); W16(cop_at + 2, 0xFFFE); cop_at += 4;
}
static void cwait(int y) { cwait_at(y, 0); }
/* Copperliste des Programms (UCopperListInit, CMove, CWait, CBump): CopIns zu 6 Bytes, Art 0 = Schreiben, 1 = Warten */
static void ucop_init(u32 u, int n) {
    u32 l = R32(u + 4);
    if (n < 1) n = 1;
    if (l && R16(l + 30) < n) { gap_free(R32(l + 12), R16(l + 30) * 6); gap_free(l, 34); l = 0; }
    if (!l) {
        if (!(l = get(34, 0))) return;
        u32 b = get(n * 6, 0);
        if (!b) { gap_free(l, 34); return; }
        W32(l + 12, b); W16(l + 30, n); W32(u + 4, l);
    }
    W32(u + 8, l); W32(l + 16, R32(l + 12)); W16(l + 28, 0);
}
static void ucop_put(u32 u, int kind, u32 a, u32 b) {
    if (!R32(u + 4)) ucop_init(u, 128);
    u32 l = R32(u + 8);
    if (!l || R16(l + 28) >= R16(l + 30)) return;
    u32 at = R32(l + 16);
    W16(at, kind); W16(at + 2, a); W16(at + 4, b);
}
static void ucop_bump(u32 u) {
    u32 l = R32(u + 8);
    if (!l || R16(l + 28) >= R16(l + 30)) return;
    W16(l + 28, R16(l + 28) + 1); W32(l + 16, R32(l + 16) + 6);
}
static void ucop_free(u32 vp) {
    u32 u = R32(vp + 20), l = u ? R32(u + 4) : 0;
    if (l) { gap_free(R32(l + 12), R16(l + 30) * 6); gap_free(l, 34); }
    if (u) { W32(u + 4, 0); W32(u + 8, 0); W32(vp + 20, 0); }
}
static void ucop_merge(u32 vp, int vs, int h, int lace) {
    u32 u = R32(vp + 20), l = u ? R32(u + 4) : 0;
    if (!l) return;
    for (int i = 0, n = R16(l + 28); i < n; i++) {
        u32 at = R32(l + 12) + i * 6;
        int a = (i16)R16(at + 2), b = R16(at + 4);
        if (!R16(at)) { cmove(a & 0x1FE, b); continue; }
        if (lace) a /= 2;
        if (a >= h) return;
        cwait_at(vs + a, b);
    }
}
static u32 colour(u32 vp, int i) { u32 cm = R32(vp + 4); return cm && i < R16(cm + 2) ? R16(R32(cm + 4) + i * 2) : 0; }
static void build_view(u32 view) {
    u32 cl = R32(view + 4);
    if (!cl) { cl = get(16, 0); W32(cl + 4, get(COP_WORDS * 2, 2)); W32(view + 4, cl); }
    cop_past = 0; cop_at = R32(cl + 4); cop_end = cop_at + COP_WORDS * 2 - 4;
    for (int i = 0; i < 8; i++) { u32 p = D.sprite[i] ? D.sprite[i] : D.blank; cmove(0x120 + i * 4, p >> 16); cmove(0x122 + i * 4, p); }
    for (u32 vp = R32(view); vp; vp = R32(vp)) {
        u32 ri = R32(vp + 36), bm = ri ? R32(ri + 4) : 0;
        if (!bm) continue;
        int modes = R16(vp + 32), hi = modes >> 15, w = R16(vp + 24), h = R16(vp + 26), row = R16(bm), depth = R8(bm + 5);
        int hs = 0x81 + (hi ? (i16)R16(vp + 28) / 2 : (i16)R16(vp + 28)), vs = 0x2C + (i16)R16(vp + 30), lace = modes >> 2 & 1;
        int sx = (i16)R16(ri + 8), sy = (i16)R16(ri + 10), fine = hi ? 0 : -sx & 15, words = w / 16;
        if (lace) h /= 2;
        if (vs < 0x1A) vs = 0x1A;
        cwait(vs - 1);
        cmove(0x100, 0x0200);
        for (int i = 0; i < 32; i++) cmove(0x180 + i * 2, colour(vp, i));
        cmove(0x08E, (vs & 255) << 8 | (hs & 255)); cmove(0x090, ((vs + h) & 255) << 8 | ((hs + (hi ? w / 2 : w)) & 255));
        int ddf = hi ? (hs - 9) / 2 : (hs - 17) / 2;
        cmove(0x092, (ddf - (fine ? 8 : 0)) & 0xFC); cmove(0x094, (ddf + (hi ? 4 * (words - 2) : 8 * (words - 1))) & 0xFC);
        int mod = row - words * 2 - (fine ? 2 : 0) + (lace ? row : 0);
        cmove(0x108, mod); cmove(0x10A, mod);
        cmove(0x102, fine * 0x11); cmove(0x104, 0x24);
        for (int i = 0; i < depth && i < 6; i++) {
            u32 p = R32(bm + 8 + i * 4) + sy * row + (sx >> 4) * 2;
            cmove(0x0E0 + i * 4, p >> 16); cmove(0x0E2 + i * 4, p);
        }
        cwait(vs);
        cmove(0x100, (modes & 0x8C00) | (depth & 7) << 12 | 0x200);
        ucop_merge(vp, vs, h, lace);
        cwait(vs + h);
        cmove(0x100, 0x0200);
    }
    W32(cop_at, 0xFFFFFFFE);
    W32(cl + 8, (cop_at - R32(cl + 4)) / 4 + 1);
}
static void load_view(u32 view) {
    u32 g = D.base[L_GFX];
    W32(g + 0x22, view);
    W32(g + 0x32, view && R32(view + 4) ? R32(R32(view + 4) + 4) : 0x430); W32(g + 0x36, R32(g + 0x32));
}
static void refresh_view(void) { u32 v = R32(D.base[L_GFX] + 0x22); if (v && R32(v + 4)) build_view(v); }
static void place_sprite(u32 data, int height, int x, int y) {
    int hs = 0x80 + x, vs = 0x2C + y, ve = vs + height;
    if (!data) return;
    W16(data, (vs & 255) << 8 | (hs >> 1 & 255)); W16(data + 2, (ve & 255) << 8 | (vs >> 8 & 1) << 2 | (ve >> 8 & 1) << 1 | (hs & 1));
}
static void place_pointer(void) {
    u32 ib = D.base[L_INT];
    W16(ib + 0x44, D.my); W16(ib + 0x46, D.mx);
    for (u32 sc = R32(ib + 0x3C); sc; sc = R32(sc)) {
        int x = R16(sc + 0x4C) & 0x8000 ? D.mx : D.mx / 2, y = R16(sc + 0x4C) & 4 ? D.my : D.my / 2;
        W16(sc + 0x10, y); W16(sc + 0x12, x);
        for (u32 w = R32(sc + 4); w; w = R32(w)) { W16(w + 12, y - (i16)R16(w + 6)); W16(w + 14, x - (i16)R16(w + 4)); }
    }
    if (D.sprite[0]) place_sprite(D.sprite[0], D.ptr_h, D.mx / 2 + D.ptr_x, D.my / 2 + D.ptr_y);
}
/* Ereignisse fuer die Handler der input.device; ausgeliefert wird einmal je Bild */
static void event(int class, int code, int x, int y) {
    if (D.n_ev == 16 || !D.events) return;
    u32 e = D.events + D.n_ev++ * 24;
    memset(ram + e, 0, 24);
    W8(e + 4, class); W16(e + 6, code); W16(e + 8, D.qual); W16(e + 10, x); W16(e + 12, y);
    W32(e + 14, frame_count / 50); W32(e + 18, frame_count % 50 * 20000);
}
static void win_event(int class, int code);
static void mouse_poll(void) {
    u16 now_at = hw_read(0xDFF00A, 2), pot = hw_read(0xDFF016, 2);
    int dx = (i8)((now_at & 255) - (D.mouse_was & 255)), dy = (i8)((now_at >> 8) - (D.mouse_was >> 8));
    int b = !(hw_read(0xBFE001, 1) & 0x40) | (pot & 0x400 ? 0 : 2);
    if (joy[0] & 15) dx = dy = 0; else D.mouse_was = now_at;
    if (dx || dy) {
        D.mx += dx * 2; D.my += dy * 2;
        D.mx = D.mx < 0 ? 0 : D.mx > 639 ? 639 : D.mx; D.my = D.my < 0 ? 0 : D.my > 511 ? 511 : D.my;
        event(2, 0xFF, dx, dy); win_event(2, 0xFF);
    }
    for (int i = 0; i < 2; i++) if ((b ^ D.buttons) >> i & 1) {
        int down = b >> i & 1, q = i ? 0x2000 : 0x4000;
        D.qual = down ? D.qual | q : D.qual & ~q;
        event(2, 0x68 + i + (down ? 0 : 0x80), 0, 0);
        D.buttons ^= 1 << i; win_event(2, 0x68 + i + (down ? 0 : 0x80));
    }
    place_pointer();
}
static void blit_bitmap(Cpu *c) {
    u32 src = c->a[0], dst = c->a[1];
    int sx = (i16)c->d[0], sy = (i16)c->d[1], dx = (i16)c->d[2], dy = (i16)c->d[3], w = (i16)c->d[4], h = (i16)c->d[5], f = c->d[6] & 255, mask = c->d[7] & 255;
    int srow = R16(src), drow = R16(dst), n = R8(dst + 5);
    if (R8(src + 5) < n) n = R8(src + 5);
    if (w <= 0 || h <= 0 || w > 2048 || h > 2048) return;
    if (dx < 0) { w += dx; sx -= dx; dx = 0; }
    if (dy < 0) { h += dy; sy -= dy; dy = 0; }
    if (dx + w > drow * 8) w = drow * 8 - dx;
    if (w <= 0 || h <= 0) return;
    static u8 buf[2048][260];
    int from = sx >> 3, bytes = ((sx + w - 1) >> 3) - from + 1, shift = (sx & 7) - (dx & 7), d0 = dx >> 3, d1 = (dx + w - 1) >> 3;
    for (int k = 0; k < n; k++) {
        if (!(mask >> k & 1)) continue;
        u32 sp = R32(src + 8 + k * 4), dp = R32(dst + 8 + k * 4);
        for (int y = 0; y < h; y++) {
            memset(buf[y], !sp ? 0 : sp == ~0u ? 255 : 0, 260);
            if (sp && sp != ~0u) for (int i = 0; i < bytes; i++) buf[y][i + 1] = R8(sp + (sy + y) * srow + from + i);
        }
        for (int y = 0; y < h; y++) for (int i = d0; i <= d1; i++) {
            int q = i - d0 + 1, b = shift >= 0 ? (buf[y][q] << 8 | buf[y][q + 1]) >> (8 - shift) & 255 : (buf[y][q - 1] << 8 | buf[y][q]) >> -shift & 255;
            u32 at = dp + (dy + y) * drow + i;
            int old = R8(at), m = 255, v = 0;
            if (i == d0) m &= 255 >> (dx & 7);
            if (i == d1) m &= 255 << (7 - ((dx + w - 1) & 7));
            if (f & 0x80) v |= b & old;
            if (f & 0x40) v |= b & ~old;
            if (f & 0x20) v |= ~b & old;
            if (f & 0x10) v |= ~b & ~old;
            W8(at, (old & ~m) | (v & m & 255));
        }
        c->cyc -= (w / 16 + 1) * h * 12;
    }
}
/* Fenster haben eine Ebene mit eigenem Nullpunkt und Rand; 0: ausserhalb */
static int in_layer(u32 rp, int *x, int *y) {
    u32 l = R32(rp), bm = R32(rp + 4);
    if (l && l < RAM_SIZE - 32) {
        *x += (i16)R16(l + 16); *y += (i16)R16(l + 18);
        if (*x < (i16)R16(l + 16) || *y < (i16)R16(l + 18) || *x > (i16)R16(l + 20) || *y > (i16)R16(l + 22)) return 0;
    }
    return bm && *x >= 0 && *y >= 0 && *x < R16(bm) * 8 && *y < R16(bm + 2);
}
static void plot_pen(u32 rp, int x, int y, int pen, int mode) {
    u32 bm = R32(rp + 4);
    if (!in_layer(rp, &x, &y)) return;
    for (int p = 0; p < R8(bm + 5); p++) {
        u32 at = R32(bm + 8 + p * 4) + y * R16(bm) + x / 8;
        int bit = 128 >> (x & 7), old = R8(at);
        if (R8(rp + 24) >> p & 1) W8(at, mode & 2 ? (pen >> p & 1 ? old ^ bit : old) : pen >> p & 1 ? old | bit : old & ~bit);
    }
}
static void plot(u32 rp, int x, int y) { int m = R8(rp + 28); plot_pen(rp, x, y, m & 4 ? R8(rp + 26) : R8(rp + 25), m); }
/* Muster und Vorlagen: gesetzte Punkte im Vordergrund, die uebrigen je nach Zeichenart im Hintergrund */
static void plot_on(u32 rp, int x, int y, int on) {
    int m = R8(rp + 28);
    if (m & 4) on = !on;
    if (on) plot_pen(rp, x, y, R8(rp + 25), m); else if (m & 1) plot_pen(rp, x, y, R8(rp + 26), m);
}
/* Flaeche mit dem Muster des RastPorts (AreaPtrn) */
static void plot_area(u32 rp, int x, int y) {
    u32 p = R32(rp + 8);
    int size = (i8)R8(rp + 29), gx = x, gy = y;
    if (!p) { plot(rp, x, y); return; }
    if (size >= 0) { if (R32(rp)) gx += (i16)R16(R32(rp) + 16), gy += (i16)R16(R32(rp) + 18); plot_on(rp, x, y, R16(p + (gy & ((1 << size) - 1)) * 2) >> (15 - (gx & 15)) & 1); return; }
    int pen = 0, rows = 1 << -size;
    for (int k = 0; k < 8 && R32(rp + 4) && k < R8(R32(rp + 4) + 5); k++) pen |= (R16(p + ((y & (rows - 1)) + k * rows) * 2) >> (15 - (x & 15)) & 1) << k;
    plot_pen(rp, x, y, pen, R8(rp + 28));
}
static void draw_line(u32 rp, int x1, int y1) {
    int x = (i16)R16(rp + 36), y = (i16)R16(rp + 38), dx = abs(x1 - x), dy = -abs(y1 - y), sx = x < x1 ? 1 : -1, sy = y < y1 ? 1 : -1, e = dx + dy;
    for (int n = 0; n < 4096; n++) {
        plot(rp, x, y);
        if (x == x1 && y == y1) break;
        int e2 = 2 * e;
        if (e2 >= dy) { e += dy; x += sx; }
        if (e2 <= dx) { e += dx; y += sy; }
    }
    W16(rp + 36, x1); W16(rp + 38, y1);
}
/* Eingebaute Schrift als TextFont (8x8 wie topaz.font); erst angelegt, wenn ein Programm eine Schrift verlangt */
static int glyph(int ch, int xx, int yy) {
    int k = 0;
    while (k < FONT_N && font_chars[k] != ch) k++;
    if (k == FONT_N) k = 0;
    return FONT_AT((k * FONT_H + 3 + yy * 3) * FONT_W + xx * 13 / 8 + 1) > 7;
}
static u32 topaz(void) {
    u32 g = D.base[L_GFX];
    if (R32(g + 0x9A)) return R32(g + 0x9A);
    u32 f = get(64 + 225 * 4 + 224 * 8, 0), loc = f + 64, data = loc + 225 * 4;
    if (!f) return 0;
    memcpy(ram + f + 52, "topaz.font", 10); W32(f + 10, f + 52); W8(f + 8, 12);
    W16(f + 20, 8); W8(f + 23, 0x43); W16(f + 24, 8); W16(f + 26, 6); W16(f + 28, 1); W8(f + 32, 32); W8(f + 33, 255);
    W32(f + 34, data); W16(f + 38, 224); W32(f + 40, loc);
    for (int c = 0; c < 225; c++) { W16(loc + c * 4, (c == 224 ? 0 : c) * 8); W16(loc + c * 4 + 2, 8); }
    for (int c = 0; c < 224; c++) for (int y = 0; y < 8; y++) { int v = 0; for (int x = 0; x < 8; x++) v = v << 1 | glyph(c + 32, x, y); W8(data + y * 224 + c, v); }
    W32(g + 0x9A, f);
    return f;
}
static int glyph_width(u32 f, int ch) {
    int lo = R8(f + 32), hi = R8(f + 33), i = ch < lo || ch > hi ? hi - lo + 1 : ch - lo;
    int w = R32(f + 44) ? (i16)R16(R32(f + 44) + i * 2) : R16(f + 24);
    return w + (R32(f + 48) ? (i16)R16(R32(f + 48) + i * 2) : 0);
}
static int text_width(u32 rp, u32 str, int n) {
    u32 f = R32(rp + 52);
    int w = 0;
    for (int i = 0; i < n; i++) w += (f ? glyph_width(f, R8(str + i)) : 8) + (i16)R16(rp + 64);
    return w;
}
static void draw_text(u32 rp, u32 str, int n) {
    u32 f = R32(rp + 52);
    int x = (i16)R16(rp + 36), y = (i16)R16(rp + 38) - (f ? R16(f + 26) : 6), style = R8(rp + 56);
    for (int i = 0; i < n; i++) {
        int ch = R8(str + i);
        if (!f) { for (int yy = 0; yy < 8; yy++) for (int xx = 0; xx < 8; xx++) plot_on(rp, x + xx, y + yy, glyph(ch, xx, yy)); x += 8; continue; }
        int lo = R8(f + 32), hi = R8(f + 33), k = ch < lo || ch > hi ? hi - lo + 1 : ch - lo, h = R16(f + 20);
        u32 loc = R32(f + 40) + k * 4, data = R32(f + 34);
        int from = R16(loc), bits = R16(loc + 2), wide = R32(f + 44) ? (i16)R16(R32(f + 44) + k * 2) : R16(f + 24), kern = R32(f + 48) ? (i16)R16(R32(f + 48) + k * 2) : 0;
        x += kern;
        for (int yy = 0; yy < h; yy++) for (int xx = 0; xx < (wide > bits ? wide : bits); xx++) {
            #define BIT(q) ((q) >= 0 && (q) < bits && R8(data + yy * R16(f + 38) + (from + (q)) / 8) >> (7 - ((from + (q)) & 7)) & 1)
            int on = BIT(xx) || (style & 2 && BIT(xx - 1)) || (style & 1 && yy == R16(f + 26) + 1);
            if (on || xx < wide) plot_on(rp, x + xx, y + yy, on);
        }
        x += wide + (i16)R16(rp + 64);
    }
    W16(rp + 36, x);
}
static void set_font(u32 rp, u32 f) { W32(rp + 52, f); if (f) { W8(rp + 57, R8(f + 23)); W16(rp + 58, R16(f + 20)); W16(rp + 60, R16(f + 24)); W16(rp + 62, R16(f + 26)); } }
/* Schriften der Diskette (FONTS:): die Datei ist ein Programm, dessen Daten den TextFont enthalten */
static u32 disk_font(u32 attr) {
    char n[64], p[160];
    str_at(R32(attr), n, sizeof n);
    int want = R16(attr + 4), best = -1, f;
    if (!strncasecmp(n, "topaz", 5)) return topaz();
    snprintf(p, sizeof p, "fonts:%s", n);
    if ((f = open_file(p, 0, 0)) < 0) return 0;
    static u8 b[4 + 260 * 24];
    u32 len = file_read(f, b, sizeof b);
    D.fh[f].used = 0;
    char file[260] = "";
    for (u32 i = 0; len > 4 && i < (u32)(b[2] << 8 | b[3]) && 4 + (i + 1) * 260 <= len; i++) {
        u8 *e = b + 4 + i * 260;
        int size = e[256] << 8 | e[257];
        if (best < 0 || abs(size - want) < abs(best - want)) { best = size; snprintf(file, sizeof file, "%.255s", (char *)e); }
    }
    snprintf(p, sizeof p, "fonts:%.140s", file);
    u32 seg = *file ? load_seg(p, 0) : 0;
    if (!seg) return 0;
    u32 t = BADDR(seg) + 4 + 58;
    if (verbose) fprintf(stderr, "[dos] Schrift %s: %d hoch\n", file, R16(t + 20));
    return t;
}
/* -- Flaechen und Bilder ------------------------------------------------ */
static void fill(u32 rp, int x0, int y0, int x1, int y1) { for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) plot_area(rp, x, y); }
static void set_rast(u32 rp, int pen) {
    u32 bm = R32(rp + 4), l = R32(rp);
    if (!bm) return;
    int w = R16(bm) * 8, h = R16(bm + 2);
    if (l) { for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) plot_pen(rp, x, y, pen, 0); return; }
    for (int p = 0; p < R8(bm + 5); p++) for (int i = 0; i < R16(bm) * h; i++) W8(R32(bm + 8 + p * 4) + i, pen >> p & 1 ? 255 : 0);
}
static int bitmap_pixel(u32 bm, int x, int y) {
    int v = 0;
    if (x < 0 || y < 0 || x >= R16(bm) * 8 || y >= R16(bm + 2)) return 0;
    for (int p = 0; p < R8(bm + 5); p++) { u32 a = R32(bm + 8 + p * 4); v |= (a == ~0u ? 1 : a ? R8(a + y * R16(bm) + x / 8) >> (7 - (x & 7)) & 1 : 0) << p; }
    return v;
}
static int minterm(int f, int s, int d) { return (f & 0x80 ? s & d : 0) | (f & 0x40 ? s & ~d : 0) | (f & 0x20 ? ~s & d : 0) | (f & 0x10 ? ~s & ~d : 0); }
/* Bild nach RastPort, wahlweise mit Schablone (eine Ebene) */
static void blit_rast(Cpu *c, u32 bm, int sx, int sy, u32 rp, int dx, int dy, int w, int h, int f, u32 mask) {
    int row = bm ? R16(bm) : 0;
    if (!R32(rp + 4) || w <= 0 || h <= 0 || w > 2048 || h > 2048) return;
    int *buf = malloc(sizeof(int) * w * h);
    if (!buf) return;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) buf[y * w + x] = bitmap_pixel(bm, sx + x, sy + y);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        int px = dx + x, py = dy + y;
        if (mask && !(R8(mask + (sy + y) * row + (sx + x) / 8) >> (7 - ((sx + x) & 7)) & 1)) continue;
        if (!in_layer(rp, &px, &py)) continue;
        int v = minterm(f, buf[y * w + x], bitmap_pixel(R32(rp + 4), px, py));
        plot_pen(rp, dx + x, dy + y, v & 255, 0);
    }
    free(buf);
    c->cyc -= (w / 16 + 1) * h * 12;
}
static void draw_image(u32 rp, u32 im, int x, int y) {
    for (int n = 0; im && n < 200; n++, im = R32(im + 16)) {
        int l = x + (i16)R16(im), t = y + (i16)R16(im + 2), w = R16(im + 4), h = R16(im + 6), row = (w + 15) / 16 * 2, pick = R8(im + 14), rest = R8(im + 15);
        u32 data = R32(im + 10);
        for (int yy = 0; yy < h; yy++) for (int xx = 0; xx < w; xx++) {
            int v = 0, k = 0;
            for (int p = 0; p < 8; p++) {
                if (pick >> p & 1) { if (data && k < R16(im + 8)) v |= (R8(data + (k * h + yy) * row + xx / 8) >> (7 - (xx & 7)) & 1) << p; k++; }
                else v |= rest & 1 << p;
            }
            plot_pen(rp, l + xx, t + yy, v, 0);
        }
    }
}
static void draw_border(u32 rp, u32 b, int x, int y) {
    u32 keep = R32(rp + 24); u32 at = R32(rp + 36);
    for (int n = 0; b && n < 200; n++, b = R32(b + 12)) {
        W8(rp + 25, R8(b + 4)); W8(rp + 26, R8(b + 5)); W8(rp + 28, R8(b + 6));
        for (int i = 0; i < R8(b + 7); i++) {
            int px = x + (i16)R16(b) + (i16)R16(R32(b + 8) + i * 4), py = y + (i16)R16(b + 2) + (i16)R16(R32(b + 8) + i * 4 + 2);
            if (i) draw_line(rp, px, py); else { W16(rp + 36, px); W16(rp + 38, py); }
        }
    }
    W32(rp + 24, keep); W32(rp + 36, at);
}
static int str_len(u32 a) { int n = 0; while (a && n < 500 && R8(a + n)) n++; return n; }
static void draw_itext(u32 rp, u32 t, int x, int y) {
    u32 keep = R32(rp + 24), at = R32(rp + 36), font = R32(rp + 52);
    for (int n = 0; t && n < 200; n++, t = R32(t + 16)) {
        W8(rp + 25, R8(t)); W8(rp + 26, R8(t + 1)); W8(rp + 28, R8(t + 2));
        W16(rp + 36, x + (i16)R16(t + 4)); W16(rp + 38, y + (i16)R16(t + 6) + (font ? R16(font + 26) : 6));
        draw_text(rp, R32(t + 12), str_len(R32(t + 12)));
    }
    W32(rp + 24, keep); W32(rp + 36, at);
}
/* Vielecke: AreaMove/AreaDraw sammeln Punkte in AreaInfo (Felder: Anfang, Schreibstelle, Art-Anfang, Art, Zahl, Hoechstzahl) */
static int area_point(u32 rp, int x, int y, int kind) {
    u32 ai = R32(rp + 16);
    if (!ai || R16(ai + 16) >= R16(ai + 18)) return -1;
    u32 v = R32(ai + 4), f = R32(ai + 12);
    W16(v, x); W16(v + 2, y); W8(f, kind); W32(ai + 4, v + 4); W32(ai + 12, f + 1); W16(ai + 16, R16(ai + 16) + 1);
    return 0;
}
static void area_end(u32 rp) {
    u32 ai = R32(rp + 16);
    if (!ai) return;
    int n = R16(ai + 16), lo = 9999, hi = -9999;
    u32 v = R32(ai), f = R32(ai + 8);
    for (int i = 0; i < n; i++) { int y = (i16)R16(v + i * 4 + 2); if (y < lo) lo = y; if (y > hi) hi = y; }
    for (int y = lo; y <= hi && y < 1024; y++) {
        int xs[256], k = 0;
        for (int i = 0, first = 0; i < n; i++) {
            if (!R8(f + i)) first = i;
            int j = i + 1 < n && R8(f + i + 1) ? i + 1 : first;
            int x0 = (i16)R16(v + i * 4), y0 = (i16)R16(v + i * 4 + 2), x1 = (i16)R16(v + j * 4), y1 = (i16)R16(v + j * 4 + 2);
            if (y0 == y1) { if (y == y0) for (int x = x0 < x1 ? x0 : x1; x <= (x0 < x1 ? x1 : x0); x++) plot_area(rp, x, y); continue; }
            if ((y >= y0 && y < y1) || (y >= y1 && y < y0)) if (k < 256) xs[k++] = x0 + (y - y0) * (x1 - x0) / (y1 - y0);
        }
        for (int i = 0; i < k; i++) for (int j = i + 1; j < k; j++) if (xs[j] < xs[i]) { int q = xs[i]; xs[i] = xs[j]; xs[j] = q; }
        for (int i = 0; i + 1 < k; i += 2) for (int x = xs[i]; x <= xs[i + 1]; x++) plot_area(rp, x, y);
    }
    W32(ai + 4, v); W32(ai + 12, f); W16(ai + 16, 0);
}
static void flood(u32 rp, int mode, int x, int y) {
    u32 bm = R32(rp + 4);
    int px = x, py = y;
    if (!in_layer(rp, &px, &py)) return;
    int w = R16(bm) * 8, h = R16(bm + 2), ox = px - x, oy = py - y, edge = R8(rp + 27), from = bitmap_pixel(bm, px, py), n = 0;
    u8 *seen = calloc(w * h, 1); int *st = malloc(sizeof(int) * w * h * 4 + 16);
    if (seen && st) for (st[n++] = py * w + px; n;) {
        int k = st[--n], kx = k % w, ky = k / w, lx = kx - ox, ly = ky - oy;
        if (seen[k] || !in_layer(rp, &lx, &ly)) continue;
        int v = bitmap_pixel(bm, kx, ky);
        if (mode ? v != from : v == edge) continue;
        seen[k] = 1;
        if (kx) st[n++] = k - 1;
        if (kx + 1 < w) st[n++] = k + 1;
        if (ky) st[n++] = k - w;
        if (ky + 1 < h) st[n++] = k + w;
    }
    if (seen) for (int k = 0; k < w * h; k++) if (seen[k]) plot_area(rp, k % w - ox, k / w - oy);
    free(seen); free(st);
}
static void ellipse(u32 rp, int cx, int cy, int a, int b) {
    if (a < 0 || b < 0 || a > 2000 || b > 2000) return;
    int lx = a;
    for (int y = 0; y <= b; y++) {
        int x = a;
        while (x > 0 && (i64)x * x * b * b + (i64)y * y * a * a > (i64)a * a * b * b + (i64)a * b * (a > b ? a : b) / 2) x--;
        for (int k = x; k <= (lx > x ? lx - 1 : x) || k == x; k++) { plot(rp, cx + k, cy + y); plot(rp, cx - k, cy + y); plot(rp, cx + k, cy - y); plot(rp, cx - k, cy - y); }
        lx = x;
    }
}
static void set_colour(u32 vp, int i, int v) { u32 cm = R32(vp + 4); if (cm && i >= 0 && i < R16(cm + 2)) W16(R32(cm + 4) + i * 2, v); }
static u32 new_colours(int n) { u32 m = get(8 + n * 2, 0); W16(m + 2, n); W32(m + 4, m + 8); return m; }
static void init_rastport(u32 rp) { memset(ram + (rp & (RAM_SIZE - 1)), 0, 100); W8(rp + 24, 0xFF); W8(rp + 25, 0xFF); W8(rp + 27, 0xFF); W8(rp + 28, 1); W16(rp + 34, 0xFFFF); }
static int wait_frames(Cpu *c, u32 id, int n) {
    if (!D.until) D.until = frame_count + n;
    if (frame_count < (int)D.until) { wait_again(c, id); return 2; }
    D.until = 0;
    return 1;
}
static int gfx_lib(Cpu *c, int off, u32 id, u32 *r) {
    u32 *d = c->d, *a = c->a;
    *r = 0;
    switch (off) {
    case 30: blit_bitmap(c); *r = R8(a[1] + 5); return 1;
    case 60: draw_text(a[1], a[0], d[0] & 0xFFFF); return 1;
    case 192: for (int i = 0; i < (int)d[0]; i++) set_colour(a[0], i, R16(a[1] + i * 2)); refresh_view(); return 1;
    case 198: init_rastport(a[1]); return 1;
    case 204: memset(ram + (a[0] & (RAM_SIZE - 1)), 0, 40); W8(a[0] + 34, 0x24); return 1;
    case 210: build_view(a[1]); return 1;
    case 216: return 1;                          /* MakeVPort: erledigt MrgCop mit */
    case 222: load_view(a[1]); hw_write(0xDFF096, 0x83A0, 2); return 1;
    case 228: *r = d[0]; return 1;               /* WaitBlit */
    case 240: W16(a[1] + 36, d[0]); W16(a[1] + 38, d[1]); return 1;
    case 246: draw_line(a[1], (i16)d[0], (i16)d[1]); return 1;
    case 270: return wait_frames(c, id, 1);
    case 306:                                    /* RectFill */
        fill(a[1], (i16)d[0], (i16)d[1], (i16)d[2], (i16)d[3]);
        return 1;
    case 318: { int x = (i16)d[0], y = (i16)d[1]; *r = in_layer(a[1], &x, &y) ? (u32)bitmap_pixel(R32(a[1] + 4), x, y) : ~0u; return 1; }
    case 36:                                     /* BltTemplate */
        for (int y = 0; y < (i16)d[5]; y++) for (int x = 0; x < (i16)d[4]; x++) { int b = (d[0] & 15) + x; plot_on(a[1], (i16)d[2] + x, (i16)d[3] + y, R8(a[0] + y * (i16)d[1] + b / 8) >> (7 - (b & 7)) & 1); }
        return 1;
    case 42: { int f = R32(a[1] + 52) ? R16(R32(a[1] + 52) + 26) : 6, y = (i16)R16(a[1] + 38) - f; for (int k = 0; k < (R32(a[1] + 52) ? R16(R32(a[1] + 52) + 20) : 8); k++) for (int x = (i16)R16(a[1] + 36); x < 1024; x++) plot_pen(a[1], x, y + k, 0, 0); return 1; }
    case 48: { int f = R32(a[1] + 52) ? R16(R32(a[1] + 52) + 26) : 6; for (int y = (i16)R16(a[1] + 38) - f; y < 512; y++) for (int x = y < (i16)R16(a[1] + 38) - f + 8 ? (i16)R16(a[1] + 36) : 0; x < 1024; x++) plot_pen(a[1], x, y, 0, 0); return 1; }
    case 54: *r = text_width(a[1], a[0], d[0] & 0xFFFF); return 1;
    case 66: set_font(a[1], a[0]); *r = 1; return 1;
    case 72: *r = topaz(); { char s[64]; str_at(R32(a[0]), s, sizeof s); if (strncasecmp(s, "topaz", 5)) *r = 0; } return 1;
    case 78: return 1;
    case 84: *r = 7; return 1;                   /* AskSoftStyle */
    case 90: W8(a[1] + 56, (R8(a[1] + 56) & ~d[1]) | (d[0] & d[1])); *r = R8(a[1] + 56); return 1;
    case 180: ellipse(a[1], (i16)d[0], (i16)d[1], (i16)d[2], (i16)d[3]); return 1;
    case 234: set_rast(a[1], d[0]); return 1;
    case 252: *r = area_point(a[1], (i16)d[0], (i16)d[1], 0); return 1;
    case 258: *r = area_point(a[1], (i16)d[0], (i16)d[1], 1); return 1;
    case 264: area_end(a[1]); return 1;
    case 282: memset(ram + (a[0] & (RAM_SIZE - 1)), 0, 24); W32(a[0], a[1]); W32(a[0] + 4, a[1]); W32(a[0] + 8, a[1] + (d[0] & 0xFFFF) * 4); W32(a[0] + 12, a[1] + (d[0] & 0xFFFF) * 4); W16(a[0] + 18, d[0]); return 1;
    case 330: flood(a[1], d[2], (i16)d[0], (i16)d[1]); *r = 1; return 1;
    case 336: for (int i = 0; i < (int)(d[0] & 0xFFFF); i++) draw_line(a[1], (i16)R16(a[0] + i * 4), (i16)R16(a[0] + i * 4 + 2)); return 1;
    case 384: *r = hw_read(0xDFF004, 2) << 8 & 0x100; *r |= hw_read(0xDFF006, 2) >> 8; return 1;
    case 396: {                                  /* ScrollRaster */
        int dx = (i16)d[0], dy = (i16)d[1], x0 = (i16)d[2], y0 = (i16)d[3], x1 = (i16)d[4], y1 = (i16)d[5];
        for (int yy = 0; yy <= y1 - y0; yy++) for (int xx = 0; xx <= x1 - x0; xx++) {
            int x = dx < 0 ? x1 - xx : x0 + xx, y = dy < 0 ? y1 - yy : y0 + yy, sx = x + dx, sy = y + dy, v = 0;
            if (sx < x0 || sx > x1 || sy < y0 || sy > y1) v = R8(a[1] + 26); else if (in_layer(a[1], &sx, &sy)) v = bitmap_pixel(R32(a[1] + 4), sx, sy);
            plot_pen(a[1], x, y, v, 0);
        }
        return 1; }
    case 468: W32(a[0], a[1]); W32(a[0] + 4, d[0]); *r = a[0]; return 1;
    case 474: { u32 f = R32(a[1] + 52) ? R32(a[1] + 52) : topaz(); W32(a[0], R32(f + 10)); W16(a[0] + 4, R16(f + 20)); W8(a[0] + 6, R8(f + 22)); W8(a[0] + 7, R8(f + 23)); return 1; }
    case 432: case 438: return 1;
    case 552: { int x = (i16)d[0], y = (i16)d[1]; if (in_layer(a[0], &x, &y)) blit_rast(c, R32(a[0] + 4), x, y, a[1], (i16)d[2], (i16)d[3], (i16)d[4], (i16)d[5], d[6] & 255, 0); return 1; }
    case 606: blit_rast(c, a[0], (i16)d[0], (i16)d[1], a[1], (i16)d[2], (i16)d[3], (i16)d[4], (i16)d[5], d[6] & 255, 0); *r = 1; return 1;
    case 636: blit_rast(c, a[0], (i16)d[0], (i16)d[1], a[1], (i16)d[2], (i16)d[3], (i16)d[4], (i16)d[5], d[6] & 255, a[2]); return 1;
    case 312:                                    /* BltPattern */
        for (int y = (i16)d[1]; y <= (i16)d[3]; y++) for (int x = (i16)d[0]; x <= (i16)d[2]; x++) { int k = x - (i16)d[0]; if (!a[0] || R8(a[0] + (y - (i16)d[1]) * (i16)d[4] + k / 8) >> (7 - (k & 7)) & 1) plot_area(a[1], x, y); }
        return 1;
    case 324: plot(a[1], (i16)d[0], (i16)d[1]); return 1;
    case 288: set_colour(a[0], d[0], (d[1] & 15) << 8 | (d[2] & 15) << 4 | (d[3] & 15)); refresh_view(); return 1;
    case 300:                                    /* BltClear */
        /* Zeilenweise: der Blitter kennt nur 10 Bit Zeilen und 6 Bit Worte, der Rest des Registers faellt weg */
        for (u32 i = 0, w = d[0] >> 1 & 63, h = d[0] >> 16 & 1023, n = d[1] & 2 ? (h ? h : 1024) * (w ? w : 64) * 2 : d[0]; i < n; i++) W8(a[1] + i, 0);
        return 1;
    case 342: W8(a[1] + 25, d[0]); return 1;
    case 348: W8(a[1] + 26, d[0]); return 1;
    case 354: W8(a[1] + 28, d[0]); return 1;
    case 360: memset(ram + (a[1] & (RAM_SIZE - 1)), 0, 18); W16(a[1] + 12, 0x2C); W16(a[1] + 14, 0x81); return 1;
    case 390: { u32 w = ((d[1] & 0xFFFF) + 15) / 16 * 2; W16(a[0], w); W16(a[0] + 2, (d[2] & 0xFFFF)); W8(a[0] + 4, 0); W8(a[0] + 5, d[0]); W16(a[0] + 6, 0); return 1; }
    case 402: return 1;                          /* WaitBOVP */
    case 408: {                                  /* GetSprite */
        int n = (i16)d[0];
        if (n < 0) for (n = 1; n < 8 && D.sprites >> n & 1; n++) ;
        if (n > 7 || D.sprites >> n & 1) n = -1; else { D.sprites |= 1 << n; W16(a[0] + 10, n); }
        *r = n; return 1; }
    case 414: D.sprites &= ~(1 << (d[0] & 7)); D.sprite[d[0] & 7] = 0; refresh_view(); return 1;
    case 420: case 426: {                        /* ChangeSprite, MoveSprite */
        int n = R16(a[1] + 10) & 7;
        if (off == 420) W32(a[1], a[2]); else { W16(a[1] + 6, d[0]); W16(a[1] + 8, d[1]); }
        int vx = a[0] ? (i16)R16(a[0] + 28) : 0, vy = a[0] ? (i16)R16(a[0] + 30) : 0;
        place_sprite(R32(a[1]), R16(a[1] + 4), (i16)R16(a[1] + 6) + vx, (i16)R16(a[1] + 8) + vy);
        if (D.sprite[n] != R32(a[1])) { D.sprite[n] = R32(a[1]); refresh_view(); }
        return 1; }
    case 456: case 462: *r = d[0]; return 1;     /* OwnBlitter, DisownBlitter: aendern kein Register */
    case 492: *r = gap_alloc((d[0] + 15) / 16 * 2 * d[1], 2); return 1;
    case 498: gap_free(a[0], (d[0] + 15) / 16 * 2 * d[1]); return 1;
    case 366: ucop_bump(a[1]); return 1;
    case 372: ucop_put(a[1], 0, d[0] & 0x1FE, d[1]); return 1;
    case 378: ucop_put(a[1], 1, d[0], d[1]); return 1;
    case 594: ucop_init(a[0], d[0] & 0xFFFF); *r = R32(a[0] + 4); return 1;
    case 540: ucop_free(a[0]); return 1;
    case 564: if (a[0]) { if (R32(D.base[L_GFX] + 0x32) == R32(a[0] + 4)) load_view(0); gap_free(R32(a[0] + 4), COP_WORDS * 2); gap_free(a[0], 16); } return 1;
    case 570: *r = new_colours(d[0]); return 1;
    case 576: if (a[0]) gap_free(a[0], 8 + R16(a[0] + 2) * 2); return 1;
    case 582: *r = a[0] && d[0] < R16(a[0] + 2) ? R16(R32(a[0] + 4) + d[0] * 2) : ~0u; return 1;
    }
    return 0;
}
static u32 open_screen(u32 ns) {
    u32 s = get(360, 0), vp = s + 0x2C, bm = s + 0xB8, ib = D.base[L_INT], cm = new_colours(32), ri = get(12, 0);
    static const u16 base[4] = {0x05A, 0xFFF, 0x002, 0xF80};
    for (int i = 0; i < 8; i += 2) W16(s + 8 + i, R16(ns + i));
    int w = R16(ns + 4), h = R16(ns + 6), depth = R16(ns + 8);
    W16(s + 0x14, R16(ns + 14)); W32(s + 0x16, R32(ns + 20));
    if (R16(ns + 14) & 0x40 && R32(ns + 28)) for (int i = 0; i < 40; i += 4) W32(bm + i, R32(R32(ns + 28) + i));
    else {
        W16(bm, (w + 15) / 16 * 2); W16(bm + 2, h); W8(bm + 5, depth);
        for (int i = 0; i < depth; i++) { u32 p = get((w + 15) / 16 * 2 * h, 2); if (!p) return 0; W32(bm + 8 + i * 4, p); }
        W16(s + 0x14, R16(s + 0x14) & ~0x40);
    }
    for (int i = 0; i < 32; i++) W16(cm + 8 + i * 2, base[i & 3]);
    init_rastport(s + 0x54); W32(s + 0x58, bm);
    W32(vp + 4, cm); W16(vp + 24, w); W16(vp + 26, h); W16(vp + 28, R16(ns)); W16(vp + 30, R16(ns + 2)); W16(vp + 32, R16(ns + 12)); W8(vp + 34, 0x24);
    W32(vp + 36, ri); W32(ri + 4, bm);
    u32 view = ib + 0x22;
    W32(s, R32(ib + 0x3C)); W32(vp, R32(view)); W32(ib + 0x3C, s); W32(ib + 0x38, s);
    W32(vp, 0); W32(view, vp); W16(view + 12, 0x2C); W16(view + 14, 0x81);
    build_view(view); load_view(view);
    hw_write(0xDFF096, 0x83A0, 2);
    return s;
}
/* -- Fenster ------------------------------------------------------------ */
enum { W_SCREEN = 46, W_RP = 50, W_IDCMP = 82, W_PORT = 86, W_REPLY = 90, W_LAYER = 124, W_SAVE = 132, W_OPEN = 136, W_SIZE = 140 };
static struct {
    u32 gadget, menu, menu_win; i32 inside, item, sub, moved, gx, gy, ticks;                /* gedrueckter Knopf, offenes Menue */
    u32 save[2]; i16 box[2][4];                                                   /* vom Menue verdeckte Bereiche */
    struct { u32 now, next[4]; i32 left; u32 due; } snd[4];                       /* audio.device je Kanal */
    i32 taken; u32 bar;
} G;
static void gui_clear(void) { memset(&G, 0, sizeof G); }
static void gui_state(State *s) { if (dos_more & 2) ST(s, G); }
static u32 win_active(void) { return R32(D.base[L_INT] + 0x34); }
static int scr_x(u32 sc) { return R16(sc + 0x4C) & 0x8000 ? D.mx : D.mx / 2; }
static int scr_y(u32 sc) { return R16(sc + 0x4C) & 4 ? D.my : D.my / 2; }
/* Nachricht an ein Fenster; beantwortete Nachrichten werden wiederverwendet */
static void idcmp(u32 w, u32 class, int code, u32 item) {
    if (!w || !(R32(w + W_IDCMP) & class) || !R32(w + W_PORT)) return;
    u32 m = first_of(R32(w + W_REPLY) + 20);
    if (m) unlink_node(m);
    else {
        if (R16(w + W_OPEN) >= 60 || (class & 0x400010 && R16(w + W_OPEN) >= 20)) return;       /* niemand liest mit */
        if (!(m = get(56, 0))) return;
        W16(w + W_OPEN, R16(w + W_OPEN) + 1);
    }
    u32 sc = R32(w + W_SCREEN);
    W32(m + 14, R32(w + W_REPLY)); W16(m + 18, 52);
    W32(m + 20, class); W16(m + 24, code); W16(m + 26, D.qual | 0x8000); W32(m + 28, item);
    W16(m + 32, scr_x(sc) - (i16)R16(w + 4)); W16(m + 34, scr_y(sc) - (i16)R16(w + 6));
    W32(m + 36, frame_count / 50); W32(m + 40, frame_count % 50 * 20000); W32(m + 44, w);
    put_msg(R32(w + W_PORT), m);
}
static void set_active(u32 w) {               /* samt Kennzeichen WINDOWACTIVE */
    u32 ib = D.base[L_INT], old = R32(ib + 0x34);
    if (old && old < RAM_SIZE - 28) W32(old + 24, R32(old + 24) & ~0x2000u);
    if (w) W32(w + 24, R32(w + 24) | 0x2000);
    W32(ib + 0x34, w);
}
static u32 new_port(int sig) {
    u32 p = get(34, 0);
    int n = -1;
    if (sig) { for (n = 31; n >= 16 && D.sig_alloc >> n & 1; n--) ; if (n >= 16) D.sig_alloc |= 1u << n; }
    W8(p + 8, 4); W8(p + 14, n < 16 ? 2 : 0); W8(p + 15, n < 0 ? 0 : n); W32(p + 16, D.proc); new_list(p + 20);
    return p;
}
static void set_idcmp(u32 w, u32 flags) {
    if (flags && !R32(w + W_REPLY)) W32(w + W_REPLY, new_port(0));
    if (flags && !R32(w + W_PORT)) W32(w + W_PORT, new_port(1));
    if (!flags && R32(w + W_PORT)) {
        u32 p = R32(w + W_PORT), m;
        while ((m = first_of(p + 20))) { unlink_node(m); gap_free(m, 56); W16(w + W_OPEN, R16(w + W_OPEN) - 1); }
        D.sig_alloc &= ~(1u << (R8(p + 15) & 31)); gap_free(p, 34); W32(w + W_PORT, 0);
    }
    W32(w + W_IDCMP, flags);
}
/* Bereich des Bildschirms sichern (ergibt den Speicher) und zuruecklegen; ganze Bytes, x und w dafuer gerundet */
static u32 area_save(u32 bm, int x, int y, int w, int h, u32 from) {
    int x0 = x < 0 ? 0 : x / 8, x1 = (x + w + 7) / 8, y1 = y + h;
    if (y < 0) y = 0;
    if (x1 > R16(bm)) x1 = R16(bm);
    if (y1 > R16(bm + 2)) y1 = R16(bm + 2);
    if (x1 <= x0 || y1 <= y) return 0;
    u32 size = (x1 - x0) * (y1 - y) * R8(bm + 5) + 8, a = from ? from : get(size, 0), at = a + 8;
    if (!a) return 0;
    if (!from) W32(a, size);
    for (int p = 0; p < R8(bm + 5); p++) for (int yy = y; yy < y1; yy++) for (int i = x0; i < x1; i++, at++) {
        u32 b = R32(bm + 8 + p * 4) + yy * R16(bm) + i;
        if (from) W8(b, R8(at)); else W8(at, R8(b));
    }
    if (from) { gap_free(from, R32(from)); return 0; }
    return a;
}
static void box(u32 rp, int x0, int y0, int x1, int y1, int pen) {
    for (int x = x0; x <= x1; x++) plot_pen(rp, x, y0, pen, 0), plot_pen(rp, x, y1, pen, 0);
    for (int y = y0; y <= y1; y++) plot_pen(rp, x0, y, pen, 0), plot_pen(rp, x1, y, pen, 0);
}
static void solid(u32 rp, int x0, int y0, int x1, int y1, int pen, int mode) { for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) plot_pen(rp, x, y, pen, mode); }
static void label(u32 rp, const char *s, u32 at, int x, int y, int fg, int bg) {
    for (int i = 0; s ? s[i] : R8(at + i); i++) for (int yy = 0; yy < 8; yy++) for (int xx = 0; xx < 8; xx++) plot_pen(rp, x + i * 8 + xx, y + yy, glyph(s ? (u8)s[i] : R8(at + i), xx, yy) ? fg : bg, 0);
}
static int gad_rect(u32 w, u32 g, int *x, int *y, int *wd, int *h) {
    int f = R16(g + 12), W = (i16)R16(w + 8), H = (i16)R16(w + 10);
    u32 q = R16(g + 16) & 0x1000 ? R32(w + 36) : 0;                 /* Knopf im Requester: zaehlt ab dessen Ecke */
    if (q) W = (i16)R16(q + 8), H = (i16)R16(q + 10);
    *x = (i16)R16(g + 4) + (f & 0x10 ? W - 1 : 0); *y = (i16)R16(g + 6) + (f & 8 ? H - 1 : 0);
    *wd = (i16)R16(g + 8) + (f & 0x20 ? W : 0); *h = (i16)R16(g + 10) + (f & 0x40 ? H : 0);
    if (q) *x += (i16)R16(q + 4), *y += (i16)R16(q + 6);
    return R16(g + 16) & 7;
}
static u32 win_rp(u32 w) { return R32(w + 58) ? R32(w + 58) : R32(w + W_RP); }
static void prop_knob(u32 w, u32 g, int *kx, int *ky, int *kw, int *kh) {
    int x, y, wd, h, f = R16(R32(g + 34));
    u32 p = R32(g + 34);
    gad_rect(w, g, &x, &y, &wd, &h);
    if (!(f & 8)) { x += 4; y += 2; wd -= 8; h -= 4; }
    *kw = f & 2 ? wd * R16(p + 6) / 0xFFFF : wd; *kh = f & 4 ? h * R16(p + 8) / 0xFFFF : h;
    if (*kw < 6) *kw = 6;
    if (*kh < 4) *kh = 4;
    *kx = x + (f & 2 ? (wd - *kw) * R16(p + 2) / 0xFFFF : 0); *ky = y + (f & 4 ? (h - *kh) * R16(p + 4) / 0xFFFF : 0);
}
static void draw_gadget(u32 w, u32 g) {
    u32 rp = win_rp(w);
    int x, y, wd, h, t = gad_rect(w, g, &x, &y, &wd, &h), f = R16(g + 12), on = f & 0x80;
    u32 im = on && (f & 3) == 2 && R32(g + 22) ? R32(g + 22) : R32(g + 18);
    if (t == 3 && R32(g + 34)) {
        int kx, ky, kw, kh, pf = R16(R32(g + 34));
        prop_knob(w, g, &kx, &ky, &kw, &kh);
        solid(rp, x, y, x + wd - 1, y + h - 1, 0, 0);
        if (!(pf & 8)) box(rp, x, y, x + wd - 1, y + h - 1, 1);
        if (pf & 1) solid(rp, kx, ky, kx + kw - 1, ky + kh - 1, 1, 0);
        else if (im) draw_image(rp, im, kx, ky);
        return;
    }
    if (im) { if (f & 4) draw_image(rp, im, x, y); else draw_border(rp, im, x, y); }
    if (t == 4 && R32(g + 34)) {
        u32 s = R32(g + 34), b = R32(s);
        int from = (i16)R16(s + 12), n = str_len(b), max = wd / 8;
        solid(rp, x, y, x + wd - 1, y + (h < 8 ? h : 8) - 1, 0, 0);
        for (int i = 0; i < max && from + i <= n; i++) for (int yy = 0; yy < 8; yy++) for (int xx = 0; xx < 8; xx++) {
            int v = from + i < n && glyph(R8(b + from + i), xx, yy), cur = on && from + i == (i16)R16(s + 8);
            if (v || cur) plot_pen(rp, x + i * 8 + xx, y + yy, cur ? (v ? 0 : 3) : 1, 0);
        }
        return;
    }
    if (R32(g + 26)) draw_itext(rp, R32(g + 26), x, y);
    if (on && !(f & 3)) solid(rp, x, y, x + wd - 1, y + h - 1, 0xFF, 2);
    if (on && (f & 3) == 1) { solid(rp, x - 4, y - 2, x + wd + 3, y - 1, 0xFF, 2); solid(rp, x - 4, y + h, x + wd + 3, y + h + 1, 0xFF, 2); solid(rp, x - 4, y, x - 1, y + h - 1, 0xFF, 2); solid(rp, x + wd, y, x + wd + 3, y + h - 1, 0xFF, 2); }
    if (f & 0x100) for (int yy = 0; yy < h; yy++) for (int xx = (yy & 1) * 2; xx < wd; xx += 4) plot_pen(rp, x + xx, y + yy, 0, 0);
}
static void draw_gadgets(u32 w, u32 g, int n) { for (int i = 0; g && i < 300 && n--; i++, g = R32(g)) draw_gadget(w, g); }
/* Umschalten eines Knopfs, ohne ihn neu zu malen */
static void gad_select(u32 w, u32 g, int on) {
    int f = R16(g + 12);
    if (!!(f & 0x80) == on) return;
    if ((f & 3) == 2 || (R16(g + 16) & 7) != 1) { W16(g + 12, on ? f | 0x80 : f & ~0x80); draw_gadget(w, g); return; }
    int x, y, wd, h;
    gad_rect(w, g, &x, &y, &wd, &h);
    if (!(f & 3)) solid(win_rp(w), x, y, x + wd - 1, y + h - 1, 0xFF, 2);
    else if ((f & 3) == 1) { u32 rp = win_rp(w); solid(rp, x - 4, y - 2, x + wd + 3, y - 1, 0xFF, 2); solid(rp, x - 4, y + h, x + wd + 3, y + h + 1, 0xFF, 2); solid(rp, x - 4, y, x - 1, y + h - 1, 0xFF, 2); solid(rp, x + wd, y, x + wd + 3, y + h - 1, 0xFF, 2); }
    W16(g + 12, on ? f | 0x80 : f & ~0x80);
}
static void win_frame(u32 w) {
    u32 fl = R32(w + 24), rp = R32(w + 58) ? R32(w + 58) : R32(w + W_RP), title = R32(w + 32);
    int W = (i16)R16(w + 8), H = (i16)R16(w + 10), t = R8(w + 55);
    if (fl & 0x800 || !t) return;
    if (t > 2) solid(rp, 0, 0, W - 1, t - 1, 1, 0);
    box(rp, 0, 0, W - 1, H - 1, 1);
    if (fl & 8) { solid(rp, 6, 1, 20, t - 2, 0, 0); solid(rp, 11, t / 2 - 1, 15, t / 2, 1, 0); }
    if (title && title != ~0u) label(rp, 0, title, fl & 8 ? 28 : 6, 1, 0, 1);
}
static u32 open_window(u32 nw) {
    u32 ib = D.base[L_INT], w = get(W_SIZE, 0), sc = R32(nw + 0x1E), fl = R32(nw + 14);
    if (!w) return 0;
    if (!sc) sc = R32(ib + 0x3C);
    if (!sc) {                                   /* Fenster auf der Workbench: dafuer entsteht ein Bildschirm mit ihren Farben */
        u32 ns = get(32, 0);
        W16(ns + 4, 640); W16(ns + 6, 256); W16(ns + 8, 2); W16(ns + 12, 0x8000);
        sc = open_screen(ns); gap_free(ns, 32);
        if (!sc) return 0;
    }
    int x = (i16)R16(nw), y = (i16)R16(nw + 2), W = (i16)R16(nw + 4), H = (i16)R16(nw + 6), sw = (i16)R16(sc + 12), sh = (i16)R16(sc + 14);
    for (int i = 0; i < 8; i += 2) W16(w + 4 + i, R16(nw + i));
    W32(w + 24, fl); W32(w + W_SCREEN, sc); W32(w + W_RP, sc + 0x54); W32(w + 62, R32(nw + 18)); W32(w + 32, R32(nw + 26));
    W32(w, R32(sc + 4)); W32(sc + 4, w); set_active(w);
    int plain = fl & 0x800 && !x && !y && W >= sw && H >= sh - 12;
    if (!plain) {                                /* eigene Ebene mit Nullpunkt in der Ecke des Fensters */
        dos_more |= 2;
        if (!(fl & 0x100)) W32(w + W_SAVE, area_save(sc + 0xB8, x, y, W, H, 0));
        u32 l = get(160, 0), rp = get(100, 0);
        init_rastport(rp); W32(rp + 4, sc + 0xB8); W32(rp, l); W32(l + 12, rp);
        if (R32(sc + 0x54 + 52)) set_font(rp, R32(sc + 0x54 + 52));
        W16(l + 16, x); W16(l + 18, y); W16(l + 20, x + W - 1); W16(l + 22, y + H - 1);
        W32(w + W_LAYER, l); W32(w + W_RP, rp);
        int title = R32(nw + 26) || fl & 14;
        if (!(fl & 0x800)) { W8(w + 54, 4); W8(w + 55, title ? 11 : 2); W8(w + 56, fl & 1 ? 18 : 4); W8(w + 57, fl & 1 ? 10 : 2); }
        solid(rp, 0, 0, W - 1, H - 1, 0, 0);
        win_frame(w);
        if (fl & 0x400) {                        /* GIMMEZEROZERO: innen eine zweite Ebene */
            u32 l2 = get(160, 0), rp2 = get(100, 0);
            init_rastport(rp2); W32(rp2 + 4, sc + 0xB8); W32(rp2, l2);
            W16(l2 + 16, x + R8(w + 54)); W16(l2 + 18, y + R8(w + 55)); W16(l2 + 20, x + W - 1 - R8(w + 56)); W16(l2 + 22, y + H - 1 - R8(w + 57));
            W32(w + 58, rp); W32(w + W_RP, rp2);
            W16(w + 112, W - R8(w + 54) - R8(w + 56)); W16(w + 114, H - R8(w + 55) - R8(w + 57));
        }
    }
    if (R32(nw + 10)) { dos_more |= 2; set_idcmp(w, R32(nw + 10)); }
    if (R32(nw + 18)) { dos_more |= 2; draw_gadgets(w, R32(nw + 18), -1); }
    idcmp(w, 0x40000, 0, 0);
    if (!(fl & 0xC0)) idcmp(w, 4, 0, 0);
    return w;
}
static void close_window(u32 w) {
    u32 ib = D.base[L_INT], sc = R32(w + W_SCREEN), p = sc + 4, m;
    while (R32(p) && R32(p) != w) p = R32(p);
    if (R32(p)) W32(p, R32(w));
    if (R32(w + W_SAVE)) area_save(sc + 0xB8, (i16)R16(w + 4), (i16)R16(w + 6), (i16)R16(w + 8), (i16)R16(w + 10), R32(w + W_SAVE));
    if (G.menu_win == w) G.menu_win = G.menu = 0;
    G.gadget = 0;
    set_idcmp(w, 0);
    if (R32(w + W_REPLY)) { while ((m = first_of(R32(w + W_REPLY) + 20))) { unlink_node(m); gap_free(m, 56); } gap_free(R32(w + W_REPLY), 34); }
    if (R32(w + 58)) { gap_free(R32(R32(w + W_RP)), 160); gap_free(R32(w + W_RP), 100); W32(w + W_RP, R32(w + 58)); }
    if (R32(w + W_LAYER)) { gap_free(R32(w + W_LAYER), 160); gap_free(R32(w + W_RP), 100); }
    if (win_active() == w) set_active(R32(sc + 4));
    gap_free(w, W_SIZE);
}
/* -- Menues -------------------------------------------------------------- */
static u32 menu_sel(u32 m, int i) { for (; m && i > 0; i--) m = R32(m); return i < 0 ? 0 : m; }
static u32 item_at(u32 strip, int code) {
    if ((code & 0xFFFF) == 0xFFFF) return 0;
    u32 m = menu_sel(strip, code & 31), i = m && (code >> 5 & 63) != 63 ? menu_sel(R32(m + 18), code >> 5 & 63) : 0;
    return i && (code >> 11 & 31) != 31 && R32(i + 28) ? menu_sel(R32(i + 28), code >> 11 & 31) : i;
}
static void strip_close(u32 sc, int from) {
    for (int k = 1; k >= from; k--) if (G.save[k]) { area_save(sc + 0xB8, G.box[k][0], G.box[k][1], G.box[k][2], G.box[k][3], G.save[k]); G.save[k] = 0; }
}
static void draw_items(u32 rp, u32 item, int ox, int oy, int sel) {
    for (int i = 0; item && i < 63; i++, item = R32(item)) {
        int x = ox + (i16)R16(item + 4), y = oy + (i16)R16(item + 6), w = (i16)R16(item + 8), h = (i16)R16(item + 10), f = R16(item + 12);
        solid(rp, x, y, x + w - 1, y + h - 1, 1, 0);
        if (R32(item + 18)) { if (f & 2) draw_itext(rp, R32(item + 18), x, y); else draw_image(rp, R32(item + 18), x, y); }
        if (f & 1 && f & 0x100) for (int k = 0; k < 6; k++) plot_pen(rp, x + 2 + k, y + (k < 2 ? 4 + k : 7 - k), 0, 0), plot_pen(rp, x + 3 + k, y + (k < 2 ? 4 + k : 7 - k), 0, 0);
        if (f & 4) { char s[3] = {'A', R8(item + 26), 0}; label(rp, s, 0, x + w - 18, y + 1, 0, 1); }
        if (i == sel && f & 0x10) solid(rp, x, y, x + w - 1, y + h - 1, 0xFF, 2);
        if (!(f & 0x10)) for (int yy = 0; yy < h; yy++) for (int xx = (yy & 1) * 2; xx < w; xx += 4) plot_pen(rp, x + xx, y + yy, 1, 0);
    }
}
static int items_box(u32 item, int ox, int oy, i16 *b) {
    int x0 = 9999, y0 = 9999, x1 = -1, y1 = -1;
    for (int i = 0; item && i < 63; i++, item = R32(item)) {
        int x = ox + (i16)R16(item + 4), y = oy + (i16)R16(item + 6), w = (i16)R16(item + 8), h = (i16)R16(item + 10);
        if (x < x0) x0 = x;
        if (y < y0) y0 = y;
        if (x + w > x1) x1 = x + w;
        if (y + h > y1) y1 = y + h;
    }
    b[0] = x0 - 2; b[1] = y0 - 1; b[2] = x1 - x0 + 4; b[3] = y1 - y0 + 2;
    return x1 > 0;
}
static int item_hit(u32 item, int ox, int oy, int x, int y) {
    for (int i = 0; item && i < 63; i++, item = R32(item)) {
        int l = ox + (i16)R16(item + 4), t = oy + (i16)R16(item + 6);
        if (x >= l && x < l + (i16)R16(item + 8) && y >= t && y < t + (i16)R16(item + 10)) return i;
    }
    return -1;
}
/* Rechte Taste gehalten: Leiste, aufgeklapptes Menue, Untermenue. G.menu: Nummer + 1 */
static void strip_track(void) {
    u32 w = G.menu_win, sc = R32(w + W_SCREEN), rp = sc + 0x54, strip = R32(w + 28);
    int x = scr_x(sc), y = scr_y(sc), bar = 10, k = 0;
    u32 m = strip;
    if (y < bar) { for (k = 0; m; k++, m = R32(m)) if (x >= (i16)R16(m + 4) && x < (i16)R16(m + 4) + (i16)R16(m + 8)) break; if (!m) return; k++; }
    else k = G.menu;
    if (!k) return;
    m = menu_sel(strip, k - 1);
    if (!m) return;
    int ox = (i16)R16(m + 4), oy = bar, sel = item_hit(R32(m + 18), ox, oy, x, y), sub = -1;
    if (k != (int)G.menu) {
        strip_close(sc, 0);
        G.menu = k; G.item = -2; G.sub = -2;
        if (items_box(R32(m + 18), ox, oy, G.box[0])) {
            G.save[0] = area_save(sc + 0xB8, G.box[0][0], G.box[0][1], G.box[0][2], G.box[0][3], 0);
            solid(rp, G.box[0][0], G.box[0][1], G.box[0][0] + G.box[0][2] - 1, G.box[0][1] + G.box[0][3] - 1, 1, 0);
        }
    }
    u32 it = G.item >= 0 ? menu_sel(R32(m + 18), G.item) : 0;
    if (sel < 0 && it && R32(it + 28) && G.save[1]) { sub = item_hit(R32(it + 28), ox + (i16)R16(it + 4), oy + (i16)R16(it + 6), x, y); if (sub >= 0) sel = G.item; }
    else if (it && R32(it + 28) && sel == G.item) sub = item_hit(R32(it + 28), ox + (i16)R16(it + 4), oy + (i16)R16(it + 6), x, y);
    if (sel != G.item) {
        strip_close(sc, 1);
        draw_items(rp, R32(m + 18), ox, oy, sel);
        G.item = sel; G.sub = -2;
        it = sel >= 0 ? menu_sel(R32(m + 18), sel) : 0;
        if (it && R32(it + 28) && items_box(R32(it + 28), ox + (i16)R16(it + 4), oy + (i16)R16(it + 6), G.box[1])) {
            G.save[1] = area_save(sc + 0xB8, G.box[1][0], G.box[1][1], G.box[1][2], G.box[1][3], 0);
            solid(rp, G.box[1][0], G.box[1][1], G.box[1][0] + G.box[1][2] - 1, G.box[1][1] + G.box[1][3] - 1, 1, 0);
        }
    }
    if (it && R32(it + 28) && G.save[1] && sub != G.sub) { draw_items(rp, R32(it + 28), ox + (i16)R16(it + 4), oy + (i16)R16(it + 6), sub); G.sub = sub; }
}
static void strip_open(u32 w) {
    u32 sc = R32(w + W_SCREEN), rp = sc + 0x54;
    G.menu_win = w; G.menu = 0; G.item = G.sub = -2;
    G.bar = area_save(sc + 0xB8, 0, 0, R16(sc + 12), 10, 0);
    solid(rp, 0, 0, R16(sc + 12) - 1, 9, 1, 0);
    for (u32 m = R32(w + 28); m; m = R32(m)) if (R32(m + 14)) label(rp, 0, R32(m + 14), (i16)R16(m + 4) + 4, 1, 0, 1);
}
static void strip_pick(int code) {
    u32 w = G.menu_win, it = item_at(R32(w + 28), code);
    if (it && R16(it + 12) & 1) {                /* Haken setzen; sich ausschliessende loeschen */
        int f = R16(it + 12);
        W16(it + 12, f & 8 ? f ^ 0x100 : f | 0x100);
        u32 list = menu_sel(R32(w + 28), code & 31);
        list = R32(list + 18);
        if ((code >> 11 & 31) != 31) list = R32(menu_sel(list, code >> 5 & 63) + 28);
        for (int i = 0; list && i < 32; i++, list = R32(list)) if (R32(it + 14) >> i & 1) W16(list + 12, R16(list + 12) & ~0x100);
    }
    if (it) W16(it + 32, 0xFFFF);
    idcmp(w, 0x100, code, it);
}
static void strip_end(void) {
    u32 w = G.menu_win, sc = R32(w + W_SCREEN);
    int code = 0xFFFF;
    strip_close(sc, 0);
    if (G.bar) area_save(sc + 0xB8, 0, 0, R16(sc + 12), 10, G.bar);
    G.bar = 0;
    if (G.menu && G.item >= 0) {
        code = (G.menu - 1) | G.item << 5 | (G.sub >= 0 ? G.sub : 31) << 11;
        u32 it = item_at(R32(w + 28), code), m = menu_sel(R32(w + 28), G.menu - 1);
        if (!it || !(R16(it + 12) & 0x10) || !(R16(m + 12) & 1)) code = 0xFFFF;
    }
    strip_pick(code);
    G.menu_win = G.menu = 0;
}
/* Tastenkuerzel mit der rechten Amiga-Taste */
static int strip_key(u32 w, int ch) {
    int a = 0;
    for (u32 m = R32(w + 28); m; m = R32(m), a++) {
        int b = 0;
        for (u32 i = R32(m + 18); i; i = R32(i), b++) {
            if (R16(i + 12) & 4 && R16(i + 12) & 0x10 && !R32(i + 28) && toupper(R8(i + 26)) == toupper(ch)) { G.menu_win = w; strip_pick(a | b << 5 | 31 << 11); G.menu_win = 0; return 1; }
            int s = 0;
            for (u32 u = R32(i + 28); u; u = R32(u), s++) if (R16(u + 12) & 4 && R16(u + 12) & 0x10 && toupper(R8(u + 26)) == toupper(ch)) { G.menu_win = w; strip_pick(a | b << 5 | s << 11); G.menu_win = 0; return 1; }
        }
    }
    return 0;
}
/* -- Eingaben an Fenster ------------------------------------------------- */
static u32 win_at(u32 sc, int x, int y) {
    for (u32 w = R32(sc + 4); w; w = R32(w)) if (x >= (i16)R16(w + 4) && y >= (i16)R16(w + 6) && x < (i16)R16(w + 4) + (i16)R16(w + 8) && y < (i16)R16(w + 6) + (i16)R16(w + 10)) return w;
    return 0;
}
static u32 gad_at(u32 w, int x, int y) {
    u32 req = R32(w + 36);
    for (u32 g = req ? R32(req + 16) : R32(w + 62); g; g = R32(g)) {
        int gx, gy, wd, h;
        gad_rect(w, g, &gx, &gy, &wd, &h);
        if (req && !(R16(g + 16) & 0x1000)) gx += (i16)R16(req + 4), gy += (i16)R16(req + 6);
        if (!(R16(g + 12) & 0x100) && x >= gx && y >= gy && x < gx + wd && y < gy + h) return g;
    }
    return 0;
}
static void end_request(u32 w) {
    u32 q = R32(w + 36);
    if (!q) return;
    if (R32(q + 100)) area_save(R32(w + W_SCREEN) + 0xB8, (i16)R16(w + 4) + (i16)R16(q + 4), (i16)R16(w + 6) + (i16)R16(q + 6), R16(q + 8), R16(q + 10), R32(q + 100));
    if (R32(q + 32)) { gap_free(R32(R32(q + 32) + 12), 100); gap_free(R32(q + 32), 160); W32(q + 32, 0); }
    W32(q + 100, 0); W32(w + 36, R32(q));
    idcmp(w, 0x1000, 0, q);
}
static void prop_move(u32 w, u32 g, int x, int y, int page) {
    int gx, gy, wd, h, kx, ky, kw, kh;
    u32 p = R32(g + 34);
    int f = R16(p);
    gad_rect(w, g, &gx, &gy, &wd, &h); prop_knob(w, g, &kx, &ky, &kw, &kh);
    if (page) {                                  /* neben den Schieber geklickt: um eine Seite */
        int s = R16(p + 6), v;
        if (f & 2) { v = R16(p + 2) + (x < kx ? -s : x >= kx + kw ? s : 0); W16(p + 2, v < 0 ? 0 : v > 0xFFFF ? 0xFFFF : v); }
        s = R16(p + 8);
        if (f & 4) { v = R16(p + 4) + (y < ky ? -s : y >= ky + kh ? s : 0); W16(p + 4, v < 0 ? 0 : v > 0xFFFF ? 0xFFFF : v); }
    } else {
        int rx = wd - kw - (f & 8 ? 0 : 8), ry = h - kh - (f & 8 ? 0 : 4), nx = x - G.gx - gx - (f & 8 ? 0 : 4), ny = y - G.gy - gy - (f & 8 ? 0 : 2);
        if (f & 2 && rx > 0) W16(p + 2, nx < 0 ? 0 : nx > rx ? 0xFFFF : nx * 0xFFFF / rx);
        if (f & 4 && ry > 0) W16(p + 4, ny < 0 ? 0 : ny > ry ? 0xFFFF : ny * 0xFFFF / ry);
    }
    draw_gadget(w, g);
}
static void string_key(u32 w, u32 g, int ch, int raw) {
    u32 s = R32(g + 34), b = R32(s);
    int n = str_len(b), at = (i16)R16(s + 8), max = R16(s + 10), end = 0;
    if (ch == '\n' || ch == '\r') end = 1;
    else if (raw == 0x4F) { if (at) at--; }
    else if (raw == 0x4E) { if (at < n) at++; }
    else if (ch == 8) { if (at) { for (int i = at - 1; i < n; i++) W8(b + i, R8(b + i + 1)); at--; } }
    else if (ch == 127) { for (int i = at; i < n; i++) W8(b + i, R8(b + i + 1)); }
    else if ((u8)ch >= 32 && n + 1 < max && (!(R16(g + 14) & 0x800) || isdigit((u8)ch) || ch == '-')) { for (int i = n; i >= at; i--) W8(b + i + 1, R8(b + i)); W8(b + at++, ch); }
    n = str_len(b);
    W16(s + 8, at); W16(s + 16, n);
    if (R16(g + 14) & 0x800) { char t[20]; str_at(b, t, sizeof t); W32(s + 28, atoi(t)); }
    int x, y, wd, h;
    gad_rect(w, g, &x, &y, &wd, &h);
    if (at < (i16)R16(s + 12)) W16(s + 12, at);
    if (at >= (i16)R16(s + 12) + wd / 8) W16(s + 12, at - wd / 8 + 1);
    if (end) W16(g + 12, R16(g + 12) & ~0x80);
    draw_gadget(w, g);
    if (end) { G.gadget = 0; if (R16(g + 14) & 1) idcmp(w, 0x40, 0, g); if (R16(g + 14) & 4) end_request(w); }
}
static char shifted(char ch) {
    static const char lo[] = "`1234567890-=\\[];',./", up[] = "~!@#$%^&*()_+|{}:\"<>?";
    char *p = ch ? strchr(lo, ch) : 0;
    return p ? up[p - lo] : ch >= 'a' && ch <= 'z' ? ch - 32 : ch;
}
static void win_event(int class, int code) {
    u32 ib = D.base[L_INT], sc = R32(ib + 0x3C), w = win_active();
    if (!(dos_more & 2) || !sc) return;
    if (class == 1) {
        int raw = code & 127, down = !(code & 0x80);
        char ch = down ? ascii(raw) : 0;
        if (D.qual & 7) ch = shifted(ch);
        if (!w) return;
        if (G.gadget && (R16(G.gadget + 16) & 7) == 4) { if (down && raw < 0x60) string_key(w, G.gadget, ch, raw); return; }
        if (D.qual & 0x80 && ch && strip_key(w, ch)) return;
        if (R32(w + W_IDCMP) & 0x200000 && ch) idcmp(w, 0x200000, raw == 0x44 ? 13 : ch, 0);
        else idcmp(w, 0x400, code, 0);
        return;
    }
    int x = scr_x(sc), y = scr_y(sc);
    if (code == 0xFF) {
        if (G.menu_win) { strip_track(); return; }
        if (!w) return;
        if (G.gadget && D.buttons & 1) {
            int wx = x - (i16)R16(w + 4), wy = y - (i16)R16(w + 6), t = R16(G.gadget + 16) & 7;
            if (t == 3 && G.moved >= 0) prop_move(w, G.gadget, wx, wy, 0);
            else if (t == 1 && !(R16(G.gadget + 14) & 0x100)) { int in = gad_at(w, wx, wy) == G.gadget; if (in != G.inside) gad_select(w, G.gadget, in); G.inside = in; }
        }
        if (R32(w + 24) & 0x200 || (G.gadget && R16(G.gadget + 14) & 8)) idcmp(w, 0x10, 0, 0);
        return;
    }
    if (code == 0x68) {
        u32 hit = win_at(sc, x, y);
        if (G.gadget && (R16(G.gadget + 16) & 7) == 4) { gad_select(w, G.gadget, 0); G.gadget = 0; }
        if (hit && hit != w) { idcmp(w, 0x80000, 0, 0); set_active(w = hit); idcmp(w, 0x40000, 0, 0); }
        if (!w) return;
        int wx = x - (i16)R16(w + 4), wy = y - (i16)R16(w + 6);
        u32 g = hit ? gad_at(w, wx, wy) : 0;
        if (g) {
            int t = R16(g + 16) & 7, act = R16(g + 14);
            G.gadget = g; G.inside = 1; G.moved = 0;
            if (t == 3 && R32(g + 34)) {
                int kx, ky, kw, kh;
                prop_knob(w, g, &kx, &ky, &kw, &kh);
                G.gx = wx - kx; G.gy = wy - ky;
                if (wx < kx || wy < ky || wx >= kx + kw || wy >= ky + kh) { prop_move(w, g, wx, wy, 1); G.moved = -1; }
            } else if (act & 0x100) gad_select(w, g, !(R16(g + 12) & 0x80));
            else gad_select(w, g, 1);
            if (act & 2) idcmp(w, 0x20, 0, g);
            if (t == 4) { u32 s = R32(g + 34); int at = (i16)R16(s + 12) + (wx - (i16)R16(g + 4)) / 8, n = str_len(R32(s)); W16(s + 8, at > n ? n : at); draw_gadget(w, g); }
            return;
        }
        if (R32(w + 36)) return;
        if (hit && R32(w + 24) & 8 && !(R32(w + 24) & 0x800) && wx >= 0 && wx < 27 && wy >= 0 && wy < 11) { idcmp(w, 0x200, 0, 0); return; }
    }
    if (code == 0xE8 && G.gadget && w) {
        u32 g = G.gadget;
        int t = R16(g + 16) & 7, act = R16(g + 14);
        if (t == 4) return;
        G.gadget = 0;
        if (t == 1 && !(act & 0x100)) gad_select(w, g, 0);
        if (act & 1 && (G.inside || t == 3)) { idcmp(w, 0x40, 0, g); if (act & 4) end_request(w); }
        else idcmp(w, 8, 0xE8, 0);
        return;
    }
    if (!w) return;
    if (code == 0x69 && !(R32(w + 24) & 0x10000) && R32(w + 28) && !R32(w + 36)) { strip_open(w); strip_track(); return; }
    if (code == 0xE9 && G.menu_win) { strip_end(); return; }
    idcmp(w, 8, code, 0);
}
static void win_frame_tick(void) {
    if (!(dos_more & 2)) return;
    u32 w = win_active();
    if (w && ++G.ticks >= 5) { G.ticks = 0; idcmp(w, 0x400000, 0, 0); }
}
/* -- audio.device -------------------------------------------------------- */
/* Ein Auftrag je Kanal laeuft, weitere warten. Das Ende wird je Bild geprueft; der naechste Ton liegt schon in den Registern */
static void snd_stop(int k) { hw_write(0xDFF096, 1 << k, 2); hw_write(0xDFF0A8 + k * 16, 0, 2); G.snd[k].now = 0; }
static void snd_start(int k, u32 io) {
    u32 a = 0xDFF0A0 + k * 16, data = R32(io + 34), len = R32(io + 38), per = R16(io + 42);
    int cycles = R16(io + 46), was = G.snd[k].now != 0;
    if (!per) per = 124;
    G.snd[k].now = io;
    if (!was) hw_write(0xDFF096, 1 << k, 2);
    hw_write(a, data >> 16, 2); hw_write(a + 2, data, 2); hw_write(a + 4, len / 2, 2); hw_write(a + 6, per, 2); hw_write(a + 8, R16(io + 44), 2);
    hw_write(0xDFF096, 0x8200 | 1 << k, 2);
    double frames = (double)len * per * (cycles ? cycles : 1) / (3546895.0 / 50);
    G.snd[k].left = !cycles;
    G.snd[k].due = frame_count + (u32)(frames + 0.999);
}
static int snd_channel(u32 io) { u32 m = R32(io + 24) & 15; return m & 1 ? 0 : m & 2 ? 1 : m & 4 ? 2 : m & 8 ? 3 : -1; }
static void snd_poll(void) {
    if (!(dos_more & 2)) return;
    for (int k = 0; k < 4; k++) {
        u32 io = G.snd[k].now;
        if (!io || G.snd[k].left || (i32)(frame_count - G.snd[k].due) < 0) continue;
        u32 next = G.snd[k].next[0];
        for (int i = 0; i < 3; i++) G.snd[k].next[i] = G.snd[k].next[i + 1];
        G.snd[k].next[3] = 0;
        if (next) snd_start(k, next); else snd_stop(k);
        io_done(io, 0);
    }
}
static void snd_flush(int k, int err) {
    u32 io = G.snd[k].now;
    snd_stop(k);
    if (io) io_done(io, err);
    for (int i = 0; i < 4; i++) if ((io = G.snd[k].next[i])) { G.snd[k].next[i] = 0; io_done(io, err); }
}
/* Rueckgabe 1: laeuft noch, die Antwort kommt spaeter */
static int snd_io(u32 io, int cmd) {
    u32 unit = R32(io + 24) & 15;
    int k = snd_channel(io);
    dos_more |= 2;
    if (cmd == 32) {                             /* ADCMD_ALLOCATE: erste freie Kombination */
        u32 list = R32(io + 34), n = R32(io + 38);
        for (u32 i = 0; i < n; i++) if (!(R8(list + i) & G.taken)) { G.taken |= R8(list + i); W32(io + 24, R8(list + i)); W16(io + 32, 1 + io % 30000); return 0; }
        if (n) { for (int c = 0; c < 4; c++) if (R8(list) >> c & 1) snd_flush(c, 0xFE); W32(io + 24, R8(list)); W16(io + 32, 1 + io % 30000); G.taken |= R8(list); }
        return 0;
    }
    if (k < 0) { W8(io + 31, 0xF5); return 0; }
    switch (cmd) {
    case 3:
        if (!G.snd[k].now) { snd_start(k, io); return 1; }
        for (int i = 0; i < 4; i++) if (!G.snd[k].next[i]) { G.snd[k].next[i] = io; return 1; }
        W8(io + 31, 0xF4); return 0;
    case 1: case 8: for (int c = 0; c < 4; c++) if (unit >> c & 1) snd_flush(c, 0xFE); break;
    case 9: for (int c = 0; c < 4; c++) if (unit >> c & 1) snd_flush(c, 0xFE); G.taken &= ~unit; break;
    case 11: for (int c = 0; c < 4; c++) if (unit >> c & 1 && G.snd[c].now) { G.snd[c].left = 0; G.snd[c].due = frame_count; } break;
    case 12: for (int c = 0; c < 4; c++) if (unit >> c & 1) { hw_write(0xDFF0A6 + c * 16, R16(io + 42), 2); hw_write(0xDFF0A8 + c * 16, R16(io + 44), 2); } break;
    case 6: for (int c = 0; c < 4; c++) if (unit >> c & 1) hw_write(0xDFF096, 1 << c, 2); break;
    case 7: for (int c = 0; c < 4; c++) if (unit >> c & 1 && G.snd[c].now) hw_write(0xDFF096, 0x8200 | 1 << c, 2); break;
    }
    return 0;
}
static void snd_abort(u32 io) {
    for (int k = 0; k < 4; k++) {
        if (G.snd[k].now == io) { G.snd[k].left = 0; G.snd[k].due = frame_count; W8(io + 31, 0xFE); snd_poll(); return; }
        for (int i = 0; i < 4; i++) if (G.snd[k].next[i] == io) { for (; i < 3; i++) G.snd[k].next[i] = G.snd[k].next[i + 1]; G.snd[k].next[3] = 0; io_done(io, 0xFE); return; }
    }
}
/* Alle Listen und Zeiger des Bildschirms: erfuellt Preferences grob mit den Werten von PAL-Kickstart 1.3 */
static void prefs(u32 p, int n) {
    u8 b[232] = {0};
    b[0] = 8; b[7] = 0x05; b[9] = 1;
    for (int i = 0; i < n && i < 232; i++) W8(p + i, b[i]);
}
static int int_lib(Cpu *c, int off, u32 id, u32 *r) {
    u32 *d = c->d, *a = c->a, ib = D.base[L_INT], view = ib + 0x22;
    (void)id;
    *r = 0;
    switch (off) {
    case 60: D.sprite[0] = 0; refresh_view(); return 1;
    case 66: {                                   /* CloseScreen */
        u32 s = a[0], p = ib + 0x3C, bm = s + 0xB8;
        while (R32(p) && R32(p) != s) p = R32(p);
        if (R32(p)) W32(p, R32(s));
        if (!(R16(s + 0x14) & 0x40)) for (int i = 0; i < R8(bm + 5); i++) gap_free(R32(bm + 8 + i * 4), R16(bm) * R16(bm + 2));
        u32 top = R32(ib + 0x3C);
        W32(view, top ? top + 0x2C : 0); W32(ib + 0x38, top);
        build_view(view);
        gap_free(R32(s + 0x30), 72); gap_free(R32(s + 0x50), 12); gap_free(s, 360);
        return 1; }
    case 72: close_window(a[0]); return 1;
    case 78: case 210: *r = 1; return 1;         /* CloseWorkBench, OpenWorkBench */
    case 90: *r = 1; return 1;                   /* DisplayAlert */
    case 198: *r = open_screen(a[0]); return 1;
    case 204: *r = open_window(a[0]); return 1;
    case 42: { u32 p = a[0] + 62; int n = 0; while (R32(p) && n != (i16)d[0]) p = R32(p), n++; W32(a[1], R32(p)); W32(p, a[1]); *r = n; dos_more |= 2; return 1; }
    case 438: {                                  /* AddGList */
        u32 p = a[0] + 62, last = a[1]; int n = 0, k = (i16)d[1];
        while (R32(p) && n != (i16)d[0]) p = R32(p), n++;
        while (R32(last) && --k) last = R32(last);
        W32(last, R32(p)); W32(p, a[1]); *r = n; dos_more |= 2; return 1; }
    case 228: case 444: {                        /* RemoveGadget, RemoveGList */
        u32 p = a[0] + 62; int n = 0, k = off == 444 ? (i16)d[0] : 1; *r = ~0u;
        while (R32(p) && R32(p) != a[1]) p = R32(p), n++;
        if (!R32(p)) return 1;
        while (R32(p) && k--) W32(p, R32(R32(p)));
        *r = n; return 1; }
    case 222: draw_gadgets(a[1], a[0], -1); return 1;
    case 432: draw_gadgets(a[1], a[0], (i16)d[0]); return 1;
    case 174: W16(a[0] + 12, R16(a[0] + 12) | 0x100); draw_gadgets(a[1], a[0], 1); return 1;
    case 186: W16(a[0] + 12, R16(a[0] + 12) & ~0x100); draw_gadgets(a[1], a[0], 1); return 1;
    case 462: *r = 0; if ((R16(a[0] + 16) & 7) == 4) { G.gadget = a[0]; dos_more |= 2; gad_select(a[1], a[0], 1); *r = 1; } return 1;
    case 156: case 468: { u32 p = R32(a[0] + 34); W16(p, d[0]); W16(p + 2, d[1]); W16(p + 4, d[2]); W16(p + 6, d[3]); W16(p + 8, d[4]); draw_gadgets(a[1], a[0], 1); return 1; }
    case 54: W32(a[0] + 28, 0); return 1;
    case 264: W32(a[0] + 28, a[1]); dos_more |= 2; *r = 1; return 1;
    case 180: case 192: {                        /* OffMenu, OnMenu */
        u32 it = item_at(R32(a[0] + 28), d[0]), m = menu_sel(R32(a[0] + 28), d[0] & 31);
        if (it) W16(it + 12, off == 180 ? R16(it + 12) & ~0x10 : R16(it + 12) | 0x10);
        else if (m) W16(m + 12, off == 180 ? R16(m + 12) & ~1 : R16(m + 12) | 1);
        return 1; }
    case 144: *r = item_at(a[0], d[0]); return 1;
    case 84: W32(a[0], frame_count / 50); W32(a[1], frame_count % 50 * 20000); return 1;
    case 96: return 1;
    case 102: { i64 t = ((i64)d[2] - d[0]) * 1000000 + (i64)d[3] - d[1]; *r = t >= 0 && t < 1500000; return 1; }
    case 108: draw_border(a[0], a[1], (i16)d[0], (i16)d[1]); return 1;
    case 114: draw_image(a[0], a[1], (i16)d[0], (i16)d[1]); return 1;
    case 216: draw_itext(a[0], a[1], (i16)d[0], (i16)d[1]); return 1;
    case 330: *r = str_len(R32(a[0] + 12)) * 8; return 1;
    case 126: case 132: prefs(a[0], d[0]); *r = a[0]; return 1;
    case 324: *r = a[0]; return 1;
    case 150: dos_more |= 2; set_idcmp(a[0], d[0]); return 1;
    case 234: W32(a[0] + 24, d[0] ? R32(a[0] + 24) | 0x200 : R32(a[0] + 24) & ~0x200); return 1;
    case 276: if (a[1] != ~0u) W32(a[0] + 32, a[1]); win_frame(a[0]); return 1;
    case 456: win_frame(a[0]); return 1;
    case 138: memset(ram + (a[0] & (RAM_SIZE - 1)), 0, 112); return 1;
    case 240: {                                  /* Request */
        u32 q = a[0], w = a[1], rp = R32(w + W_RP);
        dos_more |= 2;
        W32(q, R32(w + 36)); W32(w + 36, q);
        {                                        /* ReqLayer: Programme zeichnen selbst hinein */
            u32 l = get(160, 0), lp = get(100, 0); int x = (i16)R16(w + 4) + (i16)R16(q + 4), y = (i16)R16(w + 6) + (i16)R16(q + 6);
            if (l && lp) {
                init_rastport(lp); W32(lp + 4, R32(w + W_SCREEN) + 0xB8); W32(lp, l); W32(l + 12, lp);
                if (R32(rp + 52)) set_font(lp, R32(rp + 52));
                W16(l + 16, x); W16(l + 18, y); W16(l + 20, x + R16(q + 8) - 1); W16(l + 22, y + R16(q + 10) - 1);
                W32(q + 32, l);
            }
        }
        W32(q + 100, area_save(R32(w + W_SCREEN) + 0xB8, (i16)R16(w + 4) + (i16)R16(q + 4), (i16)R16(w + 6) + (i16)R16(q + 6), R16(q + 8), R16(q + 10), 0));
        solid(rp, (i16)R16(q + 4), (i16)R16(q + 6), (i16)R16(q + 4) + R16(q + 8) - 1, (i16)R16(q + 6) + R16(q + 10) - 1, R8(q + 30), 0);
        if (R32(q + 20)) draw_border(rp, R32(q + 20), (i16)R16(q + 4), (i16)R16(q + 6));
        if (R32(q + 24)) draw_itext(rp, R32(q + 24), (i16)R16(q + 4), (i16)R16(q + 6));
        for (u32 g = R32(q + 16); g; g = R32(g)) W16(g + 16, R16(g + 16) | 0x1000);
        draw_gadgets(w, R32(q + 16), -1);
        idcmp(w, 0x80, 0, q); *r = 1; return 1; }
    case 120: end_request(a[1]); return 1;
    case 336: case 342: case 354: case 366: case 306: case 312: case 318: return 1;
    case 396: {                                  /* AllocRemember */
        u32 m = gap_alloc(d[0], d[1]), n = m ? get(12, 0) : 0;
        if (m && d[1] & 0x10000) memset(ram + m, 0, d[0]), recomp_flush();
        if (n) { W32(n, R32(a[0])); W32(n + 4, d[0]); W32(n + 8, m); W32(a[0], n); }
        *r = m; return 1; }
    case 408: { u32 n = R32(a[0]); W32(a[0], 0); while (n) { u32 k = R32(n); if (d[0]) gap_free(R32(n + 8), R32(n + 4)); gap_free(n, 12); n = k; } return 1; }
    case 414: case 420: return 1;
    case 426: { u32 sc = d[1] ? R32(ib + 0x3C) : a[1]; if (!sc) { *r = 0; return 1; } for (u32 i = 0; i < d[0] && i < 360; i++) W8(a[0] + i, R8(sc + i)); *r = 1; return 1; }
    case 252: case 246: case 282: case 162: return 1;
    case 450: set_active(a[0]); return 1;
    case 270:                                    /* SetPointer */
        D.sprite[0] = a[1]; D.ptr_h = d[0]; D.ptr_x = (i8)d[2]; D.ptr_y = (i8)d[3];
        place_pointer(); refresh_view(); return 1;
    case 294: *r = view; return 1;
    case 300: *r = R32(a[0] + 0x2E) + 0x2C; return 1;
    case 348: *r = 0; return 1;                  /* AutoRequest */
    case 378: case 384: case 390: build_view(view); load_view(view); return 1;
    }
    return 0;
}
/* console.device: RawKeyConvert */
static int misc_lib(Cpu *c, int off, u32 *r) {
    u32 *d = c->d, *a = c->a;
    if ((off == 30 || off == 36) && a[1] && a[1] < RAM_SIZE - 48 && R32(a[1] + 0x14) == D.base[L_MISC]) {         /* BeginIO, AbortIO unmittelbar am Geraet */
        if (off == 30) *r = begin_io(a[1], R8(a[1] + 30) & 1); else { snd_abort(a[1]); *r = 0; }
        return 1;
    }
    if (off == 30 && a[0] && a[0] < RAM_SIZE - 8 && R32(a[0]) && R32(a[0]) < RAM_SIZE - 64) { *r = disk_font(a[0]); return 1; }       /* diskfont.library: OpenDiskFont */
    if (off == 78 || off == 90) { *r = 0; return 1; }                             /* icon.library: kein Symbol */
    if (off != 48) return 0;
    *r = 0;
    if (R8(a[0] + 4) != 1 || R16(a[0] + 6) & 0x80) return 1;
    int raw = R16(a[0] + 6) & 127, q = R16(a[0] + 8);
    char ch = ascii(raw);
    if (raw >= 0x4C && raw <= 0x4F && d[1] >= 2) { W8(a[1], 0x9B); W8(a[1] + 1, "ABCD"[raw - 0x4C]); *r = 2; return 1; }
    if (raw >= 0x50 && raw <= 0x59 && d[1] >= 3) { W8(a[1], 0x9B); W8(a[1] + 1, '0' + raw - 0x50); W8(a[1] + 2, '~'); *r = 3; return 1; }
    if (!ch || !d[1]) return 1;
    if (raw == 0x44) ch = 13;
    if (q & 7) { static const char lo[] = "`1234567890-=\\[];',./", up[] = "~!@#$%^&*()_+|{}:\"<>?"; char *p = strchr(lo, ch); if (p) ch = up[p - lo]; else if (ch >= 'a' && ch <= 'z') ch -= 32; }
    W8(a[1], ch); *r = 1;
    return 1;
}
static int cia_lib(Cpu *c, int n, int off, u32 *r) {
    u32 *d = c->d, *a = c->a, port = n ? 0xBFDD00 : 0xBFED01;
    *r = 0;
    switch (off) {
    case 6: { int b = d[0] & 7; if (b > 4) return 1; if (D.icr[n][b]) { *r = D.icr[n][b]; return 1; } D.icr[n][b] = a[1]; hw_write(port, 0x80 | 1 << b, 1); hw_write(0xDFF09A, n ? 0xA000 : 0x8008, 2); return 1; }
    case 12: if ((d[0] & 7) < 5) { D.icr[n][d[0] & 7] = 0; if (n || (d[0] & 7) != 3) hw_write(port, 1 << (d[0] & 7), 1); } return 1;
    case 18: hw_write(port, d[0], 1); return 1;
    case 24: return 1;
    }
    return 0;
}
int dos_call(Cpu *c, int lib, int off, u32 id, u32 *r) {
    switch (lib) {
    case L_DOS: { int how = dos_lib(c, off, id, r); if (how == 1 && (off == 66 || off == 150)) c->d[1] = *r; return how; }     /* Seek, LoadSeg: Nachlader (Overlays) lesen das Ergebnis aus d1 */
    case L_GFX: return gfx_lib(c, off, id, r);
    case L_INT: return int_lib(c, off, id, r);
    case L_CIAA: case L_CIAB: return cia_lib(c, lib == L_CIAB, off, r);
    case L_MISC: return misc_lib(c, off, r);
    }
    return 0;
}
