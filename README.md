# RDNA4Boost (v0.5.0)

面向 **AMD RDNA 4**（及兼容 AMD Radeon GPU）的 Minecraft 客户端高性能图形加速模组（Windows x64）。  
基于统一的 **Java 17 / 21 / 25 核心 + C++20 原生 GL↔Vulkan 互操作 / Vulkan Direct 引擎 + AMD FidelityFX SDK v2.4.0**，为 Minecraft 1.20.1 Forge、1.21.1 NeoForge 以及 1.21.1 至 26.4 Fabric 提供 **FSR 4.1.2 超分辨率**、**FSR 4.0.2 帧生成（2x）**、**AMD Anti-Lag 2 低延迟**、**Iris / Oculus 光影 RDNA4 GLSL 着色器优化**与 **GPU Pass 实时性能分析**。

---

## 核心功能一览

### 1. AMD FidelityFX Super Resolution (FSR 4.1.2 / 3.1.6 / 2.3.4)
- 支持实时热切换超分模型：**FSR 4.1.2 (AI)**、**FSR 3.1.6**、**FSR 2.3.4**（`auto` 默认优先 4.1.2 AI）。
- 完整 7 档画质模式：`OFF`、`Native AA (1.0x)`、`Ultra Quality (1.25x)`、`Quality (1.5x)`、`Balanced (1.7x)`、`Performance (2.0x)`、`Ultra Perf (3.0x)`。
- 动态低分辨率世界渲染目标（自动对齐 NeoForge Stencil Buffer 与 Iris RenderTargets），**手部模型与 HUD 保持原生分辨率**。
- 内置参数化 **Motion Vector Compute Shader**（SPIR-V 相机重投影）、Halton 亚像素 **Jitter**、纹理 **Mip LOD Bias** 补偿、**RCAS 锐化控制（0.00–1.00）**、历史帧自动重置与 GPU 资源延迟销毁队列。
- 支持 **仅光影启用（自动节能休眠）**：未进入世界或关闭光影时自动挂起 FSR / FG 负载，零闲置开销。

### 2. AMD FidelityFX Frame Generation (FSR 4.0.2 / 3.1.6 帧生成)
- 通过零拷贝 **OpenGL ↔ Vulkan 互操作**（`GL_EXT_memory_object_win32` / `GL_EXT_semaphore_win32` + Child-HWND Vulkan Swapchain）在 OpenGL 版 Minecraft 上实现原生 2x 帧生成；在 Minecraft 26.3 / 26.4 上同时支持 **Vulkan Direct** 与 **RenderPearl OpenGL** 双后端。
- 接管最终帧呈现（`RenderSystem.flipFrame` / `glfwSwapBuffers`），并在关闭 FG、最小化、窗口调整或异常时自动平滑回退到原始 OpenGL 呈现，避免黑屏与闪烁。

### 3. AMD Anti-Lag 2 低延迟与硬件遥测
- 集成 `VK_AMD_anti_lag`（Anti-Lag 2）帧延迟同步标记与可选最大帧率限制。
- 实时读取并展示 **GPU 型号、CU 数量、驱动版本、DXGI 进程显存（VRAM Used / Budget）、AMD ADL2 功耗（W）与真实显示输出 FPS（含 FG 2x）**。
- 自动检测是否误运行在核显（iGPU）并给出告警提示；支持渲染线程 Windows MMCSS 优先级提升。

