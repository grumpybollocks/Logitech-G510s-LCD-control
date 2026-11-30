#!/usr/bin/env python3
"""Tests g510_media_fallback.Fallback (added 2026-11-30) with a fake clock,
fake players and fake bus events -- no keyboard, no D-Bus, no real players.
The rule under test: send a skip only when KDE clearly failed, never twice."""
import importlib.util
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("mf", ROOT / "src" / "g510_media_fallback.py")
mf = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mf)

fails = 0


def check(cond, msg):
    global fails
    print(("PASS " if cond else "FAIL ") + msg)
    fails += 0 if cond else 1


class World:
    """Fake players + clock. players: name -> (status, can_next, can_prev)."""

    def __init__(self, players, bus=None):
        self.players = players
        self.t = 100.0
        self.sent = []
        self.bus = bus or {}   # time offset after press -> callable(fb)
        self.fb = mf.Fallback(run=self.run, clock=lambda: self.t, sleep=self.sleep, log=lambda s: None)
        self.pressed = None

    def run(self, *a):
        if a[:2] == ("playerctl", "-l"):
            return "\n".join(self.players)
        if a[:2] == ("busctl", "--user") and a[2] == "call":
            name = a[-1].removeprefix("org.mpris.MediaPlayer2.")
            return f's ":1.{list(self.players).index(name) + 10}"' if name in self.players else ""
        if a[0] == "busctl":
            name = a[3].removeprefix("org.mpris.MediaPlayer2.")
            st, cn, cp = self.players[name]
            return "b true" if (cn if a[-1] == "CanGoNext" else cp) else "b false"
        if a[0] == "playerctl" and a[3] == "status":
            return self.players[a[2]][0]
        if a[0] == "playerctl" and a[3] in ("next", "previous"):
            self.sent.append((a[2], a[3]))
            return ""
        raise AssertionError(a)

    def sleep(self, s):
        end = self.t + s
        for off in sorted(self.bus):
            at = self.pressed + off
            if self.t <= at <= end:
                self.t = at
                self.bus.pop(off)(self.fb)
        self.t = end

    def press(self, method):
        self.pressed = self.t
        return self.fb.on_press(method, self.pressed)


PBI = ("Playing", False, False)       # plasma-browser-integration after Plasma 6.8.2
BRAVE = ("Playing", True, True)       # Brave's own MPRIS player, same tab

# 1. The 2026-11-30 bug: KDE sends nothing -> fallback to Brave's own player.
w = World({"plasma-browser-integration": PBI, "brave.instance1": BRAVE})
check(w.press("Next") == "brave.instance1" and w.sent == [("brave.instance1", "next")],
      "KDE sends nothing on Next -> one next to the player that can skip")
w = World({"plasma-browser-integration": PBI, "brave.instance1": BRAVE})
check(w.press("Previous") == "brave.instance1" and w.sent == [("brave.instance1", "previous")],
      "KDE sends nothing on Previous -> one previous to the player that can")

# 2. Normal case: KDE handles it and the track changes -> do nothing.
w = World({"spotify": BRAVE}, bus={0.05: lambda fb: fb.saw_call("Next"),
                                   0.3: lambda fb: fb.saw_metadata_change()})
check(w.press("Next") is None and w.sent == [], "KDE skipped fine -> no second skip")
w = World({"spotify": BRAVE}, bus={0.05: lambda fb: fb.saw_call("Previous")})
check(w.press("Previous") is None and w.sent == [],
      "Previous handled by KDE, same song restarts (no metadata change) -> no extra previous")

# 3. Stale target (README fix #4): KDE sends Next to plasma-browser-integration
#    (owner :1.10 here), nothing changes -> one fallback, to the OTHER player.
w = World({"plasma-browser-integration": ("Playing", True, True), "brave.instance1": BRAVE},
          bus={0.05: lambda fb: fb.saw_call("Next", ":1.10")})
w.press("Next")
check(w.sent == [("brave.instance1", "next")],
      f"KDE's Next to a stale plasma-browser-integration -> one next to Brave's own player ({w.sent})")

# 4. Slow track change but inside the window -> no double skip.
w = World({"plasma-browser-integration": ("Playing", True, True), "brave.instance1": BRAVE},
          bus={0.05: lambda fb: fb.saw_call("Next", ":1.10"),
               1.9: lambda fb: fb.saw_metadata_change()})
check(w.press("Next") is None and w.sent == [], "track changes after 1.9 s -> still no second skip")

# 4b. KDE sent Next to a normal player that skips without announcing it ->
#     trusted, never a second skip.
w = World({"plasma-browser-integration": PBI, "spotify": BRAVE},
          bus={0.05: lambda fb: fb.saw_call("Next", ":1.11")})
check(w.press("Next") is None and w.sent == [],
      "KDE's Next went to another player, no metadata signal -> trusted, no second skip")
w = World({"spotify": BRAVE}, bus={0.05: lambda fb: fb.saw_call("Next", ":1.10")})
check(w.press("Next") is None and w.sent == [],
      "no plasma-browser-integration running -> stale check never fires")

