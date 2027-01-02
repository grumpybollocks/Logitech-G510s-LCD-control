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
check(t.screen_buttons["L1"].text() == "L1 · Captain", "L1 pill says what it is")

state = os.path.join(SCRATCH, "g510lcd_screen")
t.select_screen("L3")
check(t.show_on_kb_btn.isEnabled(), "L3 not on the keyboard yet -> button enabled")
t.show_on_kb_btn.click()
check(open(state).read().strip() == "3", "Show on keyboard writes 3 (same file + format as the L-buttons)")
check(not os.path.exists(state + ".tmp"), "atomic write: no temp file left")
check(not t.show_on_kb_btn.isEnabled() and t.on_keyboard_label.text() == "Keyboard shows: L3",
      f"then disabled + label updated ({t.on_keyboard_label.text()})")
import re  # noqa: E402
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src")
counts = [int(x) for x in re.search(r"FACE_COUNT\[4\] = \{([^}]*)\}", open(os.path.join(root, "faces_state.h")).read())[1].split(",")]
check([len(g.FACE_NAMES[f"L{n}"]) + 1 for n in range(2, 6)] == counts, f"the app knows every face the keyboard has ({counts})")
# a saved choice is a number: the names known before must stay where they were, new ones only behind them
OLD = {"L1": ["Captain: what matters now", "Tour: every screen"],
       "L2": ["Mirrored equalizer", "Two needles", "Three needles", "Tape deck", "Loudspeakers", "Falling peaks", "Song in large", "Cassette"],
       "L3": ["Big clock", "Watch", "Airbus clock"],
       "L4": ["Overview", "Airbus cockpit", "Thermometers", "Who eats the PC", "Aquariums: memory and disk", "City: processor threads", "Stats"],
       "L5": ["Wheels: usage", "Hamster: graphics card", "Guard dog: PC and chats", "Snail: your pick"]}   # 2 Jan 2027: one theme a key, L5 was music
check(all(g.FACE_NAMES[k][:len(v)] == v for k, v in OLD.items()), "every old face number still means the old face")
head = open(os.path.join(root, "faces_state.h")).read()
l1 = [int(x) for x in re.search(r"L1_SCREENS\[2\] = \{([^}]*)\}", head)[1].replace("HOME_SCREEN", re.search(r"HOME_SCREEN (\d+)", head)[1]).split(",")]
check(g.L1_SCREENS == l1 and len(g.FACE_NAMES["L1"]) == len(l1), f"and every screen of L1 in the order of the key ({l1})")
drawn = {int(x) for x in re.findall(r"case (\d\d):", open(os.path.join(root, "faces.h")).read())}
check(drawn == {n * 10 + f for n in range(2, 6) for f in range(1, counts[n - 2])}, "each of them is really drawn, none is left over")
(g.DATA_DIR / "faces").write_text("1 3 9 9\n")
check(g.read_faces() == [1, 3, 0, 0], "a number the key no longer has: your own screen, as on the keyboard")
(g.DATA_DIR / "faces").unlink()
n_snail = int(re.search(r"SNAIL_COUNT (\d+)", open(os.path.join(root, "faces_state.h")).read())[1])
check(len(g.SNAIL_DATA) == n_snail and g.read_snail() == 0, f"the snail's {n_snail} picks are all in the app, the day is the first")
t.select_screen("L5", 4)
shown = not t.snail_combo.isHidden()
t.snail_combo.activated.emit(8)
check(shown and g.read_snail() == 8, "the snail's data is picked beside it and saved at once")
t.select_screen("L5", 1)
check(t.snail_combo.isHidden(), "and the pick is gone on every other face")
(g.DATA_DIR / "snail").write_text("99")
check(g.read_snail() == 0, "an odd pick means the day, as on the keyboard")
t.select_screen("L4")
check(t.face_combo.count() == counts[2] and t.add_btn.isEnabled(), "L4 offers your own screen and its faces")
t.face_combo.activated.emit(2)
check(t.face == 2 and not t.add_btn.isEnabled() and t.show_on_kb_btn.isEnabled(), "a face is shown, not edited")
check(t.elements_layout.count() == 2, "and your own screen's parts cannot be deleted by mistake meanwhile")
t.show_on_kb_btn.click()
check(g.read_faces() == [0, 0, 2, 0] and open(state).read().strip() == "4", "Show on keyboard puts this very face there")
check(t.on_keyboard_label.text() == "Keyboard shows: L4 · Airbus cockpit" and not t.show_on_kb_btn.isEnabled(), f"and says so ({t.on_keyboard_label.text()})")
t.select_screen("L4")
check(t.face == 0 and t.add_btn.isEnabled() and t.show_on_kb_btn.isEnabled(), "back to your own screen: editable, and can go back to the keyboard")
t.show_on_kb_btn.click()
check(g.read_faces() == [0, 0, 0, 0], "your own screen is back on L4")
t.select_screen("L1")
check(not t.add_btn.isEnabled() and not t.add_visualizer_btn.isEnabled(), "L1 (main screen) stays read-only")
check([t.face_combo.itemText(i) for i in range(t.face_combo.count())] == ["Captain: what matters now", "Tour: every screen"], "L1 offers its two screens")
for pick, num in ((0, "6"), (1, "0")):
    t.face_combo.activated.emit(pick)
    t.show_on_kb_btn.click()
    check(open(state).read().strip() == num and not t.show_on_kb_btn.isEnabled(), f"L1 {t.face_combo.itemText(pick)} -> screen {num}")
