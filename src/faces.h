/* The built-in faces behind the keys (press the key again): L1 home, L2 sound and music, L3 clocks, L4 data, L5 animals.
   Included by g510_lcd_stats.c after its sensors, text helpers and the visualizer. */
#include "faces_state.h"

static int g_clip_top = 0, g_clip_bottom = G15_LCD_HEIGHT;      /* rows a turning figure may use */
static void px(g15canvas *c, int x, int y, int on) {
    if (x >= 0 && x < G15_LCD_WIDTH && y >= g_clip_top && y < g_clip_bottom) g15r_setPixel(c, x, y, on);
}
static void block(g15canvas *c, int x, int y, int w, int h) {
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) px(c, x + i, y + j, 1);
}
static void words(g15canvas *c, const char *s, int font, int x, int y, int align) {   /* align: 0 left, 1 centre, 2 right of x */
    int w = measure_builtin_text_width(s, font);
    int left = align == 1 ? x - w / 2 : align == 2 ? x - w : x;
    g15r_renderString(c, (unsigned char *)s, 0, font, left < 0 ? 0 : left, y);
}

/* one digit of w x h with strokes t thick, corners cut: crisp at any size, unlike a scaled font */
static void big_digit(g15canvas *c, int n, int x, int y, int w, int h, int t) {
    static const unsigned char SEG[10] = {0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f};
    if (n < 0 || n > 9) return;
    int s = SEG[n], m = y + (h - t) / 2, half = m - y;
    if (s & 1) block(c, x + 1, y, w - 2, t);
    if (s & 64) block(c, x + 1, m, w - 2, t);
    if (s & 8) block(c, x + 1, y + h - t, w - 2, t);
    if (s & 32) block(c, x, y + 1, t, half + t - 1);
    if (s & 2) block(c, x + w - t, y + 1, t, half + t - 1);
    if (s & 16) block(c, x, m, t, y + h - m - 1);
    if (s & 4) block(c, x + w - t, m, t, y + h - m - 1);
}

/* ---- L3: time ---- */
static void face_big_clock(g15canvas *c, const struct tm *t) {
    const int w = 24, h = 30, y = 0, d[4] = {t->tm_hour / 10, t->tm_hour % 10, t->tm_min / 10, t->tm_min % 10}, xs[4] = {8, 38, 78, 108};
    for (int i = 0; i < 4; i++) big_digit(c, d[i], xs[i], y, w, h, 5);
    block(c, 68, 10, 4, 4); block(c, 68, 23, 4, 4);
    char s[8];
    snprintf(s, sizeof(s), "%02d", t->tm_mday); words(c, s, G15_TEXT_LARGE, 150, 3, 1);
    strftime(s, sizeof(s), "%b", t); words(c, s, G15_TEXT_MED, 150, 15, 1);
    strftime(s, sizeof(s), "%a", t); words(c, s, G15_TEXT_MED, 150, 27, 1);
    for (int i = 0; i < 60; i++) block(c, 8 + i * 124 / 60, i <= t->tm_sec ? 33 : 35, 1, i <= t->tm_sec ? 3 : 1);   /* the seconds */
}

static void hand(g15canvas *c, int cx, int cy, double turn, double len, int thick) {
    double a = turn * 2 * M_PI, sx = sin(a), sy = -cos(a);
    for (double r = -2; r <= len; r += 0.4) for (int k = 0; k < thick; k++) {
        double off = k - (thick - 1) / 2.0;
        px(c, (int)lround(cx + sx * r - sy * off), (int)lround(cy + sy * r + sx * off), 1);
    }
}

static void face_watch(g15canvas *c, const struct tm *t) {
    const int cx = 22, cy = 21;
    g15r_drawCircle(c, cx, cy, 20, 0, G15_COLOR_BLACK);
    for (int i = 0; i < 12; i++) {
        double a = i * M_PI / 6;
        for (double r = i % 3 ? 17 : 14; r <= 18; r += 0.5) px(c, (int)lround(cx + sin(a) * r), (int)lround(cy - cos(a) * r), 1);
    }
    hand(c, cx, cy, (t->tm_hour % 12 + t->tm_min / 60.0) / 12, 9, 3);
    hand(c, cx, cy, (t->tm_min + t->tm_sec / 60.0) / 60, 15, 2);
    double a = t->tm_sec * M_PI / 30;
    block(c, (int)lround(cx + sin(a) * 18) - 1, (int)lround(cy - cos(a) * 18) - 1, 3, 3);   /* the second runs along the rim */
    char s[32];
    strftime(s, sizeof(s), "%A", t); words(c, s, G15_TEXT_LARGE, 52, 4, 0);
    strftime(s, sizeof(s), "%d %B", t); words(c, s[0] == '0' ? s + 1 : s, G15_TEXT_MED, 52, 18, 0);
    strftime(s, sizeof(s), "%H:%M:%S", t); words(c, s, G15_TEXT_MED, 52, 31, 0);
    strftime(s, sizeof(s), "week %V", t); words(c, s, G15_TEXT_SMALL, 157, 32, 2);
}

/* ---- L4: the PC ---- */
/* a half round instrument: v 0..1, the last fifth of the scale is drawn thick (hot) */
static void meter(g15canvas *c, int cx, int cy, int r, double v, const char *name) {
    for (int i = 0; i <= 240; i++) {
        double p = i / 240.0, a = M_PI * (1 - p);
        for (int k = 0; k < (p > 0.8 ? 3 : 1); k++) px(c, (int)lround(cx + cos(a) * (r - k)), (int)lround(cy - sin(a) * (r - k)), 1);
    }
    for (int i = 0; i <= 10; i++) {
        double a = M_PI * (1 - i / 10.0);
        for (double q = r - (i % 5 ? 3 : 5); q < r; q += 0.5) px(c, (int)lround(cx + cos(a) * q), (int)lround(cy - sin(a) * q), 1);
    }
    if (v >= 0) hand(c, cx, cy, (v > 1 ? 1 : v) / 2 - 0.25, r - 7, 2);
    block(c, cx - 2, cy - 2, 5, 4);
    words(c, name, G15_TEXT_MED, cx, cy + 3, 1);
}

/* ---- L2: sound ---- */
static double sound(int from, int to) {     /* mean level of some bars, 0..1 */
    double sum = 0;
    for (int i = from; i < to; i++) sum += g_viz_bars[i] * VIZ_SCALE;
    sum /= to - from;
    return sum > 1 ? 1 : sum;
}

static void face_mirror(g15canvas *c) {     /* bass in the middle, both halves the same, above and below a line */
    for (int b = 0; b < 32; b++) {
        double v = g_viz_bars[b] * VIZ_SCALE;
        int h = 1 + (int)((v > 1 ? 1 : v) * 19 + 0.5);
        if (b < 27) { block(c, 80 + b * 3, 21 - h, 2, 2 * h); block(c, 78 - b * 3, 21 - h, 2, 2 * h); }
    }
}

static void face_needles(g15canvas *c) {
    static double bass, high;               /* a needle has weight: up fast, down slowly */
    double b = sound(0, 12), h = sound(12, 32);
    bass += (b - bass) * (b > bass ? 0.6 : 0.15); high += (h - high) * (h > high ? 0.6 : 0.15);
    meter(c, 38, 27, 26, bass, "BASS"); meter(c, 121, 27, 26, high, "TREBLE");
}

/* up at once, down slowly; the mark on top hangs for a while, then falls: 20 pictures a second */
typedef struct { double v, top; int hang; } vu_t;
static void vu(vu_t *u, double v) {
    u->v += (v - u->v) * (v > u->v ? 0.6 : 0.15);
    if (u->v >= u->top) { u->top = u->v; u->hang = 20; } else if (u->hang > 0) u->hang--; else u->top -= 0.02;
    if (u->top < 0) u->top = 0;
}

static void face_needles3(g15canvas *c) {   /* bass, voice, treble */
    static vu_t u[3];
    static const char *name[3] = {"BASS", "MID", "TREBLE"};
    static const int from[4] = {0, 8, 18, 32};
    for (int i = 0; i < 3; i++) { vu(&u[i], sound(from[i], from[i + 1])); meter(c, 27 + i * 53, 27, 24, u[i].v, name[i]); }
}

static void face_deck(g15canvas *c) {       /* the two level bars of a tape deck, the loudest moment stays marked */
    static vu_t u[2];
    static const char *name[2] = {"BASS", "TREBLE"};
    vu(&u[0], sound(0, 12)); vu(&u[1], sound(12, 32));
    for (int i = 0; i < 2; i++) {
        int y = 1 + i * 19;
        words(c, name[i], G15_TEXT_MED, 2, y, 0);
        for (int k = 0; k < 11; k++) block(c, 40 + k * 11, y + (k % 5 ? 4 : 2), 1, k % 5 ? 2 : 4);       /* the scale; its last fifth is drawn thick */
        block(c, 40 + 88, y + 5, 31, 1);
        for (int k = 0; k < 39; k++) {
            double at = (k + 0.5) / 39;
            if (at <= u[i].v || (int)(u[i].top * 39) == k) block(c, 2 + k * 4, y + 8, 3, 8);
            else px(c, 3 + k * 4, y + 12, 1);
        }
    }
}

static void face_speakers(g15canvas *c) {   /* two loudspeakers: the cone comes forward with the bass, the small one trembles with the treble */
    static vu_t low, high;
    vu(&low, sound(0, 12)); vu(&high, sound(12, 32));
    for (int i = 0; i < 2; i++) {
        int x = i ? 114 : 46, k = i ? 1 : -1;
        double rim[4] = {17, 15.5, 6 + low.v * 8, 2 + low.v * 4};
        for (int r = 0; r < 4; r++) for (int a = 0; a < 360; a += 2) px(c, (int)lround(x + cos(a * M_PI / 180) * rim[r]), (int)lround(18 + sin(a * M_PI / 180) * rim[r]), 1);
        for (int y = -5; y <= 5; y++) for (int q = -5; q <= 5; q++) if (y * y + q * q <= (2 + low.v * 4) * (2 + low.v * 4)) px(c, x + q, 18 + y, 1);
        for (int r = 0; r < 2; r++) { double q = r ? 7 : 2 + high.v * 4; for (int a = 0; a < 360; a += 4) px(c, (int)lround(x + k * 30 + cos(a * M_PI / 180) * q), (int)lround(9 + sin(a * M_PI / 180) * q), 1); }
        for (int w = 0; w < 3; w++) if (high.v > 0.15 + w * 0.25) block(c, x + k * (26 + w * 4) - 1, 26 - w, 2, 5 + w * 2);     /* and its sound */
    }
}

