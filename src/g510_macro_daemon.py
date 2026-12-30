#!/usr/bin/env python3
"""
Watches the G510s's G-keys (G1-G18) and M-keys (M1/M2/M3) on the Gaming
Keys interface, and replays recorded macros via ydotool.

M1/M2/M3 physically switch the LIVE profile (matches real hardware
behavior) -- pressing M2 changes which 18 macros are active immediately.

Macros are stored in macros.json as {"M1": {"G1": {"type": "keys"|"command",
"value": ...}, ...}, ...}. "keys" values are ready-to-use `ydotool key`
argument strings (raw Linux keycode:value pairs); "command" values are
shell commands run directly. Older entries may be a bare string instead
of a dict -- treated as "keys" for backward compatibility.
"""
import json
import os
import shutil
import subprocess
import time
from pathlib import Path
import evdev
from evdev import ecodes

PROJECT_DIR = Path(__file__).resolve().parent.parent  # repo root (this file lives in src/)

# Same DATA_DIR/migration logic as g510_app.py and g510_lcd_stats.c --
# this daemon is its own systemd --user service, started independently
# at login, so it can't assume the GUI has already run and migrated
# macros.json over. Idempotent either way if both happen to race.
DATA_DIR = Path.home() / ".local" / "share" / "g510-lcd"
DATA_DIR.mkdir(parents=True, exist_ok=True)
_old_macros = PROJECT_DIR / "macros.json"
_new_macros = DATA_DIR / "macros.json"
if not _new_macros.exists() and _old_macros.exists():
    _new_macros.write_bytes(_old_macros.read_bytes())
MACROS_FILE = _new_macros
DEVICE_PATH = "/dev/g510-keys"
DEVICE_NAME = "Logitech Gaming Keyboard Gaming Keys"  # what the udev rule matches on
POLL_FAST_S, POLL_FAST_FOR_S, POLL_SLOW_S = 0.2, 10.0, 3.0

G_KEY_CODES = {getattr(ecodes, f"KEY_MACRO{i}"): f"G{i}" for i in range(1, 19)}
M_KEY_CODES = {
    ecodes.KEY_MACRO_PRESET1: "M1",
    ecodes.KEY_MACRO_PRESET2: "M2",
    ecodes.KEY_MACRO_PRESET3: "M3",
}
M_LEDS = {
    "M1": Path("/sys/class/leds/g15::macro_preset1/brightness"),
    "M2": Path("/sys/class/leds/g15::macro_preset2/brightness"),
    "M3": Path("/sys/class/leds/g15::macro_preset3/brightness"),
}


def light_profile_led(active):
    """Lights only the LED for the active profile -- these are simple
    on/off indicators (max_brightness=1), not RGB, separate hardware
    from the keyboard's RGB backlight."""
    for name, path in M_LEDS.items():
        try:
            path.write_text("1" if name == active else "0")
        except Exception:
            pass  # udev rule may not have applied yet on first boot


def load_macros():
    """(2026-11-14) Always {profile: {gkey: entry}}: valid JSON of the wrong
    shape ([] or {"M1": null}) used to crash this service on every G-key
    press, outside the device-error handling."""
    data = None
    if MACROS_FILE.exists():
        try:
            data = json.loads(MACROS_FILE.read_text())
        except (OSError, ValueError):
            data = None
    out = {"M1": {}, "M2": {}, "M3": {}}
    if isinstance(data, dict):
        for name, prof in data.items():
            if isinstance(prof, dict):
                out[name] = prof
    return out


