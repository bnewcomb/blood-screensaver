$ErrorActionPreference = "Stop"

# Locate Blood compiler
$bloodExe = Get-Command blood -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source
if (-not $bloodExe) {
    $candidates = @(
        $(if ($env:BLOOD_HOME) { Join-Path $env:BLOOD_HOME "bin\blood.exe" }),
        "$env:LOCALAPPDATA\Programs\Blood\bin\blood.exe",
        "$env:USERPROFILE\.blood\bin\blood.exe"
    ) | Where-Object { $_ }
    foreach ($c in $candidates) {
        if (Test-Path $c) { $bloodExe = $c; break }
    }
}
if (-not $bloodExe) {
    throw "Could not find blood.exe. Add Blood to PATH, set BLOOD_HOME, or install from https://github.com/anomalyco/blood/releases"
}

# Locate MSVC + Windows SDK + LLVM
$msvcRoot = Get-ChildItem "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC" -ErrorAction SilentlyContinue | Sort-Object Name -Descending | Select-Object -First 1 -ExpandProperty FullName
if (-not $msvcRoot) {
    $msvcRoot = Get-ChildItem "C:\Program Files\Microsoft Visual Studio\2022\*\VC\Tools\MSVC" -ErrorAction SilentlyContinue | Sort-Object Name -Descending | Select-Object -First 1 -ExpandProperty FullName
}
$sdkRoot = "C:\Program Files (x86)\Windows Kits\10"
$sdkVer = Get-ChildItem "$sdkRoot\Include" -ErrorAction SilentlyContinue | Sort-Object Name -Descending | Select-Object -First 1 -ExpandProperty Name

if (-not $msvcRoot -or -not $sdkVer) {
    throw "Could not locate MSVC Build Tools or Windows 10/11 SDK."
}

$env:PATH = "C:\Program Files\LLVM\bin;$msvcRoot\bin\Hostx64\x64;$env:PATH"
$env:INCLUDE = "$msvcRoot\include;$sdkRoot\Include\$sdkVer\ucrt;$sdkRoot\Include\$sdkVer\um;$sdkRoot\Include\$sdkVer\shared"
$env:LIB = "$msvcRoot\lib\x64;$sdkRoot\Lib\$sdkVer\ucrt\x64;$sdkRoot\Lib\$sdkVer\um\x64"

Push-Location $PSScriptRoot
try {
    Write-Host "Checking..."
    & $bloodExe check
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    Write-Host "Linting..."
    & $bloodExe lint
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    Write-Host "Running tests..."
    & $bloodExe test
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    Write-Host "Building blood_screensaver.exe..."
    & $bloodExe build -o blood_screensaver.exe
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    Write-Host "Creating GUI-subsystem BloodDrip.scr..."
    Copy-Item blood_screensaver.exe BloodDrip.scr -Force
    & "$msvcRoot\bin\Hostx64\x64\editbin.exe" /NOLOGO /SUBSYSTEM:WINDOWS BloodDrip.scr
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    # Themed controls for the settings dialog
    & "$sdkRoot\bin\$sdkVer\x64\mt.exe" -nologo -manifest csrc\BloodDrip.manifest "-outputresource:BloodDrip.scr;#1"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    Write-Host "Build complete: blood_screensaver.exe and BloodDrip.scr"
} finally {
    Pop-Location
}
