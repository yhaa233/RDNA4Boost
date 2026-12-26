<#
.SYNOPSIS
  Standalone build & release packaging script for RDNA4Boost 0.5.0 (Minecraft 1.21.1 NeoForge, Windows x64).
  Produces E:\work\fps\dist\rdna4boost-0.5.0+mc1.21.1-neoforge.jar without touching existing Fabric builds.

.EXAMPLE
  .\scripts\build-neoforge-1.21.1.ps1 -SkipNative
  .\scripts\build-neoforge-1.21.1.ps1 -InstallLocalRuntime -RunNativeTests
  .\scripts\build-neoforge-1.21.1.ps1 -SkipNative -BundleFfx
#>
param(
    [switch]$SkipNative,
    [switch]$BundleFfx,
    [switch]$InstallLocalRuntime,
    [switch]$RunNativeTests,
    [string]$Jdk21Home = ""
)

$ErrorActionPreference = "Stop"

$RepoRoot    = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$DistDir     = Join-Path $RepoRoot "dist"
$CommonDir   = Join-Path $RepoRoot "common"
$NeoForgeDir = Join-Path $RepoRoot "neoforge\mc-1.21.1"
$NfGradlew   = Join-Path $NeoForgeDir "gradlew.bat"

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

function Resolve-Jdk21Home([string]$Preferred) {
    $candidates = New-Object System.Collections.Generic.List[string]
    if ($Preferred) { $candidates.Add($Preferred) }
    if ($env:JDK21_HOME) { $candidates.Add($env:JDK21_HOME) }
    if ($env:JAVA_HOME) { $candidates.Add($env:JAVA_HOME) }

    foreach ($drive in @("C:", "D:", "E:", "F:")) {
        foreach ($pattern in @("$drive\Program Files\Java\*", "$drive\Program Files\Eclipse Adoptium\*", "$drive\Program Files\Microsoft\jdk-*", "$drive\jdk*\*", "$drive\Java*")) {
            if (Test-Path (Split-Path $pattern -Parent)) {
                Get-ChildItem -Path $pattern -Directory -ErrorAction SilentlyContinue | ForEach-Object {
                    $candidates.Add($_.FullName)
                }
            }
        }
    }

    # Prefer exact JDK 21 first (Gradle 8.14.x + NeoForge ModDevGradle target), then fallback to 21+
    foreach ($cand in $candidates) {
        if ((Get-JavaMajorVersion $cand) -eq 21) {
            return (Resolve-Path $cand).Path
        }
    }
    foreach ($cand in $candidates) {
        $ver = Get-JavaMajorVersion $cand
        if ($ver -ge 21 -and $ver -le 24) {
            return (Resolve-Path $cand).Path
        }
    }
    return $null
}

$ResolvedJdk21 = Resolve-Jdk21Home -Preferred $Jdk21Home
if (-not $ResolvedJdk21) {
    throw "JDK 21 (21-24) is required for NeoForge 1.21.1 ModDevGradle (Gradle 8.14.3). Pass -Jdk21Home <path> or set JDK21_HOME."
}

if (-not (Test-Path $NfGradlew)) {
    throw "NeoForge Gradle wrapper not found: $NfGradlew"
}

Write-Host "=================================================================" -ForegroundColor Cyan
Write-Host "  RDNA4Boost 0.5.0 - Minecraft 1.21.1 NeoForge Build" -ForegroundColor Cyan
Write-Host "  Repo Root : $RepoRoot" -ForegroundColor Gray
Write-Host "  JDK 21    : $ResolvedJdk21" -ForegroundColor Gray
Write-Host "  Module    : $NeoForgeDir" -ForegroundColor Gray
Write-Host "  Mode      : $(if ($BundleFfx) { 'FAT JAR (Bundle FFX DLLs)' } else { 'LIGHTWEIGHT JAR + External FFX Runtime Zip' })" -ForegroundColor Gray
Write-Host "=================================================================" -ForegroundColor Cyan

New-Item -ItemType Directory -Force -Path $DistDir | Out-Null

# 1. Optional Native C++20 Engine build
if (-not $SkipNative) {
    Write-Host "`n[1/4] Building Native C++20 Engine, SPIR-V, and External FFX Runtime..." -ForegroundColor Yellow
    $env:JAVA_HOME = $ResolvedJdk21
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

# 2. Build common/ shared core module (Java 21)
Write-Host "`n[2/4] Building common/ shared core module (Java 21)..." -ForegroundColor Yellow
$env:JAVA_HOME = $ResolvedJdk21
$gradleExtra = @("--no-daemon", "--console=plain")
if ($BundleFfx) { $gradleExtra += "-PbundleFfx=true" }

& $NfGradlew -p $CommonDir clean build @gradleExtra
if ($LASTEXITCODE -ne 0) { throw "common/ build failed with exit code $LASTEXITCODE" }

# 3. Build neoforge/mc-1.21.1 module
Write-Host "`n[3/4] Building neoforge/mc-1.21.1 (ModDevGradle / Mojmap)..." -ForegroundColor Yellow
& $NfGradlew -p $NeoForgeDir clean compileJava processResources build @gradleExtra
if ($LASTEXITCODE -ne 0) { throw "NeoForge 1.21.1 build failed with exit code $LASTEXITCODE" }

$jarFile = Get-ChildItem (Join-Path $NeoForgeDir "build\libs") -Filter "rdna4boost-*+mc1.21.1-neoforge.jar" |
    Where-Object { $_.Name -notlike "*-sources*" -and $_.Name -notlike "*-dev*" } |
    Select-Object -First 1
if (-not $jarFile) {
    throw "Expected NeoForge output JAR not found in $NeoForgeDir\build\libs"
}

$destPath = Join-Path $DistDir $jarFile.Name
Copy-Item -Force $jarFile.FullName $destPath
$destItem = Get-Item $destPath
$sha256 = (Get-FileHash -Algorithm SHA256 -Path $destItem.FullName).Hash.ToLowerInvariant()

# 4. Update SHA256SUMS.txt in dist/ (preserving all existing Fabric JARs and checksums)
Write-Host "`n[4/4] Updating SHA256SUMS.txt in dist/..." -ForegroundColor Yellow
$checksumLines = New-Object System.Collections.Generic.List[string]
Get-ChildItem $DistDir -File | Where-Object { $_.Name -like "*.jar" -or $_.Name -like "*.zip" } | Sort-Object Name | ForEach-Object {
    $h = (Get-FileHash -Algorithm SHA256 -Path $_.FullName).Hash.ToLowerInvariant()
    $checksumLines.Add("$h  $($_.Name)")
}
[System.IO.File]::WriteAllText((Join-Path $DistDir "SHA256SUMS.txt"), ($checksumLines -join "`n") + "`n", (New-Object System.Text.UTF8Encoding($false)))

Write-Host "`n=================================================================" -ForegroundColor Green
Write-Host "  NEOFORGE 1.21.1 BUILD COMPLETE!" -ForegroundColor Green
Write-Host ("  Output : {0} ({1:N1} KB)" -f $destItem.FullName, ($destItem.Length / 1KB)) -ForegroundColor Green
Write-Host ("  SHA256 : {0}" -f $sha256) -ForegroundColor Green
Write-Host "=================================================================" -ForegroundColor Green
