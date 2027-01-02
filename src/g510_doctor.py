#!/usr/bin/env python3
"""G510 doctor (added 2026-11-30, docs/PLAN_DOCTOR.md).

Checks every part of the G510 setup that has broken before and says, per line,
what is wrong and how to fix it. Nothing here ever needs or uses root.

  "Check & Fix Problems" button  repair(): check, fix what can be fixed at user level
                                 (start/restart our own user services), check again
  g510_doctor.py                 report only (exit 0 = all fine, 1 = something to do)
  g510_doctor.py --after-update  run by g510-doctor.path the moment pacman changes
                                 the package database (and once at login): if a
                                 watched package changed, report and show ONE desktop
                                 notification when something is wrong. Changes nothing.
Nothing of this runs while idle: the app imports it only on click, and the .path
unit is watched by systemd itself (no process).

Statuses: OK, FIX (Check & Fix Problems can do it), ACTION (needs Alex: plug in,
log in again, or a command as root -- the exact command is printed), INFO.
Rule: every new kind of break gets a check here in the same PR as its fix.
"""
import glob
import hashlib
import json
import os
import re
import subprocess
import sys
import time
from pathlib import Path

PROJECT_DIR = Path(__file__).resolve().parent.parent
STATE_DIR = Path(os.environ.get("XDG_STATE_HOME", Path.home() / ".local/state")) / "g510-doctor"
SERVICES = ["g510-lcd-stats", "g510-lcd-buttons", "g510-macro-daemon", "ydotool"]
G510_IDS = ("046d:c22d", "046d:c22e")
LEAK_MB = 200          # g510_lcd_stats is ~3-6 MB when healthy (g510-watch); the 2026 leak was +1 GB/h
# package names on Arch and Debian/Ubuntu whose updates have broken (or could break) the G510 setup
WATCHED = re.compile(r"^(plasma-workspace|kglobalacceld|kglobalaccel\S*|plasma-browser-integration|"
                     r"linux\d*|linux-lts|linux-image-\S+|libg15\S*|python3?-evdev|python3?|ydotool|"
                     r"playerctl|brave-browser|systemd|kwin|kwin-wayland|kwin-x11)$")
RESTART_WARN = 5


class Check:
    def __init__(self, status, name, detail, fix=None, cmd=None):
        self.status, self.name, self.detail = status, name, detail
        self.fix = fix      # text for Alex
        self.cmd = cmd      # user-level command Check & Fix Problems runs (FIX only)

    def line(self):
        s = f"[{self.status:6}] {self.name}: {self.detail}"
        return s + (f"\n          -> {self.fix}" if self.fix else "")


