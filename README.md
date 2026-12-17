# DOS Screensavers + Screensaver Engine

Yea, yea, this whole description is written by Claude, but this block is written by me. Claude helped me to make screensavers for DOS; a firework screensaver I made with the help of ChatGPT during the Diwali festival. clrcircle was also made with the help of chat gpt, i asked it to make that because i wanted to check the aspect ratio, the matrix screensaver i wanted to make for a long time and claude made it in less time, and the bubbles screensaver is the most complicated of them all, it is inspired by windows 7's bubbles screensaver and claude made it, my contribution in them was the testing in dosbox and real hardware, giving the initial idea and the ui design of settings pages. 

Four VGA screensavers for MS-DOS and a resident **screensaver engine** that
starts them after a period of inactivity: at the DOS prompt *or inside a
running text-mode program*. Press a key and you're back exactly where you
were.

Written in C for Turbo C++ 3.0, for real 386/486 hardware (also runs in
DOSBox-X).

![Screensaver Engine](screenshots/engine.png)

| Program | What it is |
|---|---|
| `SSENGINE.COM` | The engine (TSR). Swaps the running program out to XMS, runs a saver, swaps it back. |
| `SSSET.EXE` | The engine's main screen: choose the saver and wait time, preview, configure. |
| `BUBBLES.EXE` | Soap bubbles floating over your text screen in graphics mode. |
| `MATRIX.EXE` | Digital rain, in text mode or graphics. |
| `FIREWORK.EXE` | Fireworks with anti-aliased sparks, in graphics mode. |
| `CLRCIRCL.EXE` | Color Circle: a color-cycling circle, still or bouncing in graphics mode. |

![Firework](screenshots/firework.png)

Firework

![Bubbles](screenshots/bubbles.png)

Bubbles

![Matrix](screenshots/matrix.png)

Matrix

![Color Circle](screenshots/clrcircle.png)

Color circle

## Requirements

- 386 or better (developed on a 486), VGA.
- **The engine** needs HIMEM.SYS (XMS, about 700 KB free) and a text mode
  screen to start over.
- Higher resolutions (640x400 and up) need a VESA BIOS or driver; settings
  pages show only what your card supports where possible.
- A mouse is optional (settings pages use it).

## Install

Copy everything from `BIN\` into one folder, e.g. `C:\SAVERS`, then add this
as the **last** line of `AUTOEXEC.BAT` (load it low, not with `LH`):

I made the bin folder as release too

```
C:\SAVERS\SSENGINE /LOAD
```

## Using the engine

```
SSENGINE            main screen: pick a saver (or all in turn), wait time,
                    P = preview, C = configure, Settings button
SSENGINE /LOAD      load the engine
SSENGINE /NOW       start the screensaver now
SSENGINE /STATUS    live view: idle time and anything blocking a start
SSENGINE /U         unload
SSENGINE /WAIT:n    load with an n-second wait (testing)
```

How it works: at a safe moment (no DOS, disk BIOS, video BIOS or mouse
driver call in progress, or DOS idle at the prompt), it copies all memory
above itself to XMS, puts one free block there and runs the saver in it.
Afterwards it restores memory, the interrupt table, text screen, fonts, VGA
registers and palette, the mouse driver's state, and DOS's PSP/DTA. Activity
is the keyboard interrupt plus polling the mouse driver for movement.

It won't start in graphics modes, while Windows runs, or (optionally)
inside programs. Protected-mode programs (DOS4GW etc.) aren't supported.

## The screensavers

Each one runs on its own too, and has a settings page:
`BUBBLES /SETTINGS`, `MATRIX -settings`, `FIREWORK -settings`,
`CLRCIRCL -settings`. They exit on any key.

- **Bubbles:** captures your text screen, including its font, and floats
  shaded bubbles over it. Modes: 320x200, 320x240/360x200 Mode X,
  640x400 and 720x400 (256 or 16 colors). Bubble count, speed, size, frame
  cap and screen aspect. "Auto" bubble count measures the speed once and
  aims for 24 FPS.
- **Matrix:** text mode (80x25, 80x50, 132x25, 132x43) with the palette
  reprogrammed and restored on exit. Or graphics: 320x200, 320x240,
  360x200, 400x300, 640x400, 640x480, 720x400, 800x600, 1024x768, using
  the VGA's own 9x16 font scaled to the aspect ratio (4:3, 16:10, 16:9 or
  exact 1:1 pixels). Fading is done with the palette, so it's fast. Speed,
  color, trail length and density settings.
- **Firework:** the same nine graphics resolutions. Speed, burst color and
  screen aspect settings.
- **Color Circle:** 320x200, 640x400, 640x480, 800x600 or 400x300.
  Color-cycle speed and movement settings. It redraws without flicker.

## Building

With Turbo C++ 3.0 installed in `C:\TC` (or `SET TC=<folder>` first):

```
BUILD.BAT
```

The programs go into `BIN\`. Layout:

```
SAVECFG.H  VGAMODE.H     shared settings page and VGA/VESA mode code
FIREWORK.C CLRCIRCL.C    Firework (uses MATRIX\GFX.C) and Color Circle
SSENGINE\                engine (tiny model .COM) and its main screen
MATRIX\                  Matrix, GFX.C (the graphics modes), SETUI.H
BUBBLES\                 Bubbles
```

## Notes

- The engine stays resident in about 34 KB of conventional memory.
- In DOSBox, the engine works inside programs, but don't let it start at
  DOSBox's built-in prompt: that isn't real DOS, and the emulator closes.

## License

GNU General Public License v3.0 or later: see `LICENSE`. You may use, change
and share these programs; anything you distribute that is based on them must
be released under the GPL too, with its source code.
