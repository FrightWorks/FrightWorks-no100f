#!/usr/bin/env bash
# Linux counterpart of tools/build-launcher.ps1: the launcher (launcher/, the FrightWorks-launcher submodule) as one
# self-contained file, launcher/publish/FrightWorks-No100F-Launcher (no .NET install needed to run it). Uses the portable
# .NET 10 SDK in toolchain/dotnet, which tools/build-no100f-linux.sh installs; build the game first so the footer shows
# the build ID.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
if [[ ! -f "$root/launcher/FrightWorks.Launcher.csproj" ]]; then
    # A clone without --recurse-submodules: fetch the launcher at the commit this checkout names.
    git -C "$root" submodule update --init launcher
    [[ -f "$root/launcher/FrightWorks.Launcher.csproj" ]] ||
        { echo "No launcher/: run git submodule update --init launcher" >&2; exit 1; }
fi
dotnet="$root/toolchain/dotnet/dotnet"
"$dotnet" --list-sdks 2>/dev/null | grep -q '^10\.' ||
    { echo "No .NET 10 SDK in toolchain/dotnet: run tools/build-no100f-linux.sh first." >&2; exit 1; }
export DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1

rm -rf "$root/launcher/publish"
"$dotnet" publish "$root/launcher/FrightWorks.Launcher.csproj" -c Release -r linux-x64 --self-contained true \
    -p:PublishSingleFile=true -o "$root/launcher/publish"
echo "DONE: $root/launcher/publish/FrightWorks-No100F-Launcher"
