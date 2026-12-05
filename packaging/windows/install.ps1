# neoul(너울) 설치: 이 꾸러미의 프로그램을 이 PC로 복사하고 바탕화면·시작 메뉴에 '너울' 바로가기를 만든다.
# 프리셋은 이 PC에 아직 하나도 없을 때만 함께 넣는다. 있던 프리셋은 건드리지 않는다.
# -Uninstall 은 프로그램과 바로가기만 지운다(프리셋·녹음·설정은 남긴다).
# -DataFolder 는 프로그램이 설정과 프리셋을 두는 %APPDATA% 아래 폴더다(공개판 neoul, 개인용 EGEngine).
param(
    [string]$Destination = (Join-Path $env:LOCALAPPDATA 'Programs\neoul'),
    [string]$DataFolder = 'EGEngine',
    [switch]$NoShortcuts,
    [switch]$NoPresets,
    [switch]$Uninstall
)
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$exe = Join-Path $Destination 'neoul.exe'
$links = @([Environment]::GetFolderPath('Desktop'), [Environment]::GetFolderPath('Programs')) |
    ForEach-Object { Join-Path $_ '너울.lnk' }

if (Get-Process -Name neoul -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $exe }) {
    Write-Host '너울이 켜져 있습니다. 창을 닫고 다시 실행해 주세요.' -ForegroundColor Yellow
    exit 1
}

if ($Uninstall) {
    if (Test-Path $Destination) { Remove-Item $Destination -Recurse -Force }
    if (-not $NoShortcuts) { $links | Where-Object { Test-Path $_ } | ForEach-Object { Remove-Item $_ -Force } }
    Write-Host '너울을 지웠습니다. 프리셋과 설정은 남겨 두었습니다.' -ForegroundColor Green
    exit 0
}

New-Item -ItemType Directory -Force $Destination | Out-Null
$trainer = Join-Path $Destination 'Trainer'
if (Test-Path $trainer) { Remove-Item $trainer -Recurse -Force }
Copy-Item (Join-Path $here 'app\*') $Destination -Recurse -Force
Get-ChildItem $Destination -Recurse -File | Unblock-File
Write-Host "프로그램을 넣었습니다: $Destination"

$source = Join-Path $here 'presets'
if (-not $NoPresets -and (Test-Path $source)) {
    $presets = Join-Path $env:APPDATA "$DataFolder\Presets"
    if (Get-ChildItem $presets -Filter *.egpreset -ErrorAction SilentlyContinue) {
        Write-Host '이 PC에 있던 프리셋은 그대로 두었습니다.'
    } else {
        New-Item -ItemType Directory -Force $presets | Out-Null
        Copy-Item (Join-Path $source '*') $presets -Recurse -Force
        Write-Host '프리셋을 함께 넣었습니다.'
    }
}

if (-not $NoShortcuts) {
    $shell = New-Object -ComObject WScript.Shell
    foreach ($path in $links) {
        $link = $shell.CreateShortcut($path)
        $link.TargetPath = $exe
        $link.WorkingDirectory = $Destination
        $link.IconLocation = "$exe,0"
        $link.Save()
    }
    Write-Host '바탕화면과 시작 메뉴에 너울 바로가기를 만들었습니다.'
}
Write-Host '설치가 끝났습니다. 바탕화면의 너울을 열어 주세요.' -ForegroundColor Green
