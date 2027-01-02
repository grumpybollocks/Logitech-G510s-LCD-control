#!/usr/bin/env python3
"""
G510 LCD Control App.

Architecture: one QTabWidget, one tab per feature. Adding a new feature
= adding a new tab class + one line in MainWindow.__init__. Nothing in
an existing tab needs to change when a new one is added.

Phase 1: Backlight tab (color/brightness + service control).
         G-Keys tab (record/assign macros to G1-G18 per M1/M2/M3 profile).
Phase 2: Custom Screens tab (AIDA64-style sensor dashboard builder for
         the L2-L5 buttons, with a live preview of the real LCD output).
"""
import os
import stat
import sys
import tempfile
import json
import shutil
import subprocess
import datetime
import math
import time
from pathlib import Path

from PyQt5.QtWidgets import (
    QSizePolicy, QSpacerItem,
    QColorDialog,
    QStackedWidget,
    QApplication, QMainWindow, QTabWidget, QWidget, QVBoxLayout,
    QHBoxLayout, QGridLayout, QComboBox, QPushButton, QLabel,
    QMessageBox, QDialog, QLineEdit, QSpinBox, QFrame, QScrollArea,
    QFileDialog, QInputDialog, QStatusBar,
)
from PyQt5.QtCore import Qt, QThread, pyqtSignal, QTimer, QRect, QPoint, QProcess
from PyQt5.QtGui import QImage, QPixmap, QColor, QPainter, QPen, QFontMetrics
# evdev is deliberately NOT imported at module level -- direct request:
# "make the app lighter, as much as possible". Confirmed via grep that
# its only real use anywhere in this file is inside RecorderThread.run()
# (recording a G-key macro, a rare on-demand action, not something
# every session needs), and confirmed its module import alone costs
# real, measurable memory (~4MB) and ~100ms, for every single launch of
# this app regardless of whether macro recording is ever used. Imported
# locally inside RecorderThread.run() instead, right next to the
# existing local `import select` there -- same established pattern,
# not a new one.

import g510_canvas

PROJECT_DIR = Path(__file__).resolve().parent.parent  # repo root (this file lives in src/)
LED_DIR = Path("/sys/class/leds/g15::kbd_backlight")
REPAIR_LABEL = "Check && Fix Problems"   # '&&' = a literal '&' in a Qt button label
# (DEFAULTS_SCRIPT, the checkout copy, is no longer written -- see write_defaults_script.)
# The udev rule (99-g510-lcd.rules) has this exact path baked in at
# install time (see install.sh), so this location can't just move --
# doing that alone, without also re-running install.sh's sudo udev
# step, would leave the live udev rule pointing at a script that stops
# getting updated (replugging the keyboard would silently restore a
# stale color). Also writing the same content to DATA_DIR so a future
# packaged install (whose /usr/lib/g510-lcd is root-owned -- this
# PROJECT_DIR-relative write would fail there) has a real, current
# copy ready once its own udev rule points at the right place -- a
# deliberately deferred gap, documented in packaging/g510-lcd/README.md.
# (DEFAULTS_SCRIPT_DATA_DIR is set further down, once DATA_DIR exists.)
MAIN_KEYBOARD_DEVICE = "/dev/input/by-id/usb-Logitech_G510s_Gaming_Keyboard-event-kbd"
MAIN_KEYBOARD_GLOB = "usb-Logitech_G510*_Gaming_Keyboard-event-kbd"


def main_keyboard_device():
    """(2026-11-15) The by-id name comes from the USB product string, which
    differs on the original G510 -- only the G510s name used to be tried,
    so recording never worked there. Exact G510s name first, then any
    G510 variant; resolved at record time (the keyboard re-enumerates)."""
    if os.path.exists(MAIN_KEYBOARD_DEVICE):
        return MAIN_KEYBOARD_DEVICE
    matches = sorted(Path(MAIN_KEYBOARD_DEVICE).parent.glob(MAIN_KEYBOARD_GLOB))
    return str(matches[0]) if matches else MAIN_KEYBOARD_DEVICE


STATS_BINARY = PROJECT_DIR / "src" / "g510_lcd_stats"

# Your own macros/custom-screens config and imported images live under
# ~/.local/share/g510-lcd, independent of where the program itself is
# installed from (a dev checkout via install.sh, or a real package
# under a fixed /usr/lib/g510-lcd) -- so a package upgrade never
# touches what you've actually configured. Mirrors the identical
# data_dir()/migrate_*_if_needed() logic in g510_lcd_stats.c -- both
# sides need to agree on this path independently since the C binary
# and this GUI both read/write the same files without talking to each
# other directly.
DATA_DIR = Path.home() / ".local" / "share" / "g510-lcd"
DATA_DIR.mkdir(parents=True, exist_ok=True)


def _migrate_file_if_needed(old_path: Path, new_path: Path):
    if new_path.exists() or not old_path.exists():
        return
    new_path.write_bytes(old_path.read_bytes())


def _migrate_dir_if_needed(old_dir: Path, new_dir: Path):
    if not old_dir.is_dir():
        return
    new_dir.mkdir(parents=True, exist_ok=True)
    for f in old_dir.iterdir():
        if f.is_file():
            _migrate_file_if_needed(f, new_dir / f.name)


_migrate_file_if_needed(PROJECT_DIR / "custom_screens.txt", DATA_DIR / "custom_screens.txt")
_migrate_file_if_needed(PROJECT_DIR / "macros.json", DATA_DIR / "macros.json")
_migrate_dir_if_needed(PROJECT_DIR / "custom_screen_images", DATA_DIR / "custom_screen_images")

MACROS_FILE = DATA_DIR / "macros.json"
CUSTOM_SCREENS_FILE = DATA_DIR / "custom_screens.txt"
DEFAULTS_SCRIPT_DATA_DIR = DATA_DIR / "set-backlight-color.sh"
LCD_WIDTH = 160
LCD_HEIGHT = 43

# Shared dark theme, copied verbatim from the sibling G910 app's
# g910_app.py for visual consistency across the two projects.
STYLESHEET = """
QWidget {
    background-color: #0e0f13;
    color: #e6e8ec;
    font-family: "Inter", "Noto Sans", sans-serif;
    font-size: 13px;
}
QToolTip {
    background-color: #23262d;
    color: #e6e8ec;
    border: 1px solid #3a3f4a;
    padding: 5px 7px;
}
QWidget#Card, QWidget#Hero {
    background-color: #16181d;
    border: 1px solid #23262d;
    border-radius: 12px;
}
QWidget#Card QWidget, QWidget#Hero QWidget {
    background-color: transparent;
}
QLabel { background-color: transparent; }
QLabel#AppTitle {
    font-size: 19px;
    font-weight: 700;
}
QLabel#AppSubtitle, QLabel#Status, QLabel#Hint {
    color: #8b909a;
    font-size: 11px;
}
QLabel#Title {
    color: #8b909a;
    font-size: 11px;
    font-weight: 700;
    letter-spacing: 1.5px;
    padding: 0 0 4px 0;
}
QLabel#Chip, QLabel#ChipOn, QLabel#ChipBad, QLabel#ChipAccent {
    background-color: #16181d;
    border: 1px solid #23262d;
    border-radius: 11px;
    padding: 3px 10px;
    font-size: 11px;
    color: #8b909a;
}
QLabel#ChipOn { color: #4ade80; border-color: #1f4a30; }
QLabel#ChipBad { color: #f87171; border-color: #5a2326; }
QLabel#ChipAccent { color: #c4b5fd; border-color: #40327a; }
QLabel#StatusBar {
    color: #aab0bb;
    font-size: 12px;
    padding: 2px 4px;
}
QWidget#Card QPushButton, QWidget#Hero QPushButton, QDialog QPushButton, QPushButton {
    background-color: #1e2128;
    border: 1px solid #2c3038;
    border-radius: 8px;
    padding: 6px 10px;
}
QWidget#Card QPushButton:hover, QWidget#Hero QPushButton:hover, QPushButton:hover {
    background-color: #272b33;
    border-color: #3a3f4a;
}
QWidget#Card QPushButton:checked, QWidget#Hero QPushButton:checked, QPushButton:checked {
    background-color: #7c5cff;
    border-color: #9d85ff;
    color: white;
}
QWidget#Card QPushButton#Primary, QPushButton#Primary {
    background-color: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #7c5cff, stop:1 #22b8ee);
    border: none;
    color: white;
    font-weight: 600;
    padding: 8px 12px;
}
QWidget#Card QPushButton#Primary:hover, QPushButton#Primary:hover {
    background-color: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #8d70ff, stop:1 #45c8f5);
}
QWidget#Card QPushButton#Danger, QWidget#Card QPushButton#LockOn, QPushButton#Danger, QPushButton#LockOn {
    background-color: #e5484d;
    border-color: #f2777b;
    color: white;
    font-weight: 600;
}
QWidget#Card QPushButton#Danger:hover, QPushButton#Danger:hover { background-color: #ee5a5f; }
QWidget#Card QPushButton:disabled, QPushButton:disabled, QWidget#Card QPushButton#Danger:disabled {
    background-color: #1a1d23;
    border-color: #23262d;
    color: #555a64;
}
QWidget#Card QPushButton#Quiet, QPushButton#Quiet {
    background-color: transparent;
    border-color: transparent;
    color: #8b909a;
    padding: 4px 6px;
}
QWidget#Card QPushButton#Quiet:hover, QPushButton#Quiet:hover {
    color: #f87171;
    background-color: #272b33;
}
QWidget#ProfileRow {
    background-color: #1a1d23;
    border: 1px solid #23262d;
    border-radius: 8px;
}
QFrame#Separator { background-color: #23262d; border: none; max-width: 1px; min-width: 1px; }
QFrame#HSeparator { background-color: #23262d; border: none; max-height: 1px; min-height: 1px; }
QSlider::groove:horizontal {
    height: 4px;
    background: #2c3038;
    border-radius: 2px;
}
QSlider::sub-page:horizontal {
    background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #7c5cff, stop:1 #22b8ee);
    border-radius: 2px;
}
QSlider::handle:horizontal {
    background: #ffffff;
    width: 14px;
    margin: -5px 0;
    border-radius: 7px;
}
QLineEdit {
    background-color: #0e0f13;
    border: 1px solid #2c3038;
    border-radius: 8px;
    padding: 6px 8px;
    selection-background-color: #7c5cff;
}
QLineEdit:focus { border-color: #7c5cff; }
QCheckBox { spacing: 7px; background-color: transparent; }
QCheckBox::indicator {
    width: 15px; height: 15px;
    border: 1px solid #3a3f4a;
    border-radius: 4px;
    background-color: #0e0f13;
}
QCheckBox::indicator:checked { background-color: #7c5cff; border-color: #9d85ff; }
QScrollArea { border: none; background-color: transparent; }
QScrollBar:vertical { background: #16181d; width: 8px; margin: 0; border: none; }
QScrollBar::handle:vertical { background: #3a3f4a; border-radius: 4px; min-height: 24px; }
QScrollBar::handle:vertical:hover { background: #7c5cff; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; }
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: #16181d; }
QWidget#Panel {
    background-color: #16181d;
    border: 1px solid #23262d;
    border-radius: 12px;
}
QWidget#Panel QWidget { background-color: transparent; }
QWidget#Panel QPushButton {
    background-color: #1e2128;
    border: 1px solid #2c3038;
    border-radius: 8px;
    padding: 6px 10px;
}
QWidget#Panel QPushButton:hover { background-color: #272b33; border-color: #3a3f4a; }
QWidget#Panel QComboBox { background-color: #1e2128; }
QWidget#Card QPushButton#PanelPrimary, QWidget#Hero QPushButton#PanelPrimary, QWidget#Panel QPushButton#PanelPrimary, QPushButton#PanelPrimary, QPushButton#saveAllBtn {
    background-color: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #7c5cff, stop:1 #22b8ee);
    border: none;
    color: white;
    font-weight: 600;
    padding: 8px 12px;
}
QWidget#Card QPushButton#PanelPrimary:hover, QWidget#Hero QPushButton#PanelPrimary:hover, QWidget#Panel QPushButton#PanelPrimary:hover, QPushButton#PanelPrimary:hover, QPushButton#saveAllBtn:hover {
    background-color: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #8d70ff, stop:1 #45c8f5);
}
QPushButton#Segment {
    padding: 6px 16px;
    border-radius: 14px;
    font-weight: 600;
}
QComboBox {
    background-color: #1e2128;
    border: 1px solid #2c3038;
    border-radius: 8px;
    padding: 5px 8px;
}
QComboBox:hover { border-color: #3a3f4a; }
QComboBox::drop-down { border: none; width: 22px; }
QComboBox QAbstractItemView {
    background-color: #1e2128;
    border: 1px solid #3a3f4a;
    selection-background-color: #7c5cff;
    outline: none;
}
QStatusBar { color: #aab0bb; font-size: 12px; }
QStatusBar::item { border: none; }
QLabel#MacroKey { color: #e6af3c; font-weight: 700; }
QWidget#LcdBezel { background-color: #1b1d22; border: 2px solid #646870; border-radius: 10px; }
QPushButton#ScreenPill { border-radius: 15px; padding: 6px 18px; font-weight: 700; }
QWidget#Hero QPushButton#PanelPrimary:disabled, QWidget#Card QPushButton#PanelPrimary:disabled,
QPushButton#PanelPrimary:disabled { background-color: #1e2128; color: #5d626c; }
"""


def active_profile_file():
    import os
    runtime = os.environ.get("XDG_RUNTIME_DIR", "/tmp")
    return Path(runtime, "g510_macro_profile")


def read_active_screen_num():
    """Mirrors g510_lcd_buttons.c's screen_state_path()/read_screen() --
    the same runtime state file g510_lcd_buttons.c writes and
    g510_lcd_stats.c itself reads to decide what to actually draw, so
    this reflects reality rather than a guess.

    Corrected after a real report ("the hardcoded L1 screen, not the
    clock, the stats, are not visible"): the value is passed through
    unchanged, as g510_lcd_stats.c reads it. 2 to 5 are L2 to L5, 0 is
    the tour of L1, and everything else is its captain (L1_SCREENS[0]):
    also a missing or malformed file."""
    import os
    runtime = os.environ.get("XDG_RUNTIME_DIR", "/tmp")
    try:
        s = int(Path(runtime, "g510lcd_screen").read_text().strip())
    except Exception:
        return L1_SCREENS[0]
    return s if s in L1_SCREENS or 2 <= s <= 5 else L1_SCREENS[0]

def read_faces():
    """The face each of L2-L5 shows, 0 = your own screen (faces_state.h)."""
    try:
        faces = [int(x) for x in (DATA_DIR / "faces").read_text().split()]
    except (OSError, ValueError):
        faces = []
    if len(faces) != 4:
        return [0, 0, 0, 0]
    return [f if 0 <= f <= len(FACE_NAMES[f"L{n}"]) else 0 for n, f in enumerate(faces, 2)]   # a number the key no longer has: as the keyboard reads it

# the built-in faces behind each key, in the order of faces.h (draw_face); the count must match FACE_COUNT in faces_state.h
FACE_NAMES = {
    "L1": ["Captain: what matters now", "Tour: every screen"],
    "L2": ["Mirrored equalizer", "Two needles", "Three needles", "Tape deck", "Loudspeakers", "Falling peaks", "Song in large", "Cassette", "Equalizer"],
    "L3": ["Big clock", "Watch", "Airbus clock", "Digital and analog"],
    "L4": ["Overview", "Airbus cockpit", "Thermometers", "Who eats the PC", "Aquariums: memory and disk", "City: processor threads", "Stats"],
    "L5": ["Wheels: usage", "Hamster: graphics card", "Guard dog: PC and chats", "Snail: your pick"],
}

# what the snail's way stands for, in the order of SNAIL_COUNT in faces_state.h; the number is kept in DATA_DIR/snail
SNAIL_DATA = ["My day", "Next planned job", "CPU temperature", "CPU load", "RAM", "GPU temperature", "GPU load", "VRAM", "Disk"]


def read_snail():
    try:
        n = int((DATA_DIR / "snail").read_text())
    except (OSError, ValueError):
        return 0
    return n if 0 <= n < len(SNAIL_DATA) else 0


# L1 has no screen of your own: its two screens and their numbers in the state file, in the order of the key (faces_state.h)
L1_SCREENS = [6, 0]


def screen_name(num, faces=(0, 0, 0, 0)):
    """What the keyboard shows, in words: "L1 · Home", "L4 · Airbus cockpit", "L3"."""
    if num in L1_SCREENS:
        return "L1 · " + FACE_NAMES["L1"][L1_SCREENS.index(num)]
    face = faces[num - 2]
    return f"L{num}" + (" · " + FACE_NAMES[f"L{num}"][face - 1] if 0 < face <= len(FACE_NAMES[f"L{num}"]) else "")


COLOR_RGB = {
    "Blue-Violet": (110, 0, 255),
    "Red": (255, 0, 0),
    "Green": (0, 255, 0),
    "Blue": (0, 0, 255),
    "Purple": (128, 0, 128),
    "Cyan": (0, 255, 255),
    "Orange": (255, 100, 0),
    "Pink": (255, 0, 150),
    "White": (255, 255, 255),
}


def read_current_rgb():
    try:
        r, g, b = (int(x) for x in (LED_DIR / "multi_intensity").read_text().split())
        return (r, g, b)
    except Exception:
        return None


def write_defaults_script(rgb, brightness_val):
    script = f"""#!/bin/bash
# The chosen keyboard backlight color, saved by g510_app.py on Apply / Set as
# Default. Not executed: restore-backlight.sh only reads the two values below
# (at login and whenever the keyboard appears).
echo {brightness_val} > /sys/class/leds/g15::kbd_backlight/brightness
echo "{rgb[0]} {rgb[1]} {rgb[2]}" > /sys/class/leds/g15::kbd_backlight/multi_intensity
"""
    # (2026-11-11) Only the data-folder copy is written now. The checkout copy
    # (DEFAULTS_SCRIPT) used to be rewritten too, "because the udev rule has its
    # path baked in" -- no longer true: restore-backlight.sh reads only the
    # data-folder copy. That write left the git checkout permanently modified,
    # and in a packaged install it raised FileNotFoundError (the folder doesn't
    # exist there), which escaped the PyQt5 slot and aborted the app.
    # Guarded: every caller (apply / set as default / save all) is a PyQt5
    # slot, and an exception escaping one aborts the app -- e.g. if
    # ~/.local/share/g510-lcd is full, read-only or has wrong permissions.
    try:
        DEFAULTS_SCRIPT_DATA_DIR.write_text(script)
        DEFAULTS_SCRIPT_DATA_DIR.chmod(0o755)
    except OSError as e:   # any file error -- never abort the GUI, but say so
        print(f"g510_app: couldn't save the backlight default ({e})", file=sys.stderr)



# Brightness used to be user-adjustable here, but real testing (writing
# 50/128/200/100 to the sysfs brightness file and reading each back
# immediately) confirmed it's pinned at max_brightness (255) regardless
# of what's written -- a real kernel/driver-level limitation on this
# hardware, not a display bug. Removed rather than kept as dead,
# misleading UI; MAX_BRIGHTNESS documents why 255 is hardcoded below,
# not guessed.
MAX_BRIGHTNESS = 255


