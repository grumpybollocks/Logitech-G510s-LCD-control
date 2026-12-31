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

## How changes reach `main`

`main` is the only long-lived branch. Every change gets a short branch and a
pull request, passes `tests/run-tests.sh`, and is merged. The full list, with
the reasons, is under
[merged pull requests](https://github.com/grumpybollocks/Logitech-G510s-LCD-control/pulls?q=is%3Apr+is%3Amerged);
the milestones:

| Date (2026) | Pull request | What it brought |
| --- | --- | --- |
| 21 Sep | #1 | a memory leak of about 1 GB an hour stopped, with a test that catches it |
| 2 Nov | #4 | sound and song lookups only while the screen on the LCD needs them |
| 10 Nov | #5, #6, #7, #10 | works with the headset unplugged; Intel, NVIDIA and other boards; full audit; Ubuntu/Debian installer |
| 14 Nov | #14, #15 | FanPilot sensors; 22 fixes across the app |
| 30 Nov | #21, #22, #23 | media keys that KDE drops; the new look and **Check & Fix Problems**; polish |
| 30 Dec | #24, #25, #26 | eleven ready-made faces for L2-L5, two of them Airbus; the open November drafts |
| 31 Dec | #27 | the Airbus cockpit shows RAM, VRAM and download speed |

Branches still visible on GitHub beside `main` belong to pull requests that are
merged or were closed. This repo has no release tags yet: names such as `v1.0`
or `g510-canvas-v1` in older notes come from the repo before 2026-09-20, whose
history was not carried over.
