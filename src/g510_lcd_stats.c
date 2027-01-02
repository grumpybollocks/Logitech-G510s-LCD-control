/* libg15render.so on this system was built with FreeType/TTF support
   compiled in, which adds extra fields to g15canvas (see the #ifdef
   TTF_SUPPORT block in the header). Without defining this here too, our
   compilation sees a SMALLER g15canvas struct than the library actually
   writes to -- g15r_initCanvas() then writes past the end of our
   stack-allocated struct. This was a latent bug in the original code too
   (it just happened to land on harmless stack padding); confirmed via
   AddressSanitizer + a stack-protector trip while adding v1.1 features. */
#define TTF_SUPPORT
#include <ft2build.h>
#include FT_FREETYPE_H
#include <libg15render.h>
#include "font_sanity.h"
#include "audio_visualizer.h"
#include "faces_state.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <unistd.h>
#include <time.h>
#include <ctype.h>
#include <sys/statvfs.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <errno.h>
#include <poll.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <linux/hidraw.h>

/* LCD device node (stable udev symlink). Overridable ONLY at build time,
   so tests can exercise the "device missing" path without unplugging
   the keyboard; normal builds are unchanged. */
#ifndef G510_LCD_DEV
#define G510_LCD_DEV "/dev/g510-lcd"
#endif

/* MEMORY LEAK FIX: in this TTF_SUPPORT build, g15r_initCanvas() calls
   FT_Init_FreeType(&canvas->ftLib) -- a whole FreeType library (~2.7KB,
   several allocations) per canvas -- and libg15render has no matching
   teardown, so every canvas that simply went out of scope leaked one.
   This program initialises a canvas once per frame in main() (~20fps)
   plus once per measure_builtin_text_width() call (~73/sec), i.e. ~93
   leaked libraries/sec = ~1GB/hour of heap (found with glibc mtrace under
   gdb: 2805 unfreed FT_Init_FreeType libraries in 30s; the service had
   grown to 8GB after 7.5h). Declare a canvas with G15_CANVAS_AUTO and its
   FreeType library is released on EVERY scope exit path, including the
   `continue`s in main()'s loop. Always declare such a canvas `= {0}` too:
   if FT_Init_FreeType ever fails (a malloc failure) ftLib then stays NULL
   and the cleanup is a harmless no-op, instead of freeing stack garbage. */
static void release_canvas_ft(g15canvas *c) {
    if (c->ftLib) FT_Done_FreeType(c->ftLib);
}
#define G15_CANVAS_AUTO __attribute__((cleanup(release_canvas_ft)))

/* Exact port of libg15's dumpPixmapIntoLCDFormat(): converts libg15render's
   row-major MSB-first bitmap into the LCD's vertical "page" wire format. */
static void dump_to_lcd_format(unsigned char *lcd_buffer, unsigned char const *data) {
    unsigned int output_offset = 32;
    unsigned int base_offset = 0;
    unsigned int curr_row, curr_col;

    for (curr_row = 0; curr_row < 6; ++curr_row) {
        for (curr_col = 0; curr_col < 160; ++curr_col) {
            unsigned int bit = curr_col % 8;
            lcd_buffer[output_offset] =
                (((data[base_offset]        << bit) & 0x80) >> 7) |
                (((data[base_offset + 20]   << bit) & 0x80) >> 6) |
                (((data[base_offset + 40]   << bit) & 0x80) >> 5) |
                (((data[base_offset + 60]   << bit) & 0x80) >> 4) |
                (((data[base_offset + 80]   << bit) & 0x80) >> 3) |
                (((data[base_offset + 100]  << bit) & 0x80) >> 2) |
                (((data[base_offset + 120]  << bit) & 0x80) >> 1) |
                (((data[base_offset + 140]  << bit) & 0x80) >> 0);
            ++output_offset;
            if (bit == 7) base_offset++;
        }
        base_offset += 160 - 20;
    }
}

/* Is this open hidraw node the G510/G510s LCD interface? Logitech
   046d:c22d (no headset) / c22e (headset plugged), USB interface 1 --
   interface 0 is the plain keyboard and has the same IDs. Test builds
   (a fake FIFO "device") define G510_LCD_NO_ID_CHECK. */
static int is_g510_lcd(int fd) {
#ifdef G510_LCD_NO_ID_CHECK
    (void)fd;
    return 1;
#else
    struct hidraw_devinfo info;
    char phys[128] = "";
    if (ioctl(fd, HIDIOCGRAWINFO, &info) < 0) return 0;
    if ((unsigned short)info.vendor != 0x046d) return 0;
    if ((unsigned short)info.product != 0xc22d && (unsigned short)info.product != 0xc22e) return 0;
    if (ioctl(fd, HIDIOCGRAWPHYS(sizeof(phys) - 1), phys) < 0) return 0;
    size_t n = strlen(phys);
    return n >= 7 && strcmp(phys + n - 7, "/input1") == 0;
#endif
}

/* The picture the keyboard shows now, for whoever wants to show it elsewhere (Pi Deck): 160x43, one bit a pixel, first pixel = highest bit.
   Written when it changed, and every 2 s as a sign of life: an old file = no keyboard or no program. */
static void publish_frame(const g15canvas *canvas) {
    static unsigned char shown[G15_LCD_WIDTH * G15_LCD_HEIGHT / 8];
    static struct timespec at;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    if (at.tv_sec && now.tv_sec - at.tv_sec < 2 && !memcmp(shown, canvas->buffer, sizeof(shown))) return;
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    if (!runtime) return;
    char path[256], tmp[300];
    snprintf(path, sizeof(path), "%s/g510lcd_frame", runtime); snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    size_t n = fwrite(canvas->buffer, 1, sizeof(shown), f);
    if (fclose(f) == 0 && n == sizeof(shown)) { rename(tmp, path); memcpy(shown, canvas->buffer, sizeof(shown)); at = now; }
}

static void send_frame(g15canvas *canvas) {
    unsigned char report[992];
    memset(report, 0, 32);
    report[0] = 0x03;
    dump_to_lcd_format(report, canvas->buffer);

    /* Stable symlink from the udev rule (99-g510-lcd.rules) -- the raw
       hidraw number can shift across reboots/replugs, this doesn't. */
    /* (2026-11-10) The node is kept open across frames (it was
       opened + closed 20x/s on visualizer screens) and written with a
       checked write(): the old fwrite() always "succeeded" into stdio's
       buffer and the real write happened inside an unchecked fclose(),
       so errors and short writes were never seen. Any write error
       (ENODEV after an unplug, the jack re-enumerating the keyboard)
       closes it, and the next frame reopens whatever the link now
       points to. */
    static int fd = -1;
    static int lcd_missing = 0;   /* an outage has been logged; cleared only by a WRITE that works */
    if (fd < 0) {
        fd = open(G510_LCD_DEV, O_WRONLY | O_CLOEXEC);
        if (fd >= 0 && !is_g510_lcd(fd)) {
            /* During re-enumeration the kernel can hand the freed hidrawN
               to another device before udev has moved the g510-lcd link
               -- and with a persistent fd every later frame would go
               there. Only keep a node that is the G510's interface 1. */
            close(fd);
            fd = -1;
            errno = ENXIO;
        }
        /* one program at a time: two of them drew over each other on 2 Jan 2027. Freed by the kernel when its holder ends. */
        if (fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) != 0) { close(fd); fd = -1; errno = EWOULDBLOCK; }
        if (fd < 0) {
            if (!lcd_missing) {
                fprintf(stderr, "g510-lcd-stats: open " G510_LCD_DEV ": %s (will retry silently every frame)\n",
                        errno == ENXIO ? "not the G510 LCD interface (udev still updating?)" : errno == EWOULDBLOCK ? "another program draws on it" : strerror(errno));
                lcd_missing = 1;
            }
            return;
        }
    }
    ssize_t written = write(fd, report, sizeof(report));
    if (written == (ssize_t)sizeof(report)) {
        if (lcd_missing) { fprintf(stderr, "g510-lcd-stats: " G510_LCD_DEV " is back\n"); lcd_missing = 0; }
        publish_frame(canvas);
        return;
    }
    /* failed or short write: log once per outage (not every frame -- a
       wedged device that opens but won't take writes would otherwise
       log 2 lines per frame), then reopen next frame */
    if (!lcd_missing) {
        if (written < 0)
            fprintf(stderr, "g510-lcd-stats: write to " G510_LCD_DEV " failed: %s (reopening)\n", strerror(errno));
        else
            fprintf(stderr, "g510-lcd-stats: short write to " G510_LCD_DEV " (%zd/%zu bytes, reopening)\n", written, sizeof(report));
        lcd_missing = 1;
    }
    close(fd);
    fd = -1;
}

/* Renders the canvas to a plain PPM image instead of the real hardware --
   used by --preview so the GUI's editor pane shows pixel-for-pixel exactly
   what the real LCD would show, using the identical drawing code path.
   Colors are tinted to evoke the real G510's green-on-black panel. */
static void write_ppm(g15canvas *c, const char *path) {
    /* Written to path+".tmp" then rename()'d into place atomically --
       a real screenshot caught the reader side (render_preview() in
       g510_app.py) showing two different frames' content visibly
       overlapping in one image, exactly what a torn read of a
       direct in-place fopen(path,"wb") can produce if a reader opens
       the file mid-write. rename() on POSIX is atomic when source and
       destination share a filesystem (always true here, both under
       the same /tmp path a caller passed in), so any concurrent
       reader sees either the complete old file or the complete new
       one, never a mix -- true regardless of exactly what triggers
       the overlap, which wasn't fully pinned down. */
    char tmp_path[300];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);
    FILE *f = fopen(tmp_path, "wb");
    if (!f) { perror("open preview output"); return; }
    fprintf(f, "P6\n%d %d\n255\n", G15_LCD_WIDTH, G15_LCD_HEIGHT);
    for (int y = 0; y < G15_LCD_HEIGHT; y++) {
        for (int x = 0; x < G15_LCD_WIDTH; x++) {
            int lit = g15r_getPixel(c, x, y) == G15_COLOR_BLACK;
            unsigned char px[3];
            if (lit) { px[0] = 20; px[1] = 40; px[2] = 15; }
            else     { px[0] = 190; px[1] = 214; px[2] = 145; }
            fwrite(px, 1, 3, f);
        }
    }
    fclose(f);
    rename(tmp_path, path);
}

/* --- stat readers --- */

static int read_cpu_totals(unsigned long long *idle, unsigned long long *total) {
    FILE *f = fopen("/proc/stat", "r");
    /* Real bug found by full-file audit: every OTHER stat reader in
       this file (get_cpu_temp_c, get_vram_bytes, get_swap_percent,
       get_uptime_hours, etc.) checks fopen() for NULL before using it;
       this one and get_ram_kb below didn't -- confirmed via a direct
       isolated repro (fscanf/fgets on a NULL FILE*) that this is a
       real SIGSEGV, not just a theoretical gap, and this is on the
       DEFAULT stats screen's hot path (draw_stats_screen calls both
       every redraw), not an obscure corner case. */
    if (!f) { *idle = 0; *total = 0; return 0; }
    unsigned long long user = 0, nice = 0, sys = 0, idl = 0, iowait = 0, irq = 0, softirq = 0, steal = 0;
    int n = fscanf(f, "cpu %llu %llu %llu %llu %llu %llu %llu %llu",
           &user, &nice, &sys, &idl, &iowait, &irq, &softirq, &steal);
    fclose(f);
    *idle = idl + iowait;
    *total = user + nice + sys + idl + iowait + irq + softirq + steal;
    return n == 8;
}

/* Computed exactly once per frame (same reasoning/pattern as
   update_net_speed()'s g_net_down_kbps/g_net_up_kbps below) into this cached
   global -- get_cpu_percent() below is a pure read of it. Bug found by code
   review: a custom screen with two elements both referencing CPU_PCT used to
   call the old stateful get_cpu_percent() twice in the same draw, and the
   second call's prev_idle/prev_total had just been updated moments earlier
   by the first, so it computed a near-0% delta instead of the real value. */
static double g_cpu_pct = 0.0;

static void update_cpu_percent(void) {
    static unsigned long long prev_idle = 0, prev_total = 0;
    unsigned long long idle, total;
    /* a failed/short read used to return 0/0, and the unsigned deltas
       below then wrapped to ~2^64 -> garbage CPU% now and on recovery */
    if (!read_cpu_totals(&idle, &total) || total < prev_total || idle < prev_idle) return;
    unsigned long long dt = total - prev_total;
    unsigned long long di = idle - prev_idle;
    g_cpu_pct = (dt > 0) ? (100.0 * (double)(dt - di) / (double)dt) : 0.0;
    prev_idle = idle; prev_total = total;
}

static double get_cpu_percent(void) {
    return g_cpu_pct;
}

/* returns used/total RAM in KB via MemTotal/MemAvailable */
static void get_ram_kb(long *used_kb, long *total_kb) {
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f) { *used_kb = 0; *total_kb = 0; return; } /* same class of bug as read_cpu_totals above -- see its comment */
    char label[64];
    long value;
    long mem_total = 0, mem_avail = 0;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "%63s %ld", label, &value) == 2) {
            if (strcmp(label, "MemTotal:") == 0) mem_total = value;
            else if (strcmp(label, "MemAvailable:") == 0) mem_avail = value;
        }
    }
    fclose(f);
    *total_kb = mem_total;
    *used_kb = mem_total - mem_avail;
}

/* ---- Sensor discovery (portable across hardware, 2026-11-10) -------
   History: 2026-11-02 replaced hard-coded hwmon2/3/4 + card1 with lookup
   by driver name (numbers are handed out in probe order and USB devices
   take them too), but every sensor still knew exactly ONE driver --
   k10temp, amdgpu, gigabyte_wmi -- so on an Intel CPU, an NVIDIA/Intel
   GPU or any non-Gigabyte board those readings were just missing.

   Now:
   - every sensor has a priority list of drivers covering the common
     desktop/laptop hardware (lists below -- add a name to support more);
   - inside a CPU sensor the package channel is picked by its label
     ("Package id 0" on Intel, "Tctl" on AMD...), not assumed to be temp1;
   - the GPU is the card with the MOST VRAM, so an APU's iGPU never wins
     over the real graphics card, and its temperatures come from the
     hwmon of THAT card (two amdgpu devices can't mix up any more);
   - NVIDIA's proprietary driver has no sysfs sensors at all, so it is
     read through NVML (libnvidia-ml, shipped with the driver), loaded at
     run time with dlopen -- no build dependency, nothing loaded on
     machines without an NVIDIA driver. Same approach btop uses;
   - a GPU in runtime suspend (hybrid laptops) is NOT read, so the LCD
     can't keep a sleeping dGPU awake;
   - anything still not found shows "N/A" instead of a bogus number.
   `g510_lcd_stats --sensors` prints what was picked on this machine.
   Lookups are re-resolved at most every 30 s (a few dozen tiny sysfs
   reads), so a replug or late-loading driver is picked up, and a
   missing sensor costs one rescan per 30 s. */

static const char *g_sysfs = "/sys";   /* tests point this at a fake tree */
#define SENSOR_RESCAN_SEC 30

static int read_sysfs_word(const char *path, char *out, size_t outlen) {
    if (outlen < 2) return 0;
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    int ok = fgets(out, (int)outlen, f) != NULL;
    fclose(f);
    if (!ok) return 0;
    char *nl = strchr(out, '\n');       /* fgets always NUL-terminates within outlen */
    if (nl) *nl = 0;
    return 1;
}

static unsigned long long read_sysfs_ull(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    unsigned long long v = 0;
    if (fscanf(f, "%llu", &v) != 1) v = 0;
    fclose(f);
    return v;
}

/* millidegrees file -> whole degrees C, or -1 when missing/unreadable or
   outside 1..124 C: unconnected Super-I/O inputs report junk like -128,
   0, 127 or 255, which is "no sensor", not a temperature. */
static int read_hwmon_temp_c(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    int millideg = 0;
    int ok = fscanf(f, "%d", &millideg) == 1;
    fclose(f);
    if (!ok) return -1;
    int c = millideg / 1000;
    return (c >= 1 && c <= 124) ? c : -1;
}

/* "nct6*" = prefix match, anything else = exact match. */
static int sensor_name_matches(const char *name, const char *pat) {
    size_t n = strlen(pat);
    if (n && pat[n - 1] == '*') return strncmp(name, pat, n - 1) == 0;
    return strcmp(name, pat) == 0;
}

/* CPU: AMD (k10temp; zenpower = popular out-of-tree replacement), Intel
   (coretemp), ARM/Raspberry Pi/SoC thermal drivers. */
/* (2026-11-12) Names verified against the kernel sources (the drivers in drivers/hwmon):
   k8temp = old AMD K8; via_cputemp = VIA C7/Nano (registers the old way, see
   hwmon_dir()); zenpower is out-of-tree. Thermal-zone hwmons turn '-' into '_'. */
static const char *const CPU_HWMON[] = {
    "k10temp", "zenpower", "coretemp", "k8temp", "via_cputemp", "cpu_thermal", "cpu-thermal", "soc_thermal", NULL };
/* the whole-package reading, best first; none found -> temp1.
   Tdie before Tctl (2026-11-14): on Ryzen 1000/2000X and Threadripper
   Tctl = die temperature + a 10-27 C fan-control offset; everywhere
   else the two are equal or only Tctl exists. */
static const char *const CPU_LABELS[] = {
    "Package id", "Tdie", "Tctl", "SoC Temperature", "CPU", NULL };
/* fallback when no CPU hwmon driver is loaded: thermal-zone types */
static const char *const CPU_THERMAL[] = {
    "x86_pkg_temp", "cpu-thermal", "cpu_thermal", "soc_thermal", "cpu0-thermal", NULL };
/* Motherboard: vendor WMI/EC drivers first (they read the same chip but
   through the BIOS, safely), then the Super-I/O chips almost every
   desktop board uses (Nuvoton nct67xx/nct66xx, ITE it87xx, Winbond,
   Fintek), then laptop/OEM embedded controllers. */
/* (2026-11-12) Verified against the kernel sources: HP is "hp_wmi_sensors"
   (this list said "hp", which never matched); older ASUS boards = "atk0110";
   SMSC/Fujitsu = "sch5627" and "theseus" (sch5636); Fintek = f71xxx/f8xxx (old-
   style registration, see hwmon_dir()). Not "applesmc": its temp1..8 are
   ambient/battery/... keys, so they'd show as misleading "motherboard" temps. */
