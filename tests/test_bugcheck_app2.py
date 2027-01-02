"""Regression tests for the 2026-11-15 bug-check of the app.

Offscreen, HOME and XDG_RUNTIME_DIR in a scratch dir (your real
~/.local/share/g510-lcd is never touched); the recorder runs against a
fake evdev module, so the real keyboard is never opened or grabbed.
Run via tests/run-tests.sh.
"""
import json
import os
import sys
import time
import tempfile
import types
from pathlib import Path

SCRATCH = tempfile.mkdtemp(prefix="g510-bugcheck-app2-")
os.environ["HOME"] = SCRATCH
os.environ["XDG_RUNTIME_DIR"] = SCRATCH
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src"))

from PyQt5.QtCore import QThread, pyqtSignal  # noqa: E402
from PyQt5.QtWidgets import QApplication, QFileDialog, QMessageBox  # noqa: E402

app = QApplication.instance() or QApplication([])
import g510_app as g  # noqa: E402

passes = fails = 0


def check(cond, msg):
    global passes, fails
    print(("  ok   " if cond else "  FAIL ") + msg)
    passes += bool(cond)
    fails += not cond


QMessageBox.warning = staticmethod(lambda *a, **k: QMessageBox.Ok)
QMessageBox.information = staticmethod(lambda *a, **k: QMessageBox.Ok)
QMessageBox.critical = staticmethod(lambda *a, **k: QMessageBox.Ok)

# ---- 2a. Enter in the record dialog never starts a recording
started = []


class FakeRecorder(QThread):
    finished_recording = pyqtSignal(str, bool)

    def __init__(self):
        super().__init__()
        started.append(self)

    def stop(self):
        pass

    def run(self):
        self.finished_recording.emit("", True)


real_recorder = g.RecorderThread
g.RecorderThread = FakeRecorder
dlg = g.MacroRecordDialog("M1", "G2")
from PyQt5.QtWidgets import QPushButton  # noqa: E402
buttons = dlg.findChildren(QPushButton)
check(buttons and not any(b.autoDefault() or b.isDefault() for b in buttons),
      "no record-dialog button is (auto-)default, so Enter can't press Record")
dlg.command_edit.setText("notify-send hi")
dlg.command_edit.returnPressed.emit()
saved = json.loads(g.MACROS_FILE.read_text()) if g.MACROS_FILE.exists() else {}
check(not started and saved.get("M1", {}).get("G2") == {"type": "command", "value": "notify-send hi"},
      "Enter in the command field saves the command (no recording started)")
g.RecorderThread = real_recorder

# ---- 2b. the recorder waits for every key to be released before grabbing
calls = []


class FakeDev:
    def __init__(self, path, held):
        self.path, self.held = path, held
        self.fd = os.open(os.devnull, os.O_RDONLY)
        self.grabbed_while_held = None

    def active_keys(self):
        calls.append("active")
        return [28] if self.held > 0 else []

    def grab(self):
        calls.append("grab")
        self.grabbed_while_held = self.held > 0
        rec._stop = True          # end the recording loop right away

    def read(self):
        return []

    def ungrab(self):
        pass

    def close(self):
        os.close(self.fd)


fake_evdev = types.ModuleType("evdev")
fake_evdev.ecodes = types.SimpleNamespace(EV_KEY=1)
devs = []
real_evdev = sys.modules.get("evdev")
sys.modules["evdev"] = fake_evdev
real_sleep, real_mono = g.time.sleep, g.time.monotonic
try:
    clock = [1000.0]

    def fake_sleep(s):
        clock[0] += s
        for d in devs:
            d.held -= 1           # Enter is released after a few polls

    g.time.sleep, g.time.monotonic = fake_sleep, lambda: clock[0]

    def make_dev(path, held):
        d = FakeDev(path, held)
        devs.append(d)
        return d

    fake_evdev.InputDevice = lambda path: make_dev(path, 5)
    rec = g.RecorderThread()
    rec.run()                      # synchronously, in this thread
    check(devs[-1].grabbed_while_held is False and "active" in calls,
          "the keyboard is grabbed only after the held Enter key is released")
    calls.clear()
    fake_evdev.InputDevice = lambda path: make_dev(path, 10 ** 6)   # a key stuck down forever
    t0 = clock[0]
    rec = g.RecorderThread()
    rec.run()
    check(calls and calls[-1] == "grab" and 1.9 <= clock[0] - t0 <= 2.2,
          f"a key that never comes up delays the grab only ~2 s ({clock[0] - t0:.2f} s)")
finally:
    g.time.sleep, g.time.monotonic = real_sleep, real_mono
    if real_evdev is not None:
        sys.modules["evdev"] = real_evdev
    else:
        sys.modules.pop("evdev", None)