class Doctor:
    def __init__(self, run=None, exists=os.path.exists, read=None, globber=glob.glob, real=os.path.realpath):
        self.run = run or self._run
        self.exists = exists
        self.read = read or self._read
        self.glob = globber
        self.real = real

    @staticmethod
    def _run(*args):
        try:
            p = subprocess.run(args, capture_output=True, text=True, timeout=10)
            return p.returncode, p.stdout
        except (OSError, subprocess.TimeoutExpired):
            return 127, ""

    @staticmethod
    def _read(path):
        try:
            return Path(path).read_text(errors="replace")
        except OSError:
            return ""

    def out(self, *args):
        return self.run(*args)[1].strip()

    # ---------------- checks ----------------
    def keyboard(self):
        # straight from sysfs: no lsusb/usbutils needed (not installed everywhere)
        present = {f"{self.read(v).strip()}:{self.read(v[:-8] + 'idProduct').strip()}".lower()
                   for v in self.glob("/sys/bus/usb/devices/*/idVendor")}
        ids = [i for i in G510_IDS if i in present]
        if ids:
            return Check("OK", "keyboard", f"connected ({', '.join(ids)})")
        return Check("ACTION", "keyboard", "no G510 on USB (046d:c22d / c22e)",
                     "plug the keyboard in (or try another USB port), then run the doctor again")

    def driver(self):
        res = []
        if self.exists("/sys/module/hid_lg_g15"):
            res.append(Check("OK", "driver", "hid_lg_g15 loaded"))
        else:
            res.append(Check("ACTION", "driver", "hid_lg_g15 not loaded (LCD, G-keys, L-keys need it)",
                             "replug the keyboard; if still missing, in your terminal as root: modprobe hid_lg_g15"))
        for f in sorted(self.glob("/etc/modprobe.d/*.conf") + self.glob("/usr/lib/modprobe.d/*.conf")):
            if re.search(r"^\s*(blacklist|install)\s+hid_lg_g15\b", self.read(f), re.M):
                res.append(Check("ACTION", "driver", f"hid_lg_g15 is blocked in {f}",
                                 f"remove that line from {f} as root, then replug (README Media Keys Fix #3)"))
        return res

    def input_group(self):
        if "input" in self.out("id", "-nG").split():
            return Check("OK", "input group", "you are in 'input'")
        return Check("ACTION", "input group", "you are not in 'input' (keys and macros can't be read)",
                     "run ./install.sh (it adds you), then log out and back in")

    def udev_rule(self):
        rc, txt = self.run("udevadm", "cat")
        if rc != 0:
            return Check("INFO", "udev rule", "udevadm cat not available, not checked")
        if re.search(r"^# \S*/99-g510-lcd\.rules$", txt, re.M):
            return Check("OK", "udev rule", "99-g510-lcd.rules loaded")
        return Check("ACTION", "udev rule", "99-g510-lcd.rules is not loaded (LCD access, backlight on replug)",
                     "run ./install.sh from the project folder")

    def lcd_node(self):
        if self.exists("/dev/g510-lcd"):
            return Check("OK", "LCD device", "/dev/g510-lcd present")
        return Check("ACTION", "LCD device", "/dev/g510-lcd missing",
                     "replug the keyboard; if still missing run ./install.sh")

    def lcd_rivals(self):
        """Any other program that holds the LCD open draws over our picture (2 Jan 2027: a stray second copy;
        restarting the service cannot help then)."""
        node = self.real("/dev/g510-lcd")
        own = self.out("systemctl", "--user", "show", "-p", "MainPID", "--value", "g510-lcd-stats.service")
        pids = {f.split("/")[2] for f in self.glob("/proc/[0-9]*/fd/*") if self.real(f) == node} - {own}
        return [Check("FIX", "LCD picture", f"another program draws on the screen: {self.read(f'/proc/{p}/comm').strip() or '?'} (pid {p})",
                      "Check & Fix Problems stops it", cmd=("kill", p)) for p in sorted(pids)]

    def stop_remap(self):
        dev = None
        for n in sorted(self.glob("/sys/class/input/event*/device/name")):
            name = self.read(n)
            if "G510" in name and "Consumer Control" in name:
                dev = "/dev/input/" + n.split("/")[4]
                break
        if not dev:
            return Check("INFO", "Stop->Play/Pause", "media-key device not found, not checked")
        if "KEYBOARD_KEY_c00b7=playpause" in self.out("udevadm", "info", dev):
            return Check("OK", "Stop->Play/Pause", "remap active (worn Play key workaround)")
        return Check("ACTION", "Stop->Play/Pause", "remap not active, Play/Pause key won't work",
                     "run ./install.sh, then replug the keyboard (README Media Keys Fix #1)")

    def services(self):
        res = []
        for s in SERVICES:
            unit = f"{s}.service"
            state = self.out("systemctl", "--user", "is-active", unit)
            if state == "active":
                n = self.out("systemctl", "--user", "show", "-p", "NRestarts", "--value", unit)
                if n.isdigit() and int(n) > RESTART_WARN:
                    res.append(Check("INFO", s, f"running, but restarted {n} times",
                                     f"see: journalctl --user -u {unit} -n 50"))
                else:
                    res.append(Check("OK", s, "running"))
                continue
            if self.out("systemctl", "--user", "cat", unit) == "":
                res.append(Check("ACTION", s, "not installed", "run ./install.sh from the project folder"))
                continue
            res.append(Check("FIX", s, f"not running ({state or 'unknown'})",
                             f"Check & Fix Problems starts it; log: journalctl --user -u {unit} -n 50",
                             cmd=("systemctl", "--user", "enable", "--now", unit)))
        return res

    def media_fallback(self):
        """The Next/Previous fallback runs inside the macro daemon; its dbus-monitor
        child is the sign it started (README Media Keys Fix #5)."""
        pid = self.out("systemctl", "--user", "show", "-p", "MainPID", "--value", "g510-macro-daemon.service")
        if not pid.isdigit() or pid == "0":
            return None   # daemon down: the services check already says so
        if self.run("pgrep", "-P", pid, "-x", "dbus-monitor")[0] == 0:
            return Check("OK", "media fallback", "running in the macro service")
        return Check("FIX", "media fallback", "not running (media Next/Previous may not skip)",
                     "Check & Fix Problems restarts the macro service; log: journalctl --user -u g510-macro-daemon -n 50",
                     cmd=("systemctl", "--user", "restart", "g510-macro-daemon.service"))

    def media(self):
        players = self.out("playerctl", "-l").split()
        if not players:
            return Check("INFO", "media keys", "no media player open, not checked")
        info = []
        for p in players:
            can = self.out("busctl", "--user", "get-property", f"org.mpris.MediaPlayer2.{p}",
                           "/org/mpris/MediaPlayer2", "org.mpris.MediaPlayer2.Player", "CanGoNext") == "b true"
            info.append(f"{p}{'' if can else ' (cannot skip)'}")
        detail = "players: " + ", ".join(info)
        if not any("(cannot skip)" not in i for i in info):
            return Check("INFO", "media keys", detail + " -- no open player can skip tracks")
        return Check("OK", "media keys", detail)

    def leak(self):
        pid = self.out("systemctl", "--user", "show", "-p", "MainPID", "--value", "g510-lcd-stats.service")
        if not pid.isdigit() or pid == "0":
            return None
        m = re.search(r"^VmRSS:\s+(\d+) kB", self.read(f"/proc/{pid}/status"), re.M)
        if not m:
            return None
        mb = int(m.group(1)) // 1024
        if mb > LEAK_MB:
            return Check("FIX", "LCD memory", f"g510_lcd_stats uses {mb} MB (healthy: under 10 MB)",
                         "Check & Fix Problems restarts it; please report it (memory leak)",
                         cmd=("systemctl", "--user", "restart", "g510-lcd-stats.service"))
        return Check("OK", "LCD memory", f"{mb} MB")

    def old_package(self):
        rc, _ = self.run("pacman", "-Q", "g510-lcd")
        if rc == 0 and (PROJECT_DIR / ".git").exists():
            return Check("ACTION", "old package", "pacman package g510-lcd is installed next to this git install",
                         "in your terminal: pacman -R g510-lcd (as root)")
        return None

    def all(self):
        res = []
        kb = self.keyboard()
        res.append(kb)
        res += self.driver()
        res.append(self.input_group())
        res.append(self.udev_rule())
        if kb.status == "OK":
            res.append(self.lcd_node())
            res += self.lcd_rivals()
            res.append(self.stop_remap())
        res += self.services()
        res.append(self.media_fallback())
        res.append(self.media())
        res.append(self.leak())
        res.append(self.old_package())
        return [c for c in res if c]

    def fix(self, checks):
        done = []
        for c in checks:
            if c.status == "FIX" and c.cmd:
                rc, _ = self.run(*c.cmd)
                done.append(f"{' '.join(c.cmd)} -> {'ok' if rc == 0 else 'FAILED'}")
        return done


