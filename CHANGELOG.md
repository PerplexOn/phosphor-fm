# Changelog

Newest first. A release's section is used as its notes (the heading is the version, e.g. `## 1.0.0`).

## 1.1.0

- **Scenes on the HD page:** a new SCENES sheet (key N) reads the eight scenes from the FM-1. Save one as a file,
  play a file right away, store a file in one of the eight places, or back up and restore all eight at once.
  Values travel exact (every bit of each number), over the same USB cable as the picture. Scene files are plain
  JSON and can be shared; a file from another version keeps every value both versions know.
- New SysEx for this (documented in `firmware/phosphor/fm1_mirror.h`); the picture stream is unchanged.
- **Fix:** with YOKE turned all the way down the beam's spring blew up and the picture went black, in every
  scene, until the FM-1 was restarted. The spring now stays stable over the whole range, and a beam that is lost
  anyway snaps back on the next point. The same fix is in the HD page.
- **HD page:** links to The Firmware Hub and GitHub next to the manual; the bar no longer has a CONNECT button
  (connect on the start page).

## 1.0.0

First release. A video synthesizer for the FM-1 (it makes pictures, not sound), inspired by the analog video synthesizers of the 1970s and the Rutt-Etra scan processor: the firmware draws a simulated electron beam on a phosphor tube
and is played with the keys and knobs.

- **Beam engine:** X, Y, Z and MOD oscillators (sine, triangle, saw, square, or the audio coming in), scans
  VECTOR / RASTER / POLAR / GRID, a field that bends and lights the lines, symmetry, mirror and echo copies,
  a yoke that swings like a spring, phosphor flash, afterglow and burn-in, feedback with zoom, turn and shift, and
  the tubes P31, P7, P4 and P22. Exposure is kept in check, so dense pictures do not burn out to white.
- **Eight scenes** (LISSAJOUS, RUTT-ETRA, MANDALA, TUNNEL, HALFTONE, DEGAUSS, VORTEX, SCOPE) that glide into
  each other; SAVE + a white key stores your own, in flash (sector 15, or the next free one when a PlayLoop FM
  song is there).
- **Performance keys** (hold white keys 9 to 16): SLAM, WARP, INVERT, SCRAMBLE, DEGAUSS, TEAR, STROBE, BLACKOUT,
  on the beat of the input, of the MIDI clock, or every half second. **Warning: STROBE flashes the whole picture
  about four times a second, faster with a MIDI clock. This can trigger seizures in people with photosensitive
  epilepsy; tell your audience before you use it.**
- **On-screen overlay:** a map of K1 to K4 with value bars, FX / ALGO / PRE tags, HOME held = legend, HOME tapped =
  the time a picture takes.
- **Steady picture:** the picture is computed in small steps, so the keys and knobs stay at 62.5 a second;
  about 85 ms a picture on the FM-1.
- **HD output:** the FM-1 sends the beam engine's state (about 190 bytes, 62.5 times a second), not pixels; the
  page `docs/index.html` draws the same beam in WebGL2 at the screen's resolution, with SQUARE, CRT and FULL,
  and records the picture as an MP4 (Chrome, Edge, Safari, iPad).
- USB audio and USB MIDI (clock sets the tempo, notes 36 to 43 pick scenes, CC 20 to 70 are the 51 patch values),
  and the mirror, as in the other FM-1 firmwares. Intro with the tube coming on.
- Older firmware's saved data is not read (the record changed): the factory scenes load.
