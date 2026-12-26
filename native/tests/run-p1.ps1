$ErrorActionPreference = "Stop"
$native = Split-Path $PSScriptRoot
$root = Split-Path $native
$out = Join-Path $native "build/p1"
New-Item -ItemType Directory -Force -Path $out | Out-Null
& python -m ziglang c++ -target x86_64-windows-gnu -std=c++20 -O2 -UNDEBUG `
    "-I$root/third_party/Vulkan-Headers/include" "-I$native/third_party/ffx/include" `
    "$PSScriptRoot/p1_regression.cpp" -o "$out/p1.exe"
if ($LASTEXITCODE -ne 0) { throw "P1 test compilation failed" }
& "$out/p1.exe" "$native/third_party/ffx/bin"
if ($LASTEXITCODE -ne 0) { throw "P1 regression failed ($LASTEXITCODE)" }