static void face_peaks(g15canvas *c) {      /* bars with marks that hang and fall, as the old player had them */
    static vu_t u[20];
    for (int b = 0; b < 20; b++) {
        double v = g_viz_bars[b] * VIZ_SCALE;
        vu(&u[b], v > 1 ? 1 : v);
        int h = (int)(u[b].v * 34 + 0.5), t = (int)(u[b].top * 34 + 0.5);
        for (int y = 0; y < h; y++) if (y % 3 != 2) block(c, 1 + b * 8, 36 - y, 6, 1);
        block(c, 1 + b * 8, 36 - (t < 1 ? 0 : t), 6, 1);
    }
}

/* ---- L2: music ---- */
static double song_part(void) {             /* 0..1 of the song, -1 = not known (live) */
    int a, b, x, y;
    if (sscanf(g_media_elapsed, "%d:%d/%d:%d", &a, &b, &x, &y) != 4 || x * 60 + y <= 0) return -1;
    double p = (a * 60.0 + b) / (x * 60 + y);
    return p < 0 ? 0 : p > 1 ? 1 : p;
}

static void line_of(g15canvas *c, const char *text, int font, int y, int max_w) {
    char s[80];
    snprintf(s, sizeof(s) - 2, "%s", text); truncate_builtin_text(s, font, max_w); words(c, s, font, 80, y, 1);
}

static void face_song(g15canvas *c) {       /* the title in full, over two lines when it needs them */
    if (!g_media_title[0]) { words(c, "Nothing playing", G15_TEXT_LARGE, 80, 17, 1); return; }
    char a[80];
    snprintf(a, sizeof(a) - 2, "%s", g_media_title);
    size_t cut = strlen(a);
    while (cut && measure_builtin_text_width(a, G15_TEXT_LARGE) > 154) {
        while (cut && a[cut - 1] != ' ') cut--;
        if (cut) a[--cut] = 0;
    }
    if (!cut) snprintf(a, sizeof(a) - 2, "%s", g_media_title);     /* one word wider than the screen */
    const int two = cut && cut < strlen(g_media_title);
    line_of(c, a, G15_TEXT_LARGE, two ? 1 : 6, 156);
    if (two) line_of(c, g_media_title + cut + 1, G15_TEXT_LARGE, 11, 156);
    line_of(c, g_media_artist, G15_TEXT_MED, two ? 19 : 17, 156);   /* room above the bar */
    double p = song_part();
    if (p >= 0) {
        block(c, 4, 27, 152, 1); block(c, 4, 26, (int)(152 * p), 3); block(c, 3 + (int)(150 * p), 25, 3, 5);
    }
    char t[40], *slash;
    snprintf(t, sizeof(t), "%s", g_media_elapsed);
    if ((slash = strchr(t, '/'))) { *slash = 0; words(c, slash + 1, G15_TEXT_SMALL, 157, 31, 2); }
    words(c, t, G15_TEXT_SMALL, 3, 31, 0);
}

static void reel(g15canvas *c, int cx, int cy, int r, double turn) {
    g15r_drawCircle(c, cx, cy, r, 0, G15_COLOR_BLACK);
    for (int i = 0; i < 3; i++) hand(c, cx, cy, turn + i / 3.0, 5, 2);
    g15r_drawCircle(c, cx, cy, 6, 0, G15_COLOR_BLACK);
}

static void face_tape(g15canvas *c) {       /* a cassette: the tape goes from the left reel to the right one with the song */
    static double turn;
    static char was[32];
    if (strcmp(was, g_media_elapsed)) { snprintf(was, sizeof(was), "%s", g_media_elapsed); turn += 0.09; }   /* only while it plays */
    double p = song_part();
    if (p < 0) p = 0.5;
    g15r_drawRoundBox(c, 0, 0, 67, 42, 0, G15_COLOR_BLACK);
    reel(c, 19, 19, 8 + (int)lround(7 * (1 - p)), turn); reel(c, 48, 19, 8 + (int)lround(7 * p), turn);
    g15r_drawLine(c, 14, 41, 18, 36, G15_COLOR_BLACK); g15r_drawLine(c, 18, 36, 49, 36, G15_COLOR_BLACK); g15r_drawLine(c, 49, 36, 53, 41, G15_COLOR_BLACK);
    char s[80];
    snprintf(s, sizeof(s) - 2, "%s", g_media_title[0] ? g_media_title : "No tape");
    size_t cut = strlen(s);
    while (cut && measure_builtin_text_width(s, G15_TEXT_MED) > 86) { while (cut && s[cut - 1] != ' ') cut--; if (cut) s[--cut] = 0; }
    if (!cut) { snprintf(s, sizeof(s) - 2, "%s", g_media_title); truncate_builtin_text(s, G15_TEXT_MED, 86); }
    words(c, s, G15_TEXT_MED, 72, 2, 0);
    if (cut && cut < strlen(g_media_title)) {
        snprintf(s, sizeof(s) - 2, "%s", g_media_title + cut + 1); truncate_builtin_text(s, G15_TEXT_MED, 86); words(c, s, G15_TEXT_MED, 72, 11, 0);
    }
    snprintf(s, sizeof(s) - 2, "%s", g_media_artist); truncate_builtin_text(s, G15_TEXT_SMALL, 86); words(c, s, G15_TEXT_SMALL, 72, 21, 0);
    words(c, g_media_elapsed, G15_TEXT_MED, 72, 29, 0);
}

/* ---- the Airbus: two altimeters for the heat (L4) and a clock with a time tape (L3) ----
   From a low seat the frame of the keyboard hides the lowest rows: nothing that must be read stands below row 36. */
static void wipe(g15canvas *c, int x, int y, int w, int h) {
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) px(c, x + i, y + j, 0);
}

typedef struct { double at, speed; int set; } servo_t;
/* moves like the motor of an instrument: speeds up, brakes, never past its goal */
static double servo(servo_t *s, double goal, double dt, double rate) {
    if (!s->set) { s->at = goal; s->speed = 0; s->set = 1; }
    double off = s->at - goal, push = (s->speed + rate * off) * dt, e = exp(-rate * dt);
    s->at = goal + (off + push) * e; s->speed = (s->speed - rate * push) * e;
    return s->at;
}

/* a figure on a turning reel: the next one comes from above; the tens turn only while the last figure goes from 9 to 0 */
static void reels(g15canvas *c, double v, int right, int mid, int w, int h, int thick) {
    double pos[3] = {v, floor(v / 10) + fmax(0, fmod(v, 10) - 9), floor(v / 100) + fmax(0, fmod(v, 100) - 99)};
    for (int place = 0; place < 3; place++)
        for (int k = (int)floor(pos[place]) - 1; k <= (int)floor(pos[place]) + 2; k++)
            if (k >= 0 && (k || !place) && fabs(pos[place] - k) < 1.6)
                big_digit(c, k % 10, right - w - place * (w + 2), mid - h / 2 + (int)lround((pos[place] - k) * (h + 4)), w, h, thick);
}

#define ALT_SECS 41
typedef struct { servo_t tape, drum, load, rate; int rest, hist[ALT_SECS], seen; } altimeter_t;

static void altimeter(g15canvas *c, altimeter_t *a, int x, const char *name, int temp, double load, int limit, double dt) {
    const int mid = 21, right = x + 44;
    char s[12];
    block(c, x, 42 - (int)lround(servo(&a->load, load < 0 ? 0 : load, dt, 5) * 41 / 100), 2, 43);      /* the load, at the edge */
    block(c, right, 0, 1, 43);
    if (temp < 0) { words(c, name, G15_TEXT_LARGE, x + 23, 17, 1); return; }                            /* no reading: no scale */
    if (!a->seen || abs(temp - a->rest) >= 1) a->rest = temp;
    double at = servo(&a->tape, temp, dt, 4), turn = servo(&a->drum, a->rest, dt, 7);
    for (int t = (int)at - 12; t <= at + 12; t++) {
        int y = (int)lround(mid - (t - at) * 2);
        if (t < 0 || (t % 2 && t % 5)) continue;
        block(c, right - (t % 10 == 0 ? 7 : t % 5 == 0 ? 5 : 2), y, t % 10 == 0 ? 7 : t % 5 == 0 ? 5 : 2, 1);
        if (t % 10 == 0 && abs(y - mid) > 14 && y > 2 && y < 40) { snprintf(s, sizeof(s), "%d", t); words(c, s, G15_TEXT_SMALL, right - 8, y - 2, 2); }
        }
    int hot = (int)lround(mid - (limit - at) * 2);                                                      /* too hot from here up: a thick edge */
    if (hot >= 0) block(c, right + 1, 0, 2, hot > 42 ? 43 : hot + 1);
    words(c, name, G15_TEXT_SMALL, x + 4, 1, 0);
    wipe(c, x + 4, 9, 36, 25);
    for (int k = 0; k < 2; k++) {                                                                       /* the window, with its nose at the scale */
        block(c, x + 4, 9 + k, 32, 1); block(c, x + 4, 33 - k, 32, 1); block(c, x + 4 + k, 9, 1, 25);
        block(c, x + 35 - k, 9, 1, 9); block(c, x + 35 - k, 25, 1, 9);
        for (int i = 0; i < 4; i++) { px(c, x + 35 + i - k, 18 + i, 1); px(c, x + 35 + i - k, 24 - i, 1); }
    }
    g_clip_top = 11; g_clip_bottom = 32;
    if (turn >= 99.5) reels(c, turn, x + 32, mid, 7, 17, 2); else reels(c, turn, x + (turn < 9.5 ? 25 : 31), mid, 10, 17, 3);
    g_clip_top = 0; g_clip_bottom = G15_LCD_HEIGHT;
    if (temp >= limit && time(NULL) % 2) for (int j = 11; j < 32; j++) for (int i = x + 6; i < x + 34; i++) px(c, i, j, !g15r_getPixel(c, i, j));
    /* climb and descent: degrees a minute, from the last 40 seconds; the arrow is as long as the change */
    double rate = 0;
    if (a->seen > 15) { int n = a->seen < ALT_SECS ? a->seen : ALT_SECS; rate = (a->hist[ALT_SECS - 1] - a->hist[ALT_SECS - n]) * 60.0 / (n - 1); }
    rate = servo(&a->rate, rate, dt, 2);
    int len = (int)lround((rate < 0 ? -1 : 1) * 19 * (1 - exp(-fabs(rate) / 9))), gx = right + 7;
    for (int k = -2; k <= 2; k++) block(c, gx - 2, mid + k * 9, k ? 2 : 5, 1);
    if (abs(len) >= 2) {
        block(c, gx, len > 0 ? mid - len : mid, 1, abs(len) + 1);
        for (int k = 0; k < 4; k++) block(c, gx - k, mid - len + (len > 0 ? k : -k), 2 * k + 1, 1);
    }
}

