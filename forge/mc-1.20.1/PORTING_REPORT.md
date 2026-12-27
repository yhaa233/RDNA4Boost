# RDNA4Boost 0.5.0 → Minecraft 1.20.1 Forge Porting Report

## 1. Environment & Locked Dependency Versions

| Item | Version / Value |
|---|---|
| Target Minecraft | `1.20.1` (`[1.20.1,1.20.2)`) |
| Target Forge | Gradle MDK `47.4.32` / Local production target `47.4.26` (`versionRange = "[47.2.0,)"`, `loaderVersion = "[47,)"`) |
| ForgeGradle Toolchain | `net.minecraftforge.gradle` `[7.0.29,8.0)` + `net.minecraftforge.renamer` `1.1.8+` + `net.minecraftforge.jarjar` `0.2.3` |
| Gradle Wrapper (isolated) | `9.9.4` under `forge/mc-1.20.1/gradle/wrapper/` (root Fabric wrapper untouched) |
| Offline Fallback Build | `scripts/build-forge-local.py` (uses local Forge 47.4.26 SRG libraries + FART; see `localbuild/README.md`) |
| JDK / Bytecode Target | JDK 17 (`C:\Program Files\Java\jdk-17`, classfile major `61`, `--release 17`) |
| Sponge Mixin | Runtime `0.8.5` (Forge 1.20.1) / Build AP `0.8.7:processor` |
| MixinExtras | `0.5.0` (`io.github.llamalad7:mixinextras-forge:0.5.0`, bundled via Forge Jar-in-Jar under `META-INF/jarjar/`) |
| Embeddium (optional) | `0.3.31+mc1.20.1` (`maven.modrinth:embeddium:0.3.31+mc1.20.1`) |
| Oculus (optional) | `1.20.1-1.8.0` (`maven.modrinth:oculus:1.20.1-1.8.0`, `modId = "oculus"`, `provides = ["iris"]`) |
| External FFX SDK Runtime | AMD FidelityFX SDK v2.4.0 (`%USERPROFILE%\.rdna4boost\runtime\windows-x64`) |

---

## 2. Source Code Reuse vs. Adaptation Inventory

### 2.1 Directly Reused (Unmodified Single Source of Truth)
1. **`../../common/src/main/java` (18 shared Java sources)** — compiled directly in the Forge module's `main` sourceSet with `--release 17` (Java 17 major `61`) without unpacking the Java 21 `common` JAR or downgrading other modules:
   - `com.rdna4boost.api.*`, `config.Rdna4Config`, `core.AmdBackendControllerCore`, `core.CameraReprojectionCore`, `core.DeferredDestroyQueue`, `nativebridge.NativeAmdBridge`, `profiler.IrisPassProfiler`, `shader.AmdRdna4ShaderOptimizer`.
2. **Prebuilt Native Engine & Shader Artifacts** (zero C++ changes; existing Fabric and NeoForge builds untouched):
   - `../../native/build/rdna4boost_native.dll` → `natives/windows-x64/rdna4boost_native.dll`
   - `../../native/build/mv_compute.spv` → `assets/rdna4boost/shaders/mv_compute.spv`
   - External AMD FidelityFX SDK runtime by default (`-BundleFfx` / `-PbundleFfx=true` supported optionally).
3. **Localization Files** (synced from `../../versions/mc-1.21.1/src/client/resources`):
   - `assets/rdna4boost/lang/en_us.json`
   - `assets/rdna4boost/lang/zh_cn.json`