static const char *const BOARD_HWMON[] = {
    "gigabyte_wmi", "asus_wmi_sensors", "asusec", "atk0110",
    "nct6*", "it8*", "w83*", "f71*", "f8*", "sch5627", "theseus",
    "dell_smm", "thinkpad", "hp_wmi_sensors", NULL };
/* GPU drivers this knows; also the tie-break order when VRAM is equal */
static const char *const GPU_DRIVERS[] = {
    "amdgpu", "nvidia", "xe", "nouveau", "radeon", "i915", NULL };

typedef struct {
    const char *const *wants;   /* hwmon "name" patterns, best first */
    const char *const *labels;  /* preferred tempN_label prefixes (NULL = temp1) */
    char dir[320];
    char name[48];              /* the hwmon name that actually matched */
    int chan;                   /* tempN chosen via `labels` */
    time_t checked;
} hwmon_lookup_t;

static hwmon_lookup_t g_hwmon_cpu   = {CPU_HWMON, CPU_LABELS, "", "", 1, 0};
static hwmon_lookup_t g_hwmon_board = {BOARD_HWMON, NULL, "", "", 1, 0};

static int hwmon_pick_chan(const char *dir, const char *const *labels) {
    if (!labels) return 1;
    char p[352], lab[64];
    for (int i = 0; labels[i]; i++)
        for (int n = 1; n <= 32; n++) {
            snprintf(p, sizeof(p), "%s/temp%d_label", dir, n);
            if (read_sysfs_word(p, lab, sizeof(lab)) &&
                strncmp(lab, labels[i], strlen(labels[i])) == 0) return n;
        }
    return 1;
}

static const char *hwmon_dir(hwmon_lookup_t *c) {
    time_t now = mono_now();
    if (c->checked && difftime(now, c->checked) < SENSOR_RESCAN_SEC) return c->dir[0] ? c->dir : NULL;
    c->checked = now;
    c->dir[0] = 0; c->name[0] = 0; c->chan = 1;
    char root[288];
    snprintf(root, sizeof(root), "%s/class/hwmon", g_sysfs);
    for (int i = 0; c->wants[i] && !c->dir[0]; i++) {
        DIR *d = opendir(root);
        if (!d) return NULL;
        struct dirent *e;
        int best = -1;
        char name[48];
        while ((e = readdir(d))) {
            if (strncmp(e->d_name, "hwmon", 5) != 0) continue;
            int num = atoi(e->d_name + 5);
            if (best >= 0 && num >= best) continue;       /* lowest number wins: deterministic */
            char p[352];
            /* Old-style drivers (hwmon_device_register: Fintek f71882fg & co,
               via_cputemp, sch5636) have no hwmonN/name -- their name AND their
               tempN_* files live on the parent device (hwmonN/device/). */
            const char *sub = "";
            if (snprintf(p, sizeof(p), "%s/%s/name", root, e->d_name) >= (int)sizeof(p)) continue;
            if (!read_sysfs_word(p, name, sizeof(name))) {
                if (snprintf(p, sizeof(p), "%s/%s/device/name", root, e->d_name) >= (int)sizeof(p)) continue;
                if (!read_sysfs_word(p, name, sizeof(name))) continue;
                sub = "/device";
            }
            if (!sensor_name_matches(name, c->wants[i])) continue;
            char cand[sizeof(c->dir)];
            if (snprintf(cand, sizeof(cand), "%s/%s%s", root, e->d_name, sub) >= (int)sizeof(cand)) continue;
            best = num;
            memcpy(c->dir, cand, sizeof(cand));
            snprintf(c->name, sizeof(c->name), "%s", name);
        }
        closedir(d);
    }
    if (c->dir[0]) c->chan = hwmon_pick_chan(c->dir, c->labels);
    return c->dir[0] ? c->dir : NULL;
}

/* tempN_input of a looked-up hwmon device (n <= 0 -> its chosen channel). */
static int hwmon_temp_c(hwmon_lookup_t *c, int n) {
    const char *dir = hwmon_dir(c);
    if (!dir) return -1;
    char path[352];
    snprintf(path, sizeof(path), "%s/temp%d_input", dir, n > 0 ? n : c->chan);
    return read_hwmon_temp_c(path);
}

typedef struct { char path[320]; char type[48]; time_t checked; } thermal_lookup_t;
static thermal_lookup_t g_thermal_cpu;

static const char *thermal_cpu_path(void) {
    thermal_lookup_t *c = &g_thermal_cpu;
    time_t now = mono_now();
    if (c->checked && difftime(now, c->checked) < SENSOR_RESCAN_SEC) return c->path[0] ? c->path : NULL;
    c->checked = now;
    c->path[0] = 0; c->type[0] = 0;
    char root[288];
    snprintf(root, sizeof(root), "%s/class/thermal", g_sysfs);
    for (int i = 0; CPU_THERMAL[i] && !c->path[0]; i++) {
        DIR *d = opendir(root);
        if (!d) return NULL;
        struct dirent *e;
        while ((e = readdir(d)) && !c->path[0]) {
            if (strncmp(e->d_name, "thermal_zone", 12) != 0) continue;
            char p[352], type[48];
            if (snprintf(p, sizeof(p), "%s/%s/type", root, e->d_name) >= (int)sizeof(p)) continue;
            if (!read_sysfs_word(p, type, sizeof(type)) || strcmp(type, CPU_THERMAL[i]) != 0) continue;
            if (snprintf(c->path, sizeof(c->path), "%s/%s/temp", root, e->d_name) >= (int)sizeof(c->path)) { c->path[0] = 0; continue; }
            snprintf(c->type, sizeof(c->type), "%s", type);
        }
        closedir(d);
    }
    return c->path[0] ? c->path : NULL;
}

static int get_cpu_temp_c(void) {
    if (hwmon_dir(&g_hwmon_cpu)) return hwmon_temp_c(&g_hwmon_cpu, 0);
    const char *p = thermal_cpu_path();
    return p ? read_hwmon_temp_c(p) : -1;
}

/* --- NVIDIA (proprietary driver) via NVML, loaded at run time ---
   Types/symbols match NVIDIA's nvml.h (and btop's dlopen loader). */
typedef int nvml_ret_t;
typedef void *nvml_dev_t;
typedef struct { unsigned int gpu, memory; } nvml_util_t;
typedef struct { unsigned long long total, free, used; } nvml_mem_t;
#define NVML_TEMPERATURE_GPU 0

static struct {
    int state;                  /* 0 untried, 1 ready, -1 unavailable */
    void *lib;
    nvml_dev_t dev;
    nvml_ret_t (*get_temp)(nvml_dev_t, int, unsigned int *);
    nvml_ret_t (*get_util)(nvml_dev_t, nvml_util_t *);
    nvml_ret_t (*get_mem)(nvml_dev_t, nvml_mem_t *);
    time_t polled;
    int temp, busy;             /* -1 = no reading */
    unsigned long long used, total;
} g_nvml;

static void *nvml_sym(const char *a, const char *b) {
    void *s = dlsym(g_nvml.lib, a);
    return (s || !b) ? s : dlsym(g_nvml.lib, b);
}

static int nvml_ready(void) {
    /* a failure is retried every SENSOR_RESCAN_SEC (it used to be final:
       a service started before the nvidia module showed N/A forever) */
    static time_t last_try = 0;
    if (g_nvml.state > 0) return 1;
    time_t now = mono_now();
    if (g_nvml.state < 0 && difftime(now, last_try) < SENSOR_RESCAN_SEC) return 0;
    last_try = now;
    g_nvml.state = -1;
    if (access("/proc/driver/nvidia/version", R_OK) != 0) return 0;   /* no NVIDIA driver: never dlopen */
    g_nvml.lib = dlopen("libnvidia-ml.so.1", RTLD_LAZY | RTLD_LOCAL);
    if (!g_nvml.lib) g_nvml.lib = dlopen("libnvidia-ml.so", RTLD_LAZY | RTLD_LOCAL);
    if (!g_nvml.lib) return 0;
    nvml_ret_t (*init)(void);
    nvml_ret_t (*by_index)(unsigned int, nvml_dev_t *);
    *(void **)(&init)              = nvml_sym("nvmlInit_v2", "nvmlInit");
    *(void **)(&by_index)          = nvml_sym("nvmlDeviceGetHandleByIndex_v2", "nvmlDeviceGetHandleByIndex");
    *(void **)(&g_nvml.get_temp)   = nvml_sym("nvmlDeviceGetTemperature", NULL);
    *(void **)(&g_nvml.get_util)   = nvml_sym("nvmlDeviceGetUtilizationRates", NULL);
    *(void **)(&g_nvml.get_mem)    = nvml_sym("nvmlDeviceGetMemoryInfo", NULL);
    if (!init || !by_index || !g_nvml.get_temp || !g_nvml.get_util || !g_nvml.get_mem ||
        init() != 0 || by_index(0, &g_nvml.dev) != 0) {
        dlclose(g_nvml.lib); g_nvml.lib = NULL;
        return 0;
    }
    g_nvml.state = 1;
    return 1;
}

/* Any NVIDIA PCI device runtime-suspended (hybrid laptop dGPU asleep)?
   Checked before EVERY NVML call -- nvmlInit and its queries wake the
   GPU, and the rescan used to call nvml_poll() before any power check. */
static int nvidia_pci_suspended(void) {
    char root[288];
    snprintf(root, sizeof(root), "%s/bus/pci/drivers/nvidia", g_sysfs);
    DIR *d = opendir(root);
    if (!d) return 0;
    struct dirent *e;
    int asleep = 0;
    while (!asleep && (e = readdir(d))) {
        if (!strchr(e->d_name, ':')) continue;          /* PCI addresses look like 0000:01:00.0 */
        char p[352], st[24];
        if (snprintf(p, sizeof(p), "%s/%s/power/runtime_status", root, e->d_name) >= (int)sizeof(p)) continue;
        asleep = read_sysfs_word(p, st, sizeof(st)) && strcmp(st, "suspended") == 0;
    }
    closedir(d);
    return asleep;
}

/* one NVML read per second at most, shared by every NVIDIA value */
static int nvml_poll(void) {
    if (nvidia_pci_suspended()) return 0;
    if (!nvml_ready()) return 0;
    time_t now = mono_now();
    if (g_nvml.polled == now) return 1;
    g_nvml.polled = now;
    unsigned int t = 0; nvml_util_t u; nvml_mem_t m;
    g_nvml.temp = g_nvml.get_temp(g_nvml.dev, NVML_TEMPERATURE_GPU, &t) == 0 ? (int)t : -1;
    g_nvml.busy = g_nvml.get_util(g_nvml.dev, &u) == 0 ? (int)u.gpu : -1;
    if (g_nvml.get_mem(g_nvml.dev, &m) == 0) { g_nvml.used = m.used; g_nvml.total = m.total; }
    else { g_nvml.used = 0; g_nvml.total = 0; }
    return 1;
}

/* --- GPU choice --- */
typedef struct {
    char dev[320];                  /* <sysfs>/class/drm/cardN/device; "" = NVML without a DRM card */
    char hwmon[352];                /* that card's own hwmon dir, "" if none */
    char driver[32];                /* "" = no supported GPU found */
    unsigned long long vram_total;  /* bytes, 0 = unknown/shared memory */
    int chan[3];                    /* tempN for edge / hotspot / vram, 0 = not available */
    time_t checked;
} gpu_lookup_t;
static gpu_lookup_t g_gpu;

static int gpu_driver_rank(const char *drv) {
    for (int i = 0; GPU_DRIVERS[i]; i++) if (strcmp(drv, GPU_DRIVERS[i]) == 0) return i;
    return -1;
}

static void gpu_pick_channels(gpu_lookup_t *g) {
    g->chan[0] = g->chan[1] = g->chan[2] = 0;
    if (!g->hwmon[0]) return;
    if (strcmp(g->driver, "amdgpu") == 0) {
        static const char *const lab[3] = {"edge", "junction", "mem"};
        char p[400], l[32];
        for (int k = 0; k < 3; k++) {
            g->chan[k] = k + 1;                      /* amdgpu's fixed order if labels are absent */
            for (int n = 1; n <= 8; n++) {
                snprintf(p, sizeof(p), "%s/temp%d_label", g->hwmon, n);
                if (read_sysfs_word(p, l, sizeof(l)) && strcmp(l, lab[k]) == 0) { g->chan[k] = n; break; }
            }
        }
    } else if (strcmp(g->driver, "xe") == 0) {
        g->chan[0] = 2; g->chan[2] = 3;              /* xe ABI: temp2 = package, temp3 = VRAM */
    } else {
        g->chan[0] = 1;                              /* nouveau / radeon / i915: one GPU temp */
    }
}

static const gpu_lookup_t *gpu_get(void) {
    gpu_lookup_t *g = &g_gpu;
    time_t now = mono_now();
    if (g->checked && difftime(now, g->checked) < SENSOR_RESCAN_SEC) return g->driver[0] ? g : NULL;
    memset(g, 0, sizeof(*g));
    g->checked = now;
    int best_rank = 99, saw_nvidia_card = 0;
    char root[288];
    snprintf(root, sizeof(root), "%s/class/drm", g_sysfs);
    DIR *d = opendir(root);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        const char *s = e->d_name;           /* plain cardN only; cardN-DP-1 etc. are connectors */
        if (strncmp(s, "card", 4) != 0 || !s[4] || strspn(s + 4, "0123456789") != strlen(s + 4)) continue;
        char dev[320], p[352], link[512];
        if (snprintf(dev, sizeof(dev), "%s/%s/device", root, s) >= (int)sizeof(dev)) continue;
        snprintf(p, sizeof(p), "%s/driver", dev);
        ssize_t n = readlink(p, link, sizeof(link) - 1);
        if (n <= 0) continue;
        link[n] = 0;
        const char *drv = strrchr(link, '/');
        drv = drv ? drv + 1 : link;
        int rank = gpu_driver_rank(drv);
        if (rank < 0) continue;   /* (known names are all short, so the copy below never truncates) */
        unsigned long long vram = 0;
        if (strcmp(drv, "amdgpu") == 0) {
            snprintf(p, sizeof(p), "%s/mem_info_vram_total", dev);
            vram = read_sysfs_ull(p);
        } else if (strcmp(drv, "nvidia") == 0) {
            saw_nvidia_card = 1;
            if (nvml_poll()) vram = g_nvml.total;
        }
        if (g->driver[0] && (vram < g->vram_total || (vram == g->vram_total && rank >= best_rank))) continue;
        best_rank = rank;
        g->vram_total = vram;
        snprintf(g->dev, sizeof(g->dev), "%s", dev);
        (void)!snprintf(g->driver, sizeof(g->driver), "%s", drv);
    }
    if (d) closedir(d);
    /* NVIDIA without nvidia-drm (no DRM card at all) -- NVML still works */
    if (!saw_nvidia_card && nvml_poll() && (!g->driver[0] || g_nvml.total > g->vram_total)) {
        g->dev[0] = 0;
        snprintf(g->driver, sizeof(g->driver), "nvidia");
        g->vram_total = g_nvml.total;
    }
    if (g->dev[0]) {
        char hp[352];
        snprintf(hp, sizeof(hp), "%s/hwmon", g->dev);
        DIR *h = opendir(hp);
        while (h && (e = readdir(h)))
            if (strncmp(e->d_name, "hwmon", 5) == 0) {
                if (snprintf(g->hwmon, sizeof(g->hwmon), "%s/%s", hp, e->d_name) >= (int)sizeof(g->hwmon)) g->hwmon[0] = 0;
                break;
            }
        if (h) closedir(h);
    }
    gpu_pick_channels(g);
    return g->driver[0] ? g : NULL;
}

/* A runtime-suspended GPU (hybrid laptops) is left asleep: no reading. */
static int gpu_awake(const gpu_lookup_t *g) {
    if (!g->dev[0]) return !nvidia_pci_suspended();     /* NVML without a DRM card */
    char p[352], s[24];
    snprintf(p, sizeof(p), "%s/power/runtime_status", g->dev);
    return !(read_sysfs_word(p, s, sizeof(s)) && strcmp(s, "suspended") == 0);
}

static int gpu_is(const gpu_lookup_t *g, const char *drv) { return strcmp(g->driver, drv) == 0; }

/* which: 0 = main/edge, 1 = hotspot/junction, 2 = VRAM.  -1 = no reading. */
static int gpu_temp_c(int which) {
    const gpu_lookup_t *g = gpu_get();
    if (!g || !gpu_awake(g) || which < 0 || which > 2) return -1;
    if (gpu_is(g, "nvidia")) return (which == 0 && nvml_poll() && g_nvml.temp >= 1) ? g_nvml.temp : -1;
    if (!g->hwmon[0] || !g->chan[which]) return -1;
    char p[400];
    snprintf(p, sizeof(p), "%s/temp%d_input", g->hwmon, g->chan[which]);
    return read_hwmon_temp_c(p);
}

/* used/total both 0 = this GPU doesn't report VRAM (iGPU, nouveau...) */
static void get_vram_bytes(unsigned long long *used, unsigned long long *total) {
    *used = 0; *total = 0;
    const gpu_lookup_t *g = gpu_get();
    if (!g || !gpu_awake(g)) return;
    if (gpu_is(g, "amdgpu")) {
        char p[352];
        snprintf(p, sizeof(p), "%s/mem_info_vram_used", g->dev);
        *used = read_sysfs_ull(p);
        snprintf(p, sizeof(p), "%s/mem_info_vram_total", g->dev);
        *total = read_sysfs_ull(p);
    } else if (gpu_is(g, "nvidia") && nvml_poll()) {
        *used = g_nvml.used; *total = g_nvml.total;
    }
}

/* -1 = this GPU doesn't report a busy % */
static double get_gpu_percent(void) {
    const gpu_lookup_t *g = gpu_get();
    if (!g || !gpu_awake(g)) return -1;
    if (gpu_is(g, "nvidia")) return (nvml_poll() && g_nvml.busy >= 0) ? g_nvml.busy : -1;
    if (!gpu_is(g, "amdgpu")) return -1;
    char p[352];
    snprintf(p, sizeof(p), "%s/gpu_busy_percent", g->dev);
    FILE *f = fopen(p, "r");
    if (!f) return -1;
    int v = 0;
    int ok = fscanf(f, "%d", &v) == 1;
    fclose(f);
    return ok ? (double)v : -1;
}

/* drop every cached lookup (tests switch g_sysfs between fake trees) */
__attribute__((unused)) static void sensors_reset_cache(void) {
    g_hwmon_cpu.checked = 0; g_hwmon_board.checked = 0;
    g_thermal_cpu.checked = 0; g_gpu.checked = 0;
}

