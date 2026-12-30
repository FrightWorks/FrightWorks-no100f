# Assembles dist\FrightWorks: one exe on top (the game's helper, "FrightWorks-No100F.exe": it starts the game and runs its file
# jobs; tools\build-helper.ps1), README.txt, recomplauncher.json (for RecompLauncher), and data\ with the game's runtime files
# and its profile for the FrightWorks Launcher (game.json and achievements.inc, launcher\GameProfile.cs). No disc data and no HD
# texture pack in the package (packs are an opt-in download, launcher\TexturePacks.cs). The FrightWorks Launcher is released
# from its own repo; it installs, updates and starts this game through the installer below.
#   powershell -ExecutionPolicy Bypass -File tools\package-scooby.ps1 [-Build] [-Zip]
#   powershell -ExecutionPolicy Bypass -File tools\package-scooby.ps1 -Installer [-Version <v>] [-Feed <dir>] [-NoDownload]
# -Build first rebuilds the game (build-no100f.ps1, without -SkipTools: the pinned dependencies are brought up to date
# first, so a changed pin is picked up), the same game for processors without AVX2 (-CpuLevel 2) and the helper.
# -Zip also writes dist\FrightWorks-<ver>-Windows-x64.zip, the release's zip under its release name, from a clean copy
# (never the player's disc, saves or settings). The system and processor in the name are how RecompLauncher picks a
# release file; frightworks.dev finds it with the zipPattern in FrightWorks-site (src/content/games/no100f.md).
# Updating dist in place only replaces program files: data\Disc and data\UserData (saves, Config.toml, mods) are kept,
# so a disc set up there by the launcher survives a repackage. An old Play\ layout is moved into data\ first, and the old
# launcher exe (FrightWorks-No100F-Launcher.exe, before the helper) is removed.
# -Installer packs the same program files, without the portable marker, with Velopack (vpk, fetched into dist\.vpk) into
# -Feed (default dist\installer): FrightWorks-win-Setup.exe, the full package, a delta from the previous release, and
# releases.win.json, which the FrightWorks Launcher reads from GitHub Releases. The package id stays FrightWorks, so an
# install from an older release (the game's own launcher on top) updates to this one. It first downloads the latest GitHub
# release's package into the feed so the delta can be made (-NoDownload: use what the feed holds, for a local test feed).
# -Version (the zip's name and the installer's version) defaults to <Version> in version.props. Uploading is a
# separate step (docs/testing.md).
[CmdletBinding()] param([switch]$Build, [switch]$Zip, [switch]$Installer, [string]$Version, [string]$Feed, [switch]$NoDownload)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$helper = "$root\launcher\helper\publish\FrightWorks-No100F.exe"
$VpkVersion = '1.2.161'  # keep in step with the Velopack PackageReference in the launcher's helper\FrightWorks.Helper.csproj
if (-not $Version) {
    $Version = ([xml](Get-Content -Raw "$root\version.props")).Project.PropertyGroup.Version | Where-Object { $_ } | Select-Object -First 1
}
$RepoUrl = 'https://github.com/FrightWorks/FrightWorks-no100f'
if ($Build) {
    & "$PSScriptRoot\build-no100f.ps1"
    & "$PSScriptRoot\build-no100f.ps1" -CpuLevel 2 -SkipTools -SkipTranslate  # after the normal one, which removes an old one
    & "$PSScriptRoot\build-helper.ps1"
}
elseif (-not (Test-Path -LiteralPath $helper)) { & "$PSScriptRoot\build-helper.ps1" }
# Both games must be there: the normal one starts the other on a processor without AVX2.
$games = 'FrightWorks-No100F-Game.exe', 'FrightWorks-No100F-Game-NoAVX2.exe'
foreach ($g in $games) { if (-not (Test-Path -LiteralPath "$root\Play\$g")) { throw "No Play\${g}: run with -Build." } }
# The game's profile for the FrightWorks Launcher: game.json and the achievement list it names.
$gameProfile = Get-Content -Raw "$root\launcher-game\game.json" | ConvertFrom-Json
$achievements = if ($gameProfile.achievements) { Join-Path $root $gameProfile.achievements } else { $null }

# Program files only: what a new download replaces. -Installed: no portable marker (the game then keeps the player's
# files in %LOCALAPPDATA%\FrightWorks-Data and Saved Games\FrightWorks), no UserData, no zip README.
function Stage([string]$to, [switch]$Installed) {
    New-Item -ItemType Directory -Force "$to\data" | Out-Null
    if (-not $Installed) { New-Item -ItemType Directory -Force "$to\data\UserData\mods" | Out-Null }
    Copy-Item -LiteralPath $helper -Destination "$to\FrightWorks-No100F.exe" -Force
    Copy-Item -LiteralPath "$root\launcher-game\game.json" -Destination "$to\data\game.json" -Force
    if ($achievements) { Copy-Item -LiteralPath $achievements -Destination "$to\data\achievements.inc" -Force }
    if (-not $Installed) {
        Copy-Item -LiteralPath "$PSScriptRoot\package-README.txt" -Destination "$to\README.txt" -Force
        # RecompLauncher reads it from the top of the zip, beside the program, to install, set up and start the game.
        Copy-Item -LiteralPath "$root\recomplauncher.json" -Destination "$to\recomplauncher.json" -Force
    }
    $files = $games + '*.dll', 'dsp_coef.bin', 'initial_pipeline_cache.db'
    if (-not $Installed) { $files += 'portable.txt' }
    foreach ($f in $files) {
        if (Test-Path "$root\Play\$f") { Copy-Item "$root\Play\$f" "$to\data" -Force }
    }
    # The button prompt icons: the same files every Play\ build gets, beside the game (program files, not the player's).
    & "$PSScriptRoot\stage-assets.ps1" -GameDir "$to\data" -Required
}

