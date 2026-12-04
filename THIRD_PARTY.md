# Runtime and source notices

PlanetProcessing uses Qt Core, Gui, Widgets and QPA platform plugins from Qt 6.8.3. Copyright The Qt Company Ltd. and other contributors. The application loads the shared Qt libraries at runtime. The Qt build is available from the [Qt 6.8.3 source archive](https://download.qt.io/archive/qt/6.8/6.8.3/single/). See the accompanying files in `licenses` and the [Qt licensing documentation](https://doc.qt.io/qt-6/licensing.html).

The Windows build uses Microsoft Visual C++, OpenMP, DirectX shader compiler runtime components, Windows Imaging Component and Windows SDK interfaces. The redistributable components are subject to their respective Microsoft terms.

Hot-pixel detection and its frame types come from PlanetCapture. Copyright (c) 2026 PlanetCapture contributors. The original MIT notice is included in `licenses/PlanetCapture-MIT.txt`. Stacking and enhancement algorithms were migrated from the local SunMoonPlanetStack and SolarTimeLab projects. The stack project's original algorithm references are retained in its source directory.

PlanetProcessing performs the six applications' workbench operations with its bundled processors. Some video containers and animation export use the optional FFmpeg and FFprobe tools.

The ephemeris panel uses Astronomy Engine v2.1.19 by Don Cross. See [Astronomy Engine](https://github.com/cosinekitty/astronomy/tree/v2.1.19) and `licenses/Astronomy-Engine-MIT.txt`. Jupiter and Saturn use additional rotation-system constants from the [NMSU planetary constants tables](https://atmos.nmsu.edu/jsdap/encyclopediawork.html).

The script processor embeds Lua 5.4.8. See [Lua](https://www.lua.org/) and `licenses/Lua-MIT.txt`.

The Drizzle kernel reconstruction and subpixel phase-coverage recommendation are adapted from [AstroDrizzle Studio](https://github.com/Fluorine7/AstroDrizzle-Studio/blob/1e3857a09c58ec51e65f26236f1755784f00cad8/core/drizzle.py). Copyright (c) 2026 Fluorine7. The original MIT notice is included in `licenses/AstroDrizzle-Studio-MIT.txt`.