static double clock_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

static void face_cockpit(g15canvas *c) {
    static altimeter_t cpu, gpu;
    static double last;
    static long second = -1;
    static int ct = -1, gt = -1;
    static double gl, disk = -1;
    static long ram, ram_total;
    static unsigned long long vram, vram_total;
    double now = clock_s(), dt = now - last;
    if (dt > 5) { memset(&cpu, 0, sizeof(cpu)); memset(&gpu, 0, sizeof(gpu)); second = -1; }            /* another screen was shown, or the PC slept */
    if (dt > 0.3 || dt < 0) dt = 0.05;
    last = now;
    if ((long)now != second) {                                                                          /* the sensors once a second, the picture 20 times */
        second = (long)now;
        ct = get_cpu_temp_c(); gt = gpu_temp_c(1); if (gt < 0) gt = gpu_temp_c(0);
        gl = get_gpu_percent();
        get_ram_kb(&ram, &ram_total); get_vram_bytes(&vram, &vram_total); disk = get_disk_percent("/");
        altimeter_t *both[2] = {&cpu, &gpu};
        for (int i = 0; i < 2; i++) {
            memmove(both[i]->hist, both[i]->hist + 1, sizeof(int) * (ALT_SECS - 1)); both[i]->hist[ALT_SECS - 1] = i ? gt : ct;
            if (both[i]->seen < ALT_SECS) both[i]->seen++;
        }
    }
    altimeter(c, &cpu, 0, "CPU", ct, g_cpu_pct, 95, dt); altimeter(c, &gpu, 104, "GPU", gt, gl, 105, dt);
    /* between them, high enough for a low seat: how hard each side works, and the time */
    char s[16];
    snprintf(s, sizeof(s), "%d%%", (int)lround(g_cpu_pct)); words(c, s, G15_TEXT_MED, 57, 0, 0);
    if (gl >= 0) { snprintf(s, sizeof(s), "%d%%", (int)lround(gl)); words(c, s, G15_TEXT_MED, 102, 0, 2); }
    time_t t = time(NULL);
    strftime(s, sizeof(s), "%H:%M", localtime(&t)); words(c, s, G15_TEXT_MED, 80, 9, 1);
    /* what the altimeters do not tell: memory of both sides, and how full the system drive is (all above row 37, the frame hides the rest) */
    struct { const char *name; char value[16]; } row[3] = {{"RAM", "-"}, {"VRAM", "-"}, {"DISK", "-"}};
    if (ram_total > 0) snprintf(row[0].value, sizeof(row[0].value), "%d%%", (int)lround(100.0 * ram / ram_total));
    if (vram_total > 0) snprintf(row[1].value, sizeof(row[1].value), "%d%%", (int)lround(100.0 * vram / vram_total));
    if (disk >= 0) snprintf(row[2].value, sizeof(row[2].value), "%d%%", (int)lround(disk));
    for (int i = 0; i < 3; i++) {
        words(c, row[i].name, G15_TEXT_SMALL, 57, 18 + i * 7, 0);
        words(c, row[i].value, G15_TEXT_MED, 102, 17 + i * 7, 2);
    }
}

static void face_airbus_clock(g15canvas *c, const struct tm *t) {
    const int d[4] = {t->tm_hour / 10, t->tm_hour % 10, t->tm_min / 10, t->tm_min % 10}, xs[4] = {7, 28, 57, 78};
    char s[16];
    /* the time runs past a pointer: four dots a minute */
    double at = t->tm_hour * 60 + t->tm_min + t->tm_sec / 60.0;
    for (int m = (int)at - 21; m <= at + 21; m++) {
        int x = (int)lround(80 + (m - at) * 4), day = (m + 1440) % 1440, tall = m % 10 == 0 ? 5 : m % 5 == 0 ? 3 : 1;
        block(c, x, 11 - tall, 1, tall);
        if (m % 10 == 0) { snprintf(s, sizeof(s), "%02d:%02d", day / 60, day % 60); words(c, s, G15_TEXT_SMALL, x, 0, 1); }
    }
    block(c, 0, 11, 160, 1);
    for (int k = 0; k < 4; k++) block(c, 80 - k, 9 + k, 2 * k + 1, 1);
    for (int k = 0; k < 2; k++) { block(c, 0, 14 + k, 104, 1); block(c, 0, 39 - k, 104, 1); block(c, k, 14, 1, 26); block(c, 103 - k, 14, 1, 26); }
    for (int i = 0; i < 4; i++) big_digit(c, d[i], xs[i], 17, 18, 20, 4);
    block(c, 50, 22, 3, 3); block(c, 50, 30, 3, 3);
    strftime(s, sizeof(s), "%A", t); words(c, s, G15_TEXT_SMALL, 134, 14, 1);
    block(c, 108, 21, 25, 1); block(c, 108, 39, 25, 1); block(c, 108, 21, 1, 19); block(c, 132, 21, 1, 19);
    big_digit(c, t->tm_sec / 10, 111, 24, 8, 13, 2); big_digit(c, t->tm_sec % 10, 122, 24, 8, 13, 2);
    snprintf(s, sizeof(s), "%d", t->tm_mday); words(c, s, G15_TEXT_LARGE, 148, 21, 1);
    strftime(s, sizeof(s), "%b", t); words(c, s, G15_TEXT_MED, 148, 30, 1);
}

/* ---- L1: home ----
   Quiet when all is well: thin frames. What needs a look turns solid, and the line under the clock says it in words. Nothing below row 36 (a low seat hides it). */
static void solid(g15canvas *c, int x, int y, int w, int h) {
    for (int j = y; j < y + h; j++) for (int i = x; i < x + w; i++) g15r_setPixel(c, i, j, !g15r_getPixel(c, i, j));
}

typedef struct { const char *name, *unit; double v, limit; const char *fault; } gauge_t;
/* the first gauge over its limit (the first is the worst), 6 = only the system drive is full, -1 = all well */
static int worst(const gauge_t g[6], double disk) {
    for (int i = 0; i < 6; i++) if (g[i].v >= g[i].limit) return i;
    return disk >= 92 ? 6 : -1;
}

static const char *fault_words(const gauge_t g[6], int w) { return w < 0 ? NULL : w == 6 ? "DISK FULL" : g[w].fault; }

static void draw_home_with(g15canvas *c, const struct tm *t, const gauge_t g[6], double disk) {
    char s[24];
    const int d[4] = {t->tm_hour / 10, t->tm_hour % 10, t->tm_min / 10, t->tm_min % 10}, xs[4] = {1, 14, 32, 45};
    for (int i = 0; i < 4; i++) big_digit(c, d[i], xs[i], 0, 11, 18, 3);
    block(c, 27, 5, 2, 2); block(c, 27, 11, 2, 2);
    strftime(s, sizeof(s), "%a %d %b", t); words(c, s, G15_TEXT_SMALL, 29, 21, 1);
    const int w = worst(g, disk);
    const char *say = fault_words(g, w);
    words(c, say ? say : "all well", G15_TEXT_SMALL, 29, 30, 1);
    if (say) solid(c, 0, 28, 58, 9);
    for (int i = 0; i < 6; i++) {
        int x = 61 + i % 3 * 33, y = i / 3 * 19;
        for (int k = 0; k < 33; k++) { px(c, x + k, y, 1); px(c, x + k, y + 17, 1); }
        for (int k = 0; k < 18; k++) { px(c, x, y + k, 1); px(c, x + 32, y + k, 1); }
        words(c, g[i].name, G15_TEXT_SMALL, x + 17, y + 2, 1);
        if (g[i].v < 0) snprintf(s, sizeof(s), "--"); else snprintf(s, sizeof(s), "%d%s", (int)lround(g[i].v), g[i].unit);
        words(c, s, G15_TEXT_MED, x + 17, y + 9, 1);
        if (g[i].v >= g[i].limit) solid(c, x + 1, y + 1, 31, 16);
    }
}

static const gauge_t *gauges_now(void) {     /* read at most once a second: home, wheels and dog share it */
    static gauge_t g[6];
    static time_t at;
    if (time(NULL) == at) return g;
    at = time(NULL);
    long ram, ram_total; unsigned long long vram, vram_total;
    get_ram_kb(&ram, &ram_total); get_vram_bytes(&vram, &vram_total);
    int gt = gpu_temp_c(1); if (gt < 0) gt = gpu_temp_c(0);
    const gauge_t now[6] = {
        {"CPU", "\xB0", get_cpu_temp_c(), 95, "CPU HOT"}, {"LOAD", "%", g_cpu_pct, 101, ""}, {"RAM", "%", ram_total > 0 ? 100.0 * ram / ram_total : -1, 92, "RAM FULL"},
        {"GPU", "\xB0", gt, 105, "GPU HOT"}, {"LOAD", "%", get_gpu_percent(), 101, ""}, {"VRAM", "%", vram_total > 0 ? 100.0 * vram / vram_total : -1, 95, "VRAM FULL"}};
    memcpy(g, now, sizeof(g));
    return g;
}

static void draw_home(g15canvas *c) {
    time_t now = time(NULL);
    draw_home_with(c, localtime(&now), gauges_now(), get_disk_percent("/"));
}

/* ---- L5: animals ----
   Shapes are filled by the middle of each dot; on = 0 cuts a black part out of a figure. */
static void ellipse(g15canvas *c, double cx, double cy, double a, double b, double turn, int on) {
    double r = a > b ? a : b, co = cos(turn), si = sin(turn);
    for (int y = (int)floor(cy - r); y <= cy + r; y++) for (int x = (int)floor(cx - r); x <= cx + r; x++) {
        double dx = x + 0.5 - cx, dy = y + 0.5 - cy, u = (dx * co + dy * si) / a, v = (dy * co - dx * si) / b;
        if (u * u + v * v <= 1) px(c, x, y, on);
    }
}
static void stroke(g15canvas *c, double x0, double y0, double x1, double y1, double w, int on) {   /* a line w thick, round ends */
    double dx = x1 - x0, dy = y1 - y0, len = dx * dx + dy * dy, h = w / 2;
    for (int y = (int)floor((y0 < y1 ? y0 : y1) - h); y <= (y0 > y1 ? y0 : y1) + h; y++)
        for (int x = (int)floor((x0 < x1 ? x0 : x1) - h); x <= (x0 > x1 ? x0 : x1) + h; x++) {
            double k = len > 0 ? ((x + 0.5 - x0) * dx + (y + 0.5 - y0) * dy) / len : 0;
            k = k < 0 ? 0 : k > 1 ? 1 : k;
            if (hypot(x + 0.5 - x0 - k * dx, y + 0.5 - y0 - k * dy) <= h) px(c, x, y, on);
        }
}
#define LINE(c, on, ...) do { const double p_[] = {__VA_ARGS__}; \
    for (int i_ = 0; i_ + 3 < (int)(sizeof(p_) / sizeof(*p_)); i_ += 2) stroke(c, p_[i_], p_[i_ + 1], p_[i_ + 2], p_[i_ + 3], 1.6, on); } while (0)
