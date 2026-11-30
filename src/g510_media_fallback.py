"""G510s media Next/Previous fallback (added 2026-11-30; runs inside
g510_macro_daemon since PR #22 -- no own process).

Why: KDE routes the media keys to ONE MPRIS player. For a browser tab that is
usually the "plasma-browser-integration" player. Twice now that player has
broken Next/Previous while Play/Pause kept working (G510_README.md, Media Keys
Fix #4 and #5):
  - #4: its registration went stale -- KDE sent Next, nothing happened.
  - #5 (Plasma 6.8.2, 2026-11-30): it reports CanGoNext/CanGoPrevious=false
    for YouTube Music in Brave, so KDE sends nothing at all -- while Brave's
    own MPRIS player for the same tab can skip fine.

What this does: watches the keyboard's Next/Previous keys (read-only, no grab)
and the session bus. After a press:
  1. no MPRIS Next/Previous call within 0.4 s  -> KDE dropped it: send it to
     the playing player that says it can (CanGoNext/CanGoPrevious = true).
  2. Next only: KDE sent the call to plasma-browser-integration (the player
     that went stale in fix #4), but no player's Metadata changed within 2 s
     -> send it to another player the same way. Limited to that one player on
     purpose: a different player that skips without announcing it would
     otherwise be skipped twice.
Previous has no step 2: Previous mid-song restarts the same song, so "no
metadata change" is normal there.
It can only fail in the safe direction: if it isn't sure, it does nothing, so a
press never skips twice.
"""
import glob
import selectors
import subprocess
import threading
import time

CALL_WAIT = 0.4      # s to wait for KDE's own MPRIS call
STALE_WAIT = 2.0     # s to wait for a track change after KDE's Next call
METHODS = ("Next", "Previous")
STALE_PRONE = "plasma-browser-integration"


class Fallback:
    """The decision logic, separate from evdev/D-Bus so tests can drive it."""

    def __init__(self, run=None, clock=time.monotonic, sleep=time.sleep, log=print):
        self.run = run or self._run
        self.clock = clock
        self.sleep = sleep
        self.log = log
        self.last_call = {m: float("-inf") for m in METHODS}
        self.last_dest = {m: "" for m in METHODS}   # bus unique name KDE sent it to
        self.last_meta = float("-inf")

    @staticmethod
    def _run(*args):
        try:
            return subprocess.run(args, capture_output=True, text=True, timeout=3).stdout.strip()
        except (OSError, subprocess.TimeoutExpired):
            return ""

    # --- bus events (fed by watch_bus) ---
    def saw_call(self, method, dest=""):
        if method in self.last_call:
            self.last_call[method] = self.clock()
            self.last_dest[method] = dest

    def owner(self, player):
        """Bus unique name (':1.90') currently owning that MPRIS player, or ''."""
        out = self.run("busctl", "--user", "call", "org.freedesktop.DBus", "/org/freedesktop/DBus",
                       "org.freedesktop.DBus", "GetNameOwner", "s", f"org.mpris.MediaPlayer2.{player}")
        return out.split('"')[1] if out.count('"') >= 2 else ""

    def saw_metadata_change(self):
        self.last_meta = self.clock()

    # --- player choice ---
    def pick_player(self, method, avoid=None):
        prop = "CanGoNext" if method == "Next" else "CanGoPrevious"
        able = []
        for p in self.run("playerctl", "-l").split():
            if p == avoid:
                continue
            if self.run("busctl", "--user", "get-property", f"org.mpris.MediaPlayer2.{p}",
                        "/org/mpris/MediaPlayer2", "org.mpris.MediaPlayer2.Player",
                        prop) == "b true":
                able.append(p)
        playing = [p for p in able if self.run("playerctl", "-p", p, "status") == "Playing"]
        return (playing or able or [None])[0]

    def send(self, method, why, avoid=None):
        target = self.pick_player(method, avoid)
        if target:
            self.run("playerctl", "-p", target, method.lower())
            self.log(f"fallback {method} -> {target} ({why})")
        else:
            self.log(f"fallback {method}: no player can do it ({why})")
        return target

    # --- one key press ---
    def on_press(self, method, pressed):
        """Returns the player it sent the command to, or None."""
        self.sleep(CALL_WAIT)
        if self.last_call[method] < pressed:
            return self.send(method, "KDE sent nothing")
        if method != "Next":
            return None
        dest = self.last_dest[method]
        if not dest or dest != self.owner(STALE_PRONE):
            return None   # KDE sent it to a normal player: trust it
        self.sleep(max(0.0, STALE_WAIT - CALL_WAIT))
        if self.last_meta < pressed:
            return self.send(method, f"{STALE_PRONE} did not change track", avoid=STALE_PRONE)
        return None


