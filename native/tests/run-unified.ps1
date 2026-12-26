$ErrorActionPreference = "Stop"

$testsDir = $PSScriptRoot
$nativeRoot = Split-Path -Parent $testsDir
$repoRoot = Split-Path -Parent $nativeRoot
$buildDir = Join-Path $nativeRoot "build"
$ffxBinDir = Join-Path $nativeRoot "third_party\ffx\bin"

& powershell -ExecutionPolicy Bypass -File (Join-Path $nativeRoot "build.ps1") -InstallLocalRuntime
if ($LASTEXITCODE -ne 0) { throw "Native build failed" }

$exe = Join-Path $buildDir "rdna4_unified_tests.exe"
Write-Host "Building unified regression test..."
& python -m ziglang c++ `
    -target x86_64-windows-gnu `
    -std=c++20 -O2 `
    -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers `
    -I(Join-Path $nativeRoot "include") `
    -I(Join-Path $nativeRoot "src") `
    -isystem (Join-Path $repoRoot "third_party\Vulkan-Headers\include") `
    (Join-Path $testsDir "unified_regression.cpp") `
    (Join-Path $buildDir "librdna4boost_native.a") `
    -luser32 -lgdi32 -lopengl32 `
    -o $exe
if ($LASTEXITCODE -ne 0) { throw "Failed to build rdna4_unified_tests.exe" }

Write-Host "Running unified regression test on live GPU..."
& $exe $ffxBinDir (Join-Path $buildDir "mv_compute.spv")
if ($LASTEXITCODE -ne 0) { throw "Unified regression test failed (exit=$LASTEXITCODE)" }
