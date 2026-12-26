param(
    [switch]$InstallLocalRuntime,
    [switch]$SkipRuntimeZip
)

$ErrorActionPreference = "Stop"

$nativeRoot = $PSScriptRoot
$repoRoot = Split-Path -Parent $nativeRoot
$outDir = Join-Path $nativeRoot "build"
$distDir = Join-Path $repoRoot "dist"
New-Item -ItemType Directory -Force -Path $outDir, $distDir | Out-Null

function Resolve-JdkIncludeDir {
    $candidates = @()
    if ($env:JAVA_HOME) { $candidates += $env:JAVA_HOME }
    if ($env:JDK21_HOME) { $candidates += $env:JDK21_HOME }
    if ($env:JDK25_HOME) { $candidates += $env:JDK25_HOME }
    $javacCmd = Get-Command javac -ErrorAction SilentlyContinue
    if ($javacCmd) {
        $candidates += (Split-Path -Parent (Split-Path -Parent $javacCmd.Source))
    }
    foreach ($dir in $candidates) {
        if ($dir -and (Test-Path (Join-Path $dir "include\jni.h")) -and (Test-Path (Join-Path $dir "include\win32\jni_md.h"))) {
            return (Join-Path $dir "include")
        }
    }
    throw "Could not locate JDK include/jni.h. Set JAVA_HOME to a valid JDK 21 or JDK 25 directory."
}

$incJni = Resolve-JdkIncludeDir
$incJniWin = Join-Path $incJni "win32"
$incVulkan = Join-Path $repoRoot "third_party\Vulkan-Headers\include"
$incFfx = Join-Path $nativeRoot "third_party\ffx\include"
$incApi = Join-Path $nativeRoot "include"
$srcDir = Join-Path $nativeRoot "src"

Write-Host "[1/3] Compiling parameterized mv_compute.comp -> mv_compute.spv..."
& python (Join-Path $nativeRoot "scripts\compile_spirv.py") `
    (Join-Path $nativeRoot "shaders\mv_compute.comp") `
    (Join-Path $outDir "mv_compute.spv")
if ($LASTEXITCODE -ne 0) { throw "Failed to compile mv_compute.comp to SPIR-V (exit=$LASTEXITCODE)" }

Write-Host "[2/3] Building unified rdna4boost_native.dll (VK Direct + GL-VK Interop + JNI)..."
& python -m ziglang c++ `
    -target x86_64-windows-gnu `
    -std=c++20 -O3 -shared -DRDNA4_EXPORTS `
    -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers `
    -I"$incApi" -I"$srcDir" -isystem "$incVulkan" -isystem "$incFfx" -isystem "$incJni" -isystem "$incJniWin" `
    (Join-Path $srcDir "rdna4_common.cpp") `
    (Join-Path $srcDir "rdna4_backend_vk_direct.cpp") `
    (Join-Path $srcDir "rdna4_backend_glvk.cpp") `
    (Join-Path $srcDir "rdna4_jni.cpp") `
    -luser32 -lgdi32 `
    -o (Join-Path $outDir "rdna4boost_native.dll") `
    "-Wl,--out-implib,$(Join-Path $outDir 'librdna4boost_native.a')"
if ($LASTEXITCODE -ne 0) { throw "Failed to compile rdna4boost_native.dll (exit=$LASTEXITCODE)" }

Write-Host "[3/3] Packaging external AMD FidelityFX SDK v2.4.0 runtime bundle..."
$ffxBinDir = Join-Path $nativeRoot "third_party\ffx\bin"
$ffxDlls = @(
    "amd_fidelityfx_loader_vk.dll",
    "amd_fidelityfx_upscaler_vk.dll",
    "amd_fidelityfx_framegeneration_vk.dll"
)
$runtimeStage = Join-Path $outDir "runtime-stage\windows-x64"
New-Item -ItemType Directory -Force -Path $runtimeStage | Out-Null

$manifestFiles = @()
foreach ($dll in $ffxDlls) {
    $src = Join-Path $ffxBinDir $dll
    if (-not (Test-Path $src) -or (Get-Item $src).Length -le 1024) {
        throw "Missing required FFX runtime DLL: $src"
    }
    Copy-Item -Force $src (Join-Path $runtimeStage $dll)
    $hash = (Get-FileHash -Algorithm SHA256 $src).Hash.ToLowerInvariant()
    $size = (Get-Item $src).Length
    $manifestFiles += [ordered]@{
        name   = $dll
        size   = $size
        sha256 = $hash
    }
}

$manifest = [ordered]@{
    runtimeVersion = "ffx-vk-2.4.0"
    platform       = "windows-x64"
    installPaths   = @(
        "%USERPROFILE%\.rdna4boost\runtime\windows-x64",
        "<gameDir>\rdna4boost_runtime\windows-x64"
    )
    files          = $manifestFiles
}
$manifestPath = Join-Path $runtimeStage "manifest.json"
$manifest | ConvertTo-Json -Depth 4 | Set-Content -Encoding UTF8 -Path $manifestPath

if (-not $SkipRuntimeZip) {
    $zipPath = Join-Path $distDir "rdna4boost-ffx-runtime-windows-x64.zip"
    if (Test-Path $zipPath) { Remove-Item -Force $zipPath }
    Compress-Archive -Path (Join-Path $outDir "runtime-stage\*") -DestinationPath $zipPath -CompressionLevel Optimal
    Write-Host "External runtime archive: $zipPath ($((Get-Item $zipPath).Length) bytes)"
}

if ($InstallLocalRuntime) {
    $userRuntimeDir = Join-Path $env:USERPROFILE ".rdna4boost\runtime\windows-x64"
    New-Item -ItemType Directory -Force -Path $userRuntimeDir | Out-Null
    Copy-Item -Force (Join-Path $runtimeStage "*") $userRuntimeDir
    Write-Host "Installed shared external runtime to: $userRuntimeDir"
}

$dllInfo = Get-Item (Join-Path $outDir "rdna4boost_native.dll")
$spvInfo = Get-Item (Join-Path $outDir "mv_compute.spv")
Write-Host "Unified native build complete:"
Write-Host "  DLL: $($dllInfo.FullName) ($($dllInfo.Length) bytes)"
Write-Host "  SPV: $($spvInfo.FullName) ($($spvInfo.Length) bytes)"
