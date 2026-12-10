# Build and Install Script for aeria-advanceddisplay
# Aeria Creative ï¿½ github.com/aeriacreative | linktr.ee/aeriacreative

[CmdletBinding()]
param(
    [string]$ObsDir = $env:AERIA_OBS_DIR,
    [string]$WorkspaceRoot = '',
    [string]$Version = ''
)

$ErrorActionPreference = "Stop"

$PluginDir = $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($WorkspaceRoot)) {
    $WorkspaceRoot = Split-Path -Parent $PluginDir
}

# Resolve version from buildspec.json when not provided (T9: no hard-coded version)
if ([string]::IsNullOrWhiteSpace($Version)) {
    $BuildspecPath = Join-Path $PluginDir "buildspec.json"
    if (Test-Path $BuildspecPath) {
        try { $Version = (Get-Content -Raw $BuildspecPath | ConvertFrom-Json).version } catch {}
    }
    if ([string]::IsNullOrWhiteSpace($Version)) { $Version = "0.0.0" }
}

# Resolve OBS portable folder (T9: no hard-coded machine path).
# Search this folder and its ancestors for a sibling OBS-Studio-*-Windows-x64.
if ([string]::IsNullOrWhiteSpace($ObsDir)) {
    $searchRoots = @()
    if (-not [string]::IsNullOrWhiteSpace($WorkspaceRoot)) { $searchRoots += $WorkspaceRoot }
    $probe = $PluginDir
    for ($i = 0; $i -lt 3 -and -not [string]::IsNullOrWhiteSpace($probe); $i++) {
        if ($searchRoots -notcontains $probe) { $searchRoots += $probe }
        $probe = Split-Path -Parent $probe
    }

    foreach ($root in $searchRoots) {
        $candidate = Join-Path $root "OBS-Studio-33.0.1-Windows-x64"
        if (Test-Path $candidate) { $ObsDir = $candidate; break }
    }
    if ([string]::IsNullOrWhiteSpace($ObsDir)) {
        foreach ($root in $searchRoots) {
            $detected = Get-ChildItem -Path $root -Directory -Filter "OBS-Studio-*-Windows-x64" -ErrorAction SilentlyContinue |
                        Sort-Object Name -Descending | Select-Object -First 1
            if ($detected) { $ObsDir = $detected.FullName; break }
        }
    }
}
$ObsPortableDir = $ObsDir
$DistDir = Join-Path $PluginDir "dist"

# Locate CMake
$CMakeExe = "cmake"
if (-not (Get-Command "cmake" -ErrorAction SilentlyContinue)) {
    if (Test-Path "C:\Program Files\CMake\bin\cmake.exe") {
        $CMakeExe = "C:\Program Files\CMake\bin\cmake.exe"
    }
}

Write-Host "=============================================" -ForegroundColor Cyan
Write-Host "  Building aeria-advanceddisplay plugin v$Version..." -ForegroundColor Cyan
Write-Host "=============================================" -ForegroundColor Cyan

Set-Location $PluginDir

# 1. CMake Configure
Write-Host "[1/4] Configuring CMake..." -ForegroundColor Yellow
& $CMakeExe --preset windows-x64
if ($LASTEXITCODE -ne 0) {
    Write-Error "CMake configuration failed with exit code $LASTEXITCODE"
    exit $LASTEXITCODE
}

# 2. CMake Build
Write-Host "[2/4] Compiling Plugin (RelWithDebInfo)..." -ForegroundColor Yellow
& $CMakeExe --build --preset windows-x64 --config RelWithDebInfo
if ($LASTEXITCODE -ne 0) {
    Write-Error "CMake build failed with exit code $LASTEXITCODE"
    exit $LASTEXITCODE
}

