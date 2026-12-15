# Omacast

> **Unofficial community app; not affiliated with Omarchy, Omacom, 37signals, etc.** It is built for [Omarchy](https://omarchy.org) Linux and follows the look of its apps, but it is not part of Omarchy and is not endorsed by its authors.

![Omacast](screenshot.png)

A single-window screen, webcam, and filtered-microphone recording studio built natively for Omarchy Linux — with zero floating docks.

## Default Studio Workflow

Omacast opens straight into a ready-to-record `1920×1080` @ `60 FPS` studio scene (and can be snapped back at any time with **Reset Default Studio**):

1. **Screen Capture** (`locked` background layer, `0,0 1920×1080`): Native Wayland capture via `zwlr_screencopy_manager_v1` (with `QScreenCapture` fallback), supporting monitor selection (e.g. `HDMI-A-1`) and screen region picking (`omarchy-capture-region` / `slurp`).
2. **Webcam PiP** (flush bottom-right overlay, `1480,770 440×310`, adjustable crop): Auto-selects the system's default camera using smooth `30 FPS` `MJPG`/`NV12` capture with magnetic edge/corner snapping, flush `TL/TR/BL/BR` corner placement, and a default **Broadcast Squircle** vector mask (switchable between Squircle, Chamfer/Bevel, Rounded, Circle, Hexagon, or None).
3. **Microphone** (48 kHz PipeWire/PulseAudio input): Auto-selects the system's default microphone, with a real-time 10-stage **broadcast DSP chain** and one-click presets (**Broadcast Radio (OBS)**, **FM Radio Studio (Full)**, **Warm Podcast / Lecture**, **Noisy Room Rescue**, **Default Voice**, **Flat**) in the Filters drawer:
   - **High-Pass Filter**: 2nd-order Butterworth subsonic/rumble cut (`40–200 Hz`, `80 Hz` in broadcast presets)
   - **Downward Expander**: Natural background-noise attenuation between phrases (`-38 dB`, `2.5:1`, `-16 dB` max reduction)
   - **Noise Gate**: Close `-40.0 dB`, Open `-35.0 dB`, Attack `25 ms`, Hold `200 ms`, Release `150 ms`
   - **Noise Suppression**: `SpeexDSP` (`-30 dB`) or `RNNoise` neural speech denoising
   - **3-Band Equalizer**: Low (`100 Hz`), Mid (`1 kHz`), High (`5 kHz`) — including OBS Broadcast Polish (`0.0 / -0.5 / +1.0 dB`)
   - **De-Esser**: Split-band dynamic sibilance control (`4–10 kHz`, default `6.5 kHz`)
   - **Compressor**: Threshold `-18.0 dB`, Ratio `4.0:1`, Attack `6 ms`, Release `60 ms`, Output Gain `+7.0 dB`
   - **Broadcast Exciter**: APHEX-style low-end **Warmth** and upper-air **Presence** harmonic enhancer
   - **Gain**: Clean standalone make-up gain (`-30.0` to `+30.0 dB`, `+3.0 dB` in Broadcast Radio)
   - **Limiter**: Lookahead brickwall limiter (`-1.5 dB` broadcast / `-6.0 dB` default, Release `60 ms`)
4. **Multiple Scenes**: Add, duplicate, rename, delete, and switch between scenes live (clicking in the **Scenes** panel or pressing `1`–`9`), just like OBS Studio.

Recordings write crash-safe fragmented MP4 via hardware Intel VA-API (`h264_vaapi`) with automatic software `libx264` fallback, followed by **2-pass EBU R128 loudness normalization** defaulting to **`-14 LUFS`** (`-1.0 dBTP`, `LRA 11`, 48 kHz stereo `320 kbps` AAC; configurable to `-14`, `-16`, `-23 LUFS`, or `Off` in Studio Settings) and `+faststart` remuxing into `~/Videos/omacast-YYYY-MM-DD_HH-MM-SS.mp4`, with **Pause/Resume** and instant **Open** (`omaview`) / **Trim** (`omacut`) actions.

## Recording & Audio Specs

| Stage | Spec |
| --- | --- |
| **Canvas & Frame Rate** | `1920×1080` (`1280×720` optional) @ `60 FPS` (`30 FPS` optional) |
| **Video Encoder** | Hardware Intel VA-API (`h264_vaapi`, `QP 20`) with automatic `libx264` (`veryfast`, `CRF 20`, `yuv420p`) fallback |
| **Container Safety** | Crash-safe fragmented `.part.mp4` capture finalized with `-movflags +faststart` |
| **Audio Capture & Codec** | `48 kHz` stereo float PipeWire/PulseAudio mixer → `48 kHz` stereo `320 kbps` AAC |
| **Voice Compression** | `4.0:1` ratio, `-18.0 dB` threshold, `6 ms` attack, `60 ms` release, `+7.0 dB` output gain, `-6.0 dB` lookahead brickwall limiter |
| **Loudness Normalization** | 2-pass EBU R128 (`loudnorm`) to **`-14 LUFS`** (`-1.0 dBTP` true peak, `LRA 11`, linear pass; configurable to `-14`, `-16`, `-23 LUFS`, or `Off`) |

## Addable Sources (`A` or `+ Add`)

- **Desktop Audio**: Capture default system/browser `.monitor` output or any PipeWire sink monitor with optional DSP filters.
- **Window Capture**: Live window picker over Wayland `zwlr_foreign_toplevel_manager_v1` + `hyprland_toplevel_export_manager_v1`.
- **Screen / Region Capture**: Add another display or pick a custom screen region.
- **Image Overlay**: Drop or pick `.png`, `.jpg`, `.jpeg`, `.webp`, or `.svg` slides directly onto the canvas.
- **Media Clip**: Play `.mp4`, `.webm`, `.mkv`, `.mov`, `.mp3`, or `.wav` clips with Play/Pause, Restart, and Loop controls.
- **Text / Lower Third**: Styled title and subtitle banner rendered identically in preview and recorded MP4.
- **Extra Webcam / Microphone**: Add secondary cameras or audio inputs.

## Requirements

Omacast targets **Omarchy / Arch Linux on Hyprland** (any wlroots-based Wayland compositor should mostly work; X11 and GNOME/KDE are not supported).

```bash
sudo pacman -S --needed cmake qt6-base qt6-declarative qt6-multimedia qt6-svg \
  wayland libpulse speexdsp rnnoise ffmpeg slurp
```

Optional: Intel VA-API drivers (`intel-media-driver`) for hardware H.264 encoding; without them Omacast falls back to `libx264`. On Omarchy, `omarchy-capture-region`, `omaview`, and `omacut` are used when present.

## Build, Test & Install

```bash
./bin/build
./bin/test -V
./bin/install
```

`./bin/install` builds, installs to `~/.local`, and symlinks `~/.config/omacast/studio.json` to `config/studio.json` in this repo so all scenes, masks, audio filters, and studio settings automatically save on exit and sync cleanly across Home and Office PCs via `git push` / `git pull`.

## Headless CLI

```bash
omacast status [--json]       # Show saved studio configuration, -14 LUFS loudness target, and sources
omacast devices [--json]      # List microphones, desktop outputs, cameras, displays, and windows
omacast check [--json]        # Verify FFmpeg, VA-API/x264/AAC encoders, loudnorm filter, Wayland capture, and output folder
omacast preset reset [--json] # Restore the default 3-source studio (screen, webcam, 4:1 filtered mic, -14 LUFS)
omacast skill install         # Install the agent skill (skills/omacast/SKILL.md) under ~/.config/agents/skills/omacast/
```

## Keyboard Shortcuts

| Key | Action |
| --- | --- |
| `Space` | Start, pause, or resume recording |
| `S` | Stop and save MP4 recording |
| `A` | Open Add Source dialog |
| `1`–`9` | Switch active scene |
| `F` | Toggle 10-stage Audio Filters drawer |
| `M` | Mute or unmute active audio source |
| `V` | Show or hide selected source |
| `L` | Lock or unlock selected visual layer |
| `Delete` | Remove selected source |
| Drag handle | Resize, keeping the source's shape |
| `Shift` + drag handle | Resize freely |
| `Alt` + drag handle | Crop the source (like OBS Studio) |
| `Ctrl` + drag | Disable edge/corner snapping (like OBS Studio) |
| `Ctrl+,` | Open Studio Settings |
| `?` / `F1` | Show or hide keyboard shortcuts |
| `Escape` | Close active drawer or popup |
| `Q` / `Ctrl+Q` | Quit |

## Contributing

Issues and pull requests are welcome; see [CONTRIBUTING.md](CONTRIBUTING.md). Everyone taking part is expected to follow the [Code of Conduct](CODE_OF_CONDUCT.md). Please report security problems privately as described in [SECURITY.md](SECURITY.md).

## License

[MIT](LICENSE) © 2026 Benjamin L. Stewart. Starter files come from the Omarchy app templates (MIT, © David Heinemeier Hansson). Third-party components and their licenses are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

"Omarchy" is a trademark of its respective owner and is used here only to describe compatibility.
