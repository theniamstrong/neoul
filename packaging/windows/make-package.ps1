# Builds the zip a player unpacks on another PC: the installed neoul program and its 마디 practice room, the four
# Visual C++ runtime DLLs it links against (copied app-local from this PC, which carries a newer runtime than the build
# tools), the install / uninstall files, and with -WithMyPresets this PC's presets, setlists and songs.
# -Public packs the public edition (build\neoul-public\neoul.exe, from build/neoul-public/build.py) instead, with the
# factory presets in packaging\presets (never this PC's own) and, in its first version, without 마디 (user, 2026-12-05).
# Output: build\release\neoul-<version>.zip for -Public, else neoul-<version>-personal-<yyyy-MM-dd>.zip; the version
# is NEOUL_VERSION in src\app\Version.h.
param(
    [string]$Program = (Join-Path $PSScriptRoot '..\..\build\EGEngine_artefacts\Release\Integrated'),
    [switch]$WithMyPresets,
    [switch]$Public
)
$ErrorActionPreference = 'Stop'
if ($Public -and $WithMyPresets) { throw "-Public packages carry only the factory presets, never this PC's own." }
$root = Resolve-Path (Join-Path $PSScriptRoot '..\..')
$version = [regex]::Match((Get-Content (Join-Path $root 'src\app\Version.h') -Raw), '#define NEOUL_VERSION "([0-9.]+)"').Groups[1].Value
if (-not $version) { throw 'NEOUL_VERSION not found in src\app\Version.h' }
$out = Join-Path $root 'build\release'
$stage = Join-Path $out 'neoul'
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Force (Join-Path $stage 'app') | Out-Null

$exe = if ($Public) { Join-Path $root 'build\neoul-public\neoul.exe' } else { Join-Path $Program 'neoul.exe' }
Copy-Item $exe (Join-Path $stage 'app')
if (-not $Public) { Copy-Item (Join-Path $Program 'Trainer') (Join-Path $stage 'app\Trainer') -Recurse }
foreach ($dll in 'vcruntime140.dll', 'vcruntime140_1.dll', 'msvcp140.dll', 'msvcp140_atomic_wait.dll') {
    Copy-Item (Join-Path $env:SystemRoot "System32\$dll") (Join-Path $stage 'app')
}

if ($WithMyPresets) {
    $presets = Join-Path $env:APPDATA 'EGEngine\Presets'
    New-Item -ItemType Directory -Force (Join-Path $stage 'presets') | Out-Null
    Get-ChildItem $presets | Where-Object Name -ne 'Recovery' | Copy-Item -Destination (Join-Path $stage 'presets') -Recurse
}
if ($Public) {
    New-Item -ItemType Directory -Force (Join-Path $stage 'presets') | Out-Null
    Copy-Item (Join-Path $root 'packaging\presets\*.egpreset') (Join-Path $stage 'presets')
}
$hasPresets = Test-Path (Join-Path $stage 'presets\*.egpreset')

Copy-Item (Join-Path $PSScriptRoot 'install.ps1') $stage
# neoul is AGPL v3: its licence, the other software's notices and where the source is go with every package.
Copy-Item (Join-Path $root 'LICENSE.md'), (Join-Path $root 'THIRD_PARTY_NOTICES.md') $stage
$sourceUrl = [regex]::Match((Get-Content (Join-Path $root 'src\app\Version.h') -Raw), '#define NEOUL_SOURCE_URL "([^"]+)"').Groups[1].Value
# The note's preset lines only hold when the package carries presets.
$note = [IO.File]::ReadAllText((Join-Path $PSScriptRoot '설치 방법.txt'), [Text.Encoding]::UTF8)
$note = $note.Replace('너울(neoul) 설치 방법', "너울(neoul) $version 설치 방법").Replace('{SOURCE_URL}', $sourceUrl)
if (-not $hasPresets) { $note = [regex]::Replace($note, '(?m)^- 꾸러미에 든 프리셋.*\r?\n(^  .*\r?\n)*', '') }
[IO.File]::WriteAllText((Join-Path $stage '설치 방법.txt'), $note, (New-Object Text.UTF8Encoding $true))
$launch = "@echo off`r`npowershell -NoProfile -ExecutionPolicy Bypass -File `"%~dp0install.ps1`"{0}`r`necho.`r`npause`r`n"
# The public edition keeps its settings and presets in %APPDATA%\neoul (src/app/Main.cpp), the personal one in EGEngine.
$data = if ($Public) { ' -DataFolder neoul' } else { '' }
[IO.File]::WriteAllText((Join-Path $stage '설치.cmd'), ($launch -f $data), [Text.Encoding]::ASCII)
[IO.File]::WriteAllText((Join-Path $stage '제거.cmd'), ($launch -f ($data + ' -Uninstall')), [Text.Encoding]::ASCII)

$zip = Join-Path $out $(if ($Public) { "neoul-$version.zip" } else { "neoul-$version-personal-{0:yyyy-MM-dd}.zip" -f (Get-Date) })
if (Test-Path $zip) { Remove-Item $zip -Force }
# Entries are written one by one so their paths use forward slashes, which every unzip tool reads.
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$archive = [IO.Compression.ZipFile]::Open($zip, 'Create', [Text.Encoding]::UTF8)
Get-ChildItem $stage -Recurse -File | ForEach-Object {
    $name = 'neoul/' + $_.FullName.Substring($stage.Length + 1).Replace('\', '/')
    [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $_.FullName, $name, 'Optimal') | Out-Null
}
$archive.Dispose()
Get-Item $zip | Select-Object FullName, Length