### 2.2 Ported / Adapted for Forge 1.20.1 (`forge/mc-1.20.1/src/main/`)
- `java/com/rdna4boost/Rdna4BoostClient.java` — Native Forge `@Mod(Rdna4BoostClient.MOD_ID)` entry point with `DisplayTest` (`IGNORESERVERONLY`) and isolated `ClientBootstrap` guarded by `FMLEnvironment.dist == Dist.CLIENT`
- `java/com/rdna4boost/backend/AmdBackendController.java` — MC 1.20.1 OpenGL Interop adapters (Win32 HWND, framebuffer size, vsync, in-world state, Oculus shader bridge)
- `java/com/rdna4boost/backend/Rdna4MainTargetAccessor.java` — Interface for swapping `Minecraft.mainRenderTarget`
- `java/com/rdna4boost/backend/IrisStateBridge.java` — Forge `ModList` / `LoadingModList` detection checking both `"oculus"` and `"iris"` with isolated `OculusHelper`
- `java/com/rdna4boost/backend/Fsr4GlVkPipeline.java` — MC 1.20.1 GL↔Vulkan FSR 4.1.2 + FrameGen pipeline with Forge `RenderTarget` stencil sync (`isStencilEnabled()` / `enableStencil()`), `abortWorldRender()`, and `noHandDepth` support
- `java/com/rdna4boost/command/Rdna4Commands.java` — Full 13-subcommand `/rdna4` client command tree (`status`, `runtime`, `hud`, `antilag`, `fsr4`, `model`, `sharpness`, `fg`, `shaderonly`, `jitter`, `shaderopt`, `rsmcap`, `dump`) with tab-completion and persistence
- `java/com/rdna4boost/ui/Rdna4ControlScreen.java` — Adapted for MC 1.20.1 `Screen.renderBackground(GuiGraphics)` (1-arg signature), F8 rebindable toggle, live A/B switching
- `java/com/rdna4boost/ui/Rdna4HudOverlay.java` — Adapted from `DeltaTracker` to Forge `IGuiOverlay` `(ForgeGui, GuiGraphics, float partialTick, int screenWidth, int screenHeight)`
- `java/com/rdna4boost/mixin/client/Rdna4MixinPlugin.java` + **11 Mixins** (4 core MC/Forge + 7 Oculus mixins)
- `resources/META-INF/mods.toml`, `resources/pack.mcmeta` (`pack_format: 15`), `resources/rdna4boost.client.mixins.json` (`JAVA_17`, `refmap: "rdna4boost.refmap.json"`)
- `scripts/build-forge-1.20.1.ps1` (Gradle build wrapper) + `scripts/build-forge-local.py` (local SRG + FART fallback; see `localbuild/README.md`)

---

## 3. NeoForge 1.21.1 → Forge 1.20.1 API Replacement Matrix

| NeoForge 1.21.1 API | Forge 1.20.1 Replacement | Event Bus / Scope |
|---|---|---|
| `@Mod(value = MOD_ID, dist = Dist.CLIENT)` `(IEventBus, ModContainer)` | `@Mod(MOD_ID)` + `clientSideOnly=true` + `FMLEnvironment.dist == Dist.CLIENT` guard + `FMLJavaModLoadingContext.get().getModEventBus()` / `ModLoadingContext.get().getActiveContainer()` | Mod Construction (Client isolated) |
| `FMLPaths.GAMEDIR` / `CONFIGDIR` (`net.neoforged...`) | `net.minecraftforge.fml.loading.FMLPaths.GAMEDIR` / `CONFIGDIR` | Mod Construction |
| `ModList` / `LoadingModList` (`"iris"`) | `net.minecraftforge.fml.ModList` / `LoadingModList` checking `"oculus"` and `"iris"` | Runtime & Early Mixin Load |
| `RegisterKeyMappingsEvent` (`net.neoforged...`) | `net.minecraftforge.client.event.RegisterKeyMappingsEvent` | **Mod Event Bus** |
| `RegisterGuiLayersEvent.registerAboveAll(ResourceLocation, ...)` | `RegisterGuiOverlaysEvent.registerAboveAll("hud_overlay", IGuiOverlay)` | **Mod Event Bus** |
| `ClientTickEvent.Post` | `TickEvent.ClientTickEvent` (`if (event.phase != TickEvent.Phase.END) return;`) | **Forge Game Bus** (`MinecraftForge.EVENT_BUS`) |
| `RegisterClientCommandsEvent` (`net.neoforged...`) | `net.minecraftforge.client.event.RegisterClientCommandsEvent` | **Forge Game Bus** |
| `GameShuttingDownEvent` (`net.neoforged...`) | `net.minecraftforge.event.GameShuttingDownEvent` (fired at `Minecraft.stop()` before `running = false`) + `MixinMinecraft.destroy()` HEAD | **Forge Game Bus** + Mixin |
| `Screen.renderBackground(GuiGraphics, int, int, float)` | `Screen.renderBackground(GuiGraphics)` | MC 1.20.1 UI |
| `DeltaTracker` in HUD & `GameRenderer.renderLevel` | `float partialTick` (`IGuiOverlay`) / `(float, long, PoseStack)` (`GameRenderer.renderLevel`) | MC 1.20.1 Rendering |

