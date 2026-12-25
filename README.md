**English** | [Español](README.es.md) | [Português (Brasil)](README.pt-BR.md)

# Monochrome PS3 — v3.0.0

Native **Lossless FLAC** music streaming client for **PlayStation 3**, developed in C99 on **PSL1GHT v2**, with 100% hardware-accelerated 2D rendering on the **RSX GPU** at **60 FPS** and **TLS 1.2 (BearSSL)** transport.

<p align="center">
  <a href="https://paypal.me/nopeman321"><img src="https://img.shields.io/badge/Donate-PayPal-00457C?logo=paypal&logoColor=white" alt="Donate via PayPal"></a>
</p>

## Key Features (v3.0.0)

- **Real-Time Lossless FLAC Audio (`dr_flac` + `libaudio`):**
  - Progressive streaming ring buffer of **24 MB in XDR** + lock-free SPSC ring buffer of **12 s PCM** (`48 kHz` stereo `float32`).
  - **Bit-Exact Passthrough** for native `48 kHz` tracks and **Lanczos-Sinc (16 taps × 128 phases)** polyphase resampler for `44.1 / 88.2 / 96 / 176.4 / 192 kHz`.
  - **Dual Seek:** instant in RAM (`<10 ms`) within the 24 MB window and seek via **HTTP `Range`** (`<1 s`) with **CRC-8** validation of FLAC frames for Hi-Res tracks `>24 MB`.
  - **Offline Cache on HDD (`/dev_hdd0/tmp/monochrome/cache`):** automatic LRU quota of up to 25 tracks / 512 MB, playable **100% without an internet connection** from the *Offline Cache* tab of the Library.
- **RSX Hardware 2D Renderer (`librsx` + `cgcomp`):**
  - Compiled NV40 shaders (`ui_2d.vpo` / `ui_2d.fpo`) with dynamic batching of up to `65,536` vertices per frame and hardware clipping via `rsxSetScissor`.
  - Background textures, LRU cover art (16 PNG/JPEG slots) and a proportional `512×256` EPX-AA font atlas stored directly in **RSX Local VRAM** with hardware bilinear filtering.
  - 4 visualizer modes at 60 FPS: *32-Band Spectrum*, *3D Topographic Mesh*, *Radial Frequency Ring* and *Vib-Ribbon Oscilloscope*.
- **Resilient Network Stack (`net_hal` + BearSSL 0.6):**
  - Endpoint `https://apiv2.monochrome.st/default` with support for `301/302/303/307/308` redirects, `Transfer-Encoding: chunked`, **TLS 1.2 Session Resumption**, **HTTP/1.1 `Keep-Alive`** reuse and automatic clock synchronization via the HTTP `Date:` header.
- **10-Foot TV Interface in Spanish, English and Portuguese:**
  - Overlay-mode Left Rail without reflow, 2D grids of editorial cards, editable 64-track playback queue, persistent JSON library (`library.json`) and unified atomic configuration (`config.cfg`).

## DualShock 3 Controls

| Button / Stick | Global Action / Context |
|---|---|
| **D-Pad / Left Stick** | Navigate lists, 2D grids (4 columns) and virtual keyboard (with DAS/ARR repeat) |
| **Right Stick (Up / Down)** | Live master volume adjustment with Toast HUD (`0%–100%`) |
| **X (Cross)** | Play / Pause / Open album, artist or playlist / Type key |
| **O (Circle)** | Return to previous screen / Open side menu (Left Rail) / Close modal |
| **Square** | Open/Close full-screen Visualizer / Delete in keyboard / Remove track from Queue |
| **Triangle** | Open/Close Playback Queue / Insert space in keyboard |
| **L1 / R1** | Switch top tab (or previous/next track inside the Visualizer) |
| **L2 / R2** | Rewind / Fast-forward track position (`L2` in Queue changes *Repeat: OFF/ALL/ONE* mode) |
| **SELECT** | Mark/Unmark track as Favorite (`[ * FAV ]`) / Reopen keyboard in Search / Empty Queue |
| **START** | Run search (in keyboard) / Toggle Play-Pause |

## Session Activation (QR + Android Companion App)

- **Local-Network QR Pairing (`session_pairing`):** After the initial screen, Monochrome PS3 displays a QR code and starts a local HTTP server on the PS3 to receive the session token (`playback-session`) directly without typing on the console.
- **Android Companion App (`android-companion/`):** Native Kotlin application (`minSdk 24` / Android 7.0+) with built-in QR scanner (`ZXing`) and a `WebView` for `https://monochrome.st` that automatically detects the token when playback starts and sends it to the PS3 over the LAN.

## Building (Docker `ps3dev` / PSL1GHT v2)

```bash
docker run --rm -v "$PWD":/src -w /src usm-ps3dev:cg make clean pkg
```

The installable PS3 package (HEN / CFW / RPCS3) is generated as `monochrome_ps3.pkg` (Title ID: `MONO00024`, XMB Category: `AM`).

## Support the Project

If you find this project useful, you can support its development here: https://paypal.me/nopeman321
