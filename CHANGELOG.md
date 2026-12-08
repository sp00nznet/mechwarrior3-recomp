# Changelog

All notable changes to this project. Format: [Keep a Changelog](https://keepachangelog.com/en/1.1.0/);
versions follow [SemVer](https://semver.org/).

## [Unreleased]

## [0.1.0] - 2026-12-07

The project starts over on the right binary and today's pcrecomp, and runs:
the intro, the menus, Instant Action, the mech walking on scripted input.

### Added
- In a mission: the intro movies, the main menu, pilot entry, Instant Action
  on Big Lake and the mech walking, turning and twisting its torso on a
  script, at about 30 fps on Windows' software renderer (WARP) in a netlab
  VM. The game's DirectDraw 4 / Direct3D 6 goes to pcrecomp's `gpu3d/d3d6`
  on Direct3D 11 (`d3d6_attach` after its `DirectDrawCreate`); its exclusive
  full screen stays in a window there (pcrecomp #266, 41d658b, shared
  with the Crimson Skies and Recoil recomps).
- The remaster: pcrecomp's presenter on the game's window (resizable,
  F11/Alt+Enter, F10, `mw3.ini`), the window's size passed to gpu3d (the
  game answers `WM_WINDOWPOSCHANGED` itself, so `WM_SIZE` never comes);
  `--classic` for the original path. The pad is the game's own DirectInput
  joystick support.
- `--wav FILE` (`src/runtime/sound.c`): what the game plays through
  DirectSound, mixed at each buffer's Play into a WAV, so a muted run proves
  its sound.
- Test hooks: `--script FILE` (timed keys, mouse, clicks and screenshots
  through native32's synthetic DirectInput), `--shot`, `--fps`, `--env`,
  `--d3d6-log`, `--` for the game's own arguments (`-nofmv`);
  `tools/vm.sh` and `tools/vmrun.ps1` run a build on the netlab VM's
  desktop.
- Release files: `Setup.cmd -GameDir <drive, image or folder> -Yes` in the
  house pattern (recomp-launcher's `RECOMP_LAUNCHER=1`, pcrecomp cloned
  beside the repo as `pcrecomp`, the Build Tools offered, a folder holding
  the `.iso`/`.mdf`, the `MechWarrior 3` shortcut), `setup.sh` (no build
  there yet), `launcher/launcher.json` and the installer workflow. Proven
  from a fresh clone on the test VM (`RECOMP_LAUNCHER=1`, an `.iso`, pcrecomp
  `main` 41d658b, cloned by Setup): exit 0 in about 9 minutes, and that
  build reaches the main menu and walks the mech in Instant Action.
- The whole of `Mech3.exe` recompiled to C with pcrecomp `main`
  (`disasm32`, `generate`, `lift32`): 17,719 catalogued functions, 17,727
  lifted, 0 lift errors, 2.88M lines in 45 files (the first pass, on older
  pcrecomp: 15,930).
- A 32-bit host on pcrecomp `native32` (`src/runtime/host.c`) that maps
  Mech3.exe, binds its imports to the real Windows, DirectX and MFC42 DLLs
  and runs only lifted code. `--run`, `--game`, `--watchdog`,
  `--native-trace`, `--callbacks`.
- `tools/gamefiles.py`: the game from a CD, a folder, an ISO or a raw
  MDF/BIN (2352 or 2448-byte sectors), unpacked from the InstallShield cab
  with no installer and no registry.
- `tools/catalog.py`: the function catalog from pcrecomp `disasm32` alone.
- `Setup.cmd` / `tools/setup.ps1`: checks and offers to install the
  prerequisites, unpacks the disc, catalogs, lifts, builds and leaves a
  shortcut.
- `tools/conformance.py` and `conformance.json`: boot milestones and lift
  health against a committed baseline. A regression fails the run.
- CI (build checks without the game), a recomp-netlab recipe,
  `docs/architecture.md`, ROADMAP, CONTRIBUTING and NOTICE.

- First `--run`: the lift boots through the CRT, MFC's `AfxWinMain` and the
  game's `InitInstance`, reads its options, opens its window, enumerates
  Direct3D and every subsystem init passes. It stops in the first
  DirectDraw surface `Unlock`, inside NVIDIA's driver, under Windows'
  16-bit DirectDraw emulation (ROADMAP).
- Host fixes found on the way: MFC42's own `GetModuleFileNameA` answers for
  the guest's handle; the game folder is the CD drive; the installer's
  `InstallOptions` key comes from HKCU; the Indeo 5 codec is installed for
  the process (sent DRV_LOAD/DRV_ENABLE once, and an opened instance for
  messages that come with id 0, as POD's `indeo.c` does); the guest gets its
  own `lpCmdLine`; stderr is unbuffered and a fault names its module.

### Changed
- **The game is `Mech3.exe`, not `HSBR.exe`.** v0.1 catalogued and lifted
  `HSBR.exe` from the disc root, which is the Hasbro launcher (no DirectX
  imports, mostly resources). The game is inside `data1.cab`
  ([docs/architecture.md](docs/architecture.md)).
- pcrecomp is a sibling checkout (`..\pcrecomp`, an older `..\tools`, or
  `PCRECOMP`), as in every other port, instead of a vendored copy in
  `tools/pcrecomp`.

### Removed
- IDA from the build path: `config/functions.json`, `config/ida_names.txt`,
  `docs/IDA_BOOTSTRAP.md`.
- Everything derived from the game binary that was committed:
  `config/`, `analysis/pe_analysis.json`, `analysis/vtables.json`,
  `analysis/phase1_codegen.json`. These are now gitignored. They stay in
  earlier history, which was not rewritten.
- The old `run_pipeline.py`, `CMakeLists.txt` and `src/recomp/recomp_types.h`.

## 0.0.1 - 2026-05-31 (never tagged; it was called 0.1.0 then)

### Added
- First scaffold: IDA-seeded function discovery, a lift of `HSBR.exe` (2,805
  functions) that compiled as a static library. Superseded by the above.