def apply_backlight(rgb):
    """Writes the LED sysfs files AND rewrites set-backlight-color.sh so
    this becomes the new permanent boot default (matches the behavior
    already established by g510-backlight-apply.sh -- same contract).
    Takes a real (r, g, b) tuple directly rather than a preset name --
    the picker UI now also accepts an arbitrary hex color, not just
    the fixed COLOR_RGB presets, so a name-keyed lookup here would
    reject anything typed by hand."""
    try:
        (LED_DIR / "multi_intensity").write_text(f"{rgb[0]} {rgb[1]} {rgb[2]}")
        (LED_DIR / "brightness").write_text(str(MAX_BRIGHTNESS))
    except PermissionError as e:
        return False, f"Permission denied writing to {LED_DIR} -- check the udev rule (99-g510-lcd.rules) is installed: {e}"
    except OSError as e:
        # Unplugged keyboard (or no g15 driver): the LED files don't exist.
        return False, f"Couldn't reach the keyboard's backlight -- is the G510s plugged in? ({e})"

    write_defaults_script(rgb, MAX_BRIGHTNESS)
    return True, None


def set_as_default(rgb):
    """Persist-only: updates set-backlight-color.sh (the boot default)
    WITHOUT touching the live backlight right now -- distinct from
    Apply, which does both. Lets you keep previewing other colors live
    without losing a default you've already decided on. Same (r, g, b)
    tuple convention as apply_backlight()."""
    write_defaults_script(rgb, MAX_BRIGHTNESS)
    return True, None


ALL_SERVICES = [
    "g510-lcd-stats.service",
    "g510-lcd-buttons.service",
    "g510-macro-daemon.service",
]


def run_systemctl(action):
    try:
        subprocess.run(
            ["systemctl", "--user", action] + ALL_SERVICES,
            check=True, capture_output=True, text=True,
        )
        return True, None
    except subprocess.CalledProcessError as e:
        return False, e.stderr or str(e)


MACRO_RECORD_LED = Path("/sys/class/leds/g15::macro_record/brightness")


def read_macro_record_led():
    try:
        return int(MACRO_RECORD_LED.read_text().strip()) > 0
    except Exception:
        return False


def atomic_write_text(path, content):
    """Write content to path atomically (tmp file + rename), same
    pattern/reasoning already established on the C side for write_ppm() in
    g510_lcd_stats.c: a plain write_text() truncates the file in place, and a
    reader (g510_macro_daemon.py's load_macros(), or the C daemon reloading
    custom_screens.txt every draw frame) that opens it mid-write can see a
    torn/partial/empty file. rename() on POSIX is atomic when source and
    destination share a filesystem (always true here, both under DATA_DIR),
    so any concurrent reader sees either the complete old file or the
    complete new one, never a mix."""
    # (2026-11-14) unique temp name (two app windows used to share one), removed on failure
    fd, tmp = tempfile.mkstemp(prefix=Path(path).name + ".", suffix=".tmp", dir=str(Path(path).parent))
    try:
        with os.fdopen(fd, "w") as f:
            f.write(content)
        os.replace(tmp, path)
    except BaseException:
        try:
            os.unlink(tmp)
        except OSError:
            pass
        raise


MACROS_BACKUP = None          # newest copy of a broken macros.json (shown by the main window / dialogs)
_MACROS_BACKED_UP_SIG = None  # (size, mtime_ns, inode) of the broken file last copied
MACROS_NEW_BACKUP = False     # True right after a new copy was made, until someone reports it


def _normalized_macros(data):
    """Only {profile: {gkey: entry}} is usable; anything else (a list, null,
    a profile that isn't a dict) counts as empty for that profile."""
    out = {"M1": {}, "M2": {}, "M3": {}}
    if isinstance(data, dict):
        for name, prof in data.items():
            if isinstance(prof, dict):
                out[name] = prof
    return out


def load_macros():
    """(2026-11-14) A file that can't be read, isn't JSON or has the wrong
    shape used to come back as empty profiles -- and the next save then wrote
    those over every macro. Now it is first copied aside (macros.json.broken-
    <time>) and the user is told, so nothing is lost."""
    global MACROS_BACKUP, _MACROS_BACKED_UP_SIG, MACROS_NEW_BACKUP
    if not MACROS_FILE.exists():
        return _normalized_macros(None)
    try:
        data = json.loads(MACROS_FILE.read_text(encoding="utf-8"))
        ok = isinstance(data, dict) and all(isinstance(v, dict) for v in data.values())
    except (OSError, ValueError):
        data, ok = None, False
    if not ok:
        # every DIFFERENT broken file gets its own copy (2026-11-14 review: only the
        # first one per run was kept, so a second hand-edit mistake could still erase macros)
        try:
            st = MACROS_FILE.stat()
            sig = (st.st_size, st.st_mtime_ns, st.st_ino)
        except OSError:
            sig = None
        if sig is None or sig != _MACROS_BACKED_UP_SIG:
            backup = MACROS_FILE.with_name(MACROS_FILE.name + ".broken-" +
                                           datetime.datetime.now().strftime("%Y%m%d-%H%M%S-%f"))
            try:
                shutil.copy2(MACROS_FILE, backup)
                MACROS_BACKUP, _MACROS_BACKED_UP_SIG, MACROS_NEW_BACKUP = backup, sig, True
            except OSError:
                pass
    return _normalized_macros(data)


def save_macro(profile, gkey, value, kind="keys"):
    """kind is 'keys' (a ydotool key-sequence string) or 'command' (a
    shell command string). Stored as {"type": ..., "value": ...} --
    g510_macro_daemon.py checks 'type' to decide how to replay it."""
    macros = load_macros()
    macros.setdefault(profile, {})[gkey] = {"type": kind, "value": value}
    atomic_write_text(MACROS_FILE, json.dumps(macros, indent=2))


def clear_macro(profile, gkey):
    macros = load_macros()
    macros.setdefault(profile, {}).pop(gkey, None)
    atomic_write_text(MACROS_FILE, json.dumps(macros, indent=2))


class RecorderThread(QThread):
    """Captures real keystrokes from the main keyboard while recording,
    grabbing the device so they don't also leak into whatever window has
    focus. Emits the final ydotool-ready 'code:value code:value ...'
    string when stopped, plus an ok flag -- same convention as
    ImageResizeWorker's finished_resize(..., bool) below, not a
    separate error signal.

    Real bug found via direct reproduction (crashed the whole process,
    SIGABRT, twice): evdev.InputDevice(MAIN_KEYBOARD_DEVICE) used to run
    unguarded -- if the keyboard isn't plugged in (or MAIN_KEYBOARD_DEVICE
    is ever stale), the exception escaped this QThread.run() entirely,
    which PyQt5 does not route through Python's normal exception
    handling -- it aborts the process. ImageResizeWorker (added later,
    see its own docstring) already wraps its whole run() in try/except
    for exactly this reason; this thread predates that pattern and
    never got the same treatment."""
    finished_recording = pyqtSignal(str, bool)  # sequence, ok

    def __init__(self):
        super().__init__()
        self._stop = False
        self._events = []

    def stop(self):
        self._stop = True

    def run(self):
        import select
        import evdev
        from evdev import ecodes
        try:
            dev = evdev.InputDevice(main_keyboard_device())
        except OSError:
            self.finished_recording.emit("", False)
            return
        # (2026-11-15) Grabbing while a key is still held (e.g. the Enter that
        # started recording) swallows its release -- the key then stays stuck
        # down for the rest of the desktop. Wait (bounded, 2 s) for every key
        # to be up first.
        deadline = time.monotonic() + 2.0
        try:
            while dev.active_keys() and time.monotonic() < deadline and not self._stop:
                time.sleep(0.02)
        except OSError:
            pass
        try:
            dev.grab()
        except OSError:
            try:
                dev.close()
            except OSError:
                pass
            self.finished_recording.emit("", False)
            return
        ok = True
        down = []   # keys held right now
        try:
            while not self._stop:
                # Poll with a short timeout instead of a blocking read --
                # read_loop() only checks _stop between events, so it can
                # hang forever if the user stops without pressing another
                # key. This checks _stop every 0.1s regardless.
                r, _, _ = select.select([dev.fd], [], [], 0.1)
                if not r:
                    continue
                for event in dev.read():
                    if event.type == ecodes.EV_KEY:
                        self._events.append(f"{event.code}:{event.value}")
                        if event.value == 1:
                            down.append(event.code)
                        elif event.value == 0 and event.code in down:
                            down.remove(event.code)
            # stopped with a key still held: without its release the macro would leave it stuck down
            self._events += [f"{code}:0" for code in reversed(down)]
        except OSError:
            # (2026-11-10) The keyboard dropped off USB mid-recording -- routine:
            # plugging/unplugging the headset jack re-enumerates the G510s.
            # This used to escape run() (and ungrab() below raised again on the
            # dead device), which aborts the whole GUI process (see above).
            ok = False
        finally:
            for cleanup in (dev.ungrab, dev.close):
                try:
                    cleanup()
                except OSError:
                    pass
        self.finished_recording.emit(" ".join(self._events) if ok else "", ok)


class MacroRecordDialog(QDialog):
    def __init__(self, profile, gkey, parent=None):
        super().__init__(parent)
        self.profile = profile
        self.gkey = gkey
        self.recorder = None
        self.recorded_sequence = None

        self.setWindowTitle(f"{profile} / {gkey}")
        layout = QVBoxLayout()

        macros = load_macros()
        existing = macros.get(profile, {}).get(gkey)
        if isinstance(existing, dict) and existing.get("type") == "command":
            status_text = f"Currently runs: {existing.get('value', '')}"
        elif existing:
            status_text = "Currently assigned (recorded keystrokes)."
        else:
            status_text = "Nothing assigned yet."
        self.status_label = QLabel(status_text)
        layout.addWidget(self.status_label)

        self.record_btn = QPushButton("Record")
        self.record_btn.setToolTip("Start recording a keystroke sequence -- press it again to stop")
        self.record_btn.clicked.connect(self.toggle_recording)
        layout.addWidget(self.record_btn)

        btn_row = QHBoxLayout()
        self.save_btn = QPushButton("Save")
        self.save_btn.setToolTip("Save the recorded keystroke sequence to this G-key")
        self.save_btn.clicked.connect(self.on_save)
        self.save_btn.setEnabled(False)
        clear_btn = QPushButton("Clear")
        clear_btn.setToolTip("Remove whatever is currently assigned to this G-key")
        clear_btn.clicked.connect(self.on_clear)
        cancel_btn = QPushButton("Cancel")
        cancel_btn.setToolTip("Close without changing this G-key's assignment")
        cancel_btn.clicked.connect(self.reject)
        btn_row.addWidget(self.save_btn)
        btn_row.addWidget(clear_btn)
        btn_row.addWidget(cancel_btn)
        layout.addLayout(btn_row)

        layout.addWidget(QLabel("<b>Or run a command instead:</b>"))
        cmd_row = QHBoxLayout()
        self.command_edit = QLineEdit()
        self.command_edit.setPlaceholderText("e.g. notify-send hello")
        self.command_edit.setToolTip("Any shell command to run when this G-key is pressed, instead of replaying keystrokes")
        if isinstance(existing, dict) and existing.get("type") == "command":
            self.command_edit.setText(existing.get("value", ""))
        save_cmd_btn = QPushButton("Save Command")
        save_cmd_btn.setToolTip("Save this shell command to this G-key")
        save_cmd_btn.clicked.connect(self.on_save_command)
        cmd_row.addWidget(self.command_edit)
        cmd_row.addWidget(save_cmd_btn)
        layout.addLayout(cmd_row)

        # (2026-11-15) No default button: QDialog made Record the auto-default,
        # so Enter (even in the command field) started a recording -- which
        # grabs the keyboard mid key-press. Enter in the command field now
        # saves the command instead.
        for btn in (self.record_btn, self.save_btn, clear_btn, cancel_btn, save_cmd_btn):
            btn.setAutoDefault(False)
            btn.setDefault(False)
        self.command_edit.returnPressed.connect(self.on_save_command)

        self.setLayout(layout)

    def toggle_recording(self):
        if self.recorder is None:
            self.status_label.setText("Recording... press your key combo, then click Stop.")
            self.record_btn.setText("Stop")
            # (2026-11-14) Save would store the PREVIOUS take while a new one runs
            self.save_btn.setEnabled(False)
            self.recorder = RecorderThread()
            self.recorder.finished_recording.connect(self.on_recorded)
            self.recorder.start()
        else:
            self.record_btn.setEnabled(False)  # ignore clicks until the thread actually finishes
            self.status_label.setText("Stopping...")
            self.recorder.stop()

    def _stop_recorder(self):
        """Stop and join the recording thread (it holds an exclusive grab on
        the keyboard). Called by EVERY way of closing this dialog."""
        if self.recorder is not None:
            # Real bug found via self-audit: a BOUNDED wait(2000) here
            # reopens the exact crash on_recorded() below already
            # documents and fixes with an unbounded wait() -- if
            # ungrab/close somehow took longer than 2s, super().reject()
            # would proceed to tear down this dialog (and its recorder
            # attribute) while the QThread could still genuinely be
            # alive, which is what caused "QThread: Destroyed while
            # thread is still running" there. The thread's own loop
            # checks _stop every ~100ms, so an unbounded wait here
            # doesn't meaningfully hang Cancel -- it's just no longer
            # racing against a clock that doesn't match that reality.
            self.recorder.stop()
            self.recorder.wait()

    def reject(self):
        self._stop_recorder()
        super().reject()

    # (2026-11-14) Save / Save Command / Clear close the dialog through accept()
    # (defined below, next to the macros-backup notice): it stops the recorder
    # too -- without that the whole keyboard stayed grabbed after the dialog
    # was gone, no typing anywhere until the app was killed.

    def on_recorded(self, sequence, ok):
        self.recorded_sequence = sequence
        if self.recorder is not None:
            # The signal can arrive just before Qt finishes tearing down
            # the OS thread -- wait() blocks until that's truly done
            # before we drop the last Python reference. Skipping this
            # causes "QThread: Destroyed while thread is still running"
            # and a hard process abort (confirmed -- this crashed twice).
            self.recorder.wait()
        self.recorder = None
        self.record_btn.setText("Record")
        self.record_btn.setEnabled(True)
        if not ok:
            self.status_label.setText("Keyboard not found -- is it plugged in?")
            self.save_btn.setEnabled(False)
            return
        self.status_label.setText(f"Captured {len(sequence.split())} events. Click Save to keep it.")
        self.save_btn.setEnabled(bool(sequence))

    def _report_macros_backup(self):
        """Tell the user right away if saving found macros.json damaged."""
        global MACROS_NEW_BACKUP
        if MACROS_NEW_BACKUP and MACROS_BACKUP is not None:
            MACROS_NEW_BACKUP = False
            QMessageBox.warning(self, "Macros file was damaged",
                                f"{MACROS_FILE} could not be read, so only readable macros were kept.\n\n"
                                f"The damaged file was copied to:\n{MACROS_BACKUP}")

    def accept(self):
        self._report_macros_backup()
        self._stop_recorder()
        QDialog.accept(self)

    def on_save(self):
        if self.recorded_sequence:
            save_macro(self.profile, self.gkey, self.recorded_sequence, kind="keys")
        self.accept()

    def on_save_command(self):
        cmd = self.command_edit.text().strip()
        if cmd:
            save_macro(self.profile, self.gkey, cmd, kind="command")
        self.accept()

    def on_clear(self):
        clear_macro(self.profile, self.gkey)
        self.accept()


def _card(title=None):
    """A titled panel: returns (widget, its QVBoxLayout)."""
    card = QWidget()
    card.setObjectName("Card")
    card.setAttribute(Qt.WA_StyledBackground, True)
    layout = QVBoxLayout(card)
    layout.setContentsMargins(14, 12, 14, 14)
    layout.setSpacing(6)
    if title:
        label = QLabel(title.upper())
        label.setObjectName("Title")
        layout.addWidget(label)
    return card, layout