static void polygon(g15canvas *c, const double *p, int n) {     /* n corners, x y */
    for (int y = 0; y < G15_LCD_HEIGHT; y++) for (int x = 0; x < G15_LCD_WIDTH; x++) {
        int in = 0;
        for (int i = 0, j = n - 1; i < n; j = i++)
            if ((p[2 * i + 1] > y + 0.5) != (p[2 * j + 1] > y + 0.5) &&
                x + 0.5 < p[2 * i] + (y + 0.5 - p[2 * i + 1]) * (p[2 * j] - p[2 * i]) / (p[2 * j + 1] - p[2 * i + 1])) in = !in;
        if (in) px(c, x, y, 1);
    }
}
#define POLY(c, ...) do { const double p_[] = {__VA_ARGS__}; polygon(c, p_, (int)(sizeof(p_) / sizeof(*p_)) / 2); } while (0)
static void rounded(g15canvas *c, double x, double y, double w, double h, double r) {
    for (int j = (int)floor(y); j < y + h; j++) for (int i = (int)floor(x); i < x + w; i++) {
        double u = i + 0.5, v = j + 0.5, du = u - fmax(x + r, fmin(u, x + w - r)), dv = v - fmax(y + r, fmin(v, y + h - r));
        if (u >= x && u <= x + w && v >= y && v <= y + h && hypot(du, dv) <= r + 0.01) px(c, i, j, 1);
    }
}
static void zz(g15canvas *c, int x, int y, double t) {
    double z = fmod(t, 2);
    words(c, "z", G15_TEXT_MED, (int)lround(x + z * 3), (int)lround(y - z * 4) - 3, 0);
    words(c, "z", G15_TEXT_MED, (int)lround(x + 7 + z * 3), (int)lround(y - 7 - z * 3) - 3, 0);
}
/* the moving part's own clock: runs v a second */
typedef struct { double at, last; } phase_t;
static double step(phase_t *p, double t, double v) {
    double dt = t - p->last;
    p->at += (dt < 0 ? 0 : dt > 0.2 ? 0.2 : dt) * v; p->last = t;
    return p->at;
}
/* a percent in tall figures at the right edge, its top at y; below 0: "--" */
static void percent(g15canvas *c, double v, int y) {
    if (v < 0) { words(c, "--", G15_TEXT_LARGE, 158, y + 2, 2); return; }
    int n = v > 100 ? 100 : (int)lround(v), x = 150;
    words(c, "%", G15_TEXT_LARGE, 158, y + 4, 2);
    do { x -= 9; big_digit(c, n % 10, x, y, 7, 12, 2); n /= 10; } while (n);
}

/* a thought over a sleeper: two small puffs from (x, y) up to a cloud whose middle is (cx, cy) */
static void dream(g15canvas *c, int x, int y, int cx, int cy) {
    ellipse(c, x, y, 1.2, 1.2, 0, 1); ellipse(c, (x + cx) / 2.0 - 4, (y + cy) / 2.0 + 3, 2, 2, 0, 1);
    ellipse(c, cx, cy, 13, 8, 0, 1); ellipse(c, cx, cy, 11.6, 6.6, 0, 0);
}
static void sweat(g15canvas *c, double x, double y, double t) {       /* two drops that fly off a hot head */
    for (int i = 0; i < 2; i++) {
        double k = fmod(t * 1.5 + i * 0.5, 1), dx = (i ? 1 : -1) * (6 + k * 5);
        ellipse(c, x + dx, y - 3 + k * k * 8, 1.1, 1.8, 0, 1);
    }
}

/* one small wheel with its hamster; v 0..100, below 0 unknown */
static void wheel(g15canvas *c, int x, const char *name, double v, phase_t *p, double t) {
    const double y = 12, k = v < 0 ? 0 : v > 100 ? 1 : v / 100, r = step(p, t, k < 0.06 ? 0 : 2 + k * 15);
    for (double a = 0; a < 2 * M_PI; a += 0.03) px(c, (int)floor(x + cos(a) * 11.5), (int)floor(y + sin(a) * 11.5), 1);
    for (int i = 0; i < 8; i++) { double a = i * M_PI / 4 - r * 0.45; LINE(c, 1, x + cos(a) * 9.5, y + sin(a) * 9.5, x + cos(a) * 11, y + sin(a) * 11); }
    const int awake = k >= 0.06;
    const double b = awake ? fabs(sin(r * 1.3)) * 1.5 * k : 0, by = (awake ? 15 : 18) - b;
    ellipse(c, x - 1, by, 5.5, 3.6, 0, 1); ellipse(c, x + 4, by - (awake ? 2.5 : 0), 3.4, 3.2, 0, 1);
    ellipse(c, x + 3, by - (awake ? 5.5 : 3), 1.3, 1.3, 0, 1);
    if (awake) {
        px(c, x + 5, (int)lround(by) - 3, 0);
        for (int i = 0; i < 2; i++) { double a = sin(r * 1.3 + i * M_PI) * 3; LINE(c, 1, x - 4 + i * 6, by + 2, x - 4 + i * 6 + a, 21.5 - fabs(a) * 0.4); }
    } else if (fmod(t, 2) < 1.2) words(c, "z", G15_TEXT_SMALL, x + 4, 5, 0);
    char s[8];
    if (v < 0) snprintf(s, sizeof(s), "--"); else snprintf(s, sizeof(s), "%d%%", (int)lround(fmin(v, 100)));
    words(c, name, G15_TEXT_SMALL, x, 24, 1);
    words(c, s, G15_TEXT_MED, x, 30, 1);
}
static void face_wheels(g15canvas *c, const gauge_t g[6]) {   /* the faster the hamster, the fuller the thing it stands for */
    static phase_t p[4];
    static const int from[4] = {1, 4, 2, 5};
    static const char *name[4] = {"CPU", "GPU", "RAM", "VRAM"};
    const double t = clock_s();
    for (int i = 0; i < 4; i++) {
        wheel(c, 20 + i * 40, name[i], g[from[i]].v, &p[i], t);
        if (g[from[i]].v >= g[from[i]].limit) solid(c, 3 + i * 40, 29, 34, 8);   /* the same limits as home */
    }
}

/* hangs on a wire from the wheel: dark while it stands, more and longer rays the faster it turns */
static void bulb(g15canvas *c, double v, double t) {
    const double x = 60, y = 11;
    block(c, 24, 0, 37, 1); block(c, 58, 1, 5, 4);
    ellipse(c, x, y, 5.5, 5.5, 0, 1); ellipse(c, x, y, 4.5, 4.5, 0, 0);
    LINE(c, 1, x - 2, y - 4, x - 1, y); LINE(c, 1, x - 1, y, x + 1, y); LINE(c, 1, x + 1, y, x + 2, y - 4);      /* the filament */
    if (v < 0.06 || (v > 0.9 && fmod(t, 1.1) < 0.12)) return;                                                   /* flat out it flickers */
    for (int i = 0; i < 11; i++) {
        const double a = -0.35 + i * (M_PI + 0.7) / 10, far = 8 + v * 6;
        if (v > 0.5 || i % 2 == 0) LINE(c, 1, x + cos(a) * 7.5, y + sin(a) * 7.5, x + cos(a) * far, y + sin(a) * far);
    }
}
static void face_hamster(g15canvas *c, double load, double gb, double all, int temp) {     /* card memory used and all, GB; all 0 = unknown */
    static phase_t p;
    double v = load < 0 ? 0 : load > 100 ? 1 : load / 100, t = clock_s(), r = step(&p, t, v < 0.06 ? 0 : 2 + v * 15);
    const double x = 24, y = 18;
    const double used = all > 0 ? fmin(gb / all, 1) : 0;
    int eaten = (int)lround(used * 16);
    for (double a = 0; a < 2 * M_PI; a += 0.02) for (double q = 15.6; q <= 17.2; q += 0.5) px(c, (int)floor(x + cos(a) * q), (int)floor(y + sin(a) * q), 1);
    for (int i = 0; i < 12; i++) { double a = i * M_PI / 6 - r * 0.45; LINE(c, 1, x + cos(a) * 14.6, y + sin(a) * 14.6, x + cos(a) * 16, y + sin(a) * 16); }
    LINE(c, 1, x - 5, 36, x - 13, 29); LINE(c, 1, x + 5, 36, x + 13, 29);
    double hx = 62, hy = 30, fat = 1, b = 0;
    if (v < 0.06) ellipse(c, 55, 30, 9, 5.5, 0, 1);
    else {
        b = fabs(sin(r * 1.3)) * 1.6 * v; hx = x + 7; hy = 23 - b; fat = eaten / 9.0;
        ellipse(c, x - 1, 26 - b, 8, 5, -0.1, 1);
    }
    if (used >= 0.9) fat = 2.6;                                          /* cheeks stuffed */
    ellipse(c, hx, hy, 5.5, 5, 0, 1); ellipse(c, hx - 2, hy - 5, 2, 2, 0, 1); ellipse(c, hx + 3, hy + 2, 2 + fat, 2 + fat * 0.7, 0, 1);
    ellipse(c, hx + 2, hy - 1.5, 0.9, 0.9, 0, 0);
    if (v < 0.06) {
        ellipse(c, 64, 29, 1.8, 0.8, 0, 0); zz(c, 66, 22, t);
    }
    else {
        ellipse(c, x - 9, 27 - b, 1.5, 1.5, 0, 1);
        static const double leg[4][2] = {{-5, 0}, {-2, M_PI}, {3, M_PI}, {6, 0}};
        for (int i = 0; i < 4; i++) { double d = leg[i][0], a = sin(r * 1.3 + leg[i][1]); LINE(c, 1, x + d, 29 - b, x + d + a * 4.5, 32.5 - fabs(a) * 0.6); }
    }
    bulb(c, v, t);
    for (int i = 0; i < 16; i++) {
        int sx = 80 + i % 8 * 10, sy = 29 + (i >> 3) * 5;
        if (i >= eaten) ellipse(c, sx, sy, 2.5, 1.7, -0.6, 1); else px(c, sx, sy, 1);
    }
    const int hot = temp >= 105;                                            /* the hot spot of the card, as at home */
    if (hot) sweat(c, hx, hy - 3, t);
    words(c, hot ? "SO HOT!" : used >= 0.9 ? "STUFFED!" : v < 0.06 ? "ASLEEP" : v > 0.8 ? "ZOOOOM!" : "GRAPHICS", G15_TEXT_MED, 158, 4, 2);
    percent(c, load, 13);
    char s[24];
    if (temp >= 0) { snprintf(s, sizeof(s), "%d\xB0", temp); words(c, s, G15_TEXT_MED, 82, 13, 0); }
    if (all > 0) { snprintf(s, sizeof(s), "%.1fG", gb); words(c, s, G15_TEXT_SMALL, 82, 22, 0); }
}

