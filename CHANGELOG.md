# Changelog

All notable changes to this project are documented here. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and versions follow [Semantic Versioning](https://semver.org/).

## [Unreleased]

### Added
- 2-pass EBU R128 loudness normalization (`loudnorm`) during MP4 finalization, defaulting to `-14 LUFS` (`-1.0 dBTP`, `LRA 11`, 48 kHz stereo `320 kbps` AAC) with `-14`, `-16`, `-23 LUFS`, and `Off` options in Studio Settings and an Audio Mixer loudness badge.
- `targetLufs` persisted in `studio.json`, exposed in `omacast status [--json]`, and verified via `loudnorm` filter check in `omacast check [--json]`.

## [0.1.0] - 2026-12-05

First public release.

### Added
- Single-window studio: screen/region capture, webcam picture-in-picture, filtered microphone, desktop audio, window capture, image overlays, media clips, and text/lower thirds.
- 5-stage voice preset (noise gate, SpeexDSP/RNNoise suppression, 3-band EQ, compressor, limiter).
- Crash-safe fragmented MP4 recording with VA-API H.264 and libx264 fallback, pause/resume.
- Headless CLI (`omacast status|devices|check|preset reset|skill install`).
- English and Danish translations.
- Agent skill kept as `skills/omacast/SKILL.md` and built in; `omacast skill install` copies it.

### Changed
- Device auto-selection uses the system's default microphone and camera instead of specific hardware models; saved configs with the old `auto_mv7` id are migrated to `auto_mic` automatically.

[0.1.0]: https://github.com/bnleez1/omacast/releases/tag/v0.1.0
