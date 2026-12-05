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
  <a href="https://github.com/FrightWorks/FrightWorks-no100f/releases/latest/download/FrightWorks-win-Setup.exe"><img alt="Download for Windows (installer)" src="docs/badges/download-windows.svg"></a>
  <a href="https://github.com/FrightWorks/FrightWorks-no100f/releases/latest/download/FrightWorks.AppImage"><img alt="Download for Linux (AppImage)" src="docs/badges/download-linux.svg"></a>
  <a href="https://recomplauncher.com/game/frightworks-no100f"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg"></a>
</p>

> [!IMPORTANT]
> **No game data is included.** You need your own **GameCube USA v1.01** disc image (Game ID `GIHE78`, revision 1) as
> `.iso`, `.gcm` or `.ciso`. The launcher checks it for you; see [which disc version do I have?](docs/disc.md)

![Scooby in front of Mystic Manor, with the Mystery Machine parked on the left](docs/readme/hero.jpg)

<p>
  <img src="docs/readme/manor.jpg" width="32%" alt="The manor's entrance hall">
  <img src="docs/readme/shipwreck.jpg" width="32%" alt="The shipwreck in the rain">
  <img src="docs/readme/cliffs.jpg" width="32%" alt="A torch-lit walkway on the cliffs">
</p>

