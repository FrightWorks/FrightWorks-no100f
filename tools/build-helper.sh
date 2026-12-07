#!/usr/bin/env bash
# Linux counterpart of tools/build-helper.ps1: the game's helper (launcher/helper/, from the FrightWorks-launcher
# submodule, with this repo's launcher-game/game.json) as one self-contained file, launcher/helper/publish/FrightWorks-No100F
# (no .NET install needed to run it). Uses the portable .NET 10 SDK in toolchain/dotnet, which tools/build-no100f-linux.sh
# installs.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
project="$root/launcher/helper/FrightWorks.Helper.csproj"
if [[ ! -f "$project" ]]; then
    # A clone without --recurse-submodules: fetch the launcher at the commit this checkout names.
    git -C "$root" submodule update --init launcher
    [[ -f "$project" ]] || { echo "No launcher/helper/: run git submodule update --init launcher" >&2; exit 1; }
fi
dotnet="$root/toolchain/dotnet/dotnet"
"$dotnet" --list-sdks 2>/dev/null | grep -q '^10\.' ||
    { echo "No .NET 10 SDK in toolchain/dotnet: run tools/build-no100f-linux.sh first." >&2; exit 1; }
export DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1

rm -rf "$root/launcher/helper/publish"
"$dotnet" publish "$project" -c Release -r linux-x64 --self-contained true -p:PublishSingleFile=true -p:GameRepo="$root" \
    -o "$root/launcher/helper/publish"
echo "DONE: $root/launcher/helper/publish/FrightWorks-No100F"
