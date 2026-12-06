# Builds the FrightWorks launcher (launcher\, the FrightWorks-launcher submodule) with the portable .NET 10 SDK in
# toolchain\dotnet.
# Output: launcher\publish\FrightWorks-No100F-Launcher.exe (self-contained single file, no .NET install needed).
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$project = Join-Path $root 'launcher\FrightWorks.Launcher.csproj'
if (-not (Test-Path -LiteralPath $project)) {
    # A clone without --recurse-submodules: fetch the launcher at the commit this checkout names.
    git -C $root submodule update --init launcher
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $project)) { throw 'No launcher\: run git submodule update --init launcher' }
}
$dotnet = & (Join-Path $PSScriptRoot 'get-dotnet.ps1') | Select-Object -Last 1
$env:DOTNET_CLI_TELEMETRY_OPTOUT = '1'; $env:DOTNET_NOLOGO = '1'; $env:DOTNET_ROOT = Split-Path $dotnet
& $dotnet publish $project -c Release -r win-x64 --self-contained true `
    -p:PublishSingleFile=true -o (Join-Path $root 'launcher\publish')
if ($LASTEXITCODE -ne 0) { throw "dotnet publish failed ($LASTEXITCODE)" }
Write-Host "DONE: $root\launcher\publish\FrightWorks-No100F-Launcher.exe"
