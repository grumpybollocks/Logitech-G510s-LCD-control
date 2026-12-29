/* The built-in faces of L2-L5 (2026-12-29): every one draws, with ordinary, missing and absurd data, and no two are alike;
   the faces file is only trusted when it is whole. Never touches the real LCD, the live service or your files. */
#define main lcd_main
#include "../src/g510_lcd_stats.c"
#undef main
#ifndef TEST_SCRATCH
#error "build with -DTEST_SCRATCH=\"/some/dir\" (tests/run-tests.sh does)"
#endif

static int fails = 0, passes = 0;
#define CHECK(cond, ...) do { if (cond) { printf("PASS "); passes++; } else { printf("FAIL "); fails++; } \
                              printf(__VA_ARGS__); printf("\n"); } while (0)

static int lit(g15canvas *c) {
    int n = 0;
    for (int y = 0; y < G15_LCD_HEIGHT; y++) for (int x = 0; x < G15_LCD_WIDTH; x++) n += g15r_getPixel(c, x, y) != 0;
    return n;
}
static void state(const char *text, int a, int b, int c, int d) {
    FILE *f = fopen(faces_path(), "w");
    if (f) { fputs(text, f); fclose(f); }
    int v[4]; faces_read(v);
    CHECK(v[0] == a && v[1] == b && v[2] == c && v[3] == d, "faces file \"%s\" -> %d %d %d %d", text, v[0], v[1], v[2], v[3]);
}

int main(int argc, char **argv) {
    char dir[256];
    setenv("HOME", TEST_SCRATCH, 1); setenv("XDG_RUNTIME_DIR", TEST_SCRATCH, 1);
    snprintf(dir, sizeof(dir), "%s/.local/share/g510-lcd", TEST_SCRATCH); mkdir_p(dir);
    unlink(faces_path());
    int v[4]; faces_read(v);
    CHECK(!v[0] && !v[1] && !v[2] && !v[3], "no faces file: your own screens");
    state("1 2 3 0", 1, 2, 3, 0); state("1 2", 0, 0, 0, 0); state("9 -1 3 1", 0, 0, 3, 1); state("junk", 0, 0, 0, 0);

    static const char *songs[][3] = {{"Midnight City", "M83", "1:40/4:04"}, {"", "", ""}, {"A live stream with quite a long name that needs two lines", "Somebody", "LIVE"},
                                     {"Oneverylongwordwithoutanyspaceinsideitthatisfarwiderthanthescr", "x", "9999:59/9999:59"}};
    static unsigned char seen[16][G15_BUFFER_LEN];
    int n = 0, ok = 1, alike = 0;
    g15canvas c G15_CANVAS_AUTO = {0};
    g15r_initCanvas(&c);
    for (int s = 0; s < 4; s++) {
        snprintf(g_media_title, sizeof(g_media_title), "%s", songs[s][0]); snprintf(g_media_artist, sizeof(g_media_artist), "%s", songs[s][1]);
        snprintf(g_media_elapsed, sizeof(g_media_elapsed), "%s", songs[s][2]);
        for (int i = 0; i < FACE_HIST; i++) {
            g_cpu_pct = s == 1 ? 0 : 50 + 45 * sin(i / 9.0) * sin(i / 23.0); g_net_down_kbps = s == 1 ? 0 : 2000 * fabs(sin(i / 17.0)) * (s == 3 ? 1e6 : 1); g_net_up_kbps = g_net_down_kbps / 3;
            face_history_tick(1);
        }
        for (int i = 0; i < VIZ_NUM_BARS; i++) g_viz_bars[i] = s == 1 ? 0 : (s == 3 ? 99 : 0.045 * exp(-i / 12.0));
        for (int screen = 2; screen <= 5; screen++)
            for (int face = 1; face < FACE_COUNT[screen - 2]; face++) {
                g15r_clearScreen(&c, G15_COLOR_WHITE);
                draw_face(&c, screen, face);
                if (lit(&c) < 20) { ok = 0; printf("     L%d face %d, data %d: nearly empty\n", screen, face, s); }
                if (s == 0) {
                    for (int k = 0; k < n; k++) alike += !memcmp(seen[k], c.buffer, G15_BUFFER_LEN);
                    memcpy(seen[n++], c.buffer, G15_BUFFER_LEN);
                }
                if (argc > 1) { char p[300]; snprintf(p, sizeof(p), "%s/%d-%d-%d.ppm", argv[1], s, screen, face); write_ppm(&c, p); }
            }
    }
    CHECK(ok, "every face draws something with ordinary, missing and absurd data");
    CHECK(n == 9 && !alike, "%d faces, no two alike", n);
    g_cpu_pct = 11; face_history_tick(1); g_cpu_pct = 77; face_history_tick(2);
    CHECK(g_hist_cpu[FACE_HIST - 1] == 77 && g_hist_cpu[FACE_HIST - 2] == 77 && g_hist_cpu[FACE_HIST - 3] == 11, "2 s between two calls = 2 columns");
    face_history_tick(1000000); CHECK(g_hist_cpu[0] == 77, "after a long sleep of the PC: full width, no endless loop");
    printf("\nfaces: %d passed, %d failed\n", passes, fails);
    return fails ? 1 : 0;
}
