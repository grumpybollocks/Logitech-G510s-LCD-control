# Branch map

This repo holds one app, for one keyboard: the Logitech G510s (LCD/
backlight/G-keys). Keeping this file up to date is the whole point of
it -- if a branch's purpose changes, update its entry here in the same
commit.

See [`READY_FOR_ANYONE.md`](READY_FOR_ANYONE.md) for what makes the
app actually installable by someone other than us -- what's already
solid, what's still a known gap.

## Formerly a two-keyboard repo

Until 2026-09-17 this repo also held a separate app for the Logitech
G910 Orion Spectrum (per-key RGB/macros), developed alongside the
G510s app for a while. That app's source, docs, install script,
packaging, and service unit have been removed from `main` as of
2026-09-17 -- confirmed content-for-content (every shared file, at
every matching tag, not just by commit log) that the app's own
standalone public repo, [grumpybollocks/g910-control](https://github.com/grumpybollocks/g910-control),
already has everything from here and more. `main` is now exclusively
about the G510s.

The old `g910` and `g910-canvas` branches, the short-lived empty
`g510s` branch, and every `g910-*` tag (`g910-v1.0`-`v1.4`,
`g910-gui-v1`, `g910-skeleton-v1-buttongrid`) were fully superseded by
that same verification and have since been deleted from this repo too
(2026-09-17). A full `--mirror` backup of this repo's pre-cleanup state
was taken first, so none of it is actually unrecoverable even though
it's gone from GitHub now.

## Active branches

- **`main`** -- the G510s app: LCD stats display, backlight, G-key
  macros. Tagged `v1.0`.
- **`g510s-dev`** -- active development, driven from the machine with
  the actual G510s hardware attached (this app can only be tested for
  real from there). This is the canonical branch for ongoing work;
  merges back into `main` when a feature is done and physically
  confirmed on the real keyboard -- nothing gets tagged or merged
  before that, standing rule, not a delay.
- **`perf/on-demand-capture-sensor-lookup`** (2026-11-02) -- system-impact
  audit fixes: audio capture and `playerctl` only while the visible
  screen needs them, capture restart 30 s -> 300 s, sensors looked up
  by driver name instead of hwmonN/cardN numbers, no per-frame log flood
  when the LCD is unplugged, plus `tests/run-tests.sh`. Opened as a
  draft PR; merges into `main` after the physical check on the real
  keyboard (see G510_README.md, Current Status).
- **`feat/media-key-fallback`** (2026-11-30) -- media Next/Previous
  stopped working for YouTube Music in Brave after the Plasma 6.8.2
  update (KDE drops them). `g510_media_fallback.py` sends the skip
  itself when KDE doesn't. Merged as PR #21; since PR #22 it runs inside
  the macro service instead of its own. See G510_README.md, Media Keys Fix #5.
- **`docs/plan-doctor`** (2026-11-30) -- the app's Repair button
  (`g510_doctor.py`) + a notify-only check after every package update
  (`g510-doctor.path`). PR #22; plan in docs/PLAN_DOCTOR.md.

- **`feat/new-interface`** (2026-11-29) -- new look for the app, matching
  the sibling G910 app: header with Keyboard / LCD Screens buttons and
  status chips, cards for backlight, macros and services, a list of
  the macros in the current profile, a colour picker, and a clear
  message when Apply is clicked with the keyboard unplugged. Tested
  with the project tests and offscreen only; the screenshots in the
  README were rendered without a keyboard attached. Opened as a draft
  PR; merges into `main` after the physical check on the real keyboard.

## Historical / frozen branches (kept for reference, not deleted)

- **`legacy-yad-backlight-script`** -- the original yad/bash backlight
  script for the G510s, frozen as a standalone reference. Superseded
  by the app's own Backlight tab.

## Tags

- `v1.0` -- G510s v1.0 (LCD stats, backlight, G-key macros), the
  tagged/confirmed baseline on `main`.
- `pre-canvas-checkpoint` -- snapshot right before the Backlight +
  G-Keys canvas rearchitecture began, includes the v1.1 Custom Screens
  (AIDA64-style sensor dashboard for L2-L5) work.
- `g510-canvas-v1` / `g510-canvas-v2` / `g510-canvas-v3` -- checkpoints
  through the canvas rearchitecture: the macro-assigned key indicator
  and a full solo self-audit (v1), hover cursor feedback and
  contextual hint text (v2), and a real fix for M1/M2/M3 clicks
  reverting after ~500ms (v3).
