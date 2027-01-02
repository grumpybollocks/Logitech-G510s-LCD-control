#!/usr/bin/env python3
"""Tests g510_doctor (added 2026-11-30) with a fake system: every check must say
OK on a healthy fake and FIX/ACTION on its broken input, --fix must only run
user-level commands, and --after-update must run/notify exactly when it should.
No real commands, files or notifications."""
import importlib.util
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("doc", ROOT / "src" / "g510_doctor.py")
d = importlib.util.module_from_spec(spec)
spec.loader.exec_module(d)

fails = 0


def check(cond, msg):
    global fails
    print(("PASS " if cond else "FAIL ") + msg)
    fails += 0 if cond else 1


class Fake:
    """A healthy Tria by default; tests break one thing at a time."""

    def __init__(self, **kw):
        self.usb = ["046d:c22e", "046d:c52b"]   # sysfs idVendor:idProduct pairs
        self.groups = "alextria wheel input"
        self.udev = "# /etc/udev/rules.d/99-g510-lcd.rules\nKERNEL==...\n"
        self.udev_rc = 0
        self.remap = "E: KEYBOARD_KEY_c00b7=playpause\n"
        self.files = {"/sys/module/hid_lg_g15": "", "/dev/g510-lcd": "",
                      "/sys/class/input/event3/device/name": "Logitech G510s Gaming Keyboard Consumer Control\n",
                      "/etc/modprobe.d/nvidia.conf": "options nvidia x=1\n",
                      "/proc/4242/status": "Name: g510_lcd_stats\nVmRSS:\t    3000 kB\n"}
        self.active = {s: "active" for s in d.SERVICES}
        self.installed = set(d.SERVICES)
        self.restarts = {s: "0" for s in d.SERVICES}
        self.players = {"brave.instance1": True}
        self.pkg = "plasma-workspace 6.8.2-1\nlinux618 6.18.1-1\nfirefox 140-1\n"
        self.old_pkg = False
        self.fallback_child = True
        self.pm = "pacman"
        self.ran = []
        self.__dict__.update(kw)

    def run(self, *a):
        self.ran.append(a)
        if a[0] == "lsusb":
            raise AssertionError("lsusb must not be needed (usbutils isn't always installed)")
        if a == ("id", "-nG"):
            return 0, self.groups
        if a == ("udevadm", "cat"):
            return self.udev_rc, self.udev
        if a[:2] == ("udevadm", "info"):
            return 0, self.remap
        if a[:3] == ("systemctl", "--user", "is-active"):
            return 0, self.active[a[3][:-8]]
        if a[:3] == ("systemctl", "--user", "cat"):
            return 0, "[Unit]" if a[3][:-8] in self.installed else ""
        if a[:3] == ("systemctl", "--user", "show"):
            if a[4] == "NRestarts":
                return 0, self.restarts[a[6][:-8]]
            return 0, "4242"
        if a[:3] == ("systemctl", "--user", "enable") or a[:3] == ("systemctl", "--user", "restart"):
            return 0, ""
        if a == ("kill", "77"):
            self.files = {k: v for k, v in self.files.items() if not k.startswith("/proc/77/")}
            return 0, ""
        if a == ("playerctl", "-l"):
            return 0, "\n".join(self.players)
        if a[0] == "busctl":
            return 0, "b true" if self.players[a[3].split(".", 3)[3]] else "b false"
        if a[0] == "pgrep":
            return (0, "999") if self.fallback_child else (1, "")
        if a == ("pacman", "-Q"):
            return (0, self.pkg) if self.pm == "pacman" else (127, "")
        if a[0] == "dpkg-query":
            return (0, self.pkg) if self.pm == "dpkg" else (127, "")
        if a == ("pacman", "-Q", "g510-lcd"):
            return (0, "g510-lcd 1.1-1") if self.old_pkg else (1, "")
        raise AssertionError(a)

    def _all_files(self):
        f = dict(self.files)
        for n, pair in enumerate(self.usb):
            v, p = pair.split(":")
            f[f"/sys/bus/usb/devices/3-{n}/idVendor"] = v + "\n"
            f[f"/sys/bus/usb/devices/3-{n}/idProduct"] = p.upper() if n % 2 else p   # case must not matter
        return f

    def exists(self, p):
        return p in self._all_files()

    def read(self, p):
        return self._all_files().get(p, "")

    def glob(self, pat):
        import fnmatch
        return [f for f in self._all_files() if fnmatch.fnmatch(f, pat)]

    def real(self, p):
        return "/dev/hidraw3" if p == "/dev/g510-lcd" else self.files.get(p, p)     # a /proc/PID/fd file holds its target

    def doc(self):
        return d.Doctor(run=self.run, exists=self.exists, read=self.read, globber=self.glob, real=self.real)


