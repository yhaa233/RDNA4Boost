<#
.SYNOPSIS
  Unified build & release packaging script for RDNA4Boost (Native C++20 + SPIR-V + Common Core + All 9 MC Fabric Versions).
  Supports external standalone AMD FidelityFX SDK runtime distribution (default, < 500 KB per mod JAR)
  or optional fat-JAR bundling (-BundleFfx).

.EXAMPLE
  .\scripts\build-all.ps1 -InstallLocalRuntime -RunNativeTests
  .\scripts\build-all.ps1 -SkipNative -Versions 1.21.11,26.3,26.4
#>
param(
    [string[]]$Versions = @("1.21.1", "1.21.4", "1.21.5", "1.21.8", "1.21.10", "1.21.11", "26.1.2", "26.2", "26.3", "26.4"),
    [switch]$SkipNative,
    [switch]$BundleFfx,
    [switch]$InstallLocalRuntime,
    [switch]$RunNativeTests,
    [switch]$IncludeNeoForge,
    [string]$Jdk25Home = "",
    [string]$Jdk21Home = ""
)

$ErrorActionPreference = "Stop"

# Support both PowerShell array syntax and -File comma-separated string syntax
$Versions = @($Versions | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$DistDir  = Join-Path $RepoRoot "dist"
$Gradlew  = Join-Path $RepoRoot "gradlew.bat"

function Get-JavaMajorVersion([string]$JavaHomePath) {
    if (-not $JavaHomePath) { return 0 }
    $javaExe = Join-Path $JavaHomePath "bin\java.exe"
    if (-not (Test-Path $javaExe)) { return 0 }
    $out = (& cmd /c "`"$javaExe`" -version 2>&1") -join "`n"
    if ($out -match '"(\d+)') {
        return [int]$Matches[1]
    }
    return 0
}

function Resolve-JdkHome([int]$MinMajor, [string]$Preferred, [string]$EnvVarName) {
    $candidates = New-Object System.Collections.Generic.List[string]
    if ($Preferred) { $candidates.Add($Preferred) }
    $envVal = [Environment]::GetEnvironmentVariable($EnvVarName)
    if ($envVal) { $candidates.Add($envVal) }
    if ($env:JAVA_HOME) { $candidates.Add($env:JAVA_HOME) }

    # Scan common standard Windows JDK directories without hardcoding a single machine path
    foreach ($drive in @("C:", "D:", "E:", "F:")) {
        foreach ($pattern in @("$drive\Program Files\Java\*", "$drive\Program Files\Eclipse Adoptium\*", "$drive\Program Files\Microsoft\jdk-*", "$drive\jdk*\*", "$drive\Java*")) {
            if (Test-Path (Split-Path $pattern -Parent)) {
                Get-ChildItem -Path $pattern -Directory -ErrorAction SilentlyContinue | ForEach-Object {
                    $candidates.Add($_.FullName)
                }
            }
        }
    }

    foreach ($cand in $candidates) {
        $ver = Get-JavaMajorVersion $cand
        if ($ver -ge $MinMajor) {
            return (Resolve-Path $cand).Path
        }
    }
    return $null
}

$ResolvedJdk25 = Resolve-JdkHome -MinMajor 25 -Preferred $Jdk25Home -EnvVarName "JDK25_HOME"
if (-not $ResolvedJdk25) {
    throw "JDK 25+ is required for Fabric Loom 1.20.2 & MC 26.x. Pass -Jdk25Home <path> or set JDK25_HOME."
}
$ResolvedJdk21 = Resolve-JdkHome -MinMajor 21 -Preferred $Jdk21Home -EnvVarName "JDK21_HOME"
if (-not $ResolvedJdk21) {
    $ResolvedJdk21 = $ResolvedJdk25
}

Write-Host "=================================================================" -ForegroundColor Cyan
Write-Host "  RDNA4Boost Unified Release Build" -ForegroundColor Cyan
Write-Host "  Repo Root : $RepoRoot" -ForegroundColor Gray
Write-Host "  JDK 25+   : $ResolvedJdk25 (Loom / MC 26.x)" -ForegroundColor Gray
Write-Host "  JDK 21+   : $ResolvedJdk21 (common / Java 21 release check)" -ForegroundColor Gray
Write-Host "  Versions  : $($Versions -join ', ')" -ForegroundColor Gray
Write-Host "  Mode      : $(if ($BundleFfx) { 'FAT JAR (Bundle FFX DLLs)' } else { 'LIGHTWEIGHT JAR + External FFX Runtime Zip' })" -ForegroundColor Gray
Write-Host "=================================================================" -ForegroundColor Cyan

New-Item -ItemType Directory -Force -Path $DistDir | Out-Null

# 1. Native C++20 Engine + Parameterized SPIR-V + External FFX Runtime Zip
if (-not $SkipNative) {
    Write-Host "`n[1/4] Building Native C++20 Engine, SPIR-V, and External FFX Runtime..." -ForegroundColor Yellow
    $nativeArgs = @("-ExecutionPolicy", "Bypass", "-File", (Join-Path $RepoRoot "native\build.ps1"))
    if ($InstallLocalRuntime) { $nativeArgs += "-InstallLocalRuntime" }
    & powershell @nativeArgs
    if ($LASTEXITCODE -ne 0) { throw "Native build failed with exit code $LASTEXITCODE" }
}

if ($RunNativeTests) {
    Write-Host "`n[1b/4] Running Unified Native Hardware Regression Tests..." -ForegroundColor Yellow
    & powershell -ExecutionPolicy Bypass -File (Join-Path $RepoRoot "native\tests\run-unified.ps1")
    if ($LASTEXITCODE -ne 0) { throw "Native unified regression tests failed with exit code $LASTEXITCODE" }
}

# 2. Build common/ shared module (pure Java 21 bytecode)
Write-Host "`n[2/4] Building common/ shared core module (Java 21)..." -ForegroundColor Yellow
$env:JAVA_HOME = $ResolvedJdk21
$gradleExtra = @("--no-daemon", "--console=plain")
if ($BundleFfx) { $gradleExtra += "-PbundleFfx=true" }
& $Gradlew -p (Join-Path $RepoRoot "common") build @gradleExtra
if ($LASTEXITCODE -ne 0) { throw "common/ build failed with exit code $LASTEXITCODE" }

# 3. Build all requested Minecraft version modules sequentially (avoids Loom cache lock contention)
Write-Host "`n[3/4] Building $($Versions.Count) Minecraft Fabric version modules..." -ForegroundColor Yellow
$env:JAVA_HOME = $ResolvedJdk25
$builtJars = New-Object System.Collections.Generic.List[System.IO.FileInfo]

foreach ($ver in $Versions) {
    $modDir = Join-Path $RepoRoot "versions\mc-$ver"
    if (-not (Test-Path $modDir)) {
        throw "Version module directory not found: $modDir"
    }
    Write-Host "  -> Building versions/mc-$ver ..." -ForegroundColor Cyan
    & $Gradlew -p $modDir build @gradleExtra
    if ($LASTEXITCODE -ne 0) { throw "Build failed for versions/mc-$ver (exit code $LASTEXITCODE)" }

    $jarFile = Get-ChildItem (Join-Path $modDir "build\libs") -Filter "rdna4boost-*+mc$ver.jar" |
        Where-Object { $_.Name -notlike "*-sources*" -and $_.Name -notlike "*-dev*" } |
        Select-Object -First 1
    if (-not $jarFile) {
        throw "Expected output JAR not found in $modDir\build\libs"
    }
    $destPath = Join-Path $DistDir $jarFile.Name
    Copy-Item -Force $jarFile.FullName $destPath
    $builtJars.Add((Get-Item $destPath))
    Write-Host ("     OK: {0} ({1:N1} KB)" -f $jarFile.Name, ($jarFile.Length / 1KB)) -ForegroundColor Green
}

if ($IncludeNeoForge) {
    Write-Host "`n[3b/4] Building Minecraft 1.21.1 NeoForge module..." -ForegroundColor Yellow
    $nfArgs = @("-ExecutionPolicy", "Bypass", "-File", (Join-Path $RepoRoot "scripts\build-neoforge-1.21.1.ps1"), "-SkipNative")
    if ($BundleFfx) { $nfArgs += "-BundleFfx" }
    if ($ResolvedJdk21) { $nfArgs += @("-Jdk21Home", $ResolvedJdk21) }
    & powershell @nfArgs
    if ($LASTEXITCODE -ne 0) { throw "NeoForge 1.21.1 build failed with exit code $LASTEXITCODE" }
}

# 4. Generate runtime instructions and SHA-256 checksums in dist/
Write-Host "`n[4/4] Writing README-RUNTIME.txt and SHA256SUMS.txt into dist/..." -ForegroundColor Yellow

$readmeText = @"
RDNA4Boost External AMD FidelityFX SDK Runtime Distribution (Windows x64)
==========================================================================

To keep each Minecraft version mod JAR lightweight (~380-405 KB instead of ~75 MB),
the AMD FidelityFX SDK v2.4.0 DLLs (FSR 4.1.2 / 3.1.6 / 2.3.4 Upscaler + Frame Generation)
are distributed ONCE in:

  rdna4boost-ffx-runtime-windows-x64.zip

Installation (choose ANY ONE location - shared across ALL MC versions!):
  1. [Recommended - Shared across all launchers/instances]:
     Extract the zip contents directly into:
       %USERPROFILE%\.rdna4boost\runtime\windows-x64\
     (so amd_fidelityfx_loader_dx12.dll, amd_fidelityfx_vk.dll, amd_fidelityfx_upscaler_vk.dll,
      amd_fidelityfx_framegeneration_vk.dll, etc. sit directly inside that folder)

  2. [Per-instance portable]:
     Extract into <Minecraft GameDir>\rdna4boost_runtime\

  3. [Custom path]:
     Set environment variable RDNA4BOOST_RUNTIME_DIR=<folder>
     OR JVM arg -Drdna4boost.runtimeDir=<folder>
     OR edit config/rdna4boost.json -> "ffxRuntimeDir": "<folder>"

In-game verification:
  Run /rdna4 runtime to check the resolved runtime path and status.
"@

[System.IO.File]::WriteAllText((Join-Path $DistDir "README-RUNTIME.txt"), $readmeText, (New-Object System.Text.UTF8Encoding($false)))

$checksumLines = New-Object System.Collections.Generic.List[string]
Get-ChildItem $DistDir -File | Where-Object { $_.Name -like "*.jar" -or $_.Name -like "*.zip" } | Sort-Object Name | ForEach-Object {
    $hash = (Get-FileHash -Algorithm SHA256 -Path $_.FullName).Hash.ToLowerInvariant()
    $checksumLines.Add("$hash  $($_.Name)")
}
[System.IO.File]::WriteAllText((Join-Path $DistDir "SHA256SUMS.txt"), ($checksumLines -join "`n") + "`n", (New-Object System.Text.UTF8Encoding($false)))

Write-Host "`n=================================================================" -ForegroundColor Green
Write-Host "  BUILD COMPLETE! Release artifacts in: $DistDir" -ForegroundColor Green
Write-Host "=================================================================" -ForegroundColor Green
Get-ChildItem $DistDir -File | Sort-Object Name | Format-Table Name, @{Label="Size (KB)"; Expression={[math]::Round($_.Length / 1KB, 1)}} -AutoSize
