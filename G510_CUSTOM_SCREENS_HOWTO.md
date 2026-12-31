# Custom Screens — How to Use It

The **LCD Screens** page of the app lets you build your own little dashboards
for the L2-L5 buttons on the keyboard, or pick a ready-made face. Here's the whole thing, short version.

## The basics

1. **Pick a screen** — click L1, L2, L3, L4, or L5 at the top.
   - **L1 is a live preview, not editable.** It's the built-in clock —
     pressing the physical L1 button on the keyboard cycles it between
     the clock and the CPU/RAM/VRAM/TEMP stats screen, same as it
     always has. This page just mirrors whichever of those two is
     currently showing so you can see it without reaching for the
     keyboard; the Add/Import controls are disabled here (hover them
     for a tooltip explaining why) since there's nothing to edit.
   - **L2-L5 are yours.** Add whatever you want to these. An empty
     screen just shows blank — nothing to clear out first.

2. **Add a sensor** — pick one (CPU %, RAM, GPU temp, whatever) from
   the first dropdown, pick **Number** (just shows the value) or
   **Bar** (shows a bar + the value), click **Add**. It shows up on
   the preview above.

3. **Add text** — click **Add Text...**, type whatever you want (a
   label, a name, anything static), and it lands on the preview like
   any other element. Up to 4 text fields per screen.

4. **Move it** — click and drag it around on the preview, right where
   you see it. Wherever you drop it is where it'll show up on the real
   keyboard screen.

5. **Put an image on it** — click **Import Image...**, pick a picture
   from your computer, and it gets shrunk down and converted
   automatically to fit the tiny black-and-white screen. Drag it around
   like anything else.

6. **Resize a bar or an image** — hover your mouse near a bar's right
   end, or an image's bottom-right corner, and a little blue square
   appears. Drag that to make it bigger or smaller.

7. **Resize a number or a text field** — these are just text, and the
   screen's tiny built-in fonts don't stretch smoothly, so there's no
   drag handle. Instead, pick a size (Small/Medium/Large/Huge) from
   the **Text Size** dropdown before adding one, or click the size
   button (e.g. "Small") next to an existing one in the list on the
   right to cycle through the sizes.

8. **Remove something** — click the ✕ next to it in the list on the
   right.

That's it. **Nothing needs a Save button** — every change (move,
resize, add, remove) saves itself instantly.

## Ready-made faces

Each of L2-L5 also has built-in faces (clocks, needles, graphs, a cassette, an
Airbus cockpit; [pictures in the README](README.md#every-screen-in-pictures)).

- **In the app:** pick the key, then the face in the list beside the keys, then
  **Show on keyboard**.
- **On the keyboard:** press the same L key again for its next face. After the
  last one your own screen comes back.

A face can't be edited, and picking one leaves your own screen as it is: choose
**My own screen** in the same list to go on editing.

![A ready-made face picked for L4](docs/screenshots/g510s-control-faces.png)

## Things worth knowing

- **The screen is tiny** — 160×43 pixels, same as the real LCD. If you
  cram too much in, rows will overlap or run off the bottom. The
  preview shows you exactly what the real keyboard will show, so if it
  looks wrong in the app, it'll look wrong on the keyboard too — space
  things out.
- **Each kind of element has its own cap per screen**: 8 sensors, 2
  images, 4 text fields — not one shared total, so e.g. a screen can
  have 8 sensors AND 2 images AND 4 text fields at once. The app will
  tell you if you hit any of these limits.
- **"Bar" isn't available for every sensor** — only ones with an
  honest 0-100% or a sensible temperature range (the app will tell you
  if you pick one that can't; it just shows as a number instead).
- **The blue resize handle only shows up when you're near a bar or a
  resizable image.** It used to always show on every bar at once,
  which looked cluttered and confusing — now it only appears when
  you're actually about to use it.
- **Sensor picker shows what each one means** — the description under
  the dropdown updates as you change the selection, so you don't have
  to guess what "GPU Hotspot Temp" or "Max Temp Seen" actually is.

- **Fan speeds (optional)** — if you run the FanPilot fan-control
  app, the sensor dropdown gets extra **"FanPilot: …"** entries at the
  end: fan speeds, fan duty % and nicely named temperatures. Use them
  like any other sensor. They show N/A while FanPilot isn't running.
  Details: [docs/FANPILOT_SENSORS.md](docs/FANPILOT_SENSORS.md).

## Bringing it to the real keyboard

Click **Show on keyboard**, or press the matching L key on the keyboard (again,
if it shows one of its faces). If the keyboard doesn't show your latest changes,
click **Check & Fix Problems** on the Keyboard page.