/* ---- the status file: $XDG_RUNTIME_DIR/g510-lcd/status, key=value lines. Any program may write it, so nothing in it is trusted. ---- */
typedef struct { int ok; long working, waiting, done_at, next_at; char waiting_name[13], done_name[13], next_name[13]; } status_t;

static void status_line(status_t *s, char *line) {
    char *v = strchr(line, '=');
    if (!v) return;
    *v++ = 0;
    struct { const char *key; long *to; } num[] = {{"chats_working", &s->working}, {"chats_waiting", &s->waiting}, {"done_at", &s->done_at}, {"next_at", &s->next_at}};
    struct { const char *key; char *to; } txt[] = {{"waiting_name", s->waiting_name}, {"done_name", s->done_name}, {"next_name", s->next_name}};
    for (int i = 0; i < 4; i++) if (!strcmp(line, num[i].key)) {
        char *end;
        long n = strtol(v, &end, 10);
        if (end != v && !*end && n >= 0 && n <= 99999999999L) *num[i].to = n;
    }
    for (int i = 0; i < 3; i++) if (!strcmp(line, txt[i].key)) {
        int k = 0;
        for (; k < 12 && v[k]; k++) txt[i].to[k] = v[k] < 32 || v[k] > 126 ? '?' : toupper((unsigned char)v[k]);
        txt[i].to[k] = 0;
    }
}

/* missing, not a plain file or older than 120 s: nothing known */
static void status_read(status_t *s) {
    memset(s, 0, sizeof(*s));
    const char *run = getenv("XDG_RUNTIME_DIR");
    char path[256], line[65];
    struct stat st;
    if (!run || snprintf(path, sizeof(path), "%s/g510-lcd/status", run) >= (int)sizeof(path)) return;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || difftime(time(NULL), st.st_mtime) > 120) return;
    FILE *f = fopen(path, "r");
    if (!f) return;
    s->ok = 1;
    size_t n = 0;
    for (int seen = 0; seen < 4096; seen++) {       /* shortcut: only the first 4 KB count, far more than seven keys need */
        int ch = getc(f);
        if (ch != '\n' && ch != EOF) { if (n < 64) line[n] = ch; n++; continue; }
        if (n <= 64) { line[n] = 0; status_line(s, line); }
        n = 0;
        if (ch == EOF) break;
    }
    fclose(f);
}

static const status_t *status_now(void) {      /* read at most once a second */
    static status_t s;
    static time_t at;
    if (time(NULL) != at) { at = time(NULL); status_read(&s); }
    return &s;
}

enum { DOG_NO_DATA, DOG_BARKS, DOG_DONE, DOG_WORKS, DOG_SLEEPS };
static int dog_mood(const status_t *s, long now) {
    return !s->ok ? DOG_NO_DATA : s->waiting > 0 ? DOG_BARKS : s->done_at && now >= s->done_at && now - s->done_at < 120 ? DOG_DONE : s->working > 0 ? DOG_WORKS : DOG_SLEEPS;
}

static void dog_head(g15canvas *c, double x, double y, int jaw, int eye) {
    rounded(c, x, y, 13, 10, 4); rounded(c, x + 9, y + (jaw ? 2 : 4), 11, jaw ? 3 : 5, 2);
    if (jaw) rounded(c, x + 8, y + 8, 9, 2.6, 1);
    rounded(c, x + 18, y + (jaw ? 2 : 4), 2, 2, 0);
    if (eye) ellipse(c, x + 9, y + 3, 0.9, 0.9, 0, 0);
    ellipse(c, x + 2, y + 5, 3.4, 6, 0.15, 0); ellipse(c, x + 1.6, y + 5, 2.4, 5, 0.15, 1);     /* the ear, with a black edge */
}
static void bone(g15canvas *c, double x, double y) {
    stroke(c, x, y, x + 9, y, 2.4, 1);
    for (int i = 0; i < 4; i++) ellipse(c, x + (i & 1) * 9, y + (i & 2) - 1, 1.6, 1.6, 0, 1);
}
static void ago(char *out, size_t len, long sec) {
    if (sec < 60) snprintf(out, len, "%ld SEC AGO", sec);
    else if (sec < 3600) snprintf(out, len, "%ld MIN AGO", sec / 60);
    else snprintf(out, len, "%ld HR AGO", sec / 3600 > 99 ? 99 : sec / 3600);
}
static void paw(g15canvas *c, double x, double y) {
    ellipse(c, x, y + 1.5, 2.6, 2, 0, 1);
    for (int i = -1; i <= 1; i++) ellipse(c, x + i * 2.4, y - 2 - (i ? 0 : 0.8), 1, 1.2, 0, 1);
}
static void up_text(char *out, size_t len) {      /* how long the PC has been on */
    const int h = (int)get_uptime_hours();
    if (h < 24) snprintf(out, len, "%dH", h); else snprintf(out, len, "%dD %dH", h / 24, h % 24);
}
/* fault: what is wrong with the PC (NULL = nothing), value: its number, free_gb: room left on the system drive, g: the PC's readings */
static void face_dog(g15canvas *c, const status_t *s, const char *fault, const char *value, long free_gb, const gauge_t g[6]) {
    const long now = (long)time(NULL);
    int mood = fault ? DOG_BARKS : dog_mood(s, now);
    double t = clock_s();
    int open = mood == DOG_BARKS && fmod(t, 0.7) < 0.35;
    double hop = mood == DOG_DONE ? fabs(sin(t * 7)) * 4 : 0;
    if (mood == DOG_NO_DATA || mood == DOG_SLEEPS) {
        ellipse(c, 32, 31, 15, 5.2, 0, 1); dog_head(c, 43, 26, 0, 0);
        stroke(c, 51, 29, 54, 29, 1.6, 0); LINE(c, 1, 18, 32, 11, 34, 20, 35.5); zz(c, 66, 20, t);
        if (mood == DOG_SLEEPS) { dream(c, 46, 20, 30, 10); bone(c, 25.5, 10); }
    } else if (mood == DOG_WORKS) {
        ellipse(c, 26, 29, 8, 7, 0, 1);
        POLY(c, 20, 26, 34, 14, 43, 18, 42, 36, 37, 36, 35, 28, 28, 35);
        dog_head(c, 33, 7 + sin(t * 1.4) * 0.8, 0, 1); LINE(c, 1, 19, 33, 12, 34, 8, 31 + sin(t * 5) * 3);
    } else {
        double y = 18 - hop;
        rounded(c, 20, y, 26, 9, 4);
        POLY(c, 38, y + 6, 42, y - 5, 50, y - 3, 46, y + 8);
        dog_head(c, 41, y - 11 + (open ? -1 : 0), open, 1);
        static const double leg[4][2] = {{23, -1}, {27, 1}, {40, -1}, {44, 1}};
        for (int i = 0; i < 4; i++) { double x = leg[i][0], d = leg[i][1]; LINE(c, 1, x, y + 7, x + (hop ? d * 3 : 0), y + 12, x + (hop ? d * 5 : 0), y + 17.5); }
        double w = sin(t * (mood == DOG_DONE ? 22 : 9)) * (mood == DOG_DONE ? 5 : 2);
        LINE(c, 1, 21, y + 2, 14, y - 4 + w * 0.3, 11 + w, y - 9);
        if (open) for (int d = -5; d <= 5; d += 5) LINE(c, 1, 65, 10 + d * 0.5, 69 + (d ? 0 : 2), 10 + d);
        if (mood == DOG_DONE) { bone(c, 55, y - 5); rounded(c, 66, y - 7, 4, 11, 1); for (int i = 0; i < 2; i++) for (int k = 67; k < 69; k++) px(c, k, (int)lround(y) - 4 + i * 3, 0); }
    }
    block(c, 2, 36, 82, 1);
    if (mood != DOG_BARKS && mood != DOG_DONE && free_gb >= 0) {             /* his bowl: as full as the drive has room, up to 100 GB */
        const int food = (int)lround(fmin(free_gb, 100) / 100.0 * 3);
        POLY(c, 70, 32, 83, 32, 81, 36, 72, 36);
        for (int i = 0; i < food; i++) ellipse(c, 76.5, 31.5 - i * 1.4, 5 - i * 1.5, 1.4, 0, 1);
        for (int x = 69; x < 84; x++) px(c, x, 32, 0);                         /* the rim */
    }
    char n[40];
    snprintf(n, sizeof(n), "%ld CHAT%s", s->working > 999 ? 999 : s->working, s->working == 1 ? "" : "S");
    const char *say = fault ? "GRRR!" : mood == DOG_NO_DATA ? "ON GUARD" : mood == DOG_SLEEPS ? "ALL QUIET" : mood == DOG_BARKS ? "COME HERE!" : mood == DOG_DONE ? "JOB DONE" : n;
    const char *more = fault ? fault : mood == DOG_BARKS ? s->waiting_name : mood == DOG_DONE ? s->done_name : mood == DOG_WORKS ? "BUSY" : mood == DOG_SLEEPS && s->next_at > (long)time(NULL) ? s->next_name : "";   /* the small font draws m and W like H */
    words(c, say, G15_TEXT_MED, mood == DOG_BARKS ? 118 : 158, 4, mood == DOG_BARKS ? 1 : 2);
    if (mood == DOG_BARKS && fmod(t, 0.7) < 0.45) solid(c, 78, 1, 81, 13);
    for (int i = 0; i < 6 && i < s->working && !fault; i++) paw(c, 155 - i * 9, 16);         /* a paw for each chat at work */
    /* the third line: the number or time that goes with the news */
    char extra[40] = "";
    struct tm tm;
    time_t next = s->next_at;
    if (fault) snprintf(extra, sizeof(extra), "%s", value);
    else if (mood == DOG_BARKS) snprintf(extra, sizeof(extra), "%ld FOR YOU", s->waiting > 999 ? 999 : s->waiting);
    else if (mood == DOG_DONE) ago(extra, sizeof(extra), now - s->done_at);
    else {                                                                    /* nothing urgent: he tells his news in turn, 4 s each */
        static char title[5][20], text[5][40];
        int k = 0;
        #define NEWS(t, ...) do { snprintf(title[k], sizeof(title[k]), "%s", t); snprintf(text[k++], sizeof(text[0]), __VA_ARGS__); } while (0)
        if (s->done_at && now >= s->done_at && s->done_name[0]) { char a[16]; ago(a, sizeof(a), now - s->done_at); NEWS(s->done_name, "DONE %s", a); }
        if (next > now && localtime_r(&next, &tm)) { char a[16]; strftime(a, sizeof(a), "%H:%M", &tm); NEWS(s->next_name, "NEXT AT %s", a); }
        if (g[0].v >= 0) { char a[12] = ""; if (g[3].v >= 0) snprintf(a, sizeof(a), " GPU %d\xB0", (int)g[3].v); NEWS("TEMPERATURE", "CPU %d\xB0%s", (int)g[0].v, a); }
        if (free_gb >= 0) NEWS("FOOD BOWL", "%ldG FREE ON DISK", free_gb);
        { char a[16]; up_text(a, sizeof(a)); NEWS("ON DUTY", "FOR %s", a); }
        #undef NEWS
        more = title[now / 4 % k]; snprintf(extra, sizeof(extra), "%s", text[now / 4 % k]);
    }
    words(c, more, G15_TEXT_MED, 158, 21, 2);
    words(c, extra, G15_TEXT_SMALL, 158, 30, 2);
}

