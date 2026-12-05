param(
    [Parameter(Mandatory = $true)]
    [string]$TargetPath,
    [switch]$SkipMissing
)

$ErrorActionPreference = 'Stop'

if ($SkipMissing -and -not (Test-Path -LiteralPath $TargetPath -PathType Leaf)) {
    return
}

$executable = Get-Item -LiteralPath $TargetPath
$desktop = [Environment]::GetFolderPath(
    [Environment+SpecialFolder]::DesktopDirectory,
    [Environment+SpecialFolderOption]::Create
)
if ([string]::IsNullOrEmpty($desktop)) {
    throw 'Windows could not resolve the current user''s Desktop folder.'
}

$shell = New-Object -ComObject WScript.Shell
$shortcutPath = Join-Path $desktop '너울.lnk'
$previousPath = Join-Path $desktop 'EG Engine.lnk'
if ((Test-Path -LiteralPath $previousPath -PathType Leaf) -and -not (Test-Path -LiteralPath $shortcutPath)) {
    $previous = $shell.CreateShortcut($previousPath)
    if ($previous.TargetPath -eq (Join-Path $executable.DirectoryName 'EG Engine.exe')) {
        Move-Item -LiteralPath $previousPath -Destination $shortcutPath
    }
}
$shortcut = $shell.CreateShortcut($shortcutPath)
$shortcut.TargetPath = $executable.FullName
$shortcut.WorkingDirectory = $executable.DirectoryName
$shortcut.IconLocation = "$($executable.FullName),0"
$shortcut.Description = '너울 (neoul)'
$shortcut.Save()