def watch_bus(fb):
    """Feeds MPRIS method calls and Metadata changes into fb. Restarts dbus-monitor if it dies."""
    rules = ["type=method_call,interface=org.mpris.MediaPlayer2.Player",
             "type=signal,interface=org.freedesktop.DBus.Properties,"
             "member=PropertiesChanged,path=/org/mpris/MediaPlayer2"]
    delay = 2
    while True:
        started = time.monotonic()
        try:
            p = subprocess.Popen(["dbus-monitor", "--session", *rules],
                                 stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, bufsize=1)
        except OSError:   # dbus-monitor missing
            p = None
        in_props = False
        for line in (p.stdout if p else ()):
            if line.startswith(("method call", "signal", "method return", "error")):
                in_props = "member=PropertiesChanged" in line
                if line.startswith("method call"):
                    for m in METHODS:
                        if line.rstrip().endswith(f"member={m}"):
                            dest = line.split("destination=", 1)[-1].split(" ", 1)[0]
                            fb.saw_call(m, dest)
            elif in_props and 'string "Metadata"' in line:
                fb.saw_metadata_change()
        if p:
            p.wait()   # reap it, no zombie
        # No session bus (SSH-only login, server) makes dbus-monitor exit at once:
        # back off 2 s -> 5 min instead of respawning every 2 s forever.
        delay = 2 if time.monotonic() - started > 60 else min(delay * 2, 300)
        time.sleep(delay)


def find_devices(evdev):
    devs = []
    for path in sorted(glob.glob("/dev/input/event*")):
        try:
            d = evdev.InputDevice(path)
        except OSError:
            continue
        keys = d.capabilities().get(evdev.ecodes.EV_KEY, [])
        if "G510" in d.name and evdev.ecodes.KEY_NEXTSONG in keys:
            devs.append(d)
        else:
            d.close()
    return devs


def start(log=print):
    """Runs inside g510_macro_daemon (no own process/service: ~20 MB saved).
    Two daemon threads; any failure here is logged and never touches the macros."""
    fb = Fallback(log=lambda s: log(f"media fallback: {s}"))
    for target, args in ((watch_bus, (fb,)), (watch_keys, (fb, log))):
        threading.Thread(target=_guard, args=(target, args, log), daemon=True).start()


def _guard(target, args, log):
    try:
        target(*args)
    except Exception as e:  # never let the fallback take the macro daemon down
        log(f"media fallback stopped: {e!r}")


def watch_keys(fb, log):
    import evdev
    keys = {evdev.ecodes.KEY_NEXTSONG: "Next", evdev.ecodes.KEY_PREVIOUSSONG: "Previous"}
    said_waiting = False
    while True:
        devs = find_devices(evdev)
        if not devs:
            if not said_waiting:
                log("media fallback: waiting for the G510 media keys")
                said_waiting = True
            time.sleep(5)
            continue
        said_waiting = False
        log("media fallback: watching " + ", ".join(d.path for d in devs))
        sel = selectors.DefaultSelector()
        for d in devs:
            sel.register(d, selectors.EVENT_READ)
        try:
            while True:
                for key, _ in sel.select():
                    for e in key.fileobj.read():
                        if e.type == evdev.ecodes.EV_KEY and e.value == 1 and e.code in keys:
                            threading.Thread(target=fb.on_press,
                                             args=(keys[e.code], time.monotonic()),
                                             daemon=True).start()
        except OSError:  # keyboard unplugged -> rescan
            sel.close()
            for d in devs:
                try:
                    d.close()
                except OSError:
                    pass
            time.sleep(2)
