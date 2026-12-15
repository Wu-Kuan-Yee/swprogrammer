# SPDX-License-Identifier: MIT
#
# package-windows.ps1 - build, deploy and package SWProgrammer on Windows.
#
# Flow:
#   1. configure/build the Release executable (Ninja when available)
#   2. cmake --install into a staging tree
#   3. windeployqt: copy Qt DLLs, platform/QML plugins, QML imports and the
#      Visual C++ runtime next to swprogrammer.exe
#   4. create a ZIP (and an NSIS installer when makensis is available)
#   5. write SHA256SUMS
#
# Run from a shell with the MSVC environment loaded (for example the
# "x64 Native Tools Command Prompt for VS", or after ilammy/msvc-dev-cmd in
# GitHub Actions), or let CMake pick the Visual Studio generator by passing
# -Generator "Visual Studio 17 2022" / omitting -Generator when Ninja is not on
# PATH.
#
# No signing certificates or secrets are used or stored by this script.

[CmdletBinding()]
param(
    [string]$BuildDir,
    [string]$DistDir,
    [string]$QtPrefix,
    [ValidateSet("Release", "Debug", "RelWithDebInfo")]
    [string]$BuildType = "Release",
    [string]$Generator,
    [switch]$SkipBuild,
    [switch]$NoInstaller,
    [switch]$NoZip,
    [switch]$Clean
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
if (-not $BuildDir) { $BuildDir = Join-Path $RepoRoot "build\windows-package" }
if (-not $DistDir) { $DistDir = Join-Path $RepoRoot "dist\windows" }

function Write-Step([string]$Message) {
    Write-Host "[package-windows] $Message"
}

function Write-Warn([string]$Message) {
    Write-Warning "[package-windows] $Message"
}

function Fail([string]$Message) {
    Write-Error "[package-windows] $Message"
    exit 1
}

function Get-ProjectVersion {
    $cmakeLists = Join-Path $RepoRoot "CMakeLists.txt"
    $match = Select-String -Path $cmakeLists -Pattern '^\s*VERSION\s+([0-9][0-9.]*)\s*$' | Select-Object -First 1
    if (-not $match) { Fail "could not read project version from $cmakeLists" }
    return $match.Matches[0].Groups[1].Value
}

function Get-ArtifactArch {
    try {
        $arch = [System.Runtime.InteropServices.RuntimeInformation]::OSArchitecture.ToString()
    } catch {
        $arch = $env:PROCESSOR_ARCHITECTURE
    }
    switch ($arch.ToUpperInvariant()) {
        "X64"    { return "x86_64" }
        "AMD64"  { return "x86_64" }
        "ARM64"  { return "arm64" }
        "X86"    { return "x86" }
        default  { return $arch.ToLowerInvariant() }
    }
}

# --- Locate tools -----------------------------------------------------------
$cmake = $env:CMAKE
if (-not $cmake) {
    $cmd = Get-Command cmake -ErrorAction SilentlyContinue
    if ($cmd) { $cmake = $cmd.Source }
}
if (-not $cmake) { Fail "CMake not found. Install CMake or set the CMAKE environment variable." }

if (-not $QtPrefix) {
    foreach ($candidate in @($env:QT_ROOT_DIR, $env:QT_ROOT, $env:QTDIR)) {
        if ($candidate) { $QtPrefix = $candidate; break }
    }
}
if (-not $QtPrefix) {
    Fail "No Qt prefix given. Pass -QtPrefix or set QT_ROOT_DIR / QT_ROOT / QTDIR."
}
if (-not (Test-Path -PathType Container $QtPrefix)) {
    Fail "Qt prefix does not exist: $QtPrefix"
}

$windeployqt = Join-Path $QtPrefix "bin\windeployqt.exe"
if (-not (Test-Path $windeployqt)) {
    Fail "windeployqt.exe not found at $windeployqt. Point -QtPrefix at a Qt for Windows installation."
}

if (-not $Generator) {
    if (Get-Command ninja -ErrorAction SilentlyContinue) {
        $Generator = "Ninja"
        if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue) -and -not $env:VSCMD_VER) {
            Write-Warn "Ninja selected but cl.exe is not on PATH. Run from a Native Tools prompt or load vcvars64.bat first."
        }
    } else {
        Write-Step "Ninja not found; using CMake's default generator."
    }
}

$version = Get-ProjectVersion
$arch = Get-ArtifactArch
$generatorLabel = "default"
if ($Generator) { $generatorLabel = $Generator }
Write-Step "version=$version arch=$arch qt=$QtPrefix generator=$generatorLabel"

if ($Clean -and (Test-Path $BuildDir)) {
    Write-Step "removing $BuildDir"
    Remove-Item -Recurse -Force $BuildDir
}
New-Item -ItemType Directory -Force -Path $DistDir | Out-Null

# --- Configure and build ----------------------------------------------------
if (-not $SkipBuild) {
    $configureArgs = @(
        "-S", $RepoRoot,
        "-B", $BuildDir,
        "-DCMAKE_BUILD_TYPE=$BuildType",
        "-DSWP_BUILD_TESTS=OFF",
        "-DCMAKE_PREFIX_PATH=$QtPrefix"
    )
    if ($Generator) { $configureArgs += @("-G", $Generator) }
    if ($env:SWP_EXTRA_CMAKE_ARGS) {
        $configureArgs += ($env:SWP_EXTRA_CMAKE_ARGS -split '\s+' | Where-Object { $_ })
    }
    Write-Step "configuring $BuildDir"
    & $cmake @configureArgs
    if ($LASTEXITCODE -ne 0) { Fail "CMake configure failed (exit $LASTEXITCODE)" }

    Write-Step "building swprogrammer ($BuildType)"
    & $cmake --build $BuildDir --config $BuildType --parallel
    if ($LASTEXITCODE -ne 0) { Fail "CMake build failed (exit $LASTEXITCODE)" }
} else {
    Write-Step "reusing existing build in $BuildDir"
}

