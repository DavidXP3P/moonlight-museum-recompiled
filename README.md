<h1 align="center">
  <img src=".github/logo.png" alt="Moonlight Museum Recompiled" width="800">
</h1>

<p align="center">
  <b>Play Klonoa's WonderSwan adventure natively on your PC and phone.</b><br>
  Windows, Linux and Android &nbsp;·&nbsp; Widescreen &nbsp;·&nbsp; Controllers and touch &nbsp;·&nbsp; Rewind &nbsp;·&nbsp; English translation &nbsp;·&nbsp; RetroAchievements &nbsp;·&nbsp; Discord
</p>

<p align="center">
  <a href="../../releases">Download</a> &nbsp;·&nbsp;
  <a href="#getting-started">Getting started</a> &nbsp;·&nbsp;
  <a href="#features">Features</a> &nbsp;·&nbsp;
  <a href="#controls">Controls</a> &nbsp;·&nbsp;
  <a href="#building-from-source">Building</a>
</p>

*Kaze no Klonoa: Moonlight Museum* came out for Bandai's WonderSwan handheld in Japan in 1999.
This project rebuilds the game as a native Windows, Linux and Android program, with no emulator in
between. It plays like the cartridge, frame for frame: stages, bosses, story scenes and endings were
compared picture by picture with the original running in an emulator. Around the original game it adds
what you would expect from a PC or phone version: a widescreen view, sharp or smoothed graphics,
controller and touch support, rewind and fast forward, achievements and an English translation.

If something looks or plays differently from the original, please [open an issue](../../issues)
with the stage, what you did and, if you can, a screenshot (on Windows, also the log file, see
below).

## What you need

- **Your own copy of the game.** No game files come with this project. You need a dump of the
  Japanese cartridge: `Kaze no Klonoa.ws`, 1 MB (CRC32 `80C6EF12`), raw or zipped.
- **For English (optional):** the fan translation patch *Moonlight Museum 1.1* (IPS). The
  `.zip` as downloaded works; you don't need to unpack or rename it. The game applies it each
  time it starts and never changes your ROM file.
- **A PC with Windows 10 or 11, or Linux** (64-bit), **or an Android phone, tablet or TV box**
  (Android 8 or newer). A controller is optional.

## Getting started

1. Download the package for your system.
   - **Windows:** `moonlight-museum-recompiled-…-windows-x64.zip`: unpack it.
   - **Linux:** `…-linux-x86_64.AppImage`: one file, make it executable and start it. If it
     doesn't start, your system lacks FUSE 2 (`libfuse2`); take the `.tar.gz` instead, a plain
     folder that uses your system's SDL2.
   - **Android:** `…-android-arm64.apk`: open it on your phone to install it (Android asks you
     to allow installs from your browser or file manager once).
2. Start `moonlight-museum-recompiled` (Windows: `moonlight-museum-recompiled.exe`; Android: the
   Moonlight Museum app).
3. On the first start the game asks for your ROM and then for the translation patch. Drop each
   file on the window, or press **Enter** to pick it. Press **Space** at the patch step to play in
   Japanese.

That's it: the game remembers your files. To pick them again, start it with `--setup`.

On Android, tap the screen to pick each file in Android's file picker (the game keeps its own
copy), or tap "play in Japanese".