/* g: the reading he walks along, up to its limit; NULL = the next job, or the day when s has none */
static void face_snail(g15canvas *c, const status_t *s, const gauge_t *g, const char *name) {
    long now = (long)time(NULL), ahead = s->next_at - now;
    const double part = g && g->v > 0 ? fmin(1, g->v / g->limit) : 0;
    int set = !g && s->next_at > 0 && ahead > -120, there = g ? part >= 1 : set && ahead <= 0;
    long left = !set || there ? 0 : (ahead + 59) / 60;          /* minutes, a begun one counts */
    const int party = set && !there && ahead <= 3600, turbo = set && !there && ahead <= 600;
    time_t clock = now;
    struct tm day = {0};
    localtime_r(&clock, &day);
    const double today = (day.tm_hour * 60 + day.tm_min) / 1440.0;                /* nothing set: he crawls through the day */
    double way = g ? part : !set ? today : 1 - (left > 360 ? 360 : left) / 360.0, t = clock_s(), w = there ? 0 : sin(t * 4), x = floor(12 + way * 74) - 2;
    ellipse(c, x - 1, 26, 8, 8, 0, 1);
    for (double a = 0.3; a < 12; a += 0.3)                       /* the shell's spiral */
        stroke(c, x - 1 + cos(a + 0.3) * (a - 0.3) * 0.56, 26 + sin(a + 0.3) * (a - 0.3) * 0.56, x - 1 + cos(a + 0.6) * a * 0.56, 26 + sin(a + 0.6) * a * 0.56, 1.2, 0);
    POLY(c, x - 13 - w, 36, x - 6, 33.5, x + 1, 32.5, x + 6, 33, x + 8, 25, x + 11, 23.5, x + 14, 26, x + 12 + w * 0.6, 36);
    LINE(c, 1, x + 10, 25, x + 9 + w * 0.4, 18); LINE(c, 1, x + 13, 25, x + 15 + w * 0.4, 19);
    ellipse(c, x + 9 + w * 0.4, 18, 1.2, 1.2, 0, 1); ellipse(c, x + 15 + w * 0.4, 19, 1.2, 1.2, 0, 1);
    for (int i = 3; i < x - 14; i += 5) block(c, i, 36, 2, 1);
    if (turbo) for (int i = 0; i < 3; i++) stroke(c, x - 12, 29 + i * 2, x - 17 - fmod(t * 9 + i * 2, 5), 28 + i * 3, 1.6, 1);      /* ten minutes: rocket */
    if (party || there) { POLY(c, x - 6, 19, x + 4, 19, x - 1, 11); ellipse(c, x - 1, 10.5, 1.4, 1.4, 0, 1); px(c, (int)x - 2, 16, 0); px(c, (int)x, 14, 0); }    /* an hour: the hat */
    else if (!set && (day.tm_hour >= 22 || day.tm_hour < 6)) { ellipse(c, 94, 8, 5, 5, 0, 1); ellipse(c, 97, 6, 4.4, 4.4, 0, 0); px(c, 82, 4, 1); px(c, 86, 12, 1); }          /* the moon */
    if (fmod(t, 7) < 2.5) {                                                       /* now and then he says something */
        static const char *const calm[] = {"NO RUSH", "COMING", "YUM!", "STEADY"};
        const char *say = there ? g ? "TOO MUCH!" : "I DID IT!" : turbo ? "TURBO!" : party ? "PARTY!" : calm[(int)(t / 7) % 4];
        words(c, say, G15_TEXT_SMALL, x > 54 ? (int)x - 22 : (int)x + 19, 22, x > 54 ? 2 : 0);      /* beside him: above is the hat */
    }
    block(c, (int)x + 16, 36, 103 - (int)x - 16, 1);
    block(c, 103, 15, 2, 22);                                    /* the flag */
    int f = (int)lround(sin(t * (there ? 10 : 3)) * 1.5);
    for (int i = 0; i < 4; i++) for (int j = 0; j < 3; j++) if ((i + j) % 2 == 0) block(c, 105 + i * 3, 15 + j * 3 + (i > 1 ? f : 0), 3, 3);
    char v[32];
    if (g) {
        words(c, name, G15_TEXT_MED, 1, 2, 0);
        if (g->v < 0) snprintf(v, sizeof(v), "--"); else snprintf(v, sizeof(v), "%d%s", (int)lround(g->v), *g->unit == '%' ? "%" : "");
        const int degrees = g->v >= 0 && *g->unit != '%';                         /* the large letters have no degree sign */
        words(c, v, G15_TEXT_LARGE, degrees ? 152 : 158, 16, 2);
        if (degrees) words(c, g->unit, G15_TEXT_MED, 158, 15, 2);
        snprintf(v, sizeof(v), "MAX %d%s", (int)g->limit, g->unit); words(c, v, G15_TEXT_MED, 158, 29, 2);
        return;
    }
    if (!set) {
        const int gone = day.tm_hour * 60 + day.tm_min, to_go = 1440 - gone, sat = (6 - day.tm_wday + 7) % 7;
        words(c, "TODAY", G15_TEXT_MED, 1, 2, 0);
        strftime(v, sizeof(v), "%H:%M", &day); words(c, v, G15_TEXT_MED, 158, 2, 2);
        snprintf(v, sizeof(v), "%d%%", (int)(today * 100)); words(c, v, G15_TEXT_LARGE, 158, 16, 2);
        switch (now / 5 % 4) {
            case 0: snprintf(v, sizeof(v), to_go >= 60 ? "%dH LEFT" : "%d' LEFT", to_go >= 60 ? to_go / 60 : to_go); break;
            case 1: strftime(v, sizeof(v), "WEEK %V", &day); break;
            case 2: if (day.tm_wday == 0 || day.tm_wday == 6) snprintf(v, sizeof(v), "WEEKEND"); else snprintf(v, sizeof(v), sat == 1 ? "SAT: %d DAY" : "SAT: %dD", sat); break;
            default: { char u[16]; up_text(u, sizeof(u)); snprintf(v, sizeof(v), "UP %s", u); }
        }
        words(c, v, G15_TEXT_MED, 158, 29, 2);
        return;
    }
    time_t at = s->next_at;
    struct tm tm;
    snprintf(v, sizeof(v), "NEXT: %s", s->next_name); words(c, v, G15_TEXT_MED, 1, 2, 0);
    if (localtime_r(&at, &tm)) { strftime(v, sizeof(v), "%H:%M", &tm); words(c, v, G15_TEXT_MED, 158, 2, 2); }
    if (there) { if (fmod(t, 0.8) < 0.5) words(c, "GO!", G15_TEXT_LARGE, 158, 20, 2); return; }
    long h = left / 60 > 99 ? 99 : left / 60;
    snprintf(v, sizeof(v), h ? "%ldH" : "%ld", h ? h : left);
    words(c, v, G15_TEXT_LARGE, 158, 16, 2);
    if (h) snprintf(v, sizeof(v), "%02ld MIN", left % 60); else snprintf(v, sizeof(v), left == 1 ? "MINUTE" : "MINUTES");
    words(c, v, G15_TEXT_MED, 158, 29, 2);
}

/* six thermometers, each with a face: glad while cool, flat when warm, crying out at its limit */
typedef struct { const char *name; int temp, limit; } heat_t;
static void face_heat(g15canvas *c, const heat_t h[6]) {
    for (int i = 0; i < 6; i++) {
        const int x = 4 + i * 26, fx = x + 15, known = h[i].temp >= 0, hot = h[i].temp >= h[i].limit;
        const double k = !known ? 0 : fmax(0, fmin(1, (h[i].temp - 20.0) / (h[i].limit - 20)));
        char s[8];
        words(c, h[i].name, G15_TEXT_SMALL, x + 10, 0, 1);
        block(c, x + 1, 7, 3, 1); block(c, x, 8, 1, 14); block(c, x + 4, 8, 1, 14);          /* the tube and its bulb */
        ellipse(c, x + 2.5, 24, 4, 4, 0, 1);
        block(c, x + 1, 22 - (int)lround(k * 13), 3, (int)lround(k * 13));
        ellipse(c, fx, 17, 6, 6, 0, 1); ellipse(c, fx, 17, 5, 5, 0, 0);
        if (known) {
            block(c, fx - 3, 14, 1, hot ? 3 : 2); block(c, fx + 2, 14, 1, hot ? 3 : 2);
            if (hot) { ellipse(c, fx, 20, 2, 1.6, 0, 1); }
            else { block(c, fx - 2, 19, 4, 1); if (k < 0.7) { px(c, fx - 3, 18, 1); px(c, fx + 2, 18, 1); } }
        }
        if (known) snprintf(s, sizeof(s), "%d\xB0", h[i].temp); else snprintf(s, sizeof(s), "--");
        words(c, s, G15_TEXT_MED, x + 11, 30, 1);
        if (hot) solid(c, x - 2, 29, 25, 8);
    }
}
static int fanpilot_temp(const char *name) {      /* by its short name, -1 = FanPilot does not run or has none */
    fanpilot_load(0);
    for (int i = 0; i < g_fp_count; i++) if (g_fp[i].has_value && !strcmp(g_fp[i].kind, "temp") && !strcmp(g_fp[i].shortl, name)) return (int)lround(g_fp[i].value);
    return -1;
}
static void heat_now(g15canvas *c) {
    static const char *const ssd[] = {"nvme", "drivetemp", NULL};
    static hwmon_lookup_t disk = {ssd, NULL, "", "", 1, 0};
    const gauge_t *g = gauges_now();
    const heat_t h[6] = {{"CPU", (int)g[0].v, 95}, {"GPU", (int)g[3].v, 105}, {"VRAM", gpu_temp_c(2), 105}, {"SSD", hwmon_temp_c(&disk, 0), 80},
                         {"VRM", fanpilot_temp("VRM"), 100}, {"CHIP", fanpilot_temp("PCH"), 90}};
    face_heat(c, h);
}

