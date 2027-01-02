Moonlight Museum Recompiled
===========================

Kaze no Klonoa: Moonlight Museum (WonderSwan), rebuilt for PC.

No game files are included. Use your own dump of the Japanese cartridge
("Kaze no Klonoa.ws", 1 MB, CRC32 80C6EF12).

Starting
  Windows: moonlight-museum-recompiled.exe
  Linux:   ./moonlight-museum-recompiled, or the AppImage (make it executable)

  The first start asks for the ROM and, if you have one, a translation
  patch: drop the files on the window, or press Enter to pick them. Zipped
  files work, e.g. "Moonlight Museum 1.1.ips.zip" as downloaded. Space plays
  in Japanese. The files are remembered; start with --setup to pick again.

  From a terminal or shortcut:
    moonlight-museum-recompiled "Kaze no Klonoa.ws" --patch "Moonlight Museum 1.1.ips.zip"

  The AppImage needs FUSE 2 (libfuse2); without it, use the .tar.gz.
  Linux needs SDL2, libcurl and zlib (libsdl2-2.0-0, libcurl4 and zlib1g on
  Debian/Ubuntu; sdl2, curl and zlib on Arch/Fedora); the AppImage brings
  its own SDL2. The Windows zip brings everything it needs.

  Saves go next to the ROM as "Kaze no Klonoa.sav", like the cartridge's
  battery save. With a file named portable.txt beside the program, settings
  and saves stay beside the program instead. In RecompLauncher they go to
  its data folder, and the launcher's cloud saves share them with the
  Android app. A save from an older version is taken over by itself.

  Settings:  Windows  %APPDATA%\Moonlight Museum Recompiled\settings.ini
             Linux    ~/.config/moonlight-museum-recompiled/settings.ini
  On Windows the game also writes moonlight-museum-recompiled.log there:
  please attach it when you report a problem.

Controls (keyboard / controller, change them in the menu)
  Move            Arrow keys or WASD / D-pad or left stick
  A  (jump)       X or K / controller B
  B  (wind ring)  Z or Space / controller A
  Start (pause)   Enter / controller Start
  Menu            Esc or F10 / controller Back
  Save state      F5 / any free button (Options > Controls)
  Load state      F9 / any free button
  Rewind          Backspace / left shoulder (hold)
  Fast forward    Tab / right shoulder (hold, or press to switch)
  Fullscreen      F11
  Collision view  F1
  Pause / step    F2 holds the game, F3 lets one frame through

  On stages played with the console turned, the picture rotates and the
  same keys keep working: they are mapped to the console's other pad.

