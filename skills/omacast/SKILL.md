---
name: omacast
description: Inspect and manage Omacast studio presets, audio DSP filters, and device readiness from the CLI.
---

# Omacast CLI

Use `omacast` headless subcommands with `--json` when scripting or checking studio state:

- `omacast check --json` — Verify FFmpeg, VA-API/x264/AAC encoders, `loudnorm` filter, PipeWire, Wayland screencopy, and output folder.
- `omacast devices --json` — Enumerate microphones, desktop `.monitor` sinks, cameras, monitors, and windows.
- `omacast status --json` — Print the saved `studio.json` sources, filter preset (default 4.0:1 compressor), target loudness (`targetLufs`, default `-14`), canvas size, and FPS.
- `omacast preset reset --json` — Restore the default 3-source scene (Screen Capture, Webcam PiP, filtered microphone with 4.0:1 compression) and `-14 LUFS` loudness normalization.
- `omacast open` — Launch the Omacast desktop studio.