static void print_temp_or_na(int t) {
    if (t < 0) printf("N/A"); else printf("%d C", t);
}

/* `g510_lcd_stats --sensors`: what this machine's LCD will show, and from where. */
static void print_sensor_report(void) {
    printf("G510 LCD sensor detection (sysfs: %s)\n\n", g_sysfs);
    printf("CPU temp : ");
    if (hwmon_dir(&g_hwmon_cpu)) {
        char p[352], lab[64] = "";
        snprintf(p, sizeof(p), "%s/temp%d_label", g_hwmon_cpu.dir, g_hwmon_cpu.chan);
        read_sysfs_word(p, lab, sizeof(lab));
        printf("%s, %s temp%d%s%s%s = ", g_hwmon_cpu.name, g_hwmon_cpu.dir, g_hwmon_cpu.chan,
               lab[0] ? " (" : "", lab, lab[0] ? ")" : "");
    } else if (thermal_cpu_path()) {
        printf("thermal zone '%s', %s = ", g_thermal_cpu.type, g_thermal_cpu.path);
    } else {
        printf("no known CPU sensor driver loaded = ");
    }
    print_temp_or_na(get_cpu_temp_c());
    printf("\n");

    const gpu_lookup_t *g = gpu_get();
    printf("GPU      : ");
    if (!g) printf("no supported GPU found (%s) -> GPU values show N/A\n", "amdgpu/nvidia/xe/nouveau/radeon/i915");
    else {
        printf("%s, %s%s\n", g->driver, g->dev[0] ? g->dev : "NVML (no DRM card)",
               gpu_awake(g) ? "" : "  [runtime-suspended: not woken, values N/A]");
        if (gpu_is(g, "nvidia")) printf("           NVML: %s\n", nvml_ready() ? "loaded" : "NOT available (libnvidia-ml missing?)");
        unsigned long long u, t; get_vram_bytes(&u, &t);
        printf("           VRAM   : ");
        if (t) printf("%.1f / %.1f GB\n", u / 1073741824.0, t / 1073741824.0); else printf("N/A\n");
        double b = get_gpu_percent();
        printf("           busy   : "); if (b < 0) printf("N/A\n"); else printf("%.0f%%\n", b);
        static const char *const nm[3] = {"edge", "hotspot", "vram"};
        for (int k = 0; k < 3; k++) { printf("           %-7s: ", nm[k]); print_temp_or_na(gpu_temp_c(k)); printf("\n"); }
    }

    printf("Board    : ");
    if (!hwmon_dir(&g_hwmon_board)) printf("no known motherboard sensor driver loaded -> MB_TEMPn show N/A\n");
    else {
        printf("%s, %s\n           ", g_hwmon_board.name, g_hwmon_board.dir);
        for (int n = 1; n <= 8; n++) { printf("MB_TEMP%d=", n); print_temp_or_na(hwmon_temp_c(&g_hwmon_board, n)); printf(n < 8 ? "  " : "\n"); }
    }
    printf("\nMissing something? `sensors` (lm_sensors) / `sensors-detect` shows which\n"
           "drivers your hardware needs; the driver lists are at the top of the sensor\n"
           "section in src/g510_lcd_stats.c.\n");
}

/* temperature value text + 0-90 C bar; -1 (no sensor) -> "N/A", empty bar */
static void format_temp(int t, double *pct_for_bar, char *disp, size_t displen) {
    if (t < 0) { snprintf(disp, displen, "N/A"); return; }
    *pct_for_bar = t * 100.0 / 90.0;
    snprintf(disp, displen, "%d\xB0" "C", t);
}

static void format_gb(unsigned long long bytes, char *out, size_t outlen) {
    snprintf(out, outlen, "%.1fG", bytes / (1024.0 * 1024.0 * 1024.0));
}

static double get_cpu_ghz(void) {
    /* (2026-11-14) cpufreq first: present on x86 and ARM alike, while
       /proc/cpuinfo has no "cpu MHz" line on ARM and some VMs (the screen
       showed 0.0GHz there). Both report the first CPU, as before. */
    char p[352], v[32];
    snprintf(p, sizeof(p), "%s/devices/system/cpu/cpufreq/policy0/scaling_cur_freq", g_sysfs);
    if (read_sysfs_word(p, v, sizeof(v)) && atol(v) > 0) return atol(v) / 1e6;   /* kHz */
    FILE *f = fopen("/proc/cpuinfo", "r");
    if (!f) return 0.0;
    char line[256];
    double mhz = 0.0;
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "cpu MHz", 7) == 0) {
            const char *colon = strchr(line, ':');
            if (colon) sscanf(colon + 1, "%lf", &mhz);
            break;
        }
    }
    fclose(f);
    return mhz / 1000.0;
}

/* --- Phase 2 sensors (v1.1) --- */

static double get_swap_percent(void) {
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f) return -1;
    char label[64]; long value;
    long swap_total = 0, swap_free = 0;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "%63s %ld", label, &value) == 2) {
            if (strcmp(label, "SwapTotal:") == 0) swap_total = value;
            else if (strcmp(label, "SwapFree:") == 0) swap_free = value;
        }
    }
    fclose(f);
    if (swap_total <= 0) return 0.0; /* no swap configured -- not an error */
    return 100.0 * (swap_total - swap_free) / swap_total;
}

/* Returns -1 if the path isn't mounted right now (e.g. a removable
   secondary drive unplugged) instead of guessing or crashing. */
/* (2026-11-14) a folder is a mountpoint if it sits on a different device than
   its parent (or is "/"). */
static int is_mountpoint(const char *path) {
    if (!path || !path[0]) return 0;
    struct stat here, up;
    char parent[300];
    if (stat(path, &here) != 0 || !S_ISDIR(here.st_mode)) return 0;
    snprintf(parent, sizeof(parent), "%s/..", path);
    if (stat(parent, &up) != 0) return 0;
    return here.st_dev != up.st_dev || here.st_ino == up.st_ino;
}

static double get_disk_percent(const char *path) {
    struct statvfs st;
    if (statvfs(path, &st) != 0) return -1;
    if (st.f_blocks == 0) return -1;
    return 100.0 * (st.f_blocks - st.f_bavail) / st.f_blocks;   /* what is kept back for the system is not free to you */
}

static double get_uptime_hours(void) {
    FILE *f = fopen("/proc/uptime", "r");
    if (!f) return 0.0;
    double up = 0.0;
    fscanf(f, "%lf", &up);
    fclose(f);
    return up / 3600.0;
}

/* Network throughput is delta-based, so it's computed exactly once per
   frame (regardless of how many elements reference it) into these cached
   globals -- calling the delta logic per-element would corrupt the deltas. */
static double g_net_down_kbps = 0, g_net_up_kbps = 0;

static void update_net_speed(void) {
    static unsigned long long prev_rx = 0, prev_tx = 0;
    static time_t prev_time = 0;
    unsigned long long rx = 0, tx = 0;
    FILE *f = fopen("/proc/net/dev", "r");
    if (f) {
        /* Sum every PHYSICAL interface (one with a real device behind it
           in /sys/class/net/<if>/device) -- this used to read only
           "wlp4s0", this machine's Wi-Fi, so on any other PC or over
           Ethernet NET_DOWN/NET_UP were silently always 0. Skips lo, VM
           bridges/veths and VPN tunnels (tun/wg), whose traffic would
           otherwise be counted twice. */
        char line[512];
        while (fgets(line, sizeof(line), f)) {
            char *colon = strchr(line, ':');
            if (!colon) continue;                     /* the two header lines */
            char *name = line;
            while (*name == ' ') name++;
            *colon = 0;
            char dev[300];
            if (snprintf(dev, sizeof(dev), "/sys/class/net/%s/device", name) >= (int)sizeof(dev)) continue;
            if (access(dev, F_OK) != 0) continue;
            unsigned long long r, t;
            if (sscanf(colon + 1, "%llu %*u %*u %*u %*u %*u %*u %*u %llu", &r, &t) == 2) { rx += r; tx += t; }
        }
        fclose(f);
    }
    time_t now = mono_now();
    double dt = prev_time > 0 ? difftime(now, prev_time) : 0;
    /* rx/tx are unsigned, so a counter RESET (interface reconnect/driver
       reload dropping them back near 0, not just the first-ever sample)
       must also be excluded, or (rx - prev_rx) wraps to near 2^64 and shows
       a nonsensical multi-million kbps reading for one tick. */
    if (dt > 0 && prev_rx > 0 && rx >= prev_rx && tx >= prev_tx) {
        g_net_down_kbps = (rx - prev_rx) / 1024.0 / dt;
        g_net_up_kbps = (tx - prev_tx) / 1024.0 / dt;
    } else if (dt > 0) {
        g_net_down_kbps = 0;
        g_net_up_kbps = 0;
    }
    prev_rx = rx; prev_tx = tx; prev_time = now;
}

/* Media info (song/artist/elapsed) via playerctl -- deliberately
   player-agnostic (works with Brave, Spotify, VLC, anything exposing
   MPRIS over D-Bus, confirmed for real against a real Brave YouTube
   Music tab: "brave.instanceNNNN" showed up in `playerctl -l` and
   metadata queries worked). One combined --format call per poll cycle
   (same once-per-frame pattern as update_net_speed() above) instead of
   3 separate playerctl invocations -- cheaper, and avoids the fields
   being read from 3 different, possibly-inconsistent snapshots in time.

   Delimiter is the ASCII Unit Separator (0x1F, "\x1f" in this C string
   literal -- a real byte, not bash escape syntax), not something
   printable like "|" -- verified necessary with a REAL title
   containing a literal "|" character ("Müneccim | YouTube Music"),
   which would have silently corrupted naive pipe-delimited parsing.

   playerctl's {{ position }}/{{ mpris:length }} format fields are in
   MICROSECONDS -- confirmed by direct testing, NOT the same unit as
   the separate `playerctl position` subcommand (which returns
   seconds) -- an easy, real mistake to make by assuming consistency
   instead of testing both. */
static char g_media_title[64] = "";
static char g_media_artist[48] = "";
static int g_media_playing = 0;       /* a player says "Playing" (a live stream has no moving time) */
static char g_media_elapsed[32] = ""; /* wide enough for even an absurdly long podcast (e.g. 9999:59/9999:59) -- -Wformat-truncation caught the original 16-byte buffer as theoretically too small, real warning, not ignored */

/* Real bug, direct report: "its also picking up a (56) which is just
   a bunch of notifications, needs to be ignored. it used to look nice
   before." Confirmed directly: for a YouTube live premiere,
   plasma-browser-integration's own richer title/artist extraction
   degrades to just the raw BROWSER TAB title ("(56) Real Title -
   YouTube") instead of the clean video title it normally extracts for
   regular VOD content -- "(56)" is Brave's own unread-notification-
   count badge prepended to the tab title, not anything about the
   video itself. Strips that leading "(<digits>) " badge and the
   trailing " - YouTube" tab-title suffix regardless of which player
   line it came from, so a degraded title still displays cleanly.
   (The missing artist/channel name for this specific content is a
   separate, real limitation -- confirmed via the full MPRIS metadata
   dump that NEITHER player source has a channel name available for
   this particular live stream, not something this function can
   invent from data that isn't there.) */
static void strip_browser_tab_noise(char *title) {
    if (title[0] == '(') {
        char *close = strchr(title, ')');
        if (close && close > title + 1 && close[1] == ' ') {
            int all_digits = 1;
            for (char *p = title + 1; p < close; p++) {
                if (!isdigit((unsigned char)*p)) { all_digits = 0; break; }
            }
            if (all_digits) memmove(title, close + 2, strlen(close + 2) + 1);
        }
    }
    /* (2026-11-11) Brave's own MPRIS player sends the tab title, e.g.
       "Reefer Man | YouTube Music" -- seen once the Plasma Integration
       extension's media controls are off (needed for next/previous). */
    static const char *const suffixes[] = {
        " | YouTube Music", " - YouTube Music", " | YouTube", " - YouTube", NULL };
    size_t len = strlen(title);
    for (int i = 0; suffixes[i]; i++) {
        size_t suflen = strlen(suffixes[i]);
        if (len > suflen && strcmp(title + len - suflen, suffixes[i]) == 0) {
            title[len - suflen] = 0;
            break;
        }
    }
}

static time_t g_media_skip_until = 0;   /* back-off after a hung player (see below) */

/* (2026-11-15) The back-off is shared through a tiny file: the GUI's
   --preview is a fresh process every 0.12-2 s (on its GUI thread), so an
   in-memory value never carried over and a hung player froze the app
   ~2 s per preview. Both the service and --preview read and write it.
   The value is mono_now() seconds (CLOCK_BOOTTIME, the same for every
   process); anything further out than the 30 s back-off is stale. */
static const char *media_skip_path(void) {
    static char path[256];
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    if (runtime && runtime[0]) snprintf(path, sizeof(path), "%s/g510lcd_media_skip", runtime);
    else snprintf(path, sizeof(path), "/tmp/g510-%u-media_skip", (unsigned)getuid());
    return path;
}

static void media_skip_load(void) {
    FILE *f = fopen(media_skip_path(), "r");
    if (!f) return;
    long long v;
    if (fscanf(f, "%lld", &v) == 1 && v > (long long)g_media_skip_until && v <= (long long)mono_now() + 30)
        g_media_skip_until = (time_t)v;
    fclose(f);
}

static void media_skip_save(void) {
    char tmp[300];
    snprintf(tmp, sizeof(tmp), "%s.%d", media_skip_path(), (int)getpid());
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "%lld\n", (long long)g_media_skip_until);
    if (fclose(f) == 0) rename(tmp, media_skip_path());
    else unlink(tmp);
}

static void update_media_info(void) {
    media_skip_load();
    if (mono_now() < g_media_skip_until) return;
    g_media_title[0] = 0;
    g_media_artist[0] = 0;
    g_media_elapsed[0] = 0;
    /* Real bug found and fixed (title/artist source): querying with no
       -p flag lets playerctl pick "the first available player" by its
       own priority order, which on this real KDE desktop picked
       Brave's own raw MPRIS export over KDE's plasma-browser-
       integration -- for the exact same YouTube Music tab, Brave's
       own export reported the generic page title ("YouTube Music", no
       song name) and an empty artist, while plasma-browser-integration
       reported the real song title, real artist, AND real album,
       confirmed side by side with `playerctl -p <name> metadata`.

       Second real bug found and fixed (position/length source): direct
       report -- "the timer never resets when a new song plays. it
       continues where it left off, total time also gets just added
       time." Confirmed by polling both players side by side while a
       YouTube Music playlist played: plasma-browser-integration's own
       `position`/`mpris:length` climbed PAST a single track's real
       duration (a "song" reporting position=9:46 against a
       length=11:05 that kept growing every poll) -- it doesn't cleanly
       reset those two fields between tracks in an autoplay
       playlist/mix. Meanwhile Brave's own raw MPRIS export (tied
       directly to the real underlying <video> element's currentTime/
       duration, not a derived value from the browser-integration
       bridge) stayed correctly bounded to the real per-track duration
       the whole time, confirmed over the same window.

       Fix: one single `-a` (all players) query instead of two, so this
       isn't 2x the subprocess/D-Bus cost. Title/artist still come from
       whichever line is plasma-browser-integration (best metadata,
       same reasoning as above) or the first line if that player isn't
       running. Position/length come from whichever line is NOT
       plasma-browser-integration (the raw player, tied to the actual
       media element) when one exists, else fall back to the same line
       used for title/artist -- correct for the common non-browser case
       (Spotify, VLC) where there's only one real source to begin with,
       already covered by bugcheck_media_sensors.py's real end-to-end
       test. */
    /* (2026-11-14) capped: a hung player (frozen browser tab) used to block
       this whole render loop -- LCD, clock, L-buttons -- for D-Bus's 25 s
       timeout per player. timeout(1) is coreutils, present everywhere. */
    FILE *p = popen("timeout -k 1 2 playerctl -a metadata --format "
                     "'{{ playerName }}\x1f{{ status }}\x1f{{ title }}\x1f{{ artist }}\x1f{{ position }}\x1f{{ mpris:length }}' 2>/dev/null", "r");
    if (!p) return;

    char title_buf[64] = "", artist_buf[48] = "";
    long pos_us = -1, len_us = -1;
    /* (2026-11-11) Ranked sources instead of "first line wins": with two
       players open (a paused one + the one actually playing) the LCD
       showed whichever playerctl listed first. Title: Playing beats not
       playing, then plasma-browser-integration (cleanest metadata).
       Time: Playing beats not playing, then a raw player (plasma's own
       position/length drift across autoplayed tracks -- see above). */
    int title_rank = -1, time_rank = -1;
    char line[2048]; /* was 256: a long (often non-Latin, multi-byte) title split the line and BOTH halves were dropped */
    while (fgets(line, sizeof(line), p)) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        char *player = line;
        char *status = strchr(player, '\x1f');
        if (!status) continue;
        *status = 0; status++;
        char *title = strchr(status, '\x1f');
        if (!title) continue;
        *title = 0; title++;
        char *artist = strchr(title, '\x1f');
        if (!artist) continue;
        *artist = 0; artist++;
        char *pos_str = strchr(artist, '\x1f');
        if (!pos_str) continue;
        *pos_str = 0; pos_str++;
        char *len_str = strchr(pos_str, '\x1f');
        if (!len_str) continue;
        *len_str = 0; len_str++;

        int is_plasma = (strcmp(player, "plasma-browser-integration") == 0);
        int playing = (strcmp(status, "Playing") == 0);
        int tr = playing * 2 + is_plasma;          /* title: playing first, then plasma */
        int mr = playing * 2 + !is_plasma;         /* time:  playing first, then raw player */

        if (title[0] && tr > title_rank) {
            strncpy(title_buf, title, sizeof(title_buf) - 1);
            title_buf[sizeof(title_buf) - 1] = 0;
            strip_browser_tab_noise(title_buf);
            strncpy(artist_buf, artist, sizeof(artist_buf) - 1);
            artist_buf[sizeof(artist_buf) - 1] = 0;
            title_rank = tr;
        }
        if (mr > time_rank) {
            pos_us = atol(pos_str);
            len_us = atol(len_str);
            time_rank = mr;
        }
    }
    /* (2026-11-14) 124 = timeout(1) had to kill playerctl: a player is hung.
       Don't stall the loop ~2 s on every update -- try again in 30 s. */
    int st = pclose(p);
    if (st != -1 && WIFEXITED(st) && WEXITSTATUS(st) == 124) {
        g_media_skip_until = mono_now() + 30;
        media_skip_save();
    }

    g_media_playing = title_rank >= 2;
    strncpy(g_media_title, title_buf, sizeof(g_media_title) - 1);
    strncpy(g_media_artist, artist_buf, sizeof(g_media_artist) - 1);
    if (time_rank >= 0 && pos_us >= 0 && len_us >= 0) {
        int pos_s = (int)(pos_us / 1000000);
        int len_s = (int)(len_us / 1000000);
        /* Real bug, direct report: on a YouTube "premiere" (a live
           broadcast, not a normal VOD), the elapsed display showed
           "0:15/34630872:22" (a nonsense ~65-YEAR total) then reset
           back to "0:15" and repeated -- a live stream has no real
           fixed duration, so whatever JS Infinity/NaN the page's
           <video>.duration reports for it is getting serialized into
           mpris:length as huge garbage, not a real length in seconds.
           The position reset is a second, separate symptom of the
           same root cause: a live stream's reported position is
           relative to an ever-shifting live buffer window, not a
           fixed-duration timeline, so "where it left off" genuinely
           isn't a stable concept the way it is for a normal track --
           not something fixable by smoothing on this end, since the
           browser itself doesn't track it that way.
           MEDIA_MAX_REASONABLE_LEN_S (24h) is a generous real upper
           bound for any genuine track/video length -- past that, the
           value is garbage, not just "a long podcast".

           Direct follow-up, confirmed with real measurement before
           changing anything: polled the browser's raw `position`
           directly for an actual live premiere every 2s -- it climbed
           8.7s -> 14.8s then DROPPED BACK to 1.5s and climbed again, a
           genuine ~15s reset cycle at the source, not anything on this
           end to smooth or fix. User independently noticed YouTube's
           own UI doesn't show a timer for this content either, and
           asked for the obvious correct fix: "if LIVE then no timer"
           -- showing just "LIVE" is honest; showing a jumpy resetting
           number next to it isn't. */
        #define MEDIA_MAX_REASONABLE_LEN_S (24 * 3600)
        if (len_s <= 0 || len_s > MEDIA_MAX_REASONABLE_LEN_S) {
            snprintf(g_media_elapsed, sizeof(g_media_elapsed), "LIVE");
        } else {
            snprintf(g_media_elapsed, sizeof(g_media_elapsed), "%d:%02d/%d:%02d",
                     pos_s / 60, pos_s % 60, len_s / 60, len_s % 60);
        }
    }
}

