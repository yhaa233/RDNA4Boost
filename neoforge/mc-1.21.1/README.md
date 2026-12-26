# RDNA4Boost 0.5.0 — Minecraft 1.21.1 NeoForge

Native **Minecraft 1.21.1 NeoForge** port of **RDNA4Boost 0.5.0** (Windows x64), built with NeoForge ModDevGradle and official Mojang mappings. Shares the unified `../../common` Java 21 core and `../../native` C++20 GL↔Vulkan Interop + AMD FidelityFX SDK v2.4.0 engine with zero Fabric runtime or compatibility-layer dependencies.

---

## Verified Dependency & Toolchain Versions

| Component | Version |
|---|---|
| Minecraft | `1.21.1` |
| NeoForge | `21.1.268` (`[21.1,)` in `neoforge.mods.toml`; Sodium `0.8.15` requires `[21.1.262,)`) |
| ModDevGradle | `2.0.151` |
| Gradle Wrapper (isolated) | `8.14.3` |
| Java / Bytecode | JDK 21 (classfile major `65`, `--release 21`) |
| Sponge Mixin (provided by NeoForge) | `0.16.4+mixin.0.8.7` |
| MixinExtras (provided by NeoForge) | `0.5.5` (`io.github.llamalad7:mixinextras-neoforge`) |
| Sodium (optional) | `mc1.21.1-0.8.15-neoforge` |
| Iris (optional) | `1.8.14-beta.1+1.21.1-neoforge` |

---

## Installation (NeoForge Client, Windows x64)

### 1. Install the Mod JAR
Copy the release JAR into your NeoForge 1.21.1 client `mods/` folder:
- `dist/rdna4boost-0.5.0+mc1.21.1-neoforge.jar`

### 2. Install the External AMD FidelityFX SDK Runtime (Required Once)
To keep the mod JAR lightweight (~370 KB), the AMD FidelityFX SDK v2.4.0 DLLs (`amd_fidelityfx_loader_vk.dll`, `amd_fidelityfx_upscaler_vk.dll`, `amd_fidelityfx_framegeneration_vk.dll`) are distributed separately in `dist/rdna4boost-ffx-runtime-windows-x64.zip`.

Extract the archive into **any one** of the following locations:
1. **Recommended (shared across all instances & launchers):**
   `%USERPROFILE%\.rdna4boost\runtime\windows-x64\`
2. **Per-instance portable:**
   `<Minecraft GameDir>\rdna4boost_runtime\windows-x64\` (or `<Minecraft GameDir>\rdna4boost_runtime\`)
3. **Custom path:**
   - Environment variable `RDNA4BOOST_RUNTIME_DIR=<folder>`
   - JVM property `-Drdna4boost.runtimeDir=<folder>`
   - Config file `config/rdna4boost.json` → `"ffxRuntimeDir": "<folder>"`

### 3. Supported Mod Combinations
Sodium and Iris are **optional** dependencies. All four combinations are supported:
1. NeoForge 21.1.x + RDNA4Boost
2. NeoForge 21.1.262+ + Sodium (`mc1.21.1-0.8.15-neoforge`) + RDNA4Boost
3. NeoForge 21.1.262+ + Sodium + Iris (`1.8.14-beta.1+1.21.1-neoforge`) + RDNA4Boost
4. NeoForge 21.1.262+ + Sodium + Iris + ShaderPack + RDNA4Boost

> Note: RDNA4Boost is client-only (`@Mod(value = "rdna4boost", dist = Dist.CLIENT)`) and does not need to be installed on servers. It is also safe if accidentally left in a dedicated server's `mods/` folder.

---

## Configuration & In-Game Controls

- **Config file:** `config/rdna4boost.json` (100% schema-compatible with existing Fabric `rdna4boost.json`).
- **Control Panel hotkey:** `F8` (rebindable under Controls → `RDNA4 Boost`).
- **Client-side commands (`/rdna4`):**
  - `/rdna4 status` — Show GPU, backend, FSR, FrameGen, Anti-Lag 2, and runtime status
  - `/rdna4 runtime` — Show resolved AMD FidelityFX SDK runtime path
  - `/rdna4 hud` — Toggle persistent HUD overlay
  - `/rdna4 fsr4 <off|nativeaa|uq|quality|balanced|perf|ultraperf>` — Set FSR quality mode
  - `/rdna4 model <auto|4.1.2|3.1.6|2.3.4>` — Switch FSR upscaler model live
  - `/rdna4 sharpness <0.0..1.0>` — Adjust RCAS sharpening
  - `/rdna4 fg <true|false>` — Toggle FSR Frame Generation (2x)
  - `/rdna4 antilag <true|false>` — Toggle AMD Anti-Lag 2
  - `/rdna4 shaderonly <true|false>` — Toggle auto-suspend when shaders are OFF
  - `/rdna4 jitter <true|false>` — Toggle subpixel camera jitter
  - `/rdna4 shaderopt <true|false>` — Toggle AMD RDNA4 GLSL shader optimizer
  - `/rdna4 rsmcap <2..64>` — Cap RSM loop samples in shader optimizer
  - `/rdna4 dump` — Export Iris/GPU pass profiler report

---

## Building from Source

Use the standalone PowerShell build script from the repository root:

```powershell
# Lightweight JAR (reuses prebuilt native/build/rdna4boost_native.dll + mv_compute.spv)
.\scripts\build-neoforge-1.21.1.ps1 -SkipNative

# Full rebuild including Native C++20 DLL, SPIR-V, and hardware native tests
.\scripts\build-neoforge-1.21.1.ps1 -InstallLocalRuntime -RunNativeTests

# Optional fat JAR bundling AMD FFX SDK DLLs
.\scripts\build-neoforge-1.21.1.ps1 -SkipNative -BundleFfx
```

The release JAR is written to:
- `dist/rdna4boost-0.5.0+mc1.21.1-neoforge.jar`

Development client run:
```powershell
cd neoforge\mc-1.21.1
.\gradlew.bat runClient
```
