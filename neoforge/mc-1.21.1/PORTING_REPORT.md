# RDNA4Boost 0.5.0 → Minecraft 1.21.1 NeoForge Porting Report

## 1. Environment & Locked Dependency Versions

| Item | Version / Value |
|---|---|
| Target Minecraft | `1.21.1` |
| NeoForge | `21.1.268` (official Mojang mappings; satisfies Sodium 0.8.15 `[21.1.262,)`) |
| ModDevGradle | `2.0.151` (`net.neoforged.moddev`) |
| Gradle Wrapper | `8.14.3` (isolated under `neoforge/mc-1.21.1/gradle/wrapper/`, root Fabric Gradle `9.9.4` untouched) |
| JDK | JDK 21 (`F:\Java21`, bytecode target major `65` / `--release 21`) |
| Sponge Mixin (NeoForge runtime) | `0.16.4+mixin.0.8.7` |
| MixinExtras (NeoForge runtime) | `0.5.5` (`io.github.llamalad7:mixinextras-neoforge`, not re-bundled) |
| Sodium (optional compile & test) | `mc1.21.1-0.8.15-neoforge` (`maven.modrinth:sodium:mc1.21.1-0.8.15-neoforge`) |
| Iris (optional compile & test) | `1.8.14-beta.1+1.21.1-neoforge` (`maven.modrinth:iris:1.8.14-beta.1+1.21.1-neoforge`) |
| Test Hardware | AMD Ryzen 9 9950X, AMD Radeon RX 9070 XT (OpenGL 4.6.0 / Driver 32.0.32031.5009), Windows x64 |
| External FFX SDK Runtime | AMD FidelityFX SDK v2.4.0 (`C:\Users\Administrator\.rdna4boost\runtime\windows-x64`) |

---

## 2. Source Code Reuse vs. Adaptation Inventory

### 2.1 Directly Reused (Unmodified Single Source of Truth)
1. **`../../common` module** (via `includeBuild '../../common'`):
   - All `com.rdna4boost.api.*`, `config.Rdna4Config`, `core.AmdBackendControllerCore`, `core.CameraReprojectionCore`, `core.DeferredDestroyQueue`, `nativebridge.NativeAmdBridge`, `profiler.IrisPassProfiler`, `shader.AmdRdna4ShaderOptimizer`.
   - Bundled native resources: `natives/windows-x64/rdna4boost_native.dll` and `assets/rdna4boost/shaders/mv_compute.spv`.
   - Zero changes made to `common/` or `native/`.
2. **Loader-independent MC 1.21.1 client files** (synced directly at build time from `../../versions/mc-1.21.1/src/client/` via Gradle `syncSharedJava` / `syncSharedResources`):
   - `com/rdna4boost/backend/AmdBackendController.java`
   - `com/rdna4boost/backend/Rdna4MainTargetAccessor.java`
   - `com/rdna4boost/ui/Rdna4ControlScreen.java`
   - `com/rdna4boost/ui/Rdna4HudOverlay.java`
   - `assets/rdna4boost/lang/en_us.json`
   - `assets/rdna4boost/lang/zh_cn.json`

### 2.2 Ported / Adapted for NeoForge (`neoforge/mc-1.21.1/src/main/`)
- `java/com/rdna4boost/Rdna4BoostClient.java` — Native NeoForge `@Mod(value = MOD_ID, dist = Dist.CLIENT)` entry point
- `java/com/rdna4boost/command/Rdna4Commands.java` — Native NeoForge client commands (`CommandSourceStack` / `Commands`)
- `java/com/rdna4boost/backend/IrisStateBridge.java` — NeoForge `ModList` / `LoadingModList` detection with isolated `IrisHelper`
- `java/com/rdna4boost/backend/Fsr4GlVkPipeline.java` — Added NeoForge `RenderTarget` stencil synchronization (`isStencilEnabled()` / `enableStencil()`), `isActiveThisFrame()`, and `abortWorldRender()` exception recovery
- `java/com/rdna4boost/mixin/client/Rdna4MixinPlugin.java` — Early `LoadingModList.get().getModFileById("iris") != null` check
- `java/com/rdna4boost/mixin/client/MixinMinecraft.java` — Added `destroy()` HEAD idempotent shutdown guard
- `java/com/rdna4boost/mixin/client/MixinGameRenderer.java` — Redesigned for NeoForge `RenderLevelStageEvent.Stage.AFTER_LEVEL`
- `java/com/rdna4boost/mixin/client/MixinRenderTarget.java` — Enhanced `copyDepthFrom()` with NeoForge stencil buffer awareness
- `java/com/rdna4boost/mixin/client/MixinRenderSystem.java` & 6 Iris Mixins — Verified against NeoForge 21.1.268 & Iris 1.8.14-beta.1 bytecode
- `resources/META-INF/neoforge.mods.toml`, `resources/rdna4boost.client.mixins.json`, `resources/pack.mcmeta`
- `scripts/build-neoforge-1.21.1.ps1` (and optional `-IncludeNeoForge` switch in `scripts/build-all.ps1`)