# ---- 5. the original G510 (different USB product string) is found too
byid = Path(SCRATCH) / "by-id"
byid.mkdir()
real_main = g.MAIN_KEYBOARD_DEVICE
try:
    g.MAIN_KEYBOARD_DEVICE = str(byid / "usb-Logitech_G510s_Gaming_Keyboard-event-kbd")
    (byid / "usb-Logitech_G510_Gaming_Keyboard-event-kbd").touch()
    (byid / "usb-Logitech_G510_Gaming_Keyboard-event-if01").touch()
    check(g.main_keyboard_device() == str(byid / "usb-Logitech_G510_Gaming_Keyboard-event-kbd"),
          "G510 (no 's') keyboard device found by glob")
    Path(g.MAIN_KEYBOARD_DEVICE).touch()
    check(g.main_keyboard_device() == g.MAIN_KEYBOARD_DEVICE, "the exact G510s name is still preferred")
finally:
    g.MAIN_KEYBOARD_DEVICE = real_main

# ---- 4. a long (multi-byte) picture name still fits the LCD program's path buffer
from PIL import Image  # noqa: E402
tab = g.CustomScreensTab()
tab.select_screen("L2")
long_name = Path(SCRATCH) / ("Ünïcödé_řeally_lóng_picture_name_" * 5 + ".png")
Image.new("RGB", (40, 20), "white").save(long_name)
QFileDialog.getOpenFileName = staticmethod(lambda *a, **k: (str(long_name), ""))
tab.on_import_image()
tab.on_import_image()
imgs = [el for el in tab.config["L2"] if el.get("kind") == "image"]
paths = [el["path"] for el in imgs]
check(len(imgs) == 2 and all(len(p.encode()) <= 127 for p in paths),
      f"imported image paths fit 127 bytes ({[len(p.encode()) for p in paths]})")
check(len(set(paths)) == 2 and all((g.DATA_DIR / p).exists() for p in paths),
      "two imports of the same long name still get distinct files")
check(all(p.encode().decode("utf-8") for p in paths), "the name is cut on a UTF-8 character boundary")

# ---- 9. an image resize that finishes after a screen switch is still saved
el = imgs[0]


class DoneWorker:
    def wait(self):
        pass


tab._image_resize_worker = DoneWorker()
tab._image_resize_screen = "L2"
tab._image_resize_el = el
tab._image_resize_next = None
tab.select_screen("L3")
index = tab.config["L2"].index(el)
tab._on_image_resize_finished(index, 30, 15, True)
saved_text = g.CUSTOM_SCREENS_FILE.read_text()
check(el["width"] == 30 and el["height"] == 15 and f"path={el['path']} width=30 height=15" in saved_text,
      "new width/height applied to the screen the resize started on, and saved")
other = {"kind": "image", "path": "x.bin", "src": None, "x": 0, "y": 0, "width": 10, "height": 10}
tab.config["L2"].insert(0, other)            # the original element is no longer at `index`
tab._image_resize_worker = DoneWorker()
tab._image_resize_screen = "L2"
tab._image_resize_el = el
tab._on_image_resize_finished(index, 50, 25, True)
check(other["width"] == 10 and el["width"] == 30, "identity check still stops a misapplied resize")
tab.config["L2"].remove(other)

# ---- 2027-01-02: a file changed by someone else is never overwritten
def tried(what, *a):
    """True when the app has it; a missing or failing function is a plain FAIL, not the end of this file."""
    try:
        return what(*a)
    except Exception as e:   # noqa: BLE001
        print(f"       ({type(e).__name__}: {e})")
        return None


warned = []
QMessageBox.warning = staticmethod(lambda *a, **k: warned.append(a[2]) or QMessageBox.Ok)
tab.select_screen("L4")
ours = "SCREEN L2\nSCREEN L3\nSCREEN L4\nTEXT content=from_outside x=1 y=2 font=0\nSCREEN L5\n"
g.CUSTOM_SCREENS_FILE.write_text(ours)
tab.on_add_visualizer()
check(g.CUSTOM_SCREENS_FILE.read_text() == ours and warned, "a screens file changed outside is kept, and the user is told")
check([e.get("content") for e in tab.config["L4"]] == ["from outside"], "and the app shows what is in it now")
tab.on_add_visualizer()
check("VISUALIZER" in g.CUSTOM_SCREENS_FILE.read_text() and "from_outside" in g.CUSTOM_SCREENS_FILE.read_text(), "the next change is saved on top of it")
g.CUSTOM_SCREENS_FILE.write_text(ours)
g.CUSTOM_SCREENS_FILE.chmod(0)
if not os.access(g.CUSTOM_SCREENS_FILE, os.R_OK):   # root reads everything
    blind = g.CustomScreensTab()
    blind.select_screen("L4")
    try:
        blind.on_add_visualizer()
    except OSError:
        pass
    g.CUSTOM_SCREENS_FILE.chmod(0o600)
    check(g.CUSTOM_SCREENS_FILE.read_text() == ours, "a file that could not be read is not replaced by an empty one")