def _wait_for_device(path, disconnected=False):
    """Wait for the Gaming Keys device -- at startup and after it drops off
    USB mid-run. Mid-run drops are routine: the G510s re-enumerates every
    time the headset jack is plugged/unplugged (USB ID c22e <-> c22d).
    History: an unguarded evdev.InputDevice() at startup crashed with
    FileNotFoundError and systemd relaunched the interpreter every 3 s
    until the keyboard showed up; now it waits here, in one process.

    Same rules as g510_lcd_buttons.c's wait_for_device():
    - 200 ms polls for the first 10 s (G/M-keys back as soon as udev is
      done), then 3 s, so a long unplug costs ~1 wakeup per 3 s;
    - the opened node must really be the Gaming Keys interface (during
      re-enumeration the old eventN number can briefly belong to another
      interface before udev moves the link);
    - the reason is logged whenever it changes, so "permission denied"
      (not in the `input` group yet) doesn't look like an unplug."""
    if disconnected:
        print(f"keyboard disconnected -- waiting for {path}", flush=True)
    reported = disconnected
    last_reason = None
    waited = 0.0
    while True:
        try:
            dev = evdev.InputDevice(path)
            if dev.name == DEVICE_NAME:
                if reported:
                    print(f"{path} is back", flush=True)
                return dev
            dev.close()
            reason = f"it points at a different input device ({dev.name!r}; udev still updating?)"
        except OSError as e:
            reason = e.strerror or str(e)
            if isinstance(e, PermissionError):
                reason += " -- your user must be in the 'input' group (log out and back in after being added)"
        if reason != last_reason:
            print(f"waiting for {path}: {reason}", flush=True)
            last_reason = reason
            reported = True
        step = POLL_FAST_S if waited < POLL_FAST_FOR_S else POLL_SLOW_S
        time.sleep(step)
        waited += step


def profile_path():
    import os
    runtime = os.environ.get("XDG_RUNTIME_DIR", "/tmp")
    return Path(runtime, "g510_macro_profile")


def write_active_profile(name):
    # Real bug found by code review: unguarded here (called unconditionally at
    # startup and on every M-key press), while the GUI's write to this same file
    # (active_profile_file().write_text(name) in g510_app.py) is already wrapped
    # the same way below -- a transient XDG_RUNTIME_DIR issue (e.g. a logind
    # session-teardown race) would crash this whole daemon where the GUI doing
    # the identical write would just silently continue.
    try:
        # (2026-11-14) temp file + rename: an in-place write could be read empty
        # by the GUI's 500 ms poll (and vice versa for the GUI's write)
        p = profile_path()
        tmp = p.with_name(p.name + f".{os.getpid()}.tmp")
        try:
            tmp.write_text(name)
            tmp.replace(p)
        finally:
            if tmp.exists():
                tmp.unlink()
    except Exception:
        pass


def launch_command(cmd):
    """Start a "command" macro without waiting for it. Returns a
    (process, fallback_cmd) pair for reap_running().

    (2026-11-15) It used to be a plain Popen child of this service, so it
    lived in the service's cgroup -- and the default KillMode=control-group
    killed every app launched from a G-key (unsaved work and all) whenever
    the macro service stopped, restarted or crashed. Now it gets its own
    transient unit via systemd-run (which returns as soon as the unit is
    started); if systemd-run is missing or fails, reap_running() falls back
    to the old direct launch."""
    if shutil.which("systemd-run"):
        try:
            return (subprocess.Popen(["systemd-run", "--user", "--collect", "--quiet",
                                      "--", "sh", "-c", cmd],
                                     stdin=subprocess.DEVNULL, start_new_session=True), cmd)
        except OSError:
            pass
    return (subprocess.Popen(cmd, shell=True, start_new_session=True), None)


def reap_running(running):
    """Drop finished commands (no zombies); a systemd-run launcher that
    failed is replaced by a direct launch of the same command."""
    still = []
    for p, fallback in running:
        rc = p.poll()
        if rc is None:
            still.append((p, fallback))
        elif rc != 0 and fallback is not None:
            print(f"systemd-run failed (exit {rc}) -- starting the command directly", flush=True)
            try:
                still.append((subprocess.Popen(fallback, shell=True, start_new_session=True), None))
            except OSError as e:
                print(f"could not start command: {e}", flush=True)
    return still