---

## 3. Fabric API → NeoForge 21.1.x Replacement Matrix

| Fabric 1.21.1 API | NeoForge 21.1.x Replacement | Event Bus / Stage |
|---|---|---|
| `ClientModInitializer.onInitializeClient()` | `@Mod(value = Rdna4BoostClient.MOD_ID, dist = Dist.CLIENT)` constructor `(IEventBus, ModContainer)` | Mod Construction (Client only) |
| `FabricLoader.getInstance().getModContainer(MOD_ID)` | `modContainer.getModInfo().getVersion().toString()` | Mod Construction |
| `FabricLoader.getInstance().getGameDir()` | `FMLPaths.GAMEDIR.get()` | Mod Construction |
| `FabricLoader.getInstance().getConfigDir()` | `FMLPaths.CONFIGDIR.get()` | Mod Construction |
| `FabricLoader.getInstance().isModLoaded("iris")` (runtime) | `ModList.get().isLoaded("iris")` (with `LoadingModList` fallback) | Runtime (`IrisStateBridge`) |
| `FabricLoader.getInstance().isModLoaded("iris")` (Mixin plugin) | `LoadingModList.get().getModFileById("iris") != null` | Early Mixin Load (`Rdna4MixinPlugin`) |
| `KeyBindingHelper.registerKeyBinding(...)` | `RegisterKeyMappingsEvent.register(...)` | **Mod Event Bus** (`modEventBus`) |
| `HudRenderCallback.EVENT` | `RegisterGuiLayersEvent.registerAboveAll(id, Rdna4HudOverlay::render)` | **Mod Event Bus** (`modEventBus`) |
| `ClientTickEvents.END_CLIENT_TICK` | `ClientTickEvent.Post` | **NeoForge Game Bus** (`NeoForge.EVENT_BUS`) |
| `ClientCommandRegistrationCallback.EVENT` + `ClientCommandManager` + `FabricClientCommandSource` | `RegisterClientCommandsEvent` + `Commands` + `CommandSourceStack` (`sendSuccess` / `sendFailure`) | **NeoForge Game Bus** (`NeoForge.EVENT_BUS`) |
| `ClientLifecycleEvents.CLIENT_STOPPING` | `GameShuttingDownEvent` (render-thread guarded) + `MixinMinecraft` `destroy()` HEAD fallback | **NeoForge Game Bus** + Mixin |

---

## 4. Audit of All 10 Mixins (Bytecode-Verified)