static void format_kbps(double kbps, char *out, size_t outlen) {
    if (kbps > 1024.0) snprintf(out, outlen, "%.1fM", kbps / 1024.0);
    else snprintf(out, outlen, "%.0fK", kbps);
}

/* --- layout --- */

#define ROW_CPU  1
#define ROW_RAM  28
#define ROW_VRAM 19
#define ROW_TEMP 10
#define BAR_H    4

#define LABEL_X  6
#define PCT_X    35
#define BAR_X1   62
#define BAR_X2   122
#define AMT_X    125

/* Slim, borderless bar: a 1px baseline marks full scale, a filled block
   on top shows the current value. No boxed outline (elegant, not "fat"). */
static void draw_slim_bar(g15canvas *c, int x1, int x2, int y, int h, int pct) {
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    g15r_drawLine(c, x1, y + h + 1, x2, y + h + 1, G15_COLOR_BLACK);
    int fill_x2 = x1 + (int)((x2 - x1) * (pct / 100.0));
    if (fill_x2 > x1) {
        g15r_pixelBox(c, x1, y, fill_x2, y + h, G15_COLOR_BLACK, 1, G15_PIXEL_FILL);
    }
}

/* Labels: Eurostile Bold (custom-converted, matches original G510 look).
   Numbers: the library's own built-in bitmap font -- it was purpose-built
   for this exact tiny resolution, so it stays legible where converted
   TTFs keep garbling at 6-8px. */
static g15font *label_font = NULL;

#define LABEL_Y_OFFSET 3 /* Eurostile's metrics sit higher than the number font's */

/* PROJECT_DIR is passed at compile time by install.sh/rebuild.sh
   (-DPROJECT_DIR='"'$DIR'"') so this file doesn't hardcode a username
   or a specific checkout location. Both scripts always pass it, so
   there's no real case where a fallback value is needed -- and a
   fallback would have to be either someone's actual real path (which
   defeats the whole point) or a made-up one that fails in a confusing
   way at runtime. Failing loudly at COMPILE time instead: hand-compile
   this file directly and you get a clear error telling you what to do,
   not a silently-wrong path or a random "file not found" later. */
#ifndef PROJECT_DIR
#error "PROJECT_DIR not defined -- compile via install.sh or scripts/rebuild.sh, or pass -DPROJECT_DIR='\"/your/checkout/path\"' yourself"
#endif
/* Checks ~/.local/share/g510-lcd/fonts/ first (always user-writable,
   works identically whether this binary is a dev checkout or a real
   package under root-owned /usr/lib/g510-lcd) before falling back to
   the PROJECT_DIR-relative path (keeps working for anyone who already
   has their converted font sitting in a dev checkout, no migration
   needed -- the fallback is permanent, not a one-time transition).
   Can't ship the font itself either way (commercial license), so this
   doesn't remove the manual conversion step -- it just means that
   step no longer needs sudo for a packaged install. */
#define FONT_PATH_FALLBACK PROJECT_DIR "/fonts/lcd-label-8.fnt"
/* font_path() itself is defined further down, right after data_dir()
   -- it calls data_dir(), which needs to exist first. */

/* Your own custom-screens config and imported images live under
   ~/.local/share/g510-lcd, independent of where the program itself is
   installed from (a dev checkout via install.sh, or a real package
   under a fixed /usr/lib/g510-lcd) -- so a package upgrade (root-owned,
   read-only /usr/lib) never touches what you've actually configured.
   Mirrors button_log_path() in g510_lcd_buttons.c. On first run after
   upgrading from a version that stored these directly under
   PROJECT_DIR, migrate the old files over once rather than silently
   showing "not configured" on a screen that was actually already set
   up -- migrate_file_if_needed()/migrate_dir_if_needed() are no-ops
   whenever there's nothing old to migrate (a real package install,
   or a dev checkout that's already been migrated once). */
/* Plain mkdir() only creates one level -- ~/.local/share doesn't
   necessarily exist yet on every system (confirmed the hard way: an
   isolated test with a fresh, empty $HOME silently failed to create
   ~/.local/share/g510-lcd because mkdir() can't create the missing
   ~/.local and ~/.local/share parents in one call). Walks the path
   one "/"-separated component at a time, creating each as needed. */
static void mkdir_p(const char *path) {
    char tmp[256];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    mkdir(tmp, 0755);
}

static void migrate_file_if_needed(const char *old_path, const char *new_path) {
    FILE *already = fopen(new_path, "r");
    if (already) { fclose(already); return; }
    FILE *src = fopen(old_path, "r");
    if (!src) return;
    FILE *dst = fopen(new_path, "w");
    if (!dst) { fclose(src); return; }
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), src)) > 0) fwrite(buf, 1, n, dst);
    fclose(src);
    fclose(dst);
}

static void migrate_dir_if_needed(const char *old_dir, const char *new_dir) {
    DIR *d = opendir(old_dir);
    if (!d) return;
    mkdir_p(new_dir);
    struct dirent *entry;
    while ((entry = readdir(d)) != NULL) {
        if (entry->d_name[0] == '.') continue;
        char old_path[512], new_path[512];
        snprintf(old_path, sizeof(old_path), "%s/%s", old_dir, entry->d_name);
        snprintf(new_path, sizeof(new_path), "%s/%s", new_dir, entry->d_name);
        migrate_file_if_needed(old_path, new_path);
    }
    closedir(d);
}

static const char *data_dir(void) {
    static char dir[200];
    static int ready = 0;
    if (!ready) {
        const char *home = getenv("HOME");
        snprintf(dir, sizeof(dir), "%s/.local/share/g510-lcd", home ? home : "/tmp");
        mkdir_p(dir);

        char old_screens[256], new_screens[256];
        snprintf(old_screens, sizeof(old_screens), "%s/custom_screens.txt", PROJECT_DIR);
        snprintf(new_screens, sizeof(new_screens), "%s/custom_screens.txt", dir);
        migrate_file_if_needed(old_screens, new_screens);

        char old_images[256], new_images[256];
        snprintf(old_images, sizeof(old_images), "%s/custom_screen_images", PROJECT_DIR);
        snprintf(new_images, sizeof(new_images), "%s/custom_screen_images", dir);
        migrate_dir_if_needed(old_images, new_images);

        ready = 1;
    }
    return dir;
}

static const char *font_path(void) {
    static char path[256];
    snprintf(path, sizeof(path), "%s/fonts/lcd-label-8.fnt", data_dir());
    FILE *f = fopen(path, "rb");
    if (f) { fclose(f); return path; }
    return FONT_PATH_FALLBACK;
}

/* Second-tier fallback: a genuinely clean, SIL-OFL-licensed font
   (fonts/source-ttf/FALLBACK.ttf, converted to lcd-label-8-fallback.fnt
   by install.sh/scripts/rebuild.sh) used only if the primary font at
   font_path() is missing, unparseable, or fails label_font_is_sane()
   (see font_sanity.h). Same data_dir()-then-PROJECT_DIR resolution
   order as font_path() itself. */
#define FALLBACK_FONT_PATH_FALLBACK PROJECT_DIR "/fonts/lcd-label-8-fallback.fnt"

static const char *fallback_font_path(void) {
    static char path[256];
    snprintf(path, sizeof(path), "%s/fonts/lcd-label-8-fallback.fnt", data_dir());
    FILE *f = fopen(path, "rb");
    if (f) { fclose(f); return path; }
    return FALLBACK_FONT_PATH_FALLBACK;
}

static const char *custom_screens_path(void) {
    static char path[256];
    snprintf(path, sizeof(path), "%s/custom_screens.txt", data_dir());
    return path;
}

/* An optional secondary drive for the DISK_SECONDARY_PCT sensor. (2026-11-14)
   Its mount folder is a one-line setting file, <data dir>/secondary_disk,
   written by the app when that sensor is added (it asks for the folder).
   It used to be a compile-time drive label plus the /run/media/$USER/
   convention, which only fit the original machine (and Debian/Ubuntu
   mount under /media/$USER). No setting or no such folder -> "N/A". */
static const char *disk_secondary_path(void) {
    static char path[256];
    char cfg[300];
    snprintf(cfg, sizeof(cfg), "%s/secondary_disk", data_dir());
    path[0] = 0;
    FILE *f = fopen(cfg, "r");
    if (f) {
        if (fgets(path, sizeof(path), f)) path[strcspn(path, "\r\n")] = 0;
        fclose(f);
    }
    return path;
}

/* label_font is only NULL when the commercially-licensed custom font
   (see main()) couldn't be loaded -- no font conversion done yet, or a
   fresh package install with nothing configured. Rather than refuse to
   run at all, every label falls back to libg15render's own built-in
   G15_TEXT_SMALL renderer, already used everywhere else in this file
   for non-label text. libg15render has no public API to measure that
   stock font's rendered width/height the way g15r_testG15FontWidth()
   does for a loaded custom font, so the fallback numbers below are a
   fixed approximation, not a real measurement -- layout is a few px
   off at worst in this mode, which is an acceptable tradeoff for "runs
   with no font at all" vs. the previous behaviour of not running. */
#define FALLBACK_LABEL_CHAR_W 5
#define FALLBACK_LABEL_HEIGHT 8

static int label_text_width(const char *label) {
    return label_font ? g15r_testG15FontWidth(label_font, (char*)label)
                       : (int)strlen(label) * FALLBACK_LABEL_CHAR_W;
}

static int label_text_height(void) {
    return label_font ? label_font->font_height : FALLBACK_LABEL_HEIGHT;
}

static void draw_label(g15canvas *c, int x, int y, const char *label) {
    if (label_font) {
        g15r_G15FontRenderString(c, label_font, (char*)label, 0, x, y + LABEL_Y_OFFSET, G15_COLOR_BLACK, 0);
    } else {
        g15r_renderString(c, (unsigned char*)label, 0, G15_TEXT_SMALL, x, y);
    }
}

/* Real bugs found by direct user testing: (1) long value text (a real
   song title) ran straight off the visible screen edge with no
   fallback -- "theres no fallback plan for when the text is too long.
   it just exits screen"; (2) the GUI's drag hit-box for that same text
   was a fixed +30px guess (see the old bounds-sidecar code below),
   nowhere near covering a real long title -- "the blue bars... dont
   contain the whole variable element(name)".

   Root cause of BOTH: g15r_testG15FontWidth() (the library's only
   width-query function) only works on a LOADED CUSTOM g15font like
   label_font -- confirmed by re-checking /usr/include/libg15render.h,
   not assumed -- it has no equivalent for the BUILT-IN G15_TEXT_SMALL/
   MED/LARGE/HUGE fonts that sensor values and freeform text actually
   render with. This measures those by rendering to a throwaway
   scratch canvas and scanning for the rightmost lit pixel -- the same
   render-and-scan technique already used elsewhere in this project
   (the clock face's roman-numeral positions), not a new invented
   hack. */
/* (2026-11-10) Same result, a fraction of the cost: this runs several
   times per element per frame (and once per character while
   truncating), and used to set up a whole new canvas each time --
   g15r_initCanvas() starts a FreeType library -- then call
   g15r_getPixel() on all 6,880 pixels. Now one scratch canvas is
   initialised once and only its pixel buffer is cleared, and the scan
   reads the packed buffer (row-major, 20 bytes per 160-px row, bit 7 =
   leftmost pixel -- the same layout dump_to_lcd_format() reads) from
   the right, stopping at the first column byte with anything lit. */
static int measure_builtin_text_width(const char *s, int font_size) {
    if (!s[0]) return 0;
    static g15canvas scratch;          /* deliberately never freed: one per process */
    static int ready = 0;
    if (!ready) { g15r_initCanvas(&scratch); ready = 1; }
    memset(scratch.buffer, 0, sizeof(scratch.buffer));
    g15r_renderString(&scratch, (unsigned char*)s, 0, font_size, 0, 0);
    const int row_bytes = G15_LCD_WIDTH / 8;
    for (int b = row_bytes - 1; b >= 0; b--) {
        unsigned char col = 0;
        for (int y = 0; y < G15_LCD_HEIGHT; y++) col |= scratch.buffer[y * row_bytes + b];
        if (col) {
            int bit = 0;                  /* lowest set bit = rightmost lit pixel in this byte */
            while (!(col & (1u << bit))) bit++;
            return b * 8 + (7 - bit) + 1;
        }
    }
    return 0;
}

/* Truncates `s` in place (a single trailing '.' marks a real cut, not
   a rendering glitch) until it measures at or under `max_w` pixels at
   `font_size`. No-op if it already fits. Cheap: measuring shrinks by
   one character each try, and these strings are at most a few dozen
   characters (SENSOR value buffers are 32 bytes, freeform TEXT content
   is 48). */
/* Truncation math is exact (verified by direct stress-testing across
   every font size and a wide range of avail/unicode inputs -- never
   measured a single pixel past max_w), but exact-to-the-edge still
   reads as "touching/going off the screen" on a real physical LCD.
   A few px of breathing room makes a truncated value look deliberately
   cut off, not broken. */
#define TEXT_EDGE_MARGIN 3

static void truncate_builtin_text(char *s, int font_size, int max_w) {
    if (max_w < 0) max_w = 0;
    if (measure_builtin_text_width(s, font_size) <= max_w) return;
    int len = (int)strlen(s);
    while (len > 0) {
        len--;
        s[len] = '.';
        s[len + 1] = 0;
        if (measure_builtin_text_width(s, font_size) <= max_w) return;
    }
    s[0] = 0; /* not even one character + '.' fits -- genuinely no room, show nothing rather than garbage */
}

static void draw_row(g15canvas *c, int y, const char *label, int pct,
                      const char *pct_str, const char *amount, int pct_y_nudge) {
    draw_label(c, LABEL_X, y, label);
    g15r_renderString(c, (unsigned char*)pct_str, 0, G15_TEXT_SMALL, PCT_X, y + pct_y_nudge);
    draw_slim_bar(c, BAR_X1, BAR_X2, y, BAR_H, pct);
    if (amount) {
        g15r_renderString(c, (unsigned char*)amount, 0, G15_TEXT_SMALL, AMT_X, y);
    }
}

static const char *screen_state_path(void) {
    static char path[256];
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    snprintf(path, sizeof(path), "%s/g510lcd_screen", runtime ? runtime : "/tmp");
    return path;
}

static int read_screen(void) {
    /* (2026-11-14) the buttons listener rewrites this file in place, so a
       read can land between its truncate and its write and see nothing:
       keep the last good value then, instead of flashing screen 0 (which
       also stopped and restarted the audio capture). The file is recreated
       empty if deleted (see screen_watch_add), which also keeps the last
       screen; only a fresh start begins at home. */
    static int last = HOME_SCREEN;
    FILE *f = fopen(screen_state_path(), "r");
    if (!f) return last = HOME_SCREEN;
    int s;
    if (fscanf(f, "%d", &s) == 1) last = s;
    fclose(f);
    return last;
}

/* Screen 0: the original built-in stats screen. Pulled into its own
   function (was inline in main()) so --preview can render it through the
   exact same code path as the live loop. */
static int max_temp_seen = 0; /* highest temp observed since this program started */

