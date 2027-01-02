/* The built-in faces of L2-L5 (2026-12-29): every one draws, with ordinary, missing and absurd data, and no two are alike;
   the faces file is only trusted when it is whole. Never touches the real LCD, the live service or your files. */
#define main lcd_main
#include "../src/g510_lcd_stats.c"
#undef main
#include <utime.h>
#ifndef TEST_SCRATCH
#error "build with -DTEST_SCRATCH=\"/some/dir\" (tests/run-tests.sh does)"
#endif

static int fails = 0, passes = 0;
static const gauge_t calm6[6] = {{"CPU", "", 50, 95, ""}, {"LOAD", "%", 20, 101, ""}, {"RAM", "%", 30, 92, ""}, {"GPU", "", 40, 105, ""}, {"LOAD", "%", 5, 101, ""}, {"VRAM", "%", 10, 95, ""}};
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

static status_t status(const char *text, int age) {
    char p[300]; snprintf(p, sizeof(p), "%s/g510-lcd/status", TEST_SCRATCH);
    FILE *f = fopen(p, "w");
    if (f) { fputs(text, f); fclose(f); }
    struct utimbuf u = {time(NULL) - age, time(NULL) - age}; utime(p, &u);
    status_t s; status_read(&s); return s;
}
static void status_tests(void) {
    char dir[300]; snprintf(dir, sizeof(dir), "%s/g510-lcd", TEST_SCRATCH); mkdir_p(dir);
    strcat(dir, "/status"); unlink(dir);
    status_t s; status_read(&s);
    CHECK(!s.ok && dog_mood(&s, 1000) == DOG_NO_DATA, "no status file: no data");
    s = status("chats_working=2\nchats_waiting=1\nwaiting_name=a/long example chat\ndone_name=render\ndone_at=990\nnext_name=night backup\nnext_at=5000\nnew_key=1\n", 0);
    CHECK(s.ok && s.working == 2 && s.waiting == 1 && s.done_at == 990 && s.next_at == 5000 && !strcmp(s.waiting_name, "A/LONG EXAMP")
          && !strcmp(s.done_name, "RENDER") && !strcmp(s.next_name, "NIGHT BACKUP"), "status file read, names cut at 12 and upper case (%s)", s.waiting_name);
    CHECK(dog_mood(&s, 1000) == DOG_BARKS, "waiting goes before done and working");
    s.waiting = 0; CHECK(dog_mood(&s, 1000) == DOG_DONE, "then a job just done");
    CHECK(dog_mood(&s, 1109) == DOG_DONE && dog_mood(&s, 1110) == DOG_WORKS, "two minutes after done: working");
    s.working = 0; CHECK(dog_mood(&s, 1110) == DOG_SLEEPS, "then all quiet");
    s = status("chats_waiting=1\n", 121);
    CHECK(!s.ok && !s.waiting, "older than 120 s: as if missing");
    char big[600] = "waiting_name=";
    memset(big + 13, 'x', 500); strcpy(big + 513, "\nchats_working=3\n");
    s = status(big, 0);
    CHECK(s.ok && !s.waiting_name[0] && s.working == 3, "a line of 500 characters is ignored whole, the next one counts");
    s = status("chats_waiting=many\nchats_working=2x\nnext_at=99999999999999999999\ndone_at=-5\n=\nnext_name\n", 0);
    CHECK(s.ok && !s.waiting && !s.working && !s.next_at && !s.done_at && !s.next_name[0], "values that are not numbers are not taken");
}