# 5. A call/metadata change from BEFORE the press doesn't count as handled.
w = World({"plasma-browser-integration": PBI, "brave.instance1": BRAVE})
w.fb.saw_call("Next"); w.fb.saw_metadata_change()
w.t += 5
w.press("Next")
check(w.sent == [("brave.instance1", "next")], "an old Next call isn't mistaken for this press")

# 6. Player choice.
w = World({"paused": ("Paused", True, True), "playing": ("Playing", True, True)})
check(w.press("Next") == "playing", "prefers the playing player over a paused one")
w = World({"plasma-browser-integration": PBI})
check(w.press("Next") is None and w.sent == [], "no player can skip -> sends nothing")
w = World({})
check(w.press("Next") is None and w.sent == [], "no players at all -> sends nothing")
w = World({"a": ("Paused", True, True)})
check(w.press("Next") == "a", "only a paused player that can skip -> uses it")

# 7. dbus-monitor line parsing feeds the right events.
class FakeFb:
    def __init__(self):
        self.calls, self.meta = [], 0
    def saw_call(self, m, dest=""): self.calls.append((m, dest))
    def saw_metadata_change(self): self.meta += 1

lines = [
    "method call time=1.0 sender=:1.50 -> destination=:1.90 serial=7 path=/org/mpris/MediaPlayer2; interface=org.mpris.MediaPlayer2.Player; member=Next\n",
    "method call time=1.1 sender=:1.50 -> destination=:1.90 serial=8 path=/org/mpris/MediaPlayer2; interface=org.mpris.MediaPlayer2.Player; member=PlayPause\n",
    "signal time=2.0 sender=:1.90 -> destination=(null destination) serial=9 path=/org/mpris/MediaPlayer2; interface=org.freedesktop.DBus.Properties; member=PropertiesChanged\n",
    '   string "org.mpris.MediaPlayer2.Player"\n',
    '         string "Metadata"\n',
    "signal time=3.0 sender=:1.90 -> destination=(null destination) serial=10 path=/org/mpris/MediaPlayer2; interface=org.freedesktop.DBus.Properties; member=PropertiesChanged\n",
    '         string "PlaybackStatus"\n',
]


class FakeProc:
    stdout = iter(lines)

    def wait(self):
        return 0


real_popen, real_sleep = mf.subprocess.Popen, mf.time.sleep
ffb = FakeFb()
mf.subprocess.Popen = lambda *a, **k: FakeProc()


def stop(_):
    raise StopIteration


mf.time.sleep = stop
try:
    mf.watch_bus(ffb)
except StopIteration:
    pass
finally:
    mf.subprocess.Popen, mf.time.sleep = real_popen, real_sleep
check(ffb.calls == [("Next", ":1.90")],
      f"bus parser: Next call + its destination seen, PlayPause ignored ({ffb.calls})")
check(ffb.meta == 1, f"bus parser: one Metadata change, PlaybackStatus ignored ({ffb.meta})")

# 7b. No session bus: dbus-monitor exits at once -> back off, never a 2 s respawn loop.
class DeadProc:
    stdout = iter(())
    def wait(self):
        return 1
spawns, sleeps = [], []
def fake_popen(*a, **k):
    spawns.append(1)
    return DeadProc()
def fake_sleep(s):
    sleeps.append(s)
    if len(sleeps) >= 10:
        raise StopIteration
mf.subprocess.Popen, mf.time.sleep = fake_popen, fake_sleep
try:
    mf.watch_bus(FakeFb())
except StopIteration:
    pass
finally:
    mf.subprocess.Popen, mf.time.sleep = real_popen, real_sleep
check(sleeps[:4] == [4, 8, 16, 32] and max(sleeps) == 300 and sum(sleeps) > 1200,
      f"no session bus -> back-off 4,8,16.. capped at 5 min ({sleeps}), {len(spawns)} spawns in {sum(sleeps)} s")
def missing(*a, **k):
    raise FileNotFoundError("dbus-monitor")
sleeps.clear()
mf.subprocess.Popen, mf.time.sleep = missing, fake_sleep
try:
    mf.watch_bus(FakeFb())
except StopIteration:
    pass
finally:
    mf.subprocess.Popen, mf.time.sleep = real_popen, real_sleep
check(sleeps[:3] == [4, 8, 16], f"dbus-monitor not installed -> same back-off, no crash ({sleeps[:3]})")

# 8. Runs inside the macro daemon: a crash in the fallback is logged, never raised.
logs = []
def broken(*a):
    raise RuntimeError("no dbus")
mf._guard(broken, (), logs.append)
check(len(logs) == 1 and "no dbus" in logs[0], f"fallback crash is caught + logged, daemon unaffected ({logs})")
check(not hasattr(mf, "main"), "no stand-alone entry point left (runs only inside the macro daemon)")

print(f"media fallback: {'all passed' if not fails else str(fails) + ' FAILED'}")
raise SystemExit(1 if fails else 0)
