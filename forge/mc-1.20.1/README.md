# RDNA4Boost 0.5.0 — Minecraft 1.20.1 Forge

The Windows x64 client release was built with JDK 17 and local Forge 47.4.26 libraries. It compiles the shared Java sources to Java 17 and includes the native engine and motion vector shader. See [build instructions](localbuild/README.md) and [runtime tests](QA.md). The separate ForgeGradle 7 configuration targets 47.4.32 and has not completed a clean build.

---

## Dependencies and Build Targets

| Component | Version |
|---|---|
| Minecraft | `1.20.1` (`[1.20.1,1.20.2)`) |
| Minecraft Forge | Gradle MDK `47.4.32` / Local production target `47.4.26` (`versionRange="[47.2.0,)"`) |
| ForgeGradle | `[7.0.29,8.0)` (`net.minecraftforge.gradle`) |
| Forge Renamer (SRG & Refmap) | `1.1.8+` (`net.minecraftforge.renamer`) |
| Forge Jar-in-Jar | `0.2.3` (`net.minecraftforge.jarjar`) |
| Gradle Wrapper (isolated) | `9.9.4` (isolated under `forge/mc-1.20.1/gradle/wrapper/`, root wrapper untouched) |
| Java / Bytecode | JDK 17 (classfile major `61`, `--release 17`) |
| Sponge Mixin (Forge 1.20.1 runtime) | `0.8.5` (AP `0.8.7:processor` at Gradle build time) |
| MixinExtras (bundled via Jar-in-Jar) | `0.5.0` (`io.github.llamalad7:mixinextras-forge:0.5.0`) |
| Embeddium (optional) | `0.3.31+mc1.20.1` (`maven.modrinth:embeddium:0.3.31+mc1.20.1`) |
| Oculus (optional) | `1.20.1-1.8.0` (`maven.modrinth:oculus:1.20.1-1.8.0`) |

---

## Installation (Forge 1.20.1 Client, Windows x64)

### 1. Install the Mod JAR
Copy the release JAR into your Forge 1.20.1 client `mods/` folder:
- `dist/rdna4boost-0.5.0+mc1.20.1-forge.jar`

`MixinExtras` (`mixinextras-forge-0.5.0.jar`) is bundled via Forge Jar-in-Jar (`META-INF/jarjar/`), so no extra dependency mod is required even in a pure Forge installation.

### 2. Install the External AMD FidelityFX SDK Runtime (Required Once)
To keep the mod JAR lightweight, the AMD FidelityFX SDK v2.4.0 DLLs (`amd_fidelityfx_loader_vk.dll`, `amd_fidelityfx_upscaler_vk.dll`, `amd_fidelityfx_framegeneration_vk.dll`) are distributed separately in `dist/rdna4boost-ffx-runtime-windows-x64.zip`.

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
Embeddium and Oculus are **optional** dependencies. All four combinations are supported:
1. Forge 47.2.0+ (verified on `47.4.26`) + RDNA4Boost
2. Forge + Embeddium (`0.3.31+mc1.20.1`) + RDNA4Boost
3. Forge + Embeddium + Oculus (`1.8.0`, shaders OFF) + RDNA4Boost
4. Forge + Embeddium + Oculus (`1.8.0`, shaders ON, e.g. ComplementaryReimagined / iterationT 3.2.0) + RDNA4Boost

> Note: RDNA4Boost is client-only (`clientSideOnly=true` and `displayTest="IGNORE_ALL_VERSION"` in `META-INF/mods.toml`, plus runtime `FMLEnvironment.dist == Dist.CLIENT` guard) and does not need to be installed on servers. OptiFine is out of scope.

---

## Configuration & In-Game Controls

- **Config file:** `config/rdna4boost.json` (100% schema-compatible with Fabric and NeoForge editions).
- **Control Panel hotkey:** `F8` (rebindable under Controls → `RDNA4 Boost`).
- **Auto-suspend note:** `onlyWhenShadersActive` defaults to `true`, so without an active shaderpack the pipeline automatically enters zero-overhead standby. Run `/rdna4 shaderonly false` (or toggle in the `F8` panel) to enable FSR 4 / FrameGen without shaders.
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
  - `/rdna4 dump` — Export Oculus/GPU pass profiler report

---

## Building from Source

### Standard Gradle Build (ForgeGradle 7 + Renamer + JarJar, JDK 17)
Use the standalone PowerShell build script from the repository root:

```powershell
# Lightweight production JAR (reuses prebuilt native/build/rdna4boost_native.dll + mv_compute.spv)
.\scripts\build-forge-1.20.1.ps1 -SkipNative

# Full rebuild including Native C++20 DLL, SPIR-V, and hardware native tests
.\scripts\build-forge-1.20.1.ps1 -InstallLocalRuntime -RunNativeTests

# Optional fat JAR bundling AMD FFX SDK DLLs
.\scripts\build-forge-1.20.1.ps1 -SkipNative -BundleFfx
```

Development client run (optional Embeddium/Oculus flags):
```powershell
cd forge\mc-1.20.1
.\gradlew.bat runClient
.\gradlew.bat runClient -PwithEmbeddium=true -PwithOculus=true
```

### Offline / Local-Library Fallback Build
In network-restricted environments where Mojang CDN downloads stall inside ForgeGradle Mavenizer, use the local Forge SRG + FART fallback build (`scripts/build-forge-local.py`). See **`localbuild/README.md`** for full instructions and reproducible commands.

### Verification & Porting Details
- Architecture, API mapping, 11-Mixin audit, and build status: [PORTING_REPORT.md](PORTING_REPORT.md)
- Independent production hardware & shader test records: see [QA.md](QA.md)
