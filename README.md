<p align="center"><img src="docs/banner.png" alt="Visor: your Quest 2 on the TV, straight from the PS5"></p>

<p align="center"><strong>Watch your Meta Quest 2 on the TV, straight from a jailbroken PS5.</strong><br>No PC in the middle and nothing to install on the headset.</p>

<p align="center">
  <a href="https://github.com/bps2414/visor-ps5/releases/latest"><strong>Download</strong></a> ·
  <a href="#install">Install</a> ·
  <a href="#controls">Controls</a> ·
  <a href="#limits">Limits</a> ·
  <a href="README.pt-BR.md">Português</a>
</p>

<p align="center">
  <a href="https://github.com/bps2414/visor-ps5/releases/latest"><img src="https://img.shields.io/github/v/release/bps2414/visor-ps5?label=release&color=24292f" alt="Latest release"></a>
  <img src="https://img.shields.io/badge/console-PS5-24292f" alt="PS5">
  <img src="https://img.shields.io/badge/headset-Quest%202-24292f" alt="Quest 2">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--3.0-24292f" alt="GPL-3.0 license"></a>
</p>

![Visor home screen](docs/home.png)

Visor is a PS5 homebrew that mirrors a Quest 2 headset to the TV. The PS5 talks
to the headset directly over Wi-Fi: no PC in the middle and nothing to install
on the Quest.

- Finds headsets on the network automatically (port 5555, custom ports, and mDNS / Auto-ADB over TLS)
- Links and saves your headsets with model name and live status (plus optional auto-connect on startup)
- Manual IP & port entry straight from the controller
- One-click PC helper (`tools/visor-prep.bat` / `.ps1` / `.sh`) to enable Wi-Fi ADB over USB and register the headset on the PS5
- One eye, cropped to 16:9, instead of the raw double image
- Quality presets (resolution, bitrate, frame rate) or manual values, H.264 or H.265
- Live reframing with the D-pad while watching
- Home screen shortcut on the PS5
- English and Portuguese

## Requirements

- A jailbroken PS5 with an ELF loader listening on port 9021 (every current
  jailbreak has one). Nothing else: no websrv, no Homebrew Launcher.
- A Quest 2 in developer mode with ADB over Wi-Fi enabled. You can use:
  - **An Auto-ADB / Wireless Debugging setup** on the headset (Visor discovers it via mDNS or a custom port), **or**
  - **The PC prep script** (`tools/visor-prep.bat` on Windows or `bash tools/visor-prep.sh` on Linux/macOS): plug the Quest in over USB and run it — it locates `adb` (or downloads Platform-Tools), enables port `5555`, verifies Wi-Fi reachability, and registers the headset on your PS5.
  - Or manually: `adb tcpip 5555`.

- PS5 and headset on the same network.

## Install

1. Download `visor.elf` from the [releases](../../releases).
2. Send it to the PS5 like any other payload, for example:

   ```
   socat -t 99999999 - TCP:<ps5-ip>:9021 < visor.elf
   ```

3. A notification says Visor is ready and a **Visor** icon shows up on the
   home screen. Open it from there.

`visor.elf` is a single file: it unpacks itself to `/data/visor`, adds the
icon and stays in the background to open the app when the icon is pressed.
Like every payload it is gone after a console restart, so send it again after
jailbreaking (or add it to your loader's autoload list). The icon and your
settings stay.

The first time you connect, put the headset on: it asks whether to allow USB
debugging. Tick "Always allow".

## Controls

| Screen | Button | Action |
| --- | --- | --- |
| Menus | D-pad / Cross / Circle | Move / select / back |
| Home | Square (on saved headset) | Edit IP/port or forget headset |
| IP & port | Triangle | Reset port to 5555 |
| Watching | Options | Show or hide stats and hints |
| Watching | D-pad | Reframe the picture |
| Watching | L1 / R1 | Zoom out / in |
| Watching | Circle | Stop |

Reframing restarts the stream (about a second), because the crop happens on
the headset.

## Limits

- **No audio.** Capturing it would mute the headset for whoever is wearing it.
- **Quest 2 only for now.** Other headsets have different screens, so the eye
  crop would be off. "Both eyes" in the settings works on anything.
- The headset has to be awake (on your head) to stream.
- The home screen icon is a web shortcut, so the console opens its browser
  window first and leaves it in front of Visor. Press Circle once to dismiss it.

## How it works

Visor carries its own ADB client (plain TCP and TLS 1.3 via `A_STLS`) with
hybrid discovery (mDNS + saved endpoints + port 5555 scan). It connects to the
headset, pushes the [scrcpy](https://github.com/Genymobile/scrcpy) server,
starts it with the chosen crop and quality, and decodes the video stream with
FFmpeg into an SDL2 texture. The UI is RmlUi.

The app is launched as a regular PS5 application by the homebrew loader from
[websrv](https://github.com/ps5-payload-dev/websrv), built into `visor.elf`.

## Building

On Ubuntu 24.04 (WSL works), `sudo bash tools/setup-wsl.sh` installs the
compilers and the [ps5-payload-dev](https://github.com/ps5-payload-dev/pacbrew-repo)
toolchain. Then:

```
bash tools/build-ps5.sh                          # dist/visor.elf
bash tools/send-elf.sh <ps5-ip> dist/visor.elf   # send it to the console
```

The log of the last run is `/data/visor/visor.log` on the console.
`curl http://<ps5-ip>:8744/` opens the app without touching the controller.


There is also a PC build for working without the console:

```
bash tools/run-coretest.sh <quest-ip>     # ADB + stream + decode, saves a frame
bash tools/uishot.sh out.bmp "down ok"    # renders a screen headlessly
```

## License

GPL-3.0. Third-party parts are listed in [NOTICE.md](NOTICE.md).

---

<p align="center">
  <a href="https://star-history.com/#bps2414/visor-ps5&Date"><img src="https://api.star-history.com/svg?repos=bps2414/visor-ps5&type=Date" alt="Star history" width="560"></a>
</p>

<p align="center">If Visor put your Quest on the TV, a ★ on the repo helps other people find it.</p>