g.CUSTOM_SCREENS_FILE.chmod(0o600)

# ---- a picture's files go with its last use, and only files of our own folder
tab = g.CustomScreensTab()
tab.select_screen("L2")
tab.on_import_image()
tab.on_import_image()
one, two = [e for e in tab.config["L2"] if e["kind"] == "image"]
tab.config["L3"].append(dict(one))
outside = g.DATA_DIR / "keep.bin"
outside.write_text("x")
tab.config["L3"].append({"kind": "image", "path": "custom_screen_images/../keep.bin", "src": None, "x": 0, "y": 0, "width": 8, "height": 8})
have = lambda e: [(g.DATA_DIR / e[k]).exists() for k in ("path", "src")]  # noqa: E731
tab.on_remove_element(tab.config["L2"].index(one))
check(have(one) == [True, True], "a picture still used on another screen keeps its files")
tab.on_remove_element(tab.config["L2"].index(two))
check(have(two) == [False, False], "a picture nobody uses any more leaves no files")
tab.select_screen("L3")
tab.on_remove_element(1)
check(outside.exists(), "a file outside the picture folder is never deleted")

# ---- a text longer than the LCD program keeps is asked for again
answers = [("\u00e9" * 30, True), ("short", True)]
g.QInputDialog.getText = staticmethod(lambda *a, **k: answers.pop(0))
tab.select_screen("L4")
n = len(tab.config["L4"])
tab.on_add_text()
check(len(tab.config["L4"]) == n + 1 and tab.config["L4"][-1]["content"] == "short", "60 bytes of text are refused, the second try is taken")

# ---- a key still down when the recording stops is released in the macro
r, w = os.pipe()
os.write(w, b"x")
ev = types.SimpleNamespace
rec = g.RecorderThread()


class HeldDev:
    fd = r
    active_keys = staticmethod(lambda: [])
    grab = ungrab = close = staticmethod(lambda: None)

    def read(self):
        rec._stop = True
        return [ev(type=1, code=c, value=v) for c, v in ((29, 1), (42, 1), (46, 1), (46, 0), (29, 2))]


real_evdev = sys.modules.get("evdev")
sys.modules["evdev"] = types.SimpleNamespace(InputDevice=lambda path: HeldDev(), ecodes=types.SimpleNamespace(EV_KEY=1))
got = []
rec.finished_recording.connect(lambda seq, ok: got.append(seq))
rec.run()
if real_evdev is not None:
    sys.modules["evdev"] = real_evdev
else:
    sys.modules.pop("evdev")
check(got == ["29:1 42:1 46:1 46:0 29:2 42:0 29:0"], f"keys still held are let go at the end, last one first ({got})")

# ---- the live copy is the picture the keyboard program published
frame = Path(SCRATCH) / "g510lcd_frame"
frame.write_bytes(bytes([0x80]) + bytes(858) + bytes([0x01]))
pix = tried(lambda: g.live_frame())
img = pix.toImage() if pix else None
dark = lambda x, y: img.pixelColor(x, y).lightness() < 100  # noqa: E731
check(bool(img) and (img.width(), img.height()) == (160, 43) and dark(0, 0) and dark(159, 42) and not dark(1, 0) and not dark(158, 42), "the live copy shows the published dots")
os.utime(frame, (1, 1))
check(hasattr(g, "live_frame") and g.live_frame() is None, "an old frame (program stopped) is not shown as live")
frame.write_bytes(b"short")
check(hasattr(g, "live_frame") and g.live_frame() is None, "nor is half a frame")

# ---- a ready-made screen that takes long to draw does not freeze the window
slow = Path(SCRATCH) / "slow_stats"
slow.write_text("""#!/usr/bin/python3 -I
import sys, time
time.sleep(0.4)
open(sys.argv[3], "wb").write(b"P6\\n160 43\\n255\\n" + bytes([int(sys.argv[4]) * 20]) * (160 * 43 * 3))
""")
slow.chmod(0o755)
g.STATS_BINARY = slow
tab = g.CustomScreensTab()
seen = []
tab.preview_canvas.set_data = lambda pix, els, bounds: seen.append((pix.toImage().pixelColor(9, 9).red(), els))
t0 = time.monotonic()
tab.select_screen("L4", 4)
tab.select_screen("L4", 6)            # another pick while the first is still being drawn
took = time.monotonic() - t0
while not seen and time.monotonic() - t0 < 10:
    app.processEvents()
    time.sleep(0.01)
check(took < 0.3, f"picking a slow screen returns at once ({took:.2f} s, drawing takes 0.4)")
check(seen == [(120, [])], f"and the one picked last is what appears ({seen})")

print(f"\nbugcheck app (2026-11-15): {passes} passed, {fails} failed")
sys.exit(1 if fails else 0)
