# Omacast

![Omacast](screenshot.png)

A single-window screen, webcam, and filtered-microphone recording studio built natively for Omarchy Linux — with zero floating docks.

## Default Studio Workflow

Omacast opens straight into a ready-to-record `1920×1080` @ `60 FPS` studio scene (and can be snapped back at any time with **Reset Default Studio**):

1. **Screen Capture** (`locked` background layer, `0,0 1920×1080`): Native Wayland capture via `zwlr_screencopy_manager_v1` (with `QScreenCapture` fallback), supporting monitor selection (`HDMI-A-1`, `HDMI-A-2`) and screen region picking (`omarchy-capture-region` / `slurp`).
2. **Webcam PiP** (bottom-right overlay, `1440,740 440×310`, adjustable crop): Auto-selects `C922 Pro Stream Webcam` (or the default camera) using smooth `30 FPS` `MJPG`/`NV12` capture with drag, corner-resize, and quick corner-snap buttons.
3. **Microphone** (48 kHz PipeWire/PulseAudio input): Auto-selects `Shure MV7` (or the default non-monitor input) preloaded with a real-time 5-stage DSP chain:
   - **Noise Gate**: Close `-40.0 dB`, Open `-35.0 dB`, Attack `25 ms`, Hold `200 ms`, Release `150 ms`
   - **Noise Suppression**: `SpeexDSP` (`-30 dB`) or `RNNoise` neural speech denoising
   - **3-Band Equalizer**: Low `+2.0 dB` (100 Hz), Mid `0.0 dB` (1 kHz), High `0.0 dB` (5 kHz)
   - **Compressor**: Threshold `-18.0 dB`, Ratio `4.0:1`, Attack `6 ms`, Release `60 ms`, Output Gain `+7.0 dB`
   - **Limiter**: Lookahead brickwall threshold `-6.0 dB`, Release `60 ms`

Recordings write crash-safe fragmented MP4 via hardware Intel VA-API (`h264_vaapi`) with automatic software `libx264` fallback and `+faststart` remuxing into `~/Videos/omacast-YYYY-MM-DD_HH-MM-SS.mp4`, with **Pause/Resume** and instant **Open** (`omaview`) / **Trim** (`omacut`) actions.

## Addable Sources (`A` or `+ Add`)

- **Desktop Audio**: Capture default system/browser `.monitor` output or any PipeWire sink monitor with optional DSP filters.
- **Window Capture**: Live window picker over Wayland `zwlr_foreign_toplevel_manager_v1` + `hyprland_toplevel_export_manager_v1`.
- **Screen / Region Capture**: Add another display or pick a custom screen region.
- **Image Overlay**: Drop or pick `.png`, `.jpg`, `.jpeg`, `.webp`, or `.svg` slides directly onto the canvas.
- **Media Clip**: Play `.mp4`, `.webm`, `.mkv`, `.mov`, `.mp3`, or `.wav` clips with Play/Pause, Restart, and Loop controls.
- **Text / Lower Third**: Styled title and subtitle banner rendered identically in preview and recorded MP4.
- **Extra Webcam / Microphone**: Add secondary cameras or audio inputs.

## Build, Test & Install

```bash
./bin/build
./bin/test -V
cmake --install build --prefix ~/.local
```

## Headless CLI

```bash
omacast status [--json]       # Show saved studio configuration and sources
omacast devices [--json]      # List microphones, desktop outputs, cameras, displays, and windows
omacast check [--json]        # Verify FFmpeg, VA-API/x264/AAC encoders, Wayland capture, and output folder
omacast preset reset [--json] # Restore the default 3-source Shure MV7 studio preset
omacast skill install         # Install the omacast agent skill under ~/.config/agents/skills/omacast/
```

## Keyboard Shortcuts

| Key | Action |
| --- | --- |
| `Space` | Start, pause, or resume recording |
| `S` | Stop and save MP4 recording |
| `A` | Open Add Source dialog |
| `F` | Toggle 5-stage Audio Filters drawer |
| `M` | Mute or unmute active audio source |
| `V` | Show or hide selected source |
| `L` | Lock or unlock selected visual layer |
| `Delete` | Remove selected source |
| `Ctrl+,` | Open Studio Settings |
| `?` / `F1` | Show or hide keyboard shortcuts |
| `Escape` | Close active drawer or popup |
| `Q` / `Ctrl+Q` | Quit |