def statuses(fake):
    return {(c.name, c.status) for c in fake.doc().all()}


def bad(fake):
    return [(c.name, c.status) for c in d.problems(fake.doc().all())]


# 1. Healthy system: no problems at all (the "no false alarm" gate).
h = Fake()
check(bad(h) == [], f"healthy fake -> no problems ({bad(h)})")

# 2. Each check fails on its own bad input.
cases = [
    ("keyboard unplugged", dict(usb=["046d:c52b"]), ("keyboard", "ACTION")),
    ("headset-jack ID c22d also counts as connected", dict(usb=["046d:c52b", "046d:c22d"]), None),
    ("driver not loaded", dict(files={k: v for k, v in Fake().files.items() if k != "/sys/module/hid_lg_g15"}),
     ("driver", "ACTION")),
    ("driver blacklisted", dict(files={**Fake().files, "/etc/modprobe.d/bad.conf": "blacklist hid_lg_g15\n"}),
     ("driver", "ACTION")),
    ("not in input group", dict(groups="alextria wheel"), ("input group", "ACTION")),
    ("udev rule missing", dict(udev="# /usr/lib/udev/rules.d/50-udev-default.rules\n"), ("udev rule", "ACTION")),
    ("only a .bak copy of the rule", dict(udev="# /etc/udev/rules.d/99-g510-lcd.rules.bak-2026\n"),
     ("udev rule", "ACTION")),
    ("LCD node missing", dict(files={k: v for k, v in Fake().files.items() if k != "/dev/g510-lcd"}),
     ("LCD device", "ACTION")),
    ("Stop->Play/Pause remap missing", dict(remap="E: ID_MODEL_ID=c22e\n"), ("Stop->Play/Pause", "ACTION")),
    ("media fallback not running in the macro service", dict(fallback_child=False), ("media fallback", "FIX")),
    ("macro daemon failed", dict(active={**{s: "active" for s in d.SERVICES}, "g510-macro-daemon": "failed"}),
     ("g510-macro-daemon", "FIX")),
    ("service never installed", dict(active={**{s: "active" for s in d.SERVICES}, "g510-lcd-buttons": "inactive"},
                                     installed=set(d.SERVICES) - {"g510-lcd-buttons"}),
     ("g510-lcd-buttons", "ACTION")),
    ("our own service holds the LCD", dict(files={**Fake().files, "/proc/4242/fd/4": "/dev/hidraw3", "/proc/80/fd/4": "/dev/hidraw9"}), None),
    ("a second program draws on the LCD", dict(files={**Fake().files, "/proc/4242/fd/4": "/dev/hidraw3", "/proc/77/fd/5": "/dev/hidraw3", "/proc/77/comm": "stats\n"}),
     ("LCD picture", "FIX")),
    ("LCD memory leak", dict(files={**Fake().files, "/proc/4242/status": "VmRSS:\t 900000 kB\n"}),
     ("LCD memory", "FIX")),
    ("old pacman package installed", dict(old_pkg=True), ("old package", "ACTION")),
]
for label, kw, want in cases:
    f = Fake(**kw)
    got = bad(f)
    if want is None:
        check(got == [], f"{label} -> no problem ({got})")
    else:
        check(want in got, f"{label} -> {want[1]} on '{want[0]}' ({got})")

