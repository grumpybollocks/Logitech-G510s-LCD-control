# PLAN - G510 doctor (one-click / automatic check + fix after updates) - 2026-11-30

Goal (Alex, 2026-11-30): "make a plan so theres a seamless way to fix them"
= when a system update (or anything else) breaks part of the G510 setup, finding the cause and the fix
should take one click, not a debugging session.

## Why this is needed (measured history, not guessed)
Every past break took a long debug session, and most had been seen before:
| Break | Seen | Real cause | Source |
| --- | --- | --- | --- |
| Next/Previous dead, Play/Pause fine | 2x | KDE routes to a broken browser-integration player | G510_README.md Media Keys Fix #4, #5 |
| Play/Pause dead | 1x | worn key, hwdb remap missing | Media Keys Fix #1 |
| Brave media keys confused | 1x | extension media control back on | Media Keys Fix #2 |
| LCD dead with headset jack unplugged | 1x | USB ID c22d vs c22e | memory g510_jack_usb_id_2026-11-10; run-tests udev check |
| LCD RAM leak 1 GB/h | 1x | FreeType | memory project_g510_lcd_freetype_leak; g510-watch timer |
| keys/LCD dead after a kernel change | risk | hid_lg_g15 blacklisted/missing | Media Keys Fix #3 |
| old pacman package shadows the install | 1x | g510-lcd 1.1-1 still installed | memory project_g510_bugcheck_2026-11-14 |

Today's trigger: Plasma 6.7.5 -> 6.8.2 (pacman.log 2026-11-30 17:09) broke Next/Previous within the hour.

## Inputs (measured 2026-11-30)
- Services: g510-lcd-stats, g510-lcd-buttons, g510-macro-daemon, g510-media-fallback all `active`.
- Existing watch: scripts/g510-watch.sh + g510-watch.timer (every 5 min) = memory only, no function checks.
- install.sh already prints 17 `[ok]/[warn]` checks (reuse their wording/logic).
- `notify-send` present; /etc/pacman.d/hooks exists (2 hooks).

