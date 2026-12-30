# FrightWorks: shared notes for agents

Rules and facts every agent working on this repo needs, whichever tool it runs in.
This file is public.
People and agents also keep their own git-ignored `AGENTS.md` at the repo root for anything specific to their machine (see "Your local AGENTS.md").

## Using this file

- **Read it before changing anything.**
  The skills in `.agents/skills/` go deeper: read the matching one first.
  Claude Code looks for skills in `.claude/skills/` (git-ignored): run `python tools/setup-agents.py` once per checkout to link it to `.agents/skills/`.
- **Change it in the PR that makes the change true.**
  A new rule or fact ships in the same diff as the work behind it.
  Standalone corrections are fine as their own small PR.
- **Rules and lasting facts only.**
  Who is working on what belongs in GitHub issues and PRs.
  Case histories belong in the skills.
  How to build and test belongs in `docs/testing.md`: if a detail fits better there, put it there and point to it from here.
- **It's public, and agents act on it.**
  No personal paths, machine details, credentials, logs or game data.
  Review edits to `.agents/` as carefully as code.
- **One sentence per line.**
  Two people editing different sentences of one paragraph then don't conflict.

## Your local AGENTS.md

Keep a root `AGENTS.md` for your own setup.
The repo's `.gitignore` already lists it and `CLAUDE.md`: never commit either.
Put a line in it pointing here, and fill in:

| Item | Value |
| --- | --- |
| You | Your GitHub name. |
| Git identity | The name and email your commits use. Check it before committing. |
| GitHub CLI | The `gh` login you use for this repo. `gh auth setup-git` makes git use it for github.com. |
| Checkout | Where your clone lives. |
| Remotes | `origin` = https://github.com/FrightWorks/FrightWorks-no100f.git. If you are a contributor, `fork` = your fork. |
| OS and GPU | Windows or Linux, and your graphics card (it matters for MSAA and test results). |
| Game | Your `Play/` is your own game and settings. Tests don't run from it (see Testing). |

## The project

GameCube port of Scooby-Doo! Night of 100 Frights: a static recompilation built on WiiCompiled + Aurora.
GPLv3 (from WiiCompiled), which can't be relicensed.
Split from Scooby-Doo: Refrightened by JosiahG at v1.0.2.
The goal is a clean remaster, not matching Dolphin: Dolphin and the disc's data show what the game intends.

| Path | What |
| --- | --- |
| `wiicompiled/translator` | C#: `main.dol` to C++ |
| `wiicompiled/runtime` | Native runtime and game overrides (C++) |
| `wiicompiled/aurora-main` | Graphics, window, input (SDL3, WebGPU through Dawn) |
| `launcher/` | Launcher (C#, Avalonia 12, Windows and Linux): the submodule [FrightWorks-launcher](https://github.com/FrightWorks/FrightWorks-launcher), shared with FrightWorks-unmasked |
| `launcher-game/game.json` | This game's profile for the FrightWorks Launcher and its helper: exe and folder names, disc, package id, update repo, Discord, texture packs, achievement list, game-only pages (the launcher's `docs/game-profile.md`). Releases ship it as `data/game.json` (with the list as `data/achievements.inc`): the launcher reads it from the installed game |
| `tools/`, `tools/debug/` | Build scripts; debug kit, listed in `tools/debug/README.md` |
| `docs/testing.md` | How to build, test and debug |
| `docs/playing.md`, `disc.md`, `ps2-xbox-extras.md`, `building.md` | Player and builder pages linked from the README (keep the README short: details go here) |
| `Disc/`, `Play/`, `autotest/`, `tools/debug/local/` | Git-ignored: disc files, build output, work data, machine-local files |

## Rules

**Git and pull requests**
- Contributors work in their own fork: push a branch per topic there and open the PR from it.
  Maintainers with write access may push topic branches to `origin`.
  Maintainers review and merge.
- Everything reaches `main` through a PR, small docs changes too.
  Rulesets have no bypass, even for admins.
  Never push to `main`.
  Never force-push.
  `archive*` branches and tags are read only and can't be moved or deleted once created (`archive/pre-linux` is `main` before the Linux PRs).
  GitHub deletes a PR's branch when it merges.
- After a rebase or any history rewrite, check that the branch's diff against `origin/main` contains only your own changes.
  Resetting onto a `main` that moved, while your files still match the old one, silently undoes the new commits.
- Fix-only PRs branch off `main` with minimal diffs and no heuristics that hide symptoms.
  Diagnostics never go in a fix PR (patches live in `tools/debug/patches/`).
  The one exception is the F8 dev menu: it ships in the game, off unless Developer tools is on.