$dist = "$root\dist\FrightWorks"
New-Item -ItemType Directory -Force $dist | Out-Null
# Old layout (Play\ + Disc\ + "...Launcher.exe"): keep the player's UserData and disc, drop the rest.
if (Test-Path "$dist\Play") {
    New-Item -ItemType Directory -Force "$dist\data" | Out-Null
    if ((Test-Path "$dist\Play\UserData") -and -not (Test-Path "$dist\data\UserData")) { Move-Item "$dist\Play\UserData" "$dist\data\UserData" }
    if ((Test-Path "$dist\Disc\DATA") -and -not (Test-Path "$dist\data\Disc\DATA")) {
        New-Item -ItemType Directory -Force "$dist\data\Disc" | Out-Null; Move-Item "$dist\Disc\DATA" "$dist\data\Disc\DATA"
    }
    # The launcher wrote dvd_root relative to Play\UserData; data\Disc sits one level closer.
    $cfg = "$dist\data\UserData\Config.toml"
    if (Test-Path $cfg) { (Get-Content $cfg) -replace "^dvd_root = '../../Disc/DATA'", "dvd_root = '../Disc/DATA'" | Set-Content $cfg }
    Remove-Item -Recurse -Force "$dist\Play", "$dist\Disc" -ErrorAction SilentlyContinue
    Remove-Item -Force "$dist\Scooby-Doo Refrightened Launcher.exe" -ErrorAction SilentlyContinue
}
Remove-Item -Force "$dist\FrightWorks-No100F-Launcher.exe" -ErrorAction SilentlyContinue  # the exe on top before the helper
Stage $dist
$size = [math]::Round((Get-ChildItem -LiteralPath $dist -Recurse -File | ? FullName -notmatch '\\data\\(Disc|UserData)\\' | Measure-Object Length -Sum).Sum / 1MB)
Write-Host "DONE: $dist ($size MB of program files; data\Disc and data\UserData left as they were)"
if ($Zip) {
    $clean = Join-Path $env:TEMP "FrightWorks-zip\FrightWorks"
    Remove-Item -Recurse -Force (Split-Path $clean) -ErrorAction SilentlyContinue
    Stage $clean
    # Entries with forward slashes (Compress-Archive in Windows PowerShell 5.1 writes backslashes, which some
    # unzip tools reject).
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    $zipPath = "$root\dist\FrightWorks-$Version-Windows-x64.zip"
    Remove-Item -LiteralPath $zipPath -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath "$root\dist\FrightWorks.zip" -ErrorAction SilentlyContinue  # the name before v1.3.0
    $archive = [IO.Compression.ZipFile]::Open($zipPath, 'Create')
    try {
        $base = Split-Path $clean
        foreach ($f in Get-ChildItem -LiteralPath $clean -Recurse -File) {
            $name = $f.FullName.Substring($base.Length + 1).Replace('\', '/')
            [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $f.FullName, $name, 'Optimal') | Out-Null
        }
        $archive.CreateEntry('FrightWorks/data/UserData/mods/') | Out-Null  # keep the empty mods folder
    } finally { $archive.Dispose() }
    Remove-Item -Recurse -Force (Split-Path $clean)
    Write-Host "DONE: $zipPath"
}
if ($Installer) {
    if (-not $Feed) { $Feed = "$root\dist\installer" }
    New-Item -ItemType Directory -Force $Feed | Out-Null
    # The title names the shortcuts and the uninstall entry: no ':' (on NTFS "A: B.lnk" becomes a stream of a file "A").
    # vpk (Velopack's packer), a .NET tool, pinned and kept in dist\.vpk; it runs on the .NET 10 SDK in toolchain\dotnet.
    $dotnet = & "$PSScriptRoot\get-dotnet.ps1" | Select-Object -Last 1
    $env:DOTNET_ROOT = Split-Path $dotnet; $env:DOTNET_CLI_TELEMETRY_OPTOUT = '1'; $env:DOTNET_NOLOGO = '1'
    $vpkDir = "$root\dist\.vpk\$VpkVersion"
    $vpk = "$vpkDir\vpk.exe"
    if (-not (Test-Path -LiteralPath $vpk)) {
        & $dotnet tool install vpk --version $VpkVersion --tool-path $vpkDir
        if ($LASTEXITCODE -ne 0) { throw "installing vpk $VpkVersion failed" }
    }
    $clean = Join-Path $env:TEMP "FrightWorks-installer\FrightWorks"
    Remove-Item -Recurse -Force (Split-Path $clean) -ErrorAction SilentlyContinue
    Stage $clean -Installed
    if (-not $NoDownload) {
        # The latest release's full package, for the delta (none yet before the first installer release: fine).
        & $vpk download github --repoUrl $RepoUrl --outputDir $Feed
        if ($LASTEXITCODE -ne 0) { throw "vpk download github failed" }
    }
    & $vpk pack --packId FrightWorks --packVersion $Version --packDir $clean --mainExe FrightWorks-No100F.exe --runtime win-x64 `
        --packTitle FrightWorks --packAuthors Loneranger419 --icon "$root\launcher\frightworks.ico" `
        --noPortable --outputDir $Feed
    if ($LASTEXITCODE -ne 0) { throw "vpk pack failed" }
    Remove-Item -Recurse -Force (Split-Path $clean)
    Write-Host "DONE: $Feed (FrightWorks $Version)"
    Get-ChildItem -LiteralPath $Feed -File | Sort-Object LastWriteTime | ForEach-Object { "  {0}  {1:N0} MB" -f $_.Name, ($_.Length / 1MB) }
}
