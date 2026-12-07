# Builds the game's helper, FrightWorks-No100F.exe (launcher\helper\, from the FrightWorks-launcher submodule, with this
# repo's launcher-game\game.json), with the portable .NET 10 SDK in toolchain\dotnet. The helper is what a release
# ships on top: it starts the game and runs its file jobs (--prepare, --packs, --mods, --extras). The FrightWorks
# Launcher itself is released from its own repo.
# Output: launcher\helper\publish\FrightWorks-No100F.exe (self-contained single file, no .NET install needed).
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$project = Join-Path $root 'launcher\helper\FrightWorks.Helper.csproj'
if (-not (Test-Path -LiteralPath $project)) {
    # A clone without --recurse-submodules: fetch the launcher at the commit this checkout names.
    git -C $root submodule update --init launcher
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $project)) { throw 'No launcher\helper\: run git submodule update --init launcher' }
}
$dotnet = & (Join-Path $PSScriptRoot 'get-dotnet.ps1') | Select-Object -Last 1
$env:DOTNET_CLI_TELEMETRY_OPTOUT = '1'; $env:DOTNET_NOLOGO = '1'; $env:DOTNET_ROOT = Split-Path $dotnet
$publish = Join-Path $root 'launcher\helper\publish'
& $dotnet publish $project -c Release -r win-x64 --self-contained true -p:PublishSingleFile=true -p:GameRepo=$root -o $publish
if ($LASTEXITCODE -ne 0) { throw "dotnet publish failed ($LASTEXITCODE)" }
Write-Host "DONE: $publish\FrightWorks-No100F.exe"
