#!/usr/bin/env bash
# Linux release package: an AppImage made with Velopack (vpk), the Linux counterpart of `package-scooby.ps1 -Installer`.
#   tools/package-linux.sh [--build] [--version <v>] [--feed <dir>] [--no-download]
# Needs the same things as tools/build-no100f-linux.sh (clang 18, Ninja, Python 3 with Pillow, ImageMagick, curl, bsdtar,
# the X11 and ALSA headers; the release container adds the Wayland and PipeWire ones) plus squashfs-tools, zstd and patchelf for vpk and the packaging. The .NET 10 SDK is downloaded into toolchain/ and vpk into
# dist/.vpk. tools/package-linux-docker.ps1 runs this in an Ubuntu 22.04 container (from Windows, or anywhere with Docker),
# which is how the release package is made: the build machine's glibc sets the oldest Linux the package runs on.
#
# --build first builds the game (tools/build-no100f-linux.sh), the same game for processors without AVX2
#   (FRIGHTWORKS_CPU_LEVEL=2) and the helper (tools/build-helper.sh); without it the
#   Play/ and launcher/helper/publish/ already there are packed.
# The package holds the same program files as the Windows installer: the game's helper on top ("FrightWorks-No100F"), the game, its
# runtime files and its profile for the FrightWorks Launcher (game.json, achievements.inc) in data/ (no portable marker, no
# disc, saves or settings). Velopack puts it in an AppImage; the installed
# game keeps the player's files outside it (launcher/DataPaths.cs: $XDG_DATA_HOME/WiiCompiled).
# Into --feed (default dist/installer-linux): FrightWorks-linux.AppImage, FrightWorks-<ver>-linux-full.nupkg, a -delta.nupkg
# against the previous Linux release when one exists, and releases.linux.json / assets.linux.json, which the installed
# game reads from GitHub Releases. Also FrightWorks-<ver>-Linux-x64.tar.gz: the portable folder, for RecompLauncher and the
# FrightWorks Launcher (which unpacks it into its games folder without the portable marker). The Linux channel ("linux") has its own files, so they sit beside the Windows ones
# in a release. Unless --no-download, the latest release's Linux package is downloaded into the feed first for the delta
# (none yet before the first Linux release: fine).
# --version defaults to <Version> in version.props. Uploading is a separate step (docs/testing.md).
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
vpk_version=1.2.161  # keep in step with the Velopack PackageReference in launcher/helper/FrightWorks.Helper.csproj and with package-scooby.ps1
repo_url=https://github.com/FrightWorks/FrightWorks-no100f

build=0 download=1 version="" feed=""
while [[ $# -gt 0 ]]; do
    case "$1" in
        --build) build=1 ;;
        --no-download) download=0 ;;
        --version) version="${2:?--version needs a value}"; shift ;;
        --feed) feed="${2:?--feed needs a folder}"; shift ;;
        -h|--help) sed -n '2,/^set -euo/p' "${BASH_SOURCE[0]}" | sed '$d;s/^# \{0,1\}//'; exit 0 ;;
        *) echo "Unknown argument: $1 (see --help)" >&2; exit 2 ;;
    esac
    shift
done
if [[ -z "$version" ]]; then
    version="$(sed -n 's|.*<Version>\([^<]*\)</Version>.*|\1|p' "$root/version.props" | head -n 1)"
fi
[[ -n "$version" ]] || { echo "No <Version> in version.props." >&2; exit 1; }
feed="${feed:-$root/dist/installer-linux}"

if [[ $build -eq 1 ]]; then
    "$root/tools/build-no100f-linux.sh"
    FRIGHTWORKS_CPU_LEVEL=2 "$root/tools/build-no100f-linux.sh"  # after the normal one, which removes an old one
    "$root/tools/build-helper.sh"
fi
helper="$root/launcher/helper/publish/FrightWorks-No100F"
play="$root/Play"
[[ -x "$helper" ]] || { echo "No $helper: run with --build." >&2; exit 1; }
# Both games must be there: the normal one starts the other on a processor without AVX2.
games=(FrightWorks-No100F-Game FrightWorks-No100F-Game-NoAVX2)
for g in "${games[@]}"; do
    [[ -x "$play/$g" ]] || { echo "No $play/$g: run with --build." >&2; exit 1; }
done
export DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