static void draw_stats_screen(g15canvas *canvas) {
    double cpu_pct = get_cpu_percent();
    char cpu_str[16], cpu_ghz_str[16];
    snprintf(cpu_str, sizeof(cpu_str), "%3d%%", (int)(cpu_pct + 0.5));
    snprintf(cpu_ghz_str, sizeof(cpu_ghz_str), "%.1fGHz", get_cpu_ghz());
    draw_row(canvas, ROW_CPU, "CPU", (int)cpu_pct, cpu_str, cpu_ghz_str, 0);

    long ram_used_kb, ram_total_kb;
    get_ram_kb(&ram_used_kb, &ram_total_kb);
    int ram_pct = ram_total_kb > 0 ? (int)(100.0 * ram_used_kb / ram_total_kb) : 0;
    char ram_pct_str[16], ram_amt_str[16];
    snprintf(ram_pct_str, sizeof(ram_pct_str), "%3d%%", ram_pct);
    snprintf(ram_amt_str, sizeof(ram_amt_str), "%.1fG", ram_used_kb / (1024.0 * 1024.0));
    draw_row(canvas, ROW_RAM, "RAM", ram_pct, ram_pct_str, ram_amt_str, 0);

    unsigned long long vram_used, vram_total;
    get_vram_bytes(&vram_used, &vram_total);
    int vram_pct = vram_total > 0 ? (int)(100.0 * vram_used / vram_total) : 0;
    char vram_pct_str[16], vram_amt_str[16];
    if (vram_total) {
        snprintf(vram_pct_str, sizeof(vram_pct_str), "%3d%%", vram_pct);
        format_gb(vram_used, vram_amt_str, sizeof(vram_amt_str));
    } else {   /* iGPU / driver without VRAM info */
        snprintf(vram_pct_str, sizeof(vram_pct_str), "N/A");
        vram_amt_str[0] = 0;
    }
    draw_row(canvas, ROW_VRAM, "VRAM", vram_pct, vram_pct_str, vram_amt_str, 0);

    int temp_c = get_cpu_temp_c();
    if (temp_c > max_temp_seen) max_temp_seen = temp_c;
    char temp_str[16], temp_max_str[16];
    if (temp_c < 0) snprintf(temp_str, sizeof(temp_str), "N/A");
    else snprintf(temp_str, sizeof(temp_str), "%d" "\xB0" "C", temp_c);
    if (max_temp_seen <= 0) temp_max_str[0] = 0;
    else snprintf(temp_max_str, sizeof(temp_max_str), "MAX %d" "\xB0" "C", max_temp_seen);
    /* temp bar: use % of a 0-90C scale just to give a visual sense of magnitude */
    int temp_pct = temp_c > 0 ? (temp_c * 100 / 90) : 0;
    draw_row(canvas, ROW_TEMP, "TEMP", temp_pct, temp_str, temp_max_str, 1);
}

/* Screen 1: a simple large clock. New screens go here -- L1 cycles
   through however many screens NUM_SCREENS (in g510_lcd_buttons.c)
   currently accounts for. */
/* Square-ish frame with rounded corners (g15r_drawRoundBox, not a
   plain pixelBox) -- direct refinement request: "the clock is too
   rough, i want rounded corners a bit". Position/size still grounded
   in the real measured empty space (rendered --preview, scanned pixel
   data: text ends at x=92, so x1=107 leaves a real 15px gap, not
   guessed) but grown from the first pass's 36x36 to 40x40 -- fitting
   3-character roman numerals (XII/III measured at 11px wide) AND
   clearly-separated hands needed more room than the original size
   had, confirmed by the numeral-position math below actually working
   out with real margins, not by eyeballing it. */
#define CLOCK_FACE_X1 107
#define CLOCK_FACE_Y1 1
#define CLOCK_FACE_X2 147
#define CLOCK_FACE_Y2 41
#define CLOCK_FACE_CX ((CLOCK_FACE_X1 + CLOCK_FACE_X2) / 2)
#define CLOCK_FACE_CY ((CLOCK_FACE_Y1 + CLOCK_FACE_Y2) / 2)

/* Hand-drawn I/V/X strokes -- direct refinement request: "could we do
   the roman numerals JUST A BIT SMALLER?". G15_TEXT_SMALL (used for
   the first pass) is already the smallest built-in bitmap font this
   library ships (confirmed: only SMALL/MED/LARGE/HUGE exist, checked
   the header) -- there's no smaller size to ask it for. Roman
   numerals only ever need three shapes (I/V/X), each a trivial
   straight-line composition, so drawing them directly with
   g15r_drawLine at a chosen size is both smaller AND crisper on a
   1-bit display than shrinking a bitmap or antialiased TTF glyph
   would be (no half-lit pixels to go muddy at tiny sizes). */
#define ROMAN_GLYPH_H 4

static int roman_glyph_width(char ch) {
    return (ch == 'I') ? 1 : 3;
}

static void draw_roman_glyph(g15canvas *c, char ch, int x, int y) {
    switch (ch) {
        case 'I':
            g15r_drawLine(c, x, y, x, y + ROMAN_GLYPH_H - 1, G15_COLOR_BLACK);
            break;
        case 'V':
            g15r_drawLine(c, x, y, x + 1, y + ROMAN_GLYPH_H - 1, G15_COLOR_BLACK);
            g15r_drawLine(c, x + 2, y, x + 1, y + ROMAN_GLYPH_H - 1, G15_COLOR_BLACK);
            break;
        case 'X':
            g15r_drawLine(c, x, y, x + 2, y + ROMAN_GLYPH_H - 1, G15_COLOR_BLACK);
            g15r_drawLine(c, x + 2, y, x, y + ROMAN_GLYPH_H - 1, G15_COLOR_BLACK);
            break;
    }
}

/* cx/cy = the numeral's own center point (same 12px-radius circle
   used before) -- computes the real composed width from the actual
   glyphs being drawn (1px gap between characters) so it's centered
   exactly, not approximated. */
static void draw_roman_numeral(g15canvas *c, const char *s, int cx, int cy) {
    int len = (int)strlen(s);
    int w = 0;
    for (int i = 0; i < len; i++) {
        w += roman_glyph_width(s[i]);
        if (i < len - 1) w += 1;
    }
    int x = cx - w / 2;
    int y = cy - ROMAN_GLYPH_H / 2;
    for (int i = 0; i < len; i++) {
        draw_roman_glyph(c, s[i], x, y);
        x += roman_glyph_width(s[i]) + 1;
    }
}

static void draw_analog_clock(g15canvas *c, struct tm *t) {
    g15r_drawRoundBox(c, CLOCK_FACE_X1, CLOCK_FACE_Y1, CLOCK_FACE_X2, CLOCK_FACE_Y2, 0, G15_COLOR_BLACK);

    /* Roman numerals at 12/3/6/9 -- direct request: "some roman
       numerals at 12 3 6 9 oclock", later refined ("JUST A BIT
       SMALLER") to these hand-drawn I/V/X strokes -- see
       draw_roman_numeral above. Each numeral is centered on its own
       point on the same 12px-radius circle used since the first pass. */
    draw_roman_numeral(c, "XII", CLOCK_FACE_CX, CLOCK_FACE_CY - 12);
    draw_roman_numeral(c, "III", CLOCK_FACE_CX + 12, CLOCK_FACE_CY);
    draw_roman_numeral(c, "VI",  CLOCK_FACE_CX, CLOCK_FACE_CY + 12);
    draw_roman_numeral(c, "IX",  CLOCK_FACE_CX - 12, CLOCK_FACE_CY);

    /* Small tick marks at the other 8 hours -- direct request: "with
       small lines in between". Same angle convention as the hands
       (0 = 12 o'clock, clockwise), radius 15-18 -- inside the rounded
       frame (half-side 20) but clear of the numeral zone (numeral
       centers sit at radius 12, half-height ~2.5, so nothing there
       extends past radius ~15). Skips hours 12/3/6/9 -- already
       labeled with numerals, a tick there would just clutter them. */
    for (int hour = 1; hour <= 12; hour++) {
        if (hour == 12 || hour == 3 || hour == 6 || hour == 9) continue;
        double angle = (hour / 12.0) * 2 * M_PI;
        int x1 = CLOCK_FACE_CX + (int)round(sin(angle) * 15);
        int y1 = CLOCK_FACE_CY - (int)round(cos(angle) * 15);
        int x2 = CLOCK_FACE_CX + (int)round(sin(angle) * 18);
        int y2 = CLOCK_FACE_CY - (int)round(cos(angle) * 18);
        g15r_drawLine(c, x1, y1, x2, y2, G15_COLOR_BLACK);
    }

    /* Hands -- lengths kept clearly under the numeral radius (12) so
       neither hand ever visually overlaps a numeral, including at
       :15/:45 (minute hand pointing exactly at III/IX) or 3:00/9:00
       (hour hand pointing exactly at III/IX). No second hand --
       deliberately simple on a square this small. */
    double minute_angle = (t->tm_min / 60.0) * 2 * M_PI;
    double hour_angle = ((t->tm_hour % 12) + t->tm_min / 60.0) / 12.0 * 2 * M_PI;

    int minute_len = 9, hour_len = 6;
    int mx = CLOCK_FACE_CX + (int)round(sin(minute_angle) * minute_len);
    int my = CLOCK_FACE_CY - (int)round(cos(minute_angle) * minute_len);
    int hx = CLOCK_FACE_CX + (int)round(sin(hour_angle) * hour_len);
    int hy = CLOCK_FACE_CY - (int)round(cos(hour_angle) * hour_len);

    g15r_drawLine(c, CLOCK_FACE_CX, CLOCK_FACE_CY, mx, my, G15_COLOR_BLACK);
    g15r_drawLine(c, CLOCK_FACE_CX, CLOCK_FACE_CY, hx, hy, G15_COLOR_BLACK);
    g15r_drawCircle(c, CLOCK_FACE_CX, CLOCK_FACE_CY, 1, 1, G15_COLOR_BLACK);
}

static void draw_clock_screen(g15canvas *c) {
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    char time_str[16], date_str[32];
    strftime(time_str, sizeof(time_str), "%H:%M:%S", t);
    strftime(date_str, sizeof(date_str), "%A, %d %B", t);

    /* Direct request: "move the digital clock a bit down and the date
       a bit up so theyre not so far away from eachother". Measured the
       real gap first (rendered --preview, scanned lit pixel rows in
       the left/digital-clock column): time occupied rows 8-14, date
       rows 30-35, a 15px empty gap between them (rows 15-29). Moved
       each 4px toward the other -- time to y=12 (rows 12-18), date to
       y=26 (rows 26-31) -- shrinking the gap to 7px while staying well
       clear of the screen edges (top/bottom) and each other. */
    g15r_G15FPrint(c, time_str, 20, 12, G15_TEXT_LARGE, G15_JUSTIFY_LEFT, G15_COLOR_BLACK, 0);
    g15r_renderString(c, (unsigned char*)date_str, 0, G15_TEXT_SMALL, 10, 26);
    draw_analog_clock(c, t);
}

/* --- Custom Screens (v1.1): user-built dashboards for L2-L5 --- */

typedef struct {
    const char *key;    /* used in custom_screens.txt and the GUI dropdown */
    const char *label;  /* short on-screen label (fits the tiny font) */
    int is_percent;      /* naturally 0-100 -- bar-capable, no scale guessing */
    int is_temp;          /* temperature in C -- bar-capable via the existing 0-90C convention */
    int auto_center;    /* horizontally centered on the display instead of
                            anchored at the element's configured x -- direct
                            request: "id like the song name and artist always
                            auto centre, text lenghts differ from song to
                            song" (a fixed x can't center text whose width
                            changes every track). Also on for MEDIA_ELAPSED:
                            once a live stream started showing "LIVE" alone
                            instead of a full "0:15/4:30" string, the fixed
                            x position (sized for the longer string) left it
                            looking off-center -- "LIVE is not centered
                            correctly". Left unset (0, C's default for a
                            trailing struct initializer field) on every
                            other row below on purpose. */
} sensor_def_t;

static const sensor_def_t SENSORS[] = {
    {"CPU_PCT", "CPU", 1, 0, 0},
    {"CPU_GHZ", "GHZ", 0, 0, 0},
    {"CPU_TEMP", "TEMP", 0, 1, 0},
    {"RAM_PCT", "RAM", 1, 0, 0},
    {"RAM_AMOUNT", "AMT", 0, 0, 0},
    {"VRAM_PCT", "VRAM", 1, 0, 0},
    {"VRAM_AMOUNT", "AMT", 0, 0, 0},
    {"MAXTEMP", "MAXT", 0, 1, 0},
    {"GPU_PCT", "GPU", 1, 0, 0},
    {"GPU_EDGE_TEMP", "EDGE", 0, 1, 0},
    {"GPU_HOTSPOT_TEMP", "HOT", 0, 1, 0},
    {"GPU_VRAM_TEMP", "VMEM", 0, 1, 0},
    {"SWAP_PCT", "SWAP", 1, 0, 0},
    {"DISK_ROOT_PCT", "DISK", 1, 0, 0},
    {"DISK_SECONDARY_PCT", "DSK2", 1, 0, 0},
    {"UPTIME", "UPTM", 0, 0, 0},
    {"NET_DOWN", "DOWN", 0, 0, 0},
    {"NET_UP", "UPLD", 0, 0, 0},
    /* Direct request: "when selected, i dont want them to say time:
       xx:xx or date : xxxx / drop the lables" -- an empty label is
       safe here without any new code path: label_text_width("") is 0
       (g15r_testG15FontWidth loops zero characters), draw_label("")
       renders nothing, and value_x = el->x + 0 + 4 just leaves a
       small natural margin instead of "TIME "/"DATE " prefixing the
       actual value. */
    {"TIME", "", 0, 0, 0},
    {"DATE", "", 0, 0, 0},
    /* Empty labels, same reasoning as TIME/DATE above -- the content
       itself (a song title, an artist name, "1:23/3:45") is already
       self-descriptive, and every pixel matters on this screen. */
    {"MEDIA_TITLE",       "",    0, 0, 1},
    {"MEDIA_ARTIST",      "",    0, 0, 1},
    {"MEDIA_ELAPSED", "", 0, 0, 1},
    {"MB_TEMP1", "MB1", 0, 1, 0},
    {"MB_TEMP2", "MB2", 0, 1, 0},
    {"MB_TEMP3", "MB3", 0, 1, 0},
    {"MB_TEMP4", "MB4", 0, 1, 0},
    {"MB_TEMP5", "MB5", 0, 1, 0},
    {"MB_TEMP6", "MB6", 0, 1, 0},
};

/* FanPilot sensors (2026-11-14). FanPilot (separate project, the fan-control
   service) rewrites /run/fanpilot/sensors.tsv once a second with every sensor
   it knows under a friendly name, plus fan RPM and duty -- things this program
   can't see itself. Format (tab-separated, one header line):
       # fanpilot-sensors 1 <unix-time>
       <key> <kind: temp|rpm|pct> <short label, <=4 chars> <long label> <value or empty>
   A custom-screen element uses it as sensor=FP:<key>. Full reference:
   docs/FANPILOT_SENSORS.md. Limits (2026-11-16, made roomy for any PC): up to
   FP_MAX rows -- FanPilot writes temperatures first and fans last, so a PC
   with many drives/DIMMs/GPUs must never lose its fan rows to a small cap --
   lines up to 510 bytes plus the newline (a CRLF's \r counts), keys up to
   47 bytes, short labels cut to 4 characters. Missing file, wrong
   version or a timestamp older than FP_MAX_AGE (FanPilot stopped) -> "N/A";
   nothing here ever blocks or fails hard, so without FanPilot the LCD behaves
   exactly as before. Read at most once per second (the file is on tmpfs). */
static const char *g_fanpilot_path = "/run/fanpilot/sensors.tsv"; /* tests point this elsewhere */
#define FP_MAX 256
#define FP_MAX_AGE 15  /* FanPilot rewrites every tick; its interval may be set up to 5 s */
typedef struct {
    char key[48];
    char kind[8];
    char shortl[20];   /* 4 characters, up to 4 bytes each in UTF-8 */
    char label[64];
    double value;
    int has_value;
} fp_row_t;
static fp_row_t g_fp[FP_MAX];
static sensor_def_t g_fp_defs[FP_MAX];
static int g_fp_count = 0;
static time_t g_fp_loaded = 0;

/* copy field [start, end) into dst, always NUL-terminated */
static void fp_copy(char *dst, size_t dstlen, const char *start, const char *end) {
    size_t n = (size_t)(end - start);
    if (n >= dstlen) n = dstlen - 1;
    memcpy(dst, start, n);
    dst[n] = 0;
}

static void fanpilot_load(int force) {
    time_t now = time(NULL);
    if (!force && now == g_fp_loaded) return;
    g_fp_loaded = now;
    g_fp_count = 0;
    FILE *f = fopen(g_fanpilot_path, "r");
    if (!f) return;
    char line[512];
    int version = 0;
    long long stamp = 0;
    if (!fgets(line, sizeof(line), f)
        || sscanf(line, "# fanpilot-sensors %d %lld", &version, &stamp) != 2
        || version != 1 || stamp < 0 || stamp > (long long)now + FP_MAX_AGE
        || (long long)now - stamp > FP_MAX_AGE) {
        fclose(f);
        return;
    }
    while (g_fp_count < FP_MAX && fgets(line, sizeof(line), f)) {
        /* Length from what fgets stored, not strchr: a stray NUL byte must not
           make a normal line look over-long (which used to swallow the NEXT
           line too). A last line without '\n' at end of file is fine. */
        size_t len = strlen(line);
        int complete = len > 0 && line[len - 1] == '\n';
        if (!complete && len == sizeof(line) - 1 && !feof(f)) {
            int ch;                     /* over-long line: skip the rest of it */
            while ((ch = fgetc(f)) != EOF && ch != '\n') {}
            continue;
        }
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = 0;
        const char *field[5];
        const char *ends[5];
        const char *p = line;
        int n = 0;
        while (n < 5) {
            field[n] = p;
            const char *tab = strchr(p, '\t');
            ends[n] = tab ? tab : p + strlen(p);
            n++;
            if (!tab) break;
            p = tab + 1;
        }
        if (n != 5 || *ends[4] == '\t' || ends[0] == field[0]) continue;   /* exactly 5 fields */
        if ((size_t)(ends[0] - field[0]) >= sizeof(g_fp[0].key)) continue;  /* never truncate a key */
        fp_row_t *r = &g_fp[g_fp_count];
        fp_copy(r->key, sizeof(r->key), field[0], ends[0]);
        fp_copy(r->kind, sizeof(r->kind), field[1], ends[1]);
        /* the LCD has room for a 4-character label (FanPilot never writes more).
           Cut after 4 UTF-8 characters, never inside one -- the app cuts the
           same way (Python str[:4]). */
        {
            const char *e = field[2];
            int chars = 0;
            while (e < ends[2]) {
                if (((unsigned char)*e & 0xC0) != 0x80) {   /* first byte of a character */
                    if (chars == 4) break;
                    chars++;
                }
                e++;
            }
            fp_copy(r->shortl, sizeof(r->shortl), field[2], e);
        }
        fp_copy(r->label, sizeof(r->label), field[3], ends[3]);
        char val[32];
        fp_copy(val, sizeof(val), field[4], ends[4]);
        char *endp = NULL;
        r->value = strtod(val, &endp);
        r->has_value = val[0] && endp && *endp == 0 && isfinite(r->value) && fabs(r->value) < 1e6;
        if (strcmp(r->kind, "temp") && strcmp(r->kind, "rpm") && strcmp(r->kind, "pct")) continue;
        sensor_def_t *d = &g_fp_defs[g_fp_count];
        d->key = r->key;
        d->label = r->shortl;
        d->is_percent = strcmp(r->kind, "pct") == 0;
        d->is_temp = strcmp(r->kind, "temp") == 0;
        d->auto_center = 0;
        g_fp_count++;
    }
    fclose(f);
}

