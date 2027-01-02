# Logitech G510s for Linux

![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)
![Platform: Arch | Ubuntu](https://img.shields.io/badge/platform-Arch%20%7C%20Ubuntu%2FDebian-1793d1.svg)
![Languages: C + Python](https://img.shields.io/badge/code-C%20%2B%20Python%203-informational.svg)

**The LCD screen, RGB backlight and G-key macros of the Logitech G510 /
G510s, properly working on Linux.** Logitech's own software is
Windows-only and everything else out there is old, abandoned or
half-broken, so this talks to the keyboard directly.

![G510s Control: keyboard page, the LCD above it showing the Airbus cockpit](docs/screenshots/g510s-control-keyboard.png)

*Keyboard page: the live LCD (here the Airbus cockpit), the backlight, the macros in the current profile and the background services.*

![G510s Control: LCD Screens page, editing L5 with the live visualizer](docs/screenshots/g510s-control-screens.png)

*LCD Screens page, your own screen: drag things around on the live preview, add
sensors, images, text or a visualizer, and send the screen to the keyboard.*

![G510s Control: LCD Screens page, the Airbus cockpit picked for L4](docs/screenshots/g510s-control-faces.png)

*The same page with a ready-made face: choose the key, choose the face, see it
live, **Show on keyboard**.*

## What you get

- **Live stats on the LCD** — overview, thermometers, the hungriest programs,
  memory and disk, every processor thread: all on L4.
- **Custom screens** — drag sensors, images, text and a visualizer onto
  L2–L5 in a live editor that shows exactly what the LCD will, then
  **Show on keyboard** to switch the real LCD to it straight away.
- **Twenty-four ready-made faces** — clocks, needles, aquariums, a cassette, an
  Airbus cockpit and four small animals behind L2–L5: press the same key again for the next one, or
  pick it in the app. Each key remembers its face.
  [See them all](#every-screen-in-pictures).
- **A little Winamp on your keyboard** — equalizer bars for whatever's
  playing, plus the song title, artist and elapsed time.
- **RGB backlight** colour and brightness, restored on every boot and
  replug.
- **G-key macros** (G1–G18) on three profiles (M1/M2/M3): recorded
  keystrokes or shell commands.
- **Media keys that keep working** — if your desktop drops Next/Previous
  for a player (it happens with YouTube Music in Brave on KDE Plasma 6.8),
  the skip is sent anyway.
- **One-click self-repair** — **Check & Fix Problems** (Background
  services card) checks the whole setup, restarts whatever stopped, and
  tells you exactly what's left. After a system update it checks by
  itself and notifies you only if something broke.
- **One clear window** — the keyboard with its live LCD on top, and
  cards underneath for the backlight, the macros in the current
  profile and the background services. Status chips in the header show
  at a glance whether the keyboard and services are up.
- **Runs as your normal user** as three small background services,
  starts at login, and survives unplugging the keyboard or its headset.

## Every screen, in pictures

Drawn by the same program that drives the keyboard, pixel for pixel (song and
graphs are sample data).

### What each key does

The first press shows the key's screen, as you last left it. Each further press
of the same key moves along the row below, then starts again.

One theme a key: **L1** the captain, **L2** sound and music, **L3** clocks, **L4** data,
**L5** animals.

| Key | Press by press |
| --- | --- |
| **L1** | captain → tour. From any other key, L1 goes straight to the captain. |
| **L2** | mirrored equalizer → two needles → three needles → tape deck → loudspeakers → falling peaks → song in large → cassette → equalizer → your own screen |
| **L3** | big clock → watch → Airbus clock → digital and analog → your own screen |
| **L4** | overview → Airbus cockpit → thermometers → who eats the PC → aquariums → city → stats → your own screen |
| **L5** | hamster wheels → hamster → guard dog → snail → your own screen |

An own screen with nothing on it is passed over.

| Screen | What it shows |
| --- | --- |
| Captain | Picks the screen that matters right now: the guard dog when something is wrong (for two minutes, then a short reminder every ten), a chat waits or a job is done; the snail from ten minutes before a planned job, if you picked that for him; the song that plays; who eats the PC while it works hard; else the Airbus clock. |
| Tour | Every ready-made screen in turn, ten seconds each. |
| Overview | Time and date; CPU and GPU temperature and load; RAM and VRAM. A box turns solid and the line under the clock says why: CPU from 95°, GPU from 105°, RAM from 92 %, VRAM from 95 %, system drive from 92 %. |
| Stats | CPU load and clock speed, RAM, VRAM, CPU temperature with the highest seen. |
| Digital and analog | Digital time and date beside an analog face. |
| Mirrored equalizer | The sound as bars, bass in the middle. |
| Two / three needles | Bass and treble; with three, voice too. |
| Tape deck | Two level bars that mark the loudest moment. |
| Loudspeakers | The cones move with the bass, the small ones with the treble. |
| Falling peaks | Bars with marks that hang, then fall. |
| Big clock | Large time, date and weekday, a seconds bar. |
| Watch | A round watch with hands. |
| Airbus clock | The time in large figures, running past a pointer on a tape. |
| Snail | You pick in the app what his way stands for (**L5**, Snail, the list beside it): your day, the next planned job, or the temperature, load, memory or disk of the PC up to its limit. To a job he counts down, with a party hat in the last hour and a rocket in the last ten minutes. Through the day he crawls and tells the hours left, the week, the days to Saturday and how long the PC is on; then the moon is out at night. |
| Thermometers | CPU, graphics card, its memory, SSD, VRM and chipset, each with a face: glad while cool, crying out at its limit. VRM and chipset need FanPilot. |
| Who eats the PC | The three hungriest programs; every eight seconds it changes between processor and memory. The biggest eater fills its row. |
| Aquariums | RAM, VRAM and disk: the water is what is in use, the figure what is free. |
| City | Every processor thread is a house: the harder it works, the taller it stands; a light blinks on the roof from 90 %. The sky is the processor's weather: sun (at night the moon) while calm, clouds from 30 %, a thunderstorm from 70 %. |
| Airbus cockpit | Altimeters for CPU and GPU temperature, with load bars and arrows for rising or falling; between them both loads, time, RAM, VRAM and system drive. |
| Hamster wheels | CPU, GPU, RAM and VRAM as four small wheels: the fuller it is, the faster its hamster runs; the number turns solid at the limits of the home screen (RAM 92 %, VRAM 95 %). |
| Hamster | Its wheel turns with the graphics card's load; it powers a light bulb, brighter the faster it runs; load, temperature and memory used beside it. The 16 seeds are the card's memory, the eaten ones are in use. Stuffs its cheeks when memory is nearly full, sweats when hot (105°, as on the home screen). |
| Guard dog | Guards the PC: growls when something is hot or full and says what, taking turns with a chat that waits. Otherwise barks when a chat waits for you, brings a bone when a job is done, sits while chats work, else sleeps; a paw for each chat at work; otherwise tells his news in turn: last job, next event, temperatures, free disk space, time on duty. His bowl is as full as the drive has room. |
| Song in large | Title, artist and how far the song is. |
| Cassette | Title and artist; the tape moves from reel to reel with the song. |
| Your own screen | What you built on the app's **LCD Screens** page. |

### Pictures

| Key | | |
| --- | --- | --- |
| **L2** sound and music | <img src="docs/screenshots/lcd-l2-mirrored-equalizer.png" alt="Mirrored equalizer" width="340"><br>Mirrored equalizer | <img src="docs/screenshots/lcd-l2-two-needles.png" alt="Two needles: bass and treble" width="340"><br>Two needles: bass and treble |
|  | <img src="docs/screenshots/lcd-l2-three-needles.png" alt="Three needles: bass, voice, treble" width="340"><br>Three needles: bass, voice, treble | <img src="docs/screenshots/lcd-l2-tape-deck.png" alt="Tape deck: level bars that mark the loudest moment" width="340"><br>Tape deck: level bars that mark the loudest moment |
|  | <img src="docs/screenshots/lcd-l2-loudspeakers.png" alt="Loudspeakers: the cones move with the sound" width="340"><br>Loudspeakers: the cones move with the sound | <img src="docs/screenshots/lcd-l2-falling-peaks.png" alt="Falling peaks" width="340"><br>Falling peaks |
|  | <img src="docs/screenshots/lcd-l5-song.png" alt="Song in large" width="340"><br>Song in large | <img src="docs/screenshots/lcd-l5-cassette.png" alt="Cassette: the tape follows the song" width="340"><br>Cassette: the tape follows the song |
| **L3** clocks | <img src="docs/screenshots/lcd-l3-big-clock.png" alt="Big clock" width="340"><br>Big clock | <img src="docs/screenshots/lcd-l3-watch.png" alt="Watch" width="340"><br>Watch |
|  | <img src="docs/screenshots/lcd-l3-airbus-clock.png" alt="Airbus clock: the time runs past a pointer" width="340"><br>Airbus clock: the time runs past a pointer | <img src="docs/screenshots/lcd-l1-clock.png" alt="Digital and analog" width="340"><br>Digital and analog |
| **L4** data | <img src="docs/screenshots/lcd-l1-home.png" alt="Overview: time, heat, load and memory at a glance" width="340"><br>Overview: time, heat, load and memory at a glance | <img src="docs/screenshots/lcd-l1-home-hot.png" alt="Something needs a look: it turns solid and says so" width="340"><br>Something needs a look: it turns solid and says so |
|  | <img src="docs/screenshots/lcd-airbus-cockpit.png" alt="Airbus cockpit: two altimeters for the heat of CPU and GPU, their load, time, RAM, VRAM and disk" width="340"><br>Airbus cockpit: two altimeters for the heat of CPU and GPU, their load, time, RAM, VRAM and disk | <img src="docs/screenshots/lcd-l4-thermometers.png" alt="Thermometers: six parts and how they feel" width="340"><br>Thermometers: six parts and how they feel |
|  | <img src="docs/screenshots/lcd-l4-eaters.png" alt="Who eats the PC: the hungriest programs" width="340"><br>Who eats the PC: the hungriest programs | <img src="docs/screenshots/lcd-l4-aquariums.png" alt="Aquariums: RAM, VRAM and disk" width="340"><br>Aquariums: RAM, VRAM and disk |
|  | <img src="docs/screenshots/lcd-l4-city.png" alt="City: a house for every processor thread" width="340"><br>City: a house for every processor thread | <img src="docs/screenshots/lcd-l1-stats.png" alt="Stats: load, heat, graphics memory, memory" width="340"><br>Stats: load, heat, graphics memory, memory |
| **L5** animals | <img src="docs/screenshots/lcd-l4-wheels.png" alt="Hamster wheels: CPU, GPU, RAM and VRAM" width="340"><br>Hamster wheels: CPU, GPU, RAM and VRAM | <img src="docs/screenshots/lcd-l4-hamster.png" alt="Hamster: the graphics card and its memory" width="340"><br>Hamster: the graphics card and its memory |
|  | <img src="docs/screenshots/lcd-l4-dog.png" alt="Guard dog: three chats at work, and his news" width="340"><br>Guard dog: three chats at work, and his news | <img src="docs/screenshots/lcd-l3-snail.png" alt="Snail: on his way through your day, or what you pick" width="340"><br>Snail: on his way through your day, or what you pick |

### Feed the dog and the snail

These two show what they are told in `$XDG_RUNTIME_DIR/g510-lcd/status`. Any
program may write that file: plain `key=value` lines, each at most 64
characters, every key optional.

| Key | Meaning |
| --- | --- |
| `chats_working` | how many chats (or jobs) are working |
| `chats_waiting` | how many wait for you: above 0 the dog barks |
| `waiting_name` | which one waits (12 characters are shown) |
| `done_name`, `done_at` | what has just finished, and when (seconds since 1970); the dog hops for two minutes |
| `next_name`, `next_at` | the next event and when it starts, for the snail |

```sh
d="$XDG_RUNTIME_DIR/g510-lcd"; mkdir -p "$d"
printf 'chats_waiting=1\nwaiting_name=my chat\nnext_name=backup\nnext_at=%s\n' "$(date -d 'tomorrow 03:00' +%s)" > "$d/status.new"
mv "$d/status.new" "$d/status"
```

A file older than two minutes counts as missing, so write it again at least that
often.

## Install

```
git clone https://github.com/grumpybollocks/Logitech-G510s-LCD-control.git
cd Logitech-G510s-LCD-control
./install.sh
```

The installer shows what's already installed and what it will add
before touching anything, builds the LCD programs, converts the label
fonts, sets up the udev rules and services, and adds desktop
shortcuts. It asks for your `sudo` password once, and for one
unplug/replug of the keyboard so the new rules take effect. Safe to
re-run any time.

**Check it worked:**

```
systemctl --user status g510-lcd-stats g510-lcd-buttons g510-macro-daemon
```

All three should say `active (running)`. If the LCD stays blank,
unplug and replug the keyboard once.

### Something stopped working?

Open the app and click **Check & Fix Problems** (Keyboard page,
Background services card). It checks the keyboard
on USB, the kernel driver, your `input` group, the udev rule, the LCD
device, the media-key remap, every service and the media keys, restarts
whatever stopped, and lists any step left for you (for example "log out
and back in" or a command to run as root). It never asks for root
itself. Without the app (e.g. over SSH): `python3 src/g510_doctor.py`
prints the same report without changing anything.

<img src="docs/screenshots/g510s-check-and-fix.png" alt="Check & Fix Problems result: every check OK" width="480">

*A healthy result: every check OK, nothing to fix.*

After every package update (pacman on Arch, apt/dpkg on Ubuntu/Debian)
the same check runs by itself and shows **one** desktop notification
only if something broke; the last report is in
`~/.local/state/g510-doctor/last-report.txt`. Nothing of this runs while
idle: systemd watches the package database, and the app loads the check
only when you click.

### What your PC needs

| | |
| --- | --- |
| **Linux** | See [Which Linux](#which-linux) below — Arch and Ubuntu are tested. |
| **Keyboard** | Logitech G510 or G510s, with or without a headset plugged in. |
| **Kernel** | A recent one: the keyboard uses the kernel's own `hid-lg-g15` driver, and colour control needs `/sys/class/leds/g15::kbd_backlight/multi_intensity` (developed on 7.x). |
| **Permissions** | Your user in the `input` group. The installer adds you if needed — log out and back in afterwards. |
| **Audio** | PipeWire (with `pipewire-pulse`) for the visualizer. |
| **Desktop** | Anything (KDE, GNOME, Xfce…): the shortcuts open whatever terminal and file manager you have. |

### Which Linux

| Linux | Status |
| --- | --- |
| **Arch family** — Arch, Manjaro, EndeavourOS, Garuda, CachyOS… | ✅ Tested (daily use). Needs an AUR helper (`yay` or `paru`) — install one first. |
| **Ubuntu 24.04** | ✅ Tested end to end on a fresh install: installer, services, a real macro keystroke, after a reboot. |
| Other **Debian family** — Debian, Mint, Pop!_OS… | Should work (same steps as Ubuntu), not tested yet. |
| **Fedora**, **openSUSE** | The installer tries the same steps with `dnf`/`zypper` — not tested yet. Reports welcome. |

Where a distro doesn't package something, the installer builds it from
the exact release Arch uses, and refuses to if the download's checksum
doesn't match. These go to `/usr/local` and never replace distro files:

- **`libg15` + `libg15render` 1.3.1** (the LCD library) — everywhere except Arch, where they come from the AUR.
- **`ydotool` 1.0.4** — only if the distro's is too old to replay macros
  (Ubuntu 24.04 ships 0.1.8, which can't). It also adds ydotool's user
  service and `/dev/uinput` access when the distro doesn't ship them.

What the installer adds, and why:

| Needed for | Arch package | Ubuntu/Debian package |
| --- | --- | --- |
| the app, image import, reading the G-keys | `python-pyqt5`, `python-pillow`, `python-evdev` | `python3-pyqt5`, `python3-pil`, `python3-evdev` |
| replaying macro keystrokes | `ydotool` | built from source (see above) |
| the LCD's label font | `freetype2` | `libfreetype-dev` |
| song title / artist / time, media-key fallback | `playerctl` | `playerctl` |
| the after-update notification | `libnotify` | `libnotify-bin` |
| the audio visualizer | `libpulse` (`parec`) | `pulseaudio-utils` |
| building the C programs | `base-devel`, `pkgconf` | `build-essential`, `pkg-config`, `libusb-dev`, `cmake` |
| the LCD drawing library | `libg15`, `libg15render` (AUR) | built from source (see above) |

Optional: `zenity` gives the Start shortcut a proper dialog; without it you
get a desktop notification or a small Qt window instead.

## Sensors: what shows up on which hardware

Sensors are found by driver name, so most PCs need no setup. To see
what was picked on yours:

```
src/g510_lcd_stats --sensors
```

| LCD reading | Works on | Otherwise |
| --- | --- | --- |
| CPU temp | AMD (`k10temp`, `zenpower`, older `k8temp`), Intel (`coretemp`), VIA (`via_cputemp`), ARM / Raspberry Pi (`cpu_thermal`); falls back to the `x86_pkg_temp` thermal zone | N/A |
| GPU temp | AMD (`amdgpu`, `radeon`), NVIDIA proprietary driver (via NVML), NVIDIA `nouveau`, Intel Arc (`xe`) | N/A — Intel integrated graphics have no temperature sensor |
| GPU hotspot temp | AMD (`amdgpu`) | N/A |
| GPU VRAM temp | AMD (`amdgpu`), Intel Arc (`xe`) | N/A |
| GPU load, VRAM used | AMD (`amdgpu`), NVIDIA proprietary driver | N/A |
| Motherboard temps (`MB_TEMP1`–`8`) | Gigabyte (`gigabyte_wmi`), ASUS (`asus_wmi_sensors`, `asus-ec-sensors`, older boards `atk0110`), most other boards via their Nuvoton `nct67xx`/`nct66xx`, ITE `it87xx`, Winbond or Fintek (`f71xxx`/`f8xxx`) chip, SMSC/Fujitsu (`sch5627`, `sch5636`); Dell (`dell_smm`), ThinkPad, HP (`hp_wmi_sensors`) | N/A |
| CPU load/clock, RAM, swap, disk, network, uptime, media | every Linux PC | — |

- **Two graphics cards** (e.g. a Ryzen APU plus a real card): the one
  with the most VRAM is used; with several NVIDIA cards, the first.
- **NVIDIA:** its driver has no Linux sensor files, so readings come
  from `libnvidia-ml` (ships with the driver), loaded only when an
  NVIDIA driver is running.
- **Laptops with a switchable GPU:** a sleeping GPU is left asleep and
  shows N/A instead of being woken up.
- **Motherboard sensors missing?** Many boards need their sensor driver
  loaded: run `sudo sensors-detect` (from `lm_sensors`) and load what it
  suggests, often `sudo modprobe nct6775`. Some ITE chips need the
  out-of-tree `it87` driver from the AUR.
- So far only AMD hardware has been checked on a real machine. Intel,
  NVIDIA and the rest are covered by tests against simulated sensor
  trees. Reports from other hardware are welcome — include the
  `--sensors` output.

### Optional: FanPilot sensors (fan speeds and more)

Nothing changes unless you also run [**FanPilot**](https://github.com/grumpybollocks/fanpilot),
a separate fan-control app for Linux (not part of this repo). While it's running, the
**Custom Screens** sensor dropdown also lists everything FanPilot knows, under FanPilot's
own names:

- the **speed (RPM)** of every fan FanPilot controls, and its **duty %**: CPU fan,
  system fans, pump, graphics card fan;
- every temperature it shows (CPU, CPU dies, GPU edge/hotspot/memory, VRM, chipset,
  NVMe, RAM, drives…), named by what it measures instead of `MB_TEMP3`.

They appear as **"FanPilot: …"** at the end of the dropdown and draw on the LCD with a
short label (`CPU`, `VRM`, `CPUF`, `SYS1`, `GPUF`…). Temperatures and duty % can be
bars; RPM is a number.

It works on any PC FanPilot supports (ITE / Nuvoton / Fintek / Winbond boards, AMD and
Intel CPUs, one or more AMD cards, NVIDIA temperatures, NVMe/SATA/RAM sensors). Nothing
in the G510 app is board-specific. FanPilot rewrites `/run/fanpilot/sensors.tsv` once a
second (in RAM, no disk writes) and both the LCD program and the app read that file. If
FanPilot is stopped or not installed, those elements show **N/A** and everything else
works exactly as before. `src/g510_lcd_stats --sensors` lists what FanPilot currently
offers.

**Full reference:** [docs/FANPILOT_SENSORS.md](docs/FANPILOT_SENSORS.md) covers sensor
keys, LCD labels, the file format (any program can feed the LCD the same way), limits
and troubleshooting.

## The audio visualizer

Drop a visualizer onto any of L2–L5 and the LCD becomes a tiny live
equalizer next to the song title, artist and a running `1:23/3:45`.

It doesn't hook into any particular app: it listens to whatever is
coming out of your speakers, like a real VU meter. So it works the same
with Spotify, a YouTube tab, VLC or a game, with nothing to configure.
Make it bigger and it adds more bars rather than fatter ones.

It only listens while a screen with a visualizer is actually on the
LCD; on the stats or clock screen the audio capture and song lookups
stop completely.

## How it works

Three small programs run as systemd `--user` services:

| Service | Does |
| --- | --- |
| `g510-lcd-stats` (C) | draws every LCD screen and sends it to `/dev/g510-lcd` |
| `g510-lcd-buttons` (C) | listens to L1–L5 on `/dev/g510-keys` and switches screens |
| `g510-macro-daemon` (Python) | listens to G1–G18 and M1–M3 and replays macros through `ydotool`; also sends media Next/Previous when the desktop drops them |

Plus `g510-doctor.path`: not a running program — systemd starts the
one-shot check (`src/g510_doctor.py`) only when the package database
changes, and once at login.

The app (`src/g510_app.py`) is the editor: backlight, macros and the
Custom Screens builder. Its previews are rendered by the same C
program that drives the LCD, so they match the real screen pixel for
pixel.

`/dev/g510-lcd` and `/dev/g510-keys` are stable links made by the udev
rule in `udev/`, not device numbers that change between boots. The
keyboard drops off USB and comes back whenever its headset jack is
plugged or unplugged; everything reconnects on its own.

Run the tests with `tests/run-tests.sh` — nothing in them touches your
keyboard or your saved settings.

## Status

- Public, MIT-licensed, in daily use on the developer's own G510s.
- Changes land on `main` through pull requests and are confirmed on
  the real keyboard.
- Not on the AUR yet. A PKGBUILD lives in `packaging/`; it builds from a
  release tag that hasn't been published yet, so for now install with
  `./install.sh`.

## Docs

- [`G510_README.md`](G510_README.md) — the full story: protocol
  details, every bug hit and fixed, fonts, udev rules.
- [`G510_CUSTOM_SCREENS_HOWTO.md`](G510_CUSTOM_SCREENS_HOWTO.md) — how
  to use the Custom Screens editor.
- [`BRANCHES.md`](BRANCHES.md) — how changes reach `main`, and what each one was.

**Looking for the G910?** That app moved to its own repo:
[grumpybollocks/g910-control](https://github.com/grumpybollocks/g910-control).

---

## The cheeky bits

- The LCD can show free space on a second drive like any other sensor —
  fully optional, and it shows "N/A" gracefully if you don't have one.
- This started out sharing a repo with the G910 app before the two
  split; that history still lives in this repo's commit log.
- "wtf are the blue squares for?" is genuine, verbatim user feedback
  that shipped a real UI fix (resize handles now only appear when you
  hover near them) — real usage beats guessing every time.

## License

[MIT](LICENSE).
