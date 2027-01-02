/* Which face each of L2-L5 shows. 0 = your own screen from the app's LCD Screens page; pressing the key again takes the next.
   Written by g510_lcd_buttons (and by the app's "Show on keyboard"), read by g510_lcd_stats. One line: four numbers, L2 to L5. */
#ifndef FACES_STATE_H
#define FACES_STATE_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const int FACE_COUNT[4] = {10, 5, 8, 5};   /* L2 sound and music, L3 clocks, L4 data, L5 animals; your own screen included */

/* L1 has no screen of its own: the captain shows what matters right now, pressed again the tour shows everything (numbers of the screen-state file) */
#define HOME_SCREEN 6
static const int L1_SCREENS[2] = {HOME_SCREEN, 0};         /* captain, tour */

static const char *faces_path(void) {
    static char path[256];
    const char *home = getenv("HOME");
    snprintf(path, sizeof(path), "%s/.local/share/g510-lcd/faces", home ? home : "/tmp");
    return path;
}

/* missing, cut short or out of range: your own screen */
static void faces_read(int f[4]) {
    int v[4] = {0, 0, 0, 0};
    FILE *in = fopen(faces_path(), "r");
    int n = in ? fscanf(in, "%d %d %d %d", &v[0], &v[1], &v[2], &v[3]) : 0;
    if (in) fclose(in);
    for (int i = 0; i < 4; i++) f[i] = (n == 4 && v[i] >= 0 && v[i] < FACE_COUNT[i]) ? v[i] : 0;
}

/* what the snail's way stands for, picked in the app (file "snail" beside "faces"):
   0 the day, 1 the next planned job, 2-7 the home screen's gauges in their order, 8 the system drive */
#define SNAIL_COUNT 9
static int snail_read(void) {
    char path[256];
    snprintf(path, sizeof(path), "%.*ssnail", (int)(strlen(faces_path()) - 5), faces_path());
    FILE *in = fopen(path, "r");
    int v = 0;
    if (in && fscanf(in, "%d", &v) != 1) v = 0;
    if (in) fclose(in);
    return v >= 0 && v < SNAIL_COUNT ? v : 0;
}
#endif