def main():
    """Real bug, found via live use after the canvas rearchitecture:
    this loop used to be a blocking dev.read_loop() that only ever
    learned about a profile switch from a PHYSICAL M-key press -- a
    GUI click on M1/M2/M3 wrote nothing this daemon could see, so the
    GUI's own poll would revert its highlight back within ~500ms
    (matching the file this daemon owns), while a real physical G-key
    press would still replay whatever THIS daemon's stale in-memory
    active_profile said -- a genuine GUI-shows-one-thing,
    keyboard-does-another mismatch, not just a cosmetic flicker.

    Fixed the same way RecorderThread (g510_app.py) already solved an
    unrelated "need to notice something besides blocking device reads"
    problem: select() with a short timeout instead of a blocking loop,
    so this can also check the profile file for GUI-initiated changes
    a few times a second, and actually adopt them (update the LED,
    update what G-key presses replay) instead of only ever reacting to
    the physical M-keys."""
    import select

    # Media Next/Previous fallback (README Media Keys Fix #5): two threads in
    # this process instead of its own service (~20 MB less). Guarded: a
    # failure there is logged and never stops the G-keys.
    try:
        import g510_media_fallback
        g510_media_fallback.start(log=lambda s: print(s, flush=True))
    except Exception as e:
        print(f"media fallback not started: {e!r}", flush=True)

    dev = _wait_for_device(DEVICE_PATH)
    pf = profile_path()

    # Real bug found via self-audit: this used to hardcode "M1" and
    # unconditionally overwrite the profile file with it on every
    # startup -- including every RESTART, e.g. the one that already
    # happens automatically (Restart=on-failure) if the keyboard gets
    # unplugged and dev.read()/select() raises. That meant a keyboard
    # disconnect while M2 or M3 was active silently reset the profile
    # back to M1 the moment it reconnected -- the GUI reads this same
    # file (see its own ~500ms poll), so the user would see their
    # selected profile flip back on its own with no action of theirs
    # to explain it. Resume whatever was already in the file instead,
    # same as the GUI itself would show if the daemon hadn't needed to
    # restart at all -- only fall back to M1 if the file doesn't exist
    # yet or doesn't hold a real profile name.
    try:
        active_profile = pf.read_text().strip()
    except OSError:  # FileNotFoundError is a subclass of this
        active_profile = ""
    if active_profile not in M_LEDS:
        active_profile = "M1"
    write_active_profile(active_profile)
    light_profile_led(active_profile)

    def profile_mtime():
        # write_active_profile() swallows write errors, so the file may not
        # exist -- that used to be an uncaught FileNotFoundError right here.
        try:
            return pf.stat().st_mtime
        except OSError:
            return None

    last_mtime = profile_mtime()

    def adopt_profile(name):
        nonlocal active_profile, last_mtime
        active_profile = name
        light_profile_led(active_profile)
        last_mtime = profile_mtime()

    # "command" macros run in the background (they used to block this whole
    # loop until they exited -- a G-key that launches an app froze every
    # other G/M-key until that app was closed). Kept here so finished ones
    # are reaped instead of lingering as zombies.
    running = []
    reconnected_at, flaps, relight_at = 0.0, 0, 0.0

    while True:
        # Real bug found by code review: an unplug mid-run raises OSError out of
        # select()/dev.read() here, confirmed possible by _wait_for_device()'s own
        # docstring above -- uncaught, it crashed the whole daemon, and systemd's
        # Restart=on-failure then had to fork/exec a fresh interpreter and redo the
        # whole startup poll every time: the exact repeated-restart churn
        # _wait_for_device() was built to eliminate, just moved to a different
        # trigger point (mid-run instead of startup). Narrowly scoped to just the
        # device I/O, not the macro-execution block below, so a real error from
        # running a macro command still surfaces normally instead of being treated
        # as a device-loss event.
        try:
            # 0.5 s (was 0.2): this timeout only paces the check for a
            # GUI-initiated profile switch below -- key presses wake the
            # select() immediately -- and the GUI itself polls that file
            # every 500 ms, so 0.2 s just meant 5 wakeups/s, 24/7.
            r, _, _ = select.select([dev.fd], [], [], 0.5)
            events = list(dev.read()) if r else []
        except OSError:
            # close the dead handle (it used to leak one fd per disconnect),
            # pause once (a half-removed node can open and fail every read
            # at once), then wait for the keyboard to come back
            try:
                dev.close()
            except OSError:
                pass
            # flap guard, same as g510_lcd_buttons.c: failing again within
            # 2 s of reconnecting doubles the pause and is logged once
            if time.monotonic() - reconnected_at < 2.0:
                flaps += 1
                if flaps == 1:
                    print(f"{DEVICE_PATH} keeps failing right after reconnecting -- backing off", flush=True)
            else:
                flaps = 0
            time.sleep(min(POLL_FAST_S * (2 ** min(flaps, 4)), POLL_SLOW_S))
            dev = _wait_for_device(DEVICE_PATH, disconnected=(flaps == 0))
            reconnected_at = time.monotonic()
            # the re-enumerated keyboard's M1-M3 LEDs come back in their
            # power-on state: re-light the active profile's
            # (and once more 2 s later: udev may not have made the new LED
            # files writable yet, and light_profile_led ignores failures)
            light_profile_led(active_profile)
            relight_at = time.monotonic() + 2.0
            continue
        if events:
            flaps = 0
        if relight_at and time.monotonic() >= relight_at:
            light_profile_led(active_profile)
            relight_at = 0.0

        if running:
            running[:] = reap_running(running)

        if events:
            for event in events:
                if event.type != ecodes.EV_KEY or event.value != 1:  # key-down only
                    continue

                if event.code in M_KEY_CODES:
                    write_active_profile(M_KEY_CODES[event.code])
                    adopt_profile(M_KEY_CODES[event.code])
                    continue

                if event.code in G_KEY_CODES:
                    gkey = G_KEY_CODES[event.code]
                    macros = load_macros()  # reload each time -- app may have just saved a new one
                    entry = macros.get(active_profile, {}).get(gkey)
                    if not entry:
                        continue
                    # (2026-11-10) A missing/broken ydotool or a malformed entry
                    # (hand-edited macros.json, {"type": "keys"} with no value)
                    # used to raise out of here and kill the daemon -- and every
                    # press of that key then crash-looped it through systemd.
                    keys = None
                    if isinstance(entry, str):  # legacy format, pre-command-support
                        keys = entry
                    elif isinstance(entry, dict) and entry.get("type") != "command":
                        keys = entry.get("value")
                    if keys is not None:
                        if not isinstance(keys, str) or not keys.split():
                            print(f"{gkey}: macro has no keys -- ignored", flush=True)
                            continue
                        try:
                            subprocess.run(["ydotool", "key"] + keys.split(), timeout=30)
                        except (OSError, subprocess.SubprocessError) as e:
                            print(f"{gkey}: ydotool failed: {e}", flush=True)
                        continue
                    if not isinstance(entry, dict):
                        continue
                    if entry.get("type") == "command":
                        cmd = entry.get("value")
                        if not isinstance(cmd, str) or not cmd.strip():
                            print(f"{gkey}: command macro is empty -- ignored", flush=True)
                            continue
                        try:
                            running.append(launch_command(cmd))
                        except OSError as e:
                            print(f"{gkey}: could not start command: {e}", flush=True)

        # Pick up a GUI-initiated profile switch too -- the file's
        # mtime only moves when something (us, or the GUI) actually
        # writes it, so this is cheap to check every ~0.2s.
        mtime = profile_mtime()
        if mtime is None:
            continue
        if mtime != last_mtime:
            try:
                external = pf.read_text().strip()
            except Exception:
                external = None
            if external in M_LEDS and external != active_profile:
                adopt_profile(external)
            else:
                last_mtime = mtime  # not a valid/new profile -- don't keep re-checking the same write


if __name__ == "__main__":
    main()
