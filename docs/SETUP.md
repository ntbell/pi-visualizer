# Setting up the Pi

From a blank SD card to visuals on the panel and the dashboard at `http://vis.local`.

## 1. Parts

- Raspberry Pi Zero 2 W, microSD card (16 GB or more), power supply
- 1920×1080 HDMI panel and a mini-HDMI cable or adapter
- I2S MEMS microphone with headers already soldered (INMP441 module is the cheapest; Adafruit SPH0645 also works)
- 5 female-to-female jumper wires

## 2. Wire the microphone

| Mic pin | Pi pin | GPIO |
|---|---|---|
| VDD / 3V | pin 1 | 3.3 V |
| GND | pin 6 | ground |
| SCK / BCLK | pin 12 | GPIO 18 |
| WS / LRCL | pin 35 | GPIO 19 |
| SD / DOUT | pin 38 | GPIO 20 |
| L/R (SEL) | pin 9 | ground → mic on the **left** channel |

If you tie L/R to 3.3 V instead, set **Audio → Mic channel → Right** in the dashboard.

## 3. Flash the SD card

In **Raspberry Pi Imager**: choose *Raspberry Pi Zero 2 W* and *Raspberry Pi OS Lite (64-bit)*, then in the settings:

- hostname: `vis`
- your 2.4 GHz Wi-Fi name and password, and your country
- enable SSH with **public-key authentication** and paste your public key
  (on a Mac: `cat ~/.ssh/id_ed25519.pub`; create one with `ssh-keygen -t ed25519` if needed)
- a username, e.g. `pi`

Boot the Pi with the panel and mic connected and wait a minute or two.

## 4. Install

From the repository folder on your computer:

```sh
deploy/deploy.sh --install
```

This copies the source to the Pi and runs `deploy/install.sh` there, which installs packages,
builds `vis`, creates the service, sets up the mic overlay and forced 1080p output, turns on the
LAN-only firewall and switches SSH to key-only. It takes a few minutes. Then:

```sh
ssh vis.local sudo reboot
```

After the reboot the panel shows the visualizer, and `http://vis.local` opens the dashboard.

Later updates: `deploy/deploy.sh` (rebuilds and restarts in under a minute).

## 5. Check the microphone

The live spectrum at the top of the dashboard should move when you talk or play music.
If it doesn't:

```sh
ssh vis.local
arecord -l                                    # the mic card should be listed
arecord -D plughw:0 -c 2 -f S32_LE -r 48000 -d 5 /tmp/test.wav   # record 5 s
journalctl -u vis -n 50                       # the visualizer's log
```

Then calibrate in **Audio → Microphone check**, with the frame in its usual spot:

1. **Measure quiet room**: no music, no talking, 5 seconds. Sets the silence threshold just
   above your room's noise, so the visuals rest when it's quiet.
2. **Check with music**: play music at your usual volume for 10 seconds. It tells you whether
   the music is comfortably above the threshold, too quiet, or loud enough to distort.

The level meter shows the live input in dB with a marker at the silence threshold.

## 6. Line the panel up in the frame

**Display → Framing test pattern** shows a grid with a white border. Adjust the panel in the
frame until the border is just visible, then turn the test pattern off. Use **Rotation** if the
frame hangs in portrait.

## 7. Confirm it is only reachable at home

- On the home Wi-Fi: `http://vis.local` works.
- On your phone **with Wi-Fi off** (cellular): nothing on the Pi should answer. You can check
  your home's public address at any "what is my IP" page and try `http://<that address>`; it
  must not load.
- On your router: no port forwarding to the Pi. Turning off UPnP is a good extra step.

## Troubleshooting

| Symptom | Check |
|---|---|
| Black panel | `journalctl -u vis -n 50`. "not offered by the panel" means the panel doesn't list 1920×1080@60; set the right mode in `/var/lib/vis/config.json` (`display.width/height/refresh_hz`) and `video=` in `/boot/firmware/cmdline.txt`. |
| `vis.local` doesn't open | Some Android phones don't resolve `.local`; use the Pi's IP address instead (shown in your router's device list). |
| Visuals freeze when uploading big videos | Conversion runs at the lowest priority, but the Zero 2 W only has 512 MB of RAM. Upload H.264 MP4 at 1080p30 or smaller to skip conversion entirely. |
| Stutter in Feedback tunnel or Video FX | In **Display**, lower **Render resolution** for that mode (2/3 = 720p) or set **Frame rate** to 30 fps. See PLAN.md §9. |
