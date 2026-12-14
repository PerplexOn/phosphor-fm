# Phosphor FM

A **video synthesizer** for the **M-VAVE FM-1**. It makes no sound of its own: it makes pictures. It is inspired by
the analog video synthesizers of the 1970s, above all the Rutt-Etra scan processor, which bent a television's scan
lines into glowing, flowing shapes. Here the picture is drawn by a simulated electron beam on a glowing phosphor
tube, like an oscilloscope, a vector monitor or a Rutt-Etra. Four oscillators steer the
beam, the scan decides how it sweeps, a field bends and lights its lines, copies and feedback multiply it, and the
tube gives the light its colour, its afterglow, its sag and its burn-in. It is played with the FM-1's keys and
knobs like an instrument, and moved by audio coming in over USB: the sound you play into it stays sound, the
FM-1 turns it into light. The FM-1 draws the beam itself on its 240 × 240 screen (120 × 120,
doubled, with scanlines) and streams the beam engine's state to the **HD output** page, which draws the same beam
in WebGL2 at full resolution, and can **record everything as an MP4 video** (REC): the device that shows the page becomes the video out. The FM-1 itself sends no video signal: connect the monitor or projector to that device.

Built on [PlayLoop FM](https://github.com/PerplexOn/playloop-fm), and through it on
[Felucca](https://github.com/hugelton/Felucca) / [felucca-bsp](https://github.com/hugelton/felucca-bsp)
(Leo Kuroshita, Hügelton Instruments). The USB audio interface input is ported from
[murmur](https://github.com/substatica/murmur-fm1) (substatica), which took it from JIANT FM (Juan Ignacio Antonucci).
License: GPL-3.0-only.

**Status:** 0.3.6, the beam engine; tested on the FM-1.

> **Warning: flashing light.** STROBE (and to a lesser degree TEAR and INVERT) flashes the whole picture, about
> four times a second, faster with a MIDI clock. This can trigger seizures in people with photosensitive epilepsy.
> Tell the audience before you use it, and keep it off when you do not know who is watching. The HD page shows the
> same flashes, on a projector far bigger.

## Intro

On power-on the tube comes on (dot, line, screen), its bezel is traced, a beam writes a Lissajous figure and the
PHOSPHOR FM wordmark drops in, about 4.5 s; any key skips to the switch-off. `app/pf_splash.c`. The logo is
`assets/hub-image.png` (240 px, for the hub) and `assets/logo-960.png`, drawn by `tools/logo.py` in the firmware's
own caps font.

## Signal path

```
X, Y oscillators (shape, ratio, drift, FM from MOD)   Z oscillator: the beam's brightness (gate, duty)
  -> scan: VECTOR (X and Y draw the figure), RASTER (lines, bent by the field), POLAR (a spiral of rings), GRID
  -> field (LINES, RINGS, SPOKES, CHECKER): bends the lines (BEND) and lights them (LIGHT)
  -> copies: symmetry, mirror, echoes (older, dimmer); space: tilt, turn X/Y, depth, size
  -> yoke: the beam lags and rings behind the path; sag: a heavy picture shrinks it
  -> phosphor: a flash, an afterglow (PERSIST), burn-in; fed back on itself (zoom, turn, shift) into tunnels
  -> tube: P31 green, P7 blue flash and yellow afterglow, P4 white, P22 colour (misconvergence); the glass
```

Every point of the path is the same time for the beam: where it is slow the line is bright, where it is fast it
is a thread. Where the path crowds, a long afterglow or the feedback pile the light up, the engine gives each
point less, and an auto exposure keeps the brightest tenth of the picture below white, so the details stay.
Oscillator shapes: SINE, TRIANGLE, SAW, SQUARE, AUDIO (the input's waveform: a real oscilloscope).

## Controls

| Control | Function |
| --- | --- |
| Black keys 1–8 | Page: OSC X, OSC Y, OSC Z, MOD, SCAN, SHAPE, FEEDBACK, TUBE |
| OCT− / OCT+ | Previous / next page |
| KNOB 1–4 | The page's first four parameters |
| FX + KNOB 1–4 | The page's next four (SCAN, SHAPE, FEEDBACK, TUBE) |
| ALGORITHM | OSC X/Y/Z, MOD: shape · SCAN: mode · SHAPE: mirror · TUBE: phosphor |
| PRESETS | SCAN: field geometry |
| SELECT | Speed (all motion; with MIDI clock relative to 120 BPM) |
| White keys 1–8 | Scenes: LISSAJOUS, RUTT-ETRA, MANDALA, TUNNEL, HALFTONE, DEGAUSS, VORTEX, SCOPE (the knobs glide there) |
| SAVE + white key 1–8 | Store the current patch into that scene, kept in flash over a power-off (shown as PATCH n) |
| SAVE + HOME, twice within 3 s | All eight factory scenes back |
| White keys 9–16 (held) | SLAM, WARP, INVERT, SCRAMBLE, DEGAUSS, TEAR, STROBE, BLACKOUT (see below) |
| REC | Dice: a random patch (busier patches get less gain, so they glow instead of burning out) |
| PLAY | Run / hold the motion |
| ARP | Input: COMPUTER ↔ INTERFACE |
| GLO | Overlay on/off |
| HOME, tap | Test readout: drawing time of a picture, audio interrupt load |
| HOME, hold | Legend: pages, scenes and hold keys, the current ones highlighted |
| MASTER | Monitor level of the input |
| OCT− + OCT+ 5 s | Update mode |

| Page | KNOB 1–4 | FX + KNOB 1–4 |
| --- | --- | --- |
| OSC X / OSC Y | RATIO, DRIFT, FM, LEVEL | |
| OSC Z | RATIO, DRIFT, DUTY, GATE | |
| MOD | RATIO, DRIFT, DEPTH | |
| SCAN | LINES, BEND, LIGHT, FREQ | SPEED, WARP |
| SHAPE | SYMMETRY, ECHOES, ECHO TIME, SIZE | TILT, TURN X, TURN Y, DEPTH |
| FEEDBACK | AMOUNT, ZOOM, TURN, SHIFT X | SHIFT Y |
| TUBE | PERSIST, FOCUS, GAIN, YOKE | SAG, BURN, GLASS, REACT |

**REACT** moves the picture with the input: the level bends the field harder, the highs widen the beam and pull
the P22 guns apart, a kick punches the size, the feedback zoom and the sag.

## MIDI (from the computer)

- Clock: its tempo drives all motion (120 BPM = 1×).
- Notes 36–43: scenes 1–8.
- CC 20–70: the 51 values of the patch, in the order of `PF_PARAMS` in `app/pf_synth.h` (X: shape, ratio, drift,
  FM, level; Y the same; Z: shape, ratio, drift, duty, gate; MOD: shape, ratio, drift, depth; scan mode, lines,
  bend, light, geometry, field freq, speed, warp; symmetry, mirror, echoes, echo time; tilt, turn X, turn Y, depth,
  size; feedback amount, zoom, turn, shift X, shift Y; phosphor, persist, focus, gain, yoke, sag, burn, glass,
  speed, react).

## HD output

The output page is `docs/index.html` in this repository, published with GitHub Pages
(Settings > Pages > Deploy from a branch > `main` / `/docs`) at **https://perplexon.github.io/phosphor-fm/**. (The
same page is also [fm1-mirror's `phosphor.html`](https://github.com/PerplexOn/fm1-mirror); its `index.html` switches
there.) A short manual is built in (MANUAL, or key M). Open it in Chrome/Edge or, on iPad, in the MIDIWeb Browser app. Controls: SQUARE (the FM-1's square tube or the whole
screen), CRT (the FM-1's scanlines), REC (records the picture as an MP4 video), FULL; on a Mac the keys S, C, R, F,
H (hide). SCENES (key N, firmware 1.1 and later) reads the eight scenes from the FM-1: save one as a file, play a
file, store a file in one of the eight places, back up or restore all eight. Scene files are plain JSON; the values
travel exact. Without an FM-1 it plays the eight scenes in turn. The page uses the firmware's own block capitals and
glows in the phosphor of the tube on show.

Recording takes only the picture, never the controls: H.264 in an MP4 at about 0.065 bit a pixel (~8 Mbit/s,
~60 MB a minute at 1080p60), through WebCodecs and [mp4-muxer](https://github.com/Vanilagy/mp4-muxer) (loaded from
jsDelivr when a recording starts) in Chrome, Edge, Safari 16.4+ and iPadOS; elsewhere the browser's MediaRecorder
(MP4 where it can, else WebM). On iPad the file goes to the share sheet (Save Video), on desktop Chrome and Edge a save dialog opens when you press REC (you pick the folder and name), elsewhere the file goes to downloads. The build checks its decoder against the firmware's encoder
(`node docs/test-params.mjs host/viewer-data`). The page says hello once a second; the FM-1 then
sends the beam engine's state every logical frame (62.5 a second, ~190 bytes: `F0 7D 'F' 'S' 32 02 …`, see
`app/pf_synth.h`). The page's beam engine follows `app/pf_synth.c` line by line; change both together and raise
`PF_PACK_VERSION`. `docs/beam.html` is the same engine with its own controls, for patching without an FM-1.
Old pixel viewers still get the screen in pfkellogg's row format (slowly).

## Building

Every push builds in GitHub Actions (artifact **phosphor-fm-firmware**: `phosphor.fwsc`, `phosphor-diag.fwsc`),
after the host tests. Locally: `host/build.sh` and `host/sim t_all.txt out` (screenshots in `host/out`), and
`./build.sh` with `JIELI_TOOLCHAIN` and `AC79_SDK` set.

Install with Felucca's `tools/fm1_install.py`: `python3 fm1_install.py phosphor.fwsc`.

## Releases

Signed releases are built by GitHub Actions from this repository (push a tag such as `v1.0.0`, or run the
**Release** workflow by hand) and are meant for [The Firmware Hub](https://thefirmwarehub.com/), where they install
in one click from Chrome or Edge over USB. What changed in each version: [CHANGELOG.md](CHANGELOG.md). The package
identity carries the version (1.0.0 = `FM-1_97110000`), so players update in place. `fmhub.json` is the hub's card
(text, picture `assets/hub-image.png`, colour).

## Storage

The eight scenes live in one record in flash sector 15 of the FM-1 firmware data area (0xF3000); if a PlayLoop song is listed there, the next free sector down (14 … 8) is used. PlayLoop FM keeps
its songs in the same area and lists them in an index; Phosphor FM never touches a sector a song is listed in. If
all eight (15 … 8) are taken it writes nothing and shows NO FREE SECTOR. A save stops the sound for about 50 ms (the flash erase).

## On-screen overlay

The overlay stays out of the picture until a control is touched, and is drawn on the picture dimmed to a quarter.

- **Knob map** (a page key, OCT−/+, a knob, FX, ALGORITHM or PRESETS): the page name, then four columns that stand
  where K1–K4 stand, each with its label and value bar (bipolar values from the middle, small whole-number ranges
  as steps). The column being turned is highlighted; its full name and value show top right.
- **Control tags**: FX, ALGO and PRE appear as outlined tags where that control does something on this page, and
  filled while it is held or turned. Holding FX shows the second four knobs.
- **Messages** (scenes, hold keys, saving) use one line at the bottom.
- **Legend**: hold HOME.
- GLO turns the overlay off (the legend still works).

## Performance keys

Held, white keys 9–16. A *beat* is a kick from the input, else a quarter note of the MIDI clock, else every 0.5 s.
They only bend the patch the engine receives, so the HD viewer shows them as well.

| Key | Effect |
| --- | --- |
| 9 SLAM | A hit: size, light, beam width and a feedback zoom jump, then die away in ~0.3 s; again on every beat while held |
| 10 WARP | Feedback zoom and spin build up over ~2 s; let go and the picture snaps back |
| 11 INVERT | The picture inverted |
| 12 SCRAMBLE | New X/Y ratios on every beat: the figure re-knots in time |
| 13 DEGAUSS | The degaussing coil: colours swim and settle |
| 14 TEAR | Lost sync: every 60–200 ms the frame jumps sideways, tilts and bends, the yoke rings, colours slip |
| 15 STROBE | A full-glass flash on every beat (eighths with a clock, else 4 a second), dark in between. **Flashing light: see the warning at the top** |
| 16 BLACKOUT | Beam and glass dark; the glass is empty when you let go |