check(g.read_faces() == [0, 0, 0, 0], "and L1 touches no face of another key")
with open(state, "w") as f:
    f.write("0\n")
t.refresh_preview()
check(t.on_keyboard_label.text() == "Keyboard shows: L1 · Tour: every screen", "the tour (0) named correctly")

# --- 2026-11-30 bug-hunt fixes
t.select_screen("L3")
els = t.config["L3"]
els.clear()
# a text wider than the screen, already parked at the left edge: nothing to bring back
els.append({"kind": "text", "content": "x" * 60, "x": 0, "y": 0, "font_size": 3})
t.refresh_elements_list()
check(not t.fix_overflow_btn.isVisibleTo(t), "too-wide text at x=0 -> no useless 'bring back' button (was stuck)")
els[0]["x"] = 50
t.refresh_elements_list()
check(t.fix_overflow_btn.isVisibleTo(t), "same text moved right -> button shows")
t.fix_overflow_btn.click()
check(els[0]["x"] == 0 and not t.fix_overflow_btn.isVisibleTo(t), "click -> moved back and the button goes away")
# 8 sensors -> the Add button says so instead of a warning per click
els.clear()
for i in range(g.MAX_SENSORS):
    els.append({"kind": "sensor", "sensor": "CPU_PCT", "style": "number", "x": 0, "y": 0, "width": 40, "font_size": 0})
t.refresh_elements_list()
check(not t.add_btn.isEnabled() and "Screen full" in t.add_btn.text(), f"full screen -> '{t.add_btn.text()}', disabled")
els.pop()
t.refresh_elements_list()
check(t.add_btn.isEnabled() and t.add_btn.text() == "Add", "one removed -> Add again")
t.select_screen("L1")
check(not t.add_btn.isEnabled(), "L1 still read-only after the full-screen logic")
t.select_screen("L3")
# row names: no "– number" noise, bars still say so
els.clear()
els.append({"kind": "sensor", "sensor": "CPU_PCT", "style": "number", "x": 0, "y": 0, "width": 40, "font_size": 0})
els.append({"kind": "sensor", "sensor": "CPU_PCT", "style": "bar", "x": 0, "y": 20, "width": 40, "font_size": 0})
t.refresh_elements_list()
app.processEvents()
names = [lb.toolTip().split("\n")[0] for lb in t.findChildren(QLabel) if lb.toolTip().startswith("CPU")]
check("CPU %" in names and "CPU % – bar" in names and not any("number" in n for n in names),
      f"row names: plain for numbers, '– bar' for bars ({names})")

print(f"  screens page: {'all passed' if not fails else str(fails) + ' FAILED'}")
raise SystemExit(1 if fails else 0)