| # | Mixin | Target Class | Status & NeoForge Adaptations |
|---|---|---|---|
| 1 | `MixinMinecraft` | `net.minecraft.client.Minecraft` | Verified `mainRenderTarget` (`@Mutable @Final`), `runTick` (`HEAD`/`RETURN`). Added `@Inject(method = "destroy", at = @At("HEAD"))` calling `Rdna4BoostClient.shutdownOnce()`. |
| 2 | `MixinGameRenderer` | `net.minecraft.client.renderer.GameRenderer` | Adapted for NeoForge `AFTER_LEVEL` (Section 5). `@WrapOperation` on both `LevelRenderer.renderLevel` and `ClientHooks.dispatchRenderStage`, plus `renderLevel` `RETURN` safety net and `resize` `TAIL`. |
| 3 | `MixinRenderSystem` | `com.mojang.blaze3d.systems.RenderSystem` | Verified `flipFrame(J)V` invokes `GLFW.glfwSwapBuffers(J)V` identically on NeoForge 21.1.268. `@WrapOperation` preserved verbatim. |
| 4 | `MixinRenderTarget` | `com.mojang.blaze3d.pipeline.RenderTarget` | Verified `_bindWrite(Z)V`, `copyDepthFrom`, and NeoForge's injected `isStencilEnabled()` / `enableStencil()`. Enhanced `copyDepthFrom` to synchronize stencil mode and blit `GL_DEPTH_BUFFER_BIT \| GL_STENCIL_BUFFER_BIT` safely without `GL_INVALID_OPERATION`. |
| 5 | `MixinIrisRenderTargets` | `net.irisshaders.iris.targets.RenderTargets` (`remap = false`) | Bytecode-verified fields (`currentDepthTexture`, `cachedDepthBufferVersion`, `fullClearRequired`) and `resizeIfNeeded` descriptor on Iris `1.8.14-beta.1+1.21.1-neoforge`. |
| 6 | `MixinViewportUniforms` | `net.irisshaders.iris.uniforms.ViewportUniforms` (`remap = false`) | Bytecode-verified `addViewportUniforms(UniformHolder)V`. Registers `rdna4FsrGradScale`. |
| 7 | `MixinIrisRenderingPipeline` | `net.irisshaders.iris.pipeline.IrisRenderingPipeline` (`remap = false`) | Bytecode-verified `<init>` `HEAD` (supported natively by NeoForge's `sponge-mixin:0.16.4+mixin.0.8.7`), `beginLevelRendering`, `renderShadows` (`require = 0`), `beginTranslucents` (`require = 0`), `finalizeLevelRendering` (`HEAD`/`RETURN`), and `renderTargets` shadow field. |
| 8 | `MixinCompositeRenderer` | `net.irisshaders.iris.pipeline.CompositeRenderer` (`remap = false`) | Bytecode-verified `compositePass` field, `renderAll()V`, and `GLDebug.pushGroup(ILjava/lang/String;)V` / `GLDebug.popGroup()V` call sites. |
| 9 | `MixinFinalPassRenderer` | `net.irisshaders.iris.pipeline.FinalPassRenderer` (`remap = false`) | Bytecode-verified `renderFinalPass()V` `HEAD` and `RETURN`. |
| 10 | `MixinTransformPatcher` | `net.irisshaders.iris.pipeline.transform.TransformPatcher` (`remap = false`) | Bytecode-verified `transform`, `patchSodium`, `patchVanilla`, `patchComposite`, and `patchCompute` exact descriptors. |

---

## 5. NeoForge `AFTER_LEVEL` World Rendering & Stencil Design

In NeoForge 1.21.1 (`GameRenderer.java.patch`), `GameRenderer.renderLevel` executes:
1. `this.minecraft.levelRenderer.renderLevel(..., frustumMatrix, projectionMatrix)`
2. `ClientHooks.dispatchRenderStage(RenderLevelStageEvent.Stage.AFTER_LEVEL, this.minecraft.levelRenderer, null, frustumMatrix, projectionMatrix, ...)`
3. `if (this.renderHand) { RenderSystem.clear(256, ON_OSX); this.renderItemInHand(...); }`
4. (If Iris is active) `iris$runColorSpace` (`finalizeGameRendering()`) at `renderLevel` `TAIL`.

### Chosen Solution (Plan A: Unified World + `AFTER_LEVEL` Scope)
- **Before `LevelRenderer.renderLevel`:** `MixinGameRenderer` allocates/syncs `lowResWorldTarget` (including NeoForge `enableStencil()` if `nativeMain.isStencilEnabled()`), swaps `minecraft.mainRenderTarget = lowResWorldTarget`, binds `lowResWorldTarget.bindWrite(true)`, and applies Halton jitter to `projectionMatrix` (`resetProjectionMatrix`).
- **During `AFTER_LEVEL` (`ClientHooks.dispatchRenderStage`):** `lowResWorldTarget` remains bound as `mainRenderTarget` with its intact low-res world depth buffer, matching stencil buffer, low-res viewport, and jittered projection matrix. Third-party mods rendering 3D world-space overlays in `AFTER_LEVEL` depth-test accurately against world geometry (no wall-bleeding/occlusion bugs, no jitter swim) and their output is upscaled with the world by FSR 4.
- **Immediately after `AFTER_LEVEL` (in `finally`, before `RenderSystem.clear(256)` and `renderItemInHand`):**
  1. Restore `minecraft.mainRenderTarget = nativeMain`.
  2. Unjitter `projectionMatrix` and execute `Fsr4GlVkPipeline.endWorldRenderAndUpscale(nativeMain, projMat)` (MV compute + FSR 4 upscale + FG prepare using `lowResWorldTarget` depth and Iris `noHandDepth` when available).
  3. Restore unjittered projection via `resetProjectionMatrix(projMat)` and native FBO/viewport via `nativeMain.bindWrite(true)`.
- **Exception & fallback safety:**
  - If `LevelRenderer.renderLevel` throws before `AFTER_LEVEL`, `catch` calls `rdna4boost$abortWorldFrame()` to restore `nativeMain`, unjitter `projectionMatrix`, reset history, and rethrow.
  - If `AFTER_LEVEL` throws, `finally` still restores `nativeMain`, projection, and viewport.
  - An `@Inject(method = "renderLevel", at = @At("RETURN"))` guard closes the frame if an external mod ever skipped `dispatchRenderStage`.
- **Zero extra per-frame CPU/GPU sync:** No `glFinish()`, `vkDeviceWaitIdle()`, or depth readbacks added.

---

## 6. Native & Frame Generation Lifecycle Handling

- In NeoForge 1.21.1 (`Minecraft.java.patch`), `Minecraft.stop()` posts `GameShuttingDownEvent` on `NeoForge.EVENT_BUS` immediately before setting `this.running = false` — matching Fabric's `CLIENT_STOPPING` timing while the OpenGL context is still active (and before `Minecraft.destroy()` / `window.close()`).
- `Rdna4BoostClient.onGameShuttingDown` checks `RenderSystem.isOnRenderThread()`: if on the render thread it calls `shutdownOnce()` directly; otherwise it schedules `RenderSystem.recordRenderCall(Rdna4BoostClient::shutdownOnce)`.
- `MixinMinecraft` additionally injects at `Minecraft.destroy()` `HEAD` calling `Rdna4BoostClient.shutdownOnce()`, guaranteeing render-thread teardown of `lowResWorldTarget` and `rdna4_shutdown()` (child-HWND Vulkan FG swapchain + GL-VK interop resources) before `Minecraft.close()` destroys the OpenGL context, even on abnormal exits.
- `AtomicBoolean SHUTDOWN_EXECUTED` prevents any double-shutdown or double-free.
- Existing `native/src/*` and `rdna4boost_native.dll` required **zero C++ changes**, preserving 100% compatibility with all existing Fabric versions.

---

## 7. Build & JAR Verification Results

Executed:
```powershell
.\scripts\build-neoforge-1.21.1.ps1 -SkipNative
```

| Verification Check | Result |
|---|---|
| `common` build (`clean build`) | **PASS** |
| `neoforge/mc-1.21.1` build (`clean compileJava processResources build`) | **PASS** |
| Release JAR path | `E:\work\fps\dist\rdna4boost-0.5.0+mc1.21.1-neoforge.jar` |
| JAR size | `378,854` bytes (`370.0 KB`, lightweight — external FFX runtime not bundled) |
| SHA256 | `75219c8d1122e0195d96e1cf9d491d0fcf09e79489dbdb62a02116c592ba8a11` |
| Total ZIP entries / Duplicates | `78` entries / `0` duplicates |
| Bytecode version across all 50 `.class` files | 100% Major `65` (Java 21) |
| `META-INF/neoforge.mods.toml` | Present & properly expanded |
| `rdna4boost.client.mixins.json` & all 10 Mixins + `Rdna4MixinPlugin` | Present |
| `common` core classes + `rdna4boost_native.dll` + `mv_compute.spv` | Present |
| `en_us.json` & `zh_cn.json` | Present |
| `fabric.mod.json` / `net/fabricmc` references | **0** (none present) |
| Bundled Minecraft / NeoForge / Sodium / Iris / MixinExtras | **None** |
| Existing Fabric `dist/rdna4boost-0.5.0+mc1.21.1.jar` | Untouched (`379,984` bytes, SHA256 `cd7fa117...`) |

---

## 8. Runtime Test Results (AMD Radeon RX 9070 XT)

All client tests were launched via NeoForge ModDevGradle `runClient` and terminated via graceful `WM_CLOSE` (`CloseMainWindow`) with full `latest.log`, `debug.log`, `stderr`, and `crash-reports/` inspection:

| Test Case | Mod Stack | Outcome | Key Verified Evidence |
|---|---|---|---|
| **Test A** | NeoForge `21.1.268` + RDNA4Boost | **PASS** | 4 core Mixins applied, 6 Iris Mixins cleanly skipped by `Rdna4MixinPlugin`, JNI native + `mv_compute.spv` + FFX runtime loaded (`FSR=[4.1.2, 3.1.6, 2.3.4]`, `FG=[4.0.2, 3.1.6]`, `AntiLag2=true`), `config/rdna4boost.json` written, clean `Stopping!`, 0 crashes/errors. |
| **Test B** | NeoForge `21.1.268` + Sodium `0.8.15` + RDNA4Boost | **PASS** | Sodium + RDNA4Boost loaded together, GL↔Vulkan interop ready on RX 9070 XT, 0 Mixin errors, clean shutdown, 0 crashes. |
| **Test C** | NeoForge `21.1.268` + Sodium `0.8.15` + Iris `1.8.14-beta.1` + RDNA4Boost | **PASS** | All 3 mods loaded together, 0 RDNA4Boost Mixin errors, GL↔Vulkan interop ready, clean shutdown, 0 crashes. |
| **Test D (Live 3D World)** | NeoForge `21.1.268` + Sodium `0.8.15` + Iris `1.8.14-beta.1` + ShaderPack (`RDNA4TestPack`) + RDNA4Boost (`--quickPlaySingleplayer`) | **PASS** | Entered singleplayer world with OpenGL 4.3 Debug Context active; Iris created `IrisRenderingPipeline` for `RDNA4TestPack` (exercising all 6 Iris Mixins); `Pipeline ACTIVE (backend=OPENGL_INTEROP, fsr=Quality (1.5x), fg=true)`; `Allocated FSR 4 WorldTarget 569x320 -> 854x480`; `GL<->Vulkan FSR 4 Pipeline is LIVE`; `Child-HWND Vulkan FSR 4.0.2 FG Swapchain ACTIVE (854x480, fmt=37, imgs=3)`; world saved and shut down cleanly with 0 OpenGL/Vulkan/Mixin errors and 0 crashes. |
| **Dedicated Server Safety** | NeoForge `21.1.268` Dedicated Server + RDNA4Boost | **PASS** | Server started (`Done (0.554s)!`) with client-only `@Mod` safely ignored and 0 errors. |

---

## 9. Unverified Interactive Items & Known Compatibility Notes

### 9.1 Items Not Yet Manually Exercised via Interactive GUI Input
The automated runs above verified startup, world entry, live FSR 4 + FG + Iris shader pipeline execution, config file creation, and graceful shutdown. The following interactive runtime behaviors were **not** manually exercised via interactive mouse/keyboard input in this headless-scripted pass and should be spot-checked interactively by a user:
- Opening/closing the `F8` Control Panel (`Rdna4ControlScreen`) and clicking every UI button (mode switches, model switches, sharpness +/-, FG/Anti-Lag/Jitter/Auto-Suspend toggles)
- Executing each `/rdna4 ...` chat command and tab-completion in-game
- Live HUD rendering legibility (`Rdna4HudOverlay`) with F3 / chat / screen overlays
- Live interactive shaderpack reload (`R` key) and toggling shaders ON/OFF mid-world
- Interactive window resizing, fullscreen (`F11`) toggle, window minimize/restore cycle, and exiting/re-entering a world in one session
- Third-party NeoForge mod using `RenderLevelStageEvent.Stage.AFTER_LEVEL` + `enableStencil()` simultaneously (verified by code/bytecode analysis, not tested with an external mod such as Create)
- Launching the standalone production JAR (`dist/rdna4boost-0.5.0+mc1.21.1-neoforge.jar`) inside an external third-party launcher (Prism/MultiMC/official NeoForge installer) — dev-environment `runClient` uses `additionalRuntimeClasspath` for `common`, whereas the production JAR embeds `common` directly inside the single mod JAR (verified structurally via ZIP/bytecode inspection).

### 9.2 Known Upstream Packaging Notes
- **Sodium `mc1.21.1-0.8.15-neoforge`** requires NeoForge `>= 21.1.262` (`versionRange = "[21.1.262,)"`) and marks Iris `< 1.8.13` incompatible. Accordingly, this port locks NeoForge to `21.1.268` (latest stable 21.1.x).
- **Iris `1.8.14-beta.1+1.21.1-neoforge`** declares `versionRange = "[1.21,1.21.1)"` for `minecraft` in its `META-INF/neoforge.mods.toml`, yet loads cleanly under NeoForge `21.1.268` for Minecraft `1.21.1` (verified in Tests C and D). If a future NeoForge launcher/modpack validator enforces strict exclusive upper bounds on Iris's manifest, users should update Iris when a newer NeoForge 1.21.1 Iris release fixes that range.
- **No remaining unfinished porting work:** All core FSR 4.1.2/3.1.6/2.3.4, Frame Generation, Anti-Lag 2, Iris Shader Optimizer, Iris Pass Profiler, UI, HUD, and `/rdna4` commands are completely ported and compiled with zero stubs or TODOs.