## Design (bricks, each with its own test + on/off switch)
1. **`scripts/g510-doctor.sh` (read-only by default).** One line per check: `[ok]`, `[FIX]` (auto-fixable at user
   level), `[ROOT]` (prints the exact command for Alex's terminal) or `[INFO]`. Checks:
   keyboard present (c22d/c22e) - hid_lg_g15 loaded + not blacklisted - user in `input` - udev rule loaded
   (`udevadm cat`, not grep) - hwdb Stop->PlayPause remap active - /dev/g510-lcd node - 4 services active +
   restart counts - ydotool daemon - media path: players, CanGoNext per player, fallback service active -
   leftover old pacman package / stray units - g510-watch memory flat.
2. **`g510-doctor --fix`**: applies only user-level `[FIX]` items (restart a service, re-render a unit from the repo,
   re-enable the fallback). Never root, never Brave settings. Prints what it changed.
3. **Desktop launcher "G510 LCD - Doctor"** (the installer writes it like the other 5): runs `--fix`, shows the report.
4. **After-update trigger (no root):** at login and on the existing 5-min timer, compare `pacman -Q` for watched
   packages (plasma-workspace, kglobalacceld, plasma-browser-integration, linux*, libg15*, python-evdev,
   ydotool, brave-browser) with the last seen list; on a change -> run the doctor once; notify-send ONLY if something
   is not `[ok]`, one notification per distinct problem (lesson from the g510-watch spam bug, memory
   g510_watch_notification_spam_2026-10-25).
5. **Docs:** README "Something broke?" = run the Doctor first; each check names its Media Keys Fix / section.
   Rule added: every new break gets a doctor check in the same PR as its fix.

## Order
| # | Step | Why | Gate (can FAIL) | Fallback | ETA |
| --- | --- | --- | --- | --- | --- |
| 1 | doctor checks, read-only, on a branch | core value; biggest risk = false alarms | real run on Tria = all `[ok]` today; fake-command tests: each check FAILs on its bad input (unplugged, CanGoNext=false + fallback off, failed service, blacklist present) | drop a check that can't be made reliable | 1.5 h |
| 2 | `--fix` for user-level items | one click | test: stopped fake service -> restarted; `[ROOT]` items are never executed (test) | report-only | 45 min |
| 3 | launcher + installer + PKGBUILD | seamless entry point | installer render test; `desktop-file-validate` passes | manual command in README | 30 min |
| 4 | after-update trigger + notification de-dup | automatic | fake package-list change -> exactly 1 run, 1 notification; no change -> 0 | launcher only (manual) | 1 h |
| 5 | docs + run-tests.sh + draft PR + review of my own diff | handover | `tests/run-tests.sh` ALL PASSED; review: no blocker | - | 30 min |

Total ~4.5 h of work, light on the machine (shell + python; no builds beyond the existing test compile).

## Unknowns
| # | Question | How resolved |
| --- | --- | --- |
| 1 | A root pacman hook too (fires right after the update, before login)? | ASK - recommended: NO; the user-level login/timer check needs no root |
| 2 | After an update: notify only, or also auto-run `--fix`? | ASK - recommended: auto-fix user-level items + one notification saying what was done |
| 3 | Can the doctor tell which player KDE targets on 6.8? | measure in step 1; if not reliable -> list all players + CanGoNext |

## Risks (most likely first)
1. False alarms -> notification fatigue. Retired by: step-1 gate = all `[ok]` on today's healthy Tria; de-dup.
2. A check needs root to read (udev/hwdb). Retired by: readable sources (`udevadm cat`, `/sys`, `lsmod`); else `[INFO]`.
3. A future break no check covers. Retired by: the rule in Design 5.

## Stop-and-ask points
Before step 1: answers to Unknowns 1-2. Before merging: Alex's one real click on the Doctor launcher.

## Answers + changes while building (2026-11-30)
- Unknown 2: Alex chose **notify only** after updates. The launcher still fixes (user level) when clicked.
- Unknown 1: Alex asked for the most efficient trigger. Measured: /var/lib/pacman/local is readable by
  every user and its mtime changed at 17:09:48, the minute of the Plasma update. So a user **systemd .path unit**
  (PathChanged) fires instantly after every pacman run: no root, no polling, as fast as a root hook.
  Plus one run at login for updates made while logged out. No pacman hook.
- ETA: 4.5 h was padded; the real build time was under 1 h (light scripting, no heavy compute).
- Changed from the plan: the doctor is Python (`src/g510_doctor.py`) + a small `scripts/doctor.sh` launcher
  wrapper, not a shell script, so every check can be tested with fakes (`tests/test_doctor.py`, 31 checks).
- Unknown 3: the doctor does not try to guess which player KDE targets; it lists players + whether each
  can skip (INFO). The media fallback service being up is what matters, and that IS checked.
- Gate step 1 measured: real run on Tria = 12 OK, 1 INFO (no player open), 0 problems, exit 0.
- Stop point moved: the launcher only exists after an install, so (same as PR #21, which Alex asked to
  "merge it and install") it is merged + installed first and Alex's launcher click is the final check.
  Undo: `systemctl --user disable --now g510-doctor.path g510-doctor.service` + revert the merge.

## Change 2 (Alex, 2026-11-30): "part of the main app, a button ... very lightweight, no useless code, we dont hog the system while idle"
Measured idle cost before the change (6.3 days uptime): lcd-stats 3 MB / 176 s CPU, buttons 1 MB / 0 s,
macro daemon 8 MB / 41 s, **media fallback 23 MB + 3 MB dbus-monitor** / 0 s (its own Python process).
- Repair button in the app toolbar (every tab); the doctor is imported only on click, runs in a QThread.
- Separate Desktop launcher + scripts/doctor.sh + the package's g510-lcd-doctor command: removed
  (the installer deletes a launcher an earlier run made). CLI `--fix` removed (the button is the fixer).
- Media fallback moved into the macro daemon (2 guarded threads): one process and ~20 MB less; the
  installer retires the stand-alone units before restarting the daemon (no double skip). Doctor
  checks it via the daemon's dbus-monitor child; Repair restarts the macro service if it's missing.
- Kept: after-update `.path` unit (0 processes while idle) + one oneshot run at login.
- Not changed (measured, negligible): the macro daemon's 0.2 s profile-file poll = 41 s CPU in 6 days.
