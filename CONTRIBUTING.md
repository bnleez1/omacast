# Contributing to Omacast

Thanks for helping. Omacast is a small, unofficial community app for Omarchy/Hyprland, so changes that keep it simple and native are the easiest to accept.

## Before you start
- Please follow the [Code of Conduct](CODE_OF_CONDUCT.md).
- For anything bigger than a small fix, open an issue first so we can agree on the approach.
- Security problems: please don't open a public issue; see [SECURITY.md](SECURITY.md).

## Development
```bash
./bin/build          # configure + build (Release)
./bin/test -V        # build + run the Qt test suite (offscreen)
./build/omacast      # run from the build tree
```
Requirements are listed in the [README](README.md#requirements).

## Pull requests
- One topic per pull request, with a short description of what and why.
- `./bin/test` must pass; add or update a test for behaviour you change.
- User-facing strings go through `qsTr()` and must be added to `src/i18n/en.json` (other languages fall back to English; translations are welcome as new `src/i18n/<lang>.json` files).
- Don't add the Omarchy logo or other Omarchy/Omacom/37signals branding.
- Note user-visible changes under "Unreleased" in [CHANGELOG.md](CHANGELOG.md).

By contributing you agree that your contributions are licensed under the project's [MIT License](LICENSE).