# Program files only, as for the Windows installer: no portable.txt (the game then keeps the player's files in
# $XDG_DATA_HOME/WiiCompiled), no UserData, no zip README.
stage="$work/FrightWorks"
mkdir -p "$stage/data"
install -m 755 "$helper" "$stage/FrightWorks-No100F"
for g in "${games[@]}"; do install -m 755 "$play/$g" "$stage/data/"; done
# The game's profile for the FrightWorks Launcher: game.json and the achievement list it names.
install -m 644 "$root/launcher-game/game.json" "$stage/data/game.json"
achievements="$(sed -n 's|^ *"achievements": *"\([^"]*\)".*|\1|p' "$root/launcher-game/game.json")"
[[ -z "$achievements" ]] || install -m 644 "$root/$achievements" "$stage/data/achievements.inc"
for f in dsp_coef.bin cacert.pem initial_pipeline_cache.db; do
    [[ -f "$play/$f" ]] && install -m 644 "$play/$f" "$stage/data/"
done
# The game's own libraries: the build links libpng and zlib as shared libraries from its build folder (a RUNPATH there, so a
# source build runs from Play/). A player's system may not have them or may have another version, so the ones the game was
# built with go beside it and the game and they look there first ($ORIGIN). SDL3 and Dawn are linked statically.
game="$stage/data/FrightWorks-No100F-Game"
runpath="$(patchelf --print-rpath "$game")"
for lib in $(patchelf --print-needed "$game"); do
    IFS=: read -r -a dirs <<<"$runpath"
    for dir in "${dirs[@]}"; do
        if [[ -n "$dir" && -e "$dir/$lib" ]]; then
            install -m 755 "$(readlink -f "$dir/$lib")" "$stage/data/$lib"
            patchelf --set-rpath '$ORIGIN' "$stage/data/$lib"
            echo "Bundled $lib (from the build folder)"
            break
        fi
    done
done
for g in "${games[@]}"; do patchelf --set-rpath '$ORIGIN' "$stage/data/$g"; done

# libSDL3.so.0 for the FrightWorks Launcher's controller detection (launcher/Gamepads.cs loads the one beside the game, else the system's,
# and most distributions don't have SDL3 yet; the Windows package ships SDL3.dll for the same reason). The game has SDL
# built in, so this is the same vendored SDL source built as a shared library, with the same compiler.
sdl_src="$root/wiicompiled/native-build-linux/_deps/sdl-src"
sdl_build="$root/wiicompiled/native-build-linux/sdl-shared"
cmake="$root/toolchain/CMake/bin/cmake"
[[ -d "$sdl_src" ]] || { echo "No $sdl_src: run with --build." >&2; exit 1; }
"$cmake" -S "$sdl_src" -B "$sdl_build" -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_BUILD_TYPE=Release     -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF -DSDL_INSTALL=OFF >"$work/sdl-configure.log" 2>&1 ||
    { cat "$work/sdl-configure.log"; exit 1; }
"$cmake" --build "$sdl_build" --parallel "${FRIGHTWORKS_JOBS:-$(nproc)}" >"$work/sdl-build.log" 2>&1 || { tail -n 40 "$work/sdl-build.log"; exit 1; }
install -m 755 "$(readlink -f "$sdl_build/libSDL3.so.0")" "$stage/data/libSDL3.so.0"
echo "Bundled libSDL3.so.0 (SDL built from the vendored source)"
# The button prompt icons: the same files every Play/ build gets, beside the game (no HD texture pack: the launcher
# downloads one when the player chooses it).
python3 "$root/tools/stage-assets.py" --game-dir "$stage/data" --required

# What the game and the helper load at run time must be on the system or beside the game: list anything ldd can't find (the
# GPU stack, libvulkan and the drivers, is dlopen'd and never listed). Also say what glibc they need.
missing=0
for exe in "${games[@]/#/$stage/data/}" "$stage/FrightWorks-No100F"; do
    if ldd "$exe" 2>&1 | grep -q 'not found'; then
        echo "Not found by ldd for $(basename "$exe"):" >&2; ldd "$exe" 2>&1 | grep 'not found' >&2; missing=1
    fi
done
[[ $missing -eq 0 ]] || { echo "The package needs libraries that are not on this machine." >&2; exit 1; }
for f in "${games[@]/#/$stage/data/}" "$stage/data/"*.so* "$stage/FrightWorks-No100F"; do
    [[ -f "$f" ]] && echo "glibc needed by $(basename "$f"): $(objdump -T "$f" | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -n 1)"
done

# The icon: vpk wants a PNG on Linux; the launcher's .ico holds several sizes, the largest becomes the icon.
python3 - "$root/launcher/frightworks.ico" "$work/frightworks.png" <<'PY'
import sys
from PIL import Image
ico = Image.open(sys.argv[1])
sizes = sorted(ico.info.get("sizes") or {ico.size})
ico.size = sizes[-1]
ico.load()
ico.convert("RGBA").save(sys.argv[2])
PY

# vpk, a .NET tool, pinned and kept in dist/.vpk; it runs on the .NET 10 SDK in toolchain/dotnet.
dotnet="$(python3 "$root/tools/get-dotnet.py" | tail -n 1)"
export DOTNET_ROOT="$(dirname "$dotnet")"
vpk_dir="$root/dist/.vpk/$vpk_version"
vpk="$vpk_dir/vpk"
if [[ ! -x "$vpk" ]]; then
    "$dotnet" tool install vpk --version "$vpk_version" --tool-path "$vpk_dir"
fi

mkdir -p "$feed"
if [[ $download -eq 1 ]]; then
    # The latest release's Linux package, for the delta. Before the first Linux release vpk finds none and says so (exit 0):
    # the package is then full only. A real failure (no network) stops here, so a release is never made without its delta
    # by accident.
    "$vpk" download github --repoUrl "$repo_url" --channel linux --outputDir "$feed"
fi

"$vpk" pack --packId FrightWorks --packVersion "$version" --packDir "$stage" --mainExe FrightWorks-No100F --runtime linux-x64 \
    --packTitle FrightWorks --packAuthors Loneranger419 --icon "$work/frightworks.png" --categories Game \
    --outputDir "$feed"

# The same program files as a portable folder in a .tar.gz, the Linux counterpart of the Windows zip: the portable marker
# keeps the player's files in data/UserData, and recomplauncher.json beside the helper lets RecompLauncher install, set
# up and start the game from it. The name says the system and processor, which is how RecompLauncher picks a release file.
portable="$work/portable/FrightWorks"
mkdir -p "$work/portable"
cp -a "$stage" "$portable"
mkdir -p "$portable/data/UserData/mods"
echo "FrightWorks: Night of 100 Frights: settings, saves and logs stay in the UserData folder next to this file." >"$portable/data/portable.txt"
install -m 644 "$root/recomplauncher.json" "$portable/recomplauncher.json"
tar -C "$work/portable" -czf "$feed/FrightWorks-$version-Linux-x64.tar.gz" FrightWorks

echo "DONE: $feed (FrightWorks $version)"
ls -l "$feed" | sed 1d | awk '{ printf "  %s  %.0f MB\n", $NF, $5 / 1048576 }'