/* Claude names its processes after its version ("2.1.358"): then the name comes from the command, without version folders */
static void program_name(char *out, size_t len, const char *comm, char *cmd) {
    snprintf(out, len, "%s", comm);
    if (*comm < '0' || *comm > '9') return;
    cmd[strcspn(cmd, " ")] = 0;
    for (char *cut; *cmd; *cut = 0) {
        cut = strrchr(cmd, '/');
        const char *part = cut ? cut + 1 : cmd;
        if (*part && (*part < '0' || *part > '9') && strcmp(part, "versions")) { snprintf(out, len, "%s", part); return; }
        if (!cut) return;
    }
}

/* who eats the PC: programs by name, all their processes together */
typedef struct { char name[16]; double cpu, gb; } eater_t;
static int eaters_read(eater_t *all, int max) {   /* cpu = percent of the whole PC since the last call */
    static struct { int pid; unsigned long long ticks; } seen[2][8192];      /* shortcut: 8192 processes, the rest is not counted */
    static int had, cur;
    static double at;
    const double now = clock_s(), secs = now - at;
    const long hz = sysconf(_SC_CLK_TCK), cpus = sysconf(_SC_NPROCESSORS_ONLN), page = sysconf(_SC_PAGESIZE);
    int n = 0, count = 0, j = 0;
    DIR *d = opendir("/proc");
    if (!d) return 0;
    for (struct dirent *e; (e = readdir(d)) && count < 8192;) {       /* /proc lists them in rising order */
        const int pid = atoi(e->d_name);
        char path[64], line[512];
        if (pid <= 0) continue;
        snprintf(path, sizeof(path), "/proc/%d/stat", pid);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        const size_t got = fread(line, 1, sizeof(line) - 1, f);
        fclose(f); line[got] = 0;
        char *a = strchr(line, '('), *b = strrchr(line, ')');
        unsigned long long ut, st; long rss;
        if (!a || !b || sscanf(b + 1, " %*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu %*d %*d %*d %*d %*d %*d %*u %*u %ld", &ut, &st, &rss) != 3) continue;
        *b = 0;
        seen[cur][count].pid = pid; seen[cur][count++].ticks = ut + st;
        while (j < had && seen[!cur][j].pid < pid) j++;
        const double used = j < had && seen[!cur][j].pid == pid && ut + st >= seen[!cur][j].ticks ? ut + st - seen[!cur][j].ticks : 0;
        char name[16], cmd[256] = "";
        if (a[1] >= '0' && a[1] <= '9') {
            snprintf(path, sizeof(path), "/proc/%d/cmdline", pid);
            if ((f = fopen(path, "r"))) { cmd[fread(cmd, 1, sizeof(cmd) - 1, f)] = 0; fclose(f); }
        }
        program_name(name, sizeof(name), a + 1, cmd);
        int k = 0;
        while (k < n && strcmp(all[k].name, name)) k++;
        if (k == max) continue;
        if (k == n) { memcpy(all[n].name, name, sizeof(name)); all[n].cpu = all[n].gb = 0; n++; }
        all[k].cpu += at > 0 && secs > 0 ? 100.0 * used / hz / cpus / secs : 0;
        all[k].gb += rss * (double)page / 1073741824.0;
    }
    closedir(d);
    had = count; cur = !cur; at = now;
    return n;
}
/* a round mouth walks from x0 along its row of dots as far as part (0..1) goes */
static void muncher(g15canvas *c, int x0, int w, double y, double part, double t) {
    const double x = x0 + 4 + (w - 8) * fmax(0, fmin(1, part)), gape = fabs(sin(t * 6)) * 3.5;
    for (int i = x0; i < x0 + w; i += 4) if (i > x + 5) px(c, i, (int)y, 1);
    block(c, x0, (int)y, (int)(x - x0), 1);
    ellipse(c, x, y, 4, 4, 0, 1);
    for (int k = 0; k <= 4; k++) for (int q = (int)-gape; q <= (int)gape; q++) if (abs(q) * 4 <= k * gape) px(c, (int)x + k, (int)y + q, 0);
}
static void face_eaters(g15canvas *c, const eater_t top[3], int memory, double whole) {     /* whole: what a full row stands for */
    const double t = clock_s();
    words(c, memory ? "WHO EATS MEMORY" : "WHO EATS THE CPU", G15_TEXT_MED, 1, 0, 0);
    for (int i = 0; i < 3; i++) {
        const double v = memory ? top[i].gb : top[i].cpu;
        char s[20];
        if (!top[i].name[0]) continue;
        snprintf(s, sizeof(s), "%s", top[i].name); truncate_builtin_text(s, G15_TEXT_MED, 72);
        words(c, s, G15_TEXT_MED, 1, 11 + i * 9, 0);
        muncher(c, 76, 52, 14 + i * 9, v / whole, t + i);
        if (memory) snprintf(s, sizeof(s), "%.1fG", v); else snprintf(s, sizeof(s), v < 9.95 ? "%.1f%%" : "%.0f%%", v);
        words(c, s, G15_TEXT_MED, 159, 11 + i * 9, 2);
    }
}
static void eaters_now(g15canvas *c) {
    static eater_t all[512], top[2][3];
    static double at;
    const double now = clock_s();
    if (!at) { eaters_read(all, 512); usleep(200000); }                       /* the first look needs two readings */
    if (!at || now - at >= 2) {
        at = now;
        const int n = eaters_read(all, 512);
        memset(top, 0, sizeof(top));
        for (int m = 0; m < 2; m++) for (int k = 0; k < 3; k++) {
            int best = -1;
            for (int i = 0; i < n; i++) {
                int taken = 0;
                for (int q = 0; q < k; q++) taken |= !strcmp(top[m][q].name, all[i].name);
                if (!taken && (best < 0 || (m ? all[i].gb > all[best].gb : all[i].cpu > all[best].cpu))) best = i;
            }
            if (best >= 0) top[m][k] = all[best];
        }
    }
    const int memory = time(NULL) / 8 % 2;
    const double most = memory ? top[1][0].gb : top[0][0].cpu;
    face_eaters(c, top[memory], memory, fmax(memory ? 1 : 10, most));          /* the biggest eater fills its row */
}

/* three aquariums: the water is what is in use, a fish swims in it, a boat rides on top */
static void face_tanks(g15canvas *c, const double used[3], const double all[3], const double limit[3]) {     /* GB; all 0 = unknown */
    static const char *const name[3] = {"RAM", "VRAM", "DISK"};
    const double t = clock_s();
    for (int i = 0; i < 3; i++) {
        const int x = 1 + i * 54, w = 50, bottom = 21;
        const double k = all[i] > 0 ? fmax(0, fmin(1, used[i] / all[i])) : 0, level = bottom - 1 - k * 15;
        char s[24];
        block(c, x, 4, 1, bottom - 3); block(c, x + w - 1, 4, 1, bottom - 3); block(c, x, bottom, w, 1);
        if (all[i] > 0) {
            for (int q = 1; q < w - 1; q++) {
                const int top = (int)lround(level + sin(q * 0.35 + t * 2 + i) * 0.8);
                for (int y = top < 4 ? 4 : top; y < bottom; y++) if (y == top || (q + y) % 2 == 0) px(c, x + q, y, 1);
            }
            const double bx = x + 14 + i * 6 + sin(t * 0.3 + i) * 5, by = level + sin(t * 2 + i) * 0.6;     /* the boat */
            POLY(c, bx - 5, by - 2, bx + 5, by - 2, bx + 3, by + 1, bx - 3, by + 1); POLY(c, bx, by - 7, bx + 4, by - 3, bx, by - 3);
            if (k > 0.45) {                                                                                   /* the fish, in clear water */
                const double fx = x + 25 + sin(t * 0.5 + i * 2) * 15, fy = bottom - 4, dir = cos(t * 0.5 + i * 2) < 0 ? -1 : 1;
                ellipse(c, fx, fy, 7, 3.6, 0, 0); ellipse(c, fx, fy, 3.5, 1.9, 0, 1); POLY(c, fx - dir * 3, fy, fx - dir * 6, fy - 2.5, fx - dir * 6, fy + 2.5);
            }
        }
        if (all[i] > 0) snprintf(s, sizeof(s), "%s %d%%", name[i], (int)lround(k * 100)); else snprintf(s, sizeof(s), "%s --", name[i]);
        words(c, s, G15_TEXT_SMALL, x + w / 2, 23, 1);
        if (all[i] > 0) { snprintf(s, sizeof(s), "%.0fG FREE", all[i] - used[i]); words(c, s, measure_builtin_text_width(s, G15_TEXT_MED) <= w ? G15_TEXT_MED : G15_TEXT_SMALL, x + w / 2, 30, 1); }
        if (all[i] > 0 && k * 100 >= limit[i]) solid(c, x, 29, w, 8);
    }
}
static void tanks_now(g15canvas *c) {
    const double GB = 1073741824.0;
    long ram, ram_all; unsigned long long v, v_all; struct statvfs d;
    get_ram_kb(&ram, &ram_all); get_vram_bytes(&v, &v_all);
    const int ok = !statvfs("/", &d);
    const double used[3] = {ram / 1048576.0, v / GB, ok ? (d.f_blocks - d.f_bavail) * (double)d.f_frsize / GB : 0};
    const double all[3] = {ram_all / 1048576.0, v_all / GB, ok ? d.f_blocks * (double)d.f_frsize / GB : 0}, limit[3] = {92, 95, 92};
    face_tanks(c, used, all, limit);
}