Menu (pauses the game)
  Move with the arrows, D-pad or stick (hold to repeat), Enter / A selects,
  Esc / B goes back, Q E or LB RB switch tabs, Start resumes. The mouse
  works too. With a controller, typing opens an on-screen keyboard.

  Resume
  Options       tabs:
    Display     fullscreen, window size and shape (original to 32:9),
                scaling (fit / integer / stretch), what fills the space beside
                the picture, its brightness and motion, wide stage view,
                when enemies wake up, frame pacing, FPS counter
    Look        LCD colours (grey, LCD green, backlit blue), LCD grid, LCD
                afterglow, shader and its strength. The menu shrinks to a
                small bar here, so you see each change on the game
    Sound       volume, music and effects, mute, "sound like" (headphones,
                console speaker, soft), stereo / mono, synthesis, sample
                rate, buffer, a switch for each sound channel
    Controls    input lag, rumble and its strength, stick dead zone,
                rewind (off, up to 10-60 s), fast forward (2x-8x, hold or
                switch), keyboard keys, controller buttons, which button
                selects in the menus
    Game        translation on / off, the patch file (typed or picked),
                "Show on Discord" (off at first)
  Achievements  RetroAchievements: switch, status, log in / out, pop-ups,
                the list of the set's achievements
  Extras        tabs:
    Cheats      infinite health, infinite lives, freeze the EX timer,
                moon jump; wahoo mode (every sound is "wahoo")
    Debug       warp to any stage, save / load state, game speed (25-200 %),
                layer switches, collision view, info overlay
  Quit game     (press twice)

  Input lag: "Minimal" (the default) shows a press in the same frame.
  "Original" keeps the console's 2-frame delay.

  Frame pacing:
    Timer            the console's 75.47 Hz on its own clock (default)
    VSync            the same speed, frames shown on the display's refresh
                     (no tearing; on 60 Hz some frames are skipped)
    Lock to display  one game frame per refresh, or per 2 or 3 on fast
                     displays: perfectly smooth, but the speed follows the
                     display (60 Hz: 80 %, 144 Hz: 95 %, 240 Hz: 106 %)

  Wide stage view: on a wide window or screen, the stage continues beside
  the console's picture instead of bars (16:9, 21:9, 32:9 ...). The middle
  is exactly the original picture. Turned stages (1-3, 2-3, 2-5, 3-2, 4-6,
  5-2 to 5-4, 6-2, 6-3) widen too, along the turned picture; past the
  room's end its wall goes on. Menus and stories keep bars. "Enemies wake
  up" can make enemies start moving as soon as they are in the wider view
  ("Early"); "As original" keeps the game's own timing, so some objects only
  appear once Klonoa comes near, as on the console.
  The pause menu, the key config page and the signs show over the middle
  with the stage still beside them. The goal iris is a true circle: once it
  is smaller than the wide view, the sides go white first.

  Achievements (RetroAchievements, softcore): open Menu > Achievements, pick
  "User name" and "Password" and type them (Enter when done), then "Log in".
  The password is only sent to retroachievements.org and never saved; the
  settings keep your user name and the login token the site returns. After
  that the game logs in by itself. Unlocks pop up at the top. Achievements
  pause while a cheat is on, and warping is off while they are on; save
  states keep the achievement progress. Hardcore is not available: it needs
  RetroAchievements to approve this program first.

  Started from RecompLauncher, the game also unlocks the launcher's own 16
  achievements; progress from an older save counts when you load it.
  Rewind, save states, warps and cheats make those unlocks "casual".

  Translation: the game reads a fan translation patch (IPS, BPS or UPS, raw
  or zipped) and applies it in memory when it starts; the ROM file is never
  changed. Pick it on the first start, or in Menu > Options > Game >
  "Choose patch file...". A patch beside the ROM is found on its own: one
  named like the ROM (Kaze no Klonoa.ips), or the only patch file in that
  folder. Turning "Translation" off plays in Japanese. BPS and UPS patches
  check that they match your ROM. If the patch can't be applied, a message
  says why and the game runs in Japanese. Achievements always use the original ROM.
  Tested with the "Moonlight Museum 1.1" English patch (IPS): it plays
  frame for frame like the patched game in Mesen.

  Shaders (Options > Look > Shader, "Shader strength" sets how strong):
    LCD shadow        the WonderSwan LCD's faint shadow down and right
    Dot matrix        round LCD dots with gaps between them
    CRT               scanlines, a little blur and an RGB aperture grille
    Scale2x / Scale3x / Scale4x
                      pixel-art smoothing: corners where two neighbours agree
                      on an edge take their colour (Scale4x is Scale2x twice)
    xBR               smooth diagonal edges from Hyllian's xBR rules
                      (strength: how readily an edge is smoothed)
    Soft              bilinear smoothing, from nearly sharp to fully soft
    Moonlight         indigo shadows and a soft moon-coloured shine
    Curved TV         a bulging tube with scanlines and round corners
    VHS tape          bleeding colours, noise, wobbling lines, bad tracking
    Old film          sepia, grain, scratches and dust
    Comic print       dots of blue and black ink on yellowed paper
    Pencil            hatching on drawing paper
    Mosaic            every pixel is a small glazed tile
    Cross-stitch      every pixel is a cross of thread on cloth
  They combine with the LCD colours and the afterglow; the LCD grid applies
  with "Off" and "LCD shadow". They run on the CPU (under 9 ms a frame at
  1080p and above; Scale4x under 10 ms).

  Beside the picture ("Beside the picture" in Display): black, a blurred
  copy of the game, five moving scenes, or your own image. You see it when
  the wide stage view is off or the window is wider than the picture. On
  the museum wall the game is a little smaller, to make room for its frame.
  Without a graphics card the scenes stand still, so the game keeps its
  speed.

  Background image: set background_image=/path/to/picture.bmp in the
  settings file (BMP only), then pick "Image" in the menu.

  Sound: "Band-limited" synthesis (the default) removes the harsh aliasing
  of high notes and noise. If you hear crackling, choose a larger buffer.


Testing options (program name shortened to mmr here)
  mmr ROM 2-3                 start world 2, stage 3 directly
  mmr ROM 2-3 --room N X Y    and warp to room N at pixel X, Y
  mmr ROM --frames N          quit after N frames (prints the frame rate)
  mmr ROM --wav out.wav       also record the sound
  mmr ROM --patch FILE        apply a translation patch this time
  mmr --setup                 ask for the ROM and patch again

Known differences from the original
  A few single frames differ by a pixel or a line (scroll, fades, the closing
  circle after a goal) because the original's timing depends on CPU cycles.
  Gameplay itself matched the original in every comparison.
  With input lag set to "Original", the console's delay is kept exactly.

Please report anything that looks or plays differently from the original:
the stage, what you did, and if possible a screenshot.
