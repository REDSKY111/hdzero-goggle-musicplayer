# Music player for the HDZero Goggle 2

Plays music from the SD card through the headphone jack, also while flying.
This is an unofficial modification and is not supported by HDZero.

**Read this first**

- Goggle 2 only.
- Built on the 9.5.0 source (commit `f37fc5d`) and tried on one goggle with
  firmware 9.5.1 (package Rev20250715). Other versions are untried.
- It runs from the SD card. Nothing is flashed.
- Try it with the props off first. While music plays you do not hear the
  quad's audio. Recording DVR with music playing has had little testing.

## Install

Copy these to the top level of the SD card:

- `HDZGOGGLE` (from this repository's Releases, or build it yourself)
- `develop.sh` (from Releases, or `utilities/music-player/`)
- a folder named `Music` with your songs (MP3, WAV, AAC, M4A)

Restart the goggles. To go back to normal, delete `develop.sh` and restart.

Folders inside `Music` are playlists.

## Use

**Music page:** turn the dial to move and click to choose. The right button
skips, and holding it stops. Hold the dial to leave; the music keeps playing.
**When playlist ends** chooses between replaying it and going to the next one.

**While flying:** hold the right button until the volume bar appears, then turn
the wheel. Steps above 31 boost music only and may distort.

**Input page:** `Skip song`, `Pause music` and `Volume` can be put on any
button. `Right long` starts out as `Volume`. Keep `Toggle DVR` on a button, or
you cannot start a recording.

## Build

    bash setup.sh automated_build
    make -C build_goggle2 HDZGOGGLE -j4

The result is `build_goggle2/HDZGOGGLE`.