The game's PowerPC code is recompiled ahead of time to C++ with
[WiiCompiled](https://github.com/patchzyy/Wiicompiled), so there is no CPU emulator: the console's graphics, audio and
system calls are reimplemented underneath.

FrightWorks continues [Scooby-Doo: Refrightened](https://github.com/josiahg2502-glitch/Scooby-Doo-Refrightened) by JosiahG,
which it split off from on October 31, 2026 (version numbers carry on from its v1.0.2).

## What it adds

### A sharper picture

![The same view twice: the original 4:3 picture at 480p beside FrightWorks in widescreen with 8x MSAA, with a close-up of each](docs/readme/compare-picture.jpg)

<sub>Both halves are FrightWorks: on the left set to the original 4:3 at 480p, on the right in widescreen at the window's
resolution with 8x MSAA.</sub>

- Up to 4K, in true widescreen (16:9, fill, cinematic 2.39:1) or the original 4:3
- 30 or 60 fps, MSAA, HDR with brightness calibration
- Menu lettering, and the pause menu and map icons, redrawn sharp with no texture pack needed
- Motion blur and cartoon ink outlines
- Experimental: ambient occlusion, bloom, and frame interpolation to 120 or 180 fps

![The manor with the effects off, with ink outlines, and with bloom](docs/readme/effects.jpg)

### Your controller, your buttons

<p align="center">
  <img src="docs/readme/prompts.jpg" width="640" alt="The same in-game prompt with Xbox, PlayStation and Nintendo button icons">
</p>

- Gamepads and keyboard, remappable in the launcher or in game; button prompts match your Xbox, PlayStation or
  Nintendo controller
- Optional original Xbox button layout, picked automatically for Xbox controllers if you like
- The launcher works fully with a controller

### More from your other discs

If you also own the PS2 or Xbox version, FrightWorks can take from your own disc what the GameCube disc lacks or stores
at lower quality. [More](docs/ps2-xbox-extras.md)

![The opening cutscene twice: the GameCube's 640x448 movie beside the same scene played live](docs/readme/compare-cutscene.jpg)

| | PS2 disc | Xbox disc |
| --- | --- | --- |
| Live story cutscenes instead of the GameCube's movies | 13 | 14, with the ending |
| Textures without the GameCube's compression | | about 1,860 |
| Music, voices and effects without the GameCube's hiss | | about 1,000 sounds |

### Packs, mods and extras

- Optional HD texture packs, downloaded from the launcher when you choose them (Extras > Textures): Scooby-HD by
  dogerki, and the menu pack (menu screens at 8x and the HD Creeper window)
- The Xbox version's Creeper window animation in the Mystic Manor courtyard
- Mods that replace game files or textures, and [patch mods](docs/mod-patches.md) that add things to a level without
  sharing game data
- Holiday events that follow the real date, or pick one (or confetti fireworks)
- GameCube memory-card saves; saves from Refrightened and earlier versions are brought over
- Skip the intro movies
- 3D sounds pan to the correct side (the original game had left and right swapped)

![Scooby watching confetti fireworks over Mystic Manor](docs/readme/fireworks.jpg)

## Play it

1. Have your disc image ready ([which one](docs/disc.md)).
2. Download FrightWorks with a button above, or pick a file from the
   [latest release](https://github.com/FrightWorks/FrightWorks-no100f/releases/latest).
3. Open **FrightWorks** and press **Play**. The first time, it asks for your disc image.

<details open>
<summary><b>Windows 10 or 11 (64-bit)</b></summary>

`FrightWorks-win-Setup.exe` needs no admin rights and updates itself. Or take the zip to keep everything in one folder.
Windows may warn about an unknown publisher: **More info** > **Run anyway**.

</details>

<details>
<summary><b>Linux (beta)</b></summary>

`FrightWorks.AppImage` (x86_64, glibc 2.34+, Vulkan; updates itself): `chmod +x` it and run it. Or the portable
`FrightWorks-<version>-Linux-x64.tar.gz` to keep everything in one folder: extract it and run `./FrightWorks` in the
`FrightWorks` folder. [More on Linux](docs/playing.md#linux-beta)

</details>

<details>
<summary><b>RecompLauncher</b></summary>

Install it from [RecompLauncher](https://recomplauncher.com): it sets up your disc and starts the game for you
([details](docs/playing.md#installing)).

</details>

<p align="center">
  <b>The FrightWorks launcher</b><br>
  <img src="docs/readme/launcher.gif" width="720" alt="The FrightWorks launcher: a haunted mansion whose signs are the menu"><br>
  <sub>FrightWorks' own launcher, which opens when you start it from the installer, zip, AppImage or tarball: the
  mansion's signs are the menu.</sub>
</p>

| Key | |
| --- | --- |
| **F10** (or the controller's **Back**/**Select**) | Settings |
| **F11** | Fullscreen |
| **F2** / **F3** | Screenshot / video (video needs Developer tools) |
| **F8** | Dev menu (needs **Extras > Game > Developer tools**) |
| **F1** | Opens this page |

## Need help?

| Question | Where to look |
| --- | --- |
| Which disc version do I have? | [Disc versions](docs/disc.md) |
| Where are my saves, settings and screenshots? | [Where your files are](docs/playing.md#where-your-files-are) |
| How do updates work? | [Updates](docs/playing.md#updates) |
| I'm coming from an earlier version or Refrightened | [Moving over](docs/playing.md#coming-from-an-earlier-version-or-refrightened) |
| Controllers, keyboard and the Xbox layout | [Controllers and keyboard](docs/playing.md#controllers-and-keyboard) |
| Settings, texture packs and keys | [Settings and keys](docs/playing.md#settings-and-keys) |
| Playing on Linux | [Linux (beta)](docs/playing.md#linux-beta) |
| Using a PS2 or Xbox disc | [PS2 and Xbox extras](docs/ps2-xbox-extras.md) |
| What's known to be broken? | "Known issues" in the [latest release notes](https://github.com/FrightWorks/FrightWorks-no100f/releases/latest) |
| Something else | The [FrightWorks Discord](https://discord.gg/DnE5QcpNUF) for help, mods and news, or [open an issue](https://github.com/FrightWorks/FrightWorks-no100f/issues) |

## Other FrightWorks games

| Game | Original | Status |
| --- | --- | --- |
| **Night of 100 Frights** | GameCube, 2002 | Playable: this page |
| [Unmasked](https://github.com/FrightWorks/FrightWorks-unmasked) | GameCube, 2005 | In development |
| [Mystery Mayhem](https://frightworks.dev/games/mystery-mayhem/) | GameCube, 2004 | Planned |

## Building and contributing

- [Building](docs/building.md) on Windows or Linux
- [Testing and debugging](docs/testing.md)
- [Patch mod format](docs/mod-patches.md)
- Using an AI agent? Have it read [`.agents/REPO.md`](.agents/REPO.md) first: the repo's rules and how to test.

> **Artists wanted:** the launcher needs new art in the style of the original show. [Details](docs/launcher-art.md).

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
- Launcher and in-game menu lettering, and the lettering in this page's pictures:
  [Luckiest Guy](https://fonts.google.com/specimen/Luckiest+Guy) by Astigmatic (Apache 2.0); in-game menu text:
  [Roboto](https://fonts.google.com/specimen/Roboto) by Christian Robertson (Apache 2.0)

## License

GPLv3 ([`LICENSE`](LICENSE)); bundled components keep their own licenses. FrightWorks is a modified version of
Scooby-Doo: Refrightened by JosiahG, changed by Loneranger419 from 2026-10-31 on (the git history lists every change).

Not covered by the GPL (these stay under their owners' terms):

- `launcher/fonts/LuckiestGuy-Regular.ttf` and `wiicompiled/runtime/assets/fonts/LuckiestGuy-Regular.ttf`: the Luckiest
  Guy font by Astigmatic, Apache License 2.0 ([`launcher/fonts/LuckiestGuy-LICENSE.txt`](launcher/fonts/LuckiestGuy-LICENSE.txt))
- `wiicompiled/runtime/assets/fonts/Roboto-Medium.ttf`: the Roboto font by Christian Robertson, Apache License 2.0
- `docs/`: screenshots of the game and the launcher

Scooby-Doo ™ & © Hanna-Barbera / Warner Bros. Night of 100 Frights © THQ / Warner Bros. Interactive, developed by
Heavy Iron Studios. Unofficial fan project, not affiliated with or endorsed by them. The repository contains no game
code or assets; the game's data is read from your own copy.
