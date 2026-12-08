# ryanstiltz/TamaPoke

A personal fork of [eperdeme/TamaPoke](https://github.com/eperdeme/TamaPoke)
(itself a fork of DylanPDao/TamaPoke and socquique/TamaPoke). `main` follows
eperdeme; features live on their own branches and are merged in from there.

## What this fork adds

- **180° display flip** for a screen mounted upside down in its case. The
  framebuffer is reversed on its way to the panel and touch is rotated to
  match, so no drawing code changes. It is on by default and is toggled by the
  circular-arrow button to the right of OK on the Settings clock page. The
  setting is kept in its own NVS namespace (`tpdisp`), so RESET GAME / `WIPE`
  does not undo it.
- **Console commands**
  - `FLIP`, `FLIP 0`, `FLIP 1`: toggle or set the display flip (saved).
  - `TLOG`, `TLOG 0`, `TLOG 1`: print every touch gesture as it resolves
    (down/up position, travel, duration, and whether it was swallowed). Useful
    for diagnosing a touch panel. Not saved; off after a restart.

## Building

Use the library versions upstream CI pins (`.github/workflows/firmware-tests.yml`).
Newer SensorLib (0.5.x) crashes at boot inside `imuBegin()`:

```bash
arduino-cli lib install "GFX Library for Arduino@1.6.7" "SensorLib@0.4.1" "XPowersLib@0.3.3"
FQBN="esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB"
arduino-cli compile --fqbn "$FQBN" .
```

The sketch folder must be named `TamaPoke` to match `TamaPoke.ino`.

## Seeing screens before flashing

The emulator in `tools/emu/` compiles the real firmware for the desktop (needs
`brew install sdl2`). The display flip is board-only, so the emulator always
shows the picture unflipped.

```bash
bash tools/render_gallery.sh            # every screen -> ../renders/index.html
bash tools/render_gallery.sh ../renders train speed quiz   # just these
bash tools/emu/build.sh && tools/emu/tamapoke-emu --scale 2   # play it: click = touch
```

## Keeping up with upstream

```bash
git fetch upstream
git checkout main && git merge --ff-only upstream/main && git push origin main
git checkout <feature-branch> && git merge main
```