int main(int argc, char **argv) {
    char dir[256];
    setenv("HOME", TEST_SCRATCH, 1); setenv("XDG_RUNTIME_DIR", TEST_SCRATCH, 1);
    snprintf(dir, sizeof(dir), "%s/.local/share/g510-lcd", TEST_SCRATCH); mkdir_p(dir);
    status_tests();
    /* L1, the captain: trouble and waiting chats first, then the event, the song, a busy PC, else the clock */
    {
        status_t n = {.ok = 1}, w = n, e = n, d = n; w.waiting = 1; e.next_at = 1600; d.done_at = 950;
        CHECK(captain_pick(1, &n, 1, 99, 1000) == 53 && captain_pick(0, &w, 1, 99, 1000) == 53 && captain_pick(0, &d, 1, 99, 1000) == 53, "captain: a fault, a waiting chat and a done job call the dog");
        CHECK(captain_pick(0, &e, 1, 99, 1000) == 54 && captain_pick(0, &e, 1, 99, 999) == 27 && captain_pick(0, &e, 0, 0, 1719) == 54 && captain_pick(0, &e, 0, 0, 1720) == 33, "captain: the snail from ten minutes before an event to two after");
        CHECK(captain_pick(0, &n, 1, 99, 1000) == 27 && captain_pick(0, &n, 0, 70, 1000) == 44 && captain_pick(0, &n, 0, 69, 1000) == 33, "captain: song, then who eats the PC, else the clock");
        int calls[4] = {0};
        for (time_t k = 5000; k < 5000 + 3600; k++) calls[k < 5120 ? 0 : 1] += fault_calls(6, k);
        calls[2] = fault_calls(0, 8600); calls[3] = fault_calls(6, 8600 + 700) + fault_calls(6, 8600 + 800);
        CHECK(calls[0] == 120 && calls[1] == 100 && calls[2] && calls[3] == 2 && !fault_calls(-1, 9000), "captain: a lasting fault calls for 2 min, then 20 s in ten; a new or returned one at once (%d, %d)", calls[0], calls[1]);
        static char cmds[][60] = {"/home/a/.local/share/claude/versions/2.1.358", "claude bg-spare --x /tmp/y", "", "/opt/7/8"};
        static const char *const names[] = {"claude", "claude", "2.1.358", "opt"}; int wrong = 0; char got[16];
        for (int k = 0; k < 4; k++) { program_name(got, sizeof(got), "2.1.358", cmds[k]); wrong += strcmp(got, names[k]) != 0; }
        program_name(got, sizeof(got), "brave", cmds[1]); CHECK(!wrong && !strcmp(got, "brave"), "who eats: a version number becomes the program's name");
        struct statvfs drive; const double told = get_disk_percent("/"); statvfs("/", &drive);
        CHECK(fabs(told - 100.0 * (drive.f_blocks - drive.f_bavail) / drive.f_blocks) < 0.1, "every screen counts the drive as the aquarium does");
        int seen[100] = {0}, kinds = 0, want = 0;
        for (long k = 0; k < 10000; k += 10) seen[tour(k)] = 1;
        for (int k = 2; k <= 5; k++) for (int q = 1; q < FACE_COUNT[k - 2]; q++) { want++; kinds += seen[k * 10 + q]; seen[k * 10 + q] = 0; }
        int odd = 0; for (int k = 0; k < 100; k++) odd += seen[k];
        CHECK(kinds == want && !odd, "tour: every screen comes by, and none that does not exist (%d of %d, %d)", kinds, want, odd);
        static eater_t all[512]; char me[16] = ""; FILE *f = fopen("/proc/self/comm", "r"); if (f) { if (fscanf(f, "%15s", me) != 1) me[0] = 0; fclose(f); }
        eaters_read(all, 512);
        for (double end = clock_s() + 0.3; clock_s() < end;) ;                                 /* eat a whole thread */
        int k = eaters_read(all, 512), at = -1; double sum = 0;
        for (int i = 0; i < k; i++) { sum += all[i].cpu; if (!strcmp(all[i].name, me)) at = i; }
        const double share = 100.0 / sysconf(_SC_NPROCESSORS_ONLN);
        CHECK(at >= 0 && all[at].cpu > share * 0.4 && all[at].cpu < share * 1.6 && all[at].gb > 0 && sum < 130, "who eats: finds this very test with about one thread (%.1f%% of %.1f%%)", at < 0 ? -1 : all[at].cpu, share);
    }
    unlink(faces_path());
    int v[4]; faces_read(v);
    CHECK(!v[0] && !v[1] && !v[2] && !v[3], "no faces file: your own screens");
    state("1 2 3 0", 1, 2, 3, 0); state("1 2", 0, 0, 0, 0); state("10 -1 4 1", 0, 0, 4, 1); state("junk", 0, 0, 0, 0);

    static const char *songs[][3] = {{"Midnight City", "M83", "1:40/4:04"}, {"", "", ""}, {"A live stream with quite a long name that needs two lines", "Somebody", "LIVE"},
                                     {"Oneverylongwordwithoutanyspaceinsideitthatisfarwiderthanthescr", "x", "9999:59/9999:59"}};
    static unsigned char seen[32][G15_BUFFER_LEN];
    int n = 0, ok = 1, alike = 0;
    g15canvas c G15_CANVAS_AUTO = {0};
    g15r_initCanvas(&c);
    for (int s = 0; s < 4; s++) {
        snprintf(g_media_title, sizeof(g_media_title), "%s", songs[s][0]); snprintf(g_media_artist, sizeof(g_media_artist), "%s", songs[s][1]);
        snprintf(g_media_elapsed, sizeof(g_media_elapsed), "%s", songs[s][2]);
        g_cpu_pct = s == 1 ? 0 : 55;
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
    CHECK(n == 24 && !alike, "%d faces, no two alike", n);
    /* the Airbus: the reel arrives, never overshoots, and shows the right figure; extremes draw */
    servo_t v0 = {0}; servo(&v0, 50, 0.05, 7); double before = 50; int smooth = 1;
    for (int i = 0; i < 80; i++) { double q = servo(&v0, 60, 0.05, 7); if (q < before - 1e-9 || q > 60 + 1e-9) smooth = 0; before = q; }
    CHECK(smooth && before > 59.99, "servo: up to 60 without going past it");
    g15canvas d G15_CANVAS_AUTO = {0}; g15r_initCanvas(&d);
    g15r_clearScreen(&c, G15_COLOR_WHITE); reels(&c, 64, 31, 21, 10, 17, 3); wipe(&c, 0, 0, 160, 11); wipe(&c, 0, 32, 160, 11);
    g15r_clearScreen(&d, G15_COLOR_WHITE); big_digit(&d, 6, 9, 13, 10, 17, 3); big_digit(&d, 4, 21, 13, 10, 17, 3);
    CHECK(!memcmp(c.buffer, d.buffer, G15_BUFFER_LEN), "a reel at rest on 64 shows 64");
    static altimeter_t x1; int full = 1;
    static const int temps[] = {-1, 0, 5, 9, 10, 99, 100, 119, 60};
    for (int i = 0; i < 9; i++) for (int k = 0; k < 20; k++) { g15r_clearScreen(&c, G15_COLOR_WHITE); altimeter(&c, &x1, 104, "GPU", temps[i], i % 2 ? 100 : -1, 95, 0.05); if (lit(&c) < 20) full = 0; }
    CHECK(full && g_clip_top == 0 && g_clip_bottom == G15_LCD_HEIGHT, "altimeter: no reading, one, two and three figures");
    /* a low seat hides the lowest rows: the load is told between the altimeters at the top, the clock's scale stands above it */
    static g15canvas low[2]; int told = 0, hidden = 0;
    for (int i = 0; i < 2; i++) {
        g15r_initCanvas(&low[i]); g_cpu_pct = i ? 83 : 38;
        for (int k = 0; k < 3; k++) { g15r_clearScreen(&low[i], G15_COLOR_WHITE); draw_face(&low[i], 4, 2); }
    }
    for (int y = 0; y < 43; y++) for (int x = 4; x < 76; x++) if (!g15r_getPixel(&low[0], x, y) != !g15r_getPixel(&low[1], x, y)) { if (y < 8 && x > 55) told++; if (y > 36 && x < 40) hidden++; }
    CHECK(told > 5 && !hidden, "cockpit: the load stands in the top rows, none of it in the lowest");
    /* between the altimeters stand numbers: clear of their labels, nothing below row 36, and no network figure */
    int under = 0, moved = 0; g15canvas net[2];
    for (int i = 0; i < 2; i++) {
        memset(&net[i], 0, sizeof(net[i])); g15r_initCanvas(&net[i]);
        g_net_down_kbps = i ? 1023999 : 0; draw_face(&net[i], 4, 2);
        for (int x = 57; x < 103; x++) for (int y = 37; y < 43; y++) under += g15r_getPixel(&net[i], x, y) != 0;
    }
    for (int y = 17; y < 37; y++) for (int x = 57; x < 103; x++) moved += !g15r_getPixel(&net[0], x, y) != !g15r_getPixel(&net[1], x, y);
    CHECK(!under && !moved, "cockpit: nothing in the hidden rows, and the network is not told");
    /* home: quiet when all is well, solid and in words when not; nothing below row 36 */
    struct tm noon = {.tm_hour = 12, .tm_min = 48, .tm_mday = 30, .tm_mon = 11, .tm_year = 126, .tm_wday = 3};
    gauge_t well[6] = {{"CPU", "\xB0", 58, 95, "CPU HOT"}, {"LOAD", "%", 100, 101, ""}, {"RAM", "%", 27, 92, "RAM FULL"}, {"GPU", "\xB0", 61, 105, "GPU HOT"}, {"LOAD", "%", 7, 101, ""}, {"VRAM", "%", -1, 95, "VRAM FULL"}};
    int ink[3], deep = 0;
    for (int i = 0; i < 3; i++) {
        g15r_clearScreen(&c, G15_COLOR_WHITE);
        if (i == 1) well[3].v = 107;
        if (i == 2) well[3].v = 61;
        draw_home_with(&c, &noon, well, i == 2 ? 95 : 60); ink[i] = lit(&c);
        for (int x = 0; x < 160; x++) for (int y = 37; y < 43; y++) deep += g15r_getPixel(&c, x, y) != 0;
        if (argc > 1) { char p[300]; snprintf(p, sizeof(p), "%s/home-%d.ppm", argv[1], i); write_ppm(&c, p); }
    }
    CHECK(!deep && ink[1] > ink[0] + 400 && ink[2] > ink[0] + 200, "home: a hot card turns solid, a full drive is said (%d, %d, %d dots), nothing in the lowest rows", ink[0], ink[1], ink[2]);
    /* nothing that must be read stands in the rows a low seat hides (below row 36); the cassette's frame may */
    {
        snprintf(g_media_title, sizeof(g_media_title), "Midnight City"); snprintf(g_media_artist, sizeof(g_media_artist), "M83"); snprintf(g_media_elapsed, sizeof(g_media_elapsed), "1:40/4:04");
        static const int seen_low[][3] = {{2, 2, 0}, {2, 3, 0}, {3, 1, 0}, {4, 1, 0}, {4, 3, 0}, {4, 4, 0}, {4, 5, 0}, {4, 6, 0}, {4, 7, 0}, {2, 7, 0}, {2, 8, 70}, {5, 1, 0}, {5, 2, 0}, {5, 3, 0}, {5, 4, 0}, {0, 0, 0}};     /* key, face, from column; 0 0 = stats */
        for (int n = 0; n < 16; n++) {
            int low_ink = 0;
            g15r_clearScreen(&c, G15_COLOR_WHITE);
            if (seen_low[n][0]) draw_face(&c, seen_low[n][0], seen_low[n][1]); else draw_stats_screen(&c);
            for (int x = seen_low[n][2]; x < 160; x++) for (int y = 37; y < 43; y++) low_ink += g15r_getPixel(&c, x, y) != 0;
            CHECK(!low_ink && lit(&c) > 20, "L%d face %d: drawn, nothing in the hidden rows (%d dots)", seen_low[n][0], seen_low[n][1], low_ink);
        }
    }
    /* the animals tell their numbers, stuck-at-the-edge data draws, and nothing falls into the hidden rows */
    {
        static g15canvas a, b; g15r_initCanvas(&a); g15r_initCanvas(&b);
        int low_ink = 0, told[3] = {0, 0, 0};
        status_t s = {.ok = 1, .waiting = 1, .done_at = time(NULL) - 5, .next_at = time(NULL) + 3600, .waiting_name = "MMMMMMMMMMMM", .done_name = "RENDER", .next_name = "BACKUP"};
        static const double loads[] = {-1, 0, 10, 50, 100};
        for (int n = 0; n < 5; n++) for (int m = 0; m < 5; m++) {
            g15canvas *k[3] = {&a, &b, &c};
            gauge_t g[6] = {{"CPU", "", 50, 95, "CPU HOT"}, {"LOAD", "%", loads[n], 101, ""}, {"RAM", "%", 25 * m, 92, "RAM FULL"}, {"GPU", "", 50, 105, "GPU HOT"}, {"LOAD", "%", loads[4 - n], 101, ""}, {"VRAM", "%", -1, 95, "VRAM FULL"}};
            g15r_clearScreen(&a, G15_COLOR_WHITE); face_wheels(&a, g);
            g15r_clearScreen(&b, G15_COLOR_WHITE); face_hamster(&b, loads[n], 4 * m, m ? 16 : 0, m == 0 ? -1 : 25 * m);
            status_t v = s; v.ok = m > 0; v.waiting = m == 1; v.done_at = m == 2 ? s.done_at : 1; v.working = m == 3;
            g15r_clearScreen(&c, G15_COLOR_WHITE); face_dog(&c, &v, n == 4 ? "VRAM FULL" : NULL, "100%", m ? 120 : -1, calm6);
            for (int i = 0; i < 3; i++) for (int x = 0; x < 160; x++) for (int y = 37; y < 43; y++) low_ink += g15r_getPixel(k[i], x, y) != 0;
        }
        gauge_t g[6] = {{"CPU", "", 50, 95, "CPU HOT"}, {"LOAD", "%", 20, 101, ""}, {"RAM", "%", 30, 92, "RAM FULL"}, {"GPU", "", 50, 105, "GPU HOT"}, {"LOAD", "%", 40, 101, ""}, {"VRAM", "%", 50, 95, "VRAM FULL"}};
        g15r_clearScreen(&a, G15_COLOR_WHITE); face_wheels(&a, g); g[2].v = 97; g15r_clearScreen(&b, G15_COLOR_WHITE); face_wheels(&b, g);
        for (int x = 80; x < 120; x++) for (int y = 29; y < 37; y++) told[0] += !g15r_getPixel(&a, x, y) != !g15r_getPixel(&b, x, y);
        CHECK(worst(g, 50) == 2 && (g[0].v = 96, worst(g, 99) == 0) && (g[0].v = 50, g[2].v = 30, worst(g, 92) == 6) && worst(g, 91) == -1, "the worst fault comes first, the drive last");
        g15r_clearScreen(&a, G15_COLOR_WHITE); face_hamster(&a, 50, 2, 16, 51); g15r_clearScreen(&b, G15_COLOR_WHITE); face_hamster(&b, 50, 7, 16, 72);
        for (int x = 82; x < 118; x++) for (int y = 13; y < 28; y++) told[1] += !g15r_getPixel(&a, x, y) != !g15r_getPixel(&b, x, y);
        status_t w = s; w.waiting = 7;
        g15r_clearScreen(&a, G15_COLOR_WHITE); face_dog(&a, &s, NULL, "", 120, calm6); g15r_clearScreen(&b, G15_COLOR_WHITE); face_dog(&b, &w, "CPU HOT", "97", 120, calm6);
        for (int x = 90; x < 160; x++) for (int y = 30; y < 37; y++) told[2] += !g15r_getPixel(&a, x, y) != !g15r_getPixel(&b, x, y);
        CHECK(told[0] > 5 && told[1] > 5 && told[2] > 0 && !low_ink, "animals tell usage, memory and faults (%d, %d, %d), nothing hidden (%d)", told[0], told[1], told[2], low_ink);
    }
    /* wheels, hamster and home agree on what is too much; a fault never silences a waiting chat */
    {
        static g15canvas a, b; g15r_initCanvas(&a); g15r_initCanvas(&b);
        gauge_t g[6] = {{"CPU", "", 50, 95, ""}, {"LOAD", "%", 100, 101, ""}, {"RAM", "%", 91, 92, ""}, {"GPU", "", 50, 105, ""}, {"LOAD", "%", 100, 101, ""}, {"VRAM", "%", 94, 95, ""}};
        int ink[2] = {0, 0};
        for (int n = 0; n < 2; n++) {
            g15r_clearScreen(&a, G15_COLOR_WHITE); face_wheels(&a, g);
            for (int x = 0; x < 160; x++) ink[n] += g15r_getPixel(&a, x, 29) != 0;       /* the row above the figures: only a solid field reaches it */
            CHECK(ink[n] == (n ? 68 : 0) && (worst(g, 0) >= 0) == n, "wheels warn when home does (%d dots, home %d)", ink[n], worst(g, 0));
            g[2].v = 92; g[5].v = 95;
        }
        int calm = 0, hot = 0;
        for (int n = 0; n < 2; n++) {
            g15r_clearScreen(&a, G15_COLOR_WHITE); face_hamster(&a, 50, 2, 16, 60); g15r_clearScreen(&b, G15_COLOR_WHITE); face_hamster(&b, 50, 2, 16, n ? 105 : 104);
            for (int x = 100; x < 160; x++) for (int y = 0; y < 12; y++) *(n ? &hot : &calm) += !g15r_getPixel(&a, x, y) != !g15r_getPixel(&b, x, y);
        }
        CHECK(!calm && hot, "hamster: 104 degrees is calm, 105 is hot, as at home (%d, %d)", calm, hot);
        int same = 0, over = 0, low_rows = 0;
        static g15canvas way[SNAIL_COUNT];
        for (int n = 0; n < SNAIL_COUNT; n++) {
            g15r_initCanvas(&way[n]); g15r_clearScreen(&way[n], G15_COLOR_WHITE); snail_now(&way[n], n);
            for (int k = 1; k < n; k++) same += !memcmp(way[k].buffer, way[n].buffer, G15_BUFFER_LEN);
            for (int x = 0; x < 160; x++) for (int y = 37; y < 43; y++) low_rows += g15r_getPixel(&way[n], x, y) != 0;
        }
        CHECK(!same && !low_rows, "snail: every pick is drawn and looks its own, nothing hidden (%d, %d)", same, low_rows);
        status_t none = {.ok = 1}; gauge_t full = {"", "%", 92, 92, ""};
        g15r_clearScreen(&a, G15_COLOR_WHITE); face_snail(&a, &none, &full, ""); full.v = 91; g15r_clearScreen(&b, G15_COLOR_WHITE); face_snail(&b, &none, &full, "");
        for (int x = 70; x < 100; x++) for (int y = 9; y < 17; y++) over += !g15r_getPixel(&a, x, y) != !g15r_getPixel(&b, x, y);
        CHECK(over > 5, "snail: at the limit he has arrived, one below not yet (%d)", over);
        char keep[300]; snprintf(keep, sizeof(keep), "%.*ssnail", (int)(strlen(faces_path()) - 5), faces_path());
        static const char *const text[] = {"8", "9", "-1", "junk", ""}; int bad = 0;
        for (int n = 0; n < 5; n++) { FILE *o = fopen(keep, "w"); if (!o) { bad++; break; } fputs(text[n], o); fclose(o); bad += snail_read() != (n ? 0 : 8); }
        unlink(keep); CHECK(!bad && snail_read() == 0, "snail: a missing or odd pick means the day");
        int light[3], skies[3] = {0};
        static g15canvas sk[3]; static const double how[3] = {3, 50, 88};
        for (int n = 0; n < 3; n++) {
            light[n] = 0; g15r_clearScreen(&a, G15_COLOR_WHITE); face_hamster(&a, how[n], 2, 16, 60);
            for (int x = 46; x < 78; x++) for (int y = 0; y < 20; y++) light[n] += g15r_getPixel(&a, x, y) != 0;
            g15r_initCanvas(&sk[n]); g15r_clearScreen(&sk[n], G15_COLOR_WHITE); face_city(&sk[n], how, 3, how[n], 60, 12);
        }
        for (int n = 0; n < 3; n++) for (int x = 52; x < 126; x++) for (int y = 0; y < 13; y++) skies[n] += !g15r_getPixel(&sk[n], x, y) != !g15r_getPixel(&sk[(n + 1) % 3], x, y);
        CHECK(light[0] + 10 < light[1] && light[1] + 10 < light[2], "hamster: the faster it runs, the brighter the bulb (%d, %d, %d)", light[0], light[1], light[2]);
        CHECK(skies[0] > 20 && skies[1] > 20 && skies[2] > 20, "city: sun, clouds and storm are three different skies");
        status_t s = {.ok = 1, .waiting = 1}; int growls = 0, alone = 0;
        for (long n = 1000; n < 1016; n++) growls += dog_growls(&s, n);
        s.waiting = 0; for (long n = 1000; n < 1016; n++) alone += dog_growls(&s, n);
        CHECK(growls == 8 && alone == 16, "dog: a fault and a waiting chat take turns (%d of 16 s), a fault alone stays (%d)", growls, alone);
    }
    struct tm early = {.tm_hour = 2, .tm_min = 17, .tm_mday = 30, .tm_mon = 11, .tm_year = 126, .tm_wday = 3}; int below = 0, scale = 0;
    g15r_clearScreen(&c, G15_COLOR_WHITE); face_airbus_clock(&c, &early);
    for (int x = 0; x < 160; x++) { for (int y = 0; y < 6; y++) scale += g15r_getPixel(&c, x, y) != 0; for (int y = 40; y < 43; y++) below += g15r_getPixel(&c, x, y) != 0; }
    CHECK(scale > 40 && !below, "Airbus clock: the scale is at the top, nothing in the lowest rows");
    printf("\nfaces: %d passed, %d failed\n", passes, fails);
    return fails ? 1 : 0;
}
