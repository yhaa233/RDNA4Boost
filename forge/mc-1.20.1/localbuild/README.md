# 使用本机 Forge 1.20.1 库构建

这条构建路径使用已安装的 Forge 47.4.26、JDK 17 和 Python 3.10+，无需下载 Gradle。脚本只读取本机安装目录，在项目 build/forge-local 中完成临时映射和编译。完整 Forge 客户端、中间映射和光影模组均留在本地，不随成品分发。

## 准备

- 使用包含原版和 Forge 依赖的合并版启动器 JSON。本机路径为 `F:\mc\versions\1.20.1-Forge_47.4.26\1.20.1-Forge_47.4.26.json`。若本机实例名不同，使用 `--version` 指定文件夹名。脚本依赖 Forge 47.4.26 的 client、universal、fmlcore、javafmllanguage、本机安装器生成的 client SRG JAR、MCP 20230612.114412 合并映射、Mojang 客户端映射、srgutils 0.5.6 和 ForgeAutoRenamingTool 0.1.22-all。
- 在模块 `local-deps/mods/` 放入 `oculus-mc1.20.1-1.8.0.jar` 和 `embeddium-0.3.31+mc1.20.1.jar`。这些是构建期依赖，玩家可以不安装。
- 在模块 `local-deps/` 放入 Maven Central 的 [mixinextras-common 0.5.0](https://repo.maven.apache.org/maven2/io/github/llamalad7/mixinextras-common/0.5.0/mixinextras-common-0.5.0.jar) 与 [mixinextras-forge 0.5.0](https://repo.maven.apache.org/maven2/io/github/llamalad7/mixinextras-forge/0.5.0/mixinextras-forge-0.5.0.jar)。脚本会核对 SHA256，只将 Forge 版作为嵌套依赖交付。
- 复用 `native/build/rdna4boost_native.dll` 和 `native/build/mv_compute.spv`。文件缺失时先运行 `native/build.ps1`。

## 构建

在项目根目录运行

```powershell
python scripts/build-forge-local.py --mc F:/mc --jdk "C:/Program Files/Java/jdk-17"
```

默认输出到 dist，重复构建会更新同名文件。可传 `--output` 指定其他目录。默认使用外置 FFX Runtime，传入 `--bundle-ffx` 会打包已有的三份 AMD Vulkan DLL。脚本会输出成品 SHA256。

此路径直接编译 common 源码，生成 Mixin refmap，合并 @Shadow 映射并映射回 SRG，最后检查 ZIP 条目、Java 字节码版本和世界渲染入口。实际启动验证见模块测试记录。