def problems(checks):
    return [c for c in checks if c.status in ("FIX", "ACTION")]


def report(checks):
    lines = [c.line() for c in checks]
    bad = problems(checks)
    lines.append("")
    lines.append("All fine." if not bad else f"{len(bad)} thing(s) to do (see -> lines above).")
    return "\n".join(lines)


# The app's result box: problems first, then what was fixed, then the OK list.
_MARK = {"OK": ("✔", "#3ecf8e"), "FIX": ("⟳", "#e6af3c"), "ACTION": ("⚠", "#ee5a5f"), "INFO": ("•", "#8b909a")}


def summary(done, checks):
    """(headline, rich-text body) for the app's Check & Fix Problems result."""
    from html import escape
    bad = problems(checks)
    ok = sum(1 for c in checks if c.status == "OK")
    if bad:
        head = f"{len(bad)} problem{'s' if len(bad) > 1 else ''} left — see below"
    elif done:
        head = f"Fixed {len(done)} thing{'s' if len(done) > 1 else ''} — all {ok} checks pass now"
    else:
        head = f"All fine — {ok} checks passed"

    def row(c):
        mark, colour = _MARK[c.status]
        fix = f"<br><span style='color:#8b909a'>→ {escape(c.fix)}</span>" if c.fix and c.status != "OK" else ""
        return (f"<tr><td style='color:{colour};padding-right:8px'>{mark}</td>"
                f"<td><b>{escape(c.name)}</b>: {escape(c.detail)}{fix}</td></tr>")

    body = ""
    if done:
        body += "<p><b>Fixed:</b><br>" + "<br>".join(escape(d) for d in done) + "</p>"
    order = sorted(checks, key=lambda c: ["ACTION", "FIX", "INFO", "OK"].index(c.status))
    body += "<table cellspacing='3'>" + "".join(row(c) for c in order) + "</table>"
    return head, body


