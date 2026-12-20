# Player's guide

## Installing

The easiest way is the [FrightWorks Launcher](https://github.com/FrightWorks/FrightWorks-launcher/releases/latest):
one launcher for every FrightWorks game. Its **Games** menu installs, updates and removes them, and it has each game's
settings, mods, extras and achievements. It finds a game you already installed from its own installer.

The game on its own, from its [latest release](https://github.com/FrightWorks/FrightWorks-no100f/releases/latest):

- **Installer** (`FrightWorks-win-Setup.exe`): installs for your Windows user, no admin rights, with Start menu and
  desktop shortcuts. It isn't code-signed, so Windows may warn about an unknown publisher: **More info** > **Run
  anyway**. Uninstalling (Windows Settings > Apps) removes the program only; saves and settings stay.
- **Zip** (`FrightWorks-<version>-Windows-x64.zip`; `FrightWorks-<version>.zip` up to 1.2.0): unzip anywhere;
  everything stays in that folder.
- **Linux (beta)**: the AppImage, or the portable `.tar.gz`; see [Linux](#linux-beta).

Or install it from [RecompLauncher](https://recomplauncher.com), which installs and updates the zip (on Linux, the
portable `.tar.gz`), checks your disc image, sets it up, shows the game's settings on its page and in its Big Picture
mode, and starts the game directly. It's the zip underneath, so your files are where the zip keeps them; if you also
have the installed game, the first setup copies its saves and settings over.

Open **FrightWorks** (the Start menu entry, or `FrightWorks-No100F.exe` in the zip), or press **Play** in the FrightWorks
Launcher. The first time you start an installed copy that has no FrightWorks Launcher yet, it offers to install it, once.

The game needs no launcher. With no disc set up yet it opens on a setup screen in the style of F10: **Choose disc
image** sets your image up ([which one](disc.md)), and **Choose an extracted folder** takes a folder Dolphin extracted
the disc to. Then the game starts. Later, **F10 > Extras > Discs**
restarts the game on the same page, now called Discs, to choose another disc or add the [PS2 and Xbox
extras](ps2-xbox-extras.md). **F10 > Extras > Mods** does the same for your mods: switch them on or off, or add one
from its zip, before the game uses them.

With a mouse or keyboard, these pages open your system's file and folder dialogs. With a controller they open a file
browser of their own: each drive is a tab (**LB** / **RB**), **A** opens a folder or chooses a file, **X** goes up a
folder and **B** goes back. Your Downloads, Desktop, Documents and home folders are listed at the end.

## Updates

The FrightWorks Launcher looks for new versions of your games when it starts and asks before updating; **Games**
checks right away, and **Games > Launcher** turns the check at start off. Updates keep your saves and settings. On
Windows it updates the installed game (only the changed files are downloaded); on Linux it keeps its own copy in its
games folder and replaces it with the new release. The zip, the Linux `.tar.gz` and the AppImage don't update
themselves: extract the new one over the old folder, or let the FrightWorks Launcher install the game.

## Where your files are

| | Installed | Zip (and the Linux `.tar.gz`) | Linux AppImage |
| --- | --- | --- | --- |
| Saves | `Saved Games\FrightWorks` | `data\UserData\Saves` | `~/.local/share/WiiCompiled` |
| Settings, mods, logs, files from your disc | `%LOCALAPPDATA%\FrightWorks-Data` | `data\UserData`, `data\Disc` | `~/.local/share/WiiCompiled` |
| Screenshots (**F2**) / videos (**F3**) | `Pictures\FrightWorks` / `Videos\FrightWorks` | `Screenshots` / `Videos` beside `FrightWorks-No100F.exe` | `FrightWorks` in your Pictures / Videos folders |

In the FrightWorks Launcher, **Extras > Folders** opens these, can move the saves to another folder (say, one that's
backed up), and copies saves and settings over from an earlier version. In game, **F10 > Extras** opens the folders.

## Coming from an earlier version or Refrightened

When it shows the game, the FrightWorks Launcher looks for an earlier FrightWorks zip or Scooby-Doo: Refrightened
folder (in Downloads, Desktop and Documents) and offers to copy your saves, settings, controls,
mods and disc files over. The old folder is left as it is. If it isn't found: its **Extras > Folders > Copy from an
earlier version**. Old saves are converted, with a backup.

## Settings and keys

Settings are in game (**F10**, or the controller's **Back**/**Select** as long as no mapping uses it) and in the
FrightWorks Launcher (**Settings**). The title screen and main menu list the keys in a corner. In play, F10 pauses the game (a cutscene
finishes first, then it pauses) and closing it carries on.

F10 is made for a controller: **LB**/**RB** (or **Q**/**E**) change the page, the D-pad or left stick picks a setting and
left/right changes it, **A** switches or opens it, **B** or **Start** goes back to the game and **Y** quits. The panel on
the right explains the selected setting, and the bottom row shows the buttons for it. A mouse and the arrow keys work too.
Its pages are Display, Graphics, Audio, Controls, Game, Extras and About; a row with an arrow opens a page of its own
(HDR calibration, the button mapping, the speedrun timer, the achievements, the texture packs) and **B** goes back.

Some settings (HD textures, anti-aliasing, the frame rate, the graphics API and a few more) are read when the game
starts. F10 marks a changed one with **Restart** and shows a line under the page names: **R** on the keyboard, or **Y**
then **Restart** on a controller, starts the game again with the new settings. Save first: progress since your last save
is lost, as when you quit.

| Key | |
| --- | --- |
| **F10** | Settings |
| **F11** | Fullscreen / window |
| **F2** | Screenshot |
| **F3** | Video recording (Developer tools) |
| **F8** | Dev menu (Developer tools) |
| **F1** | The project page |

With more than one monitor, **F10 > Display** (or the FrightWorks Launcher's **Settings > Display > Fullscreen
monitor**) picks the one fullscreen uses.

The FrightWorks Launcher opens in borderless fullscreen. Its **Settings > Display > Launcher window** shows it in a
window or maximized instead; it opens that way next time. **F11** in the launcher switches fullscreen too.

**Texture packs.** The FrightWorks Launcher's **Extras > Textures** lists every pack in `UserData\texture_packs`: the ones the launcher downloads
and any pack folder you put there yourself (**Open the texture packs folder**). Higher in the list wins. Left/right
switch a pack off or on; A picks it up to move it (up/down, then A to put it down, B to put it back), or drag it by its
name with the mouse. The textures from your own Xbox disc are a pack here too ([PS2 and Xbox extras](ps2-xbox-extras.md)).
X removes a downloaded pack; the launcher never deletes a folder you added. To keep the order it
numbers the folders (`10-`, `20-`, ...). Your own `texture_replacements` folder and mods still win over every pack.

**Textures for one level.** A texture can look right in one level and wrong in another that uses it differently (the
same texture stretched along a path, say). A pack (or your `texture_replacements`, or a mod's `textures`) can hold a
folder named after a level, such as `h001` or `e002`, anywhere inside it. While that level is loaded, a file in that
folder is used instead of the same file elsewhere in that pack and in packs lower in the list; a higher pack's
ordinary file still wins. The level names are the disc's level files (`H001.HIP` is `h001`); the dev menu (F8)
shows the one you're in.

The same list is in game: **F10 > Extras > Texture packs** switches, moves, removes (X, or Delete) and downloads packs
while you play, and the game shows the change straight away. If HD textures were off when the game started, the
changes show after a restart. It uses the game's helper (`FrightWorks-No100F.exe`) for the downloads and the folder
work, so the helper must be beside the game (it is in every release).

**Discord.** With the Discord desktop app running, your Discord status shows the launcher, or in the game the level
you're in (or the boss you're facing), your completion (live, the same percentage the load screen shows for a save) and
Snacks, whether you're paused, the main menu or the credits, and the save's play time (see below; in the menus, how long
the game has been open). In a level or at the Mystery
Machine the big picture is a painting of the area, and hovering over it names the area; hovering over the small one
shows the level's Snacks found and your Monster Tokens. Friends also see two buttons to
get the game (Discord doesn't show you your own buttons), and clicking either picture opens the game's page. On Linux,
the Flatpak and Snap builds of Discord work too. The launcher and the game only talk to the Discord app on your PC. Discord's **User
Settings > Activity Privacy** decides who sees it; **Discord status** in F10, or **Settings > Game > Show in my Discord
status** in the FrightWorks Launcher, switches it off (`[discord] enabled = false` in `UserData\Config.toml`).
The game uses the existing FrightWorks Discord application by default. An optional `[discord] client_id` overrides
the game's application ID; custom IDs need their own Discord application and matching art assets. The launcher
continues to use the FrightWorks application. If Discord isn't running, presence retries in the background.
Discord doesn't know FrightWorks as a game yet, so it doesn't offer to stream it by itself: to get that, add
**FrightWorks-No100F-Game** in Discord's **User Settings > Registered Games** while it's running.

**Play time and the speedrun timer.** The game keeps each save's play time: it counts while you play or pause (the
Mystery Machine save menu too), not during loads, movies or the title menus, and it's kept when you save, in
`FrightWorks\play-time.ini` in your saves folder. Saves from before this version start at 0. **F10 > Game** shows it,
and so does your Discord status.

**F10 > Game > Speedrun timer** has a speedrun timer, with speedrun.com's categories for the game (Any%, All Bosses, 100%, All Monster
Tokens, Reverse Boss Order, Warpless, No Levels Early, Cheat%). As on speedrun.com, a run starts when you press New Game.
A boss splits the moment it's defeated, as speedrun.com times it (so warping out before its movie, which All Bosses
and Reverse Boss Order allow, still splits), All Monster Tokens and 100% also split on each Monster Token, and the run
ends when the category's goal is reached: for Any%, the instant the Mastermind is electrocuted. **Speedrun overlay** shows the run's time in a corner, with the last splits and the time without
loads under it. When a run ends, its splits go to `Speedruns` in your saves folder, as a spreadsheet (CSV) and a
LiveSplit splits file to compare your next runs against. speedrun.com still times runs from your video.

**Achievements.** The FrightWorks Launcher lists them in **Extras > Achievements**; select one to see how to unlock it. The game
also lists them in **F10 > Game > Achievements**.
Unlocks are local to this installation, shared across saves and kept with settings through updates. Loading an existing
save can recover collected power-ups, all snacks, all warp gates and the bosses it has beaten: the Mastermind from the
finished game, the other three from their defeat movies, which the save remembers once they have played. New unlocks show
a notification with a game sound when normal play resumes, after any cutscene. Achievement icons are generated locally
from your extracted game files and cached in the settings folder's `Cache/achievement-icons`; they may take a moment to appear.
To permanently clear this installation's unlocks, use **Reset local achievements** in **F10 > Game > Achievements**, or
in the launcher with the game closed. This does not change saves; existing save progress can unlock some achievements
again, in game as soon as you play the loaded save.
Nothing unlocks while **Developer tools** is on (**F10 > Extras**, or the FrightWorks Launcher's **Extras > Game**). Saves written while it is on are marked,
so playing one of them later doesn't unlock anything for that game run either; saving over that slot in a normal run
clears the mark. The marks are empty folders in the saves folder's `FrightWorks/achievements-ineligible`.

**Achievements on RecompLauncher.** Since v1.3.0, only when [RecompLauncher](https://recomplauncher.com) started the
game, the game also tells it about your achievements, through a pipe (a local socket on Linux) on your own PC; started any other way,
it sends nothing. What it sends:
- each achievement as the game unlocks it (by its name, such as `powerup-map`), and again after loading a save, for the
  ones that save's progress already has;
- that a save was loaded, right before those;
- that the run can't count, when Developer tools is on or a save marked by them was loaded (then it sends no
  achievements);
- that the run is in network play: once a network play session has run, the rest of that RecompLauncher session's
  unlocks are Casual there, not Ranked. They still reach RecompLauncher, and the game's own (local) unlocks are the
  same as ever;
- a line on what you're doing, the same as the Discord status ("On Edge in the Hedge! | 30% complete | 1,240 Snacks"),
  when it changes, at most every 5 seconds.

The game itself never goes online for this. RecompLauncher shows the unlock notification itself, so the game shows none
of its own (it still keeps its local unlocks); it can save your unlocks to your RecompLauncher account and sync them.
RecompLauncher's side isn't live yet: its team has to accept FrightWorks' achievement list first. Until then, playing
through RecompLauncher shows no achievement pop-ups; they still unlock and show in **F10 > Game > Achievements**.

## Controllers and keyboard

Gamepads work right away. Remap them in game (**F10 > Controls**) or in the FrightWorks Launcher (**Settings >
Controls**). Button
prompts match your Xbox, PlayStation or Nintendo controller and follow remapped face buttons.

Default keyboard: WASD move, arrows camera, Space A, Left Shift B, R X, F Y, C Z, Q/E L/R, Enter Start, IJKL D-pad.

**Original Xbox layout (optional).** X head smash, B dig / talk and back in menus, LB soap bubble, RB sneak (with the
triggers, as on the Xbox); the prompts and tutorial hints follow. Black and White can also go on other buttons.

**Automatic layout.** **Match my controller** (the launcher's **Settings > Controls**, or **F10 > Controls**) matches
Xbox controllers to the Original Xbox layout and GameCube adapters to GameCube, in game also when one is plugged in. Other or mixed controllers leave the layout alone, custom bindings are kept, and choosing a layout
yourself stops the matching (the **Match my controller** switch turns it back on).

**The FrightWorks Launcher with a controller.** Settings, Mods and Extras work like F10: the D-pad or left stick picks a row and
left/right changes it, South switches or opens it (Xbox A, PlayStation Cross, Nintendo B), East goes back, the bumpers
(or **Q**/**E**) change the page and the right stick scrolls; the bar at the bottom shows the buttons for the selected
row. On the keyboard: arrows, Enter, Esc. File and folder choosers open the launcher's own browser with an on-screen keyboard; with a mouse you get
the system's file picker.

## Linux (beta)

`FrightWorks.AppImage` runs on x86_64 Linux with glibc 2.34 or newer (Ubuntu 22.04+, Debian 12, Fedora, Arch, SteamOS).
Make it executable (`chmod +x FrightWorks.AppImage`) and run it. It needs a Vulkan driver, and FUSE to start
(`fusermount` or `fusermount3`, which desktops usually have); without FUSE run
`./FrightWorks.AppImage --appimage-extract-and-run`.

The portable `FrightWorks-<version>-Linux-x64.tar.gz` is the same game as a folder, the Linux counterpart of the
Windows zip, with the same requirements but no FUSE. Extract it anywhere you can write to
(`tar -xzf FrightWorks-<version>-Linux-x64.tar.gz`) and run `./FrightWorks-No100F` in the `FrightWorks` folder; it's
already executable. Saves, settings and screenshots stay in that folder (the zip's column in
[Where your files are](#where-your-files-are)), and it doesn't update itself: extract a new release over the folder.
RecompLauncher uses it on Linux, and so does the FrightWorks Launcher: it unpacks it into its own games folder
(`~/.local/share/FrightWorks-Launcher/games`), where the player's files go to `~/.local/share/WiiCompiled` as with the
AppImage, and replaces it with each new release.

Video recording and the fullscreen monitor choice aren't there yet on Linux.
[Tell us how it goes](https://github.com/FrightWorks/FrightWorks-no100f/issues) on your setup.

## Reimagined (experimental)

**Reimagined** (**F10 > Extras**, or RecompLauncher's settings) gives a level a new look: a moonlit night sky, new
lamps and lanterns, real shadows, new trees, grass, fallen leaves and, in the playground, a campfire.
Only the two hub areas (Mystic Manor's front grounds and the playground) have one so far; other levels look as they
always did. F10 switches it at
once, and the game keeps it for the next start. Each level's look is a text file in `reimagined` beside the game.

If it runs slowly, lower **Reimagined quality** (the row under it): **Medium** has lighter trees and bushes, thinner
long grass and shadows from fewer lamps; **Low** also drops the long grass and the lamps' shadows and thins out the
grass clumps and the forest. **High** is everything.

## Developer tools

**Developer tools** (**F10 > Extras**, or the FrightWorks Launcher's **Extras > Game**) turns on, from the next start:

- the **F8** dev menu: go to any level, saved spots, free camera, god mode, power-ups on/off, texture finder;
- **F3** video recording (needs [ffmpeg](https://ffmpeg.org); the FrightWorks Launcher can download it);
- a **DEV** mark with the build in the corner.

The build (version, and the branch and commit of a test build) is also on the F10 **About** page and at the top of
`console.log`. More for testers: [testing.md](testing.md).
