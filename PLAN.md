# pi-visualizer — Project Plan

A framed, wall-mounted audio visualizer: a 1920×1080 HDMI LCD panel driven by a
Raspberry Pi Zero 2 W, listening through an I2S MEMS microphone, configurable from
a web dashboard at `http://vis.local`.

---

## 1. Goals and constraints

| Goal | Decision |
|---|---|
| Hardware target | **Raspberry Pi Zero 2 W** (64-bit). Avoid choices that would rule out a later 32-bit Pi Zero W build. |
| CPU use | As low as possible: no desktop, no X/Wayland, GPU does the heavy work. |
| Display | Fixed **1920×1080 @ 60 Hz** HDMI panel in a picture frame. Output mode is set in config, **not auto-detected**. |
| Render resolution | **Native 1080p** to start. See §9 risk note on fill rate and the planned fallback. |
| Audio input | One I2S MEMS mic, **mono**. |
| Language | **C11**, custom renderer. No mpv, GStreamer or ffmpeg in the runtime path. |
| Network | Dashboard open to anyone on the local network, no password, no Wi-Fi fallback/hotspot. Visuals must run with or without Wi-Fi. **The Pi must be reachable only from the local network** (see §8.1). |
| Dev workflow | A Mac backend for development and testing only; it is never built or installed on the Pi. |

### Why mono
Two mics at most a foot apart, picking up room sound from speakers several feet away,
would capture nearly identical signals. The small level and phase differences
aren't enough for a meaningful stereo image, so a second mic adds cost and
complexity without adding anything visible.

---

## 2. Architecture

```
            ┌──────────────── vis (one process, systemd service) ────────────────┐
 I2S mic ─► │ audio thread          analysis                    render thread     │ ─► HDMI
  (ALSA)    │ ALSA capture ──► ring ──► FFT, bands, onsets ──► AudioFrame ──►     │   (KMS)
            │                    buffer   (lock-free snapshot)   modes + effects  │
            │                                                     (GLES2 shaders)│
            │ media thread: MP4 demux ─► V4L2 HW H.264 decode ─► dmabuf ─► EGL    │
            │                                                                     │
            │ web thread (low priority): HTTP + WebSocket ─► config changes ─►    │
            └─────────────────────────────────────────────────────────────────────┘
                     ▲  http://vis.local (Avahi mDNS, port 80)
                     │
                 phone / laptop on the LAN
```

### Platform layer (`src/platform/`)
A small interface (`platform.h`) hides the differences between the Pi and the Mac:

- **Pi (`platform/pi/`)**: DRM/KMS + GBM + EGL + OpenGL ES 2.0 on the `vc4` driver.
  Picks the configured connector and mode (exact match on 1920×1080@60), page-flips
  on vblank. Audio via ALSA. Video via V4L2 memory-to-memory decoder.
- **Mac (`platform/mac/`)**: GLFW window with an OpenGL context, shaders run through a
  small preamble so the same GLSL ES 1.00 sources compile. Audio input from a WAV file
  or the Mac's mic. Video decode via the Mac's own libraries. **Compiled only by
  `make mac`, never by the Pi build or installer.**

All modes, effects, DSP, config and the dashboard are shared, platform-neutral C.

---

## 3. Audio pipeline (`src/audio/`)

1. **Capture**: ALSA, 48 kHz, `S32_LE` (I2S MEMS mics output 24-bit samples in 32-bit
   slots), mono, ~5 ms periods. Converted to float into a ring buffer.
