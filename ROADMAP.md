# Roadmap

What is next, what is deferred, and what is out of scope. What is true today
is in the README's Status section and in `docs/`.

## Next

- **pcrecomp `feat/gpu3d-gamez` on `main`.** The display depends on it (the
  game's full screen kept in a window, its z-buffer in system memory, its
  depth cleared by a `DDBLT_DEPTHFILL` blit). It is the Crimson Skies
  recomp's PR; once merged, a fresh Setup builds a playable copy from `main`.
- **Hor+ and the 3D at the window's resolution.** Today the 3D is the
  game's 640x480 picture scaled. The game has three fixed modes
  (`ZVID_640x480/800x600/1024x768`) and a camera with separate horizontal
  and vertical fields of view (`CameraSetFOV`, `h_fov`/`v_fov` in its log
  strings): a widescreen view needs a mode of the window's shape offered to
  the game, the horizontal FOV widened to match, and the 2D (HUD, menus)
  kept 4:3.
- **A person at a real GPU.** Everything so far ran on WARP in a VM, on
  scripted input.
- **The pad, proven.** The game's own joystick support should take an Xbox
  pad through DirectInput; nobody has tried. If it falls short, a pad mapped
  by the presenter (`present_pad_read`) onto native32's synthetic
  DirectInput, which today replaces the real keyboard and mouse rather than
  adding to them.
- **The campaign**: the first mission, saving and loading.
- **Movie sound in the tap.** `--wav` mixes each buffer as it is at its
  Play, so a streamed buffer (the movies' audio) is cut short.
- **Conformance** with a run: its milestones still have the first lift's
  baseline.

## Deferred

- **Force feedback** (`IFORCE2.dll`, Immersion). It is bound to the real DLL
  and left alone until a run shows it matters.
- **Multiplayer** (DirectPlay, `DPLAYX`).
- **Linux**, on win32hle or Wine. It depends on the display work first.

## Out of scope

- The Pirate's Moon expansion. It is not on this disc, and nothing here has
  looked at it.
- Crimson Skies and Recoil, the other Zipper GOS-engine games. They are their
  own repos. What carries across is a pcrecomp concern.
- Any game data in this repository, ever (CONTRIBUTING.md).