---

## 4. Audit of All 11 Mixins (Bytecode-Verified against Forge 47.4.26 SRG & Oculus 1.8.0)

All mandatory injection checks (`defaultRequire: 1`) are preserved; no global `require = 0` relaxation is used.

| # | Mixin | Target Class | SRG / Oculus 1.8.0 Bytecode Verification & Adaptation |
|---|---|---|---|
| 1 | `MixinMinecraft` | `net.minecraft.client.Minecraft` | Mapped `mainRenderTarget` (`f_91042_`), `runTick` (`m_91383_(Z)V` `HEAD`/`RETURN`), `destroy` (`m_91393_()V` `HEAD` → `Rdna4BoostClient.shutdownOnce()`). |
| 2 | `MixinGameRenderer` | `net.minecraft.client.renderer.GameRenderer` | Mapped `renderLevel` (`m_109089_(FJLcom/mojang/blaze3d/vertex/PoseStack;)V`), `resize` (`m_109097_(II)V`). `@WrapOperation` on `LevelRenderer.renderLevel` (`m_109599_`, 8 params) and `ForgeHooksClient.dispatchRenderStage` (`remap = false`, 7 params, single `Matrix4f`). Passes defensive copy `new Matrix4f(poseStack.last().pose())` as world view-rotation to `CameraReprojectionCore`. |
| 3 | `MixinRenderSystem` | `com.mojang.blaze3d.systems.RenderSystem` | Verified `flipFrame(J)V` (unobfuscated in SRG) invokes `GLFW.glfwSwapBuffers(J)V` (`remap = false`). `@WrapOperation` intercepts swap when Vulkan FG presents and falls back cleanly on failure/standby. |
| 4 | `MixinRenderTarget` | `com.mojang.blaze3d.pipeline.RenderTarget` | Mapped `_bindWrite` (`m_83961_(Z)V`), `copyDepthFrom` (`m_83945_(RenderTarget)V`), `resize` (`m_83941_(IIZ)V`), and fields `f_83915_`..`f_83920_`. Marked Forge-added `isStencilEnabled()` / `enableStencil()` with `@Shadow(remap = false)`. Enhanced `copyDepthFrom` with stencil sync and `glCheckFramebufferStatus` completeness guard. |
| 5 | `MixinIrisRenderTargets` | `net.irisshaders.iris.targets.RenderTargets` (`remap = false`) | Bytecode-verified on Oculus 1.8.0: `currentDepthTexture`, `cachedDepthBufferVersion`, `fullClearRequired`, `resizeIfNeeded(IIIILnet/irisshaders/iris/gl/texture/DepthBufferFormat;Lnet/irisshaders/iris/shaderpack/properties/PackDirectives;)Z`. |
| 6 | `MixinViewportUniforms` | `net.irisshaders.iris.uniforms.ViewportUniforms` (`remap = false`) | Bytecode-verified on Oculus 1.8.0: `addViewportUniforms(UniformHolder)V` `TAIL` registers `rdna4FsrGradScale`. |
| 7 | `MixinIrisRenderingPipeline` | `net.irisshaders.iris.pipeline.IrisRenderingPipeline` (`remap = false`) | Bytecode-verified on Oculus 1.8.0: `renderTargets` field, `beginLevelRendering`, `renderShadows(LevelRendererAccessor, Camera)`, `beginTranslucents`, `finalizeLevelRendering` (captures `getDepthTextureNoHand()`). Removed `<init>` injection because Forge's Sponge Mixin 0.8.5 rejects `<init>` `HEAD` and `<init>` `INVOKE` injections (migrated to `MixinShaderPrinter`). |
| 8 | `MixinShaderPrinter` *(New for Forge Mixin 0.8.5)* | `net.irisshaders.iris.pipeline.transform.ShaderPrinter` (`remap = false`) | Injects at `resetPrintState()V` `HEAD` — called at the start of `IrisRenderingPipeline.<init>` strictly before any shader compilation, cleanly resetting `AmdRdna4ShaderOptimizer` counters without triggering Sponge Mixin 0.8.5 constructor restrictions. |
| 9 | `MixinCompositeRenderer` | `net.irisshaders.iris.pipeline.CompositeRenderer` (`remap = false`) | **Adapted for Oculus 1.8.0:** Oculus exposes `TextureStage textureStage` (`BEGIN`, `PREPARE`, `DEFERRED`, `COMPOSITE_AND_FINAL`) instead of Iris 1.8.14's `CompositePass`, and does not call `GLDebug.pushGroup/popGroup` in `renderAll()`. Profiles each composite stage cleanly via `renderAll()` `HEAD`/`RETURN`. |
| 10 | `MixinFinalPassRenderer` | `net.irisshaders.iris.pipeline.FinalPassRenderer` (`remap = false`) | Bytecode-verified on Oculus 1.8.0: `renderFinalPass()V` `HEAD`/`RETURN` → `GPU:FINAL`. |
| 11 | `MixinTransformPatcher` | `net.irisshaders.iris.pipeline.transform.TransformPatcher` (`remap = false`) | **Adapted for Oculus 1.8.0 + Embeddium 0.3.31:** Oculus `patchSodium` takes **9 parameters** (adds `ShaderAttributeInputs inputs` before `textureMap`), called by `SodiumTerrainPipeline.patchShaders`. Preserves terrain GS elimination (`@WrapOperation` on `transform`), GBuffer Mip LOD gradient scaling (`patchSodium`, `patchVanilla`), Composite optimization (`patchComposite`), and Compute optimization (`patchCompute`). |