static int fanpilot_index(const char *fp_key) {
    fanpilot_load(0);
    for (int i = 0; i < g_fp_count; i++)
        if (strcmp(g_fp[i].key, fp_key) == 0) return i;
    return -1;
}

/* `--sensors`: what FanPilot currently offers (sensor=FP:<key>) */
static void print_fanpilot_report(void) {
    /* Most users don't have FanPilot: say nothing about it unless its file exists. */
    if (access(g_fanpilot_path, F_OK) != 0) return;
    fanpilot_load(1);
    printf("\nFanPilot : ");
    if (!g_fp_count) {
        printf("not running / no fresh %s -> FP: sensors show N/A\n", g_fanpilot_path);
        return;
    }
    printf("%d sensors from %s (use as sensor=FP:<key>)\n", g_fp_count, g_fanpilot_path);
    for (int i = 0; i < g_fp_count; i++) {
        printf("           %-24s %-4s %-28s ", g_fp[i].key, g_fp[i].shortl, g_fp[i].label);
        if (g_fp[i].has_value)
            printf("%.1f %s\n", g_fp[i].value,
                   !strcmp(g_fp[i].kind, "temp") ? "C" : !strcmp(g_fp[i].kind, "pct") ? "%" : "rpm");
        else
            printf("N/A\n");
    }
}

/* Shown for an FP: element while FanPilot isn't running: the element stays
   on screen (label "FP", value "N/A") instead of silently disappearing. */
static const sensor_def_t g_fp_missing = {"FP:", "FP", 0, 0, 0};

static const sensor_def_t *find_sensor(const char *key) {
    for (size_t i = 0; i < sizeof(SENSORS) / sizeof(SENSORS[0]); i++)
        if (strcmp(SENSORS[i].key, key) == 0) return &SENSORS[i];
    if (strncmp(key, "FP:", 3) == 0 && key[3]) {
        int i = fanpilot_index(key + 3);
        return i >= 0 ? &g_fp_defs[i] : &g_fp_missing;
    }
    return NULL;
}

/* Fills pct_for_bar (0-100, or -1 if this sensor has no honest bar scale /
   is currently unavailable) and a short display string for the value. */
static void get_sensor_value(const char *key, double *pct_for_bar, char *disp, size_t displen) {
    *pct_for_bar = -1;
    disp[0] = 0;

    if (strcmp(key, "CPU_PCT") == 0) {
        double v = get_cpu_percent();
        *pct_for_bar = v;
        snprintf(disp, displen, "%d%%", (int)(v + 0.5));
    } else if (strcmp(key, "CPU_GHZ") == 0) {
        snprintf(disp, displen, "%.1fGHz", get_cpu_ghz());
    } else if (strcmp(key, "CPU_TEMP") == 0) {
        format_temp(get_cpu_temp_c(), pct_for_bar, disp, displen);
    } else if (strcmp(key, "RAM_PCT") == 0) {
        long u, t; get_ram_kb(&u, &t);
        double v = t > 0 ? 100.0 * u / t : 0;
        *pct_for_bar = v;
        snprintf(disp, displen, "%d%%", (int)(v + 0.5));
    } else if (strcmp(key, "RAM_AMOUNT") == 0) {
        long u, t; get_ram_kb(&u, &t);
        snprintf(disp, displen, "%.1fG", u / (1024.0 * 1024.0));
    } else if (strcmp(key, "VRAM_PCT") == 0) {
        unsigned long long u, t; get_vram_bytes(&u, &t);
        if (!t) snprintf(disp, displen, "N/A");
        else {
            double v = 100.0 * u / t;
            *pct_for_bar = v;
            snprintf(disp, displen, "%d%%", (int)(v + 0.5));
        }
    } else if (strcmp(key, "VRAM_AMOUNT") == 0) {
        unsigned long long u, t; get_vram_bytes(&u, &t);
        if (!t) snprintf(disp, displen, "N/A"); else format_gb(u, disp, displen);
    } else if (strcmp(key, "MAXTEMP") == 0) {
        if (max_temp_seen <= 0) snprintf(disp, displen, "N/A");
        else snprintf(disp, displen, "%d\xB0" "C", max_temp_seen);
    } else if (strcmp(key, "GPU_PCT") == 0) {
        double v = get_gpu_percent();
        if (v < 0) snprintf(disp, displen, "N/A");
        else { *pct_for_bar = v; snprintf(disp, displen, "%d%%", (int)v); }
    } else if (strcmp(key, "GPU_EDGE_TEMP") == 0) {
        format_temp(gpu_temp_c(0), pct_for_bar, disp, displen);
    } else if (strcmp(key, "GPU_HOTSPOT_TEMP") == 0) {
        format_temp(gpu_temp_c(1), pct_for_bar, disp, displen);
    } else if (strcmp(key, "GPU_VRAM_TEMP") == 0) {
        format_temp(gpu_temp_c(2), pct_for_bar, disp, displen);
    } else if (strcmp(key, "SWAP_PCT") == 0) {
        double v = get_swap_percent();
        *pct_for_bar = v;
        snprintf(disp, displen, "%d%%", (int)(v + 0.5));
    } else if (strcmp(key, "DISK_ROOT_PCT") == 0) {
        double v = get_disk_percent("/");
        if (v < 0) snprintf(disp, displen, "N/A");
        else { *pct_for_bar = v; snprintf(disp, displen, "%d%%", (int)(v + 0.5)); }
    } else if (strcmp(key, "DISK_SECONDARY_PCT") == 0) {
        /* only while a drive is really mounted there: an fstab/mnt folder stays
           behind when unmounted, and statvfs would then report the root fs */
        const char *dp = disk_secondary_path();
        double v = is_mountpoint(dp) ? get_disk_percent(dp) : -1;
        if (v < 0) snprintf(disp, displen, "N/A");
        else { *pct_for_bar = v; snprintf(disp, displen, "%d%%", (int)(v + 0.5)); }
    } else if (strcmp(key, "UPTIME") == 0) {
        snprintf(disp, displen, "%.0fh", get_uptime_hours());
    } else if (strcmp(key, "NET_DOWN") == 0) {
        format_kbps(g_net_down_kbps, disp, displen);
    } else if (strcmp(key, "NET_UP") == 0) {
        format_kbps(g_net_up_kbps, disp, displen);
    } else if (strcmp(key, "TIME") == 0) {
        time_t now = time(NULL);
        strftime(disp, displen, "%H:%M:%S", localtime(&now));
    } else if (strcmp(key, "DATE") == 0) {
        time_t now = time(NULL);
        strftime(disp, displen, "%d %b", localtime(&now));
    } else if (strcmp(key, "MEDIA_TITLE") == 0) {
        snprintf(disp, displen, "%s", g_media_title);
    } else if (strcmp(key, "MEDIA_ARTIST") == 0) {
        snprintf(disp, displen, "%s", g_media_artist);
    } else if (strcmp(key, "MEDIA_ELAPSED") == 0) {
        snprintf(disp, displen, "%s", g_media_elapsed);
    } else if (strncmp(key, "MB_TEMP", 7) == 0) {
        int n = atoi(key + 7);
        format_temp(n > 0 ? hwmon_temp_c(&g_hwmon_board, n) : -1, pct_for_bar, disp, displen);
    } else if (strncmp(key, "FP:", 3) == 0) {
        int i = fanpilot_index(key + 3);
        if (i < 0 || !g_fp[i].has_value || g_fp[i].value < 0) { snprintf(disp, displen, "N/A"); return; }
        double v = g_fp[i].value;
        if (strcmp(g_fp[i].kind, "temp") == 0) {
            format_temp((int)(v + 0.5), pct_for_bar, disp, displen);
        } else if (strcmp(g_fp[i].kind, "pct") == 0) {
            *pct_for_bar = v > 100 ? 100 : v;
            snprintf(disp, displen, "%d%%", (int)(v + 0.5));
        } else {                        /* rpm: no honest 0-100 scale */
            snprintf(disp, displen, "%d", (int)(v + 0.5));
        }
    }
}

#define MAX_ELEMENTS 8
#define MAX_IMAGES 2 /* the screen is 160x43 -- rarely useful to fit more than this */
#define MAX_CUSTOM_SCREENS 4 /* L2, L3, L4, L5 */

typedef struct {
    char sensor[64]; /* 24 was enough for built-in keys; FanPilot keys are longer
                        (FP:rpm.it8688/pwm2 ...): "FP:" + up to 47 chars must fit,
                        and the parser's %63s already allows 63 */
    char style[8]; /* "number" or "bar" */
    int x, y;
    int width; /* bar length in px, only meaningful for style="bar" -- ignored for "number" */
    int font_size; /* G15_TEXT_SMALL(0)/MED(1)/LARGE(2)/HUGE(3) -- the VALUE
                       text only; the sensor label always uses the fixed
                       custom label_font, same as before this was added. */
} element_t;

/* A converted-to-1bpp image placed on a custom screen -- see
   src/png-to-lcd.py (the conversion step) and draw_image_element()
   below (the render step, reusing g15r_drawXBM(), both already
   verified working independently and together before this was wired
   in). No resize in this first version -- width/height are fixed at
   import time by png-to-lcd.py's max_width parameter and the source
   image's own aspect ratio; only position (x, y) is editable, via the
   same drag mechanic as sensor elements. */
typedef struct {
    char path[192]; /* relative to data_dir(), e.g. "custom_screen_images/logo.bin"; same size as
                       the parser's val[] below (was 128: a longer name was silently never drawn) */
    int x, y, width, height;
} image_t;

/* Freeform user text -- not tied to any sensor, direct request: "L3 L4
   L5 have hard coded text i cant edit move do anything with. add an
   option for me to add text fields too" (referring to the "not set up
   yet" placeholder, correctly identified as non-editable by design --
   this is the real, editable alternative). Spaces are stored as
   underscores in custom_screens.txt (encoded/decoded entirely in
   Python and here) rather than teaching the existing simple
   space-delimited line parser to handle quoted strings -- keeps the
   parser exactly as simple as it already is for ELEMENT/IMAGE lines. */
#define MAX_TEXTS 4 /* small screen, plenty for freeform labels */
typedef struct {
    char content[48];
    int x, y;
    int font_size; /* G15_TEXT_SMALL(0)/MED(1)/LARGE(2)/HUGE(3) */
} text_t;

/* Real-time audio bar visualizer -- direct request: "add ... a little
   visualizer" alongside media info, later refined with a reference
   image ("this is how the visualizer needs to look like") showing a
   segmented, blocky multi-bar equalizer. Capped at 1 per screen (not
   MAX_ELEMENTS-style multiple) because there is exactly ONE persistent
   audio-capture stream shared process-wide (see audio_visualizer.h) --
   a second visualizer element would just duplicate the same bar data,
   not show anything independently meaningful. */
#define MAX_VISUALIZERS 1
typedef struct {
    int x, y, width, height;
} visualizer_t;

typedef struct {
    element_t elements[MAX_ELEMENTS];
    int count;
    image_t images[MAX_IMAGES];
    int image_count;
    text_t texts[MAX_TEXTS];
    int text_count;
    visualizer_t visualizers[MAX_VISUALIZERS];
    int visualizer_count;
} custom_screen_t;

static custom_screen_t custom_screens[MAX_CUSTOM_SCREENS];

/* Reloaded every time a custom screen is drawn (cheap, small file) so
   edits made live in the GUI show up on the next frame without needing
   the daemon restarted. */
/* x/y from custom_screens.txt (hand-editable): parsed without atoi's
   undefined behaviour on out-of-range text and clamped to a range that
   still allows an element to sit partly off-screen. (2026-11-14) x=-2147483648
   used to hang forever inside libg15render's line drawing. */
#define COORD_MIN (-G15_LCD_WIDTH)
#define COORD_MAX (2 * G15_LCD_WIDTH)
static int parse_coord(const char *val) {
    long v = strtol(val, NULL, 10);
    return v < COORD_MIN ? COORD_MIN : v > COORD_MAX ? COORD_MAX : (int)v;
}

static void load_custom_screens(void) {
    /* Real bug found while adding font-size support to this function:
       text_count was never reset here, unlike count and image_count.
       Harmless for the one-shot --preview mode (a fresh process always
       starts from a zero-initialized static array), but in the live
       LCD loop -- which reloads this file every 1-2s in the SAME
       long-running process -- editing or removing a text element while
       the service is running would append fresh entries past the
       stale old ones instead of replacing them, since parsing always
       starts writing at index cs->text_count. Never visibly hit yet
       (the real custom_screens.txt had zero TEXT lines until tonight),
       but would have shown as ghost/duplicate text on the real keyboard
       the moment text elements were actually used without a service
       restart in between. */
    /* (2026-11-10) Compare the full nanosecond mtime + inode + size, not
       whole seconds: the GUI saves on every mouse-move of a drag, so the
       final save often landed in the same second as a mid-drag one and
       was never loaded -- the LCD kept an in-between position. */
    static struct timespec last_mtime;
    static ino_t last_ino;
    static off_t last_size;
    static int have_last_mtime = 0;
    struct stat st;
    int stat_ok = (stat(custom_screens_path(), &st) == 0);
    if (stat_ok && have_last_mtime && st.st_mtim.tv_sec == last_mtime.tv_sec &&
        st.st_mtim.tv_nsec == last_mtime.tv_nsec && st.st_ino == last_ino && st.st_size == last_size) {
        /* Unchanged since the last parse -- draw_custom_screen() calls this
           every frame (up to ~20fps with a visualizer on screen), so skip
           the fopen+full re-parse on every one of those when the GUI
           hasn't actually edited the file since last time. */
        return;
    }
    if (stat_ok) { last_mtime = st.st_mtim; last_ino = st.st_ino; last_size = st.st_size; have_last_mtime = 1; }
    else have_last_mtime = 0; /* missing/unreadable -- always retry next call too */
    for (int i = 0; i < MAX_CUSTOM_SCREENS; i++) {
        custom_screens[i].count = 0;
        custom_screens[i].image_count = 0;
        custom_screens[i].text_count = 0;
        custom_screens[i].visualizer_count = 0;
    }
    FILE *f = fopen(custom_screens_path(), "r");
    if (!f) return;
    char line[256];
    int current = -1;
    while (fgets(line, sizeof(line), f)) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        if (strncmp(line, "SCREEN L", 8) == 0) {
            int n = atoi(line + 8);
            current = (n >= 2 && n <= 5) ? n - 2 : -1;
        } else if (strncmp(line, "ELEMENT ", 8) == 0 && current >= 0) {
            custom_screen_t *cs = &custom_screens[current];
            if (cs->count >= MAX_ELEMENTS) continue;
            element_t *el = &cs->elements[cs->count];
            el->sensor[0] = 0; el->style[0] = 0; el->x = 0; el->y = 0;
            el->width = 40; /* matches the previous hardcoded bar length -- old
                                config lines with no width= keep looking identical */
            el->font_size = G15_TEXT_SMALL; /* old lines with no font= keep looking identical */
            char rest[256];
            strncpy(rest, line + 8, sizeof(rest) - 1);
            rest[sizeof(rest) - 1] = 0;
            char *tok = strtok(rest, " ");
            while (tok) {
                char key[32], val[64];
                if (sscanf(tok, "%31[^=]=%63s", key, val) == 2) {
                    if (strcmp(key, "sensor") == 0) { strncpy(el->sensor, val, sizeof(el->sensor) - 1); el->sensor[sizeof(el->sensor) - 1] = 0; }
                    else if (strcmp(key, "style") == 0) { strncpy(el->style, val, sizeof(el->style) - 1); el->style[sizeof(el->style) - 1] = 0; }
                    else if (strcmp(key, "x") == 0) el->x = parse_coord(val);
                    else if (strcmp(key, "y") == 0) el->y = parse_coord(val);
                    else if (strcmp(key, "width") == 0) {
                        /* clamp to screen bounds -- same reasoning as IMAGE's clamp
                           below: custom_screens.txt is deliberately hand-editable,
                           and an unclamped width fed straight into draw_row()'s bar
                           drawing can push pixel coordinates far outside the 160x43
                           canvas. */
                        int w = atoi(val);
                        el->width = (w > 0 && w <= G15_LCD_WIDTH) ? w : 40;
                    }
                    else if (strcmp(key, "font") == 0) {
                        int f = atoi(val);
                        el->font_size = (f >= G15_TEXT_SMALL && f <= G15_TEXT_HUGE) ? f : G15_TEXT_SMALL;
                    }
                }
                tok = strtok(NULL, " ");
            }
            /* DISK_FRIGIDER_PCT was renamed to DISK_SECONDARY_PCT (a
               personal drive nickname replaced with a generic name) --
               this alias means an existing custom_screens.txt saved
               under the old key still loads and renders correctly
               instead of the element silently vanishing. The GUI's own
               save path performs the equivalent Python-side migration
               and rewrites the file under the new key on the next
               edit; this is the read-side half of that same migration. */
            if (strcmp(el->sensor, "DISK_FRIGIDER_PCT") == 0) {
                strncpy(el->sensor, "DISK_SECONDARY_PCT", sizeof(el->sensor) - 1);
                el->sensor[sizeof(el->sensor) - 1] = 0;
            }
            if (el->sensor[0]) cs->count++;
        } else if (strncmp(line, "IMAGE ", 6) == 0 && current >= 0) {
            custom_screen_t *cs = &custom_screens[current];
            if (cs->image_count >= MAX_IMAGES) continue;
            image_t *im = &cs->images[cs->image_count];
            im->path[0] = 0; im->x = 0; im->y = 0; im->width = 0; im->height = 0;
            char rest[256];
            strncpy(rest, line + 6, sizeof(rest) - 1);
            rest[sizeof(rest) - 1] = 0;
            char *tok = strtok(rest, " ");
            while (tok) {
                char key[32], val[192];
                if (sscanf(tok, "%31[^=]=%191s", key, val) == 2) {
                    if (strcmp(key, "path") == 0) { strncpy(im->path, val, sizeof(im->path) - 1); im->path[sizeof(im->path) - 1] = 0; }
                    else if (strcmp(key, "x") == 0) im->x = parse_coord(val);
                    else if (strcmp(key, "y") == 0) im->y = parse_coord(val);
                    else if (strcmp(key, "width") == 0) im->width = atoi(val);
                    else if (strcmp(key, "height") == 0) im->height = atoi(val);
                }
                tok = strtok(NULL, " ");
            }
            /* clamp to screen bounds -- guards against a hand-edited config
               (this format is deliberately hand-editable) requesting a
               malloc/fread far larger than the 160x43 screen could ever need */
            if (im->path[0] && im->width > 0 && im->width <= G15_LCD_WIDTH &&
                im->height > 0 && im->height <= G15_LCD_HEIGHT) cs->image_count++;
        } else if (strncmp(line, "TEXT ", 5) == 0 && current >= 0) {
            custom_screen_t *cs = &custom_screens[current];
            if (cs->text_count >= MAX_TEXTS) continue;
            text_t *tx = &cs->texts[cs->text_count];
            tx->content[0] = 0; tx->x = 0; tx->y = 0;
            tx->font_size = G15_TEXT_SMALL; /* old lines with no font= keep looking identical */
            char rest[256];
            strncpy(rest, line + 5, sizeof(rest) - 1);
            rest[sizeof(rest) - 1] = 0;
            char *tok = strtok(rest, " ");
            while (tok) {
                char key[32], val[192];
                if (sscanf(tok, "%31[^=]=%191s", key, val) == 2) {
                    if (strcmp(key, "content") == 0) {
                        strncpy(tx->content, val, sizeof(tx->content) - 1);
                        tx->content[sizeof(tx->content) - 1] = 0;
                        for (char *p = tx->content; *p; p++) if (*p == '_') *p = ' ';
                    }
                    else if (strcmp(key, "x") == 0) tx->x = parse_coord(val);
                    else if (strcmp(key, "y") == 0) tx->y = parse_coord(val);
                    else if (strcmp(key, "font") == 0) {
                        int f = atoi(val);
                        tx->font_size = (f >= G15_TEXT_SMALL && f <= G15_TEXT_HUGE) ? f : G15_TEXT_SMALL;
                    }
                }
                tok = strtok(NULL, " ");
            }
            if (tx->content[0]) cs->text_count++;
        } else if (strncmp(line, "VISUALIZER ", 11) == 0 && current >= 0) {
            custom_screen_t *cs = &custom_screens[current];
            if (cs->visualizer_count >= MAX_VISUALIZERS) continue;
            visualizer_t *vz = &cs->visualizers[cs->visualizer_count];
            vz->x = 0; vz->y = 0; vz->width = 0; vz->height = 0;
            char rest[256];
            strncpy(rest, line + 11, sizeof(rest) - 1);
            rest[sizeof(rest) - 1] = 0;
            char *tok = strtok(rest, " ");
            while (tok) {
                char key[32], val[64];
                if (sscanf(tok, "%31[^=]=%63s", key, val) == 2) {
                    if (strcmp(key, "x") == 0) vz->x = parse_coord(val);
                    else if (strcmp(key, "y") == 0) vz->y = parse_coord(val);
                    else if (strcmp(key, "width") == 0) vz->width = atoi(val);
                    else if (strcmp(key, "height") == 0) vz->height = atoi(val);
                }
                tok = strtok(NULL, " ");
            }
            /* clamp to screen bounds -- same reasoning as IMAGE's clamp above: an
               unclamped width/height fed into draw_visualizer_element()'s pixel-box
               drawing is an out-of-bounds write risk, the exact class of bug the
               IMAGE path was already hardened against. */
            if (vz->width > 0 && vz->width <= G15_LCD_WIDTH &&
                vz->height > 0 && vz->height <= G15_LCD_HEIGHT) cs->visualizer_count++;
        }
    }
    fclose(f);
}

