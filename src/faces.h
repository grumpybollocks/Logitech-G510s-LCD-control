/* The built-in faces behind L2-L5 (press the key again): L2 sound, L3 time, L4 the PC, L5 music.
   Included by g510_lcd_stats.c after its sensors, text helpers and the visualizer. */
#include "faces_state.h"

#define FACE_HIST 156                       /* one column a second */
static double g_hist_cpu[FACE_HIST], g_hist_down[FACE_HIST], g_hist_up[FACE_HIST];

static void face_history_tick(long seconds) {   /* one column for every second since the last call: the stats screen calls every 2 s */
    if (seconds > FACE_HIST) seconds = FACE_HIST;
    while (seconds-- > 0) {
    for (int i = 1; i < FACE_HIST; i++) {
        g_hist_cpu[i - 1] = g_hist_cpu[i]; g_hist_down[i - 1] = g_hist_down[i]; g_hist_up[i - 1] = g_hist_up[i];
    }
    g_hist_cpu[FACE_HIST - 1] = g_cpu_pct; g_hist_down[FACE_HIST - 1] = g_net_down_kbps; g_hist_up[FACE_HIST - 1] = g_net_up_kbps;
    }
}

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
    const int w = 24, h = 34, y = 1, d[4] = {t->tm_hour / 10, t->tm_hour % 10, t->tm_min / 10, t->tm_min % 10}, xs[4] = {8, 38, 78, 108};
    for (int i = 0; i < 4; i++) big_digit(c, d[i], xs[i], y, w, h, 5);
    block(c, 68, 10, 4, 4); block(c, 68, 23, 4, 4);
    char s[8];
    snprintf(s, sizeof(s), "%02d", t->tm_mday); words(c, s, G15_TEXT_LARGE, 150, 3, 1);
    strftime(s, sizeof(s), "%b", t); words(c, s, G15_TEXT_MED, 150, 15, 1);
    strftime(s, sizeof(s), "%a", t); words(c, s, G15_TEXT_MED, 150, 27, 1);
    for (int i = 0; i < 60; i++) block(c, 8 + i * 124 / 60, i <= t->tm_sec ? 39 : 41, 1, i <= t->tm_sec ? 3 : 1);   /* the seconds */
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
    words(c, name, G15_TEXT_MED, cx, cy + 5, 1);
}

static void face_dials(g15canvas *c) {
    int cpu = get_cpu_temp_c(), gpu = gpu_temp_c(1);
    if (gpu < 0) gpu = gpu_temp_c(0);
    char s[24];
    snprintf(s, sizeof(s), cpu < 0 ? "CPU --" : "CPU %d\xB0", cpu); meter(c, 38, 31, 29, cpu < 0 ? -1 : (cpu - 20) / 80.0, s);
    snprintf(s, sizeof(s), gpu < 0 ? "GPU --" : "GPU %d\xB0", gpu); meter(c, 121, 31, 29, gpu < 0 ? -1 : (gpu - 20) / 80.0, s);
}

static void face_graph(g15canvas *c) {
    char s[32];
    int t = get_cpu_temp_c();
    snprintf(s, sizeof(s), "CPU %d%%", (int)(g_cpu_pct + 0.5)); words(c, s, G15_TEXT_MED, 2, 1, 0);
    if (t >= 0) { snprintf(s, sizeof(s), "%d\xB0", t); words(c, s, G15_TEXT_MED, 158, 1, 2); }
    words(c, "2.5 min", G15_TEXT_SMALL, 80, 2, 1);
    int last = -1;
    for (int i = 0; i < FACE_HIST; i++) {
        int y = 42 - (int)(g_hist_cpu[i] * 31 / 100 + 0.5);
        for (int k = y; k <= 42; k++) if (k == y || (i + k) % 3 == 0) px(c, 2 + i, k, 1);        /* the line, and a light shade below */
        if (last >= 0) for (int k = last < y ? last : y; k <= (last < y ? y : last); k++) px(c, 2 + i, k, 1);
        last = y;
    }
}