---

## 5. Forge 1.20.1 `AFTER_LEVEL` World Rendering & Matrix Isolation Design

In Forge 1.20.1 (`GameRenderer.java.patch`), `GameRenderer.renderLevel(float partialTick, long finishNanoTime, PoseStack poseStack)` executes:
1. Local `PoseStack posestack` holds the projection matrix; `Matrix4f matrix4f = posestack.last().pose()`.
2. Method parameter `PoseStack poseStack` (`p_109092_`) receives camera roll/pitch/yaw rotation only (no world translation).
3. `levelRenderer.renderLevel(p_109092_, partialTick, finishNanoTime, flag, camera, this, lightTexture, matrix4f)`.
4. `ForgeHooksClient.dispatchRenderStage(RenderLevelStageEvent.Stage.AFTER_LEVEL, levelRenderer, posestack, matrix4f, ticks, camera, frustum)`.
5. `if (this.renderHand) { RenderSystem.clear(256, ON_OSX); this.renderItemInHand(p_109092_, camera, partialTick); }`.

Our `MixinGameRenderer` implementation:
- Captures `new Matrix4f(poseStack.last().pose())` from `LevelRenderer.renderLevel`'s `poseStack` parameter (never confusing it with the local `posestack` passed to `dispatchRenderStage`, and never mutating caller-owned view matrices).
- Keeps `lowResWorldTarget` (with synced Forge stencil buffer, intact world depth, low-res viewport, and jittered `matrix4f`) bound across both `LevelRenderer.renderLevel` and `ForgeHooksClient.dispatchRenderStage(AFTER_LEVEL)`.
- Immediately after `AFTER_LEVEL` (in `finally`, strictly before `RenderSystem.clear(256)` and `renderItemInHand`), restores `nativeMain`, unjitters `matrix4f`, runs FSR 4 upscale + FG prepare (passing Oculus `noHandDepth` when active), restores unjittered projection via `resetProjectionMatrix(projMat)`, and rebinds `nativeMain.bindWrite(true)`.
- Guarantees single settlement per frame via `rdna4boost$worldFrameOpen`, restores state and resets history on exceptions without swallowing them, and includes a `renderLevel` `RETURN` safety net.

