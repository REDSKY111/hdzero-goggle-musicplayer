# Music player for HDZero goggles

Plays music from the SD card through the headphone jack, also while flying.
This is an unofficial modification and is not supported by HDZero.

**Read this first**

- **Goggle 2:** tried on one goggle with firmware 9.5.1 (package Rev20250715).
- **HDZero Goggle and BoxPro: untested on real hardware.** Their screens were
  only checked in the PC emulator. Sound and buttons have not been tried.
- Use the download for your model. A build for another model is the wrong one.
- Built on the 9.5.0 source (commit `f37fc5d`). Other firmware versions are
  untried.
- It runs from the SD card. Nothing is flashed.
- Try it with the props off first. While music plays you do not hear the
  quad's audio. Recording DVR with music playing has had little testing.

## Install

Copy these to the top level of the SD card:

- `HDZGOGGLE` and `develop.sh`, from the zip for your model in this
  repository's Releases (or build them yourself). The file is called
  `HDZGOGGLE` on every model, BoxPro included.
- a folder named `Music` with your songs (MP3, WAV, AAC, M4A)

Restart the goggles. To go back to normal, delete `develop.sh` and restart.

Folders inside `Music` are playlists.

## Use

On the BoxPro, the right button is the **Func** button and the dial is held
with the **Enter** button.

**Music page:** turn the dial to move and click to choose. The right button
skips, and holding it stops. Hold the dial to leave; the music keeps playing.
**When playlist ends** chooses between replaying it and going to the next one.

**While flying:** hold the right button until the volume bar appears, then turn
the wheel. Steps above 31 boost music only and may distort.

**Input page:** `Skip song`, `Pause music` and `Volume` can be put on any
button. `Right long` starts out as `Volume`. Keep `Toggle DVR` on a button, or
you cannot start a recording.

## Build

    bash utilities/music-player/build-all.sh

This builds all three models and leaves `HDZero-music-goggle.zip`,
`HDZero-music-boxpro.zip` and `HDZero-music-goggle2.zip` in `out/music-player/`.