/* Real rendered bounds per element, recorded every time draw_element()
   runs -- so the GUI editor can position drag/resize hit-boxes exactly
   where things actually are instead of guessing. Python has no way to
   compute label_w itself (that needs the label font's real glyph
   metrics), which is exactly what made the old fixed-offset resize
   handle drift away from the real bar -- "hard to control", reported
   directly. Emitted as a sidecar file only in --preview mode (see
   main()); the live LCD-writing path never touches this, zero cost
   there. */
typedef struct {
    int unknown; /* sensor name not found: nothing drawn, slot left empty */
    int label_x1, label_y1, label_x2, label_y2; /* covers just the label glyph */
    int is_bar;
    int bar_x1, bar_x2, bar_y1, bar_y2;           /* only valid if is_bar */
    int value_x2; /* real measured right edge of the value text (after
                      any truncation) -- replaces an old fixed "+30px"
                      guess that badly undershot real long values like
                      a song title, confirmed directly: "the blue
                      bars... dont contain the whole variable element
                      (name)" */
} element_bounds_t;

static element_bounds_t g_element_bounds[MAX_ELEMENTS];
static int g_element_bounds_count = 0;

static void draw_element(g15canvas *c, element_t *el) {
    double pct_for_bar;
    char disp[32];
    get_sensor_value(el->sensor, &pct_for_bar, disp, sizeof(disp));
    /* Value first, then a private copy of the definition: FanPilot (FP:)
       definitions live in a table that is refreshed once a second, so a
       pointer held across that refresh could describe another row. */
    const sensor_def_t *found = find_sensor(el->sensor);
    if (!found) {
        /* (2026-11-15) Still take this element's bounds slot (written as an
           empty line): the GUI looks bounds up by a sensor's rank among
           ALL sensor elements, so skipping it shifted every later sensor's
           drag box onto the wrong element. */
        if (g_element_bounds_count < MAX_ELEMENTS) g_element_bounds[g_element_bounds_count++].unknown = 1;
        return;
    }
    char label_copy[sizeof(g_fp[0].shortl)];  /* fits any label incl. a 4-character UTF-8 FanPilot one */
    snprintf(label_copy, sizeof(label_copy), "%s", found->label);
    sensor_def_t def_copy = *found;
    def_copy.label = label_copy;
    const sensor_def_t *def = &def_copy;

    draw_label(c, el->x, el->y, def->label);
    int label_w = label_text_width(def->label);
    int value_x = el->x + label_w + 4;

    element_bounds_t *b = (g_element_bounds_count < MAX_ELEMENTS)
        ? &g_element_bounds[g_element_bounds_count++] : NULL;
    if (b) {
        b->unknown = 0;
        b->label_x1 = el->x; b->label_y1 = el->y;
        b->label_x2 = el->x + label_w; b->label_y2 = el->y + label_text_height();
        b->is_bar = 0;
    }

    /* Real bug found by direct testing: a long value (a real song
       title, via MEDIA_TITLE) rendered straight past the 160px screen
       edge with no fallback -- "it just exits screen". Truncated here
       (measuring the BUILT-IN font's real width via render+scan,
       since it has no width-query API -- see
       measure_builtin_text_width()) before either draw path below
       ever renders it, so nothing this function draws can overflow. */
    int value_w;
    if (!def->auto_center) {
        int avail = G15_LCD_WIDTH - TEXT_EDGE_MARGIN - value_x;
        truncate_builtin_text(disp, el->font_size, avail);
        value_w = measure_builtin_text_width(disp, el->font_size);
    } else {
        /* (2026-11-10) centred values skip the x-anchored cut above: it
           used to run first, so a title dragged to x=100 was cut to ~10
           characters before the full-width centred budget below ever
           saw it, though the whole title would have fit centred. */
        /* Truncate against the FULL centered budget (not the
           x-anchored one above -- a centered string can use space on
           BOTH sides of the configured x, so re-measure/re-truncate
           against the whole display instead of just what's to the
           right of value_x) then re-center every draw, since a
           different track's title/artist is a different width every
           time. el->x (dragging up/down) still moves the row's Y --
           only X is forced to center. */
        truncate_builtin_text(disp, el->font_size, G15_LCD_WIDTH - 2 * TEXT_EDGE_MARGIN);
        value_w = measure_builtin_text_width(disp, el->font_size);
        value_x = (G15_LCD_WIDTH - value_w) / 2;
        if (value_x < TEXT_EDGE_MARGIN) value_x = TEXT_EDGE_MARGIN;
        if (b) { b->label_x1 = value_x; b->label_x2 = value_x; }
    }

    /* "bar" only ever applies to a sensor with an honest 0-100 scale
       (a true percent, or a temperature via the same 0-90C convention
       already used on the built-in stats screen). Anything else silently
       falls back to number style rather than inventing a scale. */
    if (strcmp(el->style, "bar") == 0 && (def->is_percent || def->is_temp) && pct_for_bar >= 0) {
        int bar_x1 = value_x;
        int bar_x2 = bar_x1 + el->width;
        /* The value text after a bar starts past the bar itself, not
           at value_x -- truncate/measure again against the real
           remaining space from THERE, not the pre-bar budget above. */
        int bar_avail = G15_LCD_WIDTH - TEXT_EDGE_MARGIN - (bar_x2 + 4);
        truncate_builtin_text(disp, el->font_size, bar_avail);
        value_w = measure_builtin_text_width(disp, el->font_size);
        draw_slim_bar(c, bar_x1, bar_x2, el->y, BAR_H, (int)pct_for_bar);
        g15r_renderString(c, (unsigned char*)disp, 0, el->font_size, bar_x2 + 4, el->y);
        if (b) {
            b->is_bar = 1;
            b->bar_x1 = bar_x1; b->bar_x2 = bar_x2;
            b->bar_y1 = el->y; b->bar_y2 = el->y + BAR_H;
            b->value_x2 = bar_x2 + 4 + value_w;
        }
    } else {
        g15r_renderString(c, (unsigned char*)disp, 0, el->font_size, value_x, el->y);
        if (b) b->value_x2 = value_x + value_w;
    }
}

/* Writes the bounds sidecar for --preview mode. Plain text, one line
   per element in the same order load_custom_screens() produced them
   (matches the GUI's own element list index-for-index). */
static void write_bounds_meta(const char *outpath) {
    /* Same atomic tmp+rename() pattern as write_ppm() above, same
       reasoning -- a stale/mismatched .meta read wouldn't show visible
       image corruption, just wrong hit-testing, but it's the same
       class of torn-read risk against the same reader. */
    char meta_path[300], tmp_path[310];
    snprintf(meta_path, sizeof(meta_path), "%s.meta", outpath);
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", meta_path);
    FILE *f = fopen(tmp_path, "w");
    if (!f) return;
    for (int i = 0; i < g_element_bounds_count; i++) {
        element_bounds_t *b = &g_element_bounds[i];
        if (b->unknown) {
            fprintf(f, "%d\n", i);   /* no bounds: the GUI uses its approximate box */
        } else if (b->is_bar) {
            fprintf(f, "%d label_x1=%d label_y1=%d label_x2=%d label_y2=%d bar_x1=%d bar_y1=%d bar_x2=%d bar_y2=%d value_x2=%d\n",
                    i, b->label_x1, b->label_y1, b->label_x2, b->label_y2,
                    b->bar_x1, b->bar_y1, b->bar_x2, b->bar_y2, b->value_x2);
        } else {
            fprintf(f, "%d label_x1=%d label_y1=%d label_x2=%d label_y2=%d value_x2=%d\n",
                    i, b->label_x1, b->label_y1, b->label_x2, b->label_y2, b->value_x2);
        }
    }
    fclose(f);
    rename(tmp_path, meta_path);
}

/* Loads a converted 1bpp image (see src/png-to-lcd.py) and draws it via
   g15r_drawXBM() -- same function, same call shape, already verified
   working end to end (both the conversion step and this render step)
   before this was wired into the real custom-screen system. Silently
   does nothing if the file can't be read (e.g. it was deleted by hand)
   rather than crashing the whole screen over one missing image. */
/* (2026-11-10) Cached: this ran fopen + malloc + fread + free for every
   image on every frame (20 fps on a visualizer screen). Now one stat()
   per frame, re-read only when the file's mtime/inode/size or the
   configured size changes. And a file whose size isn't exactly
   width x height for the CURRENT config is not drawn: while the GUI
   resizes an image, the .bin can briefly hold the NEW dimensions while
   custom_screens.txt still says the old ones, and drawing it with the
   old row stride showed a scrambled image. */
#define IMG_CACHE_SLOTS (MAX_IMAGES * MAX_CUSTOM_SCREENS)
typedef struct {
    char path[300];
    int width, height;
    struct timespec mtime;
    ino_t ino;
    off_t size;
    unsigned char *data;
} img_cache_t;
static img_cache_t g_img_cache[IMG_CACHE_SLOTS];
static int g_img_cache_next = 0;

static void draw_image_element(g15canvas *c, image_t *im) {
    char full_path[300];
    snprintf(full_path, sizeof(full_path), "%s/%s", data_dir(), im->path);
    if (im->width <= 0 || im->height <= 0) return;
    long expected = (long)((im->width + 7) / 8) * im->height;
    struct stat st;
    if (stat(full_path, &st) != 0 || st.st_size != expected) return;

    img_cache_t *e = NULL;
    for (int i = 0; i < IMG_CACHE_SLOTS; i++)
        if (g_img_cache[i].data && strcmp(g_img_cache[i].path, full_path) == 0) { e = &g_img_cache[i]; break; }
    int fresh = e && e->width == im->width && e->height == im->height && e->ino == st.st_ino &&
                e->size == st.st_size && e->mtime.tv_sec == st.st_mtim.tv_sec &&
                e->mtime.tv_nsec == st.st_mtim.tv_nsec;
    if (!fresh) {
        if (!e) {                          /* take a free slot, else recycle round-robin */
            for (int i = 0; i < IMG_CACHE_SLOTS && !e; i++) if (!g_img_cache[i].data) e = &g_img_cache[i];
            if (!e) { e = &g_img_cache[g_img_cache_next]; g_img_cache_next = (g_img_cache_next + 1) % IMG_CACHE_SLOTS; }
        }
        free(e->data);
        e->data = NULL;
        FILE *f = fopen(full_path, "rb");
        if (!f) return;
        unsigned char *data = malloc(expected);
        size_t got = data ? fread(data, 1, expected, f) : 0;
        fclose(f);
        if ((long)got != expected) { free(data); return; }
        snprintf(e->path, sizeof(e->path), "%s", full_path);
        e->width = im->width; e->height = im->height;
        e->mtime = st.st_mtim; e->ino = st.st_ino; e->size = st.st_size;
        e->data = data;
    }
    g15r_drawXBM(c, e->data, im->width, im->height, im->x, im->y);
}

static void draw_text_element(g15canvas *c, text_t *tx) {
    /* Same real overflow bug/fix as draw_element()'s value text --
       freeform TEXT elements had no width limit either. */
    truncate_builtin_text(tx->content, tx->font_size, G15_LCD_WIDTH - TEXT_EDGE_MARGIN - tx->x);
    g15r_renderString(c, (unsigned char*)tx->content, 0, tx->font_size, tx->x, tx->y);
}

/* Segmented, blocky multi-bar equalizer -- direct visual reference
   given by the user (colored gradient bars with distinct LED-style
   blocks). This LCD is 1-bit monochrome (no color hardware exists on
   this device -- a hard, unavoidable constraint, explicitly flagged
   before building this), so the gradient becomes plain black blocks;
   the blocky segmented SHAPE is fully preserved and was visually
   verified (rendered standalone with known fake bar data, looked
   correct) before wiring in real audio. Bar levels come from
   g_viz_bars[] (audio_visualizer.h), updated once per draw cycle from
   a persistent parec capture of the PipeWire monitor source -- see
   that file for why this is player-agnostic (works with Brave,
   Spotify, anything) by construction. */
/* Minimum vertical segment count draw_visualizer_element() guarantees
   for a short element -- see the real bug this fixes in that
   function's own comment. */
#define VIZ_MIN_SEGMENTS 8
static void draw_visualizer_element(g15canvas *c, visualizer_t *vz) {
    /* Bar/segment size are FIXED constants -- dragging the element
       bigger adds MORE bars/segments at this same fixed size, rather
       than a fixed bar/segment COUNT just getting fatter to fill a
       bigger box (direct report: "i dragged it longer and did not
       extend" -- there was visibly nothing new to see, just bigger
       blocks). num_bars is capped at VIZ_NUM_BARS, the real number of
       frequency bins the DFT engine computes (see audio_visualizer.h)
       -- more on-screen columns than that would just repeat data, not
       show more real detail.

       bar_w doubled 2->4 per direct request ("a bit more wide, maybe
       make every single line, a double line"), then pulled back to 3
       per a later direct request ("make the lines a bit thinner, 1px
       maybe thinner, they look too big compared to the small text")
       -- still bolder than the original 2px hairlines, just not as
       heavy as 4px next to small label text. seg_h left at 2
       (unchanged) since bar width/thickness is a horizontal-only
       concern, not vertical segment resolution (see VIZ_MIN_SEGMENTS
       above for that separate fix). */
    int bar_w = 3, bar_gap = 1, seg_h = 2, seg_gap = 1;
    int num_bars = vz->width / (bar_w + bar_gap);
    if (num_bars > VIZ_NUM_BARS) num_bars = VIZ_NUM_BARS;
    if (num_bars < 1) num_bars = 1;
    int num_segments = vz->height / (seg_h + seg_gap);

    /* Real bug found from direct comparison across two differently-
       sized visualizers on the same live config: "on L2 where i made
       it pretty tall, it looks brilliant... [L5] just rises half of
       it most of the time, too many lines at once, it was once not
       sensible enough now its too sensitive." L2 (height=39) gets 13
       segments at this fixed 3px/segment spacing; L5 (height=13) only
       gets 4 -- with just 4 discrete levels, VIZ_SCALE's calibrated
       output (tuned to look right on L2's fine 13-level gradient)
       quantizes into big, jumpy steps that read as "too sensitive"
       and "half-full" (landing on 2/4 constantly), not an actual
       sensitivity problem. Fix: guarantee at least MIN_SEGMENTS by
       shrinking seg_h/seg_gap for short elements only -- tall ones
       (already >= the minimum, like L2) are completely unaffected,
       so this doesn't touch the config that's already confirmed
       looking right. */
    if (num_segments < VIZ_MIN_SEGMENTS) {
        int spacing = vz->height / VIZ_MIN_SEGMENTS;
        if (spacing < 1) spacing = 1;
        seg_gap = (spacing >= 2) ? 1 : 0;
        seg_h = spacing - seg_gap;
        if (seg_h < 1) seg_h = 1;
        num_segments = vz->height / (seg_h + seg_gap);
    }
    if (num_segments < 1) num_segments = 1;
    int y2 = vz->y + vz->height - 1;

    /* Direct request, then refined: "the zero positions where the
       bars rise from... i want to be as long as the display" then
       "the bottom bar should represent the bars that WOULD rise if
       the frequency triggered them" -- segmented per-bar-slot blocks
       (same bar_w/bar_gap spacing real bars use) spanning the full
       160px LCD width, not one solid undifferentiated strip. Always
       on, so the widget reads as "present, currently at zero" for
       every possible bar position the moment playback is idle,
       whether or not the element's own configured width covers that
       position. */
    for (int fx = 0; fx < G15_LCD_WIDTH; fx += bar_w + bar_gap) {
        int fx2 = fx + bar_w - 1;
        if (fx2 >= G15_LCD_WIDTH) fx2 = G15_LCD_WIDTH - 1;
        g15r_pixelBox(c, fx, y2 - seg_h + 1, fx2, y2, G15_COLOR_BLACK, 1, 1);
    }

    for (int b = 0; b < num_bars; b++) {
        double level = g_viz_bars[b] * VIZ_SCALE; /* VIZ_SCALE calibrated against real playing audio, see audio_visualizer.h */
        if (level > 1.0) level = 1.0;
        int lit = (int)(level * num_segments + 0.5);
        if (lit > num_segments) lit = num_segments;
        /* Segment 0 is the always-on baseline drawn above -- bars
           only need to draw segments 1..lit-1 (the RISING part above
           zero), not re-draw the baseline itself per-bar. */
        int bx1 = vz->x + b * (bar_w + bar_gap);
        int bx2 = bx1 + bar_w - 1;
        for (int s = 1; s < lit; s++) {
            int sy2 = y2 - s * (seg_h + seg_gap);
            int sy1 = sy2 - seg_h + 1;
            if (sy1 < vz->y) break;
            g15r_pixelBox(c, bx1, sy1, bx2, sy2, G15_COLOR_BLACK, 1, 1);
        }
    }
}

