## About

EasyRA Player is an unofficial fork of EasyRPG Player built for experimental RetroAchievements support, and is not affiliated with the EasyRPG team.

## How it works

During gameplay, EasyRA exposes game values such as switches, variables, and the current map ID as memory addresses through the EasyRPG Virtual Memory Map (EVMM). RetroAchievements' rule engine, `rcheevos`, reads these values to evaluate when an achievement should unlock.

When a condition is met, EasyRA displays an unlock pop-up. Rules using `Measured` can show progress in the lower-left corner, while `Trigger` rules can display a challenge icon in the lower-right corner.

## Writing local achievements

For local testing, put the `RetroAchievements` folder inside the game folder where `Player.exe` is located and open the `achievements-dev.tsv` base file. Give each achievement an ID, title, description, and conditions, points are optional and default to zero. To add a badge, place a 64×64 PNG in the same folder and name it after the achievement ID, such as `4.png`.

In `achievements-dev.tsv`, put one condition on each row and separate the columns with tabs.

| Field | What it represents |
| --- | --- |
| `ID` | Achievement ID and condition group. `1` is Core, `1.1` is Alt 1. |
| `Title` | Achievement name displayed in the Player. |
| `Description` | Text explaining how to earn the achievement. |
| `Points` | Points awarded for unlocking the achievement. Blank defaults to `0`. |
| `Flag` | Optional rule modifier, such as `AndNext` or `Trigger`. |
| `Type` (left) | How to read the left operand, such as `Mem`, `Delta`, or `Value`. |
| `Size` (left) | Memory read size for the left operand, such as `8-bit` or `32-bit`, leave blank for `Value`. |
| `Memory` | Left operand's hexadecimal memory address or constant value. |
| `Cmp` | Operator between the operands, such as `=`, `!=`, or `>=`. |
| `Type` (right) | How to read the right operand, use `Value` for a constant. |
| `Size` (right) | Memory read size for the right operand, leave blank for `Value`. |
| `Mem/Value` | Right operand's hexadecimal memory address or constant value. |
| `Hits` | Required hit count, blank or `0` means no hit target. |

- Repeat `1` for more Core conditions. Repeat `1.1` for more conditions in Alt 1, and use `1.2` for Alt 2 and more. All Core conditions and at least one Alt group must pass when Alts are present;
- Format the `ID` column as text in your spreadsheet so `1.10` stays distinct from `1.1`. A row containing only `Close` is an optional separator;
- Fill in `Title`, `Description`, and `Points` once per achievement, those columns are optional and without a title, the Player uses `Achievement <ID>`;
- Use types such as `Mem`, `Delta`, or `Value`. Memory addresses are hexadecimal. For `Value`, leave `Size` blank and enter a decimal number or a hexadecimal number with a `0x` prefix;
- Leave `Flag` blank for a standard condition or enter a name such as `AndNext`, `PauseIf`, `Measured`, or `Trigger`. In `Hits`, enter the required hit count or leave it blank;
- You can leave blank rows between achievements to make them easier to read/create.

The normal and Debug players save local unlocks in `RetroAchievements/unlocked-achievements.txt`, one achievement ID per line. Close the Player and remove an ID from the file to reset that achievement, or delete the file to reset all local unlocks. Alts use the base ID, so unlocking through `1.2` saves `1`.

## EasyRPG Virtual Memory Map (EVMM)

The EVMM gives each supported game value a fixed address. For example, when a tool reads `0x00300000`, EasyRA looks up the current map ID in the game and returns it. Switches, variables, and battle data work the same way.

The RAIntegration Memory Inspector can also read EVMM addresses through a memory bank registered by EasyRA. This lets you inspect the values that a rule will use while the game is running. Official EasyRPG game identification and achievement sets on RetroAchievements are still pending.

The EVMM spans 0x00000000 through 0x807F7FFF, with gaps between mapped fields. RAIntegration Memory Inspector covers 0x00000000 through 0x007FFFFF