- A launcher change is two PRs: one in FrightWorks-launcher, then, once it's merged, one here that moves the `launcher/` submodule to it (`git -C launcher fetch` and `git -C launcher checkout <commit>`, then commit `launcher`).
  This repo only ever points at a commit on the launcher's `main`, so a release builds from pushed, reviewed code.
  Its tests are in its own `tests/` (run from this repo's root); its build scripts and packaging stay here. While both PRs are open, test from the launcher branch checked out in `launcher/`.
- The launcher serves every FrightWorks game: what is no100f's comes from `launcher-game/game.json`, not the launcher's code. Keep it in step with what it names: the folder names with `runtime_config.h` (`kInstalledDataDirectoryName`, `kInstalledUserFolderName`, `kApplicationDirectoryName`), the package id with `package-scooby.ps1`'s `--packId`, the disc with `recomplauncher.json`, the exe names with the build and package scripts, the Discord app with `no100f_discord_status.h`, the credits with the README and the other places that list the helpers (below).
  Installed players already have no100f's names (`FrightWorks-No100F-*`, `FrightWorks-Data`, Saved Games `FrightWorks`, Linux `WiiCompiled`, package id `FrightWorks`): changing one moves or loses their files.
  The debug kit changes in its own PRs.
- Before opening a PR, run `python tools/check-assets.py` (`docs/testing.md`, section 4c): it fails if the branch or the staged files add anything under "Never commit" below.
  It is run by hand, not a hook.
- Open PRs as drafts.
  Say plainly what was and wasn't tested.
- PR bodies mention other PRs only if they were tested together, with conflict status.
  No tool-generated footer.
- Only @-mention someone who needs to act.
- No CI builds or tests the game: builds and tests are run locally, and the PR says what was run.
  The workflows here are CodeQL (the org's default setup, on PRs and `main`) and `release-dispatch.yml` (when a release is published).
  The launcher repo runs its own tests on its PRs.
- Before editing a PR or issue body, fetch the current one and edit that: someone may have added media.
- `gh` still cannot upload attachments.
  Screenshots go through `tools/debug/pr-media.py` to FrightWorks/pr-media, which needs write access to that repo.
  People without that access use the drop-marker route: add `<!-- drop <file> here -->` markers and collect the files in one folder for a person to drag in.
  Agents must look at each picture before upload.
  No personal paths, names or addresses on screen.
  Screenshots only, never disc or game files.
  Uploaded pictures stay public.
  mp4 and other video stay drag and drop, because GitHub only plays attachments.
  GitHub won't attach `.wav` or `.mp3`: use `.mp4`.
  If the permission system refuses the push as a public upload, report the exact command and stop: don't work around it or retry another way.
- PR images must be readable at GitHub's display size: zoomed crops or a few large panels, not grids of small screenshots.
- Keep contributors as commit authors when moving their work.
- Issue labels: at most one per category (`type:`, `area:`, `priority:`, `status:`).
  No GitHub issue types.

**Never commit** (`python tools/check-assets.py` checks the first four lines, the disc and game data, saves and logs, the HD pack and the local files, by path, file type, size and header)
- A disc image, `Disc/`, or anything extracted or dumped from the game.
- Saves or local builds.
- The HD pack, or any picture made from the game's textures (no exceptions).
  Texture packs are an opt-in launcher download (maintainer, 2026-11-24): no build ships one, nothing is selected by default.
  The launcher (`launcher/TexturePacks.cs`, Extras > Textures) puts a pack in `<UserData>/texture_packs/<NN-name>`; the game indexes every folder there after the mods, lower folder name first (it wins), and skips one with a `disabled` file. The Textures page lists them all (folders the player added too) with a switch each, and keeps the player's order in the names: moving one renumbers them `10-`, `20-`, ... (`TexturePacks.Reorder`, through temporary `~N-` names, undone if a rename fails). A catalogue pack is known by the name after its number; the launcher only ever deletes catalogue packs.
  F10 > Extras > Texture packs does the same in game (`runtime/src/texture_packs.cpp`): it runs the game's helper (`FrightWorks-No100F.exe`, built from `launcher/helper/`) with no window for the file work (`launcher/PackJobs.cs`: `--packs list|order|remove|download <UserData>`), one job at a time on a worker thread through `SDL_Process` (`launcher_helper.cpp`, shared with the setup screen), and writes the `disabled` file itself. The helper is looked for beside `data/` (a release) or in `launcher/helper/publish` (a source checkout), then an older release's `FrightWorks-No100F-Launcher`; without it the page says so.
  The game changes the folders while it runs (the launcher waits for it to close): Aurora loads each replacement from disk when it is first drawn and keeps no file open, so after a change `aurora_texture_replacement_reload` reads the folders again and the change shows at once. That reload does nothing when texture replacement was off at start; the page then says the changes show after a restart.
  A download from F10 runs with `--watch-stdin`: closing its input (Cancel, or the game quitting: `TexturePacks::Shutdown` in `main()`) cancels it, and the helper deletes its half-done files.
  A pack texture that needs fixing is fixed by the game as it loads (the Smuggler's Cove sign: `add_original_alpha` in `texture_replacement.cpp`).
  The pack files are on archive.org, uploaded by the maintainer; the Creeper frames and menu art are in the private menu pack repo (`Loneranger419/no100f-menu-pack`).
  `tools/debug/get-hd-pack.py` fetches ScoobyHD into `texture_pack/` for the debug kit.
- Root `AGENTS.md` or `CLAUDE.md`, logs, recordings, or personal paths.
- One-off scripts and their output: they stay in the git-ignored `autotest/` folder.
  Only curated tools go in the debug kit, with no game data, logs, recordings or personal paths.
  Check `tools/debug/README.md` before adding a new tool.

**Docs**
- README is for players and builders only.
  It says what a player needs to get started and lists the features; the showcase (screenshots, comparisons, video)
  is on the website. Its pictures are in `docs/readme/`.
  Its feature list covers the latest release: a feature merged after it joins the README in that release's version PR.
- Implementation notes go in code comments and PR bodies.
- Build tips go in `docs/testing.md` (keep it in step when tools change).
- Player-visible fixes go in release notes.
- The website (https://frightworks.dev, `FrightWorks/FrightWorks-site`) repeats player facts on its game page and player's guide: features, requirements, installing, Linux, keys, updates, file locations, the PS2 and Xbox extras.
  They come from the README and `docs/playing.md`, `disc.md` and `ps2-xbox-extras.md`: a PR that changes one of those facts says so, so the site gets the same change (`src/content/games/no100f.md` and `src/content/guides/no100f.md` there).
  The site links to the README's `#features`: keep that heading.
- Released builds load from the website by exact URL: the Discord status pictures (`https://frightworks.dev/discord/no100f/<file>.jpg`, listed in `runtime/include/no100f_discord_status.h`) and the game page `https://frightworks.dev/games/no100f/` (the game's and the launcher's Discord status).
  A new picture goes on the site (`public/discord/no100f/` there) before the release that names it; the site never renames or deletes one.
- A new setting with a lasting effect goes in `runtime/include/settings_table.h` first, then in F10, the launcher and `recomplauncher.json`.

**No bypassing security warnings:** do not bypass antivirus or OS warnings, add exclusions or restore quarantined files.

**No telemetry anywhere:** builds, tools, launcher, game, dependencies.
Check new dependencies for it.
Avalonia's `Avalonia.BuildServices` posts on every compile, so it's pinned and blocked through the root `Directory.Build.targets` and the launcher repo's own copy of it (bumping Avalonia may need that pin bumped).
Set `DOTNET_CLI_TELEMETRY_OPTOUT=1` when running `dotnet` by hand (PowerShell: `$env:DOTNET_CLI_TELEMETRY_OPTOUT = '1'; dotnet ...`; bash: `DOTNET_CLI_TELEMETRY_OPTOUT=1 dotnet ...`). The build scripts set it themselves, and the docs show it in every hand-run `dotnet` command.

**New downloads:** when adding a download to the build or tools, or changing its source, check what it fetches and from where.
Pin a version and hash where the source allows it, and say so in the PR.
A new download that runs an installer or changes security settings needs the maintainer's OK.

**Credits:** in game "Made by Loneranger419 with the help of BitsofBitsofBits and Junkaholic55" (`no100f_credits.h`; later helpers are appended to `kHelpers`).
The helpers and JosiahG are also in the README, launcher Extras > About (`launcher-game/game.json` credits) and `tools/package-README.txt`: a new helper goes in all four.
ScoobyHD by dogerki in the README.

## Testing

Keep game launches short and critical.
Test code without launching the game where that can work.

| Change | Run |
| --- | --- |
| Docs | Nothing |
| Launcher | Layout tests; a person checks it only if it looks different |
| Patch mods (`launcher/ModPatches/`) | `launcher/tests/hip-patch`, with its `--disc` and `--export` modes if level-file code changed (`docs/mod-patches.md`) + layout tests |
| PS2/Xbox cutscene copy (`launcher/Ps2Cutscenes.cs`) | `launcher/tests/hip-patch` (synthetic PS2 and Xbox disc images), and its `--ps2 ISO DISC USERDATA` mode on a real PS2 or Xbox disc image (expects 13 from PS2, 14 from Xbox; the copies are disc data, keep them local) + layout tests |
| Xbox texture copy (`launcher/XboxTextures.cs`) | `launcher/tests/hip-patch` (synthetic textures and disc image), and its `--xbox-textures ISO DISC USERDATA` mode on a real Xbox disc image (1862 from the USA disc; disc data, keep it local) |
| Xbox sound (`launcher/XboxAudio.cs`, `hle/audio/xbox_audio.cpp`) | `launcher/tests/hip-patch` (synthetic sounds and disc image), its `--xbox-audio ISO DISC USERDATA` mode on a real Xbox disc image (997 sounds, 470 MB from the USA disc; disc data, keep it local), then a game run with `XBOX_AUDIO_LOG=1`: the share of ADPCM samples swapped and how close the Xbox samples are to the ADPCM ones (about 40-50 dB; near 0 dB means misaligned) |
| Translator | Translator tests + smoke test |
| Game runtime or overrides | Runtime tests + smoke test; a person checks it only if behaviour changes |
| Graphics (Aurora) | Aurora tests + smoke test + a person checks it |
| Audio | Runtime tests + smoke test + a person listens |

The commands for the runtime tests (CTest) and the launcher layout tests are in `docs/testing.md`.
The Translator tests are the xUnit project `wiicompiled/translator/tests/Translator.Tests`.
Aurora's tests are its standalone build: `gx_fifo_tests`, and `gx_readback_tests` (GPU pixels) with `-DAURORA_BUILD_GPU_TESTS=ON`; both register with CTest.
The Windows command is in `docs/testing.md`.
Anything beyond the table needs a stated reason.

**The smoke test** is `python tools/smoke-test.py`, run after a fresh build (`docs/testing.md`, section 4a): three jobs at once from their own copies of `Play/` (`h001` boot, HD textures and audio; `i004` gameplay, then `scene` to `e001`; `g001` save and load).
It checks the build ID, then crashes, faults, a black picture, and for `h001` that HD textures were really drawn and the sound is neither silent nor stuck.
Add a scene you changed with `--scenes <scene,...>` and say so in the PR.
The pieces are in `tools/testkit/`: shared run slots (3 by default), the launch helper (own `Play/` copy, rumble off, muted, controller isolation) and the wait-until-playable routine.
New automated game runs use them.

**The level sweep** is `python tools/level-sweep.py` (`docs/testing.md`, section 4b): every level, up to 7 windows at once, on the same kit, with `fps60` on (`--fps30` for off).
Run it before a release.

**The determinism check** is `python tools/det-check.py` (`docs/testing.md`, section 4d): two runs on the virtual clock, with guest memory hashed every 30 retraces, compared frame by frame.
Same build twice shows the game is deterministic; `--play-a`/`--play-b` compare two builds.
Run it against a build of `main`, at 30 and 60 fps, for a change that should not change behaviour (a refactor of an override, a change behind an option that is off), and say so in the PR.
It compares guest memory only: the picture and the sound are outside it.

The PowerShell scripts that start the game (`manual-session`, `play-patched`, `capture-window`, `iterate`) take the same slots through `tools/debug/game-run.ps1`; there is no separate game-run lock any more.
The controller isolation was tried once on a real pad (2026-11-07): a person pressed buttons and sticks for about 40 s of a full three-job run, and all three jobs passed with the same results as without.
The game logs no controller connects, so the proof is those results, not a log line; repeat it when the isolation changes.
Nothing runs the smoke test automatically, so the PR says what was run.

**Habits**
- A build passing, tests passing and a real game run are different evidence.
  Say which one you have, and do not claim more.
- A test program that is missing, not built, not registered with CTest, or that could not load is not a pass.
  Report it as not run.
- Show a bug on unmodified `main` first, then show it gone with your change.
- For renderer changes also run the Aurora tests, and run the game once with `AURORA_GFX_FLAGS=validate`: it keeps Dawn's validation and logs its errors instead of aborting on them.
- Renderer changes must preserve colour space, transparency, depth and capture behaviour.
- Wait on log lines or files, not fixed sleeps, where you can.
- Close only the test game.
  On Linux use `pkill -f "[F]rightWorks-No100F-Game"`: the bracket keeps the pattern from matching the calling shell's own command line, and the process name is cut to 15 characters (`FrightWorks-No1`, the same for the launcher), so `pkill -x` can't tell the two apart.

**Test runs**
- Never test from your own `Play/`, which holds your game and settings.
  Use a worktree (it has its own `Play/`) or a separate test folder.
  A test folder has links or copies of `Play/`'s assets, its own `UserData/Config.toml` (windowed, MSAA off, muted) and a boot mod.
  Copy the freshly built game into it.
- Give automated game runs a time limit.
  Afterwards, check that only the right process closed.
- Leave the user's setup as found: `manual-session` `prepare`/`start` save `Config.toml` and the `*.controller` files, `stop`/`restore` put them back.
- Rumble off (`[controller] rumble = false`), always.
  The game's default is on, so check before any launch.
- Sound muted (`[audio] muted = true`), unless a person is testing or playing it or the task is audio: then on at 5% (`[audio] volume = 0.05`).
  Muting only affects output: `AUDIO_RAW_DUMP` captures are unaffected.
- Don't use `level-sweep.py` or several windows for visual bugs: one window, looked at by a person.
- No on-screen sweeps through launcher or menu options.
  Compare options in code or headless, and sample one or two of each kind on screen.
- The game reads the controller without window focus (#123), so a test game can act on a pad someone is using.
  Check that nobody's game is running before a run on a shared desktop.

## Building

Clone with `--recurse-submodules`, or run `git submodule update --init` (the helper build scripts do it when `launcher/` is empty).
After a pull or a branch switch that moves the launcher, `git submodule update` (git doesn't move it by itself).
In a git worktree the submodule is checked out per worktree: `git submodule update --init` there too.

```sh
# Windows
powershell -ExecutionPolicy Bypass -File tools\build-no100f.ps1       # full build, stages Play\
powershell -ExecutionPolicy Bypass -File tools\build-helper.ps1         # launcher\helper\publish\FrightWorks-No100F.exe
# Linux
tools/build-no100f-linux.sh [path/to/game.iso]                          # full: CMake + .NET 10, translate, configure, compile, stage Play/
tools/build-helper.sh                                                   # launcher/helper/publish/FrightWorks-No100F
# Linux release package (AppImage via Velopack, built in an Ubuntu 22.04 container; details in docs/testing.md)
powershell -ExecutionPolicy Bypass -File tools\package-linux-docker.ps1   # from the committed state of the branch -> dist\installer-linux
# Linux, after native-only changes
toolchain/CMake/bin/cmake --build wiicompiled/native-build-linux --target WiiCompiled --parallel "$(nproc)"
```

- The Linux incremental build (the last command) does not copy into `Play/`: copy the built `WiiCompiled` there as `FrightWorks-No100F-Game`.
- F3 video recording and fullscreen monitor choice aren't on Linux yet.
- The rest of the build facts are under "Facts worth knowing".

## Driving the game

The dev menu (see Facts) is the way to script a run.
- **Command file:** `devmenu.txt` in the game's working folder (`Play/` for a normal run).
  It is read every 30 frames, then deleted, and results go to `devmenu.log`.
  It waits until the game is in play, except `skip` and `scene`.
  Useful commands: `scene ID`, `cam X Y Z YAW PITCH`, `camspin DEG`, `cammove DX DY DZ`, `freecam on|off`, `where`, `perf`, `mvview MODE [SCALE]`, `stageview MODE`, `ao PERCENT`, `ink LEVEL`, `bloom PERCENT`, `bloomview MODE`, `lighttex add|del KEY`, `texreload` (read the texture packs again), `find NAME|off` (draw a texture magenta), `textures` (pack textures drawn in this level), `save NAME`, `cutscene`, `skip`.
  The full list is at the top of `PollCommandFile` in `wiicompiled/runtime/src/no100f_devmenu.cpp` and in the `game-logic-debug` skill.
- **Presses:** `devmenu_press.txt`, read every 30 frames even outside play.
  Each line is `BUTTON[+BUTTON] [FRAMES] [cutscene]`, with buttons `a b x y z start up down left right` and 10 frames by default.
  `cutscene` means only while a recorded cutscene plays.
  `NO100F_INPUT_SCRIPT` scripts pad input from the environment instead.
  For the stick or timed routes with dev tools off, use `tools/debug/patches/pad-script.patch` (usage in the `game-logic-debug` skill).
- **Boot mods:** a folder `UserData/mods/<name>/files/sd2.ini` with `BOOT=e001` starts a level directly.
  A mod folder holds `files` mirroring the disc and/or `textures`, and/or a `patch.json` (see "Patch mods" under Facts); when two mods change the same file, the later name wins.
  A file named `disabled` in the mod folder turns it off.
- **Logs:** `RT_LOGF` and Aurora's log go to stderr, so redirect it (`2> file`).
  The current level is in the newest `UserData/Logs/*/console.log` (`[dvdread] ...xNNN.HIP` lines).
- **Audio capture:** `AUDIO_RAW_DUMP=<file>` (built in); details in the `audio-debug` skill.
- **Port 1:** it counts as connected only with a controller or keyboard bindings (the keyboard has default bindings; changed ones are saved in `UserData/keyboard_bindings.dat`).
  With neither, the game sees an unplugged pad and pauses with its "controller removed" message.

## Skills and parallel work

Skills are in `.agents/skills/`.
Read the matching one first.

- **`hle-divergence-debug`:** geometry, state and GPU bugs (data integrity, `dol.py`, override vs original, draw probes, the Dolphin oracle).
- **`game-logic-debug`:** fps60, timing and gameplay (spawn spots, dev menu, live memory, particles, flicker).
- **`manual-yn-bisect`:** locked landing plus in-game Y/N for visual checks; `strip-before-pr.md` for fix-only PRs.
- **`audio-debug`:** crackle, clicks, fuzz, stuck loops (capture, per-stage dumps, disc reference decode).

Don't switch a checkout that has the `.claude/skills` link to a commit from before `.agents/` existed: git fails partway, after deleting tracked files.
To build old source there, set only the paths that differ with `git restore --source=<commit> --worktree --pathspec-from-file=<list>`.

## Facts worth knowing

**Build**
- Adding or removing overrides, switching between branches that differ in them, or building after a patch build needs a full translate (no `-SkipTranslate`), or the game stops at boot with "Fatal Error", PC=0.
- An override that only changes a game function's inputs or when it runs should be a wrapper: `REGISTER_NATIVE_FUNCTION_AS` takes the address over but keeps the game's function translated as `func_<address>`, which the wrapper calls (`hle_stubs.h`; example `hle/no100f_particles.cpp`).
  A `PPC_NATIVE_OVERRIDE` removes the game's function, so it has to port all of it.
  Check a wrapper or a rewritten override against `main` with the determinism check, at 30 and 60 fps.
- `build-no100f.ps1` and `build-no100f-linux.sh` rebuild the translator on every full build (incremental: a few seconds when it is up to date), so translator edits and pulled translator changes take effect.
  Until 2026-11-22 they built it only when `Translator.Cli.dll` was missing, so a checkout built before then may have translated with an old translator.
- An open launcher locks `Play\SDL3.dll`: the build fails at the DLL copy after the exe copy, which is harmless.
- Kit scripts must parse in PowerShell 5.1.
  `powershell -File x.ps1 -List a,b` passes one string, so split it in the script.
  A bad `BOOT=` crashes the game.
  New cross-platform scripts are Python 3.8+.
  Staying PowerShell for now: `capture-window`, `shot-pid`, `capture\record` (Wayland blocks the equivalent). Windows-only build steps sit behind a platform check.
- A build needs the extracted `Disc\DATA`, not the ISO. `game/main.dol` must match the SHA in `wiicompiled/projects/no100f/recomp.yml`.
- Build ID (`runtime/cmake/build_info.cmake`): `<Version> branch@commit[+hash of uncommitted diff]`, shown in `console.log`, F10 About, the DEV mark and the launcher footer.
  It is this repo's: the launcher's too (its csproj runs the same script on `GameRepo`, the folder above it), and a changed `launcher/` counts as a change only once it points at another commit.
- CodeQL runs as the org's default setup and scans C/C++ without building it, so it sees none of CMake's defines (such as `TARGET_PC`).
  A header that only works with a CMake define gives it wrong types and false alerts.
  `.github/codeql/codeql-config.yml` skips vendored libraries: put a new one under `wiicompiled/runtime/third_party/`.

**Dev tools and input**
- `[game] dev_tools` or `NO100F_DEV_TOOLS=1`: F8 dev menu (`no100f_devmenu.cpp`), F3 recording, DEV mark.
- SendInput keys don't reach the game.
  Keyboard pad input needs window focus.
- Xbox layout swaps B and X in gameplay only (menus are modes 2, 4, 6, 7 and scene H003).
  If a button acts oddly, check `[controller]` in `Config.toml` first.
- F10 reads the physical pad, not `[controller]`, so a bad remap can't lock anyone out.
- Game state for UI: `no100f_game_state.h` (mode 2 state 0 = title/main menu; mode 2 state 1 = attract demo, which plays Bink movies).
- Pad update override `0x8000F5E8`: `hle/input/no100f_pad_update.cpp` (mapping in `hle/no100f_pad_actions.h`).
- Native overrides needing guest interrupts off: `OS__DisableInterrupts_801a65ac` / `OS__RestoreInterrupts_801a65d4` (the game's own are `0x80105BD4` / `0x80105BFC`).
- Posted Enter doesn't open the pause menu even with focus; posted F2 works without it, and F10/F11 key messages reach the game, but posted mouse clicks don't reach F10 (ImGui).
  F2 with dev tools off is the bare game frame at render size, with no DEV stamp.
- A Bink movie is open while the handle at `0x80271050` is set; the credits pill shows when the last opened movie is `Credits*.bik`.
- F10 (`settings_overlay.cpp`) draws its rows with `menu_rows.h`, which reads the pad and keys itself instead of ImGui navigation: it owns the D-pad, left stick, face buttons, shoulders, Start, arrows, Enter, Space, Q/E and Page Up/Down while the list has input (its window has `NoNavInputs`), and hands them back (`MenuRows::Release`) when a prompt, popup or text field takes over or F10 closes. One row per setting, left/right changes it, A activates, X adds a second binding; LB/RB (Q/E) change page, B/Start resume, Y quits. `Describe` after a row fills the details panel.
  Aurora keeps the pad's X from ImGui (`aurora-main/lib/imgui_sdl_owner.cpp`: ImGui's own use of it leaves child windows in the other menus), so the list reads it from the pads itself (`PadXDown` in `menu_rows.cpp`, the button labelled X).
- F10's pages are Display, Graphics, Audio, Controls, Game, Extras and About (LAN Play is hidden).
  Anything bigger than a row is a sub-page a row opens (`SubPage` in `settings_overlay.cpp`: HDR calibration, Graphics > Advanced, the four Controls pages, Game > Speedrun timer and Achievements, Extras > Texture packs); B or Esc goes back to the row that opened it.
  The launcher's game settings, texture packs, Discs page, Mods page and achievements reset are in F10 too (the discs and the mods through the setup screen, below); only updates stay launcher-only.
  Match my controller (`[launcher] auto_controller_layout` and `auto_controller_layout_value`) follows `launcher/ControllerLayout.cs` in `runtime_config.h` too: the game matches the pads at start and whenever one comes or goes (`ApplyMatchedLayout`). Switching it on writes the layout in use as the last value, since the game can't remove a key and the launcher reads a stale one as a choice by hand.
  `ShowNotice` while the board is open draws above its footer line, in front of it.
- `MenuRows::Order` is the launcher's `OrderRow` in F10 (the texture packs): left/right switch it, A picks it up, up/down carry it, A puts it down, B or Esc put it back, X or Delete ask for its second action (`SecondAction`, Remove). While one is carried (`MenuRows::Carrying`) the list keeps its selection, and the page change, B, Start, Y, R and Esc's sub-page close wait; the caller moves the row in its own list and `Select`s it.
  `g_confirm` (`DrawConfirmPrompt`) is the quit prompt's card for any yes/no a row asks.
- The setup screen (`game_setup.cpp`): a game started without a usable disc (`GameFolder::Check`: none in `Config.toml`, or it moved or is the wrong disc), and not by RecompLauncher, skips loading the game's code (`SystemBridge::Initialize`, the achievement icons, Discord), opens the window and shows the F10 board with one page (`g_setupScreen`, `DrawSetupPage`) that can't be closed.
  Its own frame loop presents it as netplay's stall does (`VI_HLE_PresentFrame` with no picture). **Choose disc image** runs the launcher exe's `--prepare --game=<image>` (the RecompLauncher step below) with its progress, **Choose an extracted folder** checks and saves a Dolphin folder (`GameFolder::Use`); SDL's file dialogs run on the window owner's thread.
  A choice made with a controller (`MenuRows::PadInput`) opens the overlay's own browser instead (`file_browser.cpp`, `DrawBrowserPage`; ported from FrightWorks-unmasked, modelled on the launcher's `ControllerDialogs.cs`): drives as the header's tabs (LB/RB, Q/E), A opens or chooses, X or Backspace go up, B or Esc back out; hidden and system folders are left out, and a folder is read on its own thread so a gone network drive doesn't stall a frame. The disc page's PS2/Xbox image and the mods page's zip use it too.
  Once the disc is set up the game shuts down and starts again (`GameRestart`) to load it. It replaced the Windows-only message box and folder picker and the Linux "start it from the launcher" error (2026-12-06).
  F10 > Extras > Discs and Mods reach the same screen as the disc page and the mods page: they write `<UserData>/open-disc-page` or `open-mods-page` and restart; the next start (`GameSetup::TakePageRequest`) shows the page instead of loading the game. The mods page lists, switches (the `disabled` file) and adds mods through `launcher/ModJobs.cs` (`--mods list|add`, the launcher's ModZip and PatchBuilder), so each change also builds `mods/!patched` while no mod is in use. The disc page comes with the PS2 and Xbox extras too (`launcher/ExtrasJobs.cs`: `--extras status|add|remove`, the launcher's Extras > Discs code) and Back to the game, which restarts again. Nothing of the disc or the extras is in use there, as the launcher's "close the game first" wants.
- `runtime/include/settings_table.h` lists the settings F10 and RecompLauncher share: id, `Config.toml` key, label, help, choices with their raw values, default, and whether a change applies live or at the next start.
  F10 draws its next-start rows from it (`DrawNextStartSetting`), and `no100f_settings_table_tests` checks the game's reader and `recomplauncher.json` against it.
  A next-start setting is only written to `Config.toml` (`RuntimeConfigFile::WriteSetting`), never to the running config, and also needs its line in `StartedRaw` in `settings_overlay.cpp`.
- A next-start setting that differs from what the game started with gets a Restart tag (`MenuRows::Tag`) and counts in the strip under the page names.
  R, or a click on the strip, asks to restart; on a pad Y's prompt offers Restart beside Quit.
  `game_restart.h`: the game quits normally (exit code 0), then `main()` starts the same program again; the new one waits for the old process (`NO100F_RESTART_AFTER` holds its id) so two never share the saves.
  Linux replaces the process (`execv`); under RecompLauncher there is no restart (it starts the game itself), and F10 says the changes wait for the next start.
  The launcher follows the restarted game (`MainWindow.Follow`) instead of coming back.
- F10 opens a folder with `OpenFolder` (`settings_overlay.cpp`), which on Windows starts `explorer.exe` with the path.
  `SDL_OpenURL` with a folder's `file://` address never returns on the game's thread there (ShellExecute waits for a shell thread) and the game freezes; a web address is fine.
- The list brings the selected row back into view when its height changes (the restart strip, a resized window), and in a list too short for a section's heading and notes the row itself wins (`menu_rows.cpp`).
  Under 820 px of width the details go below the list without their title (the row is right above); text too long for that space takes the small font and stops at a whole line.
  The page names take the widest gap that fits beside the title, else go under it (a 4:3 window); only a window too narrow for them all shows just the current page's name.
  Rebind capture takes every button, and game input stays blocked until the closing button is released.
- SDL's window and events run on the native main thread and the guest on a worker (`aurora-main/lib/window_owner.cpp`), so dragging or resizing the window doesn't stall the game or audio.
  F10 Quit is a deferred flag; the event queue holds 2048.

**Levels and saves**
- Scene IDs and which scenes suit which tests: `tools/debug/game/levels.md`; `python tools/debug/game/levels.py i004` gives level, part and area.
- Most used: `i001`, `i004`, `e001`, `h001`, `h002`, `f001` (Shock on the Dock!).
  Boot `i004` directly (`i003` is snack-gated).
  `h001` can stick on its intro.
  `e001` is part 1 of On Edge in the Hedge! (Hedge Maze); its blowing leaves (5.7 units/s) are a good speed check.
- The save object is the spinning Mystery Machine (pickup `SAVEPOINT`).
  In `g001` it's at -25.618 1.186 -1.515.
  Loading a save puts Scooby at -27 0.121 0 in `g001`.
  `tp` onto the save object in `devmenu.txt` opens the Save Game screen.

**Rendering**
- The EFB isn't cleared at frame start (#78).
  The game's display copies never clear, because the game clears with its own drawn quad.
  The copy-clear colour stays at GXInit's white, so a draw-less frame shows white (#78).
  Suspect a clear for any "white frame" bug (the movie player's draw-less frames around each Bink movie showed white).
- Some meshes are skinned on the CPU (the manor curtains): the game rewrites their vertex arrays into a buffer pool every frame, so addresses say nothing about identity.
- Frame interpolation (#92) pairs draws across frames by an exact identity (it hashes the POS array contents, not addresses), then a stable identity, then the motion identity (pipeline and matrix topology, no textures), nearest distance first in each (`frame_interpolation.cpp`, `command_processor.cpp`).
  A one-matrix draw still unpaired borrows the motion of a paired draw with the byte-identical position matrix and projection (its "matrix sibling"), and the normal motion only when the normals match too.
  Scooby's shadow needs both: its ground draws sample an EFB copy that alternates between two textures every frame, and their vertex count changes when he's hit.
  A draw left unpaired is drawn with the frame's end matrices in the in-between images, over geometry drawn with in-between ones.
  A pair moving more than 0.5 units in one frame with the camera still is a wrong pair.
  F3 recordings don't show interpolated frames.
- Frame interpolation only runs at 60 fps: with `[video] fps60` off the game treats `frame_interpolation_fps` as 0 whatever the file says (`RuntimeConfigFile::FrameInterpolationFps`), and the launcher and F10 show the row as Off and locked.
  `vi.cpp` would count every frame's 2-retrace wait as late, so it would do nothing. Motion blur doesn't depend on it. Changing the launcher's Frame rate saves it as 0.
- Frame interpolation never runs faster than the window's display refreshes: Aurora keeps the configured rate and uses the highest of 120/180/240 the display can show, or none below 120 Hz (`set_frame_interpolation_display_refresh`, fed by `window.cpp` at start, on display and mode changes; exclusive fullscreen counts the fastest mode at the desktop resolution). At 180 on a 144 Hz display about one image in four never reached the screen, unevenly, and Scooby's walk hitched. `Config.toml` keeps what the player chose; F10's row says when the display caps it, and the log says `Frame interpolation at N fps instead of M`. `aurora_get_frame_interpolation_fps` returns the rate in use.
- A frame split by a full staging buffer can't be replayed, so interpolation shows no motion for it.
  The storage staging buffer is 32 MB because each indexed draw re-uploads its arrays from index 0 (the hubs need over 16 MB a frame).
  `NO100F_PASS_LOG=1` logs what forced a split.
- Motion vectors (`frame_interpolation.cpp`): `pair_motion_draw` leaves camera motion out and takes the nearer of the exact match and the nearest copy.
  One-matrix draws get their partners from `assign_motion_partners`, nearest pair first over all copies of a mesh (camera left out). Pairing each draw in draw order let a moving copy take a still copy's partner when it passed near it: the h002 swing tire smeared the tree tire for a frame (the f007 conveyor belts showed the same one-frame smear, likely the same cause).
  `matchGroups` has a distance limit (60 units/s times the frame's real step) and sorts on the smaller of the two moves: keep them together, the limit alone made slow turns about 6x worse.
  Motion blur on CPU-animated meshes gives in-between images their share of vertex motion, with vertex history from the nearest copy.
- Cut-outs: `[video] cutout_mode`, default two passes.
  Fringes are deferred and flushed before non-depth-writing and z-ALWAYS draws (#46).
- Sharp font: `[video] sharp_font`, default on (`gfx/sharp_font.cpp`). The game builds its font sheets in memory from `font.HIP` (256x256, 4-bit palette); each one is redrawn 6x as it loads (Lanczos-enlarged alpha cut at one half, one-pixel soft edge, mips), so no image is shipped.
  Sheets are matched by size, format and the hash of the palette range they use, taken from the palette passed to `find_replacement` (works with texture replacement off). It wins over the downloaded HD packs (`UserData/texture_packs`), the game's own folder and the extra folder (the pack's font is an AI upscale with lumpy edges); the player's own folder and mods still win over it.
- Sharp icons: `[video] sharp_icons`, default on (same file). The flat pause menu and map icons of `mnu4.HIP` (room markers, X markers, the big tag, key, warp swirl, portrait frame, token; a fixed list of texture hashes) are redrawn 6x as they load: k-means colour regions, each texel the best mix of two neighbouring regions, every region's membership Lanczos-enlarged and cut like the font, shading inside a region from its own texels.
  Only where no replacement file exists (HD textures off, or a texture the pack lacks): the HD pack keeps its icons (maintainer, 2026-11-24). Left out: `SD_tag_3` (CMPR block noise gives notched outlines) and the lit skull key (shaded art goes blotchy). Painted menu art (title logo and backdrop, map backgrounds, loading screen) was tried offline the same way and with a deblock-and-sharpen pass; both lost clearly to the HD pack, so it is left to the pack.
- The scene stage (`gfx/scene_stage.cpp`) is where effects on the solid scene go (ambient occlusion, lighting), before the see-through world draws and the HUD; effects on the final picture go at present, like motion blur.
  The game never marks that point: in a frame it draws the solid world (in several groups around its mist and glow copies of a 710x512 corner), then one see-through tail (the world's second, blended pass, particles, glow), then the HUD.
  So the stage is the two-pass cut-out modes' tail: the pass splits when the tail is flushed (or at the next copy or the frame's end), after the fringes; with more than one flush, the last one.
  The game draws some solid surfaces twice (two-layer materials such as the `f001` dock house: solid, then the same draws again blended, depth test only); with the stage in use, such a second layer (same geometry and matrix as a solid draw this frame) is drawn with the fringes, before the stage.
  The `game` and `cut` cut-out modes hold nothing back, so they have no stage (and no ambient occlusion or ink outlines).
  A frame submitted in parts (only a full staging buffer does that in the game) has no stage either: that frame shows without the shade or the ink lines, never shaded or inked twice or over see-through draws.
  A frame before any perspective draw has written depth has no camera to invert, and no stage either (the tint view still runs).
  With nothing using it, nothing is split or recorded.
  It records the solid scene's camera (projection and viewport of the last perspective draw that wrote depth) to turn depth back into positions.
  `stageview 1` (or F8 > Scene stage view) tints what is drawn before it, `2` shows the solid scene's depth, `3` the ambient occlusion alone, `4` the ink outlines alone.
- Ambient occlusion (`[video] ambient_occlusion`, percent; experimental; F10 > Graphics > Experimental and the launcher's Experimental section: Off, Low 35, Medium 65; any other value up to 100, set by hand, shows as its percentage) runs at the scene stage: at half resolution from the depth alone, blurred keeping edges, then multiplied into the solid scene's colour (never its alpha).
  Its tuning is at the top of `scene_stage.cpp`; the angle bias keeps the game's low-poly walls and rocks from darkening at every polygon edge.
  `ao PERCENT` in `devmenu.txt` sets it for one run without changing the setting.
  Its targets exist only while it is on or the occlusion view is showing, and are freed at the next frame.
- Ink outlines (`[video] ink_outlines`: 0 off, 1 thin, 2 bold; experimental; F10 > Graphics > Experimental and the launcher's Experimental section) run at the scene stage after the ambient occlusion, from the depth alone: a silhouette is a kink in the inverse depth (flat surfaces have none, even at grazing angles), inked on the nearer side only; Bold is the same test with a wider line, with no creases (inking them tore up small and curved things).
  A pixel inks only when one side drops away, so things thinner than one line keep their colour; those between one and two lines are mostly black.
  Line width follows the picture's height, and lines fade out from 35 to 80 units.
  Tuning is at the top of `scene_stage.cpp`.
  `ink LEVEL` in `devmenu.txt` sets it for one run without changing the setting.
- Bloom (`[video] bloom`, percent; experimental; F10 > Graphics > Experimental and the launcher's Experimental section: Off, Low 40, Medium 70, High 100) makes the game's lights glow: lit windows, lamps and their light cones, fire, the moon, sparkles.
  Nothing in how the game draws marks its lights (its lit windows are painted textures no brighter than its moonlit paths, its fire and light cones are blended like its fog, its chimney smoke adds light), so brightness or blending would make the wrong things glow.
  They are listed by texture pack name in `no100f_light_textures.cpp`; a draw that samples one is a light.
  With bloom on, the frame also splits after the see-through tail, which marks where the tail ends (`gfx/bloom.cpp`, the scene stage's frames only).
  At the scene stage, the light draws of the solid scene and the tail are drawn again, alone over black, against the depth kept there (the faded walls the game draws later with depth writes, at the start of `i004`, would hide them), blurred and added before the tail is drawn, so glass, mist and smoke in front of a light cover its glow.
  Only the coloured parts of a light texture glow, and near white (the moon, the sparkles): the cyan lamps' texture also holds their grey pole, which the game draws distant lamps' poles with.
  Finding light textures: `NO100F_TEXLOG=1` logs every texture a level draws to `devmenu_texlog.csv`, `lighttex add KEY` in `devmenu.txt` makes one glow for this run, and `bloomview 2` shows what glows.
- MSAA: on Windows x64 and Linux (x86_64 and aarch64) the Vulkan 2x and 8x modes need the patched Dawn package that the build downloads from FrightWorks/dawn-build (release `v20260603.191052-msaa`).
  Other platforms (Windows ARM64, macOS) use the stock package and play 2x and 8x as 4x on Vulkan, with a log line.
  A new Dawn version quietly goes back to stock (2x and 8x then play as 4x on Vulkan) until the pins are updated (`docs/testing.md`).
  Pipelines cached for another MSAA setting are skipped, not failed.
- The launcher's Display and Graphics settings mirror F10's (#91): a new setting with a lasting effect belongs in `settings_table.h`, F10, the launcher and `recomplauncher.json` (RecompLauncher's settings).
- HDR output (`[video] hdr`, `hdr_paper_white_nits`, `hdr_peak_nits`) is chosen once at startup: a float16 scRGB swapchain that only the final copy writes.
  Only Windows with Direct3D has been checked; Vulkan and Metal have no colour-space chain yet.
  The game stays SDR when `window::hdr_display_state()` says Windows HDR is off for its display (the F10 hint says so); an unknown state changes nothing.
  Moving the window to another monitor or switching Windows HDR while it runs changes nothing until the next start.
  F10 > Display > HDR calibration (Windows) shows the state, changes the brightness live and draws real scRGB patches.
  F2 and F3 captures are the SDR picture whatever HDR is doing.
  `gx_readback_tests` runs the HDR present shader on the real device.
- On Windows the launcher fills missing HDR keys once, at start after the data import, from the game's display (Windows HDR state, SDR white level, display peak).
  Saved values are never overwritten; a failed query saves HDR off with 200 and 1000 nits.
- The fullscreen monitor is `[video] fullscreen_display`: "auto" or missing, or `<model>/<instance>` from the monitor device path (`QueryDisplayConfig`; `#` becomes `/` because the launcher's `GameConfig` reads `#` as a comment).
  A match is the exact ID, else the only connected monitor of that model, else the main one; the saved choice survives an unplug.
  Starting fullscreen creates the hidden window on the chosen monitor; leaving it returns to `window_x`/`window_y`.
- Monitor labels are duplicated in `aurora-main/lib/monitor_labels.hpp` and `launcher/Monitors.cs`: change both (#95).
- Aurora's standalone tests aren't built by the game build and nothing runs them, so they fall behind the code: build and run them when changing the renderer.

**Audio**
- GC audio runs on the game thread.
- Volume sliders work through a native override of MIXAdjustFader (#86, `music_attenuation.cpp`).
  Known limits: resident dialog counts as SFX, Bink audio is master only.
- Volume categories, the AX address fix and the stuck-music cause are in the `audio-debug` skill.
- The player's Xbox sound (`<UserData>\xbox\audio`, `launcher/XboxAudio.cs`): the same sounds as 16-bit PCM. `hle/audio/xbox_audio.cpp` recognises the GameCube ADPCM the game copies into ARAM (`AramCopy` in `gc_hw.cpp`: stream chunks by hash; resident sounds when a voice starts) and `AcceleratorT::ReadSample` returns the Xbox sample for each decoded ADPCM sample there, while the ADPCM predictor keeps running. The game's own loading, streaming and timing don't change. 32 sounds that are shorter on the Xbox (another recording) stay the GameCube's.
- Stream voices' DVD read callback is wrapped to fix the game's end-of-track check: the wrapper clears the stale value on a stream's first chunk, then the game's callback runs (`hle/no100f_stream_read.h`, issue 14).
- 3D sounds panned to the wrong side in the game itself: the listener's right vector is the camera's, which points to the screen's left (RenderWare's convention). The listener setter `fn_8003CE50` is wrapped to negate it after the game's code runs; only the pan reads it (`hle/no100f_sound_pan.cpp`).
- Sounds played at a position (footsteps, breaking platforms, waterfalls, 89 placed effects in 28 levels) are silent in the GameCube game: its `fn_8003CEE4` only returns -1. `hle/no100f_placed_sound.h` is the PS2 game's body for it (issue 297). It raises priority 0, which AX never plays, and applies the volume each sound asks for, which the GameCube engine ignores (`SetSoundVolume` in `music_attenuation.cpp`). The Footsteps slider (`[audio] footsteps_volume`) covers the sounds in the game's step table (`IsStepSound`), Scooby's and the monsters', on top of Sound effects.
- Timing-sensitive bugs: dev menu `scene` warps skip what a player does before the warp, so a clean run from them doesn't clear a bug reported from normal play. Reproduce it with the reporter's route, using timed presses rather than mashing: menus drop presses that arrive too early.

**Gameplay**
- Particles at fps60 (`no100f_particles_update.cpp`) and the holiday fireworks (`no100f_holidays.cpp`) are in the `game-logic-debug` skill, "Game facts".

**Paths**
- Portable (`data\portable.txt`): everything in `data\UserData`, disc in `data\Disc\DATA`.
- Installed: settings, logs, cache, disc and mods in `%LOCALAPPDATA%\FrightWorks-Data`, saves in `Saved Games\FrightWorks`.
  The installer's program folder is deleted on uninstall.
- `[paths] saves_dir` overrides the saves folder.
- The shipped HD pack and `button_icons` sit in `data\` beside the exe in both modes: Aurora's second texture root, after the user's own.
  The player's Xbox textures (`launcher/XboxTextures.cs`) are a texture pack, `<UserData>\texture_packs\<NN>-xbox`, in the player's order (a new copy goes last); Aurora knows it by its name (`is_xbox_pack`) and keeps only it with HD textures off. Before 2026-11-27 they were `<UserData>\xbox\textures`: the launcher moves that folder into the packs (last) when Extras > Textures fills, and the game still reads it there, after every folder (`extraTexturePath`).
- The first installed start offers to import from a folder directly inside Documents whose `Config.toml` is this game's, or from old zip folders (also Extras > import; `launcher/DataImport.cs`, `DataPaths.cs`, `runtime_config.h`).
- Old saves are converted by `old_save_convert.h`, called from `card_gc.cpp` before `CARDInit`, with a backup at `Saves\MemoryCard-old\<same path>.bak` (CTest `recomp_old_save_convert_tests`).
- F2 also copies the shot to the clipboard; clicking an F2/F3 popup that names a file opens Explorer on it.

**Launcher**
- A lower `Avalonia.BuildServices` pin fails restore with NU1605.
- `Fault` in `launcher/App.cs` is the Continue/Quit dialog; put `.Watch()` on a fire-and-forget `_ = Task()`.
- The launcher's Settings, Mods and Extras are full-window menus like F10 (`launcher/GameMenu.cs`): a `MenuScreen` with pages (LB/RB, Q/E), one row per setting (`ChoiceRow`, `ToggleRow`, `ActionRow`), a details panel and a prompt bar with the game's `Play/button_icons` (text chips when they're missing). A visible menu takes the pad actions itself (`ControllerNavigation.Dispatch`); dialogs keep the generic focus walk. Only the open page is in the visual tree: reach rows on other pages through `MenuScreen.Pages` (logical tree), and test "on the open page" with `IsAttachedToVisualTree`, not `IsEffectivelyVisible`.
- Display mirrors F10's Display page: the same 12 `resolution_multiplier` values (compared as numbers), and 120/180 fps caps resolution at 4x.
  Missing keys fall back as the game does: resolution 2.25, aspect Fill unless `widescreen=false` or `force_16_9`.

**RecompLauncher** (https://recomplauncher.com; its developer docs are in the launcher and the site's developer hub)
- RecompLauncher installs and updates the release zip (and the Linux `.tar.gz`) from GitHub, so a RecompLauncher install is a portable copy.
  It reads `recomplauncher.json` at the top of the zip, which `package-scooby.ps1` copies there from the repo root; the Linux tarball gets it from `package-linux.sh`.
  Check it against https://recomplauncher.com/schema/recomplauncher.json after changing it (the docs show fields the schema refuses, such as `prepare.timeout`).
- Its setup step runs `FrightWorks-No100F.exe --prepare --game=<image>` (the helper) with no window (`launcher/Prepare.cs`): it extracts the disc into `data/Disc/DATA` and sets `dvd_root`, copies an installed game's saves and settings into a fresh copy, and fills the HDR keys.
  Texture packs are only ever downloaded when the player chooses one (the launcher's Extras > Textures, or F10 > Extras > Texture packs), never by the setup step (maintainer, 2026-11-25).
  It prints `progress <0..1> <text>` lines; exit 0 done, 1 error, 2 incomplete image, 3 wrong disc.
  RecompLauncher runs it again after every update: `data/Disc/DATA.source` records which image (path, size, date) the disc folder came from, and the same image with its files in place isn't unpacked again.
  Windows only, a tick on its setup screen (`prepare.options` `remove_installed`, off by default) adds `--remove-installed`: after the import, `launcher/InstalledRemoval.cs` checks every imported file matches byte for byte, runs Velopack's registered quiet uninstall, then deletes `FrightWorks-Data` and the default `Saved Games\FrightWorks` (never a chosen `saves_dir`); any mismatch or failure keeps the installed game and says why.
  Tested by `launcher/tests/removal` with a stand-in uninstaller; never run the real one on the maintainer's PC.
- On Linux RecompLauncher should take the `.tar.gz` (portable, `Linux-x64` in the name), not `FrightWorks.AppImage`, which is the installed layout (its data in `~/.local/share/WiiCompiled`) and has no `recomplauncher.json`: still to confirm in RecompLauncher on Linux.
- The game's exit codes in `exit_codes`: 0 is a normal quit; 3 is no usable disc folder when RecompLauncher started the game (`GameFolder::kNoGameExitCode`), shown as its message instead of a crash report. Started any other way, the game shows its setup screen instead.
  Another code the game uses on purpose gets a message there too; a crash (1) stays unlisted so the player gets the crash report.
- Play starts `data/FrightWorks-No100F-Game` directly, not this launcher, so anything the launcher does before Play (patch mods are built when added, not only before Play) must also work without it.
- The game reads `RECOMPLAUNCHER=1` and `RECOMPLAUNCHER_MODE` (`runtime_config.h`): under RecompLauncher it doesn't read pads in the background (its overlay uses them), and from its Big Picture mode a saved window opens borderless for that run only.
- Its crash report takes the newest `.log` in `UserData/Logs`: the game mirrors the run's `console.log` to `Logs/latest.log`.
- The settings it shows are listed in `recomplauncher.json` with the values F10 writes: a new or renamed setting changes it too.
- Achievements: started by RecompLauncher (`RL_SESSION`), the game reports them on a local pipe (`include/no100f_recomplauncher.h`; the client `launcher_channel.h` is written from RecompLauncher's public `docs/SPEC.md` v1 only: never copy code from the RecompAchievements SDK, whose licence doesn't allow it here).
  The list it hosts is `recomplauncher-achievements.json` at the repo root, pasted into its developer hub by a maintainer; `no100f_recomplauncher_tests` checks it against the catalog. A new achievement gets the next free `id`; never change or reuse a published one.
  The client shipped in v1.3.0; the list isn't published yet (2026-12-07): it waits for RecompLauncher's team to accept it, and a maintainer publishes it then (Releases, step 4). RecompLauncher sends `quiet` to every game it starts, list or not, and the game then hides its own notifications, so a release with the client and no published list leaves RecompLauncher players with no notification at all.

**Patch mods** (format and error handling: `docs/mod-patches.md`)
- A mod's `patch.json` adds models and objects to a level with no game data in the mod: the launcher (`launcher/ModPatches/`) builds the level from the player's own disc into `UserData/mods/!patched`, and the game reads that like any other mod.
- The game has no code for this, and the build runs on players' PCs, so it's C#, not Python.
- `!patched` holds the player's disc data: never commit, share or ship it, and never write to `Disc` or the saves when building it.
- `HipFile.cs` must match `tools/debug/game/hipedit.py` byte for byte: a change to one needs the other and a run of `launcher/tests/hip-patch/reference.py`.
- Budgets for added bytes are in `PatchBuilder.cs`: h001 and h002 1 MiB, h003 and every other level 256 KiB.
  Each hub's budget is no more than a size that ran there, and the other levels haven't been measured, so raise one only after measuring it.
- A material over 65,535 vertices crashes the game, whatever memory is free: the draw count is 16 bits, so it wraps and the remaining vertices run as commands.
  The launcher reads the counts from the model's own bytes and refuses it, and it refuses a model over 13000 triangles.
- Models take about 0.9 of their file size from the OS heap, not the main heap.
- Added objects aren't lit at run time and aren't in saves.

## Known non-bugs and parked work

- Not bugs (checked): the single fog puff in `i004` after the fan; the lighthouse beam coming and going (same as Dolphin).
- Parked, only when a maintainer asks: glow discs on level BSP (`e005` greenhouse: opaque CMPR/RGB565 copies of `gc_light_glow(_bl)` send the glow into the solid pass, so the likely fix is data, through a HIP rewriter); Shaggy statues flashing with Scooby on damage.

## Releases

Versions continue from upstream v1.0.2.
A maintainer runs releases:

1. Version PR: `<Version>` in `version.props` (the game, the launcher, the packages and the build ID all read it there) and the version line in `tools/package-README.txt`. When the release changes what the achievement list says (the first one with the RecompLauncher client, or one adding achievements), also `"versions"` in `recomplauncher-achievements.json`: `>=<ver>`.
2. After the merge, on a clean `main`: local tag `v<ver>` (the build ID is then just `<ver>`), then `tools/package-scooby.ps1 -Build` (the normal game and the one for processors without AVX2: every package holds both, and the normal one starts the other when it's needed), then `-Zip` as a second call (`-Build` resets PATH), then `-Installer`.
3. Smoke test: the zip has no game data, saves or settings, and has `recomplauncher.json`, `data/game.json` and `data/achievements.inc` beside `FrightWorks-No100F.exe`; boot `h001` with HD and `i004`, also with `--no-avx2`.
4. `gh release create v<ver> --draft --target <full SHA>` (a short SHA gets HTTP 422) with `dist\FrightWorks-<ver>-Windows-x64.zip` (`-Zip` names it), every `dist\installer\*` and `dist\installer-linux\*` file (the Linux `.tar.gz` is the portable Linux build, which RecompLauncher uses too) and the notes.
   RecompLauncher picks a release file by the system and processor in its name when no catalog entry names it, hence `Windows-x64` (up to v1.2.0 the zip was `FrightWorks-<ver>.zip`); frightworks.dev finds the zip with the `zipPattern` in FrightWorks-site's `src/content/games/no100f.md` (`^FrightWorks-[0-9.]+(-Windows-x64)?\.zip$` takes both names).
   RecompLauncher's own catalog entry `frightworks-no100f` names `FrightWorks-win-Setup.exe` and `FrightWorks.AppImage`, so its players get the installed game until it's switched: after the first release with `recomplauncher.json`, a maintainer asks RecompLauncher (Messages in its developer hub) to list `FrightWorks-*-Windows-x64.zip` and `FrightWorks-*-Linux-x64.tar.gz` instead.
   `FrightWorks-win-Setup.exe` and `FrightWorks.AppImage` keep their names: the site links them by name.
   If step 1 changed `recomplauncher-achievements.json`, a maintainer pastes it into RecompLauncher's developer hub (PC recomps, Achievements) and publishes it when the release goes out, not before: RecompLauncher sends the list only to an installed version that `"versions"` allows.
   A maintainer publishes. Publishing runs `.github/workflows/release-dispatch.yml`, which starts FrightWorks-site's `deploy.yml`, so frightworks.dev shows the release within minutes (the download stats are collected by the web server every 5 minutes and need nothing). It needs the repo secret `RELEASE_DISPATCH_TOKEN` (a fine-grained token for FrightWorks-site, Actions: read and write); when that token has expired the workflow only warns, and the site picks the release up with its 3-hourly rebuild. After renewing the token, run the workflow by hand from the Actions tab.
   The same workflow posts the release in `#releases` on the FrightWorks Discord, pinging the "Pings: Night of 100 Frights" role (not for pre-releases). It needs the repo secret `DISCORD_RELEASES_WEBHOOK` (the "FrightWorks Releases" webhook in `#releases`); without it the post is skipped with a warning. A run by hand doesn't post unless "Also post the latest release to Discord" is ticked. After the post lands, publish it in `#releases` (the megaphone button) so following servers get it.

Installed launchers only find updates in published releases carrying `releases.win.json`.
A local test feed is described in `docs/testing.md`.
