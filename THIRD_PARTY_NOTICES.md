# Third-party notices

Omacast's own code is MIT-licensed (see [LICENSE](LICENSE)). It includes or uses the following third-party components, each under its own license.

## Included in this repository

| Files | Project | License |
| --- | --- | --- |
| `protocols/wlr-screencopy-unstable-v1.xml` | wlr-protocols, © 2018 Simon Ser | MIT-style (notice in file) |
| `protocols/wlr-foreign-toplevel-management-unstable-v1.xml` | wlr-protocols, © 2018 Ilia Bozhinov | MIT-style (notice in file) |
| `protocols/hyprland-toplevel-export-v1.xml` | hyprland-protocols, © 2022 Vaxry | BSD-3-Clause (notice in file) |
| `protocols/xdg-output-unstable-v1.xml` | wayland-protocols, © 2017 Red Hat Inc. | MIT-style (notice in file) |
| Starter files from the Omarchy app templates | Omarchy, © David Heinemeier Hansson | MIT |

The copyright and permission notices inside each protocol file are kept unchanged and apply to that file.

## Linked at build/run time (not included)

| Library | License | How it is used |
| --- | --- | --- |
| Qt 6 (Core, Gui, Qml, Quick, Multimedia, Svg, DBus, …) | LGPL-3.0 | Dynamically linked |
| SpeexDSP | BSD-3-Clause | Dynamically linked (noise suppression) |
| RNNoise | BSD-3-Clause | Dynamically linked (neural noise suppression) |
| libpulse | LGPL-2.1 | Dynamically linked (audio capture) |
| libwayland-client | MIT | Dynamically linked |

## Called as separate programs (not linked)

FFmpeg (LGPL/GPL depending on how it was built; distribution builds usually include GPL components such as libx264), slurp (MIT), and on Omarchy `omarchy-capture-region`, `omaview`, and `omacut`. Omacast runs these as external commands, so their licenses do not apply to Omacast's source code.