---

## 6. Build & Artifact Verification Summary

### 6.1 Production JAR Audit (`dist/rdna4boost-0.5.0+mc1.20.1-forge.jar`)
Built via local Forge 47.4.26 SRG + FART toolchain (`scripts/build-forge-local.py`; see `localbuild/README.md`) and audited read-only:

| Verification Check | Result |
|---|---|
| Release JAR Path | `E:\work\fps\dist\rdna4boost-0.5.0+mc1.20.1-forge.jar` |
| JAR Size | `1,004,356` bytes (`980.8 KB`, lightweight — external FFX runtime not bundled; includes Jar-in-Jar `mixinextras-forge-0.5.0.jar`) |
| SHA256 | `9d1d79a379476081843dcd930b6a1a9926fd70d029ae40b2c70dcdba582aec34` |
| Total ZIP Entries / Duplicates | `84` entries / `0` duplicates |
| Bytecode Version across all 52 `.class` files | **100% Major `61` (Java 17)** |
| `META-INF/MANIFEST.MF` | Contains `MixinConfigs: rdna4boost.client.mixins.json` |
| `META-INF/mods.toml` & `pack.mcmeta` | Present (`clientSideOnly=true`, `pack_format: 15`) |
| `rdna4boost.client.mixins.json` & `rdna4boost.refmap.json` | Present; all 11 Mixins declared; refmap contains verified `searge` mappings for `MixinMinecraft`, `MixinGameRenderer`, `MixinRenderTarget`, `MixinRenderSystem` |
| Bundled MixinExtras Jar-in-Jar | `META-INF/jarjar/mixinextras-forge-0.5.0.jar` + `META-INF/jarjar/metadata.json` |
| Bundled Native & Shader Assets | `natives/windows-x64/rdna4boost_native.dll` + `assets/rdna4boost/shaders/mv_compute.spv` |
| Localization | `assets/rdna4boost/lang/en_us.json` + `zh_cn.json` |
| Legacy Fabric / NeoForge References | **0** (none present) |

### 6.2 Gradle Build Status & Network Notes
- `forge/mc-1.20.1/build.gradle`, `settings.gradle`, `gradle.properties`, `gradle/wrapper/` (switched to locally cached Gradle `9.9.4`), and `scripts/build-forge-1.20.1.ps1` are configured for ForgeGradle 7 (`47.4.32`) + Renamer + JarJar with Java 17 (`--release 17`).
- Mavenizer stalled during dependency downloads. The online build path remains unverified.
- The [local build](localbuild/README.md) produced the tested release using the installed Forge 47.4.26 libraries.

---

## 7. Test Matrix & Handoff Status

See the [runtime test report](QA.md) for the scope, results and limitations.

| Area | Status | Notes |
|---|---|---|
| Forge 1.20.1 Source Port (Client, UI, HUD, Commands, Pipeline, 11 Mixins) | **PASS** | Complete, zero stubs/TODOs, Java 17 compatible |
| Production SRG JAR Packaging & Bytecode/Refmap/JarJar Audit | **PASS** | Verified in `dist/rdna4boost-0.5.0+mc1.20.1-forge.jar` (52 classes major 61, 0 duplicates, refmap & MixinExtras JarJar intact) |
| Standard Online ForgeGradle 7 Clean Build (`scripts/build-forge-1.20.1.ps1`) | **NOT COMPLETED (Network)** | Halted while Mavenizer downloaded `1.20.1/server.jar`; local fallback (`scripts/build-forge-local.py` / `localbuild/README.md`) used for production JAR |
| Runtime checks on Forge 47.4.26 | **PASS** | Six isolated test runs completed with clean shutdown. [QA.md](QA.md) covers the client, Embeddium, Oculus, two shader packs and interactive display checks. |