# Check & Fix stops the second program, and only that one
two = Fake(files={**Fake().files, "/proc/4242/fd/4": "/dev/hidraw3", "/proc/77/fd/5": "/dev/hidraw3", "/proc/77/comm": "stats\n"})
done, left = d.repair(two.doc(), settle=0)
check([a for a in two.ran if a[0] == "kill"] == [("kill", "77")] and not d.problems(left), f"Check & Fix stops the second screen program ({done})")

# 3. Unplugged keyboard: no follow-on device alarms (one clear message, not five).
f = Fake(usb=[])
names = [n for n, _ in bad(f)]
check("LCD device" not in names and "Stop->Play/Pause" not in names,
      f"unplugged -> only the keyboard line, no follow-on alarms ({names})")

# 4. Restart counts and media are INFO, never alarms.
f = Fake(restarts={**{s: "0" for s in d.SERVICES}, "g510-lcd-stats": "40"})
check(("g510-lcd-stats", "INFO") in statuses(f) and bad(f) == [], "many restarts -> INFO, not a problem")
f = Fake(players={"plasma-browser-integration": False})
check(("media keys", "INFO") in statuses(f) and bad(f) == [], "no player can skip -> INFO, not a problem")
f = Fake(players={})
check(("media keys", "INFO") in statuses(f), "no players -> INFO")

# 5. --fix runs only user-level systemctl commands, only for FIX items.
f = Fake(active={**{s: "active" for s in d.SERVICES}, "g510-macro-daemon": "failed"}, old_pkg=True,
         groups="x")
doc = f.doc()
f.ran.clear()
done = doc.fix(doc.all())
fix_cmds = [a for a in f.ran if a[:3] in (("systemctl", "--user", "enable"), ("systemctl", "--user", "restart"))]
check(fix_cmds == [("systemctl", "--user", "enable", "--now", "g510-macro-daemon.service")],
      f"--fix starts exactly the failed user service ({fix_cmds})")
check(all(a[0] != "pacman" or a[1] == "-Q" for a in f.ran), "--fix never runs pacman except to read (-Q)")
check(all("--user" in a for a in f.ran if a[0] == "systemctl"), "--fix only ever touches --user units")

# 5b. repair(): fix, then re-check; a fallback that is down -> restart of the macro service.
f = Fake(fallback_child=False)
done, after = d.repair(f.doc(), settle=0)
check(done == ["systemctl --user restart g510-macro-daemon.service -> ok"],
      f"repair(): missing media fallback -> restarts the macro service ({done})")
f = Fake()
done, after = d.repair(f.doc(), settle=0)
check(done == [] and d.problems(after) == [], "repair() on a healthy system does nothing")
f = Fake(active={**{s: "active" for s in d.SERVICES}, "g510-macro-daemon": "failed"})
f.ran.clear()
d.repair(f.doc(), settle=0)
check(not any(a[0] == "pgrep" for a in f.ran[:1]) and
      ("systemctl", "--user", "enable", "--now", "g510-macro-daemon.service") in f.ran,
      "repair(): failed macro service -> started")

# 6. --after-update: first run, unchanged, changed+ok, changed+problem, same problem again.
tmp = Path(tempfile.mkdtemp())
sent = []
note = lambda t, b: sent.append((t, b))
h = Fake()
r1 = d.after_update(h.doc(), state=tmp, wait_lock=False, notify=note)
r2 = d.after_update(h.doc(), state=tmp, wait_lock=False, notify=note)
check((r1, r2, sent) == ("first-run", "unchanged", []), f"first run saves, no change -> nothing ({r1}, {r2})")
h.pkg = h.pkg.replace("firefox 140-1", "firefox 141-1")
r3 = d.after_update(h.doc(), state=tmp, wait_lock=False, notify=note)
check(r3 == "unchanged" and sent == [], f"unwatched package (firefox) changed -> nothing ({r3})")
h.pkg = h.pkg.replace("6.8.2-1", "6.8.3-1")
r4 = d.after_update(h.doc(), state=tmp, wait_lock=False, notify=note)
check(r4 == "ok" and sent == [], f"watched package changed, all fine -> no notification ({r4})")
b = Fake(pkg=h.pkg.replace("6.8.3-1", "6.8.4-1"), remap="nothing")
r5 = d.after_update(b.doc(), state=tmp, wait_lock=False, notify=note)
check(r5 == "notified" and len(sent) == 1 and "plasma-workspace" in sent[0][0],
      f"watched package changed + problem -> exactly 1 notification naming the package ({r5}, {sent[:1]})")
