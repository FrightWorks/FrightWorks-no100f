<h1 align="center">
  <img src="docs/readme/banner.png" alt="FrightWorks: Night of 100 Frights" width="100%">
</h1>

<p align="center">
  <b>Scooby-Doo! Night of 100 Frights</b> (GameCube, 2002) as a native game for Windows and Linux.<br>
  No emulator, and no game data included: bring your own disc.
</p>

<p align="center">
  <a href="https://frightworks.dev/games/no100f/">Website</a> ·
  <a href="docs/playing.md">Player's guide</a> ·
  <a href="https://discord.gg/DnE5QcpNUF">Discord</a> ·
  <a href="https://github.com/FrightWorks/FrightWorks-no100f/issues">Report a bug</a>
</p>

<p align="center">
  <a href="https://github.com/FrightWorks/FrightWorks-no100f/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/FrightWorks/FrightWorks-no100f?label=release&color=f4a63a&labelColor=171b3d"></a>
  <a href="https://discord.gg/DnE5QcpNUF"><img alt="Discord" src="https://img.shields.io/discord/1574226034293735575?label=Discord&logo=discord&logoColor=white&color=2fa96f&labelColor=171b3d"></a>
  <a href="LICENSE"><img alt="License: GPLv3" src="https://img.shields.io/badge/license-GPLv3-7b86e8?labelColor=171b3d"></a>
</p>

<p align="center">
  <a href="https://github.com/FrightWorks/FrightWorks-no100f/releases/latest/download/FrightWorks-win-Setup.exe"><img alt="Download for Windows (installer)" src="docs/badges/download-windows.svg" height="46"></a>
  <a href="https://github.com/FrightWorks/FrightWorks-no100f/releases/latest/download/FrightWorks.AppImage"><img alt="Download for Linux (AppImage)" src="docs/badges/download-linux.svg" height="46"></a>
  <a href="https://recomplauncher.com/game/frightworks-no100f"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="46"></a>
</p>

<a href="https://frightworks.dev/games/no100f/"><img src="docs/readme/hero.jpg" alt="Scooby in front of Mystic Manor, with the Mystery Machine parked on the left"></a>

<p align="center">
  <sub>More screenshots on <a href="https://frightworks.dev/games/no100f/">frightworks.dev</a>.</sub>
</p>

## Get started

### 1. What you need

| You need | Details |
| --- | --- |
| **A PC** | Windows 10 or 11 (64-bit), or Linux x86_64 with glibc 2.34+ and Vulkan (beta) |
| **Your own disc** | Night of 100 Frights for GameCube, **USA v1.01**: Game ID `GIHE78`, revision 1 |
| **As a disc image** | `.iso`, `.gcm` or `.ciso`. Not `.rvz`, `.gcz`, `.wia` or NKit: [how to convert one](docs/disc.md) |

No game data is included. The game checks your disc image when you choose it, and so does the FrightWorks Launcher; see
[which disc version do I have?](docs/disc.md)

### 2. Pick a download

