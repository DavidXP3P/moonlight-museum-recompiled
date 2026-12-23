<h1 align="center">
  <img src=".github/logo.png" alt="Moonlight Museum Recompiled" width="800">
</h1>

<p align="center">
  <b>Play Klonoa's WonderSwan adventure natively on your PC.</b><br>
  Windows and Linux &nbsp;·&nbsp; Widescreen &nbsp;·&nbsp; Controllers &nbsp;·&nbsp; English translation &nbsp;·&nbsp; RetroAchievements &nbsp;·&nbsp; Discord
</p>

<p align="center">
  <a href="../../releases">Download</a> &nbsp;·&nbsp;
  <a href="#getting-started">Getting started</a> &nbsp;·&nbsp;
  <a href="#features">Features</a> &nbsp;·&nbsp;
  <a href="#controls">Controls</a> &nbsp;·&nbsp;
  <a href="#building-from-source">Building</a>
</p>

*Kaze no Klonoa: Moonlight Museum* came out for Bandai's WonderSwan handheld in Japan in 1999.
This project rebuilds the game as a native Windows and Linux program, with no emulator in
between. It plays like the cartridge, frame for frame: stages, bosses, story scenes and endings were
compared picture by picture with the original running in an emulator. Around the original game it adds
what you would expect from a PC version: a widescreen view, sharp or smoothed graphics, controller
support, achievements and an English translation.

> **Pre-release.** The whole game can be played from start to finish. If something looks or plays
> differently from the original, please [open an issue](../../issues) with the stage, what you did
> and, if you can, a screenshot (on Windows, also the log file, see below).

## What you need

- **Your own copy of the game.** No game files come with this project. You need a dump of the
  Japanese cartridge: `Kaze no Klonoa.ws`, 1 MB (CRC32 `80C6EF12`), raw or zipped.
- **For English (optional):** the fan translation patch *Moonlight Museum 1.1* (IPS). The
  `.zip` as downloaded works; you don't need to unpack or rename it. The game applies it each
  time it starts and never changes your ROM file.
- **A PC with Windows 10 or 11, or Linux** (64-bit). A controller is optional.

## Getting started

1. Download the package for your system and unpack it.
   - **Windows:** `moonlight-museum-recompiled-…-windows-x64.zip`
   - **Linux:** `…-linux-x86_64.AppImage`: one file, make it executable and start it. If it
     doesn't start, your system lacks FUSE 2 (`libfuse2`); take the `.tar.gz` instead, a plain
     folder that uses your system's SDL2.
2. Start `moonlight-museum-recompiled` (Windows: `moonlight-museum-recompiled.exe`).
3. On the first start the game asks for your ROM and then for the translation patch. Drop each
   file on the window, or press **Enter** to pick it. Press **Space** at the patch step to play in
   Japanese.

That's it: the game remembers your files. To pick them again, start it with `--setup`.

