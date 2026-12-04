# Packs the PC release of RushVR (Until Dawn: Rush of Blood in VR) into build\release\:
#   RushVR-<version>-PC-VR-Windows.zip   the play folder: the emulator you built, the launcher,
#                                        clean settings, and PkgTool for unpacking a game
#                                        package; no game, saves, logs or caches
#   SHA256SUMS.txt
#
#   powershell -ExecutionPolicy Bypass -File tools\make-release.ps1 -Version 0.1.0
#
# Before running it:
#   1. Build the emulator in Release:
#        cmake --build shadps4-arm64-main\Build\x64-Clang-Release --target shadps4
#      (-Exe says where else the shadps4.exe is.)
#   2. Put PkgTool where it is looked for: tools\pkgtool must hold PkgTool.exe, LibOrbisPkg.dll
#      and LICENSE.txt, from PkgTool-0.2.231.zip of
#      https://github.com/maxton/LibOrbisPkg/releases/tag/v0.2 (-PkgToolDir says where else).
param(
    [Parameter(Mandatory = $true)][string]$Version,
    [string]$Exe = "",
    [string]$PkgToolDir = "",
    [string]$RepoUrl = ""
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
if ($Exe -eq "") { $Exe = Join-Path $root "shadps4-arm64-main\Build\x64-Clang-Release\shadps4.exe" }
if ($PkgToolDir -eq "") { $PkgToolDir = Join-Path $root "tools\pkgtool" }
if ($Version -notmatch '^\d+\.\d+\.\d+([-.][0-9A-Za-z.]+)?$') { throw "The version looks like 0.1.0 (or 0.1.0-beta1), not '$Version'." }

function Need([string]$path, [string]$what) {
    if (-not (Test-Path -LiteralPath $path)) { throw "Missing ${what}: $path" }
}
Need $Exe "emulator (build it first, see the top of this script)"
foreach ($name in "PkgTool.exe", "LibOrbisPkg.dll", "LICENSE.txt") {
    Need (Join-Path $PkgToolDir $name) "PkgTool file (see the top of this script)"
}
foreach ($path in "pc-vr\launch.ps1", "pc-vr\settings.txt", "Play Rush of Blood.bat",
                  "pc-vr\template\user\config.json", "pc-vr\template\user\input_config\default.ini",
                  "pc-vr\template\user\input_config\global.ini", "LICENSE", "THIRD-PARTY-NOTICES.md",
                  "CHANGELOG.md") {
    Need (Join-Path $root $path) "file of the repository"
}

# The launcher shows its version in the window: it has to be this release's.
$launcherText = [IO.File]::ReadAllText((Join-Path $root "pc-vr\launch.ps1"))
if ($launcherText -notmatch ('\$launcherVersion = "' + [regex]::Escape($Version) + '"')) {
    throw "pc-vr\launch.ps1 does not say version $Version (its `$launcherVersion line). Change it, commit, and run this again."
}

$utf8 = New-Object System.Text.UTF8Encoding($false)
$utf8bom = New-Object System.Text.UTF8Encoding($true)
# Deletes a folder, also one holding files whose full path passes Windows' 260 characters (a game
# copied into an earlier test folder): Remove-Item cannot, robocopy can (it empties the folder by
# mirroring an empty one over it; junctions are not followed).
function Remove-Tree([string]$path) {
    if (-not (Test-Path -LiteralPath $path)) { return }
    try {
        Remove-Item -LiteralPath $path -Recurse -Force -ErrorAction Stop
    } catch {
        $empty = Join-Path ([IO.Path]::GetTempPath()) ("empty-" + [guid]::NewGuid().ToString("N"))
        New-Item -ItemType Directory -Path $empty | Out-Null
        & robocopy $empty $path /MIR /XJ /NJH /NJS /NP /NFL /NDL | Out-Null
        Remove-Item -LiteralPath $empty -Force -Recurse
        Remove-Item -LiteralPath $path -Recurse -Force
    }
}

function Write-Text([string]$path, [string]$text, $encoding = $utf8) {
    [IO.File]::WriteAllText($path, (($text -replace "`r`n", "`n") -replace "`n", "`r`n"), $encoding)
}

$name = "RushVR-$Version"
# What players read: "0.6.1 EA" for the version 0.6.1-EA (and "0.6.0" for 0.6.0).
$shown = $Version.Replace("-", " ")
$out = Join-Path $root "build\release"
$pc = Join-Path $out "$name-PC-VR-Windows"
Remove-Tree $out

# The first user's home: without it the emulator asks at its first start whether to move saves
# over from where an older shadPS4 kept them, in a message box behind the game.
foreach ($dir in "pc-vr\user\input_config", "games", "pc-vr\pkgtool",
                 "pc-vr\user\home\1000\savedata", "pc-vr\user\home\1000\trophy",
                 "pc-vr\user\home\1000\inputs") {
    New-Item -ItemType Directory -Force -Path (Join-Path $pc $dir) | Out-Null
}

Copy-Item -LiteralPath $Exe -Destination (Join-Path $pc "pc-vr\shadps4.exe")
Copy-Item -LiteralPath (Join-Path $root "pc-vr\launch.ps1") -Destination (Join-Path $pc "pc-vr\")
Copy-Item -LiteralPath (Join-Path $root "Play Rush of Blood.bat") -Destination $pc
Copy-Item -LiteralPath (Join-Path $root "pc-vr\template\user\config.json") -Destination (Join-Path $pc "pc-vr\user\")
Copy-Item -Path (Join-Path $root "pc-vr\template\user\input_config\*.ini") -Destination (Join-Path $pc "pc-vr\user\input_config\")
foreach ($file in "PkgTool.exe", "LibOrbisPkg.dll", "LICENSE.txt") {
    Copy-Item -LiteralPath (Join-Path $PkgToolDir $file) -Destination (Join-Path $pc "pc-vr\pkgtool\")
}
Write-Text (Join-Path $pc "pc-vr\pkgtool\README.txt") @"
PkgTool and LibOrbisPkg 0.2.231, by Maxton, unchanged: the launcher uses them to unpack a game
package (.pkg). Licensed under the GNU Lesser General Public License, version 3 (LICENSE.txt).
Source: https://github.com/maxton/LibOrbisPkg (release v0.2).
"@

# The settings file as documented: every line the launcher's window saved is left out, and the
# defaults of this release are put in their place.
$documented = Get-Content -LiteralPath (Join-Path $root "pc-vr\settings.txt") |
    Where-Object { $_ -notmatch '^[A-Za-z_]+=' }
$defaults = @(
    "",
    "# What this release starts with (the window at the start changes and saves them):",
    "eye_width=2304",
    "layer_scale=100",
    "fps=60",
    "target_fps=60",
    "aniso=16",
    "fxaa=0.65",
    "fov=120",
    "mask=0.9",
    "fov_of=psvr",
    "menu=1"
)
Write-Text (Join-Path $pc "pc-vr\settings.txt") ((@($documented) + $defaults) -join "`n") $utf8bom

$source = if ($RepoUrl -ne "") { "The source is at $RepoUrl" } else { "The source is in the repository this package was published from" }
Write-Text (Join-Path $pc "games\PUT YOUR GAME HERE.txt") @"
Put your own copy of Until Dawn: Rush of Blood (US release CUSA03683, version 1.00; the
European CUSA02350 and Asian CUSA04006 releases work as well) in this folder, then start "Play Rush of Blood.bat". Either form will do, anywhere in here:

- the game's folder, the one with eboot.bin in it, or
- the game's .pkg file: it is unpacked the first time, which takes a minute or so.
  (Only a package made from a dump of the game can be unpacked. One downloaded from the
  PlayStation Store is encrypted and cannot be used.)

If the game is somewhere else, just start: a window asks where it is.
"@
Write-Text (Join-Path $pc "README.txt") @"
RushVR $shown - Until Dawn: Rush of Blood in VR, played on this PC and shown in a Meta Quest
through Virtual Desktop, or flat on the PC's monitor without a headset.

1. Put your own copy of the game in the games folder: its folder (the one with eboot.bin in
   it) or its .pkg file, which is unpacked the first time. Or skip this: a window asks where
   the game is. Keep this folder's path short, e.g. C:\Games\RushVR: the emulator now opens the
   game's files also when the full path is longer than 260 characters, but short is safest.
2. Virtual Desktop: install the Streamer on this PC and choose VDXR as the OpenXR runtime in
   its Options. In the headset, set Virtual Desktop's frame rate to 120 (Streaming settings): the game
   is held to 60 frames a second, which is exactly every other refresh at 120. (At 90 use
   45 and at 80 use 40 with the "Aim for" choice in the start-up window.)
   (SteamVR can be used instead: pick it under "Headset connection" in the start-up window,
   with the headset connected to SteamVR first. It has been tested through level 4.)
3. Controllers: connect the DualSense to this PC (USB cable, or Bluetooth paired with the PC, not
   with the headset), or choose "Quest controllers as Move wands" in the "Controllers" card of
   the start-up window to play with the headset's own controllers (unplug the DualSense then:
   while one is connected the game uses it and ignores the Quest controllers).
4. Connect Virtual Desktop to this PC, then start "Play Rush of Blood.bat". (If the
   Microsoft Visual C++ runtime is missing, it says so and offers Microsoft's download.)
5. In the game's own start-up question, choose the DualShock controller if you play with the
   DualSense, or the Move controllers if you play with the Quest controllers.

No headset? Press Flat in the Headset card of the start-up window, choose Controller (any kind:
the triggers fire, the bumpers reload, the sticks aim the arms, the d-pad turns the view) or
Keyboard and mouse (the mouse turns the view and aims; left click fires the left gun, right click
the right gun, R reloads both, Q the left, E the right, Esc is OPTIONS), and press Play. The game
shows in its window (F11 for full screen); in its start-up question choose the DualShock. Hold
OPTIONS for a second to look straight ahead again. To get out of the way of things, lean with A / D
(or hold L3 / R3 on a controller) and duck with S or Ctrl (or L3 and R3 together); with keyboard
and mouse, the mouse wheel moves the arms apart or together.

What is new in $shown (the whole list is in CHANGELOG.md): flat mode, the game on the monitor
without a headset, played with any controller or with keyboard and mouse (lean and duck to get out
of the way of things, the mouse wheel moves the arms apart or together); a choice of windowed,
fullscreen or borderless fullscreen for the game's window; and no more flickering blocks at the top
left of the game's window. From 0.5.7: the Asian release of the game
(CUSA04006, English/Chinese/Korean) gets the same speed and picture fixes as the US one, and the
game no longer asks to calibrate the Move controllers again when you hold them still. From
0.5.6: SteamVR (PS VR2) no longer crashes at the start, a Log tab to read and save the log, a much sharper picture in the
headset (only what the headset shows is sent, at full size), any VR controllers as the game's Move
wands with a choice of buttons, a headset choice that sets the field of view (PlayStation VR2
included). From 0.5.0: the Move controllers are part of the free release. From 0.4.5: the pig room's streaks and the flashlight's shadows are
fixed. From 0.4.2: a new start-up window with Low, Medium and High buttons and a choice of what
the monitor shows, and higher default quality. From 0.4.0: large picture sizes (eye_width 2688 and
2880) no longer run the PC out of memory (give Windows a big page file, see the README), a
Sharpening choice, tighter Black corners choices, and a field of view of 105 by default. From 0.3.6:
a new, darker start-up window (its own title bar with minimize, a status line along the bottom).
From 0.3.5: one start file. From 0.3.0: the game runs at the
speed it was made for, with the captions in step with the voice, at 50 to 60 frames a second with a
steady "Aim for" rate; the garbled textures are gone; textures are sharper; FXAA is back.

The picture starts at 2304 pixels an eye (the Medium choice in the start-up window), sharper than
the console's 1152; High is 2880. If the game stutters, or does not start with an "Insufficient
system resources" message, press Low in the window; the largest sizes need a bigger Windows page
file (see the README on the project's page).

This is still an early version: the title screen, the intro and levels 1 to 4 play through
(later levels are untested). The picture can still look pixelated or soft in the headset, and the
game can freeze for a second or more now and then. Settings are in pc-vr\settings.txt, the log
in pc-vr\user\log\shad_log.txt, saves in pc-vr\user\home.

RushVR is free software under the GNU GPL, version 2 or later (LICENSE.txt), built on shadPS4.
$source
It contains no part of the game: use it only with a game you own.
"@
Write-Text (Join-Path $pc "CHANGELOG.md") ([IO.File]::ReadAllText((Join-Path $root "CHANGELOG.md")))
Write-Text (Join-Path $pc "LICENSE.txt") ([IO.File]::ReadAllText((Join-Path $root "LICENSE")))
Write-Text (Join-Path $pc "THIRD-PARTY-NOTICES.md") ([IO.File]::ReadAllText((Join-Path $root "THIRD-PARTY-NOTICES.md")))

# Nothing of the old project, and no other game's serial, may be left in what is shipped.
$stale = @()
Get-ChildItem -Path (Join-Path $pc "*") -Recurse -File -Include *.txt, *.md, *.ps1, *.bat, *.json, *.ini |
    ForEach-Object {
        if ($_.FullName -like "*\pkgtool\*") { return }
        $hit = Select-String -LiteralPath $_.FullName -Pattern "astro", "bigmak", "CUSA12392", "AstroQuest" -SimpleMatch -CaseSensitive:$false -List
        if ($hit) { $stale += $_.FullName.Substring($pc.Length + 1) }
    }
if ($stale.Count -gt 0) { throw "These files still mention the old project: $($stale -join ', ')" }

# The zip, with forward slashes in the names whatever the version of Windows PowerShell.
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
$zipPath = Join-Path $out "$name-PC-VR-Windows.zip"
$base = (Get-Item -LiteralPath $pc).FullName.TrimEnd('\')
$parent = Split-Path -Parent $base
$zip = [IO.Compression.ZipFile]::Open($zipPath, [IO.Compression.ZipArchiveMode]::Create)
try {
    foreach ($item in Get-ChildItem -LiteralPath $base -Recurse -Force) {
        $entry = $item.FullName.Substring($parent.Length + 1).Replace('\', '/')
        if ($item.PSIsContainer) {
            if (-not (Get-ChildItem -LiteralPath $item.FullName -Force)) { [void]$zip.CreateEntry($entry + "/") }
        } else {
            [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $item.FullName, $entry, [IO.Compression.CompressionLevel]::Optimal)
        }
    }
} finally {
    $zip.Dispose()
}
$notes = Join-Path $root "RELEASE-NOTES-$Version.md"
if (Test-Path -LiteralPath $notes) { Copy-Item -LiteralPath $notes -Destination (Join-Path $out "RELEASE-NOTES.md") }
$hash = (Get-FileHash -LiteralPath $zipPath -Algorithm SHA256).Hash.ToLower()
[IO.File]::WriteAllText((Join-Path $out "SHA256SUMS.txt"), "$hash  $name-PC-VR-Windows.zip`n", $utf8)
"{0}  {1:N1} MB" -f $zipPath, ((Get-Item -LiteralPath $zipPath).Length / 1MB)
"SHA-256 $hash"
