<p align="center">
  <img src="res/logo.png" alt="Dragon Ball Z: Burst Limit Recompiled" width="600">
</p>

<p align="center">
  <a href="https://ko-fi.com/iexplosiverage"><img src="https://img.shields.io/badge/Ko--fi-Support%20the%20project-FF5E5B?logo=ko-fi&logoColor=white" alt="Support the project on Ko-fi"></a>
</p>

# Dragon Ball Z: Burst Limit Recompiled

A static recompilation of **Dragon Ball Z: Burst Limit** (Xbox 360) to native Windows x64, built on the
[ReXGlue](https://github.com/rexglue/rexglue-sdk) recompiler/runtime.

The game's PowerPC code is translated ahead of time into C++ and compiled with Clang, so it runs as a
normal Windows program instead of inside an emulator.

> **This repository contains no game data.** You need your own legally obtained copy of the game.
>
> **Only the US (NTSC-U) version of the game works.** The game code is translated ahead of time from the US
> `default.xex`; other versions (European/PAL, Japanese) aren't supported. See [Which version](#which-version).

---

## Features

- **Native x64 build** of the game code (no JIT), Direct3D 12 renderer.
- **Install from your disc image**: on the first start without game files, pick your Burst Limit (USA) Xbox 360
  `.iso` and the game files are copied next to `burstlimit.exe` (about 3.3 GB, once). The `.iso` is checked to be
  the US version first and isn't changed. `--install_iso=<path>` does the same without the file picker.
- **Start screen** (`start_screen`) in the game's own style - the main menu's Goku, the logo, the game's font
  and menu sounds, read from your game files: **Play**, **Mods**, **Settings**, **Update** and who's online
  right now (players, how many on your version, the open rooms). "Play - don't show this screen again" skips it.

  <img src="res/screenshots/start_screen.png" alt="Start screen" width="640">

- **Updates from inside the game** (`update_check_url`): when GitHub has a newer release, the start screen shows
  an **Update** button that downloads it, puts its files next to the exe (keeping `burstlimit.toml`, the game
  files, saves, mods and textures) and restarts.
- **Faster rendering**: clears done in place instead of EDRAM transfers, no per-frame re-upload of untouched
  memory, and the unclipped draws' extents worked out on the CPU - about **2x the FPS at native 4K** (100 -> 190+
  on an RTX 4080) and +40 % with DLAA; +32 % on an AMD integrated GPU at 1080p.
- **Even faster GPU work** (since 0.6.2): resolves go straight into the textures that read them, unchanged
  pictures aren't copied again, and simple texture fetches skip the level-of-detail math - heavy effects like
  Goku's special explosion cost far less (at 5K on an RTX 4080: 50 -> 81 FPS in the explosion, 97 -> 246 FPS in
  a quiet fight; 40 -> 48 FPS on an AMD integrated GPU at 960x540).
