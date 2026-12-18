# Builds the program and packs the release zip: dist\resurvivorvr-<version>.zip
# Usage (from the project folder):  powershell -ExecutionPolicy Bypass -File tools\make_release.ps1 -Version 1.0
# The zip holds only this project's files: never the game (no .bin / .cue / save states, no models made from it).
param([string]$Version = "dev")
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

# the American disc (NTSC, 60 Hz), VR only, no development tools, no weapon models built in
cmake -S . -B build_release -G "Visual Studio 17 2022" -A x64 -DPSX_PAL=OFF -DRESVR_RELEASE=ON -DPSXVR_DEV=OFF -DRESVR_EMBED_WEAPONS=OFF | Out-Null
cmake --build build_release --config Release | Out-Null
if ($LASTEXITCODE -ne 0) { throw "build failed" }

$name = "resurvivorvr-$Version"
$out = Join-Path $root "dist\$name"
if (Test-Path $out) { Remove-Item -Recurse -Force $out }
New-Item -ItemType Directory -Force "$out\licenses" | Out-Null

Copy-Item build_release\Release\resurvivor.exe, build_release\Release\openxr_loader.dll, README.md, LICENSE, "Play in VR.bat" $out
Copy-Item third_party\openxr\share\doc\openxr\LICENSE "$out\licenses\OpenXR-loader-LICENSE.txt"

# safety: nothing of the game may end up in the zip
$bad = Get-ChildItem -Recurse $out | Where-Object { $_.Extension -in ".bin", ".cue", ".iso", ".st", ".mcd", ".img", ".chd" }
if ($bad) { throw "game files in the release: $($bad.Name -join ', ')" }

$zip = Join-Path $root "dist\$name.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path "$out\*" -DestinationPath $zip
Get-ChildItem -Recurse $out | Where-Object { -not $_.PSIsContainer } | ForEach-Object {
    "{0,10:N0}  {1}" -f $_.Length, $_.FullName.Substring($out.Length + 1)
}
"-> $zip ({0:N1} MB)" -f ((Get-Item $zip).Length / 1MB)

# Meta Quest 3 (standalone): the APK (android\build_apk.sh release, Android SDK + NDK, Git Bash) with its installer
# (Git Bash: the plain "bash" can be WSL's)
$gitbash = Join-Path $env:ProgramFiles "Git\bin\bash.exe"
if (-not (Test-Path $gitbash)) { throw "Git Bash not found ($gitbash)" }
& $gitbash android/build_apk.sh release | Out-Null
if ($LASTEXITCODE -ne 0) { throw "Quest build failed" }
$qname = "resurvivorvr-quest-$Version"
$qout = Join-Path $root "dist\$qname"
if (Test-Path $qout) { Remove-Item -Recurse -Force $qout }
New-Item -ItemType Directory -Force "$qout\licenses" | Out-Null
Copy-Item android\resvr-quest-release.apk "$qout\resurvivorvr-quest-$Version.apk"
Copy-Item "android\Install on Quest.bat", README.md, LICENSE $qout
Copy-Item third_party\openxr_android\aar\META-INF\LICENSE "$qout\licenses\OpenXR-loader-LICENSE.txt"
$bad = Get-ChildItem -Recurse $qout | Where-Object { $_.Extension -in ".bin", ".cue", ".iso", ".st", ".mcd", ".img", ".chd" }
if ($bad) { throw "game files in the Quest release: $($bad.Name -join ', ')" }
$qzip = Join-Path $root "dist\$qname.zip"
if (Test-Path $qzip) { Remove-Item -Force $qzip }
Compress-Archive -Path "$qout\*" -DestinationPath $qzip
"-> $qzip ({0:N1} MB)" -f ((Get-Item $qzip).Length / 1MB)
