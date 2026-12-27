# RDNA4Boost 0.5.0 Forge 1.20.1 客户端实测

本次 [正式 JAR](../../dist/rdna4boost-0.5.0+mc1.20.1-forge.jar) 使用 [本地构建脚本](../../scripts/build-forge-local.py) 和已安装的 Forge 47.4.26 库生成。详见 [本地构建说明](localbuild/README.md)。Gradle 工程另设 47.4.32 目标，以下结果只覆盖 47.4.26 上的此份成品。

- SHA256 为 `9d1d79a379476081843dcd930b6a1a9926fd70d029ae40b2c70dcdba582aec34`
- 运行环境为 Windows x64、JDK 17、Radeon RX 9070 XT、驱动 26.12.1。原生库使用现有外置 AMD FidelityFX Runtime。
- 输出包含 Java 17 核心、11 个客户端 Mixin、SRG refmap、MixinExtras Forge 0.5.0、Native DLL、运动矢量 SPIR-V 和语言资源。已有配置文件可共用，默认无光影时休眠。按 F8 关闭“仅光影启用”可在原版画面测试。
- 本次使用新建的单人世界。仅复制已有模组和光影文件，在独立目录启动。没有加载用户存档或整个“神秘启旅”整合包。

## 六组实测

每组都成功进入世界、保存并以退出码 0 结束。第一组使用游戏内交互，另外五组额外加载本地测试辅助模组，用于记录 AFTER_LEVEL 的视口与帧缓冲状态、调用客户端命令和正常退出。辅助模组不随成品分发。日志保存在本机项目 build/forgeQA 下。

| 日志目录 | 在 Forge 和本模组基础上加载的内容 | 观察结果 |
|---|---|---|
| solo01 | 无 | 新配置自动休眠。F8 可开关面板，关闭仅光影启用后 HUD 报告 FSR 4.1.2 和 2x 帧生成。F11 从 1152×720 切到 2560×1440 后返回，交换链和世界目标均重建成功，切换时短暂卡顿。 |
| releaseA | 无额外图形模组 | 402 帧。Quality 档 768×480 → 1152×720，帧生成 ACTIVE 2x。 |
| releaseB | Embeddium 0.3.31 | 404 帧。开启 Stencil 后低分辨率目标重建，后续采样的帧缓冲状态完整。 |
| releaseC | Embeddium、Oculus 1.8.0，关闭光影 | 401 帧。关闭自动休眠后超分与插帧可用。 |
| releaseD | Embeddium、Oculus、Complementary Reimagined r5.2.2 | 2353 帧。检查 16 次着色器，改写 0 次。验证超分与帧生成的开关组合及模型热切换。 |
| itt01 | Embeddium、Oculus、iterationT 3.2.0 | 403 帧。使用默认自动休眠配置，光影激活后自动运行。检查 48 次着色器，改写 40 次，日志记录地形几何着色器消除。 |

## 功能与限制

- 修复了最初启用光影进世界时的构造器注入异常。Forge 的 Mixin 0.8.5 拒绝在构造器内使用 INVOKE 回调。计数器现改在 Oculus 的 ShaderPrinter.resetPrintState 入口归零，保留编译期间的优化统计。
- releaseD 的状态查询确认模型从 4.1.2 切到 3.1.6、2.3.4，再回到自动选择的 4.1.2。Balanced 内部分辨率为 677×423。仅帧生成时为原始 1152×720，两项均关闭时报告 STANDBY。runtime、status 和 dump 均成功，GPU 报告包含世界、阴影、地形、透明和合成阶段。
- Embeddium 和 Oculus 同时存在时会出现 Embeddium 的第三方 Mixin 提示，在没有 RDNA4Boost 的对照组也出现了。启用帧生成时 Anti-Lag 状态显示 YIELD(FG)，没有测试实际输入延迟。
- 记录用于验证功能。测试客户端限制基础帧率为 80，帧生成状态来自模组自身，未做外部逐帧或延迟测量。没有验证全整合包兼容性、最小化恢复、长时间游玩、所有命令和 UI 选项、缺失运行库或其他 GPU。

[控制面板实测截图](validation/forge-panel.png) · [Complementary 统计](validation/releaseD.txt) · [iterationT 统计](validation/itt01.txt)