# 3. Copy to Portable OBS
if ([string]::IsNullOrWhiteSpace($ObsPortableDir) -or -not (Test-Path $ObsPortableDir)) {
    Write-Warning "[3/4] OBS portable not found ('$ObsPortableDir'). Skipping install; ZIP packages will still be created."
} else {
Write-Host "[3/4] Installing to Portable OBS Studio..." -ForegroundColor Yellow

$BuiltDll = Join-Path $PluginDir "build_x64\RelWithDebInfo\aeria-advanceddisplay.dll"
$BuiltPdb = Join-Path $PluginDir "build_x64\RelWithDebInfo\aeria-advanceddisplay.pdb"
$DataLocaleDir = Join-Path $PluginDir "data\locale"
$DataShadersDir = Join-Path $PluginDir "data\shaders"

if (-not (Test-Path $BuiltDll)) {
    Write-Error "DLL not found at $BuiltDll"
}

# In OBS 33+, third-party plugins in portable mode use: <obs-root>\plugins\<plugin-name>\
$IsObs33OrNewer = (Test-Path (Join-Path $ObsPortableDir "core"))

if ($IsObs33OrNewer) {
    $TargetPluginDir = Join-Path $ObsPortableDir "plugins\aeria-advanceddisplay"
    $TargetLocaleDir = Join-Path $TargetPluginDir "data\locale"
    $TargetShadersDir = Join-Path $TargetPluginDir "data\shaders"
    if (-not (Test-Path $TargetLocaleDir)) { New-Item -ItemType Directory -Path $TargetLocaleDir -Force | Out-Null }
    if (-not (Test-Path $TargetShadersDir)) { New-Item -ItemType Directory -Path $TargetShadersDir -Force | Out-Null }

    Copy-Item $BuiltDll -Destination $TargetPluginDir -Force
    if (Test-Path $BuiltPdb) { Copy-Item $BuiltPdb -Destination $TargetPluginDir -Force }
    if (Test-Path "$DataLocaleDir\*") { Copy-Item "$DataLocaleDir\*" -Destination $TargetLocaleDir -Recurse -Force }
    if (Test-Path "$DataShadersDir\*") { Copy-Item "$DataShadersDir\*" -Destination $TargetShadersDir -Recurse -Force }

    # Also mirror data to data\obs-plugins\aeria-advanceddisplay for libobs search compatibility
    $TargetDataDir = Join-Path $ObsPortableDir "data\obs-plugins\aeria-advanceddisplay"
    if (-not (Test-Path "$TargetDataDir\locale")) { New-Item -ItemType Directory -Path "$TargetDataDir\locale" -Force | Out-Null }
    if (-not (Test-Path "$TargetDataDir\shaders")) { New-Item -ItemType Directory -Path "$TargetDataDir\shaders" -Force | Out-Null }
    if (Test-Path "$DataLocaleDir\*") { Copy-Item "$DataLocaleDir\*" -Destination "$TargetDataDir\locale" -Recurse -Force }
    if (Test-Path "$DataShadersDir\*") { Copy-Item "$DataShadersDir\*" -Destination "$TargetDataDir\shaders" -Recurse -Force }

    Write-Host "  -> Installed Modern Plugin: $TargetPluginDir" -ForegroundColor Green

    # Clean legacy DLL path so OBS does not show duplicate module warning
    Remove-Item -Path "$ObsPortableDir\obs-plugins\64bit\aeria-advanceddisplay.*" -Force -ErrorAction SilentlyContinue
} else {
    $TargetDllDir  = Join-Path $ObsPortableDir "obs-plugins\64bit"
    $TargetDataDir = Join-Path $ObsPortableDir "data\obs-plugins\aeria-advanceddisplay"
    if (-not (Test-Path $TargetDllDir))  { New-Item -ItemType Directory -Path $TargetDllDir  -Force | Out-Null }
    if (-not (Test-Path "$TargetDataDir\locale")) { New-Item -ItemType Directory -Path "$TargetDataDir\locale" -Force | Out-Null }
    if (-not (Test-Path "$TargetDataDir\shaders")) { New-Item -ItemType Directory -Path "$TargetDataDir\shaders" -Force | Out-Null }

    Copy-Item $BuiltDll -Destination $TargetDllDir -Force
    if (Test-Path $BuiltPdb) { Copy-Item $BuiltPdb -Destination $TargetDllDir -Force }
    if (Test-Path "$DataLocaleDir\*") { Copy-Item "$DataLocaleDir\*" -Destination "$TargetDataDir\locale" -Recurse -Force }
    if (Test-Path "$DataShadersDir\*") { Copy-Item "$DataShadersDir\*" -Destination "$TargetDataDir\shaders" -Recurse -Force }
    Write-Host "  -> Installed Legacy Plugin: $TargetDllDir\aeria-advanceddisplay.dll" -ForegroundColor Green
}

}

