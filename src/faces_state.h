/* Which face each of L2-L5 shows. 0 = your own screen from the app's LCD Screens page; pressing the key again takes the next.
   Written by g510_lcd_buttons (and by the app's "Show on keyboard"), read by g510_lcd_stats. One line: four numbers, L2 to L5. */
#ifndef FACES_STATE_H
#define FACES_STATE_H
#include <stdio.h>
#include <stdlib.h>

static const int FACE_COUNT[4] = {9, 4, 5, 5};   /* L2 sound and music, L3 clocks, L4 data, L5 animals; your own screen included */

/* L1 is the main key: from anywhere it goes home, pressed again it shows the next of these screens (numbers of the screen-state file) */
#define HOME_SCREEN 6
static const int L1_SCREENS[3] = {HOME_SCREEN, 0, 1};      /* home, stats, clock */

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
#endif
