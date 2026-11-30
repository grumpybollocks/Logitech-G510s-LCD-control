"""The app's Repair button (2026-11-30): offscreen, scratch HOME, fake doctor --
never touches the real services. Checks: button exists, the doctor is NOT
loaded until the click, the click runs repair() off the GUI thread, the button
is disabled while it runs, and the result (fixed / still broken / crash) is shown."""
import os
import sys
import tempfile
import time
import types

SCRATCH = tempfile.mkdtemp(prefix="g510-repair-gui-")
os.environ["HOME"] = SCRATCH
os.environ["XDG_RUNTIME_DIR"] = SCRATCH
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src"))

from PyQt5.QtWidgets import QApplication, QMessageBox  # noqa: E402

app = QApplication.instance() or QApplication([])
import g510_app as g  # noqa: E402

fails = 0


def check(cond, msg):
    global fails
    print(("  ok   " if cond else "  FAIL ") + msg)
    fails += not cond


shown = []
QMessageBox.exec_ = lambda self: shown.append((self.icon(), self.text())) or QMessageBox.Ok
for name in ("warning", "information", "critical"):
    setattr(QMessageBox, name, staticmethod(lambda *a, **k: QMessageBox.Ok))

check("g510_doctor" not in sys.modules, "doctor not loaded when the app starts (no idle cost)")

w = g.MainWindow()
check(isinstance(getattr(w, "repair_btn", None), g.QPushButton) and w.repair_btn.text() == "Repair",
      "Repair button in the toolbar")
check("g510_doctor" not in sys.modules, "doctor still not loaded after building the window")


def fake_doctor(done, problems, crash=False):
    m = types.ModuleType("g510_doctor")
    calls = []

    def repair():
        calls.append(time.monotonic())
        if crash:
            raise RuntimeError("boom")
        time.sleep(0.2)
        return done, ["checks"]
    m.repair = repair
    m.report = lambda checks: "REPORT"
    m.problems = lambda checks: problems
    m.calls = calls
    sys.modules["g510_doctor"] = m
    return m


def click_and_wait():
    shown.clear()
    w.repair_btn.click()
    busy = not w.repair_btn.isEnabled() and w.repair_btn.text() == "Repairing..."
    end = time.monotonic() + 5
    while not shown and time.monotonic() < end:
        app.processEvents()
        time.sleep(0.01)
    return busy


m = fake_doctor(["systemctl --user enable --now g510-macro-daemon.service -> ok"], [])
busy = click_and_wait()
check(busy, "button disabled + 'Repairing...' while it runs (GUI not blocked)")
check(len(m.calls) == 1, "one click -> repair() ran once")
check(shown and shown[0][0] == QMessageBox.Information and "Fixed:" in shown[0][1] and "REPORT" in shown[0][1],
      f"all fixed -> information box listing the fix + report ({shown})")
check(w.repair_btn.isEnabled() and w.repair_btn.text() == "Repair", "button back to normal after")

fake_doctor([], ["still broken"])
click_and_wait()
check(shown and shown[0][0] == QMessageBox.Warning and "Fixed:" not in shown[0][1],
      f"problem left -> warning box, no 'Fixed' line ({shown})")

fake_doctor([], [], crash=True)
click_and_wait()
check(shown and shown[0][0] == QMessageBox.Warning and "boom" in shown[0][1],
      f"doctor crash -> warning with the error, app keeps running ({shown})")
check(w.repair_btn.isEnabled(), "button usable again after a crash")

print(f"  repair GUI: {'all passed' if not fails else str(fails) + ' FAILED'}")
raise SystemExit(1 if fails else 0)