static void draw_custom_screen(g15canvas *c, int screen_num) {
    g_element_bounds_count = 0;
    load_custom_screens();
    custom_screen_t *cs = &custom_screens[screen_num - 2];
    /* Direct request: "this placeholder text on l3 l4 l5 gone" -- the
       "L3 / not set up yet" label used to be drawn here whenever a
       screen was genuinely empty. Confirmed via a real screenshot that
       it read as permanently stuck/hardcoded content rather than an
       honest empty-state indicator, so an unconfigured screen now just
       draws nothing -- matches what the real LCD should show for a
       screen with nothing on it. */
    if (cs->count == 0 && cs->image_count == 0 && cs->text_count == 0 && cs->visualizer_count == 0) {
        return;
    }
    for (int i = 0; i < cs->count; i++) draw_element(c, &cs->elements[i]);
    for (int i = 0; i < cs->image_count; i++) draw_image_element(c, &cs->images[i]);
    for (int i = 0; i < cs->text_count; i++) draw_text_element(c, &cs->texts[i]);
    for (int i = 0; i < cs->visualizer_count; i++) draw_visualizer_element(c, &cs->visualizers[i]);
}

#include "faces.h"

/* The live loop publishes its CPU% (1x/s, tmpfs) so --preview can show
   the same number without sleeping 50 ms for a second /proc/stat sample
   -- the GUI renders previews synchronously, up to ~8x/s while dragging. */
static const char *cpu_publish_path(void) {
    static char path[256];
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    snprintf(path, sizeof(path), "%s/g510lcd_cpu_pct", runtime ? runtime : "/tmp");
    return path;
}

static void publish_cpu(void) {
    char tmp[300];
    snprintf(tmp, sizeof(tmp), "%s.tmp", cpu_publish_path());
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "%.2f\n", g_cpu_pct);
    if (fclose(f) == 0) rename(tmp, cpu_publish_path());
}

/* 1 = got a fresh (< 3 s old) value from the live service into g_cpu_pct */
static int read_published_cpu(void) {
    struct stat st;
    if (stat(cpu_publish_path(), &st) != 0 || difftime(time(NULL), st.st_mtime) > 3) return 0;
    FILE *f = fopen(cpu_publish_path(), "r");
    if (!f) return 0;
    double v;
    int ok = fscanf(f, "%lf", &v) == 1 && v >= 0 && v <= 100;
    fclose(f);
    if (ok) g_cpu_pct = v;
    return ok;
}

/* Does custom screen `screen` (2-5) show any sensor starting with `prefix`? */
static int screen_uses(int screen, const char *prefix) {
    if (screen < 2 || screen > 5) return 0;
    custom_screen_t *cs = &custom_screens[screen - 2];
    size_t n = strlen(prefix);
    for (int i = 0; i < cs->count; i++)
        if (strncmp(cs->elements[i].sensor, prefix, n) == 0) return 1;
    return 0;
}

/* (2026-11-10) Wake the main loop as soon as an L-button press changes
   the screen-state file, instead of only after the fixed sleep -- an
   L2 press on the stats screen used to take up to 2 s to show. inotify
   on the runtime dir (the buttons listener rewrites the file with
   fopen "w", i.e. IN_CLOSE_WRITE; filtered by name). Without inotify
   it degrades to the plain sleep it replaces. */
static int g_screen_ifd = -1;
static int g_screen_wd = -1;

/* Watch the screen-state file itself (IN_CLOSE_WRITE: the buttons
   listener rewrites it in place with fopen "w"). Watching the whole
   runtime dir woke this daemon for every file any app closed there --
   including the GUI's previews, ~8x/s while dragging. Created empty if
   missing (read_screen() treats that as home) so there is always
   something to watch; re-added if it's ever replaced or deleted. */
static void screen_watch_add(void) {
    int fd = open(screen_state_path(), O_WRONLY | O_CREAT | O_CLOEXEC, 0644);   /* no O_TRUNC */
    if (fd >= 0) close(fd);
    g_screen_wd = inotify_add_watch(g_screen_ifd, screen_state_path(), IN_CLOSE_WRITE | IN_DELETE_SELF | IN_MOVE_SELF);
}

static void screen_watch_init(void) {
    g_screen_ifd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (g_screen_ifd < 0) return;
    screen_watch_add();
    if (g_screen_wd < 0) { close(g_screen_ifd); g_screen_ifd = -1; }
}

static long ms_until(const struct timespec *end) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (end->tv_sec - now.tv_sec) * 1000 + (end->tv_nsec - now.tv_nsec) / 1000000;
}

/* Sleep up to `ms`; return early if the screen-state file was rewritten. */
static void sleep_or_screen_change(long ms) {
    if (g_screen_ifd < 0) { usleep((useconds_t)ms * 1000); return; }
    if (g_screen_wd < 0) screen_watch_add();   /* (2026-11-14) e.g. runtime dir was full once */
    if (g_screen_wd < 0) { usleep((useconds_t)ms * 1000); return; }
    struct timespec end;
    clock_gettime(CLOCK_MONOTONIC, &end);
    end.tv_sec += ms / 1000;
    end.tv_nsec += (ms % 1000) * 1000000L;
    if (end.tv_nsec >= 1000000000L) { end.tv_sec++; end.tv_nsec -= 1000000000L; }
    for (;;) {
        long left = ms_until(&end);
        if (left <= 0) return;
        struct pollfd pfd = {g_screen_ifd, POLLIN, 0};
        if (poll(&pfd, 1, (int)left) <= 0) continue;      /* timeout (loop ends) or EINTR */
        char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
        ssize_t len;
        int hit = 0, rewatch = 0;
        while ((len = read(g_screen_ifd, buf, sizeof(buf))) > 0)
            for (char *q = buf; q < buf + len; ) {
                struct inotify_event *ev = (struct inotify_event *)q;
                q += sizeof(struct inotify_event) + ev->len;
                /* (2026-11-14) only events for the CURRENT watch count: the
                   IN_IGNORED the kernel sends after we remove an old watch
                   used to trigger yet another re-watch, forever -- renaming
                   the screen file made the main loop spin at full CPU. */
                if (ev->wd != g_screen_wd) continue;
                if (ev->mask & IN_CLOSE_WRITE) hit = 1;
                if (ev->mask & (IN_DELETE_SELF | IN_MOVE_SELF | IN_IGNORED)) rewatch = hit = 1;
            }
        if (rewatch) {
            if (g_screen_wd >= 0) inotify_rm_watch(g_screen_ifd, g_screen_wd);
            screen_watch_add();
        }
        if (hit) return;
    }
}

/* ms until the next wall-clock second, so the clock screen ticks on the
   second instead of drifting (a plain sleep(1) + draw time occasionally
   skipped a displayed second). */
static long ms_to_next_second(void) {
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    return 1000 - now.tv_nsec / 1000000 + 5;
}

int main(int argc, char **argv) {
    /* Clean up the visualizer's forked parec child on shutdown --
       real leak found in testing: without this, every service
       restart orphaned a parec process forever. */
    /* `--sensors`: print what was detected on this machine and exit
       (no LCD, no fonts) -- the first thing to run on new hardware. */
    if (argc >= 2 && strcmp(argv[1], "--sensors") == 0) {
        print_sensor_report();
        print_fanpilot_report();
        return 0;
    }

    /* Three-tier font fallback chain, none of it fatal:
       1. font_path() -- the primary bundled/converted label font.
       2. If that's missing, unparseable, OR loads but fails
          label_font_is_sane() (see font_sanity.h -- guards against a
          font that "loads" but is corrupted, the exact failure class
          documented in this file's own history: a bad conversion once
          rendered 'S' as something closer to '6'), fall back to
          fallback_font_path() -- a second, genuinely clean SIL-OFL
          font (FALLBACK.ttf), same sanity check applied to it too.
       3. If even that's unavailable, draw_label()/label_text_width()/
          label_text_height() all fall back to libg15render's own
          built-in stock font whenever label_font is NULL, so the app
          stays fully usable (just with plainer labels) rather than
          refusing to start at all. */
    label_font = g15r_loadG15Font((char*)font_path());
    if (label_font && !label_font_is_sane(label_font)) {
        fprintf(stderr, "g510-lcd-stats: primary label font at %s failed a "
                         "glyph sanity check (looks corrupted) -- trying the "
                         "bundled fallback font instead\n", font_path());
        g15r_deleteG15Font(label_font);
        label_font = NULL;
    }
    if (!label_font) {
        label_font = g15r_loadG15Font((char*)fallback_font_path());
        if (label_font && !label_font_is_sane(label_font)) {
            fprintf(stderr, "g510-lcd-stats: fallback label font at %s also "
                             "failed a glyph sanity check -- using the stock "
                             "font for labels instead\n", fallback_font_path());
            g15r_deleteG15Font(label_font);
            label_font = NULL;
        }
    }
    if (!label_font) {
        fprintf(stderr, "g510-lcd-stats: no usable custom label font found (see "
                         "README's FONTS section) -- using the stock font for "
                         "labels instead\n");
    }

    /* One-shot preview mode: render a single screen to an image file
       through the exact same drawing code as the live LCD, then exit.
       Used by the GUI's live editor -- never touches /dev/g510-lcd. */
    if (argc >= 3 && strcmp(argv[1], "--preview") == 0) {
        int screen = atoi(argv[2]);
        const char *outpath = argc >= 4 ? argv[3] : "/tmp/g510_preview.ppm";
        /* 5th word: a face number, or "live" = the one the keyboard shows; without it your own screen (the editor) */
        int face = 0;
        if (argc >= 5 && screen >= 2 && screen <= 5) {
            int f[4];
            faces_read(f);
            face = strcmp(argv[4], "live") == 0 ? f[screen - 2] : atoi(argv[4]);
            if (face < 0 || face >= FACE_COUNT[screen - 2]) face = 0;
        }
        if (screen < 2 || screen > 5) { int p = screen == 0 ? tour((long)mono_now()) : captain(); screen = p / 10; face = p % 10; }   /* L1; shortcut: one look cannot tell that a song plays */
        g15canvas canvas G15_CANVAS_AUTO = {0};
        g15r_initCanvas(&canvas);
        /* (2026-11-10) The GUI runs this every 0.12-2 s. playerctl used
           to be spawned on EVERY preview (every screen), and CPU% came
           from a single sample = the average since boot, not the load
           the LCD shows. Now media only when this screen shows it, and
           CPU% from two samples 50 ms apart only when it's displayed. */
        load_custom_screens();
        if (((screen == 4 && face) || lively(screen, face) || screen_uses(screen, "CPU_PCT")) && !read_published_cpu()) {
            /* live service not running: two samples of our own, 50 ms apart */
            update_cpu_percent();
            usleep(50000);
            update_cpu_percent();
        }
        update_net_speed();
        if (face ? player(screen, face) : screen_uses(screen, "MEDIA_")) update_media_info();
        viz_set_preview_placeholder();
        if (face) draw_face(&canvas, screen, face);
        else {
            draw_custom_screen(&canvas, screen);
            write_bounds_meta(outpath);
        }
        write_ppm(&canvas, outpath);
        return 0;
    }

    if (argc > 1) {      /* an option nobody knows must not become a second live program */
        fprintf(stderr, "usage: g510_lcd_stats [--sensors | --preview SCREEN [FILE [FACE|live]]]\n");
        return 2;
    }

    /* Live LCD loop only (2026-11-10): installed after the one-shot
       --sensors/--preview modes return, so Ctrl-C on those can no longer
       delete the live service's audio capture file. */
    signal(SIGTERM, viz_signal_cleanup);
    signal(SIGINT, viz_signal_cleanup);
    screen_watch_init();

    /* One canvas for the whole run, cleared each frame: g15r_initCanvas()
       starts a FreeType library, and this loop runs up to 20x/s. */
    g15canvas canvas G15_CANVAS_AUTO = {0};
    g15r_initCanvas(&canvas);

    while (1) {
        g15r_clearScreen(&canvas, G15_COLOR_WHITE);

        /* Direct report after actually watching it live: "i can only
           see 4 max 5 line and barely moves" -- root cause: this whole
           loop only ran once per second (sleep(1) below), far too slow
           for a visualizer to look alive. update_net_speed()/
           update_media_info() don't need to run any faster than that
           (network throughput and playerctl's D-Bus query are both
           genuinely expensive to poll faster, and nothing downstream
           needs sub-second freshness for either) -- decoupled onto
           their own ~1s cadence via a wall-clock check, independent of
           how fast the outer loop itself now spins when a visualizer
           is actually on screen (see below). update_visualizer() runs
           every iteration regardless -- it's cheap (a few thousand
           multiply-adds, see audio_visualizer.h) and IS the thing that
           needs to be fast. */
        /* On-demand capture/media (2026-11-02 audit). Both used to run on
           EVERY screen, all day: parec recorded desktop audio 24/7 and was
           restarted every VIZ_RESTART_SEC even on the stats screen, and
           playerctl was spawned once a second. Measured cost: each new
           parec stream makes wireplumber re-save its stream-properties
           file with fsync -- 40 forced saves per 10 min in a bpftrace run,
           roughly 2.6 GB/day of SSD writes on this btrfs system -- plus
           ~86,400 playerctl launches/day (~6 ms CPU each). Now: capture
           only while the visible screen has a visualizer (L2/L5 today),
           and query media only while it has a MEDIA_* element (L5). */
        int screen = read_screen(), faces[4], face;
        const int on_l1 = screen < 2 || screen > 5;
        if (on_l1) { int p = screen == 0 ? tour((long)mono_now()) : captain(); screen = p / 10; face = p % 10; }
        else { faces_read(faces); face = faces[screen - 2]; }
        custom_screen_t *cur_cs = &custom_screens[screen - 2];
        int need_viz = face ? screen == 2 && !player(screen, face) : cur_cs->visualizer_count > 0;
        int need_media = player(screen, face);
        if (!face) {
            for (int i = 0; i < cur_cs->count; i++) {
                if (strncmp(cur_cs->elements[i].sensor, "MEDIA_", 6) == 0) { need_media = 1; break; }
            }
        }

        static time_t last_slow_update = 0;
        static int media_was_needed = 0;
        time_t now_t = mono_now();
        if (need_media && !media_was_needed) last_slow_update = 0; /* fresh title right on switching to the screen */
        media_was_needed = need_media;
        if (difftime(now_t, last_slow_update) >= 1.0) {
            update_cpu_percent();
            update_net_speed();
            publish_cpu();
            g_busy += (fmax(g_cpu_pct, get_gpu_percent()) - g_busy) * 0.1;
            /* MAXTEMP used to update only while the stats screen was shown */
            int t = get_cpu_temp_c();
            if (t > max_temp_seen) max_temp_seen = t;
            if (need_media || (on_l1 && now_t % 5 == 0)) {       /* the captain listens every 5 s whether a song plays */
                update_media_info();
                if (g_media_playing) g_playing_at = now_t;
            }
            last_slow_update = now_t;
        }
        if (need_viz) update_visualizer();
        else if (g_viz_pid > 0 || g_viz_owns_file) viz_stop_capture(); /* left a visualizer screen: stop recording (or drop a dead parec's file) */

        if (face) {
            draw_face(&canvas, screen, face);
            send_frame(&canvas);
            if (need_viz || (screen == 4 && face == 2)) usleep(50000);   /* sound and the cockpit move */
            else sleep_or_screen_change(lively(screen, face) ? 125 : ms_to_next_second());
            continue;
        }
        draw_custom_screen(&canvas, screen);
        send_frame(&canvas);
        /* Only speed up the redraw loop for screens that actually
           HAVE a visualizer on them -- a plain sensor/text/image
           screen gains nothing from redrawing 10x/sec and would
           just burn CPU and USB bandwidth for no visible change. */
        custom_screen_t *cs = &custom_screens[screen - 2];
        if (cs->visualizer_count > 0) {
            /* Was ~10fps (100ms). Direct request: "i need the
               visualizer respons faster" -- the real bottleneck
               turned out to be capture latency (see
               --latency-msec in audio_visualizer.h, ~0.7s fixed
               down to ~50ms), but once that's fixed this draw
               cadence becomes the next-largest source of lag, so
               it's doubled too. 20fps is still cheap for a tiny
               160x43 monochrome frame over USB. */
            usleep(50000); /* ~20fps -- a screen change is picked up next frame anyway */
        } else {
            sleep_or_screen_change(1000);
        }
    }
    return 0;
}