[The entire Memory Map is here](https://docs.google.com/spreadsheets/d/1wkRTkolI_NCc3PfPm31kO9hSy6Gg7lmKnq1dL9Ia9Q4/edit?usp=sharing)

## EVMM Debug Viewer

`EVMM_Debug_Viewer.exe` is an extra and optional standalone Windows tool for developers, you can run it alongside a Debug build of EasyRA to monitor game state changes in real time. The category filter lets you narrow down the feed to switches, variables, map transitions, battle events, or whatever part of the game you're currently testing.

For example, if an achievement rule relies on a switch turning on in a specific map, you can use the Viewer to verify the exact moment the map changed and the switch flipped.

## Main integration files

- **EVMM.** The header defines the addresses, and the implementation reads game values and tracks changes. [retroachievements_memory.h](src/retroachievements_memory.h) · [retroachievements_memory.cpp](src/retroachievements_memory.cpp)
- **RetroAchievements client.** Handles sign-in and connects the RAIntegration Memory Inspector to the EVMM. Game identification and loading by hash live in a separate file, though noone is curently implemented. [retroachievements.cpp](src/retroachievements.cpp) · [retroachievements_game.cpp](src/retroachievements_game.cpp)
- **Current local achievements.** The TSV loader reads rules and badges. The achievement manager runs those rules with `rcheevos` and handles unlocks and progress indicators. [achievement_dev_set.cpp](src/achievement_dev_set.cpp) · [achievement_manager.cpp](src/achievement_manager.cpp)
- **Menus and pop-ups.** These files handle the RetroAchievements menu, the achievement list, and the unlock notification. [scene_retroach.cpp](src/scene_retroach.cpp) · [scene_achievements.cpp](src/scene_achievements.cpp) · [achievement_popup.cpp](src/achievement_popup.cpp)
- **Debug Viewer.** The client sends log messages from the Player, and the standalone Windows app receives and displays them. [evmm_debug_viewer_client.cpp](src/evmm_debug_viewer_client.cpp) · [Viewer main.cpp](tools/evmm_debug_viewer/main.cpp)

## About EasyRPG Player

EasyRPG Player is a game interpreter to play RPG Maker 2000, 2003 and EasyRPG games. It uses the LCF parser library (liblcf) to read RPG Maker game data.

EasyRPG Player is part of the EasyRPG Project. More information is available at the project website: https://easyrpg.org/

## Reporting bugs or sugesting feedback

Contact me on Discord: @megav4822
Or on RetroAchievements direct messages: https://retroachievements.org/user/xMegaVx

## Documentation

Documentation is available at the documentation wiki: https://wiki.easyrpg.org


## Requirements

### minimal / required

- [liblcf] for RPG Maker data reading.
- SDL3 or SDL2 >= 2.0.14 for screen backend support.
- Pixman for low level pixel manipulation.
- libpng for PNG image support.
- zlib for XYZ image and ZIP archive support.
- fmtlib >= 6 for text formatting/coloring and internal logging.

### extended / recommended

- FreeType2 for external font support (+ HarfBuzz for Unicode text shaping).
- mpg123 for MP3 audio support.
- WildMIDI for MIDI audio support using GUS patches.
- FluidSynth for MIDI audio support using soundfonts.
- Libvorbis / Tremor for Ogg Vorbis audio support.
- opusfile for Opus audio support.
- libsndfile for better WAVE audio support.
- libxmp for tracker music support.
- SpeexDSP or libsamplerate for proper audio resampling.
- lhasa for LHA (.lzh) archive support.
- nlohmann_json for processing JSON files (required when targeting Emscripten)

The older SDL version 1.2 is still supported, but deprecated.
Please do not add new platform code for this library.


## Upstream EasyRPG builds

Up-to-date EasyRPG binaries for several platforms are available from the
upstream project's continuous integration service.

https://ci.easyrpg.org/view/Player/


## Upstream source code

EasyRPG Player development is hosted by GitHub, project files are available
in this git repository:

https://github.com/EasyRPG/Player

Released versions are also available in the EasyRPG download archive.

https://easyrpg.org/downloads/player/


## Building

### Windows x64

Install Visual Studio 2022 with the **Desktop development with C++** workload
and CMake 3.23 or newer. From the `windows` folder in the EasyRPG buildscripts,
run `build.cmd` to install the dependencies. Then open the **x64 Native Tools
Command Prompt for VS 2022** and set `EASYRPG_BUILDSCRIPTS` to the buildscripts
folder. [EasyRPG Windows build scripts](https://github.com/EasyRPG/buildscripts/tree/master/windows)

Run the following from your EasyRA Player Git checkout. CMake will build
`liblcf` as part of the Player.

```bat
set "EASYRPG_BUILDSCRIPTS=C:\path\to\buildscripts"
git submodule update --init -- external/rcheevos lib/RAInterface
```

#### Release

```bat
cmake --preset windows-x64-vs2022-release -DPLAYER_BUILD_LIBLCF=ON -DPLAYER_ENABLE_EVMM_DEBUG_VIEWER=OFF -DPLAYER_ENABLE_RAINTEGRATION=OFF
cmake --build --preset windows-x64-vs2022-release --config Release --target EasyRPG_Player_exe
```

The executable is `build/windows-x64-vs2022-release/Release/Player.exe`.

#### Debug

```bat
cmake --preset windows-x64-vs2022-debug -DPLAYER_BUILD_LIBLCF=ON -DPLAYER_ENABLE_EVMM_DEBUG_VIEWER=ON -DPLAYER_ENABLE_RAINTEGRATION=ON
cmake --build --preset windows-x64-vs2022-debug --config Debug --target EasyRPG_Player_exe EVMM_Debug_Viewer
```

Both `Player.exe` and `EVMM_Debug_Viewer.exe` are in
`build/windows-x64-vs2022-debug/Debug/`. To use the RAIntegration
Memory Inspector, place `RA_Integration-x64.dll` next to the Debug `Player.exe`.

See the [BUILDING document] for other platforms.


## Running EasyRPG Player

Run the `easyrpg-player` executable from a RPG Maker 2000 or 2003 game
project folder (same place as `RPG_RT.exe`).


## Reporting upstream EasyRPG bugs

Available options:

* File an issue at https://github.com/EasyRPG/Player/issues
* Open a thread at https://community.easyrpg.org/
* Chat with us via IRC: [#easyrpg at irc.libera.chat]


## License

EasyRPG Player is free software available under the GPLv3 license. See the file
[COPYING] for license conditions. For Author information see [AUTHORS document].

EasyRPG [Logo] and [Logo2] are licensed under the CC-BY-SA 4.0 license.


### 3rd party software

EasyRPG Player makes use of the following 3rd party software:

* [FMMidi] YM2608 FM synthesizer emulator - Copyright (c) 2003-2006 yuno
  (Yoshio Uno), provided under the (3-clause) BSD license
* [dr_wav] WAV audio loader and writer - Copyright (c) David Reid, provided
  under public domain or MIT-0

### 3rd party resources

* [Baekmuk] font family (Korean) - Copyright (c) 1986-2002 Kim Jeong-Hwan,
  provided under the Baekmuk License
* [Shinonome] font family (Japanese) - Copyright (c) 1999-2000 Yasuyuki
  Furukawa and contributors, provided under public domain. Glyphs were added
  and modified for use in EasyRPG Player, all changes under public domain.
* [ttyp0] font family - Copyright (c) 2012-2015 Uwe Waldmann, provided under
  ttyp0 license
* [WenQuanYi] font family (CJK) - Copyright (c) 2004-2010 WenQuanYi Project
  Contributors provided under the GPLv2 or later with Font Exception
* [Teenyicons] Tiny minimal 1px icons - Copyright (c) 2020 Anja van Staden,
  provided under the MIT license (only used by the Emscripten web shell)

[liblcf]: https://github.com/EasyRPG/liblcf
[BUILDING document]: docs/BUILDING.md
[#easyrpg at irc.libera.chat]: https://kiwiirc.com/nextclient/#ircs://irc.libera.chat/#easyrpg?nick=rpgguest??
[COPYING]: COPYING
[AUTHORS document]: docs/AUTHORS.md
[Logo]: resources/logo.png
[Logo2]: resources/logo2.png
[FMMidi]: http://unhaut.epizy.com/fmmidi
[dr_wav]: https://github.com/mackron/dr_libs
[baekmuk]: https://kldp.net/baekmuk
[Shinonome]: http://openlab.ring.gr.jp/efont/shinonome
[ttyp0]: https://people.mpi-inf.mpg.de/~uwe/misc/uw-ttyp0
[WenQuanYi]: http://wenq.org
[Teenyicons]: https://github.com/teenyicons/teenyicons