/* the city: every processor thread is a house, the harder it works the taller it stands; a plane flies over it */
#define CORES 64
static void cloud(g15canvas *c, double x, double y) { ellipse(c, x - 4, y + 1, 4, 2.6, 0, 1); ellipse(c, x + 4, y + 1, 4, 2.4, 0, 1); ellipse(c, x, y - 1, 4.5, 3.4, 0, 1); }
/* the processor's weather: calm = sun (at night the moon), busy = clouds, hard at work = a thunderstorm */
static void sky(g15canvas *c, double load, int hour, double t) {
    if (load >= 70) {
        cloud(c, 72, 4); cloud(c, 81, 4); cloud(c, 90, 4);
        for (int i = 0; i < 7; i++) { double y = 8 + fmod(t * 14 + i * 2.7, 5); LINE(c, 1, 67 + i * 5, y, 66 + i * 5, y + 1.5); }
        if (fmod(t, 2) < 0.4) { stroke(c, 105, 1, 101, 7, 1.6, 1); stroke(c, 101, 7, 106, 7, 1.6, 1); stroke(c, 106, 7, 102, 13, 1.6, 1); }
    } else if (load >= 30) {
        for (int i = 0; i < 3; i++) cloud(c, 58 + fmod(t * (1 + load / 20) + i * 21, 63), 4 + i % 2 * 4);
    } else if (hour >= 22 || hour < 6) {
        ellipse(c, 81, 6, 5, 5, 0, 1); ellipse(c, 84, 4, 4.4, 4.4, 0, 0); px(c, 64, 3, 1); px(c, 98, 9, 1); px(c, 108, 2, 1);
    } else {
        ellipse(c, 81, 6, 3.4, 3.4, 0, 1);
        for (int i = 0; i < 8; i++) { double a = i * M_PI / 4 + t * 0.3; LINE(c, 1, 81 + cos(a) * 5, 6 + sin(a) * 5, 81 + cos(a) * 7, 6 + sin(a) * 7); }
    }
}
static void face_city(g15canvas *c, const double *load, int n, double whole, int temp, int hour) {
    const double t = clock_s();
    const int w = 156 / (n < 1 ? 1 : n), left = (160 - w * n) / 2;
    for (int i = 0; i < n; i++) {
        const int x = left + i * w, h = 3 + (int)lround(fmax(0, fmin(100, load[i])) * 0.17), wide = w > 3 ? w - 1 : w;
        block(c, x, 36 - h, wide, h);
        for (int y = 36 - h + 2; y < 35; y += 3) for (int q = 1; q < wide - 1; q += 2) if ((q * 7 + y * 5 + i * 3) % 4) px(c, x + q, y, 0);     /* lit windows */
        if (load[i] >= 90 && fmod(t, 1) < 0.5) block(c, x + wide / 2, 36 - h - 2, 1, 2);      /* a warning light on the roof */
    }
    block(c, 0, 36, 160, 1);
    char s[32];
    snprintf(s, sizeof(s), "CPU %d%%", (int)lround(whole)); words(c, s, G15_TEXT_MED, 1, 0, 0);
    if (temp >= 0) { snprintf(s, sizeof(s), "%d\xB0", temp); words(c, s, G15_TEXT_MED, 159, 0, 2); }
    sky(c, whole, hour, t);
}
static int cores_read(double *load) {
    static unsigned long long was[CORES][2];
    FILE *f = fopen("/proc/stat", "r");
    char line[256]; int k = 0;
    if (!f) return 0;
    while (fgets(line, sizeof(line), f) && k < CORES) {
        unsigned long long u, ni, sy, id, io, ir, so, st;
        if (strncmp(line, "cpu", 3) || line[3] == ' ' || sscanf(line, "cpu%*d %llu %llu %llu %llu %llu %llu %llu %llu", &u, &ni, &sy, &id, &io, &ir, &so, &st) != 8) continue;
        const unsigned long long idle = id + io, sum = u + ni + sy + idle + ir + so + st;
        if (sum > was[k][1] && idle >= was[k][0]) load[k] = 100 - 100.0 * (idle - was[k][0]) / (sum - was[k][1]);
        was[k][0] = idle; was[k][1] = sum; k++;
    }
    fclose(f);
    return k;
}
static void city_now(g15canvas *c) {
    static double load[CORES], at;
    static int n;
    if (!at) { cores_read(load); usleep(100000); }                            /* the first look needs two readings */
    if (!at || clock_s() - at >= 1) { n = cores_read(load); at = clock_s(); }
    const time_t now = time(NULL);
    face_city(c, load, n, g_cpu_pct, get_cpu_temp_c(), localtime(&now)->tm_hour);
}

/* ---- L1: the captain. One number, key * 10 + face: what matters most right now ---- */
static double g_busy;                       /* the harder working of CPU and GPU, smoothed over some ten seconds */
static time_t g_playing_at;                 /* when a player was last seen playing (mono_now) */
static int snail_read(void) {
    char path[256];
    snprintf(path, sizeof(path), "%.*ssnail", (int)(strlen(faces_path()) - 5), faces_path());
    FILE *in = fopen(path, "r");
    int v = 0;
    if (in && fscanf(in, "%d", &v) != 1) v = 0;
    if (in) fclose(in);
    return v >= 0 && v < SNAIL_COUNT ? v : 0;
}
static int captain_pick(int fault, const status_t *s, int playing, double busy, long now) {
    if (fault || s->waiting > 0 || dog_mood(s, now) == DOG_DONE) return 53;                   /* the dog has something to say */
    if (s->next_at > 0 && s->next_at - now <= 600 && s->next_at - now > -120) return 54;      /* the snail: ten minutes to go */
    if (playing) return 27;
    return busy >= 70 ? 44 : 33;                                                              /* who eats the PC; else the Airbus clock */
}
/* a problem calls the dog for two minutes, then 20 s every ten: a full disk can last for days. Gone for ten minutes, it counts as new. */
static int fault_calls(int which, time_t now) {
    static time_t since[7], last[7];                     /* the six gauges and the drive, as worst() numbers them */
    if (which < 0) return 0;
    if (!since[which] || now - last[which] > 600) since[which] = now;
    last[which] = now;
    return now - since[which] < 120 || (now - since[which]) % 600 < 20;
}
static int captain(void) {                  /* holds a picture for 8 s, only the dog may interrupt */
    static int shown;
    static time_t since;
    const time_t now = mono_now();
    status_t s = *status_now();
    if (snail_read() != 1) s.next_at = 0;                                   /* he walks to something else: no call before a job */
    const int pick = captain_pick(fault_calls(worst(gauges_now(), get_disk_percent("/")), now), &s, g_playing_at && now - g_playing_at < 12, g_busy, (long)time(NULL));
    if (pick != shown && (!shown || pick == 53 || now - since >= 8)) { shown = pick; since = now; }
    return shown;
}
/* the tour: every ready-made screen in turn, 10 s each */
static int tour(long now) {
    int all = 0;
    for (int i = 0; i < 4; i++) all += FACE_COUNT[i] - 1;
    int at = (int)(now / 10 % all);
    for (int i = 0; ; at -= FACE_COUNT[i++] - 1) if (at < FACE_COUNT[i] - 1) return (i + 2) * 10 + at + 1;
}

static int lively(int screen, int face) { return (screen == 5 && face) || (screen == 4 && face >= 3 && face <= 6); }     /* moves by itself */
static int player(int screen, int face) { return screen == 2 && (face == 7 || face == 8); }      /* shows the song, not the sound */

static void hamster_now(g15canvas *c) {
    unsigned long long used, total;
    get_vram_bytes(&used, &total);
    int t = gpu_temp_c(1); if (t < 0) t = gpu_temp_c(0);
    face_hamster(c, get_gpu_percent(), used / 1073741824.0, total / 1073741824.0, t);
}

/* a fault and a waiting chat take turns, 4 s each: a full drive can last for days and must not silence the chats */
static int dog_growls(const status_t *s, long now) { return !(s->waiting > 0 && now / 4 % 2); }
static void dog_now(g15canvas *c) {
    const gauge_t *g = gauges_now();
    const status_t *s = status_now();
    const int found = worst(g, get_disk_percent("/")), w = dog_growls(s, (long)time(NULL)) ? found : -1;
    struct statvfs v;
    const long free_gb = statvfs("/", &v) ? -1 : (long)(v.f_bavail * (double)v.f_frsize / 1073741824.0);
    char value[24] = "";
    if (w == 6) snprintf(value, sizeof(value), "%ldG FREE", free_gb);
    else if (w >= 0) snprintf(value, sizeof(value), "%d%s", (int)lround(g[w].v), g[w].unit);
    face_dog(c, s, fault_words(g, w), value, free_gb, g);
}

static void snail_now(g15canvas *c, int pick) {
    static const char *const name[SNAIL_COUNT] = {"", "", "CPU TEMPERATURE", "CPU LOAD", "RAM IN USE", "GPU TEMPERATURE", "GPU LOAD", "VRAM IN USE", "DISK IN USE"};
    status_t s = *status_now();
    if (pick != 1) s.next_at = 0;
    if (pick < 2) { face_snail(c, &s, NULL, ""); return; }
    gauge_t g = {"", "%", get_disk_percent("/"), 92, ""};
    if (pick < 8) g = gauges_now()[pick - 2];
    if (g.limit > 100 && !strcmp(g.unit, "%")) g.limit = 100;              /* a load never warns: its way ends at 100 */
    face_snail(c, &s, &g, name[pick]);
}

static void draw_face(g15canvas *c, int screen, int face) {
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    switch (screen * 10 + face) {
        case 21: face_mirror(c); break;
        case 22: face_needles(c); break;
        case 23: face_needles3(c); break;
        case 24: face_deck(c); break;
        case 25: face_speakers(c); break;
        case 26: face_peaks(c); break;
        case 27: face_song(c); break;
        case 28: face_tape(c); break;
        case 29: { visualizer_t bars = {16, 2, 134, 35}; draw_visualizer_element(c, &bars); break; }
        case 31: face_big_clock(c, t); break;
        case 32: face_watch(c, t); break;
        case 33: face_airbus_clock(c, t); break;
        case 34: draw_clock_screen(c); break;
        case 41: draw_home(c); break;
        case 42: face_cockpit(c); break;
        case 43: heat_now(c); break;
        case 44: eaters_now(c); break;
        case 45: tanks_now(c); break;
        case 46: city_now(c); break;
        case 47: draw_stats_screen(c); break;
        case 51: face_wheels(c, gauges_now()); break;
        case 52: hamster_now(c); break;
        case 53: dog_now(c); break;
        case 54: snail_now(c, snail_read()); break;
    }
}
