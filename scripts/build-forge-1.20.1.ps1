<#
.SYNOPSIS
  Standalone build & release packaging script for RDNA4Boost 0.5.0 (Minecraft 1.20.1 Forge, Windows x64, Java 17).
  Produces E:\work\fps\dist\rdna4boost-0.5.0+mc1.20.1-forge.jar without touching existing Fabric or NeoForge builds.

.EXAMPLE
  .\scripts\build-forge-1.20.1.ps1 -SkipNative
  .\scripts\build-forge-1.20.1.ps1 -InstallLocalRuntime -RunNativeTests
  .\scripts\build-forge-1.20.1.ps1 -SkipNative -BundleFfx
#>
param(
    [switch]$SkipNative,
    [switch]$BundleFfx,
    [switch]$InstallLocalRuntime,
    [switch]$RunNativeTests,
    [string]$Jdk17Home = ""
)

$ErrorActionPreference = "Stop"

$RepoRoot     = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$DistDir      = Join-Path $RepoRoot "dist"
$ForgeDir     = Join-Path $RepoRoot "forge\mc-1.20.1"
$ForgeGradlew = Join-Path $ForgeDir "gradlew.bat"
$NativeDir    = Join-Path $RepoRoot "native\build"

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

function Resolve-Jdk17Home([string]$Preferred) {
    $candidates = New-Object System.Collections.Generic.List[string]
    if ($Preferred) { $candidates.Add($Preferred) }
    if ($env:JDK17_HOME) { $candidates.Add($env:JDK17_HOME) }
    if ($env:JAVA_HOME) { $candidates.Add($env:JAVA_HOME) }

    foreach ($drive in @("C:", "D:", "E:", "F:")) {
        foreach ($pattern in @(
            "$drive\Program Files\Java\*",
            "$drive\Program Files\Eclipse Adoptium\*",
            "$drive\Program Files\Microsoft\jdk-*",
            "$drive\Program Files\BellSoft\*",
            "$drive\Program Files\Zulu\*",
            "$drive\jdk*\*",
            "$drive\Java*"
        )) {
            $parent = Split-Path $pattern -Parent
            if (Test-Path $parent) {
                Get-ChildItem -Path $pattern -Directory -ErrorAction SilentlyContinue | ForEach-Object {
                    $candidates.Add($_.FullName)
                }
            }
        }
    }

    foreach ($cand in $candidates) {
        if ((Get-JavaMajorVersion $cand) -eq 17) {
            return (Resolve-Path $cand).Path
        }
    }
    return $null
}

$ResolvedJdk17 = Resolve-Jdk17Home -Preferred $Jdk17Home
if (-not $ResolvedJdk17) {
    throw "JDK 17 is required for Minecraft 1.20.1 Forge (47.4.x). Pass -Jdk17Home <path> or set JDK17_HOME."
}

if (-not (Test-Path $ForgeGradlew)) {
    throw "Forge Gradle wrapper not found: $ForgeGradlew"
}

Write-Host "=================================================================" -ForegroundColor Cyan
Write-Host "  RDNA4Boost 0.5.0 - Minecraft 1.20.1 Forge Build (Java 17)" -ForegroundColor Cyan
Write-Host "  Repo Root : $RepoRoot" -ForegroundColor Gray
Write-Host "  JDK 17    : $ResolvedJdk17" -ForegroundColor Gray
Write-Host "  Module    : $ForgeDir" -ForegroundColor Gray
Write-Host "  Mode      : $(if ($BundleFfx) { 'FAT JAR (Bundle FFX DLLs)' } else { 'LIGHTWEIGHT JAR + External FFX Runtime Zip' })" -ForegroundColor Gray
Write-Host "=================================================================" -ForegroundColor Cyan

New-Item -ItemType Directory -Force -Path $DistDir | Out-Null

# 1. Optional Native C++20 Engine build
if (-not $SkipNative) {
    Write-Host "`n[1/4] Building Native C++20 Engine, SPIR-V, and External FFX Runtime..." -ForegroundColor Yellow
    $env:JAVA_HOME = $ResolvedJdk17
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

# 2. Verify prebuilt native artifacts exist before packaging
Write-Host "`n[2/4] Verifying native/build artifacts (rdna4boost_native.dll + mv_compute.spv)..." -ForegroundColor Yellow
$dllPath = Join-Path $NativeDir "rdna4boost_native.dll"
$spvPath = Join-Path $NativeDir "mv_compute.spv"
if (-not (Test-Path $dllPath)) { throw "Missing native DLL: $dllPath" }
if (-not (Test-Path $spvPath)) { throw "Missing MV SPIR-V shader: $spvPath" }

# 3. Build forge/mc-1.20.1 module (ForgeGradle 7 + Renamer SRG + JarJar MixinExtras, Java 17)
Write-Host "`n[3/4] Building forge/mc-1.20.1 (Java 17 / Mojmap -> SRG + Refmap + JarJar)..." -ForegroundColor Yellow
$env:JAVA_HOME = $ResolvedJdk17
$gradleExtra = @("--no-daemon", "--console=plain")
if ($BundleFfx) { $gradleExtra += "-PbundleFfx=true" }

& $ForgeGradlew -p $ForgeDir clean build @gradleExtra
if ($LASTEXITCODE -ne 0) { throw "Forge 1.20.1 build failed with exit code $LASTEXITCODE" }

$jarFile = Get-ChildItem (Join-Path $ForgeDir "build\libs") -Filter "rdna4boost-*+mc1.20.1-forge.jar" |
    Where-Object { $_.Name -notlike "*-sources*" -and $_.Name -notlike "*-unobfuscated*" -and $_.Name -notlike "*-srg-slim*" } |
    Select-Object -First 1
if (-not $jarFile) {
    throw "Expected Forge production JAR not found in $ForgeDir\build\libs"
}

$destPath = Join-Path $DistDir $jarFile.Name
Copy-Item -Force $jarFile.FullName $destPath
$destItem = Get-Item $destPath
$sha256 = (Get-FileHash -Algorithm SHA256 -Path $destItem.FullName).Hash.ToLowerInvariant()

# 4. Update SHA256SUMS.txt in dist/ (preserving all existing Fabric & NeoForge JARs and checksums)
Write-Host "`n[4/4] Updating SHA256SUMS.txt in dist/..." -ForegroundColor Yellow
$checksumLines = New-Object System.Collections.Generic.List[string]
Get-ChildItem $DistDir -File | Where-Object { $_.Name -like "*.jar" -or $_.Name -like "*.zip" } | Sort-Object Name | ForEach-Object {
    $h = (Get-FileHash -Algorithm SHA256 -Path $_.FullName).Hash.ToLowerInvariant()
    $checksumLines.Add("$h  $($_.Name)")
}
[System.IO.File]::WriteAllText((Join-Path $DistDir "SHA256SUMS.txt"), ($checksumLines -join "`n") + "`n", (New-Object System.Text.UTF8Encoding($false)))

Write-Host "`n=================================================================" -ForegroundColor Green
Write-Host "  FORGE 1.20.1 BUILD COMPLETE!" -ForegroundColor Green
Write-Host ("  Output : {0} ({1:N1} KB)" -f $destItem.FullName, ($destItem.Length / 1KB)) -ForegroundColor Green
Write-Host ("  SHA256 : {0}" -f $sha256) -ForegroundColor Green
Write-Host "=================================================================" -ForegroundColor Green