static void face_network(g15canvas *c) {
    double top = 64;                        /* KB/s: below that the line would only show noise */
    for (int i = 0; i < FACE_HIST; i++) { if (g_hist_down[i] > top) top = g_hist_down[i]; if (g_hist_up[i] > top) top = g_hist_up[i]; }
    char v[16], s[32];
    format_kbps(g_net_down_kbps, v, sizeof(v)); snprintf(s, sizeof(s), "down %s", v); words(c, s, G15_TEXT_MED, 2, 0, 0);
    format_kbps(g_net_up_kbps, v, sizeof(v)); snprintf(s, sizeof(s), "up %s", v); words(c, s, G15_TEXT_MED, 158, 0, 2);
    for (int i = 0; i < FACE_HIST; i++) {
        px(c, 2 + i, 26, 1);
        block(c, 2 + i, 26 - (int)lround(g_hist_down[i] / top * 16), 1, (int)lround(g_hist_down[i] / top * 16));
        for (int k = 1; k <= (int)lround(g_hist_up[i] / top * 16); k++) if ((i + k) % 2 == 0) px(c, 2 + i, 26 + k, 1);
    }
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
    meter(c, 38, 31, 29, bass, "BASS"); meter(c, 121, 31, 29, high, "TREBLE");
}

/* ---- L5: music ---- */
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
    line_of(c, a, G15_TEXT_LARGE, cut && cut < strlen(g_media_title) ? 1 : 6, 156);
    if (cut && cut < strlen(g_media_title)) line_of(c, g_media_title + cut + 1, G15_TEXT_LARGE, 11, 156);
    line_of(c, g_media_artist, G15_TEXT_MED, 21, 156);
    double p = song_part();
    if (p >= 0) {
        block(c, 4, 32, 152, 1); block(c, 4, 31, (int)(152 * p), 3); block(c, 3 + (int)(150 * p), 30, 3, 5);
    }
    char t[40], *slash;
    snprintf(t, sizeof(t), "%s", g_media_elapsed);
    if ((slash = strchr(t, '/'))) { *slash = 0; words(c, slash + 1, G15_TEXT_SMALL, 157, 36, 2); }
    words(c, t, G15_TEXT_SMALL, 3, 36, 0);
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
    snprintf(s, sizeof(s) - 2, "%s", g_media_artist); truncate_builtin_text(s, G15_TEXT_SMALL, 86); words(c, s, G15_TEXT_SMALL, 72, 23, 0);
    words(c, g_media_elapsed, G15_TEXT_MED, 72, 34, 0);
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
    static double last, way;
    static long second = -1;
    static int ct = -1, gt = -1;
    static double gl;
    double now = clock_s(), dt = now - last;
    if (dt > 5) { memset(&cpu, 0, sizeof(cpu)); memset(&gpu, 0, sizeof(gpu)); second = -1; }            /* another screen was shown, or the PC slept */
    if (dt > 0.3 || dt < 0) dt = 0.05;
    last = now;
    if ((long)now != second) {                                                                          /* the sensors once a second, the picture 20 times */
        second = (long)now;
        ct = get_cpu_temp_c(); gt = gpu_temp_c(1); if (gt < 0) gt = gpu_temp_c(0);
        gl = get_gpu_percent();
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
    /* the approach: the runway comes nearer as fast as the PC works */
    way = fmod(way + dt * (0.4 + (g_cpu_pct + (gl < 0 ? 0 : gl)) / 60), 2);
    for (int y = 18; y < 43; y++) {
        double near = (y - 17) / 25.0;
        int half = 1 + (int)lround(near * 20), wide = (int)lround(near * 2);
        px(c, 79 - half, y, 1); px(c, 79 + half, y, 1);
        if (near > 0.15 && fmod(1.6 / near + way, 2) < 1) block(c, 79 - wide / 2, y, 1 + wide / 2 * 2, 1);
    }
    /* its glide lights, left CPU, right GPU: all four empty = cool, each full one = nearer to too hot, four = too hot */
    const int margin[2] = {ct < 0 ? 99 : 95 - ct, gt < 0 ? 99 : 105 - gt};
    for (int e = 0; e < 2; e++) {
        int full = margin[e] <= 0 ? 4 : margin[e] < 10 ? 3 : margin[e] < 20 ? 2 : margin[e] < 35 ? 1 : 0;
        for (int k = 0; k < 4; k++) {
            int x = e ? 100 - k * 4 : 56 + k * 4;                                                       /* they fill from the altimeter inwards */
            block(c, x, 19, 3, 3);
            if (k >= full) px(c, x + 1, 20, 0);
        }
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

static void draw_face(g15canvas *c, int screen, int face) {
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    switch (screen * 10 + face) {
        case 21: face_mirror(c); break;
        case 22: face_needles(c); break;
        case 31: face_big_clock(c, t); break;
        case 32: face_watch(c, t); break;
        case 33: face_airbus_clock(c, t); break;
        case 41: face_dials(c); break;
        case 42: face_graph(c); break;
        case 43: face_network(c); break;
        case 44: face_cockpit(c); break;
        case 51: face_song(c); break;
        case 52: face_tape(c); break;
    }
}
