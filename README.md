# Plumbob-cpp

**The Sims 1, rebuilt for today's computers and then for yesterday's computers.**

*Plumbob-cpp* is a C++-rewrite of [Plumbob Engine](https://github.com/testinglol/plumbob-engine) by testinglol, targeted at older platforms. Currently supported: PS2 (WIP), Portmaster-compatible handheld consoles (R36S, anything with GLES 1.1 support).

## What it is

Plumbob-cpp is an architecturally-matched port of Plumbob Engine with some features turned off and some extra optimizations, targetted at being able to run on older consoles where the dotnet runtime is either unavailable or too resource-intensive:

- Baseline: Thanks to some optimizations (and the lack of the .NET runtime), the baseline memory usage for a loaded lot is about 400MBs vs the 1.4GB on upstream. Decorative plants around the lot are disabled, as are the two-stories and basement capabilities. Sound, code plugins and some screens (camera/album, etc) are not yet ported, but will be at some point. A GL1 renderer is added, which should allow porting back to some older platforms (BeOS, OS 9, etc).

- Playstation 2: No .NET support is available for MIPS, and if it were the minimum memory usage would be about 1GB too high for the PS2's 32MB. So on that platform only the base game is exported, voxel lightning is disabled, as are the plugin system, support for downloaded content, and the textures/models are prebaked into the format the Graphics Synthesizer expects, most of the time at half-resolution (which does not really matter at 640x442). Plus some rendering functions (sim posing) are offloaded to the VU1. A lot of textures/models/animations are loaded in and out of memory as needed since we don't necessarily have an HDD to swap in and out of, and a custom allocator separates small and large memory requests to minimze fragmentation.

- Portmaster: .NET is available for aarch64, but most handheld consoles have barely 1GB of RAM and no Vulkan support, so this port disables texture filtering, terrain detail, anti-aliasing, and the renderer is replaced by a GLES1.1 equivalent.

The submodule `plumbob-upstream` always points at the reference version of Plumbob that this repo reimplements, and is necessary for building the desktop platform as it is the source of the shaders.

## What it is not

Plumbob-cpp is not a replacement for Plumbob Engine. It will always track behind a couple of versions (currently adapts 0.9.9 while upstream is on 0.10.0), will probably not be save-compatible, and is just generally a more limited version of upstream, as is necessary for lesser consoles. Some optimizations, if possible, will be backported and contributed upstream. It is very possible that the Plumbob-specific extensions (Seasons, Lighting, SmartFreeWill) will never be available here.

Put simply: if you're using a PC made any time in the last 10 years, you are in the wrong place and should be using Plumbob. Optimally some of the platforms currently supported by Plumbob-cpp (mainly Portmaster) should eventually be able to run Plumbob upstream with some optimizations as well.

# How to use

## PS2

TODO: writeup

The PS2 port requires a pre-baking process that transforms the textures and models into a format more easily consumable by the Graphics Synthesizer, and reduces the quality of them to fit into the 32MB of RAM + 4MB of VRAM. This process generates an ISO that has only been tested on the PCSX2 emulator, not on hardware.

## Portmaster

Download the latest release on Github, copy the .zip file to [your OS's autoinstall folder](https://portmaster.games/installation/installing-ports/#option-2-offline-installation), open PortMaster, then copy the Sims installation folder to `/roms/ports/plumbob/game` on your SD card.

Controls:

| Button | Action |
|---|---|
| Left stick | Move the pointer |
| Right stick / D-pad | Scroll the view |
| Bottom face button | Left click (hold and move to drag) |
| Right face button | Right click |
| Top face button | Cancel / close (Esc) |
| Left face button | Select the next Sim |
| L1 / R1 | Zoom out / in |
| R3 | Confirm a message, or centre on the selected Sim |
| Start | Pause / resume |
| Select | Raise / lower walls |
| Select + Start | Quit (asks first) |

L2, R2 and L3 do nothing. To change game speed, rotate the view or change floors, click the on-screen buttons with the pointer.

Face buttons are listed by position because A, B, X and Y labels differ between handhelds.

# Credits

Original code: [testinglol](https://github.com/testinglol/plumbob-engine)

C++ port: Claude Sonnet 5.6

Testing: kouta-kun

Just like Plumbob, Plumbob-cpp is free software under the [GNU General Public License v3](LICENSE).

<sub>Plumbob-cpp is an independent engine reimplementation and is not affiliated with, endorsed by, or sponsored by Electronic Arts Inc. or Maxis or testinglol. All trademarks belong to their respective owners.</sub>