b.pkg = b.pkg.replace("6.8.4-1", "6.8.5-1")
r6 = d.after_update(b.doc(), state=tmp, wait_lock=False, notify=note)
check(r6 == "same-problems" and len(sent) == 1, f"same problem after the next update -> no repeat ({r6})")
check((tmp / "last-report.txt").exists(), "after-update report saved for the launcher")
f = Fake(pm="none")
check(d.after_update(f.doc(), state=Path(tempfile.mkdtemp()), wait_lock=False, notify=note) == "no-package-manager",
      "neither pacman nor dpkg (Fedora/openSUSE) -> quietly does nothing")

# 6b. Debian/Ubuntu: same flow through dpkg-query, Debian package names watched.
deb_state, deb_sent = Path(tempfile.mkdtemp()), []
u = Fake(pm="dpkg", pkg="python3-evdev 1.6.1-1\nlinux-image-6.8.0-49-generic 6.8.0-49.49\nfirefox 1:1snap1\n")
r1 = d.after_update(u.doc(), state=deb_state, wait_lock=False, notify=lambda t, b: deb_sent.append(t))
u.pkg = u.pkg.replace("1.6.1-1", "1.7.0-1")
u.remap = "nothing"
r2 = d.after_update(u.doc(), state=deb_state, wait_lock=False, notify=lambda t, b: deb_sent.append(t))
check((r1, r2) == ("first-run", "notified") and "python3-evdev" in deb_sent[0],
      f"Ubuntu: python3-evdev update + problem -> notified via dpkg ({r1}, {r2}, {deb_sent})")
check(set(d.package_snapshot(u.run)) == {"python3-evdev", "linux-image-6.8.0-49-generic"},
      "Ubuntu: watched names matched, firefox ignored")

# 6c. notify-send missing -> no crash (report still saved).
real = d.subprocess.run
d.subprocess.run = lambda *a, **k: (_ for _ in ()).throw(FileNotFoundError("notify-send"))
try:
    d._notify("t", "b")
    check(True, "notify-send missing -> no crash")
except Exception as e:
    check(False, f"notify-send missing -> crashed: {e!r}")
finally:
    d.subprocess.run = real
check(len(sent) == 1, "after-update never changed anything or notified extra (notify only)")
check(not any(a[:3] in (("systemctl", "--user", "enable"), ("systemctl", "--user", "restart")) for a in b.ran),
      "after-update never runs a fix")

# 7. summary() for the app's result box: headline + rows, problems first, HTML-safe.
f = Fake(remap="nothing")
head, body = d.summary([], f.doc().all())
check(head == "1 problem left — see below", f"one problem -> headline says so ({head})")
check(body.index("Stop-&gt;Play/Pause") < body.index("keyboard"), "problem row listed before the OK rows")
check("→" in body and "replug" in body, "fix hint shown under the problem")
head, body = d.summary(["systemctl --user restart x -> ok"], Fake().doc().all())
check(head.startswith("Fixed 1 thing — all") and "Fixed:" in body, f"fixed + healthy -> says what was fixed ({head})")
head, _ = d.summary([], Fake().doc().all())
check(head.startswith("All fine — ") and head.endswith("checks passed"), f"healthy -> All fine ({head})")
c = d.Check("ACTION", "<b>x</b>", "a & b", "<script>")
_, body = d.summary([], [c])
check("<script>" not in body and "&lt;b&gt;" in body, "names/details are HTML-escaped")

print(f"doctor: {'all passed' if not fails else str(fails) + ' FAILED'}")
raise SystemExit(1 if fails else 0)
