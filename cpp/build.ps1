# Clean build of the C++ code: deletes cpp/build entirely, then configures and builds everything
# (MinGW-w64 GCC + Ninja).
#   powershell -ExecutionPolicy Bypass -File cpp/build.ps1 [-Config Debug|Release|RelWithDebInfo] [-Test] [-Shooter]
# -Shooter also builds batchgame.exe, the shooter prototype (off by default; its tests always run).
# Your saves (build/saves) and settings (build/settings.ini) survive: the game keeps them beside
# andesite.exe, so they are moved aside during the wipe and put back. SDL2 and doctest are
# downloaded again on every run. If cmake or ninja are not on PATH, they are installed once into
# a local Python venv, cpp/.tools (gitignored).
param(
    [ValidateSet("Debug", "Release", "RelWithDebInfo")] [string]$Config = "Debug",
    [switch]$Test,
    [switch]$Shooter,
    [string]$MinGWDir = $(if ($env:MINGW_DIR) { $env:MINGW_DIR } else { "D:\Personal\Tools\msys64\mingw64\bin" })
)
$ErrorActionPreference = "Stop"
$Root = $PSScriptRoot
$Build = Join-Path $Root "build"

function Have($Name) { [bool](Get-Command $Name -ErrorAction SilentlyContinue) }

# Tools.
if (-not (Have "g++")) {
    if (-not (Test-Path (Join-Path $MinGWDir "g++.exe"))) { throw "g++ not found: put MinGW-w64 on PATH or pass -MinGWDir" }
    $env:PATH = "$MinGWDir;$env:PATH"
}
if (-not (Have "cmake") -or -not (Have "ninja")) {
    $Tools = Join-Path $Root ".tools"
    $Scripts = Join-Path $Tools "Scripts"
    if (-not (Test-Path (Join-Path $Scripts "ninja.exe")) -or -not (Test-Path (Join-Path $Scripts "cmake.exe"))) {
        Write-Host "Installing cmake and ninja into $Tools"
        python -m venv $Tools
        if ($LASTEXITCODE -ne 0) { throw "python -m venv failed ($LASTEXITCODE)" }
        & (Join-Path $Scripts "python.exe") -m pip install --quiet --disable-pip-version-check cmake ninja
        if ($LASTEXITCODE -ne 0) { throw "pip install cmake ninja failed ($LASTEXITCODE)" }
    }
    $env:PATH = "$Scripts;$env:PATH"
}

# Wipe the build folder, keeping the player's saves and settings.
if (Test-Path $Build) {
    $Keep = @("saves", "settings.ini") | Where-Object { Test-Path (Join-Path $Build $_) }
    $Stash = Join-Path $Root "build-stash"   # matches the cpp/build*/ ignore rule
    if ($Keep) {
        if (Test-Path $Stash) { throw "$Stash exists from an earlier run: put its saves back in build/ (or delete it), then retry" }
        New-Item -ItemType Directory $Stash | Out-Null
        foreach ($Item in $Keep) { Move-Item (Join-Path $Build $Item) $Stash }
    }
    try {
        Write-Host "Deleting $Build"
        Remove-Item $Build -Recurse -Force   # fails if andesite.exe or batchgame.exe is running
    } finally {
        if ($Keep) {
            New-Item -ItemType Directory $Build -Force | Out-Null
            foreach ($Item in $Keep) { Move-Item (Join-Path $Stash $Item) $Build }
            Remove-Item $Stash
        }
    }
}

# Configure and build.
$ShooterFlag = if ($Shooter) { "ON" } else { "OFF" }
cmake -S $Root -B $Build -G Ninja "-DCMAKE_BUILD_TYPE=$Config" -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++ "-DBATCHGAME_BUILD_SHOOTER=$ShooterFlag"
if ($LASTEXITCODE -ne 0) { throw "cmake configure failed ($LASTEXITCODE)" }
cmake --build $Build
if ($LASTEXITCODE -ne 0) { throw "cmake build failed ($LASTEXITCODE)" }
if ($Test) {
    & (Join-Path $Build "bg_tests.exe")
    if ($LASTEXITCODE -ne 0) { throw "tests failed ($LASTEXITCODE)" }
}
Write-Host "Built $Config into $Build (run build\andesite.exe)"