### 4. Iris 光影优化与 GPU Pass 性能分析（Sodium & Iris 均为可选依赖）
- **AMD RDNA4 GLSL Shader Optimizer**：自动优化 Iris 编译后的 GBuffer / Composite / Compute 着色器，支持地形 Geometry Shader 消除、RSM 循环采样数上限（`rsmcap`）与 Mip LOD 梯度修正（`rdna4FsrGradScale`）。
- **Iris Pass Profiler**：基于 OpenGL GPU Timestamp Query 异步统计各渲染阶段（Shadow、GBuffer、Translucent、Composite、Final 等）耗时与 1% Low FPS，支持 `/rdna4 dump` 导出完整性能报告。
- **NeoForge 1.21.1 `AFTER_LEVEL` 深度兼容**：将 NeoForge `RenderLevelStageEvent.Stage.AFTER_LEVEL` 纳入低分辨率世界作用域，保证第三方模组 3D 世界覆盖层具有正确深度遮挡与无抖动错位。

### 5. 交互式控制面板、常驻 HUD 与客户端命令
- **F8 实时控制面板**（可在按键设置中重绑定）：支持实时 A/B 切换 FSR 模型、超分档位、帧生成、锐化、Anti-Lag 2、Jitter、自动休眠与常驻 HUD。
- **常驻 HUD 叠层**：实时显示 FPS / FG FPS / 1% Low / 帧时间 / VRAM / 功耗 / FSR 与 FG 状态 / Top 6 GPU Pass 耗时。
- **全套客户端命令 `/rdna4`**（无需服务端安装）：
  - `/rdna4 status` — 查看硬件、后端、FSR、FG、Anti-Lag 2 与运行库状态
  - `/rdna4 runtime` — 检查外置 AMD FidelityFX 运行库路径与状态
  - `/rdna4 hud` — 开关常驻 HUD
  - `/rdna4 fsr4 <off|nativeaa|uq|quality|balanced|perf|ultraperf>` — 切换超分档位
  - `/rdna4 model <auto|4.1.2|3.1.6|2.3.4>` — 实时切换 FSR 模型版本
  - `/rdna4 sharpness <0.0~1.0>` — 调整锐化强度
  - `/rdna4 fg <true|false>` — 开关帧生成
  - `/rdna4 antilag <true|false>` — 开关 Anti-Lag 2
  - `/rdna4 shaderonly <true|false>` — 开关仅光影启用（节能休眠）
  - `/rdna4 jitter <true|false>` — 开关亚像素抖动
  - `/rdna4 shaderopt <true|false>` — 开关 AMD RDNA4 着色器优化
  - `/rdna4 rsmcap <2~64>` — 调整 RSM 采样上限
  - `/rdna4 dump` — 导出 GPU / Iris 性能分析报告

---

## 模组版本与对应 Minecraft 客户端对照表（v0.5.0）

> 所有 Release 中的模组 JAR 均为 **Windows x64 客户端专用**（Fabric / NeoForge 约 370–405 KB；Forge 1.20.1 含嵌套 MixinExtras 约 981 KB），配置文件统一保存于 `config/rdna4boost.json`。  
> **Sodium / Embeddium 与 Iris / Oculus 均为可选依赖**，未安装时也可正常启动运行。

