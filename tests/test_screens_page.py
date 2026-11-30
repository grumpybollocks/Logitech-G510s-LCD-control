"""LCD Screens page redesign (2026-11-30): offscreen, scratch HOME + scratch
XDG_RUNTIME_DIR (the real LCD is never switched). Checks: the cards exist,
every action widget is still there, L1 stays read-only, and "Show on keyboard"
writes the same state file the L-buttons write, atomically, then disables itself."""
import os
import sys
import tempfile

SCRATCH = tempfile.mkdtemp(prefix="g510-screens-page-")
os.environ["HOME"] = SCRATCH
os.environ["XDG_RUNTIME_DIR"] = SCRATCH
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src"))

from PyQt5.QtWidgets import QApplication, QLabel, QMessageBox  # noqa: E402

app = QApplication.instance() or QApplication([])
import g510_app as g  # noqa: E402

for name in ("warning", "information", "critical"):
    setattr(QMessageBox, name, staticmethod(lambda *a, **k: QMessageBox.Ok))
fails = 0


def check(cond, msg):
    global fails
    print(("  ok   " if cond else "  FAIL ") + msg)
    fails += not cond


w = g.MainWindow()
w.show()
w.show_page(1)
t = w.custom_tab
app.processEvents()
titles = {lb.text() for lb in t.findChildren(QLabel) if lb.objectName() == "Title"}
check({"ADD A SENSOR", "ADD MORE", "ON THIS SCREEN"} <= titles, f"three cards ({sorted(titles)})")
check(t.findChild(g.QWidget, "LcdBezel") is not None, "preview sits in an LCD bezel")
for attr in ("sensor_combo", "style_combo", "font_size_combo", "add_btn", "import_image_btn", "add_text_btn",
             "add_visualizer_btn", "fix_overflow_btn", "preview_canvas", "show_on_kb_btn"):
    check(getattr(t, attr, None) is not None, f"{attr} still there")
check(t.screen_buttons["L1"].text() == "L1 · Clock", "L1 pill says what it is")

state = os.path.join(SCRATCH, "g510lcd_screen")
t.select_screen("L3")
check(t.show_on_kb_btn.isEnabled(), "L3 not on the keyboard yet -> button enabled")
t.show_on_kb_btn.click()
check(open(state).read().strip() == "3", "Show on keyboard writes 3 (same file + format as the L-buttons)")
check(not os.path.exists(state + ".tmp"), "atomic write: no temp file left")
check(not t.show_on_kb_btn.isEnabled() and t.on_keyboard_label.text() == "Keyboard shows: L3",
      f"then disabled + label updated ({t.on_keyboard_label.text()})")
t.select_screen("L1")
check(not t.add_btn.isEnabled() and not t.add_visualizer_btn.isEnabled(), "L1 (clock) stays read-only")
t.show_on_kb_btn.click()
check(open(state).read().strip() == "1", "L1 -> clock screen (1)")
with open(state, "w") as f:
    f.write("0\n")
t.refresh_preview()
check(t.on_keyboard_label.text() == "Keyboard shows: Stats", "stats screen (0) named correctly")

print(f"  screens page: {'all passed' if not fails else str(fails) + ' FAILED'}")
raise SystemExit(1 if fails else 0)
