# Phosphor FM

An analog-style video synthesizer for the **M-VAVE FM-1**: three oscillators, a mixer, a colorizer and a video
feedback loop, played with the FM-1's keys and knobs and moved by audio coming in over USB. The FM-1 renders the
picture itself on its 240 × 240 screen (the LO-FI picture: 120 × 120, doubled) and streams its synth state to the
**HD output** page, which renders the same signal path in WebGL at full resolution: an iPad on a USB-C hub with
HDMI, or a Mac, becomes the video out.

Built on [Quantum FM](https://github.com/PerplexOn/quantum-fm), [Tapform FM](https://github.com/PerplexOn/tapform-fm)
and [PlayLoop FM](https://github.com/PerplexOn/playloop-fm), and through them on
[Felucca](https://github.com/hugelton/Felucca) / [felucca-bsp](https://github.com/hugelton/felucca-bsp)
(Leo Kuroshita, Hügelton Instruments). The USB audio interface input is ported from
[murmur](https://github.com/substatica/murmur-fm1) (substatica), which took it from JIANT FM (Juan Ignacio Antonucci).
License: GPL-3.0-only.

**Status:** 0.1, not yet tested on hardware.

## Intro

On power-on the tube comes on (dot, line, screen), its bezel is traced, a beam writes a Lissajous figure and the
PHOSPHOR FM wordmark drops in, about 4.5 s; any key skips to the switch-off. `app/pf_splash.c`. The logo is
`assets/hub-image.png` (240 px, for the hub) and `assets/logo-960.png`, drawn by `tools/logo.py` in the firmware's
own caps font.

## Signal path

```
space (symmetry, scale, warp)
  -> OSC C  (its phase pushed by the last picture's brightness: the loop)
  -> OSC B  (pushed by C) -> OSC A (pushed by B)
  -> mixer (ADD, MULTIPLY, DIFFERENCE, MAX) -> contrast, posterize -> colorizer (cosine palette)
  -> keyed over the feedback (the last picture zoomed, rotated, shifted, hue-turned, decaying)
```

Oscillator shapes: SINE, TRIANGLE, SAW, SQUARE (WIDTH skews them / sets the pulse width).
Geometry: LINES, RINGS, SPOKES, CHECKER.

## Controls

| Control | Function |
| --- | --- |
| Black keys 1–6 | Page: OSC A, OSC B, OSC C, COLOUR, FEEDBACK, SPACE |
| OCT− / OCT+ | Previous / next page |
| KNOB 1–4 | The page's first four parameters |
| FX + KNOB 1–4 | The page's next four |
| ALGORITHM | OSC: shape · COLOUR: mixer · FEEDBACK: mode (MAX, ADD, MIX) · SPACE: symmetry |
| PRESETS | OSC: geometry · COLOUR: posterize |
| SELECT | Rate (all motion, 0–4×; with MIDI clock relative to 120 BPM) |
| White keys 1–8 | Scenes: BARS, TUNNEL, MOIRE, PLASMA, KALEIDO, BLOOM, RASTER, CHECKER (the knobs glide there) |
| SAVE + white key 1–8 | Store the current picture into that scene, kept in flash over a power-off (shown as PATCH n) |
| SAVE + HOME, twice within 3 s | All eight factory scenes back |
| White keys 9–16 (held) | INVERT, FREEZE, STROBE, PUNCH, KALEIDO, HOLD (endless feedback), CLEAR, BLACKOUT |
| REC | Dice: a random patch |
| PLAY | Run / hold the motion |
| ARP | Input: COMPUTER ↔ INTERFACE |
| GLO | Overlay on/off |
| HOME | Test readout: drawing time of a picture, audio interrupt load |
| MASTER | Monitor level of the input |
| OCT− + OCT+ 5 s | Update mode |

| Page | KNOB 1–4 | FX + KNOB 1–4 |
| --- | --- | --- |
| OSC A/B/C | FREQ, ANGLE, SPEED, MOD | LEVEL, SPIN, WIDTH |
| COLOUR | HUE, SPREAD, SATURATION, CONTRAST | HUE DRIFT, BRIGHTNESS |
| FEEDBACK | AMOUNT, ZOOM, ROTATE, KEY | SHIFT X, SHIFT Y, FB HUE |
| SPACE | SCALE, WARP, WARP SPEED, SCANLINES | REACT |

**REACT** moves the picture with the input: the level pushes OSC A's modulation, the highs turn the hue, a kick
punches the feedback zoom and the brightness.

## MIDI (from the computer)

- Clock: its tempo drives all motion (120 BPM = 1×).
- Notes 36–43: scenes 1–8.
- CC 20–60: every knob, in the order of the tables above (OSC A's seven, B's, C's, COLOUR's six, FEEDBACK's seven,
  SPACE's five, RATE). CC 70–79: the choices (shapes A–C, geometries A–C, mixer, posterize, feedback mode,
  symmetry).

## HD output

The output page is `viewer/index.html` in this repository (the same page is
[fm1-mirror's `phosphor.html`](https://github.com/PerplexOn/fm1-mirror); its `index.html` switches there). Open it
in Chrome/Edge or, on iPad, in the MIDIWeb Browser app. Buttons: FULL, SQUARE (the FM-1's square picture or the
whole screen), CRT (scanlines), LO-FI (the FM-1's own 120-pixel picture, hard edges); on a Mac the keys F, S, C,
L, H. Without an FM-1 it plays a demo. The build checks its decoder against the firmware's encoder
(`node viewer/test-params.mjs host/viewer-data`). The page says hello once a second; the FM-1 then
sends its state every logical frame (62.5 a second, ~100 bytes: `F0 7D 'F' 'S' 32 …`, see `app/pf_synth.h`).
The page's GLSL follows `app/pf_synth.c` line by line; change both together and raise `PF_PACK_VERSION`.
Old pixel viewers still get the screen in pfkellogg's row format (slowly).

## Building

Every push builds in GitHub Actions (artifact **phosphor-fm-firmware**: `phosphor.fwsc`, `phosphor-diag.fwsc`),
after the host tests. Locally: `host/build.sh` and `host/sim t_all.txt out` (screenshots in `host/out`), and
`./build.sh` with `JIELI_TOOLCHAIN` and `AC79_SDK` set.

Install with Felucca's `tools/fm1_install.py`: `python3 fm1_install.py phosphor.fwsc`.

## Storage

The eight scenes live in one record in flash sector 15 of the FM-1 firmware data area (0xF3000). PlayLoop FM keeps
its songs in the same area; if its index lists a song in that sector, Phosphor FM writes nothing and shows
NOT SAVED: PLAYLOOP SONG. A save stops the sound for about 50 ms (the flash erase).

