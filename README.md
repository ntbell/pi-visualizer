# pi-visualizer

[![build](https://github.com/ntbell/pi-visualizer/actions/workflows/ci.yml/badge.svg)](https://github.com/ntbell/pi-visualizer/actions/workflows/ci.yml)

A framed audio visualizer for the Raspberry Pi Zero 2 W: an I2S MEMS microphone feeds a
custom C/OpenGL ES renderer that drives a 1080p HDMI panel, with a web dashboard at
`http://vis.local` for modes, colors, effects and media.

**Status:** everything that can be built without the hardware is done and tested on a Mac.
The Pi-specific code (display, mic, hardware video decoding) builds, links and passes the
tests on ARM64 Linux in CI on every push, but has **not yet run on a Pi**. See [PLAN.md](PLAN.md) for the plan and
[docs/SETUP.md](docs/SETUP.md) to set one up.

## What it does

- **11 modes**, all reacting to the whole spectrum: Bars, Oscilloscope, Radial ring,
  Spectrogram, Feedback tunnel, Particles, Lissajous, VU meters, Image FX, Slideshow FX, Video FX
- **Audio-driven effects** on photos and video: zoom pulse, RGB split, glitch, kaleidoscope,
  spectrum displacement, shake, vignette, edge glow, hue shift, spectrum overlay. Each effect
  follows a chosen part of the sound (bass, mids, treble, beats, loudness, brightness).
  Gentler ones made for photos of people: light leaks, color glow, a spectrum frame around
  the edges, and floating bokeh.
- **Looks**: Portrait (made for a couple or family photo), Calm, Party, No effects. A
  **protect area** drawn over the faces keeps the distorting effects off them.
- **Color palettes**: 8 built in, custom palettes, optional cycling over time or on beats
- **Overlay** clock and text; rotation, mirroring and visualizer area; idle dimming;
  per-mode render resolution for modes the Pi can't draw at full 1080p
- **Mic check**: live input meter, one-tap quiet-room calibration and a music level check
- **Dashboard** on the local network only: live spectrum, uploads (videos converted on the
  Pi if needed), every setting applied instantly

## Building

```sh
make test         # unit + integration tests (no GPU or mic needed)
make mac          # Mac development build -> build/vis-mac   (needs: brew install glfw)
make pi           # on the Pi -> build/vis
make check-pi     # on a Mac: compile-check the Pi code against Debian arm64 headers
```

### Trying it on a Mac

```sh
make mac test-audio
./build/vis-mac --file build/test-track.wav     # or no --file to use the Mac's mic
```

The dashboard runs at `http://localhost:8080`. Settings and uploads go to `./data`.
Press `Esc` to quit. `./build/vis-mac --help` lists options, including `--set` for one-off
settings and `--screenshot` for saving a frame.

The Mac build is for development only: nothing under `src/platform/mac/` is built for or
installed on the Pi.

## Layout

```
src/audio      capture ring buffer, analysis (FFT, bands, gain, beats)
src/config     settings schema, JSON load/save/validation, thread-safe store
src/render     renderer, shaders helpers, palettes, effect stack
src/modes      the visualizer modes
src/media      media library, background image loader, MP4 probing, video interface
src/web        dashboard server and LAN-only access rules
src/platform   pi/ (KMS/EGL, ALSA, V4L2) and mac/ (GLFW, miniaudio, ffmpeg) backends
shaders/       GLSL ES 1.00 (embedded at build time)
web/           dashboard page (embedded at build time)
deploy/        install script, systemd unit, firewall, deploy script
tests/         unit and integration tests
```

## Network

The dashboard has no password and is reachable **only from your local network**: the Pi runs
a firewall, the server rejects non-local addresses and foreign hostnames, and state changes
must come from the dashboard page itself. Don't set up port forwarding to the Pi.
Details in PLAN.md §8.1.

## License

MIT. Vendored libraries are listed in [third_party/README.md](third_party/README.md).