All of them are on the [latest release](https://github.com/FrightWorks/FrightWorks-no100f/releases/latest).

| Download | For | What to know |
| --- | --- | --- |
| [FrightWorks Launcher](https://github.com/FrightWorks/FrightWorks-launcher/releases/latest) | Windows and Linux | One launcher for every FrightWorks game: installs, updates and starts them, with all their settings ([details](docs/playing.md#installing)) |
| [`FrightWorks-win-Setup.exe`](https://github.com/FrightWorks/FrightWorks-no100f/releases/latest/download/FrightWorks-win-Setup.exe) | Windows, installed | No admin rights. The FrightWorks Launcher finds it and keeps it up to date |
| `FrightWorks-<version>-Windows-x64.zip` | Windows, portable | Unzip anywhere; everything stays in that folder |
| [`FrightWorks.AppImage`](https://github.com/FrightWorks/FrightWorks-no100f/releases/latest/download/FrightWorks.AppImage) | Linux (beta) | `chmod +x` it and run it |
| `FrightWorks-<version>-Linux-x64.tar.gz` | Linux (beta), portable | Extract it and run `./FrightWorks-No100F` in the `FrightWorks` folder |
| [RecompLauncher](https://recomplauncher.com/game/frightworks-no100f) | Windows and Linux | Installs and updates the portable build, sets up your disc and starts the game ([details](docs/playing.md#installing)) |

### 3. Play

Open **FrightWorks** (or the FrightWorks Launcher, which shows the game once it's installed, and press **Play**). The
first time, the game asks for your disc image.

- Windows may warn about an unknown publisher, because the setup isn't code-signed: **More info** > **Run anyway**.
- Coming from an earlier version or from Refrightened? Your saves and settings
  [are brought over](docs/playing.md#coming-from-an-earlier-version-or-refrightened).
- [More on Linux](docs/playing.md#linux-beta), and [where your saves and settings are](docs/playing.md#where-your-files-are).

| Key | |
| --- | --- |
| **F10** (or the controller's **Back**/**Select**) | Settings |
| **F11** | Fullscreen |
| **F2** / **F3** | Screenshot / video (video needs Developer tools) |
| **F8** | Dev menu (needs **F10 > Extras > Developer tools**) |
| **F1** | Opens this page |

## Features

- **Picture:** up to 4K, in true widescreen (16:9, fill, cinematic 2.39:1) or the original 4:3; 30 or 60 fps; MSAA; HDR
  with brightness calibration
- **Sharper menus:** menu lettering, and the pause menu and map icons, redrawn sharp with no texture pack needed
- **Effects:** motion blur and cartoon ink outlines. Experimental: ambient occlusion, bloom, and frame interpolation to
  120 or 180 fps
- **Controls:** gamepads and keyboard, remappable in the launcher or in game; button prompts match your Xbox,
  PlayStation or Nintendo controller; optional original Xbox button layout; the launcher works fully with a controller
- **HD texture packs (optional):** downloaded when you choose them, in the launcher (Extras > Textures) or in game
  (F10 > Extras > Texture packs): Scooby-HD by
  dogerki, and the menu pack (menu screens at 8x and the HD Creeper window)
- **From your own PS2 or Xbox disc (optional):** live story cutscenes instead of the GameCube's movies (the Xbox disc
  also has the ending), and from an Xbox disc its uncompressed textures and hiss-free sound.
  [More](docs/ps2-xbox-extras.md)
- **Mods:** ones that replace game files or textures, and [patch mods](docs/mod-patches.md) that add things to a level
  without sharing game data
- **Saves:** GameCube memory-card saves; saves from Refrightened and earlier versions are brought over
- **Achievements:** unlocked as you play, listed in the launcher and in game (F10); RecompLauncher shows them too
- **Speedrun timer:** speedrun.com's categories, splits at each boss, and an overlay with the time without loads
- **Discord status:** the level you're in and your progress, while the Discord app runs (can be switched off)
- **No launcher needed:** started on its own, the game sets your disc up and F10 has every setting, the texture packs,
  discs and mods, which a controller can browse for
- **Extras:** the Xbox version's Creeper window animation in the Mystic Manor courtyard; holiday events that follow the
  real date, or pick one (or confetti fireworks); skip the intro movies
- **Fixed:** 3D sounds pan to the correct side (the original game had left and right swapped); sounds the GameCube game
  never plays, such as footsteps, breaking platforms and waterfalls, are heard as on the PS2

## Need help?

| Question | Where to look |
| --- | --- |
| Which disc version do I have? | [Disc versions](docs/disc.md) |
| Where are my saves, settings and screenshots? | [Where your files are](docs/playing.md#where-your-files-are) |
| How do updates work? | [Updates](docs/playing.md#updates) |
| Controllers, keyboard and the Xbox layout | [Controllers and keyboard](docs/playing.md#controllers-and-keyboard) |
| Settings, texture packs and keys | [Settings and keys](docs/playing.md#settings-and-keys) |
| Using a PS2 or Xbox disc | [PS2 and Xbox extras](docs/ps2-xbox-extras.md) |
| What's known to be broken? | "Known issues" in the [latest release notes](https://github.com/FrightWorks/FrightWorks-no100f/releases/latest) |
| Something else | The [FrightWorks Discord](https://discord.gg/DnE5QcpNUF) for help, mods and news, or [open an issue](https://github.com/FrightWorks/FrightWorks-no100f/issues) |

## About

The game's PowerPC code is recompiled ahead of time to C++ with
[WiiCompiled](https://github.com/patchzyy/Wiicompiled), so there is no CPU emulator: the console's graphics, audio and
system calls are reimplemented underneath.

FrightWorks continues [Scooby-Doo: Refrightened](https://github.com/josiahg2502-glitch/Scooby-Doo-Refrightened) by JosiahG,
which it split off from on October 31, 2026 (version numbers carry on from its v1.0.2).

Other FrightWorks games: [Unmasked](https://github.com/FrightWorks/FrightWorks-unmasked) (GameCube, 2005; in
development) and [Mystery Mayhem](https://frightworks.dev/games/mystery-mayhem/) (GameCube, 2004; planned).

## Building and contributing

- [Building](docs/building.md) on Windows or Linux
- [Testing and debugging](docs/testing.md)
- [Patch mod format](docs/mod-patches.md)
- Using an AI agent? Have it read [`.agents/REPO.md`](.agents/REPO.md) first: the repo's rules and how to test.

## Credits

| Who | For |
| --- | --- |
| [Loneranger419](https://github.com/Loneranger419) | FrightWorks |
| [BitsofBitsofBits](https://github.com/BitsofBitsofBitsofBits) | Fright Wrangler, Master of Mysteries, and Scooby Snack Technician |
| [Junkaholic55](https://github.com/Junkaholic55) | Linux port, the launcher for Windows and Linux, motion blur, ambient occlusion, ink outlines and bloom |
| JosiahG | Original port, [Scooby-Doo: Refrightened](https://github.com/josiahg2502-glitch/Scooby-Doo-Refrightened) |

Built on:

- [WiiCompiled](https://github.com/patchzyy/Wiicompiled) by patchzyy and contributors (GPLv3); Aurora by Luke Street
  (MIT); other components in [`wiicompiled/THIRD-PARTY-NOTICES.md`](wiicompiled/THIRD-PARTY-NOTICES.md)

With:

- HD texture pack (optional download) by **dogerki**
  ([Dolphin forums](https://forums.dolphin-emu.org/Thread-scooby-doo-night-of-100-frights-hd-texture-pack-ai))
- Button prompts from [Kenney's Input Prompts](https://kenney.nl/assets/input-prompts) (CC0)
- Launcher and in-game menu lettering, and the lettering in this page's banner:
  [Luckiest Guy](https://fonts.google.com/specimen/Luckiest+Guy) by Astigmatic (Apache 2.0); in-game menu text:
  [Roboto](https://fonts.google.com/specimen/Roboto) by Christian Robertson (Apache 2.0)

## License

GPLv3 ([`LICENSE`](LICENSE)); bundled components keep their own licenses. FrightWorks is a modified version of
Scooby-Doo: Refrightened by JosiahG, changed by Loneranger419 from 2026-10-31 on (the git history lists every change).

Not covered by the GPL (these stay under their owners' terms):

- `wiicompiled/runtime/assets/fonts/LuckiestGuy-Regular.ttf`, and the launcher's copy of it (`fonts/` in the
  `launcher/` submodule): the Luckiest Guy font by Astigmatic, Apache License 2.0
  ([`LuckiestGuy-LICENSE.txt`](wiicompiled/runtime/assets/fonts/LuckiestGuy-LICENSE.txt))
- `wiicompiled/runtime/assets/fonts/Roboto-Medium.ttf`: the Roboto font by Christian Robertson, Apache License 2.0
- `docs/`: screenshots of the game and the launcher

Scooby-Doo ™ & © Hanna-Barbera / Warner Bros. Night of 100 Frights © THQ / Warner Bros. Interactive, developed by
Heavy Iron Studios. Unofficial fan project, not affiliated with or endorsed by them. The repository contains no game
code or assets; the game's data is read from your own copy.