The game can also run from [RecompLauncher](https://recomplauncher.com), which asks for the same
two files and keeps everything in its own folder.

## Features

**The original game, exactly.** Gameplay, physics, enemies, music and timing follow the cartridge
frame by frame. Your save works like the cartridge's battery save (see
[Where your files go](#where-your-files-go)).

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
- **Rewind** (hold Backspace or the left shoulder button) goes back up to 20 seconds (or up to a
  minute, if you like), and **fast
  forward** (Tab or the right shoulder button, hold or switch) runs at 2x to 8x. Both buttons can be
  changed, and how far back and how fast are set under Options > Controls.

**Android.** Touch buttons in the menu's style (their size is set under Options > Controls), or any
Bluetooth or USB controller (the buttons hide as soon as you use one). Turn your phone freely: on the stages the WonderSwan was held
upright for, hold the phone upright too and the stage fills the screen, just like turning the
handheld. The back button opens the menu. Started from RecompLauncher, your save goes to the
cloud with the launcher and is the same one as on your PC: play on the phone, carry on at home.

**Sound.** Clean, band-limited synthesis of the WonderSwan's sound chip. Options for headphones or
the handheld's speaker, separate music and effects volume, stereo or mono, and a switch for each
sound channel.

**English translation.** Use the fan translation patch, raw or zipped, picked once or simply lying
beside the ROM. Switch between English and Japanese in the menu.

**RetroAchievements.** Log in from the menu and unlock the game's achievements (softcore). The
achievement list shows every icon, what to do for it, your progress and your points; unlocks pop up
with their icon. Your password is never saved.

**RecompLauncher achievements.** Started from [RecompLauncher](https://recomplauncher.com), the game
also unlocks the launcher's own achievements: 16 of them, from the first stage to the last EX
stage, all collected dream stones and a stage without a hit. Progress you made before counts when
you load your save. Rewind, save states, warps and cheats mark them as casual, as the launcher asks.

**Discord.** If you like, your Discord profile shows the stage you are playing and how many dream
stones you have. It is off until you switch it on under Options > Game, and needs no login: the game
only talks to the Discord program running on your computer (Windows and Linux).

**A menu made for the couch.** The pause menu is a starry Moonlight Museum night: tabs you switch
with the shoulder buttons, held directions that repeat, button pictures for Xbox, PlayStation and
Nintendo controllers, and an on-screen keyboard for the RetroAchievements login. A quiet line below
the list says what the selected setting does. Keyboard, mouse and touch work just as well.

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
| Rewind | Backspace | left shoulder |
| Fast forward | Tab | right shoulder |

On Android the touch buttons are the D-pad, A (jump), B (wind bullet), START, MENU and the rewind
(<<) and fast forward (>>) buttons; the back button also opens the menu.

## Where your files go

| Started from | Settings | Saves |
|---|---|---|
| Windows | `%APPDATA%\Moonlight Museum Recompiled\settings.ini` | beside the ROM (`.sav`) |
| Linux | `~/.config/moonlight-museum-recompiled/settings.ini` | beside the ROM (`.sav`) |
| A folder with a `portable.txt` beside the program | beside the program | `saves\` beside the program |
| RecompLauncher | its data folder | its data folder |
| Android | the app's own storage | the app's own storage |

Beside the ROM the save is named after it (`Kaze no Klonoa.sav` for `Kaze no Klonoa.ws`); in a
saves folder it is always `Kaze no Klonoa.sav`, so the PC and the phone share it through
RecompLauncher's cloud saves. A save from an older version is taken over by itself, and the old
file is left where it was.

On Windows the game writes `moonlight-museum-recompiled.log` beside its settings. Please attach it
when you report a problem.

## Legal

This is a fan project, not affiliated with or endorsed by Bandai Namco. It contains no game data;
you need your own copy of the game. *Klonoa* and all of the game's content belong to Bandai Namco.

The project's own code is released under the [MIT License](LICENSE). RetroAchievements support uses
[rcheevos](https://github.com/RetroAchievements/rcheevos) (MIT); RecompLauncher's achievements use
the [Recomp Achievements SDK](https://github.com/elripalda/RecompAchievements) (its own license,
which allows open-source games under theirs; see `third_party/rl_achievements`). The Android app
is built with [SDL2](https://libsdl.org) (zlib license) and includes RecompLauncher's save door
(`android/app/src/main/java/com/recomplauncher/savedoor`, GNU GPL version 3), so the Android app as a
whole is distributed under the GPL version 3. The PC versions and the project's own code stay MIT.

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

**Android:** you need the Android SDK with NDK 28.2 and CMake 3.31.6, JDK 17 or newer, Gradle 9
and the [SDL2 2.32 source release](https://github.com/libsdl-org/SDL/releases/tag/release-2.32.10).

```sh
cd android
echo "sdk.dir=/path/to/android-sdk" > local.properties
SDL2_DIR=/path/to/SDL2-2.32.10 gradle assembleDebug
```

Release builds are signed when `MMR_KEYSTORE`, `MMR_KEYSTORE_PASSWORD`, `MMR_KEY_ALIAS` and
`MMR_KEY_PASSWORD` are set; the release workflow takes them from repository secrets (see the
comments in `release.yml`).