# --- Stage install tree -----------------------------------------------------
$stageDir = Join-Path $BuildDir "stage"
if (Test-Path $stageDir) { Remove-Item -Recurse -Force $stageDir }
Write-Step "installing into $stageDir"
& $cmake --install $BuildDir --prefix $stageDir --config $BuildType
if ($LASTEXITCODE -ne 0) { Fail "cmake --install failed (exit $LASTEXITCODE)" }

$exe = Join-Path $stageDir "bin\swprogrammer.exe"
if (-not (Test-Path $exe)) {
    Fail "installed executable not found at $exe"
}

# --- Deploy Qt runtime with windeployqt ------------------------------------
# --compiler-runtime copies the MSVC runtime DLLs next to the executable so the
# ZIP/installer works on machines without the VC++ redistributable installed.
$qmlDir = Join-Path $RepoRoot "src\qml"
$wdArgs = @()
if ($BuildType -eq "Debug") { $wdArgs += "--debug" } else { $wdArgs += "--release" }
$wdArgs += @(
    "--compiler-runtime",
    "--qmldir", $qmlDir,
    "--dir", (Join-Path $stageDir "bin"),
    $exe
)
Write-Step "running windeployqt"
& $windeployqt @wdArgs
if ($LASTEXITCODE -ne 0) { Fail "windeployqt failed (exit $LASTEXITCODE)" }

# Sanity-check the deployed runtime.
$requiredRuntime = @(
    "Qt6Core.dll",
    "Qt6Gui.dll",
    "Qt6Qml.dll",
    "Qt6Quick.dll",
    "platforms\qwindows.dll"
)
$missing = @()
foreach ($item in $requiredRuntime) {
    if (-not (Test-Path (Join-Path $stageDir "bin\$item"))) { $missing += $item }
}
if ($missing.Count -gt 0) {
    Write-Warn "windeployqt did not produce expected runtime files: $($missing -join ', ')"
} else {
    Write-Step "Qt runtime deployed (Qt6Core/Gui/Qml/Quick + qwindows platform plugin)"
}
if (-not (Test-Path (Join-Path $stageDir "bin\qml\QtQuick\Controls"))) {
    Write-Warn "QML imports (QtQuick.Controls) not found under bin\qml; check windeployqt --qmldir output"
}

# --- Artifacts --------------------------------------------------------------
$artifacts = @()

if (-not $NoZip) {
    $zipPath = Join-Path $DistDir "SWProgrammer-$version-Windows-$arch.zip"
    if (Test-Path $zipPath) { Remove-Item -Force $zipPath }
    Write-Step "creating ZIP: $zipPath"
    Compress-Archive -Path (Join-Path $stageDir "*") -DestinationPath $zipPath -CompressionLevel Optimal
    $artifacts += $zipPath
}

$makensis = Get-Command makensis -ErrorAction SilentlyContinue
if (-not $NoInstaller) {
    if ($makensis) {
        $setupPath = Join-Path $DistDir "SWProgrammer-$version-Windows-$arch-setup.exe"
        if (Test-Path $setupPath) { Remove-Item -Force $setupPath }
        $nsiScript = Join-Path $RepoRoot "packaging\windows\installer.nsi"
        $iconPath = Join-Path $RepoRoot "resources\icons\appicon.ico"
        $nsisArgs = @(
            "/DSTAGE_DIR=$stageDir",
            "/DAPP_VERSION=$version",
            "/DOUT_FILE=$setupPath"
        )
        if (Test-Path $iconPath) { $nsisArgs += "/DICON_FILE=$iconPath" }
        $nsisArgs += $nsiScript
        Write-Step "creating NSIS installer: $setupPath"
        $nsisExit = 0
        Push-Location $DistDir
        try {
            & $makensis @nsisArgs
            $nsisExit = $LASTEXITCODE
        } finally {
            Pop-Location
        }
        if ($nsisExit -ne 0) {
            Write-Warn "makensis failed (exit $nsisExit); installer was not produced"
        } elseif (Test-Path $setupPath) {
            $artifacts += $setupPath
        } else {
            Write-Warn "makensis reported success but $setupPath was not created"
        }
    } else {
        Write-Warn "makensis not found; skipping NSIS installer (install NSIS 3 or pass -NoInstaller)"
    }
}

if ($artifacts.Count -eq 0) {
    Fail "no artifacts were produced in $DistDir"
}

# --- Checksums --------------------------------------------------------------
$checksumLines = @()
foreach ($artifact in $artifacts) {
    $hash = (Get-FileHash -Algorithm SHA256 -Path $artifact).Hash.ToLowerInvariant()
    $checksumLines += "$hash  $(Split-Path -Leaf $artifact)"
}
$checksumPath = Join-Path $DistDir "SHA256SUMS"
[System.IO.File]::WriteAllLines($checksumPath, $checksumLines, (New-Object System.Text.UTF8Encoding($false)))

foreach ($artifact in $artifacts) {
    $sizeMb = [math]::Round((Get-Item $artifact).Length / 1MB, 1)
    Write-Step "artifact: $artifact ($sizeMb MB)"
}
Write-Step "checksums: $checksumPath"
Write-Step "Windows builds support serial UART, UF2, OpenOCD and the simulator. USB-serial adapters may need vendor drivers."