2. **Analysis**, ~94 times per second (2048-sample window, 512-sample hop, Hann window):
   - Real FFT via **KISS FFT** (BSD license, vendored).
   - **64 log-spaced bands** from 30 Hz to 16 kHz (configurable count).
   - **Automatic gain, two layers**: a global reference (the loudest band's recent peak)
     so quiet rooms and loud parties both fill the screen; plus a partial per-band boost
     (half of a band's deficit, max 24 dB) so treble stays visible next to heavy bass
     without flattening the spectrum's shape.
   - **Smoothing**: fast attack, slow release per band (configurable).
   - **Derived features**: bass/mid/treble energy, spectral centroid (overall
     "brightness"), spectral flux, **per-band-group onsets** (beat detection for bass,
     mids and highs separately, from rises in each group's mean level, with a minimum
     level so faint spill isn't a beat), and a short waveform buffer for scopes.
   - Default levels (noise floor −70 dBFS, full scale reachable from about −50 dBFS)
     are starting points to calibrate with the real mic in milestone 2.
3. **Hand-off**: an `audio_frame` struct (bands[], groups, onsets, centroid, waveform) is
   published by the analysis thread under a mutex held only for a ~3 KB copy. The audio
   capture → analysis path is a lock-free ring buffer. The renderer reads the latest
   frame each draw, and the bands go to shaders as a small texture.

**Silence handling**: below a noise floor the automatic gain freezes, so the display
settles instead of amplifying hiss.

---

## 4. Modes

**Rule for every mode:** it must respond visibly to the **whole spectrum**, not just volume.
Each mode below lists what drives it.

| # | Mode | What drives it |
|---|---|---|
| 1 | **Bars** (straight / mirrored / centered) | One bar per band; peak caps fall slowly; palette position by frequency. |
| 2 | **Oscilloscope** | Waveform shape; line thickness from bass; glow from treble; color from centroid. |
| 3 | **Radial ring** | Radius at each angle = a band's level, mirrored around the circle; inner pulse on bass onsets; rotation speed from mids. |
| 4 | **Spectrogram waterfall** | The full spectrum scrolling over time, colored by level. |
| 5 | **Video FX** | A looping clip with the effect stack (§5). |
| 6 | **Image FX** | A still image with the effect stack (§5). |
| 7 | **Feedback tunnel** | Previous frame fed back, zoomed and rotated. Zoom from bass, rotation from mids, warp from treble, a spectrum ring injected each frame, hue from centroid. |
| 8 | **Particles** | Each band group has its own emitter, color and position. Spawn rate follows the group's level; bursts on that group's onsets. |
| 9 | **Slideshow FX** | Cycles through selected images; transitions on bass onsets (with a minimum hold time); effect stack applied. |
| 10 | **Lissajous** | Phase-space plot of the mono waveform (x = signal, y = signal delayed). Pure tones draw clean loops; rich music gets complex. Trail length from bass, color from centroid. |
| 11 | **Multi-band VU meters** | 7 analog-style needles: sub, bass, low-mid, mid, high-mid, presence, brilliance. Peak-hold lamps. |

**Overlay** (works on top of any mode): clock and/or custom text. Its glow follows bass
and its color follows the centroid.

---

## 5. Effect stack (Video FX, Image FX, Slideshow FX)

Shader effects, each with on/off, strength, and an assignable driver
(bass / mids / treble / full spectrum). Defaults:

| Effect | Default driver |
|---|---|
| Zoom pulse | Bass level + bass onsets |
| RGB split / chromatic aberration | Treble |
| Glitch slices | Mid onsets |
| Kaleidoscope (segments, rotation) | Mids |
| Spectrum displacement (rows/columns bent by band level) | Full spectrum |
| Shake | Bass onsets |
| Vignette pulse | Bass |
| Edge glow | Treble |
| Hue shift | Centroid |
| Spectrum overlay (bars or ring drawn over media) | Full spectrum |
| Light leaks (soft colored glows drifting in from the corners) | Loudness |
| Color glow (saturation with loudness, warm/cool tint with brightness) | Loudness |
| Spectrum frame (bars growing inward from all four edges) | Full spectrum |
| Bokeh (soft out-of-focus lights, popping on hi-hats) | Treble beats |

**Protect area:** a rectangle drawn over the faces in the dashboard; the effects that move
pixels (glitch, shake, RGB split, kaleidoscope, displacement, edge glow) fade out inside it,
and bokeh avoids spawning there.

**Looks (presets):** one-tap combinations of all effects — *Portrait* (gentle, made for photos
of people, protect area on; the intended default for a couple photo), *Calm*, *Party*,
*No effects*.

Effects are merged into as few full-screen passes as possible (ideally one or two), since
each full 1080p pass is the main GPU cost (see §9).

---

## 6. Video and image pipeline (`src/media/`)

- **Video**: H.264 in MP4, up to 1080p30.
  - Demux with **minimp4** (single-header, public domain, vendored).
  - Decode with the Pi's **hardware decoder** through the V4L2 memory-to-memory API
    (`/dev/video10`, `bcm2835-codec`).
  - Decoded frames are exported as **dmabuf** and imported into EGL
    (`EGL_EXT_image_dma_buf_import`) as `GL_TEXTURE_EXTERNAL_OES`. No CPU copies.
  - Fallback if dmabuf import misbehaves: upload the YUV planes to textures (more CPU).
  - Loops seamlessly; plays at the clip's own frame rate.
- **Uploads that aren't H.264 MP4 ≤1080p30** are converted once on the Pi in the
  background with the **hardware encoder** (`ffmpeg … -c:v h264_v4l2m2m`, run as a
  separate low-priority job — ffmpeg is a conversion tool here, never part of rendering).
  The dashboard shows progress.
- **Images**: JPEG/PNG decoded once with **stb_image** (public domain), resized to fit
  or fill 1080p, uploaded as a texture. Very large images are downscaled on upload.
- **Storage**: `/var/lib/vis/media/`, with thumbnails generated on upload.

---

## 7. Configuration

- **Color schemes**: each palette is a gradient stored as a 256×1 lookup texture.
  - Built-in: Neon, Sunset, Ocean, Fire, Forest, Mono, Vaporwave, Ice.
  - Custom palettes built in the dashboard (2–8 color stops).
  - Per-mode palette, with optional cycling over time or on bass onsets.
- **Dimensions**:
  - Output mode: fixed in config (`1920x1080@60`, connector `HDMI-A-1`).
  - **Rotation** 0/90/180/270 and flip, so the frame can hang in portrait.
  - Visualizer area: position, size and alignment within the screen.
  - Per-mode layout options (bar count, gap, ring radius, etc.).
  - Frame-rate cap: 60 or 30.
- **Audio**: band count, smoothing, gain/sensitivity, noise floor, frequency range.
- **Storage**: `/var/lib/vis/config.json` (parsed with **cJSON**, MIT), written
  atomically (temp file + rename) so power loss never corrupts it.

---

## 8. Dashboard (`src/web/`, `web/`)

- **Address**: hostname `vis`, so Avahi (preinstalled on Raspberry Pi OS) answers
  `vis.local`. Served on port 80 (via `CAP_NET_BIND_SERVICE`, not root).
- **Server**: **CivetWeb** (MIT) embedded in the same process, on a low-priority thread.
- **Front end**: one HTML/CSS/JS page, no build step, phone-friendly, embedded in the
  binary at build time.
- **Features**:
  - Mode picker with per-mode settings.
  - Palette picker and custom palette editor.
  - Effect stack toggles, strengths and drivers.
  - Dimensions / rotation / frame-rate settings.
  - Media library: upload (drag and drop), thumbnails, delete, select, conversion progress.
  - Live spectrum preview over WebSocket (~15 fps), to check the mic.
  - Status: CPU %, GPU frame time, temperature, FPS.
- **Live apply**: every change takes effect within a frame and is saved. No restarts.
- **No auth** (LAN only, by decision). Wi-Fi down = no dashboard, visuals unaffected.

### 8.1 LAN-only access

Requirement: the Pi (dashboard, SSH, everything) is reachable **only from the local
network**, never from the internet. A home router's NAT already blocks inbound traffic
unless something opens a port, so the Pi itself enforces this too, in layers, rather
than relying on the router alone:

1. **Firewall (nftables, installed by `install.sh`)**: drop all inbound traffic by
   default. Allow only:
   - TCP 80 (dashboard) and TCP 22 (SSH) from the Pi's own local subnet(s) — IPv4
     private ranges and IPv6 link-local / unique-local addresses;
   - UDP 5353 (mDNS, for `vis.local`) from the local link;
   - replies to connections the Pi started (apt updates, time sync).
   Global IPv6 addresses are **not** allowed in, since IPv6 can bypass NAT on some routers.
2. **App-level check**: the web server independently rejects any request whose source
   address isn't private/link-local, so a firewall mistake doesn't expose it.
3. **No port opening**: nothing on the Pi uses UPnP/NAT-PMP to ask the router for a
   port forward, and there are no cloud services, tunnels or remote-access agents.
4. **mDNS stays local**: Avahi limited to the Wi-Fi interface; mDNS is link-local by
   design and is never seen outside the network.
5. **Browser-based attacks from inside the LAN**: because there's no password, a
   malicious website open on someone's phone could try to send requests to `vis.local`
   through their browser. To block that:
   - accept only `Host` values of `vis.local` or the Pi's own local IPs (stops DNS rebinding);
   - every state-changing request (POST/PUT/DELETE, uploads, WebSocket) must carry an
     `Origin` matching the dashboard, and the API sends no CORS headers.
6. **SSH**: key-only login, password login disabled, and LAN-only via the firewall.

**Router side (documented in the README)**: don't add port forwards to the Pi; turning
off UPnP on the router is recommended but not required.

**Verification (milestone 6 and 10)**: from outside the network (e.g. a phone on
cellular), confirm the Pi's public IPv4 and global IPv6 address answer nothing on any
port; from the LAN, confirm the dashboard and SSH work; confirm a cross-origin POST is rejected.

---

## 9. Performance targets and risks

**Targets on the Zero 2 W at 1080p60:**
- Basic modes: < 15 % CPU.
- Video FX: < 30 % CPU.
- Steady 60 fps for basic modes, clip frame rate for video.

**Techniques**: vblank-paced page flips, no per-frame allocation, all effects in shaders,
hardware video decode with zero-copy, web server idle unless used, analysis thread
does fixed work per hop.

> ### ⚠️ Risk: 1080p fill rate (decided: start at native 1080p)
> The Zero 2 W's VideoCore IV GPU has limited fill rate and memory bandwidth. A single
> full-screen 1080p pass at 60 fps is ~124 million pixels/s; stacking several effect
> passes, feedback buffers (tunnel mode) or video sampling can exceed what it sustains.
>
> **If any mode can't hold its frame rate at 1080p, the planned fix is:**
> 1. Render that mode at a lower internal resolution (e.g. 1280×720 or 960×540) and let
>    the display hardware scaler (HVS, via a scaled KMS plane) upscale to 1080p, which
>    costs nothing on the GPU or CPU.
> 2. Merge effect passes further and simplify shaders.
> 3. Drop that mode to 30 fps.
>
> Internal resolution is a per-mode setting (**Display → Render resolution**, stored as
> `display.render_scale`), so this is a setting change rather than a redesign. It is
> implemented as an offscreen render plus one upscaling pass; moving the upscale onto a
> scaled KMS plane (free on the HVS) is a possible later optimization if that pass matters.

**Other risks**
- **dmabuf → EGL import** on the `vc4` driver has quirks for some formats; the YUV upload
  fallback covers it at a CPU cost.
- **Memory**: 512 MB total. The CMA pool (default 64 MB) likely needs raising to ~128 MB
  for 1080p video buffers plus framebuffers.
- **Mic choice**: I2S MEMS boards differ slightly in data format; the overlay and sample
  format are configurable (see §10).

---

## 10. Hardware

- **Raspberry Pi Zero 2 W** with a microSD card (16 GB+). The original Zero W has the
  same GPU and RAM but one slow ARMv6 core (roughly 5–8× less CPU). The graphics driver,
  video decoder handling, audio analysis, web server and upload processing all need CPU
  time, and on one core they'd compete with rendering and cause stutter. The Zero 2 W
  is worth the extra ~$5.
- **1920×1080 HDMI LCD panel** + mini-HDMI cable/adapter.
- **I2S MEMS mic**, bought with headers pre-soldered. Good options:
  - **INMP441** module — cheapest, widely sold pre-soldered, well supported.
  - **Adafruit SPH0645LM4H** breakout — check whether headers come soldered.
- Wiring: 3V3, GND, BCLK → GPIO18, LRCLK/WS → GPIO19, DOUT → GPIO20, L/R select → GND (left channel).
- Power supply big enough for Pi + panel (panel may need its own supply).

**OS**: Raspberry Pi OS Lite (64-bit, Bookworm or newer), no desktop.
- Wi-Fi (2.4 GHz) and SSH set in Raspberry Pi Imager; hostname `vis`.
- `/boot/firmware/config.txt`: I2S mic overlay, `dtoverlay=vc4-kms-v3d`, forced HDMI
  hotplug so the Pi outputs video even if the panel powers on after it.
- Kernel cmdline: `video=HDMI-A-1:1920x1080@60`, CMA size.

---

## 11. Repository layout

```
pi-visualizer/
├── PLAN.md
├── README.md
├── Makefile              # `make` (Pi), `make mac` (dev only), `make test`
├── src/
│   ├── main.c
│   ├── audio/            # capture interface, DSP, features
│   ├── render/           # GL helpers, palettes, render targets
│   ├── modes/            # one file per mode
│   ├── effects/          # effect stack + shaders
│   ├── media/            # mp4 demux, decoder interface, images
│   ├── config/           # schema, load/save, live updates
│   ├── web/              # CivetWeb glue, REST + WebSocket API
│   └── platform/
│       ├── platform.h
│       ├── pi/           # KMS/GBM/EGL, ALSA, V4L2  (Pi build only)
│       └── mac/          # GLFW, file/CoreAudio input (Mac build only)
├── shaders/              # GLSL ES 1.00, embedded at build time
├── web/                  # dashboard HTML/CSS/JS, embedded at build time
├── third_party/          # kissfft, minimp4, stb_image, cJSON, civetweb
├── tests/                # DSP tests with synthetic signals, config tests
└── deploy/
    ├── install.sh        # packages, config.txt, systemd unit, hostname, firewall, SSH hardening
    ├── nftables.conf     # LAN-only firewall rules (§8.1)
    ├── vis.service
    └── deploy.sh         # rsync source to Pi, build there, restart service
```

**Building for the Pi**: C compiles quickly enough to build natively on the Zero 2 W.
`deploy.sh` syncs the source over SSH, runs `make`, and restarts the service. This avoids
maintaining a cross-compile toolchain. (Cross-compiling can be added later if builds get slow.)

**License**: MIT. All vendored libraries are MIT/BSD/public domain.

---

## 12. Testing

- **DSP unit tests** (run on Mac and Pi): sine sweeps and test tones must land in the
  right bands; onsets detected on synthetic kicks; automatic gain behaves on silence.
- **Mac backend**: run any mode against WAV files or the Mac's mic for visual checks.
- **On-device**: a `--stats` flag logs FPS, frame time, CPU % per mode; each milestone
  records numbers against the §9 targets.

---

## 13. Milestones

**CI:** every push builds the Pi binary on GitHub's ARM64 Linux runners (same packages as
`deploy/install.sh`), checks it links the Pi libraries, and runs all tests there and on macOS.

**Status (2026-11-29):** all code that doesn't need the hardware is written and tested on the
Mac (unit + integration tests, every mode rendered and checked). The Pi backends for
milestones 3, 4 and 8 (KMS/EGL display, ALSA capture, V4L2 decode) and the install script
are written and compile-checked against Debian arm64 headers (`make check-pi`), but have
**not run on a Pi yet**. Remaining work is hardware bring-up, on-device fixes, and the
performance pass. The Portrait look (gentle effects, face-protect area, spectrum frame,
light leaks, bokeh) is built for the primary use: a couple photo in Image FX.

1. **Skeleton** — repo, Makefile, platform interface, Mac backend window with a test
   pattern; DSP module with unit tests. *(No hardware needed.)*
2. **Hardware bring-up** — flash OS, hostname `vis`, mic overlay, verify a test recording
   with `arecord`, confirm forced 1080p on the panel.
3. **Pi renderer** — KMS/GBM/EGL backend showing the test pattern; first FPS/CPU numbers.
4. **Audio → Bars** — live mic driving the Bars mode on the Pi.
5. **Basic modes + palettes + config** — Oscilloscope, Radial, Spectrogram, palettes,
   config file, rotation.
6. **Dashboard** — CivetWeb, vis.local, live apply, spectrum preview, status,
   LAN-only protections (§8.1) and their verification.
7. **Image FX + uploads** — media library, thumbnails, effect stack.
8. **Video FX** — MP4 demux, V4L2 hardware decode, dmabuf import, conversion jobs.
9. **Extra modes** — Feedback tunnel, Particles, Slideshow FX, Lissajous, VU meters, overlay.
10. **Performance pass + install** — measure every mode at 1080p (apply §9 fallback if
    needed), `install.sh`, systemd service, boot-to-visuals time.

---

## 14. Open items

- **Mic model**: not chosen yet. The INMP441 pre-soldered module is the default
  assumption; the overlay and sample format stay configurable.
- **Panel model**: exact model TBD; assumed 1920×1080@60 over HDMI.