class KeyboardTab(QWidget):
    """Unified Backlight + G-Keys view: a real keyboard-shaped canvas
    (see g510_canvas.py) next to a control panel, same overall pattern
    as the sibling G910 app's canvas+sidebar layout -- adapted here for
    a single-zone backlight (one live color for the whole board, not
    per-key) and 18 G-keys instead of 9.

    G-keys on the canvas open the existing macro-record dialog
    unchanged; M1/M2/M3 switch the active profile unchanged; a poll
    timer keeps the canvas's active-M-key highlight and MR indicator in
    sync with the daemon/hardware, exactly like the old GKeysTab did."""
    def __init__(self):
        super().__init__()
        # The daemon's live profile, not a hardcoded M1: the app may be
        # opened while M2 or M3 is active.
        try:
            live = active_profile_file().read_text().strip()
        except Exception:
            live = None
        self.current_profile = live if live in ("M1", "M2", "M3") else "M1"

        root = QVBoxLayout()
        root.setContentsMargins(0, 0, 0, 0)
        root.setSpacing(12)

        # ---- keyboard ----------------------------------------------
        hero = QWidget()
        hero.setObjectName("Hero")
        hero.setAttribute(Qt.WA_StyledBackground, True)
        hero_layout = QVBoxLayout(hero)
        hero_layout.setContentsMargins(12, 10, 12, 10)
        hero_layout.setSpacing(6)
        self.canvas = g510_canvas.G510Canvas()
        self.canvas.setSizePolicy(QSizePolicy.Fixed, QSizePolicy.Fixed)
        current_rgb = read_current_rgb()
        if current_rgb:
            self.canvas.set_board_color(QColor(*current_rgb))
        self.canvas.gkey_clicked.connect(self.open_key_dialog)
        self.canvas.mkey_clicked.connect(self.select_profile)
        hero_layout.addWidget(self.canvas, 0, Qt.AlignHCenter)
        hint = QLabel("Click a G-key to record a macro  \u2022  click M1/M2/M3 to switch profiles  \u2022  gold border = macro assigned")
        hint.setObjectName("Hint")
        hint.setAlignment(Qt.AlignCenter)
        hero_layout.addWidget(hint)
        root.addWidget(hero)

        cards = QHBoxLayout()
        cards.setSpacing(12)

        # ---- backlight ---------------------------------------------
        backlight, layout = _card("Backlight")
        backlight.setFixedWidth(330)
        self._pending_rgb = current_rgb or next(iter(COLOR_RGB.values()))
        hex_row = QHBoxLayout()
        hex_row.setSpacing(6)
        self.preview_swatch = QPushButton()
        self.preview_swatch.setFixedSize(32, 32)
        self.preview_swatch.setCursor(Qt.PointingHandCursor)
        self.preview_swatch.setToolTip("Open the colour picker")
        self.preview_swatch.clicked.connect(self.on_pick_color)
        self._set_preview_style(self._pending_rgb)
        hex_row.addWidget(self.preview_swatch)
        self.hex_edit = QLineEdit()
        self.hex_edit.setPlaceholderText("hex, e.g. 8000ff")
        self.hex_edit.setMaxLength(7)
        self.hex_edit.returnPressed.connect(self.on_apply_hex)
        hex_row.addWidget(self.hex_edit, 1)
        hex_apply_btn = QPushButton("Use")
        hex_apply_btn.setToolTip("Choose this hex colour (Apply sends it to the keyboard)")
        hex_apply_btn.clicked.connect(self.on_apply_hex)
        hex_row.addWidget(hex_apply_btn)
        layout.addLayout(hex_row)

        layout.addSpacing(4)
        swatch_row = QHBoxLayout()
        swatch_row.setSpacing(5)
        for name, rgb in COLOR_RGB.items():
            swatch_btn = QPushButton()
            swatch_btn.setToolTip(name)
            swatch_btn.setFixedSize(28, 24)
            swatch_btn.setCursor(Qt.PointingHandCursor)
            hexval = "#%02x%02x%02x" % rgb
            swatch_btn.setStyleSheet(
                f"QPushButton {{ background-color: {hexval}; border: 1px solid #2c3038; border-radius: 6px; }}"
                f"QPushButton:hover {{ border: 2px solid #ffffff; }}")
            swatch_btn.clicked.connect(lambda _, c=rgb: self.set_pending_color(c))
            swatch_row.addWidget(swatch_btn)
        swatch_row.addStretch()
        layout.addLayout(swatch_row)
        layout.addSpacing(4)

        action_row = QHBoxLayout()
        action_row.setSpacing(6)
        apply_btn = QPushButton("Apply")
        apply_btn.setObjectName("PanelPrimary")
        apply_btn.setToolTip("Sends the chosen colour to the keyboard and keeps it for the next boot")
        apply_btn.clicked.connect(self.on_apply)
        action_row.addWidget(apply_btn, 1)
        set_default_btn = QPushButton("Set as Default")
        set_default_btn.setToolTip("Keeps the chosen colour for the next boot without changing the keyboard now")
        set_default_btn.clicked.connect(self.on_set_as_default)
        action_row.addWidget(set_default_btn)
        layout.addLayout(action_row)
        note = QLabel("The G510s has one backlight colour for the whole board.")
        note.setObjectName("Hint")
        note.setWordWrap(True)
        layout.addWidget(note)
        layout.addStretch()
        cards.addWidget(backlight)

        # ---- macros in this profile --------------------------------
        macros_card, mlayout = _card("Macros")
        self.macros_title = macros_card.findChild(QLabel)
        self.macro_list_layout = QVBoxLayout()
        self.macro_list_layout.setSpacing(3)
        self.macro_list_layout.setContentsMargins(0, 0, 4, 0)
        container = QWidget()
        container.setLayout(self.macro_list_layout)
        scroll = QScrollArea()
        scroll.setWidgetResizable(True)
        scroll.setFrameShape(QFrame.NoFrame)
        scroll.setHorizontalScrollBarPolicy(Qt.ScrollBarAlwaysOff)
        scroll.setMinimumHeight(110)
        scroll.setSizePolicy(QSizePolicy.Preferred, QSizePolicy.Ignored)
        scroll.setWidget(container)
        mlayout.addWidget(scroll, 1)
        cards.addWidget(macros_card, 1)

        # ---- services ----------------------------------------------
        service_card, slayout = _card("Background services")
        service_card.setFixedWidth(250)
        service_row = QHBoxLayout()
        service_row.setSpacing(5)
        service_tooltips = {
            "start": "Start all 3 G510 services (LCD stats, buttons, macros) if they aren't running",
            "stop": "Stop all 3 G510 services -- the LCD, buttons, and macros will stop responding",
            "restart": "Restart all 3 G510 services -- use this after a config change that isn't picking up",
        }
        for label, action in (("Start", "start"), ("Stop", "stop"), ("Restart", "restart")):
            btn = QPushButton(label)
            btn.setToolTip(service_tooltips[action])
            btn.clicked.connect(lambda _, a=action: self.on_service_action(a))
            service_row.addWidget(btn)
        slayout.addLayout(service_row)
        # (2026-11-30) Self-repair: checks every part that has broken before
        # (src/g510_doctor.py), restarts our stopped services, says what's left.
        # Costs nothing until clicked: the doctor is imported and run only then.
        self.repair_btn = QPushButton(REPAIR_LABEL)
        self.repair_btn.setToolTip("Checks the keyboard, driver, udev rule, media keys and every service, "
                                   "restarts whatever stopped, and tells you what is left")
        self.repair_btn.clicked.connect(self.on_repair)
        slayout.addWidget(self.repair_btn)
        self._repair_thread = None
        service_note = QLabel("The LCD screens, the L-buttons and the G-key macros each run as a small "
                              "background service. Something not working? Click Check & Fix Problems.")
        service_note.setObjectName("Hint")
        service_note.setWordWrap(True)
        slayout.addWidget(service_note)
        slayout.addStretch()
        cards.addWidget(service_card)

        root.addLayout(cards)
        self.setLayout(root)
        self.refresh_assigned_keys()

        self.poll_timer = QTimer(self)
        self.poll_timer.timeout.connect(self.poll_hardware_state)
        self.poll_timer.start(500)

        self.lcd_mirror_timer = QTimer(self)
        self.lcd_mirror_timer.timeout.connect(self.refresh_lcd_mirror)

    def on_pick_color(self):
        """The full colour picker: chooses a colour, same as a preset
        or a typed hex; Apply is still what sends it."""
        color = QColorDialog.getColor(QColor(*self._pending_rgb), self, "Pick a colour")
        if color.isValid():
            self.hex_edit.setText(color.name()[1:])
            self.set_pending_color((color.red(), color.green(), color.blue()))

    def _refresh_macro_list(self):
        """What every G-key does in the current profile, at a glance."""
        while self.macro_list_layout.count():
            item = self.macro_list_layout.takeAt(0)
            if item.widget():
                item.widget().deleteLater()
        macros = load_macros().get(self.current_profile, {})
        self.macros_title.setText(f"MACROS IN {self.current_profile}")
        if not macros:
            empty = QLabel("No macros in this profile yet. Click a G-key on the keyboard above to record one.")
            empty.setObjectName("Hint")
            empty.setWordWrap(True)
            self.macro_list_layout.addWidget(empty)
        for gkey in sorted(macros, key=lambda k: int("".join(ch for ch in k if ch.isdigit()) or 0)):
            entry = macros[gkey]
            if isinstance(entry, dict) and entry.get("type") == "command":
                what = "runs: " + str(entry.get("value", ""))
            else:
                value = entry.get("value", "") if isinstance(entry, dict) else str(entry)
                presses = sum(1 for part in value.split() if part.endswith(":1"))
                what = f"types {presses} key press{'es' if presses != 1 else ''}"
            row = QWidget()
            row.setObjectName("ProfileRow")
            row.setAttribute(Qt.WA_StyledBackground, True)
            row.setSizePolicy(QSizePolicy.Preferred, QSizePolicy.Fixed)
            line = QHBoxLayout(row)
            line.setContentsMargins(10, 4, 4, 4)
            line.setSpacing(8)
            key_label = QLabel(gkey)
            key_label.setObjectName("MacroKey")
            key_label.setFixedWidth(34)
            line.addWidget(key_label)
            what_label = QLabel(what)
            what_label.setToolTip(what)
            what_label.setSizePolicy(QSizePolicy.Ignored, QSizePolicy.Preferred)
            line.addWidget(what_label, 1)
            edit_btn = QPushButton("Edit")
            edit_btn.clicked.connect(lambda _, g=gkey: self.open_key_dialog(g))
            line.addWidget(edit_btn)
            self.macro_list_layout.addWidget(row)
        self.macro_list_layout.addStretch()

    def showEvent(self, event):
        super().showEvent(event)
        self.lcd_mirror_timer.start(2000)
        self.refresh_lcd_mirror()   # at once, also the very first time

    def hideEvent(self, event):
        super().hideEvent(event)
        if not event.spontaneous():  # a real tab switch, not just the window being minimised
            self.lcd_mirror_timer.stop()

    def select_profile(self, name):
        self.current_profile = name
        self.canvas.set_active_mkey(name)
        self.refresh_assigned_keys()
        # Real bug, found via live use: clicking M1/M2/M3 here used to
        # be GUI-only -- the daemon (which decides what a physical
        # G-key press actually replays) never learned about it, and
        # the poll below would revert the highlight right back within
        # 500ms. Writing the same file the daemon itself writes makes
        # this a real profile switch, not a cosmetic one -- and makes
        # this call idempotent when poll_hardware_state calls it after
        # reading an unchanged file (same value written back, harmless).
        try:
            atomic_write_text(active_profile_file(), name)   # (2026-11-14) atomic: the daemon polls it
        except Exception:
            pass  # matches the daemon's own best-effort LED write

    def refresh_assigned_keys(self):
        """Which G-keys have a macro in the CURRENT profile -- drawn
        with a gold border on the canvas so it's visible at a glance,
        without opening each key's dialog to check."""
        assigned = load_macros().get(self.current_profile, {}).keys()
        self.canvas.set_assigned_keys(assigned)
        self._refresh_macro_list()

    def refresh_lcd_mirror(self):
        """Pushes the picture that is on the keyboard right now
        (live_frame()) into the canvas's LCD cell. (2027-01-02) It used
        to be drawn anew, and a fresh process can't know what L1's
        captain knows (a song plays, the PC is busy). A render failure (binary not built yet, transient
        error) just leaves the canvas showing its last good frame (or
        the placeholder, before the first one) rather than clearing it
        -- a missed tick shouldn't blank a screen that was fine a
        moment ago."""
        win = self.window()
        if not self.isVisible() or (win is not None and win.isMinimized()):
            return
        pixmap = live_frame()
        if pixmap is None:   # the screen program does not run: draw what it would show
            pixmap, _bounds, err = render_preview(read_active_screen_num(), tag="canvas", live=True)
        if pixmap is not None:
            self.canvas.set_lcd_pixmap(pixmap)

    def poll_hardware_state(self):
        try:
            live = active_profile_file().read_text().strip()
        except Exception:
            live = None
        if live in ("M1", "M2", "M3") and live != self.current_profile:
            self.select_profile(live)
        self.canvas.set_mr_active(read_macro_record_led())

    def open_key_dialog(self, gkey):
        dlg = MacroRecordDialog(self.current_profile, gkey, self)
        dlg.exec_()
        self.refresh_assigned_keys()  # a macro may have been saved or cleared

    def _set_preview_style(self, rgb):
        hexval = "#%02x%02x%02x" % rgb
        self.preview_swatch.setStyleSheet(
            f"QPushButton {{ background-color: {hexval}; border: 1px solid #3a3f4a; border-radius: 8px; }}"
            f"QPushButton:hover {{ border: 2px solid #ffffff; }}")

    def set_pending_color(self, rgb):
        """Updates the preview swatch + what Apply/Set as Default will
        act on -- does NOT touch the live backlight itself. Called by
        clicking a preset swatch or a valid hex Apply, same as G910's
        picker, but G510s keeps its own separate live/persist step
        rather than applying instantly on every click."""
        self._pending_rgb = rgb
        self._set_preview_style(rgb)

    def on_apply_hex(self):
        """Exact-value path alongside the presets, for anyone who
        already knows the hex they want or wants to match a color
        precisely rather than pick from the fixed preset list."""
        text = self.hex_edit.text().strip().lstrip("#")
        if len(text) != 6 or any(c not in "0123456789abcdefABCDEF" for c in text):
            QMessageBox.critical(self, "Invalid color", "Use 6 hex digits, e.g. 8000ff")
            return
        rgb = tuple(int(text[i:i + 2], 16) for i in (0, 2, 4))
        self.set_pending_color(rgb)

    def on_apply(self):
        ok, err = apply_backlight(self._pending_rgb)
        if not ok:
            QMessageBox.critical(self, "Error", err)
            return
        self.canvas.set_board_color(QColor(*self._pending_rgb))

    def on_set_as_default(self):
        ok, err = set_as_default(self._pending_rgb)
        if not ok:
            QMessageBox.critical(self, "Error", err)

    def on_service_action(self, action):
        ok, err = run_systemctl(action)
        if not ok:
            QMessageBox.critical(self, "Error", err)

    def on_repair(self):
        self.repair_btn.setEnabled(False)
        self.repair_btn.setText("Checking...")
        self._repair_thread = RepairThread()
        self._repair_thread.finished_report.connect(self._repair_done)
        self._repair_thread.start()

    def _repair_done(self, ok, head, body):
        self.repair_btn.setEnabled(True)
        self.repair_btn.setText(REPAIR_LABEL)
        box = QMessageBox(QMessageBox.Information if ok else QMessageBox.Warning,
                          REPAIR_LABEL.replace("&&", "&"), head, parent=self)   # titles show '&&' literally
        box.setTextFormat(Qt.PlainText)
        box.setStyleSheet("QLabel#qt_msgbox_label { font-size: 15px; font-weight: 700; }")
        box.setInformativeText(body)   # rich text: coloured marks, problems first
        # QMessageBox wraps to a narrow default; a spacer row keeps the list readable
        box.layout().addItem(QSpacerItem(560, 0, QSizePolicy.Minimum, QSizePolicy.Expanding),
                             box.layout().rowCount(), 0, 1, box.layout().columnCount())
        box.exec_()


# --- Custom Screens (v1.1): dashboards for L2-L5, mirrors the sensor
# table in g510_lcd_stats.c's SENSORS[] array. Keep the two in sync if a
# sensor is ever added or renamed -- there's no shared source of truth
# because one side is C and the other Python, by design (no JSON/IPC
# schema needed for something this small).
SENSOR_CHOICES = [
    ("CPU_PCT", "CPU %"),
    ("CPU_GHZ", "CPU GHz"),
    ("CPU_TEMP", "CPU Temp"),
    ("RAM_PCT", "RAM %"),
    ("RAM_AMOUNT", "RAM Used (amount)"),
    ("VRAM_PCT", "VRAM %"),
    ("VRAM_AMOUNT", "VRAM Used (amount)"),
    ("MAXTEMP", "Max Temp Seen"),
    ("GPU_PCT", "GPU %"),
    ("GPU_EDGE_TEMP", "GPU Edge Temp"),
    ("GPU_HOTSPOT_TEMP", "GPU Hotspot Temp"),
    ("GPU_VRAM_TEMP", "GPU VRAM Temp"),
    ("SWAP_PCT", "Swap %"),
    ("DISK_ROOT_PCT", "Disk % (root)"),
    ("DISK_SECONDARY_PCT", "Disk % (secondary)"),
    ("UPTIME", "Uptime"),
    ("NET_DOWN", "Network Download Speed"),
    ("NET_UP", "Network Upload Speed"),
    ("TIME", "Time"),
    ("DATE", "Date"),
    ("MEDIA_TITLE", "Media: Song Title"),
    ("MEDIA_ARTIST", "Media: Artist"),
    ("MEDIA_ELAPSED", "Media: Time Elapsed"),
    ("MB_TEMP1", "Motherboard Temp 1 (unlabeled)"),
    ("MB_TEMP2", "Motherboard Temp 2 (unlabeled)"),
    ("MB_TEMP3", "Motherboard Temp 3 (unlabeled)"),
    ("MB_TEMP4", "Motherboard Temp 4 (unlabeled)"),
    ("MB_TEMP5", "Motherboard Temp 5 (unlabeled)"),
    ("MB_TEMP6", "Motherboard Temp 6 (unlabeled)"),
]
SENSOR_LABELS = dict(SENSOR_CHOICES)

# Direct feedback: "the functions are weird, i dont know from that
# list what is what and exactly what they do." Plain-language
# one-liners shown live under the sensor dropdown -- the ones that
# aren't self-evident (MAXTEMP, the GPU Edge/Hotspot/VRAM temp split,
# the unlabeled motherboard sensors) are worded from the *real*
# semantics in g510_lcd_stats.c (checked directly, not assumed): MAXTEMP
# is "since this program started", not all-time; Edge vs Hotspot are
# two distinct, real AMD GPU sensors, not a duplicate/typo.
SENSOR_DESCRIPTIONS = {
    "CPU_PCT": "Overall CPU load, averaged across all cores.",
    "CPU_GHZ": "Current CPU clock speed.",
    "CPU_TEMP": "CPU package temperature.",
    "RAM_PCT": "RAM used, as a percentage of total.",
    "RAM_AMOUNT": "RAM used, as an actual amount (e.g. 12.3 GB).",
    "VRAM_PCT": "GPU VRAM used, as a percentage of total. AMD and NVIDIA cards; N/A on integrated graphics.",
    "VRAM_AMOUNT": "GPU VRAM used, as an actual amount.",
    "MAXTEMP": "Highest CPU temp seen since the LCD service last started -- not an all-time record.",
    "GPU_PCT": "GPU utilization. AMD and NVIDIA cards; N/A on Intel graphics and nouveau.",
    "GPU_EDGE_TEMP": "The GPU die's main temperature sensor -- what most tools just call \"GPU temp\".",
    "GPU_HOTSPOT_TEMP": "The single hottest point on the GPU die -- usually a bit higher than Edge Temp. AMD cards only.",
    "GPU_VRAM_TEMP": "GPU memory (VRAM) temperature -- separate from the GPU die itself. AMD and Intel Arc cards.",
    "SWAP_PCT": "Swap space used, as a percentage of total swap.",
    "DISK_ROOT_PCT": "Disk space used on your root (/) filesystem.",
    "DISK_SECONDARY_PCT": "Disk space used on a second drive. When you add it, you pick the drive's folder "
                          "(e.g. /run/media/you/MyDrive or /media/you/MyDrive); shows N/A while it's not mounted.",
    "UPTIME": "How long this PC has been running since boot.",
    "NET_DOWN": "Current network download speed.",
    "NET_UP": "Current network upload speed.",
    "TIME": "Current time (same clock as the L1 screen).",
    "DATE": "Current date (same clock as the L1 screen).",
    "MEDIA_TITLE": "Currently playing song title, via any MPRIS-compatible player (Spotify, browser tabs, VLC, etc). Blank if nothing's playing.",
    "MEDIA_ARTIST": "Currently playing artist, same source as Media: Song Title.",
    "MEDIA_ELAPSED": "Playback position, e.g. \"1:23/3:45\". Blank if nothing's playing.",
    "MB_TEMP1": "One of your motherboard's temperature sensors -- your hardware doesn't label what it measures.",
    "MB_TEMP2": "One of your motherboard's temperature sensors -- your hardware doesn't label what it measures.",
    "MB_TEMP3": "One of your motherboard's temperature sensors -- your hardware doesn't label what it measures.",
    "MB_TEMP4": "One of your motherboard's temperature sensors -- your hardware doesn't label what it measures.",
    "MB_TEMP5": "One of your motherboard's temperature sensors -- your hardware doesn't label what it measures.",
    "MB_TEMP6": "One of your motherboard's temperature sensors -- your hardware doesn't label what it measures.",
}

# Only sensors with an honest 0-100 scale (a true percent, or a
# temperature via the 0-90C convention already used on the main stats
# screen) can be shown as a bar -- matches is_percent/is_temp in the C
# SENSORS[] table exactly. Anything else offered as "Bar" would need a
# guessed scale, which we don't do.
BAR_CAPABLE_SENSORS = {
    "CPU_PCT", "CPU_TEMP", "RAM_PCT", "VRAM_PCT", "MAXTEMP",
    "GPU_PCT", "GPU_EDGE_TEMP", "GPU_HOTSPOT_TEMP", "GPU_VRAM_TEMP",
    "SWAP_PCT", "DISK_ROOT_PCT", "DISK_SECONDARY_PCT",
    "MB_TEMP1", "MB_TEMP2", "MB_TEMP3", "MB_TEMP4", "MB_TEMP5", "MB_TEMP6",
}

# Renamed from DISK_FRIGIDER_PCT (a personal nickname for one specific
# drive) to a generic name -- this alias means an existing
# custom_screens.txt element saved under the old key still loads and
# renders correctly instead of silently disappearing; the very next
# auto-save (this app saves on every edit, no separate Save button)
# rewrites it under the new key, a one-time silent migration, same
# pattern as this project's other old-path/old-key migrations.
LEGACY_SENSOR_ALIASES = {"DISK_FRIGIDER_PCT": "DISK_SECONDARY_PCT"}

