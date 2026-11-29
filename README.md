# pi-visualizer

A framed audio visualizer for the Raspberry Pi Zero 2 W: an I2S MEMS microphone feeds a
custom C/OpenGL ES renderer that drives a 1080p HDMI LCD, with a web dashboard at
`http://vis.local` for modes, color schemes and media.

**Status:** milestone 1 of 10 (skeleton, Mac dev build, audio analysis with tests).
See [PLAN.md](PLAN.md) for the full plan.

## Mac development build

Requirements: Xcode command-line tools and GLFW (`brew install glfw`).

```sh
make mac          # builds build/vis-mac
make test         # unit tests (also run on the Pi)
make test-audio   # generates build/test-track.wav, a 30 s synthetic track
```

Run it:

```sh
./build/vis-mac                                   # analyze the Mac's microphone
./build/vis-mac --file build/test-track.wav       # play and analyze a file (WAV/MP3/FLAC)
./build/vis-mac --file song.mp3 --mute --stats    # analyze silently, print FPS/CPU
```

Press `Esc` or `Q` to quit. `--help` lists all options.

The current screen is a test pattern: a framing grid and border, spectrum bars, a
waveform trace, a bass circle, onset lamps (bass / mid / treble) and group meters.
Visualizer modes start in milestone 4.

The Mac build is for development only; nothing under `src/platform/mac/` is built or
installed on the Pi.

## Network

The dashboard has no password and is meant to be reachable **only from your local
network**. Don't set up port forwarding to the Pi on your router. See PLAN.md §8.1.

## License

MIT. Vendored libraries are listed in [third_party/README.md](third_party/README.md).
