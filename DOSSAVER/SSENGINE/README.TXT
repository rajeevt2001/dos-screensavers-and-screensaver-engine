SSENGINE - screensaver engine for DOS
=====================================

Runs a screensaver after a time with no key presses or mouse moves, at the
DOS prompt or inside a text-mode program. Press a key and you are back
exactly where you were.

Files (keep them all in one folder, e.g. C:\SAVERS):
  SSENGINE.COM   the resident engine
  SSSET.EXE      its main screen and settings
  BUBBLES.EXE, MATRIX.EXE, FIREWORK.EXE, CLRCIRCL.EXE   the screensavers
  (each program writes its own .CFG file in this folder)

Load it in AUTOEXEC.BAT, LOW (not with LH) and as the LAST resident program:
  C:\SAVERS\SSENGINE /LOAD
It needs HIMEM.SYS (XMS): it keeps about 640 KB + 64 KB of XMS for the swap.

  SSENGINE             main screen: pick the screensaver (Bubbles, Matrix,
                       Firework, Color Circle or all in turn), the wait
                       time, preview or configure it; Settings: wait time,
                       start in programs, mouse wakes
  SSENGINE /LOAD       load the engine
  SSENGINE /NOW        start the screensaver now
  SSENGINE /STATUS     15 seconds of what the engine sees (idle time, what
                       blocks a start) - don't touch keys or mouse
  SSENGINE /U          unload
  SSENGINE /WAIT:n     load with a wait of n seconds (for testing)

How it works: at a safe moment (no DOS, disk BIOS, video BIOS or mouse
driver call in progress; or DOS idle at the prompt) it copies all memory
above itself to XMS, runs the saver in that space, then copies everything
back: memory, interrupt table, screen, font, VGA registers and palette,
mouse state. The mouse pointer is hidden while the saver runs.

It does not start:
  - in graphics modes (only text screens are saved),
  - while Windows runs,
  - inside programs, if "Start in programs" is No.
Programs that run in protected mode (DOS4GW games etc.) are not swapped
safely - they are graphics programs in practice, so it doesn't start there.

Under DOSBox: works inside programs, but don't let it start at DOSBox's own
prompt (that is not real DOS and the emulator closes).