# --- FanPilot sensors (2026-11-14) ---------------------------------------
# FanPilot (the fan-control app, separate project) writes every sensor it
# knows -- with its friendly names, plus fan RPM and duty -- to this file
# once a second. Elements use them as sensor=FP:<key>; g510_lcd_stats.c
# reads the same file (see fanpilot_load() there). Without FanPilot the
# dropdown is exactly what it was before.
FANPILOT_SENSORS_FILE = "/run/fanpilot/sensors.tsv"
# "Is FanPilot installed?" (only decides whether the greyed-out "start FanPilot"
# hint is shown). FanPilot's own install.sh puts it in /usr/local/bin; its
# Arch/.deb/.rpm packages put it in /usr/bin with the unit in /usr/lib/systemd.
FANPILOT_INSTALL_PATHS = (
    "/usr/local/bin/fanpilotd",
    "/usr/bin/fanpilotd",
    "/etc/systemd/system/fanpilotd.service",
    "/usr/lib/systemd/system/fanpilotd.service",
)
FANPILOT_MAX_AGE = 15  # seconds; FanPilot rewrites it every tick (interval up to 5 s)
# Same limits as fanpilot_load() in g510_lcd_stats.c (see docs/FANPILOT_SENSORS.md):
FANPILOT_MAX_ROWS = 256        # FanPilot lists temperatures first, fans last: keep room for every fan
FANPILOT_MAX_LINE = 510        # bytes per line without the newline (C buffer is 512)
FANPILOT_MAX_KEY = 47          # bytes; longer keys can't be stored by the LCD program
_FP_UNITS = {"temp": "°C", "rpm": "RPM", "pct": "%"}


def fanpilot_sensors(path=None, max_age=FANPILOT_MAX_AGE):
    """FanPilot's current sensor list, [] if FanPilot isn't running.
    Each item: {key (with FP: prefix), kind, short, label, value}."""
    try:
        # newline="": keep a CRLF's \r so the length check counts it like the C reader does
        with open(path or FANPILOT_SENSORS_FILE, encoding="utf-8", errors="replace", newline="") as f:
            lines = f.read().split("\n")
    except OSError:
        return []
    head = lines[0].split() if lines else []
    if len(head) < 4 or head[:2] != ["#", "fanpilot-sensors"] or head[2] != "1":
        return []
    try:
        if abs(datetime.datetime.now().timestamp() - int(head[3])) > max_age:
            return []
    except ValueError:
        return []
    out = []
    # Same limits as fanpilot_load() in g510_lcd_stats.c, so this list never offers a sensor
    # the LCD can't show.
    for line in lines[1:]:
        if len(out) >= FANPILOT_MAX_ROWS:
            break
        if len(line.encode("utf-8", "replace")) > FANPILOT_MAX_LINE:
            continue
        line = line.rstrip("\r")
        f = line.split("\t")
        if len(f) != 5 or not f[0] or f[1] not in _FP_UNITS:
            continue
        if len(f[0].encode("utf-8", "replace")) > FANPILOT_MAX_KEY:
            continue
        try:
            value = float(f[4]) if f[4] else None
        except ValueError:
            value = None
        if value is not None and (not math.isfinite(value) or abs(value) >= 1e6):
            value = None
        out.append({"key": "FP:" + f[0], "kind": f[1], "short": f[2][:4], "label": f[3], "value": value})
    return out


def fanpilot_installed():
    return any(os.path.exists(p) for p in FANPILOT_INSTALL_PATHS)


def register_fanpilot_sensors(items):
    """Make FanPilot sensors known to the shared lookup tables (labels,
    descriptions, bar capability) used by the rest of this tab."""
    for key in [k for k in BAR_CAPABLE_SENSORS if k.startswith("FP:")]:
        BAR_CAPABLE_SENSORS.discard(key)    # rebuilt below from the fresh read (a kind may change)
    for it in items:
        SENSOR_LABELS[it["key"]] = f"FanPilot: {it['label']}"
        now = "no reading right now" if it["value"] is None else f"right now {it['value']:g} {_FP_UNITS[it['kind']]}"
        SENSOR_DESCRIPTIONS[it["key"]] = (
            f"From FanPilot (your fan-control app): {it['label']} -- {now}. "
            f"Shown on the LCD as \"{it['short']}\". Shows N/A while FanPilot isn't running.")
        if it["kind"] in ("temp", "pct"):
            BAR_CAPABLE_SENSORS.add(it["key"])


def sensor_display_name(key):
    if key in SENSOR_LABELS:
        return SENSOR_LABELS[key]
    if key.startswith("FP:"):
        return f"FanPilot sensor {key[3:]} (FanPilot not running)"
    return key

CUSTOM_SCREEN_KEYS = ["L2", "L3", "L4", "L5"]
# L1 has three built-in screens (L1_SCREENS) and no ELEMENT lines of its own: it can be looked at here, not edited.
SCREEN_PREVIEW_KEYS = ["L1"] + CUSTOM_SCREEN_KEYS


MAX_IMAGES_PER_SCREEN = 2  # matches MAX_IMAGES in g510_lcd_stats.c
MAX_TEXTS_PER_SCREEN = 4  # matches MAX_TEXTS in g510_lcd_stats.c
MAX_TEXT_BYTES = 47   # text_t's content[48] in g510_lcd_stats.c
MAX_VISUALIZERS_PER_SCREEN = 1  # matches MAX_VISUALIZERS in g510_lcd_stats.c -- only one persistent audio-capture stream exists process-wide, a second visualizer element would just duplicate the same bar data
MAX_SENSORS = 8   # per screen; the LCD program's own limit (on_add_element has always enforced it)
CUSTOM_SCREENS_PANEL_WIDTH = 340  # single source of truth -- also used to compute how much a row's label can show before it needs eliding, see refresh_elements_list()
DEFAULT_VISUALIZER_WIDTH = 70
DEFAULT_VISUALIZER_HEIGHT = 37
TEXT_CHAR_PX = 6  # rough estimate for G15_TEXT_SMALL's per-character width -- no real font-metric access from Python for freeform text (same reason sensor elements originally needed the .meta sidecar), but text elements deliberately skip that mechanism (see on_add_text's docstring) so this stays an approximation, not pixel-perfect

# Direct request: "id like to be able to resize elements". libg15render
# only has 4 discrete built-in text sizes (checked the header: no
# continuous scaling exists), so "resize" for Number/Text elements
# means picking one of these, not a drag handle. Names shown in the
# UI; values are g510_lcd_stats.c's G15_TEXT_SMALL/MED/LARGE/HUGE (0-3).
FONT_SIZE_CHOICES = [(0, "Small"), (1, "Medium"), (2, "Large"), (3, "Huge")]
# Self-audit finding: a bar's own height stays fixed regardless of its
# value text's size (BAR_H doesn't scale), so Large/Huge next to a bar
# rendered as a big chunky number next to a thin line -- correct, just
# visually unbalanced. Bar values are capped at Medium; Number/Text
# elements can still use the full range.
MAX_BAR_FONT_SIZE = 1
# Real measured width/height scale relative to SMALL (rendered "88" on
# an actual canvas and scanned the lit-pixel bounding box, same
# technique used throughout this project for font metrics -- not
# guessed): SMALL=7x5, MED=9x6, LARGE=15x7, HUGE=13x10. Used only to
# scale TEXT_CHAR_PX/ELEMENT_HIT_H for freeform text's own estimated
# hit-box (see _element_rect) -- sensor elements get their bounds from
# the C-side .meta sidecar instead, unaffected by this.
FONT_SIZE_SCALE = {0: (1.0, 1.0), 1: (9 / 7, 6 / 5), 2: (15 / 7, 7 / 5), 3: (13 / 7, 10 / 5)}

CUSTOM_SCREEN_IMAGES_DIR = DATA_DIR / "custom_screen_images"


COORD_MIN, COORD_MAX = -LCD_WIDTH, 2 * LCD_WIDTH   # same clamp as g510_lcd_stats.c's parse_coord()


def _coord(v):
    return max(COORD_MIN, min(COORD_MAX, int(v)))


_SCREENS_SIG = None   # the screens file as this app last read or wrote it; None = there was none, "unreadable" = it could not be read


def _screens_sig():
    try:
        st = CUSTOM_SCREENS_FILE.stat()
        return st.st_size, st.st_mtime_ns, st.st_ino
    except OSError:
        return None


def load_custom_screens():
    """Returns {"L2": [ {kind:"sensor",sensor,style,x,y,width} or
    {kind:"image",path,x,y,width,height}, ... ], "L3": [...], ...}

    (2026-11-14) Parsed exactly like g510_lcd_stats.c reads the same file:
    split on plain spaces only (str.split() also split on non-breaking and
    other Unicode spaces and cut text short), x/y clamped like the C side
    (a huge hand-edited value crashed the editor on mouse-over), widths and
    heights validated like the C side, and a file that isn't valid UTF-8
    or can't be read no longer stops the app from starting."""
    global _SCREENS_SIG
    config = {k: [] for k in CUSTOM_SCREEN_KEYS}
    _SCREENS_SIG = _screens_sig()   # before reading: a change during it counts as new
    if not CUSTOM_SCREENS_FILE.exists():
        return config
    try:
        text = CUSTOM_SCREENS_FILE.read_text(encoding="utf-8", errors="replace")
    except OSError as e:
        _SCREENS_SIG = "unreadable"
        print(f"g510_app: can't read {CUSTOM_SCREENS_FILE}: {e}", file=sys.stderr)
        return config
    current = None
    for line in text.splitlines():
        line = line.strip()
        if line.startswith("SCREEN "):
            key = line.split(" ", 1)[1]
            current = key if key in config else None
        elif line.startswith("ELEMENT ") and current:
            el = {"kind": "sensor", "sensor": "", "style": "number", "x": 0, "y": 0, "width": 40, "font_size": 0}
            for tok in line[len("ELEMENT "):].split(" "):
                if "=" not in tok:
                    continue
                k, v = tok.split("=", 1)
                if k in ("x", "y", "width"):
                    try:
                        el[k] = _coord(v) if k in ("x", "y") else int(v)
                    except ValueError:
                        pass
                elif k == "font":
                    try:
                        el["font_size"] = int(v) if int(v) in (0, 1, 2, 3) else 0
                    except ValueError:
                        pass
                elif k in ("sensor", "style"):
                    el[k] = v
            if not 0 < el["width"] <= LCD_WIDTH:
                el["width"] = 40      # same rule as the C side
            if el["sensor"]:
                el["sensor"] = LEGACY_SENSOR_ALIASES.get(el["sensor"], el["sensor"])
                config[current].append(el)
        elif line.startswith("IMAGE ") and current:
            # "src" is optional and only present for images imported
            # since drag-resize was added: a copy of the original
            # source picture (not the already-downscaled/dithered
            # .bin) kept alongside it so a resize can re-convert from
            # real source quality instead of upscaling a 1-bit bitmap.
            # Older IMAGE lines without src= parse fine -- src just
            # stays absent, and those images fall back to no resize
            # handle (same as today: re-import to change size).
            im = {"kind": "image", "path": "", "x": 0, "y": 0, "width": 0, "height": 0, "src": None}
            for tok in line[len("IMAGE "):].split(" "):
                if "=" not in tok:
                    continue
                k, v = tok.split("=", 1)
                if k in ("x", "y", "width", "height"):
                    try:
                        im[k] = _coord(v) if k in ("x", "y") else int(v)
                    except ValueError:
                        pass
                elif k in ("path", "src"):
                    im[k] = v
            if im["path"] and 0 < im["width"] <= LCD_WIDTH and 0 < im["height"] <= LCD_HEIGHT:
                config[current].append(im)
        elif line.startswith("TEXT ") and current:
            # Underscores decode to spaces -- matches g510_lcd_stats.c's
            # own decoding exactly, keeps the space-delimited line
            # parser on both sides simple (no quoted-string handling).
            tx = {"kind": "text", "content": "", "x": 0, "y": 0, "font_size": 0}
            for tok in line[len("TEXT "):].split(" "):
                if "=" not in tok:
                    continue
                k, v = tok.split("=", 1)
                if k in ("x", "y"):
                    try:
                        tx[k] = _coord(v)
                    except ValueError:
                        pass
                elif k == "font":
                    try:
                        tx["font_size"] = int(v) if int(v) in (0, 1, 2, 3) else 0
                    except ValueError:
                        pass
                elif k == "content":
                    tx[k] = v.replace("_", " ")
            if tx["content"]:
                config[current].append(tx)
        elif line.startswith("VISUALIZER ") and current:
            vz = {"kind": "visualizer", "x": 0, "y": 0, "width": 0, "height": 0}
            for tok in line[len("VISUALIZER "):].split(" "):
                if "=" not in tok:
                    continue
                k, v = tok.split("=", 1)
                if k in ("x", "y", "width", "height"):
                    try:
                        vz[k] = _coord(v) if k in ("x", "y") else int(v)
                    except ValueError:
                        pass
            if 0 < vz["width"] <= LCD_WIDTH and 0 < vz["height"] <= LCD_HEIGHT:
                config[current].append(vz)
    return config


def save_custom_screens(config):
    global _SCREENS_SIG
    lines = []
    for key in CUSTOM_SCREEN_KEYS:
        lines.append(f"SCREEN {key}")
        for el in config[key]:
            if el.get("kind") == "image":
                src_part = f" src={el['src']}" if el.get("src") else ""
                lines.append(
                    f"IMAGE path={el['path']} width={el['width']} height={el['height']} "
                    f"x={el['x']} y={el['y']}{src_part}"
                )
            elif el.get("kind") == "text":
                # Spaces -> underscores, matching exactly what
                # load_custom_screens() and g510_lcd_stats.c both
                # decode back. A literal underscore the user typed
                # will round-trip as a space on reload -- a known,
                # accepted limitation (documented in
                # load_custom_screens()), not silent data corruption.
                content = el["content"].replace(" ", "_") or "_"
                lines.append(f"TEXT content={content} x={el['x']} y={el['y']} font={el.get('font_size', 0)}")
            elif el.get("kind") == "visualizer":
                lines.append(f"VISUALIZER x={el['x']} y={el['y']} width={el['width']} height={el['height']}")
            else:
                width = el.get("width", 40)
                lines.append(
                    f"ELEMENT sensor={el['sensor']} style={el['style']} "
                    f"x={el['x']} y={el['y']} width={width} font={el.get('font_size', 0)}"
                )
    atomic_write_text(CUSTOM_SCREENS_FILE, "\n".join(lines) + "\n")
    _SCREENS_SIG = _screens_sig()


def _parse_bounds_meta(meta_path):
    """Parses the .meta sidecar --preview writes alongside the image for
    custom screens: real per-element pixel bounds computed with the
    label font's actual glyph metrics, which Python has no way to
    compute itself. Returns {index: {"label_x1":.., ..., "bar_x1":.. (bar
    elements only)}}. Missing/unreadable file -> empty dict, callers
    fall back to an approximation rather than crashing."""
    bounds = {}
    try:
        text = meta_path.read_text()
    except Exception:
        return bounds
    for line in text.splitlines():
        parts = line.split()
        if not parts:
            continue
        try:
            idx = int(parts[0])
        except ValueError:
            continue
        entry = {}
        for tok in parts[1:]:
            if "=" not in tok:
                continue
            k, v = tok.split("=", 1)
            try:
                entry[k] = int(v)
            except ValueError:
                pass
        bounds[idx] = entry
    return bounds


def _estimated_size(el):
    """(w, h) in LCD pixels for the overflow check and "Fix overflow" --
    one definition for both (2026-11-10). Text used to count as ONE
    character wide, so a long text running off the right edge never
    showed the button, and Fix overflow never pulled it back."""
    if el.get("kind") in ("image", "visualizer"):
        return el.get("width", 0), el.get("height", 0)
    if el.get("kind") == "text":
        w_ratio, h_ratio = FONT_SIZE_SCALE.get(el.get("font_size", 0), (1.0, 1.0))
        return (max(TEXT_CHAR_PX, round(len(el.get("content", "")) * TEXT_CHAR_PX * w_ratio)),
                round(ELEMENT_HIT_H * h_ratio))
    return ELEMENT_HIT_W, ELEMENT_HIT_H


def _clamped_position(el):
    """Where "Bring off-screen elements back" puts el: as far in as it fits.
    An element bigger than the screen (a long text in a big size) ends at 0."""
    w, h = _estimated_size(el)
    return max(0, min(el["x"], LCD_WIDTH - w)), max(0, min(el["y"], LCD_HEIGHT - h))


def _can_bring_back(el):
    """True only when moving el would show more of it. (2026-11-30 bug: the check
    used "sticks out at all", so a text wider than the screen kept the button up
    forever and clicking it changed nothing.)"""
    return _clamped_position(el) != (el["x"], el["y"])


_PREVIEW_DIR = None


def _private_preview_dir():
    """$XDG_RUNTIME_DIR (per-user, 0700) when set. Otherwise
    /tmp/g510-lcd-<uid> -- but only if it's a real directory owned by us
    and not group/world-accessible: mkdir(exist_ok=True) alone happily
    accepted one another local user had pre-created. Anything else gets
    a fresh private mkdtemp() dir for this run."""
    global _PREVIEW_DIR
    if _PREVIEW_DIR is not None:
        return _PREVIEW_DIR
    runtime = os.environ.get("XDG_RUNTIME_DIR")
    if runtime and os.path.isdir(runtime):
        _PREVIEW_DIR = Path(runtime)
        return _PREVIEW_DIR
    cand = Path(tempfile.gettempdir()) / f"g510-lcd-{os.getuid()}"
    try:
        cand.mkdir(mode=0o700)
    except FileExistsError:
        pass
    except OSError:
        cand = None
    if cand is not None:
        try:
            st = os.lstat(cand)
            ok = stat.S_ISDIR(st.st_mode) and st.st_uid == os.getuid() and not (st.st_mode & 0o077)
        except OSError:
            ok = False
        if ok:
            _PREVIEW_DIR = cand
            return _PREVIEW_DIR
    _PREVIEW_DIR = Path(tempfile.mkdtemp(prefix="g510-lcd-"))
    return _PREVIEW_DIR


