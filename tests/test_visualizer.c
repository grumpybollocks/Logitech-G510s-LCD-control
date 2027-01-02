/* The sound maths behind every music screen: no sound server, the samples are made here. */
#define main lcd_main
#include "../src/g510_lcd_stats.c"
#undef main

int main(void) {
    int fails = 0;
    short s[VIZ_WINDOW_SAMPLES];
    viz_init_bar_freqs();
    for (int want = 8; want < VIZ_NUM_BARS; want += 7) {          /* from some 300 Hz up: below, 512 samples can't part two bars */
        for (int i = 0; i < VIZ_WINDOW_SAMPLES; i++) s[i] = (short)(16000 * sin(2 * M_PI * g_viz_bar_freqs[want] * i / VIZ_SAMPLE_RATE));
        int top = 0; double mag[VIZ_NUM_BARS], worst = 0;
        for (int b = 0; b < VIZ_NUM_BARS; b++) {
            double re = 0, im = 0, w = 2 * M_PI * g_viz_bar_freqs[b] / VIZ_SAMPLE_RATE;
            for (int i = 0; i < VIZ_WINDOW_SAMPLES; i++) { re += s[i] / 32768.0 * cos(w * i); im -= s[i] / 32768.0 * sin(w * i); }
            mag[b] = viz_dft_bin_magnitude(s, VIZ_WINDOW_SAMPLES, g_viz_bar_freqs[b]);
            worst = fmax(worst, fabs(mag[b] - sqrt(re * re + im * im) / VIZ_WINDOW_SAMPLES));
            if (mag[b] > mag[top]) top = b;
        }
        const int far = want > VIZ_NUM_BARS / 2 ? 2 : VIZ_NUM_BARS - 1;
        const int ok = abs(top - want) <= 1 && mag[far] < mag[want] / 5 && worst < 1e-9;
        printf("%s tone of %.0f Hz: bar %d (want %d), far bar at %.0f%%, off the plain sum by %.1e\n", ok ? "PASS" : "FAIL", g_viz_bar_freqs[want], top, want, 100 * mag[far] / mag[want], worst);
        fails += !ok;
    }
    memset(s, 0, sizeof(s));
    const int quiet = viz_dft_bin_magnitude(s, VIZ_WINDOW_SAMPLES, 440) == 0;
    printf("%s silence is zero\n\nvisualizer: %s\n", quiet ? "PASS" : "FAIL", fails + !quiet ? "FAILED" : "all passed");
    return fails + !quiet ? 1 : 0;
}