- **Picks the strongest GPU by itself** (since 0.6.2, #17): on PCs and laptops with integrated and dedicated
  graphics the game runs on the dedicated one (`d3d12_adapter` -1); the log lists every GPU (`DXGI adapter N:`)
  and which one was used (`DXGI adapter:`). Windows Settings > System > Display > Graphics still overrides it.
- **Fast render path on Intel GPUs** (since 0.6.2): Intel used a much slower path (about 2.4x slower on an
  integrated GPU); now every GPU uses the fast one. If the picture looks broken (old Intel drivers), DISPLAY >
  **Render path** > Compatibility (after a restart).
- **Native renderer** (since 0.7.0, the default): the game's drawing calls go straight to the PC's graphics API
  instead of through an emulated Xbox 360 GPU - on an RTX 4080, unlocked: 1440p 330 -> 612 FPS, 4K 358 -> 424 FPS;
  PCs limited by the CPU gain the most (close to 2x). **Emulated** (DISPLAY > **Renderer**, after restarting the
  game) is the classic path; switch back to it if something looks wrong. The log says which one runs
  (`Native renderer: on`).
- **Any resolution** (since 0.7.0): DISPLAY > **Resolution** 720p, 1080p, 1440p, 4K, 5K, 6K or 8K
  (`draw_resolution_height`; 1080p and 6K with the Native renderer). With the Native renderer, NVIDIA DLSS / AMD
  FSR modes render at the same sizes as in PC games (DLSS Quality 66.7%, Balanced 58%, Performance 50%, Ultra
  Performance 33.3%), and frame times with DLSS / DLAA are steadier.
- **Shader warm-up**: shaders and pipelines the game has used are saved in the shader cache and built while the
  game loads, so they don't stutter again. `gpu_shader_storage_seed` also merges a `shader_seed` folder next to
  the exe, if there is one (none is shipped: it would hold the game's own shader code).
- **Online fights at 60 FPS** (since 0.7.0, `online_frame_rate_cap`): with a higher frame rate setting, online
  sessions are held at 60 so both players run at the same speed.
- **Long sessions** (since 0.7.0): fixed the game slowly getting slower the longer it ran.
- **Graphics preset** (since 0.6.2, #15): DISPLAY > Graphics preset **Low-end PC** (960x540) or **Lowest**
  (640x360) sets everything for a weak laptop at once: lower resolution, no upscalers or picture filters, blur
  effects off, at most 60 FPS.
- **In-game settings menu**: **F1**, or **Back + Start** on the controller, in the game's menu style (its font,
  menu box, button icons and sounds): DISPLAY, GRAPHICS, EFFECTS, GAME, ONLINE and SAVE. Resolution, window size,
  upscalers, frame rate, field of view, post effects, free camera and more; changes apply right away and are
  saved to `burstlimit.toml`.

  <img src="res/screenshots/settings.png" alt="Settings menu" width="640">

- **Window size** (`window_size`, when not fullscreen): 512x448 up to 2560x1440, and **Keep aspect ratio**
  (`present_letterbox`): black bars, or the picture stretched to fill the window (a 4:3 screen, say).
- **Ultrawide** (**Aspect ratio**, `aspect_ratio`): 21:9, 32:9 or "fit the window / screen" (for example
  3440x1440). The fights show more to the sides (the view is widened, not stretched or cut); the menus,
  the movies and the pause menu stay 16:9 in the middle, and the battle HUD's life bars move out to the
  screen's edges (**Wide HUD**, `widescreen_hud` = `edges` or `center`). The resolution grows with the
  width, so it stays sharp; NVIDIA DLSS / AMD FSR still work.
- **Frame rate cap** (`frame_rate`): 30 (the original), 60, 120, 144, **Monitor refresh rate** (`display`) or
  unlocked, with fixes for pause, quitting a match and Training's "Reset Standing Position" above 30 FPS.
- **Even frame pacing and VSync** (`present_vsync`, on by default, since 0.6.1, #14): each frame is shown whole,
  one per monitor refresh, and offline a frame rate the refresh rate is a multiple of (60 on a 60 / 120 / 240 Hz
  monitor, 144 on 144 Hz, or **Monitor refresh rate**) is locked to the monitor's refreshes instead of a timer of
  its own - no more skipped and doubled frames ("judder") at a steady 60 FPS. Online timing is unchanged.
  G-Sync / FreeSync still work; off = frames are shown at once (tearing allowed).
- **Low CPU use** (since 0.6.0): the game no longer keeps a CPU core busy waiting for the GPU, and the window is
  painted once per game frame - about 5x less CPU at 60 FPS (from more than a whole core to a fifth to a third
  of one). At 30 FPS the cap now holds everywhere offline (fights used to run at about 48 FPS); online timing is
  unchanged.
- **Resolution and upscaling**: internal resolution up to 4K and beyond, changeable while playing, or below 720p
  for slow GPUs (**Lower resolution**: 960x540 / 640x360, about 1.5x / 2.9x the FPS on a weak integrated GPU); AMD FSR 1/2/3
  and CAS sharpening, FXAA, anisotropic filtering, and a **Texture detail** option (`texture_lod_bias`) for
  sharper textures in the distance.
- **AMD FSR 4 / FSR 3.1.5** (`fsr_mode`, `fsr_sharpness`): AMD's anti-aliasing and upscaling for the 3D scene,
  like DLSS below (same jitter, motion vectors and HUD handling). **FSR 4** on AMD RX 9000 GPUs (and RX 7000 with
  AMD's FSR 4 driver support), **FSR 3.1.5** on any other GPU. **Native AA** keeps the resolution; **Quality** to
  **Ultra Performance** render the scene lower and upscale it. FSR 4 hasn't been tested on AMD hardware yet -
  reports welcome.
- **NVIDIA DLSS and DLAA (experimental)** (`dlss_mode`, `dlss_preset`): NVIDIA's AI anti-aliasing and upscaling
  on RTX GPUs, applied to the 3D scene before the HUD, with the jitter and camera motion vectors it needs
  reconstructed from the game's draws. **DLAA** keeps the chosen resolution; **Quality**, **Balanced**,
  **Performance** and **Ultra Performance** render the scene lower and upscale it, for more FPS, while the HUD
  is still drawn at the full resolution. Since 0.7.3, DLSS/FSR Quality modes on the native renderer are much
  sharper (frame-pacing fix) and use NVIDIA's recommended mip bias.
- **Sharper picture** (`soft_filter`): the game's last pass blurs the whole picture slightly (a soft look made
  for 720p). Above 720p it took away much of the resolution's sharpness, so it's off by default now; turn it
  back on in Settings > Effects > Soft filter.
- **Field of view** option (`field_of_view`, 50-200 %), applied where the game builds its projection, so
  the effects it places on the screen (flares, speed lines, distortions) stay on the fighters.
- **Cleaner image at high resolution**: the game's depth of field, glow blur and motion blur sample at fixed 720p
  distances, which leaves halos and ghost copies around the characters above 720p. They are off by default and
  can be turned back on (`depth_of_field`, `glow_blur`, `motion_blur`).
- **Smooth cutscenes**: the story's cutscenes moved the characters and the camera at 30 FPS even with the game
  at 60. At a frame rate of 60 or more they now move at the full 60.
- **Four hidden costumes** (`story_costumes`): costumes the game only uses in Z Chronicles, now on the character
  select with **Y** (Change Color): Goku battle-damaged (from the fight with Frieza) and Goku as Ginyu (green
  scouter), Kid Gohan in his Raditz-saga outfit, and Teen Gohan battle-damaged (Cell Games), with all their
  transformations.
- **Three new stages** (`extra_stages`): **Dying Namek**, **Wasteland** and **Seaside Cliffs**, stages the game
  only uses in Z Chronicles, are added to the stage select of Versus and Training, with their own pictures,
  and RANDOM can pick them too. Offline only: online matches keep the original list.
- **Start transformed**: on the character select, **RB / LB** pick the form a character starts the match in
  (Super Saiyan Goku, Final Form Frieza, Perfect Cell, ...), shown in a tag under its name with the form's face.
  Works in Versus, Training and online lobby matches (each player picks their own; the choices are sent to
  the other PC); Z Chronicles battles keep their own forms. `start_forms` turns it off (online: the host's
  setting is used by both players).
- **Free camera / photo mode** (`free_camera`): fly the camera anywhere - also in cinematics and super attacks -
  hide the HUD, zoom and tilt. **Freeze game** (`freeze_game`) stops the fight and its cutscenes while you move
  around (offline only). Keyboard: **Insert** and **Numpad 0**, both rebindable in the settings menu. For
  repeatable shots, the console commands `free_camera_where` (logs the current camera as a command) and
  `free_camera_pose <x> <y> <z> <yaw> <pitch> [fov] [roll]` (puts the camera there).
- **HUD on / off** (`show_hud`, DISPLAY -> **HUD**): hides the fight's HUD (life and Ki gauges, portraits,
  prompts) while you play, without the free camera. The pause menu still shows.
- **Sharp Xbox Series, PlayStation and Nintendo Switch button icons** (`button_icons`): the game's small Xbox 360
  button prompts - menus, tutorials
  and the fight HUD's "press repeatedly" buttons, the settings and Mods menus - show the buttons of the
  controller in use, by position (A = Cross / B, B = Circle / A, LB = L1 / L, ...), drawn at high resolution, and
  the Xbox 360 pad of Control Settings and the tutorial becomes an Xbox Series controller, a DualSense or a pair
  of Joy-Cons. **Auto**
  follows the controller you play with (and shows the keys once you play on the keyboard, since 0.7.3); Settings >
  Game > Button icons picks one.
- **FPS panel** (F3): frame rate, frame time graph, render resolution and upscaler, in any corner. Since 0.6.1
  the FPS, its **1% low** and the graph are measured from the real presents to the screen (what RTSS /
  PresentMon see), so uneven presentation shows even when the game's own frames are even. The `perf_report`
  console command adds present times and the game frame -> screen latency.
- **Mods menu** (`mods_enabled`): a **Mods** entry in the main menu, under Options, in the game's own style and
  sounds (and on the start screen). A mod is a folder in `mods\` next to `burstlimit.exe` with replacement game files named like the files
  in `LONG2DATA_US.CPK` (for example `BCGOK002.NUX`); PlayStation 3 model mods are converted on the fly. Switches
  apply without restarting, from each file's next load. The game's archive itself is never changed. Online, rooms
  only match players with the same mods on. See [Mods](#mods).
- **Free button mapping** (since 0.8.7): choose what each controller button does in a fight - **Controller** in the main menu
  (or F1 > GAME > Controller buttons) shows your controller with every button's action beside it. The same action
  can be on several buttons (Guard on A and RB, ...), L3 and R3 can have actions too, a button can do nothing,
  and both players have their own buttons. The menus and the keyboard keep theirs.
- **Exit Game** (since 0.7.3, #21): an **Exit Game** entry in the main menu, the last one ("Exit the game?" No /
  Yes), and **Exit game** in F1 > GAME (A, then A again): closes the game like its window's close button, without
  Alt+F4.
- **Drama sequences** (since 0.7.3, #21, `drama_pieces`, F1 > GAME, on by default): **Off** removes the Drama
  Pieces - the short cut-scenes that interrupt a fight (a partner stepping in, story moments in Z Chronicles) - in every mode. The
  opening / ending scenes stay (the game's own cut-scenes rule decides those). Online (lobby) the host's setting
  is used by both players; over Radmin / LAN the game's default (on).
- **Keyboard controls** (since 0.7.3, #24, `mnk_mode`, on by default): play with the keyboard, with or without a
  controller. The game's button prompts, command lists and tutorials then show the keys, every key can be changed
  in **F1 > KEYBOARD**, and the keyboard can be player 2 next to a controller. See [Controls](#controls).
- **Achievement popups** (since 0.7.3, `achievement_popups`): when you earn one of the game's 50 achievements, a
  popup in the game's menu style shows its picture, name, description and gamerscore as a **bronze, silver or
  gold trophy** (by gamerscore), with that tier's sound (trophy sounds by Spade; F1 > GAME > Achievement sound
  has other choices), and a **platinum** popup once all 50 are unlocked. **F7** opens the achievements window in
  the same style - progress, trophies per tier, All / Unlocked / Locked tabs and every achievement with its
  unlock date, the secret ones with their real text - and works with the controller (B closes it).
- **Ki charge** (`ki_charge`, `ki_charge_rate`, off by default): hold **L3** to charge Ki, like Shin Budokai - on
  the ground or in the air, with a finishing pose when the gauge is full, the Aura Spark motion and wind / dust in
  your aura's color. Works online (the host's setting is used by both players).
- **Lower input latency offline** (`input_delay`, F1 > GAME > Input delay): the game runs every press 3 frames
  (50 ms) late in offline fights too, the same delay its online code uses. **Reduced** (the default) acts on the
  next frame; **Original** keeps the Xbox 360 timing. Controllers are also read at the moment the game asks
  (`input_poll_on_read`) instead of using the state from the game's previous read. Online is unchanged.
- **"Online" instead of "Xbox LIVE"** (`online_branding`): the menus' text and the **Online Battle** title.
- **Save export / import** (Settings > Save): your save as a zip in the `saves` folder next to `burstlimit.exe`,
  and back - also saves exported from Xenia. The current save is backed up first.
- **Online over the internet, no VPN** (`online_lobby_url`): rooms appear in the game's own Player Match menus
  (Create Match / Custom Match), served by a small lobby server; the two PCs then connect directly (ICE with
  STUN hole punching, a TURN relay when that isn't possible). See [Online play](#online-play).
- **Sign in with any controller** (since 0.7.2): the online profile follows the controller you press Start
  with, so a second controller or a virtual pad (Steam Input, DS4Windows) in the first slot no longer blocks
  online with "You must sign in". The lobby connects as soon as the game starts, so the online menus find it
  ready.
- **Rollback netcode** (since 0.8.0, **beta**): online fights run on your own input right away, guess the other
  player's, and when their real input arrives with a different press, the game rewinds the last frames and plays
  them again with it - no waiting for the ping in the fight. Both PCs stay frame-for-frame identical (checked
  every frame). Player Match hosts can pick **Netcode: Rollback / Classic** in the Room Rules; Quick Match and
  Ranked use Rollback. See [Rollback netcode](#rollback-netcode-beta---since-080). 0.8.1: no slow motion when the
  other player transforms, a steady 60 FPS, crash fixes, a ping / delay line in the corner of online fights.
  0.8.2: stage transitions work again (no more repeating cinematic), an option / room rule to turn them off.
  0.8.3 - 0.8.5: no netcode changes (Training+ is offline only). 0.8.6: far fewer skips and jumps at a high ping,
  no refused rewinds after a freeze, and clear messages when a match can't go on. 0.8.7: no netcode changes.
- **Smooth online fights** (`online_input_delay`): every frame's input is sent right away over a side channel
  and both PCs run it a fixed number of frames later (2-8, the host's choice), instead of the game's 3-frame
  packs - no slow motion while the ping stays under the delay. The guest takes the host's online settings, every
  datagram is sent again a few ms later (`online_redundancy`), and a desync check compares the fight's state
  every frame. Rooms are only listed between identical builds.
- **Training+** (since 0.8.3): extra options for offline Training - record the dummy and play it back
  (5 slots, saved), wake-up / after-block / after-hit reversals, guard settings, infinite health / Ki, start
  forms with an instant restart, Reset Location on the ground or in the sky, and info panels with damage,
  attack startup and **frame advantage**. Press **Back** in a Training fight. See [Training+](#training---since-083).
  0.8.4: the dummy you control walks toward you when you push toward your fighter (like Tekken / SF6), Repeat
  Action (Mega Crush, Heavy Smash, Aura Spark, steps, dashes, Teleport, Teleport + Attack), After Hit Timing,
  Stun Gauge (Never Stun), Defense and Hit Property lines, a Training+ entry in the pause menu and Online Rooms
  Watch. 0.8.5: Back + LB / RB picks the slot that Back + Y plays (issue #39). 0.8.7: a position
  reset keeps the forms both fighters are in.

  <img src="res/screenshots/training_practice.png" alt="Training+ panel" width="640">

- **Ranked Match and online leaderboards** (since 0.5.0): the game's own Ranked Match with its Power Level and
  Grade, kept by the lobby once both PCs report the same result, and the game's Leaderboard with each player's
  battles, wins, losses and favourite character. See [Ranked Match](#ranked-match-and-leaderboards).
- **Room rules for Player Match** (since 0.6.0): when a guest joins, the host picks each player's **Health**,
  **Attack** and **Defense**, the **Time Limit**, the **Rounds** and the cut-scenes in a menu like offline
  Versus' Player Settings; the guest sees them before the fight, and the room list and **View Battle Rules** show
  them too. Ranked Match keeps the game's rules. See [Room rules](#room-rules-player-match---since-060).
- **Extra characters from mods** (`extra_characters`, since 0.5.0): a mod with a `slot.toml` adds a character on
  a second page of the character select (**R2** / **L2**), with its own name, pictures, moves, voice and
  ultimate names. Tools for making them: [DBZ Burst Limit ModKit](https://github.com/iExplosiveRage/DBZ-Burst-Limit-ModKit).
  Since 0.7.1 they work **online** too (lobby matches): both players need the same mods.
- **New stages and new forms from mods** (since 0.8.7, offline): a mod can add a whole **stage** to the stage
  select, with its ground and aerial versions, name, picture and music, and a **new form** for Goku (Super
  Saiyan 2, Super Saiyan 4) or Vegeta (a 4th form) with its own model, moves, aura, voice and select picture.
  The files are described in [Mods](#mods); the game itself comes without any.
- **Skip intro** (since 0.8.7, `skip_intro`, F1 > GAME, off by default): the game starts at the main menu, without
  the logos, the opening movie and the title screen.
- **Unlock everything** (since 0.7.1, F1 > GAME > Unlock everything, press A twice): a full 100% - all
  characters, forms, costumes, stages, modes, Z Chronicles episodes, Drama Pieces and trial records - while your
  own records, options and play time are kept. The save is backed up first (`.bak_unlock` next to it). Offline
  only (not during an online session).
- **Older online method over LAN / Radmin VPN**: Xbox LIVE sign-in, session create/search/join and player
  matches, emulated on top of plain UDP, with a configurable match driver step (`online_fast_tick`,
  `online_tick_sleep`): the game normally sends input in 12-frame batches (~1 second of input delay even on LAN).
- **Texture dumping / replacement** (`texture_dump_enabled`, `texture_replace_enabled`): put a texture pack in
  `textures\replace` and turn on **Texture pack** in the settings menu. PNG and DDS (BC1/BC2/BC3/**BC7** and
  uncompressed) files are read. Replacements get mipmaps and never stall the game: one not decoded yet shows the
  original texture for a moment while it's decoded and its upload prepared in the background
  (`texture_replace_async`) - with a large DDS pack the worst hitch went from 1.7 s to 0.07 s, about the same as
  without a pack. Small packs are also decoded at startup; bigger ones (over `texture_replace_ram_mb`) load as
  they're used, and the least recently used ones leave RAM (also for the background loads, since 0.6.1).
  Since 0.6.1: packs saved with **premultiplied alpha** (some upscaling tools export them that way) are found
  and converted (`texture_replace_alpha`, `auto` by default) - before, their soft edges, glows, skies and decals
  came out dark; images over 8192 pixels are scaled down to fit; a replacement keeps the game's own number of
  mip levels (at its scale), and anisotropic filtering applies to replacements of textures the game made
  without mips; and replacements of textures the game reads in a different colour order show the right
  colours (the title screen's Goku / Vegeta art was blue with some packs).
  Since 0.8.4 big packs load much faster: the first fight with a 3000-image pack went from about 48 s to about
  8 s (on a hard disk), the same as without a pack - the game keeps an index and a one-time fast copy of the
  pack in `textures\cache` (`texture_replace_cache`, `texture_replace_cache_folder`).
  Since 0.8.4 the **HD Texture Pack** can be downloaded in the game: start screen or F1 > GRAPHICS >
  **Download HD Texture Pack** (Google Drive, 7.4 GB RAR; about 16 GB free disk space while it installs). It is
  downloaded (resumed if it stops), checked (SHA-256), extracted into `textures\replace` (by the game itself, so
  it also works on Windows 10, whose own `tar.exe` can't read RAR5, and on Linux / Steam Deck), turned on, and
  its fast copy is made. If Google Drive's download limit is reached ("too many downloads"), **Open in browser**
  opens the link: download the `.rar` there and extract its `replace` folder into the `textures` folder next
  to `burstlimit.exe` (so the images are in `textures\replace`), then turn on **Texture pack**.
  The HD Texture Pack is made by **Prince Vegeta** ([@SSGPrinceVegeta](https://x.com/SSGPrinceVegeta)); since
  0.8.5 the start screen and F1 > GRAPHICS show his credit with the download and **Open the pack author's page**
  (https://linktr.ee/ssgprincevegeta).
- **Crash fix** (since 0.6.1): a rare crash while a character select or a fight loads ("Call to invalid
  function 0x0") - a race in the game itself, where a render command could still point at a texture the game
  had just freed. Such commands are now skipped.
- **Play time fix**: the game counts play time in presented frames, so above 60 FPS it ran fast; it counts real
  time now.
- **Discord status** (`discord_presence`): your Discord profile shows that you're playing and what - the menus,
  Z Chronicles, Training, Versus or online - through the Discord app's local connection (no SDK or DLL).
- **The game's menu sounds** (`menu_sounds`) on the start screen and in the settings menu, read from the game's
  sound bank.

---

## Download (no build needed)

Grab the latest **alpha** from the [Releases page](https://github.com/iExplosiveRage/DBZ-Burst-Limit-Recompiled/releases):

1. Download `DBZ-Burst-Limit-Recompiled-*.zip` and extract it anywhere.
2. Run `burstlimit.exe`. The first time, it asks for your Burst Limit (**US version**) Xbox 360 `.iso` and
   installs the game files from it. (Or copy your extracted game files into the `game_data_root` folder yourself,
   see [Game files](#game-files).)

<p align="center"><img src="res/screenshots/install.png" alt="First start: pick your .iso, the game files are installed" width="600"></p>

Building from source (below) is only needed if you want to change the code.

### Linux / Steam Deck
Download `DBZ-Burst-Limit-Recompiled-*-linux.zip` instead: the same build with
[vkd3d-proton](https://github.com/HansKristian-Work/vkd3d-proton) and [DXVK](https://github.com/doitsujin/dxvk)
(Direct3D 12 to Vulkan) next to it and a `run_linux.sh` launcher for Wine. Put your game files in
`game_data_root` and run `./run_linux.sh`. Steam / Proton works too: add `burstlimit.exe` as a non-Steam game
and force Proton Experimental in its Compatibility settings. The `.iso` install works there too.
Since 0.7.3 (#25) the window no longer waits forever for the display or for the start screen's lobby / update
checks, and if it still stops answering, `burstlimit.log` says where (`ui_watchdog`) and names the Wine / Proton
version - please attach it to an issue.

---

## Requirements

### To play
- Windows 10/11 x64
- A GPU with Direct3D 12 support
- Your own copy of Dragon Ball Z: Burst Limit for Xbox 360, **US (NTSC-U) version**, extracted to a folder
  (see [Game files](#game-files))

### To build
| Tool | Version | Notes |
|---|---|---|
| [Visual Studio 2022](https://visualstudio.microsoft.com/) | 17.x | Install the **Desktop development with C++** workload (for the Windows SDK and linker). |
| [LLVM / Clang](https://github.com/llvm/llvm-project/releases) | 20 or newer (tested with 21.1) | `clang` / `clang++` must be on `PATH`. |
| [CMake](https://cmake.org/download/) | 3.25 or newer | |
| [Ninja](https://github.com/ninja-build/ninja/releases) | 1.11 or newer | Must be on `PATH`. |
| [Git](https://git-scm.com/) | any recent | Needed for the SDK submodule. |
| [Python](https://www.python.org/downloads/) | 3 (tested with 3.10) | Patches the recompiled code for rollback (`python` or `py` on `PATH`). |

About 15 GB of free disk space is needed for the SDK dependencies and build output. A full first build takes
10–30 minutes depending on your CPU.

---

## Getting the source

```bat
git clone --recursive https://github.com/iExplosiveRage/DBZ-Burst-Limit-Recompiled.git
cd DBZ-Burst-Limit-Recompiled
```

If you cloned without `--recursive`:

```bat
git submodule update --init --recursive
```

The ReXGlue SDK lives in `thirdparty/rexglue-sdk` (branch `burstlimit` of
[iExplosiveRage/rexglue-sdk](https://github.com/iExplosiveRage/rexglue-sdk)). It contains the Burst Limit
specific runtime changes (online, settings menu, upscalers, frame pacing, texture replacement, overlay,
codegen fixes).

---

## Game files

The released build installs them from your `.iso` on its first start (see [Download](#download-no-build-needed)).
To do it by hand, or to build from source: extract your copy of the game (for example with `extract-xiso`) and copy it into a folder called
`game_data_root` at the root of this repository:

```
DBZ-Burst-Limit-Recompiled/
└─ game_data_root/
   ├─ default.xex
   └─ LONG2DATA/
      ├─ LONG2DATA_US.CPK
      ├─ STREAM_US.CPK
      ├─ STREAM_JP.CPK
      ├─ SFD/
      └─ SOUND/
```

`default.xex` is needed at **build time** (the recompiler reads it) and the whole folder is needed at
**run time**.

### Which version
Only the **US (NTSC-U)** Xbox 360 version works. This project is built from this `default.xex`:

| | |
|---|---|
| Region | NTSC-U (USA) |
| Size | 7,983,104 bytes |
| SHA-1 | `aec598f88cf51181fc377b148e0b1ad30db4485c` |

To check yours: `certutil -hashfile default.xex SHA1` on Windows, `sha1sum default.xex` on Linux.

With another version the game closes right after it opens, and its log (in the `logs` folder next to
`burstlimit.exe`) shows `No function registered at ...`. The recompiled code only matches the US
`default.xex`, so another version would need its own build.

---

## Building

From a normal command prompt in the repository folder:

```bat
build.bat
```

`build.bat` will:
1. Find Visual Studio 2022 and set up the x64 build environment.
2. Fix the symlinks inside the SDK's `libmspack` submodule (Git for Windows checks them out as text files).
3. Configure with the `win-amd64-relwithdebinfo` CMake preset.
4. Run the recompiler (generates `generated/default/*.cpp` from `default.xex`).
5. Add the rollback write tracking to the recompiled code (`scripts\rollback\patch_generated.py`, needs Python 3;
   without it the build works but rollback matches desync).
6. Build `out\build\win-amd64-relwithdebinfo\burstlimit.exe`.

To build manually instead:

```bat
cmake --preset win-amd64-relwithdebinfo
cmake --build out\build\win-amd64-relwithdebinfo --target burstlimit_codegen
python -I scripts\rollback\patch_generated.py generated\default
cmake out\build\win-amd64-relwithdebinfo
cmake --build out\build\win-amd64-relwithdebinfo --target burstlimit
```

The patch is idempotent; run it again whenever the recompiler has re-run (`generated\default\burstlimit_pch.h`
contains `rb2 write tracking` once it's applied).

Other presets: `win-amd64-debug`, `win-amd64-release`.

> **Note:** the recompiler only re-runs when the manifest or the game executable changes. If you change the
> SDK's code generator, delete `generated/default` before building.

### Optional: AMD FSR 2 / FSR 3
FSR 1 and CAS are always built in. FSR 2 and FSR 3 need the AMD FidelityFX SDK, which needs the
[Vulkan SDK](https://vulkan.lunarg.com/) 1.3.250 or newer installed. Configure with:

```bat
cmake --preset win-amd64-relwithdebinfo -DREXGLUE_ENABLE_FIDELITYFX=ON
```

The build copies `amd_fidelityfx_dx12.dll` next to `burstlimit.exe`; keep it there.

The FidelityFX repository this downloads from is no longer public (January 2027). If the download fails, build without
this option (FSR 1, CAS, FSR 3.1.5 / 4 and DLSS still work), or point
`-DFETCHCONTENT_SOURCE_DIR_FIDELITYFX=C:/path/to/source` at a copy you already have.

### Optional: AMD FSR 4 / FSR 3.1.5 (scene upscaler)
Configure with `-DREXGLUE_ENABLE_FSR_SDK=ON` (D3D12 only). The build downloads the files it needs from AMD's
FidelityFX SDK v2.3.0 (headers plus AMD's signed `amd_fidelityfx_loader_dx12.dll` and
`amd_fidelityfx_upscaler_dx12.dll`, checked against pinned SHA-256 hashes), or uses a local copy laid out like the
SDK's `Kits/FidelityFX` given with `-DREXGLUE_FSR_SDK_DIR=C:/path/to/FidelityFX`. It copies both DLLs next to
`burstlimit.exe`; keep them there. The DLLs are under AMD's license (`docs/license.md` of the SDK), not this
project's. FSR 4 itself comes with the AMD driver on GPUs that support it; elsewhere the DLL runs FSR 3.1.5.

### Optional: NVIDIA DLSS
Configure with `-DREXGLUE_ENABLE_DLSS=ON`. The build downloads the DLSS SDK files it needs (header, library and
`nvngx_dlss.dll`, checked against pinned SHA-256 hashes), or uses a local copy given with
`-DREXGLUE_DLSS_SDK_DIR=C:/path/to/dlss_sdk`. It copies `nvngx_dlss.dll` next to `burstlimit.exe`; keep it there.
The DLSS SDK is under NVIDIA's own license (RTX SDKs), not this project's.

### The new stages' pictures
The thumbnails of the three extra stages are made from screenshots of the game, so they aren't in this
repository: they're built into the release `burstlimit.exe` from `src/burstlimit_stage_thumbs.inc`. Without
that file the build still works, and those three entries show placeholder pictures.

---

## Running

```bat
run.bat
```

This starts `out\build\win-amd64-relwithdebinfo\burstlimit.exe` with `game_data_root` from the repository.
You can also copy `burstlimit.exe` and the `.dll` files from the build folder next to a `game_data_root`
folder and run it directly.

Settings are stored in `burstlimit.toml` (see `burstlimit.toml.example`). Most of them can be changed in the
settings menu (F1). Any setting can also be passed on the command line, e.g. `--frame_rate=60`.

### Controls
- Xbox, PlayStation and Nintendo Switch controllers work out of the box (also on the start screen and the
  installer).
- **Keyboard** (on by default, with or without a controller - both work together; the prompts then show the
  keys, from the same Xelu icon pack):

  | Key | Does | Pad |
  |---|---|---|
  | W A S D / arrow keys | Move (menus: select) | Left stick |
  | Enter | Menus: confirm (Start at the title). Fight: pause | A (+ Start) / Start |
  | Esc | Menus: back. Fight: pause | B / Start |
  | Space or L | Guard (menus: confirm) | A |
  | K or Backspace | Ki Blast (menus: back) | B |
  | J | Rush Attack | X |
  | I | Smash Attack | Y |
  | Q / E | Aura Spark / Transform | LB / RB |
  | U / O | Blow-Away Attack / Pursuit | LT / RT |
  | F / G | L3 (Ki charge) / R3 | L3 / R3 |
  | Tab | Back | Back |
  | Shift + arrows / Shift + WASD | D-pad | D-pad |
  | Numpad 8 4 6 2 | Right stick | Right stick |

  Every controller button's action can be changed in **Main Menu > Controller** (or F1 > GAME > Controller buttons).
  Every key can be changed in **F1 > KEYBOARD** ("Default keys" puts them back). **Keyboard player: Player 2**
  makes the keyboard player 2 next to a controller (local Versus: press Enter when the game asks player 2 for a
  controller). Keyboard play off: `mnk_mode = false`.
- **F1** or **Back + Start**: settings menu (the buttons can be changed to L3 + R3 in the menu). **Y** in the
  menu turns the free camera on or off.
- **F3**: FPS panel.
- **F7**: achievements window (controller: up / down, LB / RB tabs, B closes).
- Character select: **RB / LB** change the start form (transformation), next to **Y** (Change Color).
- **Insert**: free camera on / off. **Numpad 0**: freeze the game. Both keys can be changed in the settings
  menu (Game).
- Free camera: left stick moves, right stick looks, LB/RB down/up, LT/RT slower/faster, D-pad up/down zoom,
  D-pad left/right tilt, A hides the HUD, X freezes the game, Y resets, B exits.
- Input only goes to the focused window.

> **Stuck at 30 FPS on an NVIDIA GPU?** Don't set a **Max Frame Rate** of 60 for this game in the NVIDIA Control
> Panel / NVIDIA App: it locks the game to 30. Use the game's own **Frame rate** setting (F1 -> DISPLAY) instead.

### Training+ - since 0.8.3

Extra options for **offline Training** (Main Menu > Training). Versus, Z Chronicles and online fights are not
changed (Back does nothing extra there). Off: `training_plus = false`.

**Open the panel:** press **Back** during a Training fight (it pauses and opens Training+), or **Back** in the
Training pause menu (a "BACK  Training+ options" tag shows under it), or its **Training+** entry (since 0.8.4). In the panel: Up / Down move, **A** or Right
enters a category, Left / Right change a value, **A** runs an action, **B** goes back (B on the category list
closes the panel), **Back** closes it - you're back in the pause menu (B or Continue resumes the fight).
Keyboard: Tab is Back.

| In the fight | Does |
|---|---|
| **Back** | Pause + the Training+ panel |
| **Back + X** | 1st press: you control the dummy (push toward your fighter = the dummy walks toward you); 2nd: start recording; 3rd: stop and save the slot |
| **Back + Y** | Play the selected slot / stop |
| **Back + A** | Reset position right away (the game's own reset, no pause menu; Reset Location / swapped sides apply) |
| **Back + B** | Cancel the recording / stop the playback |
| **Back + LB / RB** | Pick the slot (1-5) that Back + X records and Back + Y plays; turns Playback Slot: Random off (since 0.8.5) |

| Category | Options |
|---|---|
| Practice Settings | **Opponent Actions** (Game Setting = the game's CPU Settings / Stand / **Repeat Action** / CPU (Battle) / Recording Playback in a loop), **Repeat Action** (Mega Crush, Heavy Smash, Aura Spark, Side Step up / down, Side Dash up / down, Dash Forward, Back Dash, Teleport, Teleport + Attack - about every 1.5 s; teleports are the Vanishing Move, so the dummy enters Aura Spark by itself when its Ki is full), **Neutral Guard** (Game Setting / No Guard / Guard All / After First Hit / Random), **Wake Up Action**, **Action After Block**, **Action After Hit** (Off / Slot 1-5 / Random Slot / one of the Repeat Action moves: the dummy does it on its first free frame - a reversal), **After Hit Timing** (On Recovery / on the 1st-5th hit of your combo / random - Mega Crush combo breakers), **Player / Opponent Health**, **Ki** (Normal / Infinite) and **Stun Gauge** (Normal / Never Stun) |
| Transformation | **Player / Opponent Transformation** (any form of the two fighters), **Restart With Forms**: the fight starts again in those forms in about 6 s, without the character select (the CPU settings are kept). With a form picked, Back + A is this restart too (the game's own reset puts the fighters back in their base form), so Reset Location Sky / Ground applies only without a start form |
| Recording | **Recording Slot** (1-5), **Record**, **Play**, **Playback Slot** (the recording slot / Random), **Playback Repeat** (Once / Loop), **Clear Slot**. Recordings are saved in `<user data>\training` and come back next time |
| Restart / Position | **Reset Location** (Current / Ground / Sky: plays the stage's own transition to its ground or aerial version first when needed, even with `stage_transitions` off; a stage without one resets where it is), **Position** (Default / Swapped Sides), **Reset Position**, **Restart Fight** |
| Display Settings | **Attack Info** (Hide / Player / Opponent / Both): total damage, combo damage (and % of the health), max combo damage, attack startup (frames), **frame advantage** (+ green, - yellow, red "Punishable" at -7 or worse on block), status, distance, **Defense** (your frames after Guard / Hit / Evade / Aura Guard, "~" = approximate) and **Hit Property** (Guard Break, Launch, Knockdown, Hit Stun, Blocked); **Frame Info**, **Recording Status** (the REC / PLAY line), **Online Rooms** (Off / Watch: the open Player Match rooms of your version at the top while you train - reads the lobby's room list only). The game's own command history and damage numbers stay in Training Settings > Display / Damage |
| Shortcuts / Restore All Defaults | The button list; every option back to its default (recordings are kept) |

Frame data is measured live at the game's 60 ticks per second: startup = the frames until the hit (or block)
lands, advantage = when the defender can act again minus when the attacker can (for example Goku's X jab:
7F startup, +6 on hit, +0 on block). Knockdowns show large + values (the defender is on the ground).

<p align="center">
<img src="res/screenshots/training_recording.png" alt="Training+: Recording" width="420">
<img src="res/screenshots/training_transform.png" alt="Training+: Transformation" width="420">
</p>
<p align="center">
<img src="res/screenshots/training_frames.png" alt="Training+: info panels with frame advantage" width="420">
<img src="res/screenshots/training_sky.png" alt="Training+: Reset Location Sky" width="420">
</p>

---

## Settings

| Setting | Default | Description |
|---|---|---|
| `start_screen` | `true` | The start screen before the game (Play, Mods, Settings, Update, who's online). |
| `update_check_url` | *(GitHub releases)* | Where the start screen looks for a newer release (empty = never). |
| `window_size` | *(empty)* | Window size when not fullscreen, e.g. `640x480` (empty = the default). |
| `present_letterbox` | `true` | Keep the picture's shape (16:9, or `aspect_ratio`) with black bars (off = stretch it to fill the window). |
| `aspect_ratio` | `16:9` | Picture shape: `16:9` (the original), `21:9`, `32:9` or `auto` (the window's / screen's shape, at least 16:9). Wider = more of the fight to the sides; menus, movies and the HUD keep their shape. |
| `widescreen_hud` | `edges` | With a wider `aspect_ratio`: `edges` = the battle HUD's sides (life bars, ki gauges) at the screen's edges, `center` = all of it in the middle 16:9. |
| `show_hud` | `true` | The fight's HUD (life and Ki gauges, portraits, prompts); off hides it during play, the pause menu still shows. |
| `menu_sounds` | `true` | The game's menu sounds on the start screen and in the settings menu. |
| `achievement_popups` | `true` | A popup in the game's menu style when you earn one of the game's achievements: its picture, name, description, gamerscore and trophy tier (each one pops once per profile; unlocks are kept in `<user data>\achievements\<profile>\424107DC.toml`). F1 > GAME also lists all 50. |
| `achievement_sound` | `tiers` | The sound with a popup: `tiers` (a sound per trophy tier, see below), `xbox` (a rising bloop), `playstation` (a bell sparkle), `custom` (your own file, see `achievement_sound_file`), `game` (one of the game's own sound effects, see `achievement_game_sound`) or `off`. The built-in chimes are original sounds made by the recomp at run time, not the consoles' own. |
| `achievement_sound_bronze` / `_silver` / `_gold` / `_platinum` | `sounds/trophy_<tier>.mp3` | With `achievement_sound = "tiers"`: every achievement is a trophy, from its gamerscore - **bronze** up to 15G (30 of the 50), **silver** 20-35G (14), **gold** 40G and up (6) - and the **platinum** pops after the achievement that completes the list (once: never for unlocks read back from the profile). Each tier plays its file, a `.wav` or `.mp3` (a full path or relative to the exe's folder); the defaults are the trophy sounds by Spade (free) in `sounds\`. Empty or missing = a chime made by the recomp for that tier. F1 > GAME > Trophy tiers shows each tier's popup and plays its sound. |
| `achievement_sound_file` | *(empty)* | With `achievement_sound = "custom"` (F1 > GAME > Achievement sound > Custom file): a `.wav` or `.mp3` to play, a full path or relative to the exe's folder. Empty = **drop your own sound in `sounds\achievement.wav` or `sounds\achievement.mp3` next to `burstlimit.exe`**. Any sample rate; follows `achievement_volume` and the game's Sound Effects volume. |
| `achievement_game_sound` | `SYSTEM_SE:17` | With `achievement_sound = "game"`: which of the game's sound effects, as `BANK:cue` (F1 > GAME > Game sound picks one), played from your own game files. |
| `achievement_volume` | `80` | Volume of the chime in percent, times the game's own Sound Effects volume. |
| `achievement_popup_position` | `bottom` | `bottom`, `bottom_left`, `bottom_right`, `top`, `top_left` or `top_right`. |
| `discord_presence` | `true` | Show what you're playing on your Discord profile. |
| `frame_rate` | *(empty)* | Frame rate cap: `30` (the original), `60`, `120`, `144`, `display` (the monitor's refresh rate) or `unlocked`. Empty = from `patch_60fps` and `vsync` (older settings). |
| `present_vsync` | `true` | VSync: each frame is shown whole from the monitor's next refresh, one per refresh, and a frame rate the refresh rate is a multiple of (60 on 60/120/240 Hz, 144 on 144 Hz, `display`) is locked to the monitor - even motion. G-Sync / FreeSync still work. `false` = present at once, tearing allowed. |
| `draw_resolution_scale_x/y` | `1` | Internal resolution scale: `1` = 720p, `2` = 1440p, `3` = 4K (sharper, heavier). With a wider `aspect_ratio`, X is raised to match (set Y; the settings menu's **Resolution** does). |
| `draw_resolution_percent` | `100` | Below 720p for slow GPUs (**Lower resolution** in DISPLAY): with the scale at `1`, the game renders at this percent of 1280x720 (`75` = 960x540, `50` = 640x360, 25-100) and the picture is stretched to the window. Off while DLSS / AMD FSR scene modes are on. |
| `graphics_preset` | `custom` | **Graphics preset** in DISPLAY: `low_end` = 1280x720 drawn at 960x540, `lowest` = at 640x360, both with DLSS / AMD FSR, picture filters and the blur effects off and at most 60 FPS. Changing one of those settings afterwards shows `custom` again. |
| `draw_resolution_height` | `0` | **Resolution** in DISPLAY by its height: `720`, `1080`, `1440`, `2160` (4K), `2880` (5K), `3240` (6K), `4320` (8K); sets the scale (a wider `aspect_ratio` renders wider). `0` = use `draw_resolution_scale_x/y`. 1080p and 6K need the Native renderer (Emulated draws them at the next whole step of 720p). |
| `gpu_native_renderer` | `true` | **Renderer** in DISPLAY (after a restart): `true` = Native (the default, faster), `false` = Emulated (the classic path; use it if something looks wrong). |
| `gpu_shader_storage_seed` | `true` | Merge the shaders / pipelines of a `shader_seed` folder next to the exe into the shader cache at startup (none is shipped). |
| `render_target_path_d3d12` | *(empty)* | **Render path** in DISPLAY (after a restart): empty = the fast path on every GPU, `rov` = Compatibility (much slower; only if the picture looks broken, e.g. on old Intel drivers). |
| `d3d12_adapter` | `-1` | Which GPU: `-1` = the most powerful one, `0`, `1`, ... = the `DXGI adapter N` lines at the top of `burstlimit.log`. |
| `present_effect` | `bilinear` | `bilinear` (off), `cas` (sharpening), `fsr`, `fsr2`, `fsr3` (AMD FSR upscaling). |
| `present_fsr_quality_mode` | `auto` | How far below the resolution FSR renders: `auto` (native), `nativeaa`, `quality`, `balanced`, `performance`, `ultra_performance`. |
| `field_of_view` | `100` | Field of view in percent of the original (50-200). |
| `depth_of_field` | `false` | Blurs the background behind the fighters. |
| `glow_blur` | `false` | Soft glow blur (leaves a halo around the characters at high resolution). |
| `motion_blur` | `false` | Directional blur during fast moves. |
| `free_camera` | `false` | Free camera (always off at startup). |
| `freeze_game` | `false` | Stops the fight and its cinematics for the free camera, offline only (always off at startup). |
| `bind_free_camera` / `bind_freeze_game` | `Insert` / `Numpad0` | Keyboard keys for the free camera and freeze. |
| `mnk_mode` | `true` | Keyboard play (the keyboard works as a controller, next to the pads). |
| `keyboard_player` | `1` | The player the keyboard controls: `1` (with the first controller) or `2`-`4`. |
| `keybind_a` ... `keybind_menu_back` | see Controls | The keys of keyboard play: a comma-separated list, a key optionally with `Shift+` / `Ctrl+` / `Alt+` (`keybind_x = "J"`, `keybind_lstick_up = "W,Up"`). |
| `hid_generic_mapping` | `true` | Controllers SDL doesn't know (some DirectInput-only and laptop gamepads) get a generic layout instead of being ignored. |
| `dlss_mode` | `off` | NVIDIA DLSS (RTX GPUs, experimental): `dlaa` (anti-aliasing at the chosen resolution), or `quality`, `balanced`, `performance`, `ultra_performance` (render lower and upscale). Native renderer: at NVIDIA's own ratio of any resolution, like a PC game (66.7% / 58% / 50% / 33.3%); Emulated: in whole steps of 720p (at 4K the first three render at 1440p and `ultra_performance` at 720p). |
| `dlss_preset` | `m` | DLSS model: `k`, `l` or `m`. |
| `fsr_mode` | `off` | AMD FSR for the 3D scene (FSR 4 on GPUs that have it, FSR 3.1.5 elsewhere), used while `dlss_mode` is off: `native_aa`, or `quality`, `balanced`, `performance`, `ultra_performance` (render lower and upscale; Native renderer: AMD's own ratios 67% / 59% / 50% / 33%, Emulated: whole steps like DLSS). |
| `fsr_sharpness` | `0` | AMD FSR's sharpening, `0` (off) to `1`. |
| `fsr_version` | `auto` | `auto` (the newest the GPU has), `4` or `3`. |
| `texture_lod_bias` | `0` | Texture detail: negative = sharper distant textures (-1 is NVIDIA's advice with DLSS). |
| `soft_filter` | `false` | The game's soft blur over the whole picture (made for 720p). |
| `start_forms` | `true` | RB / LB on the character select pick the start form. Online: the host's value is used by both. |
| `story_costumes` | `true` | The four Z Chronicles costumes on the character select. |
| `extra_stages` | `true` | The three Z Chronicles stages on the Versus / Training stage select (offline). |
| `extra_characters` | `true` | Extra characters from mods (`slot.toml`): R2 on the Versus / Training character select shows them (online too, since 0.7.1, when both players have the same mods). |
| `input_delay` | `reduced` | Offline fights: `reduced` = no extra delay, `original` = the game's own 3 frames. From the next fight; online uses `online_input_delay`. |
| `rb2_fx_scene_fix` | `true` | Since 0.8.1: fixes a bug of the original game - after Cell's ultimate or an ultimate clash the stage vanished (black background) for the rest of the fight on the normal stages. Offline and online. Since 0.8.2 it only steps in when the cinematic's scene has no stage loaded (in 0.8.1 it also blocked the real stage transitions: the transition cinematic repeated). |
| `stage_transitions` | `true` | Since 0.8.2: the short cinematic that sends the fight to the stage's aerial version after a big hit (Namek -> the space above Namek with Frieza's ship, ...). `false` = the fight stays on its stage (the hit is a normal hit). F1 -> GAME -> Stage transitions. Online the host's value is used (Player Match: the **Stage Transitions** room rule). |
| `training_plus` | `true` | Since 0.8.3: [Training+](#training---since-083) in offline Training (Back opens its panel; recording / playback, reversals, start forms, Reset Location, frame data). Never active in an online session. Its options and recordings are kept in `<user data>\training`. |
| `stage_transition_fix` | `true` | Since 0.8.2: a stage transition always has a stage to go to (the stage's own aerial / ground version when the save has none unlocked) and online it never depends on the two saves, so both PCs agree. |
| `drama_pieces` | `true` | Drama Pieces during fights; `false` = none (opening / ending scenes stay). Online: the host's value is used by both. |
| `ki_charge` | `false` | Hold L3 to charge Ki (Shin Budokai style). Online: the host's value is used by both. |
| `ki_charge_rate` | `16` | Ki added per frame while charging (the gauge holds 3000). |
| `button_a`, `_b`, `_x`, `_y`, `_lb`, `_rb`, `_lt`, `_rt`, `_l3`, `_r3` | `default` | What the button does in a fight (player 1): `guard`, `ki_blast`, `rush`, `smash`, `aura_spark`, `transform`, `blow_away`, `pursuit`, `ki_charge` (with `ki_charge` on), `none`, or `default` = as in the game's own Control Settings. Several buttons can have the same action. Player 2 of a local fight: `button_p2_a` ... `button_p2_r3`. |
| `skip_intro` | `false` | Start at the main menu: no logos, opening movie or title screen; the save is loaded on the way. |
| `mods_enabled` | `true` | Use the mods switched on in the Mods menu (`mods\mods.toml`). |
| `online_branding` | `true` | "Online" instead of "Xbox LIVE" in the menus and the Online Battle title. |
| `button_icons` | `auto` | Button icons in the game's prompts: `auto` (the controller in use - Xbox for an unknown pad - or the keys once the keyboard is used), `xbox` (Xbox Series), `playstation`, `switch` or `keyboard`. |
| `quick_menu_buttons` | `back+start` | Controller buttons for the settings menu: `back+start`, `l3+r3` or `none` (F1 always works). |
| `debug_overlay` | `false` | FPS panel (F3): FPS and 1% low of the real presents, frame time graph, render resolution, upscaler. |
| `debug_overlay_position` | `top-left` | `top-left`, `top-right`, `bottom-left` or `bottom-right`. |
| `patch_60fps` | `false` | Older 60 FPS setting, only used while `frame_rate` is empty. |
| `online_lobby_url` | *(empty)* | Lobby server WebSocket URL (`wss://.../v1/ws`). The release `burstlimit.toml` sets it to the project's lobby. Empty = LAN / Radmin VPN only. |
| `online_mode` | `auto` | `auto`: the lobby when `online_lobby_url` is set and `REX_XNET_IP` / `REX_XNET_SEARCH_IP` are not (so `Host_Online.bat` / `Join_Online.bat` keep the old way); `lobby` / `direct` force one. |
| `online_name` | *(empty)* | Your name in the lobby and in the game (max 15 printable ASCII characters). Empty = "Player". |
| `online_lobby_connect_early` | `true` | Lobby mode: connect to the lobby in the background as soon as the game starts and stay connected (since 0.7.2). |
| `online_connect_wait_ms` | `6000` | How long a search or Create Match waits for a lobby connection that is still being made. |
| `online_frame_rate_cap` | `true` | Online sessions run at 60 FPS whatever `frame_rate` is (both players the same speed). |
| `online_input_delay` | `auto` | Lobby matches: `auto` (from the ping; rollback fights at 2 to 4 frames), input delay in frames (`2`-`8`), or `off` for the game's own timing (`online_tick_sleep`). The host's value is used by both players. 0.8.1 turned an old `"4"` (the default of 0.7.x) into `auto` once; 0.8.2 and 0.8.6 turn any fixed number into `auto` once (`settings_epoch = 86` marks it done; 0.8.2 - 0.8.5 could save the host's delay into the guest's settings; with rollback a fixed delay is just input lag - you can set a number again afterwards); a value given on the command line is never changed. |
| `online_stats_overlay` | `ping` | Online fights: a small line in the bottom left corner with the netcode, the ping and the input delay (yellow above 150 ms, red above 250 ms); `full` also shows how many frames the fight runs ahead of the other player's inputs; `off` = none. F1 > ONLINE > Connection display. |
| `online_live_delay` | `true` | Lobby matches: either player can change the input delay for both during the match (Back + D-pad up / down, or F6 / F5; `bind_online_delay_up`, `bind_online_delay_down`). Off on either PC = it stays as picked. |
| `online_rules_host_health/attack/defense`, `online_rules_guest_health/attack/defense`, `online_rules_cutscenes` | `3` / `room` | Player Match rooms you host: the room rules you picked last (Health 1-8 bars, Attack and Defense 1-5, cut-scenes `room` / `on` / `off`), the menu's defaults for the next guest. |
| `online_input_channel` | `true` | Lobby matches: send every frame's input right away (off = only the game's own 3-frame packs). |
| `online_desync_check` | `true` | Lobby matches: compare the fight's state with the other PC every frame and log the first difference (`[OnlineDesync]`). |
| `online_hold_freeze` | `false` | Online: while the fight waits for the other player's input (short waits only), also stop the effect and HUD timers. |
| `online_redundancy` | `2` | Lobby matches: extra copies of every online datagram, sent `online_redundancy_delays_ms` (`5,12`) after it (`0` = off). |
| `online_join_timeout_ms` | `9000` | How long joining waits for the connection to the host. |
| `online_load_wait_s` | `90` | How long a match waits for the other PC while it is still loading (since 0.8.6; `10` = the game's own limit). |
| `online_ice_port_range` | *(empty)* | Local UDP port range for the direct connection, e.g. `50000-50100` (empty = any). |
| `online_ice_relay_only` | `false` | Test: connect only through the TURN relay. |
| `online_version` | *(empty)* | Test override of the version string rooms must match (empty = the build's). |
| `online_fast_tick` | `true` | Uses `online_tick_sleep` for the online match driver instead of the game's original 4-frame step. **Both players must use the same value.** |
| `online_tick_sleep` | `1` | Online input buffer for LAN / Radmin VPN (and lobby matches with `online_input_delay = "off"`, where the guest takes the host's): `0` = same PC / LAN, `1` = internet (recommended), `2` = high ping, `3` = original game (~1 s delay). Lower = less delay, but slow motion appears if the connection cannot keep up. **Both players must use the same value.** |
| `online_input_delay_test` | `true` | Resends unacknowledged online messages every 2 ticks instead of 6. |
| `texture_cache_pack_limits` | `true` | While a texture pack is used, raise the texture cache memory limits from the video memory (up to a quarter / half of it, at most 4096 / 8192 MB). |
| `vsync` | `true` | Older frame rate setting, only used while `frame_rate` is empty (`false` = unlocked). |
| `texture_dump_enabled` | `false` | Dump textures to `textures/dump`. |
| `texture_replace_enabled` | `false` | Load replacements from `textures/replace` (next to the exe). |
| `texture_replace_async` | `true` | Never wait for a replacement to decode: the original texture shows until it's ready (no stutter). |
| `texture_replace_preload` | `true` | Decode all the replacements in the background at startup, so they don't stutter the game when first used (keeps them in RAM; skipped for packs bigger than `texture_replace_ram_mb`). |
| `texture_replace_alpha` | `auto` | How the pack's images store transparency: `auto` (each image is compared with the game's texture it replaces; without one, a sample of the pack decides), `straight` (like the game's own textures) or `premultiplied` (converted to straight when loaded). Wrong = dark soft edges, glows, skies and decals. |
| `texture_replace_cache` | `true` | Since 0.8.4: keep an index and a fast copy of the pack (made once in the background, about the pack's size) so it loads in seconds. |
| `texture_replace_cache_folder` | `""` | Where that copy goes (empty = `textures\cache`). Use forward slashes, e.g. `"D:/bl_cache"`. |
| `texture_pack_url` | the HD Texture Pack (Google Drive) | Since 0.8.4: the pack for F1 > GRAPHICS > Download HD Texture Pack: a .zip / .rar / .7z link, a Google Drive share link or a pack catalog (.toml). Empty = no download item. |
| `texture_pack_size` / `texture_pack_sha256` / `texture_pack_credit` | the HD Texture Pack's | Since 0.8.4: size in bytes, SHA-256 and credit of the `texture_pack_url` archive (0 / empty = not checked). |
| `texture_pack_credit_link` | `https://linktr.ee/ssgprincevegeta` | Since 0.8.5: the pack author's page (start screen / F1 > GRAPHICS > Open in browser). |
| `texture_replace_ram_mb` | `3072` | RAM for decoded replacements; past it the least recently used ones are dropped. Raise it for big packs if you have the RAM (e.g. `12288` with 32 GB). |
| `texture_folder` | *(exe folder)/textures* | Override the textures folder. |
| `log_level` | `info` | `debug` / `info` / `warning` / `error`. |
| `log_file` | *(empty)* | Log file (relative paths are from the working folder). The release `burstlimit.toml` sets `burstlimit.log`, next to the exe; empty = numbered files in `logs`. |
| `ui_watchdog` | `true` | When the window stops answering for 5 s or more, the log says what it was busy with (and again when it answers). |

---

## Online play

Both players need the **same version** (rooms are only listed between identical builds).

### Through the online lobby (no VPN, no IP addresses) - since 0.4.0
The release `burstlimit.toml` already points `online_lobby_url` at the project's lobby
(`wss://burstlimit-lobby.azoxrag2.workers.dev/v1/ws`), so it just works:

- **Host:** Versus -> Online Battle -> Player Match -> **Create Match** -> pick the rules. Keep **Private
  Session OFF** (ON hides the room from the list). Wait in the Session Lobby.
- **Guest:** Versus -> Online Battle -> Player Match -> **Custom Match** -> leave every search page on
  **Random** -> the host's room shows with their name; pick it.
- Both press **Ready!** in the Session Lobby.
- If Windows Firewall asks, allow `burstlimit.exe` (private and public networks).
- Any controller can be used: online sign-in follows the controller you pressed Start with at the title
  (since 0.7.2).

The game connects to the lobby in the background as soon as it starts (`online_lobby_connect_early`), and
a slow first connection is retried within a few seconds; a search made while it is still connecting waits
for it (up to `online_connect_wait_ms`) instead of showing an empty list.

The two PCs connect directly (ICE: STUN hole punching), so no port forwarding is needed; when a direct
connection isn't possible they go through a TURN relay the lobby hands out per match. Your name in the lobby and
in the game is `online_name` in `burstlimit.toml` (max 15 characters; empty = "Player"). The guest
takes the host's online settings (`online_input_delay`, `online_input_channel`, `online_tick_sleep`,
`online_fast_tick`) for the session, and they can't change until it ends.

**Input delay** (`online_input_delay`, F1 -> GAME -> Online input delay): in lobby matches each player's input
is sent every frame, and both PCs run it a few frames later (the host's choice). **Auto** (the default since
0.8.0) picks it from the ping when the match starts: with rollback, 2 to 4 frames in the fight (more only at a very
high ping) and the ping's delay outside the fight; with Classic, the ping's delay. A fixed value (2-8) is used
as is: with Classic the fight only waits for the other player when the ping is higher than the delay covers -
one frame is 16.7 ms: about 2 frames per 25 ms of one-way ping plus a frame of margin. Rough guide: **2** for a
very low ping, **3-4** normal, **6-8** high ping. `Game default` (`off`) keeps the game's own timing
(`online_tick_sleep`, no rollback); the **Online input speed** item for it is only shown then.

**Changing the delay during a match** (`online_live_delay`, Classic lobby matches): either player presses **Back + D-pad up / down** or **F6 / F5** (2 to 8 frames). A line on screen shows the delay on both PCs, both switch on the same frame about a quarter of a second later, and the fight stays in sync. Raising it by N holds the last input for N frames; lowering it plays N frames in one, keeping the buttons pressed in them. Holding Back shows the current delay and ping. Each new match starts at the room's delay again. Rollback matches, Radmin / LAN matches and `online_input_delay = "off"` don't have it.

If something goes wrong online, the log (`burstlimit.log` next to the exe with the release `burstlimit.toml`)
has the connection (`[Lobby]`, `[ICE]`, `[OnlineLink]`), the waits (`[OnlineStalls]`) and any desync
(`[OnlineDesync]`).

The build's online version string is `burstlimit-<version>/net<protocol>`: release builds set it with
`-DBURSTLIMIT_VERSION_OVERRIDE=v0.4.0-alpha` (-> `burstlimit-v0.4.0-alpha/net2`). Without it, CMake uses the
release tag plus the git hash of this repository (`burstlimit-v0.4.0-alpha+abc1234`); when building from a copy
that isn't a git checkout, pass `-DBURSTLIMIT_GIT_DIR=<path to the checkout>`, otherwise every configure gets its
own `build<timestamp>` id. The override is a CMake cache value: pass it empty again
(`-DBURSTLIMIT_VERSION_OVERRIDE=`) for later non-release builds.

The lobby server is a Cloudflare Worker (WebSocket room list, signaling and TURN credentials); it only lists
rooms and helps the PCs find each other - the match itself is peer-to-peer.

### Rollback netcode (beta) - since 0.8.0
**This is new and still a beta: please report problems** (see below). In lobby matches the fight no longer waits
for the other player's input: each PC plays its own input right away (with the small Auto delay above), guesses
the other player's from their last one, and when the real input arrives and differs, the game goes back to that
frame, restores the fight's state and plays the frames again with it before the next picture is shown. You
may see a short jump of the other fighter at a high ping; your own inputs always come out on time.

- **Who uses it:** Player Match rooms use the host's **Netcode** room rule (Rollback by default, below); Quick
  Match and Ranked Match always use Rollback. Both players need the same version.
- **Outside the fight** (intros, READY?, the KO / time-up scenes, round changes, results) the match runs with the
  ping's input delay instead of rolling back, so cut-scenes and sounds play once and in sync.
- **Desync check:** both PCs compare the fight's state every frame. If they ever differ (a bug), rollback stops
  for the rest of that match and the match ends on both PCs with a notice, instead of going on out of sync.
- **Tested** with two copies on one PC through simulated network conditions: 30-120 ms ping, jitter, lost and
  late packets, 5 matches in a row, supers and transformations - the fight's state stayed the same on both PCs. **It hasn't been tested between two houses yet**, which is what this beta is for.
- **If something goes wrong:** host a Player Match room and pick **Netcode: Classic** in the Room Rules - the
  online of 0.7.x (lockstep with input delay, Back + D-pad changes it during the match). Please open an issue with
  both players' `burstlimit.log` (next to the exe), the ping and the characters (the rollback lines are
  `[OnlineRollback]` / `[OnlineDesync]`).
- Rollback costs some CPU in online fights (a rewind replays up to a few frames at once); offline, the code that
  makes it possible costs a few percent.
- **Since 0.8.1:** no more slow motion when a fighter transforms (at a very high ping, above ~200 ms, the fight can
  still slow down for a moment then); the fight keeps 60 FPS while rollback works; fixes for crashes and frozen
  screens in matches with transformations; a connection line in the corner of online fights (netcode, ping, delay;
  `online_stats_overlay`); "Waiting for the other player..." when the fight has to wait for their input; the delay
  keys in a rollback match tell you the automatic delay and the ping. If the game crashes, it writes
  `burstlimit.log.hangraw.txt` next to the log - please send it with the log.
- **Since 0.8.2:** stage transitions work again online and offline (0.8.1 played the transition cinematic over and
  over and left the fighters above the old stage, issue #33); both PCs always go to the same aerial stage; the
  input delay is set back to **Auto** once (a fixed number from an older setup meant extra input lag with
  rollback); a crash guard for released textures also covers bad (not only empty) texture pointers.
- **Since 0.8.6** (both players need it): at about 160 ms ping the fight shows less than half as many repeated
  pictures as 0.8.5 and the fight clock no longer skips (two copies on one PC, simulated ping); **Auto** uses 3 or 4 frames instead of 2 at a high ping,
  which makes the other fighter jump less; a PC that freezes for a few seconds in a fight no longer puts the two PCs
  out of sync; a match that can't go on ends with a message that says why; the two PCs compare the match's settings,
  characters and start forms before the fight; a PC that loads more than 10 seconds longer than the other no longer ends
  the match; and the host's input delay is no longer saved into the guest's settings.

### Room rules (Player Match) - since 0.6.0
When a guest joins your Player Match room, you (the host) get a **Room Rules** menu: each player's **Health**
(1-8 bars), **Attack** and **Defense** (1-5, 3 = normal), the **Time Limit**, the **Rounds** and the
**Opening/Ending Cut-Scene**. The guest sees "The host is choosing the battle settings" and then the rules;
the host's menu closes once the guest's game has them, so both PCs always fight with the same rules (they stay
for Fight Again). The time and rounds start from the ones you picked in Create Match, and your choice is shown
in the room list and in **View Battle Rules**. Your last choice is the default next time (`online_rules_*`).
Ranked Match and the older Radmin VPN / LAN way keep the game's rules and show no menu. Both players need 0.6.0.

Since 0.8.0 the menu has a **Netcode** row: **Rollback** (the default) or **Classic** (the lockstep online of
0.7.x, with the live input delay). It's the host's choice for both players, the guest sees it in the rules box,
and the host's last pick is kept (`online_rules_netcode`).

Since 0.8.2 there is a **Stage Transitions** row (ON / OFF, under Netcode): OFF keeps the fight on its stage (no
transition cinematic). The guest's rules box shows it ("Stage Change"), and the host's last pick is kept
(`online_rules_stage_transitions`). Quick Match and Ranked use the host's `stage_transitions` setting.

### Ranked Match and leaderboards - since 0.5.0
- **Ranked:** Versus -> Online Battle -> **Ranked Match**: one player creates a match, the other searches (Quick
  Match or Custom Match). Rooms are offered closest Grade / Power Level first.
- Power Level and Grade use the game's own formula (start 5000). A battle counts once **both** PCs report the same
  result; if one player quits mid-battle, the one who stayed gets the win after 90 seconds. At most 10 rated
  battles per pair of players per day (later ones still count as battles).
- Player Match battles count too (battles, wins, losses, favourite character), without changing the Power Level.
- **Leaderboard** (Versus -> Online Battle -> Ranked Match -> Leaderboard) shows the online players; next to each row: battles,
  wins, losses and favourite character (`ranked_overlay`). The gamer card shows a player's record. The same
  rankings are in the settings menu: F1 -> ONLINE -> **Online rankings**.
- The first time you go online, the game gets an online identity from the lobby (saved as
  `Documents\burstlimit\online_identity.json`, next to your saves). Keep that file to keep your record.

### Older method: Radmin VPN / LAN

Still works, and doesn't use the lobby (`Host_Online.bat` / `Join_Online.bat` set `REX_XNET_IP`, which makes
`online_mode = auto` pick the direct path even with `online_lobby_url` set).

1. Install [Radmin VPN](https://www.radmin-vpn.com/) and join the same network (or use a normal LAN).
2. **Host:** run `scripts\Host_Online.bat`, enter your own Radmin IPv4, then create a Player Match session.
3. **Join:** run `scripts\Join_Online.bat`, enter your own Radmin IPv4 and then the host's IPv4, then search
   for a Player Match session.

The game uses UDP port **59395** on the network (port 1000 inside the game). Allow `burstlimit.exe` through
Windows Firewall if the other player cannot connect.

This method uses **Online input speed** (`online_tick_sleep`, both players the same value) - in the settings menu
it shows when **Online input delay** is set to **Game default**.

Environment variables used by the online layer:

| Variable | Meaning |
|---|---|
| `REX_XNET_IP` | Your IPv4 address (reported to the game as your Xbox LIVE address). |
| `REX_XNET_SEARCH_IP` | Joining side: the host's IPv4 (the session search returns this lobby). |
| `REX_XNET_BIND_IP` | Optional: bind the game's sockets to this local address only. |

### Testing online on one PC
`scripts\Local_Online_Test.bat` starts two copies of the game (host on `127.0.0.1`, join on `127.0.0.2`).
Switch between the windows with Alt+Tab; the controller follows the focused window.

---

## Mods

Mods are folders in `mods\` next to `burstlimit.exe`:

```
mods/
├─ mods.toml              (written by the Mods menu: enabled = ["My_Goku"])
└─ My_Goku/
   ├─ mod.toml            (optional: name = "...", author = "...", version = "...", description = "...")
   └─ BCGOK002.NUX        (replaces the file of that name in LONG2DATA_US.CPK)
```

- File names are the names inside `LONG2DATA_US.CPK`; a path such as `PAC\CMN\CH\BCGOK\BCGOK002.NUX` works when
  a name alone isn't unique.
- PlayStation 3 models and textures (`NDP3` / `NTP3`) are converted to the Xbox 360 formats when the mod loads.
- Turn mods on or off in **Main Menu > Mods** (Browse mods, then Apply). They apply right away, from each file's
  next load. When two mods replace the same file, the one later in alphabetical order wins.
- The game's own files are never changed: the game reads a virtual copy of the archive with the mod files in it.
- Online, the mods in use are part of the version string, so rooms only match players with the same mods.
- Mods can't be changed during an online session.
- A mod can also add an **extra character** with a `slot.toml` (the format is at the top of
  `src/burstlimit_slots.cpp`): it plays as one of the game's characters with its own files (under new names, which
  only the paths `slot.toml` names may add to the archive), and R2 on the Versus / Training character select shows
  it. New names and extra characters change after a restart. Online (lobby matches, since 0.7.1) extra
  characters work when both players use the same mods.
- A mod can add a **stage** with a `stage.toml` (since 0.8.7; offline, one added stage at a time). It runs as one of
  the game's stages and brings its own files under new names:

  ```toml
  name = "My Stage"                              # on the stage select
  base = "8"                                     # the game's ground stage it runs as: an even id, 0-24 (8 = Plains)
  nux = "PAC/CMN/BG/BBMYST/BBMYST.NUX"           # ground version: model and scene
  amb = "PAC/CMN/BG/BBMYST/BBMYST.AMB"
  air_nux = "PAC/CMN/BG/BBMYSA/BBMYSA.NUX"       # aerial version (optional)
  air_amb = "PAC/CMN/BG/BBMYSA/BBMYSA.AMB"
  picture = "picture.bin"                        # its card: 540x236 DXT5
  music = "MYSTAGE.AIX"                          # its own music (optional)
  ```

  All keys are at the top of `src/burstlimit_modstage.cpp`, the art around the card in
  `src/burstlimit_modstage_menu.cpp`, the music format in `src/burstlimit_modmusic.cpp`.
- A mod can add a **form** by bringing that form's model and skeleton (since 0.8.7; made and tested for offline
  fights). RB transforms into it, and RB / LB on the character select start the fight in it:

  | Form | Files in `PAC/CMN/CH/` | Settings |
  |---|---|---|
  | Goku, Super Saiyan 2 (after Super Saiyan) | `BCGOK/BCGOK003.NUX`, `.AMB` | `goku_ssj2` |
  | Goku, Super Saiyan 4 (after Super Saiyan 2, which must be there too) | `BCGOK/BCGOK004.NUX`, `.AMB` | `goku_ssj4`, `goku_ssj4_aura`, `goku_ssj4_glow` |
  | Vegeta, 4th form (after Super Vegeta) | `BCVGT/BCVGT003.NUX`, `.AMB` | `vegeta_extra_form`, `vegeta_extra_form_name`, `_aura`, `_glow`, `_look` |

  The last digit is the form, the one before it the colour (`BCVGT013.NUX` = colour 2). Moves, effects, aura and
  voice come from the character's usual files (`BCVGTM0.AMB`, `BSP_VGT.AMB`, `BAR_VGT.AMB`, ...) in the same mod.
  The details are in `src/burstlimit_forms.cpp`.

---

## Known issues

- **Rollback netcode is a beta (0.8.0 - 0.8.7)**: it has mostly been tested with two copies on one PC through
  simulated ping, jitter and packet loss. At a very high ping (above ~200 ms) a transformation can still slow the
  fight down for a moment. If a match desyncs it ends with a notice; if rollback
  gives you trouble, pick **Netcode: Classic** in the Player Match Room Rules and please report it with both
  logs. The Room Rules menu only opens when a guest joins, so to switch the netcode between matches the guest
  leaves and joins again.
- The lobby online is new (0.4.0): it was tested between two houses (4-6 ms ping, 15,000 desync checks without
  a difference), but some networks may still fail to connect, and desyncs are possible. Online through Wine /
  Proton hasn't been tested.
- Ultrawide (`aspect_ratio` wider than 16:9): outside the fights, a few full-screen pictures (the character
  select's backdrop and bands) are stretched to the width; the other menus and the movies stay 16:9.
- AMD FSR 4 hasn't been tested on AMD hardware yet (FSR 3.1.5 was, on an NVIDIA GPU).
- A wider field of view can show missing objects at the edges of the screen: the game doesn't draw what it
  doesn't expect to be seen.
- FSR 2 and FSR 3 can leave trails behind moving characters, as the game has no motion vectors for them.
- NVIDIA DLSS / DLAA needs an NVIDIA RTX GPU (on others the option does nothing). The upscaling modes only render
  in whole steps of the resolution scale (at 4K, Balanced renders at 1440p like Quality, not at NVIDIA's exact
  ratio), and at 1280x720 they're all DLAA.
- On the stage select, Wasteland and Seaside Cliffs show the Mountains background and banner behind the list,
  and RANDOM's quick flicker only shows the original stages (the pick itself includes the new ones).
- Linux has been tested through vkd3d-proton and DXVK (the translation Proton uses) on NVIDIA and AMD GPUs, but
  not on a Linux machine yet. Wine's own Direct3D 12 (plain Wine without vkd3d-proton) isn't supported - use
  the Linux zip or Proton.
- The start screen's Update button and the Discord status haven't been tested through Wine / Proton yet.
- The Xbox LIVE friends list is not implemented (Friend Rankings stay empty). The game's "Battle Records" ratios
  are still the local ones.
- Running two copies on one PC (local online test) can drop frames on slower machines.

---

## Project layout

| Path | Contents |
|---|---|
| `burstlimit_manifest.toml` | Recompiler manifest: entry point, extra functions and mid-asm hooks (game patches). |
| `src/burstlimit_patches.cpp` | Implementation of the game patches (frame rate, online latency, post effects, field of view). |
| `src/burstlimit_camera.cpp` | Free camera / photo mode, the HUD option. |
| `src/burstlimit_widescreen.cpp` | Ultrawide / aspect ratio: the wider view and the 2D placement (HUD at the edges). |
| `src/burstlimit_online_rules.cpp` | Player Match room rules: the host's menu, the guest's panel, View Battle Rules and the room list. |
| `src/burstlimit_online.cpp`, `src/burstlimit_netinput.cpp` | Online: version string, synced settings, notices; per-frame input channel, exact input delay, desync check. |
| `src/burstlimit_app.h`, `src/main.cpp` | Application entry point and the settings menu. |
| `src/burstlimit_install.cpp` | First-start install from the `.iso` (XDVDFS read, US check, copy). |
| `src/burstlimit_mods.cpp` | Mods menu, virtual archive with the mod files, PS3 -> Xbox 360 model conversion. |
| `src/burstlimit_slots.cpp` | Extra characters from mods (`slot.toml`): the character select's R2 page and the fighter's own files. |
| `src/burstlimit_modstage.cpp`, `_modstage_menu.cpp`, `_modmusic.cpp` | A stage from a mod (`stage.toml`), its art on the stage select and its music. |
| `src/burstlimit_kicharge.cpp` | Ki charge (hold L3). |
| `src/burstlimit_buttonmap.cpp` | Free button mapping: any action on any controller button in a fight. |
| `src/burstlimit_buttonscreen.cpp` | Its screen: the controller picture with every button's action (main menu > Controller). |
| `src/burstlimit_drama.cpp` | Drama sequences on / off (the fight's Drama Piece slots). |
| `src/burstlimit_exit.cpp` | Exit Game (main menu entry, settings menu item). |
| `src/burstlimit_branding.cpp` | "Online" instead of "Xbox LIVE" (text and title art). |
| `src/burstlimit_saves.cpp` | Save export / import. |
| `src/burstlimit_quickfight.cpp` | Debug / automated tests only: `--quick_fight=<spec>` (or the console command `quick_fight_now <spec>`) goes straight into a Training or Versus fight, e.g. `--quick_fight=training,goku:ssj,krillin,plains`, or into Z Chronicles episode 1 (`zc`; `zc,save` goes through the title's storage prompt first, which the game needs to award the episode's achievement). Does nothing unless it's used. |
| `src/burstlimit_achievements.cpp` | The achievement popup (game-styled toast, queue, trophy tiers and the platinum, sounds per tier with chimes made at run time as the fallback) and its settings; debug `achievement_test <id\|all\|tier>`, `achievement_tier_test <bronze\|silver\|gold\|platinum\|all>`, `achievement_unlock <id>`, `achievement_list`, `achievement_sound_test`, `one_hit_kill`. |
| `src/burstlimit_buttons.cpp` | PlayStation / Switch button icons and keyboard key icons, drawn into the game's textures as they load (`burstlimit_button_icons.inc` / `burstlimit_key_icons.inc`: the icons, made by `scripts/make_button_icons.py` / `scripts/make_key_icons.py`). |
| `res/` | Application icon (embedded into the exe); `res/sounds`: the trophy sounds by Spade (copied to `sounds\` next to the exe by the build, their credit to `licenses\`). |
| `generated/rexglue.cmake` | ReXGlue build glue. `generated/default/` is produced by the build. |
| `thirdparty/rexglue-sdk` | ReXGlue SDK (submodule, `burstlimit` branch). |
| `scripts/` | Online launch helpers; `make_button_icons.py`. |

Game changes are made with `[[entrypoint.midasm_hook]]` entries in the manifest, never by editing the
generated code (it is regenerated on every build).

---

## Credits

- [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk) - the recompiler and runtime this project is built on.
- [Xenia](https://github.com/xenia-project/xenia) - the Xbox 360 emulator whose kernel and GPU work ReXGlue builds on.
- NVIDIA DLSS (DLAA), under the NVIDIA RTX SDKs license. NVIDIA, GeForce RTX and DLSS are trademarks of NVIDIA
  Corporation; this project is not affiliated with or endorsed by NVIDIA.
- AMD FidelityFX (FSR).
- [libjuice](https://github.com/paullouisageneau/libjuice) (ICE / STUN / TURN for online play), MPL-2.0, used
  unmodified (`thirdparty/rexglue-sdk/thirdparty/libjuice`).
- [Xelu's Free Controller Prompts](https://thoseawesomeguys.com/prompts/) by Nicolae "Xelu" Berbece, CC0 (public
  domain) - the PlayStation and Nintendo Switch button icons and the keyboard key icons.
- HD Texture Pack by **Prince Vegeta** ([@SSGPrinceVegeta](https://x.com/SSGPrinceVegeta), https://linktr.ee/ssgprincevegeta) - the pack the game can download (F1 > GRAPHICS > Download HD Texture Pack); it is not included in the release.
- Trophy sounds by Spade (free) - the default achievement sounds (`achievement_sound = "tiers"`), `res/sounds`, shipped as `sounds\trophy_*.mp3`.
- Dragon Ball Z: Burst Limit © Bird Studio/Shueisha, Toei Animation. Published by Bandai Namco Games.

## Disclaimer

This project is not affiliated with or endorsed by Bandai Namco, Microsoft or any rights holder. It does not
include any game assets; you must own the game to use it.