def live_frame():
    """The very picture on the keyboard, as g510_lcd_stats publishes it (publish_frame: 160x43 dots, 1 = dark,
    rewritten at least every few seconds). None when that program does not run."""
    path = Path(os.environ.get("XDG_RUNTIME_DIR", "/tmp"), "g510lcd_frame")
    try:
        if time.time() - path.stat().st_mtime > 5:
            return None
        data = path.read_bytes()
    except OSError:
        return None
    if len(data) != LCD_WIDTH * LCD_HEIGHT // 8:
        return None
    img = QImage(data, LCD_WIDTH, LCD_HEIGHT, LCD_WIDTH // 8, QImage.Format_Mono)
    img.setColorTable([0xffbed691, 0xff14280f])   # write_ppm's two colours
    return QPixmap.fromImage(img.convertToFormat(QImage.Format_RGB888))


def render_preview(screen_num, tag="app", live=False, face=0):
    """live: with the face the L key was pressed to, not your own screen; face: with this one.

    Runs the same C binary that draws the real LCD, in one-shot
    --preview mode, and returns (QPixmap, bounds, err) -- the pixmap is
    guaranteed pixel-identical to what the real screen shows, since
    it's the same drawing code. bounds is real per-element pixel
    geometry (see _parse_bounds_meta), empty dict for non-custom
    screens or if the sidecar wasn't written.

    `tag` picks the output file so independent callers (the Custom
    Screens editor's own live preview, the canvas's LCD-mirror
    thumbnail) never race on the same /tmp file -- two callers hitting
    this at once with the same tag could still interleave a partial
    read; distinct tags avoid that entirely rather than relying on
    both finishing fast enough not to matter."""
    if not STATS_BINARY.exists():
        return None, {}, "Not built yet -- run install.sh or rebuild the C programs."
    # Private per-user dir (2026-11-10): this used to be a fixed name in
    # world-writable /tmp, which another local user could pre-create or
    # feed a crafted image/.meta through, and two users' GUIs shared it.
    out_path = _private_preview_dir() / f"g510_app_preview_{tag}.ppm"
    try:
        result = subprocess.run(
            [str(STATS_BINARY), "--preview", str(screen_num), str(out_path), *(["live"] if live else [str(face)] if face else [])],
            capture_output=True, text=True, timeout=5,
        )
        if result.returncode != 0:
            return None, {}, f"Preview render failed: {result.stderr.strip()}"
    except Exception as e:
        return None, {}, f"Couldn't run preview: {e}"
    return _read_preview(out_path)


def _read_preview(out_path):
    """(QPixmap, bounds, err) from what --preview wrote."""
    try:
        data = out_path.read_bytes()
    except Exception as e:
        return None, {}, f"Couldn't read preview output: {e}"

    # Minimal hand-rolled P6 PPM parser -- avoids depending on Qt's
    # optional ppm plugin being present on whatever system this runs on.
    if not data.startswith(b"P6"):
        return None, {}, "Preview output wasn't a valid PPM image."
    parts = data.split(b"\n", 3)
    if len(parts) < 4:
        return None, {}, "Malformed PPM header."
    try:
        w, h = (int(x) for x in parts[1].split())
    except ValueError:
        return None, {}, "Malformed PPM header."
    pixels = parts[3]
    if len(pixels) < w * h * 3:
        return None, {}, "Truncated PPM data."
    # One call instead of a per-pixel setPixel() loop (6,880 Python calls
    # per frame, on the GUI thread, up to ~8x/s while dragging). .copy()
    # detaches the image from `pixels`, which goes away after this returns.
    img = QImage(pixels[:w * h * 3], w, h, 3 * w, QImage.Format_RGB888).copy()
    bounds = _parse_bounds_meta(Path(str(out_path) + ".meta"))
    return QPixmap.fromImage(img), bounds, None


PREVIEW_SCALE = 4
# Approximate click/drag hit box per element, in real LCD pixels (not
# scaled) -- there's no exact per-element width/height available from
# Python (the C renderer computes real text width using font metrics
# Python doesn't have access to), so this is a deliberately generous
# fixed size rather than pixel-perfect. Good enough to click and drag
# elements that are reasonably spaced, which is the normal case for an
# 8-element-max, 160x43 screen.
ELEMENT_HIT_W = 50
ELEMENT_HIT_H = 10
# Direct report: "the handle is always too small, or i cant find it"
# -- was 5 (a 40x40 screen-px target at PREVIEW_SCALE=4), bumped up
# for a meaningfully bigger, easier-to-land-on square, both visually
# (easier to spot once hovering reveals it) and for the actual click
# hit-test (same rect drives both).
RESIZE_HANDLE_PX = 8   # half-size of the little resize square, in LCD px
MIN_BAR_WIDTH = 10
MAX_BAR_WIDTH = 140
MIN_IMAGE_SIZE = 4     # smallest an image can be dragged down to, in LCD px


class ScreenPreviewCanvas(QWidget):
    """The live LCD preview, but interactive: click and drag an element
    to move it, or drag its resize handle (bar elements only) to change
    the bar's length -- both re-render the preview (throttled) as you
    go, same underlying --preview mechanism as before, just wired to
    mouse events instead of typed X/Y/width numbers."""
    element_moved = pyqtSignal(int, int, int)   # index, new_x, new_y (LCD-space)
    element_resized = pyqtSignal(int, int)        # index, new_width (LCD-space) -- bars only
    image_resize_requested = pyqtSignal(int, int, int)  # index, target_width, target_height (LCD-space)
    drag_started = pyqtSignal()
    drag_finished = pyqtSignal()

    def __init__(self):
        super().__init__()
        self._pixmap = None
        self._elements = []
        self._bounds = {}   # index -> real pixel geometry from the C renderer, see _parse_bounds_meta
        self._drag_index = None
        self._drag_offset = QPoint(0, 0)
        self._resize_index = None
        self._resize_kind = None  # "bar" or "image" -- which resize gesture is active
        self._resize_start_x = 0
        self._resize_start_width = 0
        # Live target size while dragging an image's corner handle --
        # separate from el["width"/"height"] on purpose: the actual
        # bitmap only gets regenerated by a background ImageResizeWorker
        # (see CustomScreensTab), so mutating the element's real size
        # here would let the drawn dashed box (and then the next
        # --preview render) claim a size the .bin file on disk doesn't
        # have yet -- same class of bug the atomic tmp+rename write fix
        # addressed on the C side, just on the Python/file side instead.
        # This is purely the visual target for the dashed selection box
        # while the real regeneration catches up in the background.
        self._image_resize_preview_wh = None
        self._hover_index = None  # bar element the mouse is currently near -- only ITS handle is drawn
        self.setFixedSize(LCD_WIDTH * PREVIEW_SCALE, LCD_HEIGHT * PREVIEW_SCALE)
        self.setMouseTracking(True)
        self.setCursor(Qt.ArrowCursor)

    def set_data(self, pixmap, elements, bounds=None):
        self._pixmap = pixmap
        self._elements = elements
        self._bounds = bounds or {}
        self.update()

    def _element_rect(self, index):
        el = self._elements[index]
        if el.get("kind") in ("image", "visualizer"):
            # Both kinds know their own exact size directly (image: set
            # at import time by png-to-lcd.py; visualizer: just a plain
            # x/y/width/height box, no font-metric unknown either) --
            # no need for the C-reported .meta bounds sensor elements need.
            return QRect(el["x"] * PREVIEW_SCALE, el["y"] * PREVIEW_SCALE,
                         el["width"] * PREVIEW_SCALE, el["height"] * PREVIEW_SCALE)
        if el.get("kind") == "text":
            # Estimated box (TEXT_CHAR_PX per character) -- same
            # category of approximation images already use, since
            # there's no real font-metric measurement for freeform
            # text (see on_add_text's docstring for why that's a
            # deliberate scope decision, not an oversight). Scaled by
            # FONT_SIZE_SCALE's real measured width/height ratios so a
            # Medium/Large/Huge text field's hit-box roughly tracks its
            # actual larger size instead of staying stuck at Small's.
            w_ratio, h_ratio = FONT_SIZE_SCALE.get(el.get("font_size", 0), (1.0, 1.0))
            est_w = max(20, round(len(el["content"]) * TEXT_CHAR_PX * w_ratio))
            est_h = round(ELEMENT_HIT_H * h_ratio)
            return QRect(el["x"] * PREVIEW_SCALE, el["y"] * PREVIEW_SCALE,
                         est_w * PREVIEW_SCALE, est_h * PREVIEW_SCALE)
        b = self._bounds.get(self._sensor_rank(index))
        if b and "label_x1" in b:
            # Real geometry: covers the label through the real end of
            # the VALUE TEXT (which for bar-style is drawn AFTER the
            # bar, not the bar's own edge) -- direct report: "the blue
            # bars... dont contain the whole variable element(name)".
            # value_x2 is a REAL measured width from the C side (see
            # measure_builtin_text_width() in g510_lcd_stats.c) -- the
            # old code used bar_x2 (missing bar-style's own trailing
            # value text entirely) or a fixed "+30" guess for
            # number-style, which badly undershot real long values
            # like a song title. Falls back to the old guess only if
            # value_x2 is somehow missing (e.g. a stale .meta from
            # before this field existed).
            x1, y1 = b["label_x1"], b["label_y1"]
            x2 = b.get("value_x2", b["label_x2"] + 30)
            y2 = max(b["label_y2"], b.get("bar_y2", 0))
            return QRect(x1 * PREVIEW_SCALE, y1 * PREVIEW_SCALE,
                         (x2 - x1) * PREVIEW_SCALE, (y2 - y1) * PREVIEW_SCALE)
        # Fallback for the brief window before the first real preview
        # has come back (or if the metadata sidecar is ever missing) --
        # approximate, not pixel-accurate, but never crashes.
        return QRect(
            el["x"] * PREVIEW_SCALE, el["y"] * PREVIEW_SCALE,
            ELEMENT_HIT_W * PREVIEW_SCALE, ELEMENT_HIT_H * PREVIEW_SCALE,
        )

    def _sensor_rank(self, index):
        """Real bug found by self-audit: g510_lcd_stats.c's --preview
        mode draws sensors, images, and text in three SEPARATE loops
        (see draw_custom_screen()), each with its own counter -- the
        .meta bounds sidecar's indices are therefore a sensor's rank
        among SENSOR elements only (0, 1, 2...), not its position in
        this combined sensor+image+text list. Looking bounds up by the
        raw combined index silently returns wrong (or missing) data for
        any sensor that has a text/image element before it in the list
        -- confirmed by building a sensor+image+sensor screen and
        diffing the returned rect against the real C-measured bounds
        directly, not assumed. This computes the correct lookup key."""
        return sum(1 for e in self._elements[:index] if e.get("kind", "sensor") == "sensor")

    def _resize_handle_rect(self, index):
        el = self._elements[index]
        b = self._bounds.get(self._sensor_rank(index))
        r = RESIZE_HANDLE_PX * PREVIEW_SCALE
        if el.get("kind") in ("image", "visualizer"):
            # Bottom-right corner of the element's own known box -- no
            # font-metric guess needed here (same reasoning as
            # _element_rect's image/visualizer case above).
            hx = (el["x"] + el["width"]) * PREVIEW_SCALE
            hy = (el["y"] + el["height"]) * PREVIEW_SCALE
            return QRect(hx - r, hy - r, r * 2, r * 2)
        if b and "bar_x2" in b:
            # Exactly where the real bar ends -- this is the fix for
            # the handle drifting away from the actual bar, reported
            # directly as the preview being "hard to control."
            hx = b["bar_x2"] * PREVIEW_SCALE
            hy = ((b["bar_y1"] + b["bar_y2"]) * PREVIEW_SCALE) // 2
            return QRect(hx - r, hy - r, r * 2, r * 2)
        hx = el["x"] * PREVIEW_SCALE + ELEMENT_HIT_W * PREVIEW_SCALE
        hy = el["y"] * PREVIEW_SCALE + (ELEMENT_HIT_H * PREVIEW_SCALE) // 2
        return QRect(hx - r, hy - r, r * 2, r * 2)

    def _element_at(self, pos):
        # Last element in the list is drawn/added most recently -- check
        # in reverse so an overlapping newer element wins, matching what
        # you'd visually expect to grab.
        for i in range(len(self._elements) - 1, -1, -1):
            if self._element_rect(i).contains(pos):
                return i
        return None

    def _resizable(self, el):
        if el.get("style") == "bar":
            return True
        if el.get("kind") == "visualizer":
            # Always resizable -- just a plain box, no re-conversion
            # from a source file needed the way images require.
            return True
        # Only images imported since drag-resize was added carry a
        # "src" (a kept copy of the real source picture) -- an older
        # image element has none, and re-converting from its own
        # already-downscaled 1-bit .bin would just upscale a dithered
        # bitmap into something worse, not a real resize. No handle
        # offered for those; re-importing still works as before.
        return el.get("kind") == "image" and bool(el.get("src"))

    def _resize_handle_at(self, pos):
        for i in range(len(self._elements) - 1, -1, -1):
            el = self._elements[i]
            if self._resizable(el) and self._resize_handle_rect(i).contains(pos):
                return i
        return None

    def paintEvent(self, event):
        painter = QPainter(self)
        if self._pixmap is not None:
            painter.drawPixmap(0, 0, self._pixmap)
        # Only the bar you're actively resizing, or the one you're
        # currently hovering near, gets its handle drawn -- showing
        # every bar's handle at once (the original approach) cluttered
        # a screen this small badly enough to be reported directly as
        # confusing ("wtf are the blue squares for?").
        handle_owner = self._resize_index if self._resize_index is not None else self._hover_index
        if handle_owner is not None and 0 <= handle_owner < len(self._elements) \
                and self._resizable(self._elements[handle_owner]):
            painter.setPen(QPen(QColor(120, 120, 120), 1))
            painter.setBrush(QColor(70, 140, 230, 180))
            painter.drawRect(self._resize_handle_rect(handle_owner))
        active = self._drag_index if self._drag_index is not None else self._resize_index
        if active is not None:
            painter.setPen(QPen(QColor(70, 140, 230), 2, Qt.DashLine))
            painter.setBrush(Qt.NoBrush)
            if self._resize_kind == "image" and self._image_resize_preview_wh:
                el = self._elements[active]
                w, h = self._image_resize_preview_wh
                rect = QRect(el["x"] * PREVIEW_SCALE, el["y"] * PREVIEW_SCALE,
                             w * PREVIEW_SCALE, h * PREVIEW_SCALE)
            else:
                rect = self._element_rect(active)
            painter.drawRect(rect)

    def mousePressEvent(self, event):
        if event.button() != Qt.LeftButton:
            return
        r_idx = self._resize_handle_at(event.pos())
        if r_idx is not None:
            el = self._elements[r_idx]
            self._resize_index = r_idx
            if el.get("kind") == "image":
                self._resize_kind = "image"
                self._image_resize_preview_wh = (el["width"], el["height"])
            elif el.get("kind") == "visualizer":
                # Unlike an image, no subprocess/re-conversion is ever
                # needed to change a visualizer's box size -- resize is
                # a cheap, direct, synchronous width/height update.
                self._resize_kind = "visualizer"
            else:
                self._resize_kind = "bar"
                self._resize_start_x = event.pos().x()
                self._resize_start_width = el.get("width", 40)
            self.update()
            self.drag_started.emit()
            return
        idx = self._element_at(event.pos())
        if idx is None:
            return
        self._drag_index = idx
        el = self._elements[idx]
        el_pos = QPoint(el["x"] * PREVIEW_SCALE, el["y"] * PREVIEW_SCALE)
        self._drag_offset = event.pos() - el_pos
        self.update()
        self.drag_started.emit()

    def mouseMoveEvent(self, event):
        if self._resize_index is not None and self._resize_kind == "image":
            self.setCursor(Qt.SizeFDiagCursor)
            el = self._elements[self._resize_index]
            target_w = round(event.pos().x() / PREVIEW_SCALE) - el["x"]
            target_h = round(event.pos().y() / PREVIEW_SCALE) - el["y"]
            target_w = max(MIN_IMAGE_SIZE, min(LCD_WIDTH, LCD_WIDTH - el["x"], target_w))
            target_h = max(MIN_IMAGE_SIZE, min(LCD_HEIGHT, LCD_HEIGHT - el["y"], target_h))
            if self._image_resize_preview_wh != (target_w, target_h):
                self._image_resize_preview_wh = (target_w, target_h)
                self.image_resize_requested.emit(self._resize_index, target_w, target_h)
            self.update()
            return

        if self._resize_index is not None and self._resize_kind == "visualizer":
            self.setCursor(Qt.SizeFDiagCursor)
            el = self._elements[self._resize_index]
            target_w = round(event.pos().x() / PREVIEW_SCALE) - el["x"]
            target_h = round(event.pos().y() / PREVIEW_SCALE) - el["y"]
            target_w = max(MIN_IMAGE_SIZE, min(LCD_WIDTH, LCD_WIDTH - el["x"], target_w))
            target_h = max(MIN_IMAGE_SIZE, min(LCD_HEIGHT, LCD_HEIGHT - el["y"], target_h))
            if el["width"] != target_w or el["height"] != target_h:
                el["width"], el["height"] = target_w, target_h
                self.element_resized.emit(self._resize_index, target_w)
            self.update()
            return

        if self._resize_index is not None:
            self.setCursor(Qt.SizeHorCursor)
            delta = round((event.pos().x() - self._resize_start_x) / PREVIEW_SCALE)
            new_width = max(MIN_BAR_WIDTH, min(MAX_BAR_WIDTH, self._resize_start_width + delta))
            el = self._elements[self._resize_index]
            if el.get("width", 40) != new_width:
                el["width"] = new_width
                self.element_resized.emit(self._resize_index, new_width)
            self.update()
            return

        if self._drag_index is None:
            idx = self._element_at(event.pos())
            over_handle = self._resize_handle_at(event.pos()) is not None
            new_hover = idx if (idx is not None and self._resizable(self._elements[idx])) else None
            if new_hover != self._hover_index:
                self._hover_index = new_hover
                self.update()
            if over_handle:
                is_image = idx is not None and self._elements[idx].get("kind") == "image"
                self.setCursor(Qt.SizeFDiagCursor if is_image else Qt.SizeHorCursor)
            elif idx is not None:
                self.setCursor(Qt.OpenHandCursor)
            else:
                self.setCursor(Qt.ArrowCursor)
            return
        self.setCursor(Qt.ClosedHandCursor)
        new_pos = event.pos() - self._drag_offset
        # Real bug found by self-audit, and it matches a direct report
        # ("elements still overflow under the screen where i cant take
        # out of"): this clamp only ever bounded the element's TOP-LEFT
        # corner to the visible screen, never its actual size -- so an
        # element could be dragged until most of its real content hung
        # off the bottom/right edge, at which point its now off-screen
        # hit-box made it hard or impossible to grab back. Measures the
        # element's real current size (via _element_rect, which already
        # has the fixed sensor-rank bounds lookup) and clamps so its
        # FAR edge can never leave the visible 160x43 screen either.
        rect = self._element_rect(self._drag_index)
        w_lcd = max(1, round(rect.width() / PREVIEW_SCALE))
        h_lcd = max(1, round(rect.height() / PREVIEW_SCALE))
        x = max(0, min(LCD_WIDTH - w_lcd, round(new_pos.x() / PREVIEW_SCALE)))
        y = max(0, min(LCD_HEIGHT - h_lcd, round(new_pos.y() / PREVIEW_SCALE)))
        el = self._elements[self._drag_index]
        if el["x"] != x or el["y"] != y:
            el["x"], el["y"] = x, y
            self.element_moved.emit(self._drag_index, x, y)
        self.update()

    def mouseReleaseEvent(self, event):
        if event.button() != Qt.LeftButton:
            return
        if self._resize_index is not None:
            self._resize_index = None
            self._resize_kind = None
            self._image_resize_preview_wh = None
            self.setCursor(Qt.ArrowCursor)
            self.update()
            self.drag_finished.emit()
            return
        if self._drag_index is None:
            return
        self._drag_index = None
        self.setCursor(Qt.ArrowCursor)
        self.update()
        self.drag_finished.emit()

    def leaveEvent(self, event):
        if self._hover_index is not None:
            self._hover_index = None
            self.update()


class ImageResizeWorker(QThread):
    """Runs png-to-lcd.py's conversion off the GUI thread. Direct
    finding from a self-audit: doing this subprocess call synchronously
    inside the 120ms drag_refresh_timer tick was measured (not assumed)
    at ~85-90ms per call -- meaning the UI thread was blocked roughly
    75% of the time while actively dragging an image's resize handle.
    Same QThread pattern already used for macro recording (see
    RecorderThread above) -- the app already trusts this approach for
    keeping the UI responsive during slower work."""
    finished_resize = pyqtSignal(int, int, int, bool)  # index, width, height, ok

    def __init__(self, index, src_path, out_path, target_w, target_h, png_to_lcd_path):
        super().__init__()
        self.index = index
        self.src_path = src_path
        self.out_path = out_path
        self.target_w = target_w
        self.target_h = target_h
        self.png_to_lcd_path = png_to_lcd_path

    def run(self):
        try:
            result = subprocess.run(
                [sys.executable, str(self.png_to_lcd_path), str(self.src_path), str(self.out_path),
                 str(self.target_w), str(self.target_h)],
                capture_output=True, text=True, timeout=15,
            )
        except Exception:
            self.finished_resize.emit(self.index, 0, 0, False)
            return
        if result.returncode != 0:
            self.finished_resize.emit(self.index, 0, 0, False)
            return
        try:
            w, h = (int(x) for x in result.stdout.split())
        except ValueError:
            self.finished_resize.emit(self.index, 0, 0, False)
            return
        self.finished_resize.emit(self.index, w, h, True)


class CustomScreensTab(QWidget):
    """AIDA64-style dashboard builder for the L2-L5 buttons. Pick a
    screen, add sensors with a display style, drag them into place on
    the live preview -- the preview is the real LCD-drawing code
    running in a one-shot mode, so what you see here is exactly what
    the keyboard will show."""
    def __init__(self):
        super().__init__()
        self.current_screen = "L2"
        self.face = 0            # 0 = your own screen, else a built-in face of this key
        self.config = load_custom_screens()
        self._face_proc = QProcess(self)     # draws the ready-made screens: some measure for 0.2 s first, which froze the window
        self._face_proc.finished.connect(self._on_face_drawn)
        self._face_drawing = None            # the (screen number, face) it is drawing

        # (2026-11-30 redesign, same look as the Keyboard page) one hero card on
        # top -- screen pills, the live LCD in a bezel, "show on keyboard" --
        # and three cards under it: add a sensor | add more | on this screen.
        root = QVBoxLayout()
        root.setContentsMargins(0, 0, 0, 0)
        root.setSpacing(12)

        canvas_col = QVBoxLayout()
        canvas_col.setSpacing(10)

        screen_row = QHBoxLayout()
        screen_row.setSpacing(8)
        self.screen_buttons = {}
        for key in SCREEN_PREVIEW_KEYS:
            btn = QPushButton("L1 · Captain" if key == "L1" else key)
            btn.setCheckable(True)
            btn.setObjectName("ScreenPill")
            btn.setToolTip("The captain shows what matters right now; press L1 again for the tour of every screen" if key == "L1" else f"Edit the {key} screen, shown by pressing the {key} button on the keyboard")
            btn.clicked.connect(lambda _, k=key: self.select_screen(k))
            screen_row.addWidget(btn)
            self.screen_buttons[key] = btn
        self.face_combo = QComboBox()
        self.face_combo.setToolTip("What this key shows: your own screen, which you edit here, or one of the built-in faces")
        self.face_combo.setSizeAdjustPolicy(QComboBox.AdjustToContents)   # the names differ per key; the first fill cut the longer ones
        self.face_combo.activated.connect(lambda i: self.select_screen(self.current_screen, i))
        screen_row.addWidget(self.face_combo)
        self.snail_combo = QComboBox()
        self.snail_combo.setToolTip("What the snail shows: how far he is on his way stands for this. Saved at once.")
        self.snail_combo.addItems(SNAIL_DATA)
        self.snail_combo.setCurrentIndex(read_snail())
        self.snail_combo.activated.connect(self.on_pick_snail)
        screen_row.addWidget(self.snail_combo)
        self._fill_faces()
        screen_row.addStretch()
        self.on_keyboard_label = QLabel("")
        self.on_keyboard_label.setObjectName("Hint")
        screen_row.addWidget(self.on_keyboard_label)
        self.show_on_kb_btn = QPushButton("Show on keyboard")
        self.show_on_kb_btn.setObjectName("PanelPrimary")
        self.show_on_kb_btn.setToolTip("Switch the keyboard's LCD to this screen now (same as pressing its L-button)")
        self.show_on_kb_btn.clicked.connect(self.on_show_on_keyboard)
        screen_row.addWidget(self.show_on_kb_btn)
        self.screen_buttons["L2"].setChecked(True)
        canvas_col.addLayout(screen_row)

        # Live, interactive preview -- scaled up 4x (160x43 -> 640x172)
        # so it's actually readable, tinted to match the real
        # green-on-black LCD. Elements are click-and-drag movable
        # directly on this; bar elements also get a small drag handle
        # to resize their length.
        self.preview_canvas = ScreenPreviewCanvas()
        self.preview_canvas.element_moved.connect(self.on_element_dragged)
        self.preview_canvas.element_resized.connect(self.on_element_resized)
        self.preview_canvas.image_resize_requested.connect(self.on_image_resize_requested)
        self.preview_canvas.drag_started.connect(self.on_drag_started)
        self.preview_canvas.drag_finished.connect(self.on_drag_finished)
        # Image-resize regen runs on a background ImageResizeWorker (see
        # class above) instead of blocking the GUI thread every timer
        # tick. At most one worker is ever in flight per drag -- a newer
        # request that arrives while one is still running is coalesced
        # into _image_resize_next rather than spawning overlapping
        # subprocesses; _image_resize_screen guards against a result
        # landing on the wrong screen if you somehow switch screens
        # while one is in flight. _image_resize_el is the actual element
        # dict object the worker was started for -- a real self-audit
        # bug: removing a different element earlier in the list while a
        # resize was in flight could shift a surviving element into the
        # same index, silently misapplying the resize to it. Checking
        # identity (`elements[index] is el_token`), not just the index
        # bound, is what actually closes that.
        self._image_resize_worker = None
        self._image_resize_next = None
        self._image_resize_screen = None
        self._image_resize_el = None
        # the live preview sits in an LCD bezel, centred, like the Keyboard page
        bezel = QWidget()
        bezel.setObjectName("LcdBezel")
        bezel.setAttribute(Qt.WA_StyledBackground, True)
        bezel_layout = QVBoxLayout(bezel)
        bezel_layout.setContentsMargins(10, 10, 10, 10)
        bezel_layout.addWidget(self.preview_canvas)
        canvas_col.addWidget(bezel, alignment=Qt.AlignHCenter)

        drag_hint = QLabel("Drag anything on the screen to move it   •   hover a bar or an image "
                           "for its resize handle   •   ⌂ brings an element back to the corner")
        drag_hint.setObjectName("Hint")
        drag_hint.setAlignment(Qt.AlignHCenter)
        canvas_col.addWidget(drag_hint)
        hero = QWidget()
        hero.setObjectName("Hero")
        hero.setAttribute(Qt.WA_StyledBackground, True)
        canvas_col.setContentsMargins(16, 14, 16, 14)
        hero.setLayout(canvas_col)
        root.addWidget(hero)

        cards = QHBoxLayout()
        cards.setSpacing(12)

        sensor_card, panel_layout = _card("Add a sensor")
        panel_layout.addWidget(QLabel("Sensor:"))
        self.sensor_combo = QComboBox()
        self.sensor_combo.setToolTip("Which stat/sensor to add to this screen -- see the description below once picked")
        for key, label in SENSOR_CHOICES:
            self.sensor_combo.addItem(label, key)
        self._fanpilot_keys = None
        self.reload_fanpilot_choices()
        self.sensor_combo.currentIndexChanged.connect(self.on_sensor_changed)
        panel_layout.addWidget(self.sensor_combo)

        # Direct feedback: "i dont know from that list what is what
        # and exactly what they do" -- live one-line explanation of
        # whatever's currently selected, not just a label to guess at.
        self.sensor_desc_label = QLabel("")
        self.sensor_desc_label.setObjectName("Status")
        self.sensor_desc_label.setWordWrap(True)
        panel_layout.addWidget(self.sensor_desc_label)

        self.style_combo = QComboBox()
        self.style_combo.setToolTip("Number: shows the raw value as text. Bar: a filled progress bar (only for sensors with a real 0-100 scale)")
        self.style_combo.addItem("Number", "number")
        self.style_combo.addItem("Bar", "bar")
        self.style_combo.currentIndexChanged.connect(self.on_style_changed)
        panel_layout.addWidget(QLabel("Style:"))
        panel_layout.addWidget(self.style_combo)

        # Direct request: "id like to be able to resize elements".
        # Shared between new sensor elements and new text elements --
        # both just render through g15r_renderString at whatever size
        # this picks (see FONT_SIZE_CHOICES). Applies to the sensor's
        # VALUE only; the label always stays the fixed custom font.
        panel_layout.addWidget(QLabel("Text Size:"))
        self.font_size_combo = QComboBox()
        self.font_size_combo.setToolTip("Size of this element's value text once added (Large/Huge are disabled for Bar style -- no room next to the bar)")
        for value, label in FONT_SIZE_CHOICES:
            self.font_size_combo.addItem(label, value)
        panel_layout.addWidget(self.font_size_combo)
        self.on_style_changed()  # style_combo starts on "Number" -- sync Large/Huge availability now

        self.bar_hint_label = QLabel(
            "No honest 0-100 scale for this sensor -- shows as a number."
        )
        self.bar_hint_label.setObjectName("Status")
        self.bar_hint_label.setWordWrap(True)
        self.bar_hint_label.hide()
        panel_layout.addWidget(self.bar_hint_label)
        # connect() above ran before this label existed, and Qt doesn't
        # retroactively fire currentIndexChanged for an already-selected
        # index -- populate the description for the startup selection.
        self.on_sensor_changed()

        self.add_btn = add_btn = QPushButton("Add")
        add_btn.setToolTip("Add the selected sensor to this screen -- drag it into place afterward")
        add_btn.setObjectName("PanelPrimary")
        add_btn.clicked.connect(self.on_add_element)
        panel_layout.addWidget(add_btn)
        panel_layout.addStretch()
        cards.addWidget(sensor_card, 1)

        # Image / text / visualizer: separate actions, their own card
        extras_card, extras_layout = _card("Add more")
        extras_card.setFixedWidth(240)
        self.import_image_btn = QPushButton("Import Image...")
        self.import_image_btn.setToolTip("Import a PNG/image, auto-converted to 1-bit for this screen -- simple high-contrast logos/icons look best, see G510_README.md")
        self.import_image_btn.clicked.connect(self.on_import_image)
        extras_layout.addWidget(self.import_image_btn)

        self.add_text_btn = QPushButton("Add Text...")
        self.add_text_btn.setToolTip("Add a short freeform label (e.g. a separator or a static caption)")
        self.add_text_btn.clicked.connect(self.on_add_text)
        extras_layout.addWidget(self.add_text_btn)

        self.add_visualizer_btn = QPushButton("Add Visualizer")
        self.add_visualizer_btn.setToolTip(
            "A live audio bar visualizer -- reacts to whatever's actually "
            "playing on this PC (any player: Brave, Spotify, VLC, etc)."
        )
        self.add_visualizer_btn.clicked.connect(self.on_add_visualizer)
        extras_layout.addWidget(self.add_visualizer_btn)
        extras_hint = QLabel("Images become 1-bit pixels: simple, high-contrast logos look best. "
                             "The visualizer dances to whatever is playing.")
        extras_hint.setObjectName("Hint")
        extras_hint.setWordWrap(True)
        extras_layout.addWidget(extras_hint)
        extras_layout.addStretch()
        cards.addWidget(extras_card)

        list_card, list_layout = _card("On this screen")
        list_card.setFixedWidth(CUSTOM_SCREENS_PANEL_WIDTH + 28)

        # Recovery for the drag-clamp bug: an element dragged before
        # this fix could have its content still hanging off the visible
        # screen edge, with its now off-screen hit-box making it hard
        # to grab back. Only shown when something's actually off-screen.
        self.fix_overflow_btn = QPushButton("Bring off-screen elements back")
        self.fix_overflow_btn.setToolTip("Pulls any element whose content hangs off the visible screen edge back into view")
        self.fix_overflow_btn.clicked.connect(self.on_fix_overflow)
        self.fix_overflow_btn.hide()
        list_layout.addWidget(self.fix_overflow_btn)

        # Scroll area: the window shape never depends on how many elements
        # a screen has (reported once: "if i add too many items they just
        # fall under the preview screen").
        elements_scroll = QScrollArea()
        elements_scroll.setWidgetResizable(True)
        elements_scroll.setMinimumHeight(150)
        elements_scroll.setFrameShape(QFrame.NoFrame)
        elements_scroll.setHorizontalScrollBarPolicy(Qt.ScrollBarAlwaysOff)
        elements_container = QWidget()
        self.elements_layout = QVBoxLayout()
        self.elements_layout.setSpacing(3)
        self.elements_layout.setContentsMargins(0, 0, 4, 0)
        self.elements_layout.addStretch()
        elements_container.setLayout(self.elements_layout)
        elements_scroll.setWidget(elements_container)
        list_layout.addWidget(elements_scroll, 1)
        cards.addWidget(list_card)
        root.addLayout(cards, 1)

        self.setLayout(root)

        self.on_sensor_changed()
        self.refresh_elements_list()
        self.refresh_preview()

        # Keeps the preview live (matches the real daemon's own refresh
        # cadence for these screens) so it feels the same as watching
        # the actual keyboard. NOT started here -- this tab is hidden
        # behind "Backlight + G-Keys" at startup, and showEvent()
        # below is what actually starts it once it's visible (see that
        # method's comment for why this matters).
        self.preview_timer = QTimer(self)
        self.preview_timer.timeout.connect(self.refresh_preview)

        # Separate, faster timer -- only running while actively
        # dragging -- so the preview visibly follows your mouse instead
        # of waiting up to a second for the next idle tick.
        self.drag_refresh_timer = QTimer(self)
        self.drag_refresh_timer.timeout.connect(self._on_drag_tick)

    def showEvent(self, event):
        # Real inefficiency found via direct audit (user: "figure out
        # why it takes so much RAM"): preview_timer used to run every
        # 1s FOREVER once this tab was built, spawning a subprocess and
        # re-rendering a PPM preview even while the Backlight + G-Keys
        # tab was the one actually visible. Qt fires showEvent/hideEvent
        # on a QTabWidget page precisely when it becomes the active/
        # inactive tab -- the natural hook to only do this work while
        # someone can actually see it. (This wasn't the GUI's main RAM
        # cost -- that's normal PyQt5/Qt baseline overhead, confirmed
        # stable, not leaking -- but it's real wasted CPU/subprocess
        # churn fixed for free while auditing.)
        super().showEvent(event)
        self.reload_fanpilot_choices()   # FanPilot may have been started/stopped meanwhile
        # (2026-11-14) the drive used to be compiled in; screens that already show
        # it need the new setting once, or they would just say N/A after updating
        if not getattr(self, "_disk_migration_asked", False):
            self._disk_migration_asked = True
            uses = any(el.get("sensor") == "DISK_SECONDARY_PCT"
                       for els in self.config.values() for el in els)
            if uses and not (DATA_DIR / "secondary_disk").exists():
                self._choose_secondary_disk()
        self.preview_timer.start(1000)
        self.refresh_preview()

    def hideEvent(self, event):
        super().hideEvent(event)
        self.preview_timer.stop()

    def _fill_faces(self):
        self.face_combo.clear()
        self.face_combo.addItems(([] if self.current_screen == "L1" else ["My own screen"]) + FACE_NAMES.get(self.current_screen, []))
        self.face_combo.setCurrentIndex(self.face)
        self.face_combo.setVisible(self.current_screen in FACE_NAMES)
        self.snail_combo.setVisible(self.current_screen == "L5" and self.face_combo.currentText().startswith("Snail"))

    def save_config(self):
        """Saves every screen -- unless the file is not the one this app read: then that one is loaded and
        shown instead. True = saved."""
        now = _screens_sig()
        if now is not None and now != _SCREENS_SIG:
            self.config = load_custom_screens()
            if _SCREENS_SIG == "unreadable":
                raise OSError(f"{CUSTOM_SCREENS_FILE} can't be read, so it was not overwritten")
            self.refresh_elements_list()
            self.refresh_preview()
            QMessageBox.warning(self, "Your screens were changed elsewhere",
                                "The saved screens were changed outside this window, so they were loaded again. "
                                "Your last change was not saved: please make it once more.")
            return False
        save_custom_screens(self.config)
        return True

    def on_pick_snail(self, n):
        try:
            atomic_write_text(DATA_DIR / "snail", f"{n}\n")
        except OSError as e:
            QMessageBox.warning(self, "Snail", f"Could not save the snail's data: {e}")
            self.snail_combo.setCurrentIndex(read_snail())
        self.refresh_preview()

    def select_screen(self, key, face=0):
        self.current_screen, self.face = key, face
        self._fill_faces()
        for k, btn in self.screen_buttons.items():
            btn.setChecked(k == key)
        editable = key != "L1" and not face
        l1_reason = "" if editable else "L1 picks among the ready-made screens by itself: it can't be edited." if key == "L1" else "A built-in face can't be edited -- pick \"My own screen\" above."
        self.sensor_combo.setEnabled(editable)
        self.sensor_combo.setToolTip(l1_reason)
        self.style_combo.setEnabled(editable)
        self.style_combo.setToolTip(l1_reason)
        self.add_btn.setEnabled(editable)
        self.add_btn.setToolTip(l1_reason)
        self.import_image_btn.setEnabled(editable)
        self.import_image_btn.setToolTip(l1_reason)
        self.add_text_btn.setEnabled(editable)
        self.add_text_btn.setToolTip(l1_reason)
        self.add_visualizer_btn.setEnabled(editable)
        self.add_visualizer_btn.setToolTip(
            l1_reason if not editable else
            "A live audio bar visualizer -- reacts to whatever's actually "
            "playing on this PC (any player: Brave, Spotify, VLC, etc)."
        )
        self.refresh_elements_list()
        self.refresh_preview()

    def reload_fanpilot_choices(self):
        """(Re)build the FanPilot section at the end of the sensor dropdown.
        Only touches the dropdown when the set of FanPilot sensors changed,
        so the current selection is kept."""
        items = fanpilot_sensors()
        register_fanpilot_sensors(items)
        keys = tuple((it["key"], it["label"], it["kind"]) for it in items)
        installed = fanpilot_installed()
        state = (keys, installed)
        if state == self._fanpilot_keys:
            if hasattr(self, "sensor_desc_label"):
                self.on_sensor_changed()     # same list, but the live value in the description changed
            return
        self._fanpilot_keys = state
        combo = self.sensor_combo
        current = combo.currentData()
        combo.blockSignals(True)
        while combo.count() > len(SENSOR_CHOICES):
            combo.removeItem(combo.count() - 1)
        if items:
            combo.insertSeparator(combo.count())
            for it in items:
                combo.addItem(SENSOR_LABELS[it["key"]], it["key"])
        elif installed:
            combo.insertSeparator(combo.count())
            combo.addItem("FanPilot sensors: start FanPilot to use fan speeds and its sensors", None)
            hint = combo.model().item(combo.count() - 1)
            if hint is not None:
                hint.setEnabled(False)
        idx = combo.findData(current) if current is not None else -1
        combo.setCurrentIndex(idx if idx >= 0 else 0)
        combo.blockSignals(False)
        if hasattr(self, "sensor_desc_label"):
            self.on_sensor_changed()

    def on_sensor_changed(self):
        sensor_key = self.sensor_combo.currentData()
        capable = sensor_key in BAR_CAPABLE_SENSORS
        self.bar_hint_label.setVisible(not capable)
        self.sensor_desc_label.setText(SENSOR_DESCRIPTIONS.get(sensor_key, ""))

    def on_style_changed(self):
        # Self-audit finding: Large/Huge next to a bar looks visually
        # unbalanced (the bar's own height doesn't scale). Grey those
        # two options out while "Bar" is selected instead of silently
        # capping whatever you picked -- so what's shown always matches
        # what you'll actually get.
        is_bar = self.style_combo.currentData() == "bar"
        model = self.font_size_combo.model()
        for value, _ in FONT_SIZE_CHOICES:
            item = model.item(value)
            item.setEnabled(not (is_bar and value > MAX_BAR_FONT_SIZE))
        if is_bar and self.font_size_combo.currentData() > MAX_BAR_FONT_SIZE:
            self.font_size_combo.setCurrentIndex(MAX_BAR_FONT_SIZE)

    def screen_number(self):
        """The number of the picked screen in the state file: L1 has three of them, L2-L5 are 2 to 5."""
        return L1_SCREENS[self.face] if self.current_screen == "L1" else int(self.current_screen[1])

    def _choose_secondary_disk(self):
        """(2026-11-14) The secondary-disk sensor needs to know WHICH drive:
        ask once (folder picker), store it in DATA_DIR/secondary_disk, which
        g510_lcd_stats.c reads. Returns False if the user cancelled."""
        cfg = DATA_DIR / "secondary_disk"
        try:
            current = cfg.read_text().strip()
        except OSError:
            current = ""
        if current:
            return True        # chosen before; the drive may just not be mounted right now
        user = os.environ.get("USER", "")
        start = next((d for d in (f"/run/media/{user}", f"/media/{user}", "/mnt") if Path(d).is_dir()), str(Path.home()))
        from PyQt5.QtWidgets import QFileDialog
        folder = QFileDialog.getExistingDirectory(self, "Which drive should this sensor show? (pick its folder)", start)
        if not folder:
            return False
        atomic_write_text(cfg, folder + "\n")
        return True

    def on_add_element(self):
        if self.current_screen == "L1":
            return  # button is disabled for this case, this is just a safety guard
        if not self.sensor_combo.currentData():
            return  # a separator or the greyed-out FanPilot hint, not a sensor
        elements = self.config[self.current_screen]
        sensor_count = sum(1 for el in elements if el.get("kind", "sensor") == "sensor")
        if sensor_count >= MAX_SENSORS:
            QMessageBox.warning(self, "Screen full", f"Each screen supports up to {MAX_SENSORS} sensor elements.")
            return
        if self.sensor_combo.currentData() == "DISK_SECONDARY_PCT" and not self._choose_secondary_disk():
            return
        # No X/Y fields anymore -- new elements land at a default spot
        # (stacked below whatever's already there) and you drag them
        # into their real place on the preview. y wraps back to the top
        # once it'd run off the bottom of the 43px screen, rather than
        # placing something permanently off-screen.
        #
        # Self-audit bug: this used to stagger by sensor_count alone,
        # so the Nth sensor and the Nth text element (or image) landed
        # on the exact same default spot -- e.g. the first-ever text
        # field and the first-ever sensor both defaulted to (6,6),
        # confirmed by reproducing it directly. Staggering by the
        # TOTAL element count on screen instead means a freshly-added
        # element never lands on top of whatever was added right
        # before it, regardless of kind.
        default_y = (6 + 12 * len(elements)) % LCD_HEIGHT
        elements.append({
            "kind": "sensor",
            "sensor": self.sensor_combo.currentData(),
            "style": self.style_combo.currentData(),
            "x": 6,
            "y": default_y,
            "width": 40,
            "font_size": self.font_size_combo.currentData(),
        })
        self.save_config()
        self.refresh_elements_list()
        self.refresh_preview()

    def on_import_image(self):
        if self.current_screen == "L1":
            return  # button is disabled for this case, this is just a safety guard
        elements = self.config[self.current_screen]
        image_count = sum(1 for el in elements if el.get("kind") == "image")
        if image_count >= MAX_IMAGES_PER_SCREEN:
            QMessageBox.warning(
                self, "Screen full",
                f"Each screen supports up to {MAX_IMAGES_PER_SCREEN} images -- "
                "the 160x43 screen is small, more than that rarely fits usefully anyway."
            )
            return

        src_path, _ = QFileDialog.getOpenFileName(
            self, "Choose an image", str(Path.home()),
            "Images (*.png *.jpg *.jpeg *.bmp *.gif)",
        )
        if not src_path:
            return

        CUSTOM_SCREEN_IMAGES_DIR.mkdir(exist_ok=True)
        # A stable, filesystem-safe name derived from the source file,
        # with a numeric suffix if that name's already taken -- so
        # re-importing the same file twice (or two different files with
        # the same name) doesn't silently clobber an existing one.
        stem = "".join(c if c.isalnum() else "_" for c in Path(src_path).stem) or "image"
        # (2026-11-15) Capped at 60 bytes, cut on a UTF-8 boundary: the C
        # side keeps the relative path in a fixed buffer, and a long
        # (often non-Latin, multi-byte) name used to be silently never drawn.
        stem = stem.encode("utf-8")[:60].decode("utf-8", "ignore") or "image"
        out_path = CUSTOM_SCREEN_IMAGES_DIR / f"{stem}.bin"
        n = 1
        while out_path.exists():
            out_path = CUSTOM_SCREEN_IMAGES_DIR / f"{stem}_{n}.bin"
            n += 1

        # Keep a copy of the real source picture alongside the
        # converted .bin (same disambiguated stem, original extension)
        # -- needed so a later resize can re-convert from real
        # quality instead of upscaling the already-downscaled 1-bit
        # bitmap. Not the same file the user picked: that path could
        # move or be deleted later, this copy is self-contained under
        # DATA_DIR like everything else this app persists.
        src_ext = Path(src_path).suffix or ".png"
        src_copy_path = out_path.with_suffix(src_ext)
        try:
            shutil.copyfile(src_path, src_copy_path)
        except OSError:
            src_copy_path = None  # resize just won't be offered for this image

        # Initial import always goes through png-to-lcd.py's own
        # automatic resize + dithering (already Floyd-Steinberg,
        # confirmed the right algorithm for this) at a sane default
        # size -- 60px is a reasonable default max width for a 160px
        # screen that likely also has sensor elements on it. Dragging
        # the resize handle afterward (see ScreenPreviewCanvas) reruns
        # this exact same converter at a new target size, so quality
        # stays consistent between import and resize.
        max_width = 60
        png_to_lcd = PROJECT_DIR / "src" / "png-to-lcd.py"

        def failed(msg):
            # (2026-11-14) a failed import used to leave its files behind in the data folder
            for leftover in (src_copy_path, out_path):
                if leftover is not None:
                    try:
                        Path(leftover).unlink()
                    except OSError:
                        pass
            QMessageBox.critical(self, "Import failed", msg)

        try:
            result = subprocess.run(
                [sys.executable, str(png_to_lcd), src_path, str(out_path), str(max_width), str(LCD_HEIGHT)],
                capture_output=True, text=True, timeout=15,
            )
        except Exception as e:
            failed(f"Couldn't run the converter: {e}")
            return
        if result.returncode != 0:
            failed(result.stderr.strip() or "Unknown error converting the image.")
            return
        try:
            w, h = (int(x) for x in result.stdout.split())
        except ValueError:
            failed(f"Unexpected converter output: {result.stdout!r}")
            return

        # Stagger by the TOTAL element count on screen, not just other
        # images -- same cross-kind collision fix as on_add_element
        # (an image and a same-numbered sensor/text used to be able to
        # land on the same default spot).
        default_x = min(6 + 20 * len(elements), max(0, LCD_WIDTH - w))
        default_y = min(6 + 15 * len(elements), max(0, LCD_HEIGHT - h))
        elements.append({
            "kind": "image",
            "path": f"custom_screen_images/{out_path.name}",  # relative -- matches how the C side resolves it against data_dir()
            "src": f"custom_screen_images/{src_copy_path.name}" if src_copy_path else None,
            "x": default_x, "y": default_y,
            "width": w, "height": h,
        })
        self.save_config()
        self.refresh_elements_list()
        self.refresh_preview()

    def on_add_text(self):
        """Freeform text, not tied to a sensor -- direct request: "L3
        L4 L5 have hard coded text i cant edit move do anything with.
        add an option for me to add text fields too" (referring to the
        "not set up yet" placeholder). Deliberately skips the .meta
        bounds mechanism sensor elements use (that needs real
        font-metric measurement from the C side, keyed to a shared
        index between C's sensor-only array and Python's combined
        list -- extending that correctly for a third element kind
        wasn't worth the risk for a freeform-text feature); hit-testing
        instead uses a simple estimated box, the same category of
        approximation images already accept for their own bounds."""
        if self.current_screen == "L1":
            return  # button is disabled for this case, this is just a safety guard
        elements = self.config[self.current_screen]
        text_count = sum(1 for el in elements if el.get("kind") == "text")
        if text_count >= MAX_TEXTS_PER_SCREEN:
            QMessageBox.warning(
                self, "Screen full",
                f"Each screen supports up to {MAX_TEXTS_PER_SCREEN} text fields -- "
                "the 160x43 screen is small, more than that rarely fits usefully anyway."
            )
            return

        content, label = "", "Text to show on the screen:"
        while True:
            content, ok = QInputDialog.getText(self, "Add text", label, text=content)
            content = content.strip()
            if not ok or not content:
                return
            if len(content.encode()) <= MAX_TEXT_BYTES:
                break
            label = f"Too long: the keyboard shows up to {MAX_TEXT_BYTES} letters (accented ones count double). Please shorten it:"

        # Same staggered-default-position pattern as on_add_element/
        # on_import_image, staggered by the TOTAL element count (see
        # on_add_element for the cross-kind collision this fixes) --
        # otherwise a second text field (or a sensor/image added right
        # after one) could land exactly on top of it.
        default_y = (6 + 12 * len(elements)) % LCD_HEIGHT
        elements.append({
            "kind": "text", "content": content, "x": 6, "y": default_y,
            "font_size": self.font_size_combo.currentData(),
        })
        self.save_config()
        self.refresh_elements_list()
        self.refresh_preview()

    def on_add_visualizer(self):
        """Real-time audio bar visualizer -- direct request: "add ...
        a little visualizer" alongside media info, refined with a
        reference image to a segmented, blocky multi-bar look. Capped
        at 1 per screen (see MAX_VISUALIZERS_PER_SCREEN) since there's
        exactly one persistent audio-capture stream process-wide."""
        if self.current_screen == "L1":
            return  # button is disabled for this case, this is just a safety guard
        elements = self.config[self.current_screen]
        viz_count = sum(1 for el in elements if el.get("kind") == "visualizer")
        if viz_count >= MAX_VISUALIZERS_PER_SCREEN:
            QMessageBox.warning(
                self, "Screen full",
                f"Each screen supports up to {MAX_VISUALIZERS_PER_SCREEN} visualizer -- "
                "only one audio stream is captured at a time, a second would just repeat it."
            )
            return

        default_x = min(6, max(0, LCD_WIDTH - DEFAULT_VISUALIZER_WIDTH))
        default_y = min(3, max(0, LCD_HEIGHT - DEFAULT_VISUALIZER_HEIGHT))
        elements.append({
            "kind": "visualizer", "x": default_x, "y": default_y,
            "width": DEFAULT_VISUALIZER_WIDTH, "height": DEFAULT_VISUALIZER_HEIGHT,
        })
        self.save_config()
        self.refresh_elements_list()
        self.refresh_preview()

    def on_remove_element(self, index):
        gone = self.config[self.current_screen].pop(index)
        if self.save_config() and gone.get("kind") == "image":
            used = {el.get(k) for els in self.config.values() for el in els for k in ("path", "src")}
            for rel in (gone["path"], gone.get("src")):
                f = (DATA_DIR / rel).resolve() if rel and rel not in used else None
                if f and f.parent == CUSTOM_SCREEN_IMAGES_DIR.resolve():   # the file is hand-editable: only our own folder
                    try:
                        f.unlink(missing_ok=True)
                    except OSError as e:
                        print(f"g510_app: couldn't remove {f}: {e}", file=sys.stderr)
        self.refresh_elements_list()
        self.refresh_preview()

    def on_reset_position(self, index):
        # Direct request: "add a 'reset position' button for elements,
        # in case i lose them off screen too" -- always snaps back to
        # the visible top-left corner (0,0), regardless of element
        # kind or how it ended up off-screen (a hand-edited
        # custom_screens.txt, a stale migrated position, etc.) --
        # simpler and more predictable than trying to guess "where it
        # should go back to".
        el = self.config[self.current_screen][index]
        el["x"], el["y"] = 0, 0
        self.save_config()
        self.refresh_elements_list()
        self.refresh_preview()

    def on_fix_overflow(self):
        # Same size estimate refresh_elements_list uses to decide
        # whether to show this button -- clamps each offending element
        # back so its far edge stays on the visible 160x43 screen,
        # same rule the drag-clamp fix now enforces for new drags.
        for el in self.config[self.current_screen]:
            el["x"], el["y"] = _clamped_position(el)
        self.save_config()
        self.refresh_elements_list()
        self.refresh_preview()

    def on_cycle_font_size(self, index):
        el = self.config[self.current_screen][index]
        # Bars cap at Medium -- same reasoning as on_style_changed's
        # greyed-out Large/Huge options, applied here too so an
        # existing bar element can't cycle past it either.
        is_bar = el.get("kind") == "sensor" and el.get("style") == "bar"
        max_size = MAX_BAR_FONT_SIZE if is_bar else len(FONT_SIZE_CHOICES) - 1
        el["font_size"] = (el.get("font_size", 0) + 1) % (max_size + 1)
        self.save_config()
        self.refresh_elements_list()
        self.refresh_preview()

    def on_element_dragged(self, index, x, y):
        # Called continuously while dragging. Saving here (a cheap text
        # write, not the render itself) is what actually makes the live
        # preview live -- render_preview() runs the real C binary,
        # which reads custom_screens.txt fresh from disk every time.
        # Without saving mid-drag, the drag_refresh_timer's periodic
        # refresh_preview() calls kept re-rendering the OLD saved
        # position the whole time you were dragging -- only the dashed
        # selection outline moved with the mouse, the actual rendered
        # bar/label stayed frozen until release. Real bug, reported
        # directly as the preview being "hard to control."
        # (2026-11-10) Batched: this fires on every mouse-move event, and
        # used to rewrite the config AND tear down/rebuild every row of
        # the side panel each time (the rows don't even show positions).
        # Now it just marks the config dirty; the 120 ms drag tick saves
        # right before it re-renders (same "preview is live" result), and
        # on_drag_finished rebuilds the list once.
        self._drag_dirty = True

    def on_element_resized(self, index, width):
        # Same idea and same fix as on_element_dragged.
        self._drag_dirty = True

    def _on_drag_tick(self):
        if getattr(self, "_drag_dirty", False):
            self.save_config()
            self._drag_dirty = False
        self.refresh_preview()

    def on_image_resize_requested(self, index, target_w, target_h):
        # Deliberately NOT the same pattern as on_element_resized: a bar
        # resize is just a number, cheap to save on every mouse-move
        # event. An image resize has to re-run png-to-lcd.py and rewrite
        # the .bin file on disk -- self-audit measured that at ~85-90ms
        # per call, so it runs on a background ImageResizeWorker instead
        # of blocking the GUI thread. If one's already running, the
        # latest target is coalesced into _image_resize_next rather than
        # piling up overlapping subprocesses; _start_image_resize_worker
        # picks that up the moment the current one finishes.
        if self._image_resize_worker is not None and self._image_resize_worker.isRunning():
            self._image_resize_next = (index, target_w, target_h, self.current_screen)
            return
        self._start_image_resize_worker(index, target_w, target_h)

    def _start_image_resize_worker(self, index, target_w, target_h, screen=None):
        screen = screen or self.current_screen
        elements = self.config.get(screen, [])
        if index >= len(elements):
            return
        el = elements[index]
        if el.get("kind") != "image" or not el.get("src"):
            return
        src_full = DATA_DIR / el["src"]
        out_full = DATA_DIR / el["path"]
        png_to_lcd = PROJECT_DIR / "src" / "png-to-lcd.py"
        self._image_resize_screen = screen
        # Real bug found by self-audit: an index alone isn't a stable
        # identity across an async gap. Removing (or reordering) an
        # earlier element while this worker is still running would
        # leave a DIFFERENT element sitting at `index` by the time the
        # result comes back -- confirmed with a real "remove element 0
        # while resizing element 0" race, which misapplied the resize
        # to the surviving element that shifted into that slot. `el`
        # itself is the same dict object Python already holds a
        # reference to in the list -- keeping that reference lets
        # _on_image_resize_finished verify identity (`is`), not just
        # a bounds check, before writing anything.
        self._image_resize_el = el
        worker = ImageResizeWorker(index, src_full, out_full, target_w, target_h, png_to_lcd)
        worker.finished_resize.connect(self._on_image_resize_finished)
        self._image_resize_worker = worker
        worker.start()

    def _on_image_resize_finished(self, index, w, h, ok):
        started_on = self._image_resize_screen
        el_token = self._image_resize_el
        # Same reasoning as RecorderThread's reject()/on_recorded() above
        # (see their comments) -- this signal fires as the last thing
        # run() does before returning, but that's not a hard guarantee
        # the underlying OS thread has fully wound down by the time this
        # slot runs. RecorderThread hit this as a reproduced crash;
        # worker.start() here is short-lived (a single subprocess.run()
        # call, no extra teardown work after it returns) so the race
        # window is narrower, but it's the exact same QThread lifecycle
        # mechanics -- wait() here is effectively instant in practice,
        # the same low-cost trade already made for RecorderThread.
        self._image_resize_worker.wait()
        self._image_resize_worker = None
        self._image_resize_el = None
        # (2026-11-15) Applied to the screen the resize STARTED on, even if
        # the tab changed meanwhile: the .bin on disk was already rewritten
        # at the new size, so dropping the new width/height left a config
        # that no longer matched the file -- C rejects that and the image
        # vanished. The identity check still guards against a wrong element.
        if ok and started_on is not None:
            elements = self.config.get(started_on, [])
            if index < len(elements) and elements[index] is el_token:
                elements[index]["width"], elements[index]["height"] = w, h
                self.save_config()
                if started_on == self.current_screen:
                    self.refresh_preview()
        if self._image_resize_next is not None:
            next_index, next_w, next_h, next_screen = self._image_resize_next
            self._image_resize_next = None
            self._start_image_resize_worker(next_index, next_w, next_h, next_screen)

    def on_drag_started(self):
        # Pause the 1s idle timer while the 120ms drag timer takes
        # over -- both ultimately call the same refresh_preview(),
        # writing to the same file; no reason to run both at once.
        self.preview_timer.stop()
        self.drag_refresh_timer.start(120)

    def on_drag_finished(self):
        self.drag_refresh_timer.stop()
        self.save_config()
        self._drag_dirty = False
        self.refresh_elements_list()
        self.refresh_preview()  # one final, accurate, untimed refresh
        self.preview_timer.start(1000)

    def refresh_elements_list(self):
        # Clear everything including the trailing stretch, then rebuild
        # it fresh each time -- simplest way to keep the stretch at the
        # end regardless of how many rows there are now.
        while self.elements_layout.count():
            item = self.elements_layout.takeAt(0)
            if item.widget():
                item.widget().deleteLater()

        if self.current_screen == "L1" or self.face:
            self.fix_overflow_btn.hide()
            info = QLabel("The captain shows what matters right now, the tour shows every screen in turn. Neither can be edited." if self.current_screen == "L1"
                          else "A built-in face -- pick \"My own screen\" above to edit yours. It stays as it is.")
            info.setWordWrap(True)
            info.setObjectName("Status")
            self.elements_layout.addWidget(info)
            self.elements_layout.addStretch()
            return

        elements = self.config[self.current_screen]
        # Recovery-button visibility: rough estimate (not pixel-perfect
        # -- this is just "does it look like something's clipped",
        # matching the same category of approximation already used
        # elsewhere for kinds without exact measured bounds) of whether
        # any element's content likely extends past the visible screen.
        self.fix_overflow_btn.setVisible(any(_can_bring_back(el) for el in elements))
        # A full screen says so on the button instead of a warning per click
        full = sum(1 for el in elements if el.get("kind", "sensor") == "sensor") >= MAX_SENSORS
        self.add_btn.setEnabled(not full)
        self.add_btn.setText(f"Screen full ({MAX_SENSORS} sensors)" if full else "Add")

        if not elements:
            self.elements_layout.addWidget(QLabel("Nothing on this screen yet."))
            self.elements_layout.addStretch()
            return
        for i, el in enumerate(elements):
            row = QHBoxLayout()
            row.setContentsMargins(0, 0, 0, 0)
            # Position/width shown on the canvas itself now (drag to
            # move, drag the handle to resize) -- repeating exact
            # coordinates here just made rows overflow the narrow panel
            # and need a horizontal scrollbar, so this stays short.
            if el.get("kind") == "image":
                name = Path(el["path"]).stem
                text = QLabel(f"Image: {name}")
                text.setToolTip(f"x={el['x']} y={el['y']} {el['width']}x{el['height']}px")
            elif el.get("kind") == "text":
                shown = el["content"] if len(el["content"]) <= 20 else el["content"][:17] + "..."
                text = QLabel(f'Text: "{shown}"')
                text.setToolTip(f"x={el['x']} y={el['y']}")
            elif el.get("kind") == "visualizer":
                text = QLabel("Visualizer (live audio)")
                text.setToolTip(f"x={el['x']} y={el['y']} {el['width']}x{el['height']}px")
            else:
                label = sensor_display_name(el["sensor"])
                # only a bar says what it is; "– number" was noise that pushed
                # the real name ("Media: Song Title") off the row
                text = QLabel(f"{label} – bar" if el.get("style") == "bar" else label)
                text.setToolTip(f"x={el['x']} y={el['y']}" + (f" width={el.get('width', 40)}" if el.get("style") == "bar" else ""))
            text.setStyleSheet("font-size: 11px;")
            # Real regression found by direct testing: a long row label
            # (e.g. "Media: Song Title – number") could push the ✕
            # remove button clean off the visible panel -- "the remove
            # vutton is gone from the sloppy gui". Elide with Qt's own
            # real font-metric-based truncation (not a guessed character
            # count) to whatever's actually left after the size/remove
            # buttons, so the row's total width can never exceed the
            # panel and the remove button is always reachable. Full text
            # stays in the tooltip.
            has_size_btn = el.get("kind") in ("sensor", "text")
            reserved = 24 + 24 + 20 + (56 if has_size_btn else 0)  # remove_btn + reset_btn + panel margins/spacing + size_btn if present
            elide_budget = max(20, CUSTOM_SCREENS_PANEL_WIDTH - reserved)
            full_text = text.text()
            text.setText(QFontMetrics(text.font()).elidedText(full_text, Qt.ElideRight, elide_budget))
            if text.toolTip():
                text.setToolTip(full_text + "\n" + text.toolTip())
            else:
                text.setToolTip(full_text)
            row.addWidget(text)
            row.addStretch()
            if el.get("kind") in ("sensor", "text"):
                # Direct request: "id like to be able to resize
                # elements". No drag handle here on purpose -- the
                # library only has 4 discrete text sizes (no continuous
                # scaling), so cycling through them with a click is the
                # honest equivalent of resizing for these element kinds.
                size_label = FONT_SIZE_CHOICES[el.get("font_size", 0)][1]
                size_btn = QPushButton(size_label)
                size_btn.setFixedWidth(52)
                size_btn.setStyleSheet("padding: 1px; font-size: 10px;")
                size_btn.setToolTip("Click to cycle text size: Small -> Medium -> Large -> Huge")
                size_btn.clicked.connect(lambda _, idx=i: self.on_cycle_font_size(idx))
                row.addWidget(size_btn)
            # Direct request: "add a 'reset position' button for
            # elements, in case i lose them off screen too" -- snaps
            # x/y back to the visible top-left corner regardless of
            # element kind, so a dragged-off-screen element is always
            # recoverable without having to guess at coordinates.
            reset_btn = QPushButton("⌂")
            reset_btn.setFixedWidth(24)
            reset_btn.setStyleSheet("padding: 1px;")
            reset_btn.setToolTip("Reset position to top-left (use if you've dragged this off-screen)")
            reset_btn.clicked.connect(lambda _, idx=i: self.on_reset_position(idx))
            row.addWidget(reset_btn)
            remove_btn = QPushButton("✕")
            remove_btn.setFixedWidth(24)
            remove_btn.setStyleSheet("padding: 1px;")
            remove_btn.setToolTip("Remove this element from the screen")
            remove_btn.clicked.connect(lambda _, idx=i: self.on_remove_element(idx))
            row.addWidget(remove_btn)
            container = QWidget()
            container.setObjectName("ProfileRow")   # same row look as the macro list
            container.setAttribute(Qt.WA_StyledBackground, True)
            row.setContentsMargins(10, 3, 4, 3)
            container.setLayout(row)
            self.elements_layout.addWidget(container)
        self.elements_layout.addStretch()

    def on_show_on_keyboard(self):
        """Switch the real LCD to this screen: writes the same runtime state file
        the L-buttons write (g510_lcd_buttons.c write_screen), atomically."""
        num = self.screen_number()
        runtime = Path(os.environ.get("XDG_RUNTIME_DIR", "/tmp"))
        tmp = runtime / "g510lcd_screen.tmp"
        faces = read_faces()
        try:
            if self.current_screen != "L1" and faces[num - 2] != self.face:   # what is picked here, not the face the key was pressed to
                faces[num - 2] = self.face
                atomic_write_text(DATA_DIR / "faces", " ".join(map(str, faces)) + "\n")
            tmp.write_text(f"{num}\n")
            os.replace(tmp, runtime / "g510lcd_screen")
        except OSError as e:
            QMessageBox.warning(self, "Show on keyboard", f"Could not switch the LCD: {e}")
            return
        self.update_on_keyboard_label()

    def update_on_keyboard_label(self):
        live = read_active_screen_num()
        self.on_keyboard_label.setText(f"Keyboard shows: {screen_name(live, read_faces())}")
        here = self.screen_number()
        self.show_on_kb_btn.setEnabled(live != here or (self.current_screen != "L1" and read_faces()[here - 2] != self.face))

    def refresh_preview(self):
        # Image resize regen now happens on a background worker (see
        # ImageResizeWorker/_on_image_resize_finished) which calls this
        # itself once the .bin file + el["width"/"height"] are updated
        # together -- nothing to apply synchronously here anymore.
        self.update_on_keyboard_label()   # cheap: one small runtime file, same 1 s tick
        num = self.screen_number()
        if self.current_screen == "L1" or self.face:
            # L1 picks by what the running program knows: while it is on the keyboard, show that very picture
            live = live_frame() if self.current_screen == "L1" and read_active_screen_num() == num else None
            if live is not None:
                self._show_preview(live, [], {})
            elif self._face_proc.state() == QProcess.NotRunning:
                self._face_drawing = (num, self.face)
                self._face_proc.start(str(STATS_BINARY), ["--preview", str(num), str(self._face_file()), str(self.face)])
            return
        pixmap, bounds, err = render_preview(num, tag="editor")
        if pixmap is None:
            print(f"Custom Screens preview error: {err}")  # surfaced in the panel below instead of blocking the canvas
            return
        self._show_preview(pixmap, self.config[self.current_screen], bounds)

    @staticmethod
    def _face_file():
        return _private_preview_dir() / "g510_app_preview_face.ppm"

    def _on_face_drawn(self, code, _status):
        if self.current_screen != "L1" and not self.face:
            return                       # back on your own screen meanwhile
        if self._face_drawing != (self.screen_number(), self.face):
            self.refresh_preview()       # another one was picked meanwhile: draw that
            return
        pixmap, _bounds, err = _read_preview(self._face_file()) if code == 0 else (None, {}, f"exit {code}")
        if pixmap is None:
            print(f"Custom Screens preview error: {err}")
            return
        self._show_preview(pixmap, [], {})   # nothing to drag on a ready-made screen

    def _show_preview(self, pixmap, elements, bounds):
        self.preview_canvas.set_data(pixmap.scaled(
            LCD_WIDTH * PREVIEW_SCALE, LCD_HEIGHT * PREVIEW_SCALE,
            Qt.KeepAspectRatio, Qt.FastTransformation,
        ), elements, bounds)


class RepairThread(QThread):
    """Runs g510_doctor.repair() off the GUI thread (it waits on systemctl etc.)."""
    finished_report = pyqtSignal(bool, str, str)   # all fine?, headline, rich-text details

    def run(self):
        try:
            import g510_doctor
            done, checks = g510_doctor.repair()
            head, body = g510_doctor.summary(done, checks)
            self.finished_report.emit(not g510_doctor.problems(checks), head, body)
        except Exception as e:
            from html import escape
            self.finished_report.emit(False, "The check could not run", escape(repr(e)))


class MainWindow(QMainWindow):
    def __init__(self):
        super().__init__()
        self.setWindowTitle("G510 LCD Control")
        self.setStyleSheet(STYLESHEET)

        self.keyboard_tab = KeyboardTab()
        self.custom_tab = CustomScreensTab()

        central = QWidget()
        outer = QVBoxLayout(central)
        outer.setContentsMargins(16, 12, 16, 6)
        outer.setSpacing(12)

        header = QHBoxLayout()
        header.setSpacing(8)
        title = QLabel("G510s Control")
        title.setObjectName("AppTitle")
        header.addWidget(title)
        subtitle = QLabel("Backlight, G-key macros and LCD screens")
        subtitle.setObjectName("AppSubtitle")
        header.addWidget(subtitle, 0, Qt.AlignBottom)
        header.addSpacing(16)
        self.pages = QStackedWidget()
        self.page_buttons = []
        for index, label in enumerate(("Keyboard", "LCD Screens")):
            btn = QPushButton(label)
            btn.setObjectName("Segment")
            btn.setCheckable(True)
            btn.setCursor(Qt.PointingHandCursor)
            btn.clicked.connect(lambda _, n=index: self.show_page(n))
            header.addWidget(btn)
            self.page_buttons.append(btn)
        header.addStretch()
        self.chip_keyboard = QLabel()
        self.chip_service = QLabel()
        self.chip_profile = QLabel()
        self.chip_screen = QLabel()
        for chip in (self.chip_keyboard, self.chip_service, self.chip_profile, self.chip_screen):
            header.addWidget(chip)
        self.save_all_btn = QPushButton("Save All")
        self.save_all_btn.setObjectName("saveAllBtn")
        self.save_all_btn.setToolTip("Re-saves every setting and checks it really is on disk")
        self.save_all_btn.clicked.connect(self.on_save_all)
        header.addWidget(self.save_all_btn)
        outer.addLayout(header)

        self.pages.addWidget(self.keyboard_tab)
        self.pages.addWidget(self.custom_tab)
        outer.addWidget(self.pages, 1)
        self.setCentralWidget(central)
        self.show_page(0)

        self.status = QStatusBar()
        self.status.setSizeGripEnabled(False)
        self.setStatusBar(self.status)
        self.status.showMessage("Every change saves to disk straight away. Save All re-checks that it did.")

        self._services_up = None
        self._services_checked = 0.0
        self.chip_timer = QTimer(self)
        self.chip_timer.timeout.connect(self.refresh_chips)
        self.chip_timer.start(1000)
        self.refresh_chips()

        self.adjustSize()

    def show_page(self, index):
        self.pages.setCurrentIndex(index)
        for n, btn in enumerate(self.page_buttons):
            btn.setChecked(n == index)

    @staticmethod
    def _set_chip(chip, text, kind):
        name = {"on": "ChipOn", "bad": "ChipBad", "accent": "ChipAccent"}.get(kind, "Chip")
        if chip.text() != text:
            chip.setText(text)
        if chip.objectName() != name:
            chip.setObjectName(name)
            chip.style().unpolish(chip)
            chip.style().polish(chip)

    def refresh_chips(self):
        """Live state at a glance: is the keyboard there, are the
        background services up, which macro profile and LCD screen are
        active."""
        keyboard = LED_DIR.exists()
        self._set_chip(self.chip_keyboard, "Keyboard connected" if keyboard else "Keyboard not found",
                       "on" if keyboard else "bad")
        now = time.monotonic()
        if now - self._services_checked > 5.0:
            self._services_checked = now
            try:
                out = subprocess.run(["systemctl", "--user", "is-active"] + ALL_SERVICES,
                                     capture_output=True, text=True, timeout=3).stdout.split()
                self._services_up = sum(1 for state in out if state == "active")
            except (OSError, subprocess.SubprocessError):
                self._services_up = None
        up, total = self._services_up, len(ALL_SERVICES)
        if up is not None:
            text = "Services running" if up == total else "Services stopped" if up == 0 else f"{up} of {total} services running"
            self._set_chip(self.chip_service, text, "on" if up == total else "bad")
        self.chip_service.setVisible(up is not None)
        self._set_chip(self.chip_profile, f"Profile {self.keyboard_tab.current_profile}", "accent")
        screen = read_active_screen_num()
        self._set_chip(self.chip_screen, "LCD: " + screen_name(screen), "")

    def on_save_all(self):
        """Real disk round-trip verification, not a cosmetic no-op:
        re-writes each real data store this app owns, then reads it
        back off disk and checks it actually matches, so "Saved" here
        means "confirmed on disk right now", not just "the write call
        didn't raise". Direct feedback on the first version of this
        button: "kinda sucks, offers no assurance anything is saved" --
        a status-bar line at the bottom of the window is too easy to
        miss entirely. This now pops a modal confirmation dialog (can't
        be missed, has to be dismissed) that itemizes exactly what got
        verified PER SCREEN -- also directly answers "does it also save
        the L screens?": yes, `self.custom_tab.config` already holds
        every screen (L2-L5) in one dict, saved/reloaded together, so
        the breakdown below always lists all of them, even ones with 0
        elements, as visible proof none were silently skipped."""
        problems = []
        detail_lines = []

        # 1. Custom Screens -- ALL screens (L2, L3, L4, L5) live in one
        # config dict and save_custom_screens()/load_custom_screens()
        # always write/read the whole thing together, never a single
        # screen in isolation, so there's no way for this to silently
        # save only the currently-open one.
        try:
            self.custom_tab.save_config()
            reloaded = load_custom_screens()
            # The file format stores spaces as "_", so a typed "_" comes back
            # as a space -- a documented limitation (see save_custom_screens).
            # Compare against what the format CAN hold; this used to report
            # "Save FAILED" every time any text element contained "_".
            expected = {scr: [dict(el, content=el["content"].replace("_", " "))
                              if el.get("kind") == "text" else el for el in els]
                        for scr, els in self.custom_tab.config.items()}
            if reloaded != expected:
                problems.append("Custom Screens: saved but didn't read back identically")
            else:
                for screen in sorted(self.custom_tab.config.keys()):
                    n = len(self.custom_tab.config[screen])
                    detail_lines.append(f"    {screen}: {n} element(s)")
        except OSError as e:
            problems.append(f"Custom Screens: {e}")

        # 2. Backlight boot default (set-backlight-color.sh). Apply and
        # Set as Default already write it immediately. (2026-11-14) This
        # used to re-save the colour merely PREVIEWED in the picker as the
        # boot default -- breaking Set as Default's promise that previewing
        # never loses a default you chose. Now it only reads back and
        # reports what is really saved, and mentions an unsaved preview.
        try:
            import re
            try:
                on_disk = DEFAULTS_SCRIPT_DATA_DIR.read_text()
            except FileNotFoundError:
                on_disk = ""            # package installs: nothing chosen yet -- not a failure
            # same shape restore-backlight.sh accepts: an 'echo "R G B" > ...multi_intensity' line, 0-255 each
            m = re.search(r'^\s*echo\s+"(\d{1,3}) (\d{1,3}) (\d{1,3})"\s*>\s*\S*multi_intensity\s*$', on_disk, re.M)
            saved = tuple(int(x) for x in m.groups()) if m else None
            if saved is None or max(saved) > 255:
                detail_lines.append("    Boot color: none chosen yet (use Set as Default)")
            else:
                detail_lines.append(f"    Boot color: #{saved[0]:02x}{saved[1]:02x}{saved[2]:02x}")
                pending = tuple(self.keyboard_tab._pending_rgb)
                if pending != saved:
                    detail_lines.append(f"    (previewed #{pending[0]:02x}{pending[1]:02x}{pending[2]:02x} "
                                        "is not the boot colour -- use Set as Default to keep it)")
        except OSError as e:
            problems.append(f"Backlight: {e}")

        # 3. Macros -- each one already writes to macros.json the
        # instant it's recorded (no separate in-memory "pending" macro
        # state exists to re-save), so this is a read-back sanity check
        # only: confirm the file exists, is valid JSON, and count what's
        # actually assigned per profile.
        try:
            macro_counts = {}
            if MACROS_FILE.exists():
                json.loads(MACROS_FILE.read_text())          # still reports a damaged file below
                for profile, keys in load_macros().items():  # validated shape (2026-11-14)
                    if keys:
                        macro_counts[profile] = len(keys)
            if macro_counts:
                for profile in sorted(macro_counts):
                    detail_lines.append(f"    {profile}: {macro_counts[profile]} macro(s) assigned")
            else:
                detail_lines.append("    (no macros assigned yet)")
        except (OSError, ValueError) as e:      # ValueError: bad JSON or not UTF-8
            problems.append(f"Macros: {e}")

        now = datetime.datetime.now().strftime("%H:%M:%S")
        if problems:
            msg = "Save FAILED at " + now + ":\n\n" + "\n".join(problems)
            self.status.showMessage("✗ " + msg.replace("\n", " "))
            QMessageBox.critical(self, "Save failed", msg)
        else:
            msg = (
                f"Verified on disk at {now}:\n\n"
                "Custom Screens:\n" + "\n".join(detail_lines[:len(self.custom_tab.config)]) + "\n\n"
                "Backlight + Macros:\n" + "\n".join(detail_lines[len(self.custom_tab.config):])
            )
            self.status.showMessage(f"✓ Saved & verified on disk at {now}")
            QMessageBox.information(self, "Saved", msg)

    def closeEvent(self, event):
        # Real bug found by code review: no closeEvent existed here at all,
        # so closing the window while an image resize drag is still running
        # (CustomScreensTab._image_resize_worker, started in
        # on_image_resize_commit()) never waits for that QThread before Qt/
        # Python tear down the process -- exactly the "QThread: Destroyed
        # while thread is still running" crash RecorderThread's own fix
        # comments describe reproducing twice, just never ported to this
        # second QThread-owning code path.
        worker = getattr(self.custom_tab, "_image_resize_worker", None)
        if worker is not None:
            worker.wait()
        super().closeEvent(event)


def _report_unexpected_error(exc_type, exc, tb):
    """(2026-11-14) PyQt5 aborts the whole process (core dump) on any
    exception escaping a slot/event handler -- e.g. disk full while saving.
    Log it and tell the user instead; the app keeps running."""
    import traceback
    text = "".join(traceback.format_exception(exc_type, exc, tb))
    sys.stderr.write(text)
    if issubclass(exc_type, KeyboardInterrupt):
        QApplication.quit()
        return
    key = (exc_type.__name__, str(exc))
    now = time.monotonic()
    last = getattr(_report_unexpected_error, "_last", (None, -1e9))
    if key == last[0] and now - last[1] < 60:
        return                     # same error again (e.g. from a timer): logged, but no popup storm
    _report_unexpected_error._last = (key, now)
    try:
        QMessageBox.warning(None, "G510s Control -- something went wrong",
                            f"{exc_type.__name__}: {exc}\n\nThe app keeps running; the last change may not "
                            "have been saved. Details were printed to the terminal / journal.")
    except Exception:
        pass


if __name__ == "__main__":
    app = QApplication(sys.argv)
    sys.excepthook = _report_unexpected_error
    win = MainWindow()
    win.show()
    if MACROS_BACKUP is not None and MACROS_NEW_BACKUP:
        MACROS_NEW_BACKUP = False
        QMessageBox.warning(win, "Macros file could not be read",
                            f"{MACROS_FILE} is damaged (not valid JSON, or not in the expected shape).\n\n"
                            f"A copy was kept as:\n{MACROS_BACKUP}\n\n"
                            "Macros that could be read are shown; fix or restore the copy if any are missing.")
    sys.exit(app.exec_())