| Release JAR 文件名 | 对应 Minecraft 客户端版本 | 加载器与前置要求 | Java 版本 | 图形后端 | 适配测试的 Sodium/Embeddium & Iris/Oculus 版本（可选） |
|---|---|---|---|---|---|
| `rdna4boost-0.5.0+mc1.20.1-forge.jar` | **1.20.1** (`[1.20.1, 1.20.2)`) | **Forge** `47.2.0+`（实测 `47.4.26`，Gradle 目标 `47.4.32`；内置 MixinExtras `0.5.0`） | Java 17+ | GL↔Vulkan Interop | Embeddium `0.3.31+mc1.20.1` / Oculus `1.8.0` |
| `rdna4boost-0.5.0+mc1.21.1-neoforge.jar` | **1.21.1** (`[1.21.1, 1.21.2)`) | **NeoForge** `21.1.x`（推荐 `21.1.268`，搭配 Sodium 0.8.15 需 `>=21.1.262`） | Java 21+ | GL↔Vulkan Interop | Sodium `0.8.15-neoforge` / Iris `1.8.14-beta.1+1.21.1-neoforge` |
| `rdna4boost-0.5.0+mc1.21.1.jar` | **1.21 – 1.21.1** | **Fabric** Loader `>=0.16.0` + Fabric API | Java 21+ | GL↔Vulkan Interop | Sodium `0.8.15-fabric` / Iris `1.8.14-beta.1+1.21.1-fabric` |
| `rdna4boost-0.5.0+mc1.21.4.jar` | **1.21.2 – 1.21.4** | **Fabric** Loader `>=0.16.0` + Fabric API | Java 21+ | GL↔Vulkan Interop | Sodium `0.6.13-fabric` / Iris `1.8.8+1.21.4-fabric` |
| `rdna4boost-0.5.0+mc1.21.5.jar` | **1.21.5** | **Fabric** Loader `>=0.16.0` + Fabric API | Java 21+ | GL↔Vulkan Interop | Sodium `0.6.13-fabric` / Iris `1.8.11+1.21.5-fabric` |
| `rdna4boost-0.5.0+mc1.21.8.jar` | **1.21.6 – 1.21.8** | **Fabric** Loader `>=0.18.0` + Fabric API | Java 21+ | GL↔Vulkan Interop | Sodium `0.7.3-fabric` / Iris `1.9.6+1.21.8-fabric` |
| `rdna4boost-0.5.0+mc1.21.10.jar` | **1.21.9 – 1.21.10** | **Fabric** Loader `>=0.18.0` + Fabric API | Java 21+ | GL↔Vulkan Interop | Sodium `0.7.3-fabric` / Iris `1.9.7+1.21.10-fabric` |
| `rdna4boost-0.5.0+mc1.21.11.jar` | **1.21.11** | **Fabric** Loader `>=0.18.0` + Fabric API | Java 21+ | GL↔Vulkan Interop | Sodium `0.8.15-fabric` / Iris `1.10.8+1.21.11-fabric` |
| `rdna4boost-0.5.0+mc26.1.2.jar` | **26.1 – 26.1.2** | **Fabric** Loader `>=0.18.0` + Fabric API | Java 25+ | GL↔Vulkan Interop | Sodium `0.9.4-fabric` / Iris `1.11.4+26.1-fabric` |
| `rdna4boost-0.5.0+mc26.2.jar` | **26.2** | **Fabric** Loader `>=0.18.0` + Fabric API | Java 25+ | GL↔Vulkan Interop | Sodium `0.9.4-fabric` / Iris `1.11.4+26.2-fabric` |
| `rdna4boost-0.5.0+mc26.3.jar` | **26.3** | **Fabric** Loader `>=0.19.5` + Fabric API | Java 25+ | **Vulkan Direct** & RenderPearl OpenGL | Sodium `0.9.4-fabric` / Iris `1.12.3+26.3-fabric` |
| `rdna4boost-0.5.0+mc26.4.jar` | **26.4+** (`>=26.4 <26.5`) | **Fabric** Loader `>=0.19.5` + Fabric API | Java 25+ | **Vulkan Direct** & RenderPearl OpenGL | Sodium `0.9.4-fabric` / Iris `1.12.5+26.4.1-fabric` |

---

## 安装指南（两步完成）

### 第一步：安装对应版本的模组 JAR
从 [Releases](../../releases) 页面根据上表下载对应 Minecraft 版本和加载器（Forge、NeoForge 或 Fabric）的 `.jar` 文件，放入客户端的 `mods/` 目录。

### 第二步：安装外置 AMD FidelityFX SDK 运行库（全版本共用，仅需解压一次）
为保持每个模组 JAR 轻量化（约 380 KB），约 73 MB 的 AMD FidelityFX SDK v2.4.0 动态库打包在 Release 的 **`rdna4boost-ffx-runtime-windows-x64.zip`** 中。请解压至以下**任意一个**位置：