The game can also run from [RecompLauncher](https://recomplauncher.com), which asks for the same
two files and keeps everything in its own folder.

## Features

**The original game, exactly.** Gameplay, physics, enemies, music and timing follow the cartridge
frame by frame. Your save works like the cartridge's battery save (`.sav` beside the ROM).

**Widescreen.** On a wide window or monitor, the stage continues to the left and right of the
WonderSwan's picture instead of black bars: 16:9, 21:9, even 32:9. This includes the stages you
play with the handheld turned upright. The middle stays exactly the original picture. Optionally,
enemies in the wider view wake up early.

**Graphics.**
- Fullscreen, integer or fit scaling, window shapes from the original up to 32:9.
- LCD colours (grey, LCD green, backlit blue), a pixel grid and the LCD's afterglow.
- 16 shaders, each with a strength slider: LCD shadow, dot matrix, moonlight, CRT, curved TV, VHS
  tape, old film, comic print, pencil, mosaic, cross-stitch, Scale2x/3x/4x, xBR and soft smoothing.
- The space beside the picture: black, a blurred copy of the game, your own image, or one of five
  quietly moving scenes (night sky, dream stones, sea of clouds, moonlit sea, museum wall). You set
  their brightness and can make them stand still.

**Smooth and responsive.**
- Runs at the console's 75.47 Hz, with frame pacing options for any display.
- Input lag removed by default; set it to "Original" for the console's 2-frame delay.

**Controls.**
- Keyboard and any SDL controller, all buttons remappable; an adjustable dead zone for the stick.
  With several controllers plugged in, the one you press is the one that plays.
- Rumble when Klonoa is hit, loses a life, catches or throws an enemy, goes through a door or
  reaches the goal.
- On upright stages the picture turns and your controls keep working the same way.

**Sound.** Clean, band-limited synthesis of the WonderSwan's sound chip. Options for headphones or
the handheld's speaker, separate music and effects volume, stereo or mono, and a switch for each
sound channel.

**English translation.** Use the fan translation patch, raw or zipped, picked once or simply lying
beside the ROM. Switch between English and Japanese in the menu.

**RetroAchievements.** Log in from the menu and unlock the game's achievements (softcore). The
achievement list shows every icon, what to do for it, your progress and your points; unlocks pop up
with their icon. Your password is never saved.

**Discord.** If you like, your Discord profile shows the stage you are playing and how many dream
stones you have. It is off until you switch it on under Options > Game, and needs no login: the game
only talks to the Discord program running on your computer.

**A menu made for the couch.** The pause menu is a starry Moonlight Museum night: tabs you switch
with the shoulder buttons, held directions that repeat, button pictures for Xbox, PlayStation and
Nintendo controllers, and an on-screen keyboard for the RetroAchievements login. A quiet line below
the list says what the selected setting does. Keyboard and mouse work just as well.

**Extras.**
- Cheats: infinite health, infinite lives, frozen EX timer, moon jump.
- Wahoo mode (on the Cheats tab, just for fun): every sound effect and every instrument of the
  music plays the game's own "wahoo" voice sample instead, the notes at their pitch.
- A quick save state: F5 saves, F9 loads, and any free controller button can do it too.
- A debug menu: warp to any stage, game speed from 25 to 200 %.

## Controls

| Action | Keyboard | Controller |
|---|---|---|
| Move | Arrow keys or WASD | D-pad or left stick |
| Jump (hold to hover) | X or K | B |
| Wind bullet, throw | Z or Space | A |
| Pause | Enter | Start |
| Menu | Esc or F10 | Back |
| Fullscreen | F11 | |
| Save / load state | F5 / F9 | any free button (Options > Controls) |

## Where your files go

| Started from | Settings | Saves |
|---|---|---|
| Windows | `%APPDATA%\Moonlight Museum Recompiled\settings.ini` | beside the ROM (`.sav`) |
| Linux | `~/.config/moonlight-museum-recompiled/settings.ini` | beside the ROM (`.sav`) |
| A folder with a `portable.txt` beside the program | beside the program | `saves\` beside the program |
| RecompLauncher | its data folder | its data folder |

On Windows the game writes `moonlight-museum-recompiled.log` beside its settings. Please attach it
when you report a problem.

## Legal

This is a fan project, not affiliated with or endorsed by Bandai Namco. It contains no game data;
you need your own copy of the game. *Klonoa* and all of the game's content belong to Bandai Namco.

The project's own code is released under the [MIT License](LICENSE). RetroAchievements support uses
[rcheevos](https://github.com/RetroAchievements/rcheevos) (MIT).

## Building from source

You need CMake 3.20 or newer, a C++20 compiler, SDL2, libcurl and zlib.

```sh
# Debian / Ubuntu: sudo apt install cmake g++ libsdl2-dev libcurl4-openssl-dev zlib1g-dev
cmake -S . -B build
cmake --build build -j
./build/moonlight-museum-recompiled
```

On Windows, build in [MSYS2](https://www.msys2.org) (UCRT64) with the packages
`mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,SDL2,curl,zlib}`. `packaging/package-linux.sh` and
`packaging/package-windows.sh` make the release packages; `.github/workflows/release.yml` runs them
for every tag.