# 4. Create ZIP distribution packages in dist
Write-Host "[4/4] Creating distribution ZIP packages..." -ForegroundColor Yellow
if (-not (Test-Path $DistDir)) {
    New-Item -ItemType Directory -Path $DistDir -Force | Out-Null
}

# 4A. Standard / Legacy package (obs-plugins/64bit + data/obs-plugins/aeria-advanceddisplay)
$StagingStandard = Join-Path $DistDir "staging_standard"
if (Test-Path $StagingStandard) { Remove-Item -Path $StagingStandard -Recurse -Force }

$StdDllDir  = Join-Path $StagingStandard "obs-plugins\64bit"
$StdDataDir = Join-Path $StagingStandard "data\obs-plugins\aeria-advanceddisplay"
New-Item -ItemType Directory -Path $StdDllDir  -Force | Out-Null
New-Item -ItemType Directory -Path "$StdDataDir\locale" -Force | Out-Null
New-Item -ItemType Directory -Path "$StdDataDir\shaders" -Force | Out-Null

Copy-Item $BuiltDll -Destination $StdDllDir -Force
if (Test-Path $BuiltPdb) { Copy-Item $BuiltPdb -Destination $StdDllDir -Force }
if (Test-Path "$DataLocaleDir\*") { Copy-Item "$DataLocaleDir\*" -Destination "$StdDataDir\locale" -Recurse -Force }
if (Test-Path "$DataShadersDir\*") { Copy-Item "$DataShadersDir\*" -Destination "$StdDataDir\shaders" -Recurse -Force }

$StandardZip = Join-Path $DistDir "aeria-advanceddisplay-v$Version-windows-x64.zip"
if (Test-Path $StandardZip) { Remove-Item $StandardZip -Force }
Compress-Archive -Path "$StagingStandard\*" -DestinationPath $StandardZip -Force
Remove-Item -Path $StagingStandard -Recurse -Force
Write-Host "  -> Created Standard/Legacy ZIP: $StandardZip" -ForegroundColor Green

# 4B. Modern ProgramData / Portable package (OBS 33+ New Format: no bin/64bit subfolder!)
# Layout: aeria-advanceddisplay\aeria-advanceddisplay.dll and aeria-advanceddisplay\data\*
$StagingProgramData = Join-Path $DistDir "staging_programdata"
if (Test-Path $StagingProgramData) { Remove-Item -Path $StagingProgramData -Recurse -Force }

$PdBaseDir = Join-Path $StagingProgramData "aeria-advanceddisplay"
New-Item -ItemType Directory -Path "$PdBaseDir\data\locale" -Force | Out-Null
New-Item -ItemType Directory -Path "$PdBaseDir\data\shaders" -Force | Out-Null

Copy-Item $BuiltDll -Destination $PdBaseDir -Force
if (Test-Path $BuiltPdb) { Copy-Item $BuiltPdb -Destination $PdBaseDir -Force }
if (Test-Path "$DataLocaleDir\*") { Copy-Item "$DataLocaleDir\*" -Destination "$PdBaseDir\data\locale" -Recurse -Force }
if (Test-Path "$DataShadersDir\*") { Copy-Item "$DataShadersDir\*" -Destination "$PdBaseDir\data\shaders" -Recurse -Force }

$ProgramDataZip = Join-Path $DistDir "aeria-advanceddisplay-v$Version-programdata-x64.zip"
if (Test-Path $ProgramDataZip) { Remove-Item $ProgramDataZip -Force }
Compress-Archive -Path "$StagingProgramData\*" -DestinationPath $ProgramDataZip -Force
Remove-Item -Path $StagingProgramData -Recurse -Force
Write-Host "  -> Created ProgramData ZIP: $ProgramDataZip" -ForegroundColor Green