1. **推荐（所有启动器与 MC 版本自动共享）**：  
   将压缩包内容解压至 `%USERPROFILE%\.rdna4boost\runtime\`（确保 `amd_fidelityfx_loader_vk.dll`、`amd_fidelityfx_upscaler_vk.dll`、`amd_fidelityfx_framegeneration_vk.dll` 位于 `%USERPROFILE%\.rdna4boost\runtime\windows-x64\` 下）。
2. **单实例便携路径**：  
   解压至 `<Minecraft 游戏目录>\rdna4boost_runtime\windows-x64\`。
3. **自定义路径**：  
   通过环境变量 `RDNA4BOOST_RUNTIME_DIR`、JVM 参数 `-Drdna4boost.runtimeDir=<目录>`，或在 `config/rdna4boost.json` 中设置 `"ffxRuntimeDir"`。

进入游戏后可执行 `/rdna4 runtime` 与 `/rdna4 status` 验证运行库和硬件加速状态。

---

## 仓库架构

```text
.
├── common/                 # 纯 Java 跨版本核心（状态机、配置、相机重投影、JNI 桥接、Shader 优化器、Pass 分析器）
├── native/                 # C++20 原生引擎（GL<->Vulkan Interop、Vulkan Direct、JNI、MV Compute Shader）
├── versions/               # Minecraft 1.21.1 ~ 26.4 的 10 个 Fabric 版本模块
├── neoforge/
│   └── mc-1.21.1/          # Minecraft 1.21.1 原生 NeoForge 模块（含 README 与 PORTING_REPORT）
├── forge/
│   └── mc-1.20.1/          # Minecraft 1.20.1 原生 Forge 模块（Java 17，含 README、PORTING_REPORT、QA 与 localbuild）
└── scripts/
    ├── build-all.ps1       # 统一构建全部 Fabric 版本（支持 -IncludeNeoForge）
    ├── build-neoforge-1.21.1.ps1  # 独立构建 NeoForge 1.21.1 正式 JAR
    ├── build-forge-1.20.1.ps1     # 独立 Gradle 构建 Forge 1.20.1 正式 JAR（JDK 17）
    └── build-forge-local.py       # 使用本机 Forge 47.4.26 SRG 库的离线备用构建脚本
```

---

## 从源码构建

> 构建 Native C++20 引擎需准备 Vulkan Headers、AMD FidelityFX SDK v2.4.0 及 Python + `ziglang`；如果仅构建 Java 模组，可配合预编译原生产物使用 `-SkipNative`。

```powershell
# 构建 Minecraft 1.20.1 Forge 版本（需 JDK 17；离线本机库构建见 forge/mc-1.20.1/localbuild/README.md）
.\scripts\build-forge-1.20.1.ps1 -SkipNative

# 构建 Minecraft 1.21.1 NeoForge 版本（需 JDK 21）
.\scripts\build-neoforge-1.21.1.ps1 -SkipNative

# 构建全部 Fabric 版本（1.21.1 ~ 26.4，需 JDK 21 + JDK 25）
.\scripts\build-all.ps1 -SkipNative

# 同时构建全部 Fabric 版本 + NeoForge 1.21.1
.\scripts\build-all.ps1 -SkipNative -IncludeNeoForge
```

更多移植与验证细节请参阅：
- Forge 1.20.1：[forge/mc-1.20.1/README.md](forge/mc-1.20.1/README.md)、[forge/mc-1.20.1/PORTING_REPORT.md](forge/mc-1.20.1/PORTING_REPORT.md)、[forge/mc-1.20.1/QA.md](forge/mc-1.20.1/QA.md)
- NeoForge 1.21.1：[neoforge/mc-1.21.1/README.md](neoforge/mc-1.21.1/README.md)、[neoforge/mc-1.21.1/PORTING_REPORT.md](neoforge/mc-1.21.1/PORTING_REPORT.md)

## 许可证

本项目采用 [MIT License](LICENSE) 开源。