def package_snapshot(run):
    """Watched packages -> version, from pacman (Arch) or dpkg (Debian/Ubuntu); None if neither."""
    for cmd in (("pacman", "-Q"), ("dpkg-query", "-W", "-f", "${Package} ${Version}\n")):
        rc, txt = run(*cmd)
        if rc == 0:
            return {n: v for n, v in (l.split()[:2] for l in txt.splitlines() if len(l.split()) >= 2)
                    if WATCHED.match(n)}
    return None


# pacman's lock exists only while it runs; dpkg's lock file always exists, so on
# Debian we just wait a fixed quiet time (apt usually ends with many dpkg runs).
LOCKS = ("/var/lib/pacman/db.lck",)


def after_update(doc, state=STATE_DIR, wait_lock=True, notify=None, sleep=time.sleep):
    """Returns 'unchanged' | 'first-run' | 'ok' | 'notified' | 'same-problems' | 'no-package-manager'."""
    if wait_lock:   # package manager still running -> wait (max 15 min), then 5 s quiet
        for _ in range(900):
            if not any(os.path.exists(lk) for lk in LOCKS):
                break
            sleep(1)
        sleep(5)
    snap = package_snapshot(doc.run)
    if snap is None:
        return "no-package-manager"
    state.mkdir(parents=True, exist_ok=True)
    sfile, nfile = state / "packages.json", state / "notified"
    old = json.loads(sfile.read_text()) if sfile.exists() else None
    sfile.write_text(json.dumps(snap, sort_keys=True))
    if old is None:
        return "first-run"
    changed = sorted(n for n in set(snap) | set(old) if snap.get(n) != old.get(n))
    if not changed:
        return "unchanged"
    checks = doc.all()
    (state / "last-report.txt").write_text(
        f"after update of: {', '.join(changed)}\n\n{report(checks)}\n")
    bad = problems(checks)
    if not bad:
        nfile.unlink(missing_ok=True)
        return "ok"
    sig = hashlib.sha256("\n".join(f"{c.name}|{c.detail}" for c in bad).encode()).hexdigest()
    if nfile.exists() and nfile.read_text() == sig:
        return "same-problems"
    nfile.write_text(sig)
    body = "\n".join(f"- {c.name}: {c.detail}" for c in bad[:5])
    body += "\nOpen the G510 app and click Check & Fix Problems."
    (notify or _notify)(f"G510: {len(bad)} problem(s) after updating {', '.join(changed[:3])}", body)
    return "notified"


def _notify(title, body):
    try:   # notify-send (libnotify) is optional: without it the report file is still written
        subprocess.run(["notify-send", "-a", "G510 doctor", "-i", "input-keyboard", title, body],
                       capture_output=True, timeout=10)
    except (OSError, subprocess.TimeoutExpired):
        print(f"{title}\n{body}")   # lands in: journalctl --user -u g510-doctor


def repair(doc=None, settle=2.0):
    """The app's Check & Fix Problems button: check, fix user-level items, check again.
    Returns (what was done, final checks)."""
    doc = doc or Doctor()
    done = doc.fix(doc.all())
    if done:
        time.sleep(settle)   # let restarted services come up before re-checking
    return done, doc.all()


def main(argv):
    doc = Doctor()
    if "--after-update" in argv:
        print(after_update(doc))
        return 0
    checks = doc.all()
    print(report(checks))
    return 1 if problems(checks) else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