# 4C. Windows GUI Installer (.exe) targeting ProgramData using icon.png
$CscExe = "C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
$InstallerCs = Join-Path $PluginDir "installer\Installer.cs"
$InstallerManifest = Join-Path $PluginDir "installer\app.manifest"
$IconPng = Join-Path $PluginDir "icon.png"
if ((Test-Path $CscExe) -and (Test-Path $InstallerCs) -and (Test-Path $InstallerManifest)) {
    Write-Host "  -> Building Windows Installer (.exe)..." -ForegroundColor Yellow
    $InstallerBuildDir = Join-Path (Join-Path $PluginDir "build_x64") "installer_build"
    New-Item -ItemType Directory -Path $InstallerBuildDir -Force | Out-Null

    # Update version string in Installer.cs dynamically
    $TempInstallerCs = Join-Path $InstallerBuildDir "Installer.cs"
    (Get-Content $InstallerCs -Raw) -replace "v\d+\.\d+\.\d+", "v$Version" | Set-Content $TempInstallerCs -Encoding UTF8

    # Convert icon.png to PNG-backed .ico (256x256)
    $IconIco = Join-Path $InstallerBuildDir "app.ico"
    $IconArgs = @()
    if (Test-Path $IconPng) {
        Add-Type -AssemblyName System.Drawing
        $srcBmp = [System.Drawing.Bitmap]::FromFile($IconPng)
        $resized = New-Object System.Drawing.Bitmap($srcBmp, 256, 256)
        $ms = New-Object System.IO.MemoryStream
        $resized.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
        $pngBytes = $ms.ToArray()
        $ms.Dispose(); $resized.Dispose(); $srcBmp.Dispose()

        $fs = [System.IO.File]::Create($IconIco)
        $bw = New-Object System.IO.BinaryWriter($fs)
        $bw.Write([uint16]0)   # Reserved
        $bw.Write([uint16]1)   # Type: Icon
        $bw.Write([uint16]1)   # Count: 1
        $bw.Write([byte]0)     # Width: 256 (0)
        $bw.Write([byte]0)     # Height: 256 (0)
        $bw.Write([byte]0)     # ColorCount
        $bw.Write([byte]0)     # Reserved
        $bw.Write([uint16]1)   # Planes
        $bw.Write([uint16]32)  # BitCount
        $bw.Write([uint32]$pngBytes.Length)
        $bw.Write([uint32]22)  # Offset
        $bw.Write($pngBytes)
        $bw.Close(); $fs.Close()
        $IconArgs += "/win32icon:$IconIco"
    } else {
        Write-Warning "icon.png not found at $IconPng; installer will use the default icon."
    }

    $InstallerExe = Join-Path $DistDir "aeria-advanceddisplay-v$Version-windows-x64-installer.exe"
    if (Test-Path $InstallerExe) { Remove-Item $InstallerExe -Force }

    $CscArgs = @(
        "/nologo",
        "/target:winexe",
        "/optimize+",
        "/out:$InstallerExe",
        "/win32manifest:$InstallerManifest",
        "/resource:$ProgramDataZip,payload.zip",
        "/reference:System.Windows.Forms.dll",
        "/reference:System.Drawing.dll",
        "/reference:System.IO.Compression.dll",
        "/reference:System.IO.Compression.FileSystem.dll"
    ) + $IconArgs + @("$TempInstallerCs")

    & $CscExe $CscArgs
    if ($LASTEXITCODE -eq 0) {
        Write-Host "  -> Created Windows Installer EXE: $InstallerExe" -ForegroundColor Green
    } else {
        Write-Warning "csc.exe failed to compile installer (exit code $LASTEXITCODE)"
    }
} else {
    Write-Warning "Skipping Windows Installer (.exe): csc.exe, installer\\Installer.cs or installer\\app.manifest not found."
}

Write-Host "=============================================" -ForegroundColor Green
Write-Host "  Build & Install Complete!" -ForegroundColor Green
Write-Host "=============================================" -ForegroundColor Green
