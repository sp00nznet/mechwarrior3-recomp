# MechWarrior 3: Static Recompilation

Static recompilation of **MechWarrior 3** (Zipper Interactive / MicroProse /
Hasbro Interactive, 1999), from its shipping Win32 executable to native C that
builds on Windows 10 and 11. `Mech3.exe` is lifted whole, and a 32-bit host
runs it with the real Windows, DirectX and MFC42 DLLs; its Direct3D 6 is drawn
by pcrecomp's `gpu3d` on Direct3D 11, so it runs on any GPU and on Windows'
software renderer (WARP). No emulator, no wrapper DLLs.

Built on the [pcrecomp](https://github.com/sp00nznet/pcrecomp) toolchain.
Generated source is **not** distributed: you bring your own disc and the
pipeline rebuilds everything locally.

The first MechWarrior (Dynamix / Activision, 1989, DOS) is recompiled in
[mechwarrior1-recomp](https://github.com/sp00nznet/mechwarrior1-recomp).

![Instant Action on Big Lake, drawn by gpu3d on Direct3D 11 (Windows' software renderer, in a VM)](docs/screenshots/instant-action.png)

## What the remaster adds

- **Its window**: the game's exclusive 640x480 full screen kept in a
  resizable window instead; borderless fullscreen on F11 or Alt+Enter, an F10
  settings menu, its place remembered in `mw3.ini` beside the program:
  pcrecomp's shared presenter on the game's own window.
- **Direct3D 6 on Direct3D 11**: the game's DirectDraw 4 / Direct3D 6 calls
  answered by pcrecomp's `gpu3d/d3d6`, so it needs no 16-bit display mode,
  no Direct3D 6 driver and no wrapper (DDrawCompat, dgVoodoo).
- **The movies**: Indeo 5, played by the codec the game ships, installed for
  the process only (Windows has had no Indeo for years).
- **A pad**: the game's own joystick support, through DirectInput (an Xbox pad
  is a DirectInput joystick on Windows; its triggers share one axis there).
  Not yet tried on a real pad.

`--classic` leaves the window alone and draws through Windows' own
DirectDraw, as the original did (see Status).

Not yet: **any resolution with Hor+**. The 3D is the game's 640x480 picture
scaled to the window. The game has three fixed modes (640x480, 800x600,
1024x768, in its Options) and a camera with a horizontal and a vertical field
of view of its own; a widescreen view needs both a wider mode and a wider
horizontal FOV ([ROADMAP.md](ROADMAP.md)).

![The intro](docs/screenshots/intro.png)

![The main menu](docs/screenshots/main-menu.png)

![Scripted input, left to right and down: the start; legs turned left; the torso twisted right by the mouse; the throttle up, 40 m walked](docs/screenshots/walk.png)

## Getting Started

You need **your MechWarrior 3 CD** (in a drive, or as an `.iso` or `.mdf`
image, or an installed copy), Windows 10 or 11, and about 3 GB free. Nothing
from the game is in this repository or downloaded for you.

### The installer

Download the installer from the
[latest release](https://github.com/sp00nznet/mechwarrior3-recomp/releases/latest)
and run it. It asks for your disc (the drive, a folder holding its `.iso` or
`.mdf`, or an installed copy), downloads this repository and pcrecomp, and
builds them with the setup script below, so the result is the same.

### The setup script

1. Download this repository (the green **Code** button, then **Download ZIP**)
   and unzip it somewhere with 3 GB free.
2. Double-click **`Setup.cmd`**.
3. Play with the **`MechWarrior 3`** shortcut in that folder.

The script checks for Python 3.10+ (`pefile`, `capstone`), git and the Visual
Studio 2022 C++ tools and **asks** before installing any of them. It clones
pcrecomp beside the repo as `pcrecomp` (`main`; an existing `..\tools`
checkout or `PCRECOMP` is used instead), finds the disc (a drive holding it,
or asks; `Setup.cmd -GameDir D:\MW3.mdf` skips the question, `-Yes` answers
every install question), unpacks it into `game\` without running its
installer, catalogs, lifts and builds `build\mw3.exe`: 20 to 40 minutes the
first time. A rerun skips finished steps; if it stops, it says why, with the
details in `setup.log`. `setup.sh` (Linux, macOS) only says there is no build
there yet.

### By hand

Prerequisites: **Python 3.10+** with `pefile` and `capstone`, **Visual Studio
2022** (or its Build Tools) with *Desktop development with C++*, which brings
CMake and Ninja. These are the commands Setup runs.

```bat
:: 0. the toolkit, beside this repo
git clone https://github.com/sp00nznet/pcrecomp ..\pcrecomp
set PCRECOMP=%CD%\..\pcrecomp
py -3 -m pip install --user pefile capstone

:: 1. your disc -> game\   (a drive, a folder, an .iso or an .mdf)
py -3 tools\gamefiles.py D:\path\to\MW3.mdf

:: 2. the function catalog -> work\functions.json
py -3 tools\catalog.py
::   [*] Functions: 17719  (thunks=275, leaves=6836)
::   [*] Byte coverage: 1,690,131 / 1,785,344 (94.7% of code range)

:: 3. the lift -> src\recomp\gen\
py -3 run_lift.py
::   lifted 17727   errors 0   no terminator 65
::   2,877,428 lines of C in 45 files

:: 4. the host -> build\mw3.exe
set CMAKE_ARGS=-DPCRECOMP=%PCRECOMP%
build.cmd

:: 5. play
build\mw3.exe --run
```

The usual trip-ups:

- **`python` opens the Microsoft Store.** That is the Store's placeholder.
  Use `py -3`, or turn off the alias under *Settings > Apps > Advanced app
  settings > App execution aliases*.
- **A tool installed but "not found".** PATH changes reach new windows only:
  open a new terminal.
- **`build.cmd` uses the 64-bit-hosted x86 compiler** (`amd64_x86`): the
  32-bit `cl.exe` runs out of heap on a 400-function chunk.

## Usage

```
build\mw3.exe                       map Mech3.exe and bind its imports, then stop
build\mw3.exe --run                 play (in a window; F10 settings, F11 fullscreen)
build\mw3.exe --run -- -nofmv       everything after -- goes to the game (-nofmv: no movies)
build\mw3.exe --run --classic       the original: Windows' DirectDraw, no window, no presenter
build\mw3.exe --run --watchdog 30   ...and stop after 30 s with a report of where it is
build\mw3.exe --game D:\mw3         use an install somewhere other than game\
```

For tests (`tools/vm.sh` runs them on a netlab VM): `--script FILE` (timed
keys, mouse moves, clicks and screenshots through native32's synthetic
DirectInput), `--shot S FILE.bmp`, `--wav FILE` (what the game plays, mixed
into a WAV, so a muted run proves its sound), `--fps`, `--d3d6-log`,
`--native-trace`, `--callbacks`. The game writes its own log to
`game\mech3.out` and reopens stderr as `game\mech3.err`.

## Status

**v0.1.0, pre-alpha.** The recompiled game plays its intro, reaches the main
menu and goes through Instant Action into a mission, where the mech walks,
turns and twists its torso on scripted input, at about 30 fps on Windows'
software renderer in a VM; its sound is proven by a muted run's WAV. It has
**not been played by a person on a real GPU yet**. It builds from pcrecomp
`main` (41d658b or later).

| Stage | State |
|---|---|
| Identify the binary | `Mech3.exe` (VC6 + MFC42, DirectX 6, no protection). `HSBR.exe` on the disc root is the Hasbro launcher ([docs/architecture.md](docs/architecture.md)) |
| Game files | unpacked from your disc, ISO or MDF by `tools/gamefiles.py`, with no installer and no registry |
| Function catalog (`disasm32`, no IDA) | 17,719 functions, 94.7% of the code bytes, about 2 minutes |
| Lift (`run_lift.py`) | **whole program**: 17,727 functions, 0 lift errors, 2.88M lines of C in 45 files |
| Host (`build/mw3.exe`, 32-bit, pcrecomp `native32`) | all 472 imports bound (454 to the real DLLs, 18 shimmed), 0 unresolved |
| Display | DirectDraw 4 / Direct3D 6 through pcrecomp `gpu3d/d3d6` on Direct3D 11. The game's full screen kept in a window, its z-buffer and its depth clear come from pcrecomp #266 (41d658b, shared with the Crimson Skies and Recoil recomps); Setup says so if your pcrecomp predates it. Tested only on WARP (Microsoft Basic Render Driver) in a netlab VM: ~600 draws, ~1,000 triangles, ~30 fps in a mission |
| Movies | Indeo 5 intro and briefings play (15 fps, the movies' own rate) |
| Menus | main menu, pilot entry, Instant Action setup, the briefing map, Launch: driven by scripted mouse and keys |
| In a mission | Instant Action, Big Lake: the cockpit, the HUD, the town, the sky; the legs turn, the torso twists, the throttle walks the mech (40 m in 8 s) |
| Window | pcrecomp's presenter: resizable, F11/Alt+Enter, F10, `mw3.ini`; the 3D is the 640x480 picture scaled, **no Hor+ yet** |
| Sound | DirectSound, the game's own mixing; a muted run's `--wav` tap holds the menu clicks and the mission's sound. Movie audio streams and is not in the tap |
| Pad | the game's own DirectInput joystick support; not tried on a real pad |
| `--classic` | the original path (Windows' DirectDraw): before the shared layer it stopped at the first surface `Unlock` (16-bit mode, NVIDIA's driver); not retried since |
| Setup | proven from a fresh clone (105f8a5) on the test VM as recomp-launcher runs it (`RECOMP_LAUNCHER=1`, `-Yes`, `-GameDir` a folder holding `MW3.iso`): Setup cloned pcrecomp `main` (41d658b) itself, unpacked the image, catalogued, lifted (0 errors), built and made the shortcut in about 9 minutes, exit 0; that build reaches the main menu and, on a script, walks the mech in Instant Action (~36 fps on WARP) |
| Not tried | the campaign, multiplayer, force feedback (`IFORCE2.dll`) |

Conformance (`tools/conformance.py`, figures in `conformance.json`) still has
the first lift's baseline; its run milestones need a display.

## Screenshots

`fresh-clone.png`: the build a fresh Setup made on pcrecomp `main`, left to right and down: the main menu; Instant Action; the legs turned; the throttle up, 37 m walked.

`docs/screenshots/`: all from netlab's test VM (WARP, no GPU), taken by
`--script` through gpu3d.

## What is not in this repo

The game, and anything made from it. `game/` (your install), `work/` (the
catalog and the lift statistics) and `src/recomp/gen/` (the lifted C) are
built on your machine and gitignored. See [NOTICE](NOTICE).

## Building from source

Steps 2 to 4 above are the whole build. On a machine with
[recomp-netlab](https://github.com/sp00nznet/recomp-netlab), `netlab build
mechwarrior3-recomp` compiles on the farm instead (recipe
`projects/mechwarrior3-recomp.env`). The lifted C goes over, and the game does
not.

[docs/architecture.md](docs/architecture.md) explains how the parts fit.

## Contributors

See [CONTRIBUTING.md](CONTRIBUTING.md). No outside contributions yet.

## License

MIT for what is ours (the host, the tools, the docs): [LICENSE](LICENSE).
MechWarrior 3 itself is not covered, and lifted code carries the original's
licence, not this one: [NOTICE](NOTICE).
