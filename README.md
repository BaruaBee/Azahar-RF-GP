# Azahar RF Plus

面向 Android ARM64 的非官方 3DS 模拟器分支。此仓库直接派生自 [rfandango/azahar-rf](https://github.com/rfandango/azahar-rf)，保留上游提交历史，移植 [AzaharPlus](https://github.com/f4mrfaux/AzaharPlus) 的文件兼容和系统文件功能。

## 选择版本

| 分支 | 用途 | 当前安装包 |
| --- | --- | --- |
| [main](https://github.com/BaruaBee/azahar-rf/tree/main) | 通用绘制兼容设置，保留 RF 的性能策略 | [Compat2](https://github.com/BaruaBee/Azahar-RF-Plus-Compat2/releases/tag/compat2-settings-b36570a5a) |
| [performance](https://github.com/BaruaBee/azahar-rf/tree/performance) | 着色器调度、Vulkan 纹理回收、显存管理和双屏倍率实验 | [Perf2.1 预发布版](https://github.com/BaruaBee/Azahar-RF-Plus-Perf/releases/tag/perf2.1-b36570a5a) |
| [upstream-rf](https://github.com/BaruaBee/azahar-rf/tree/upstream-rf) | 记录已核对的原始 RF 基线，不含 Plus 改动 | [RF 上游发行页](https://github.com/rfandango/azahar-rf/releases) |

[对比两个分支](https://github.com/BaruaBee/azahar-rf/compare/main...performance) · [构建与同步](tools/rf-plus/BUILD.md) · [性能回归测试](https://github.com/BaruaBee/azahar-rf/tree/performance/tools/rf-plus/tests) · [RF 上游说明](README-RF.md)

上表的两个 Plus 安装包沿用此前的公开发行文件，链接指向各自的原发布页。首次迁移时已逐项比对源码、构建配置与子模块。桌面模拟测试不能代替掌机实测。

## 安装与设置

请先备份用户目录和游戏内存档。两个版本面向 Android 10 及以上 ARM64 设备，使用同一包名 `io.github.rfandango.azahar`，同一 Android 用户下不能并排安装。Perf2.1 的版本号高于 Compat2，安装后可能无法直接切回较早的版本。旧测试包使用 AOSP 公开测试签名，请从对应发布页下载并核对 SHA-256，勿仅凭签名判断来源。应用内更新检查仍指向 RF 上游。

进入 **设置 → 图形 → 渲染器**，按需要开启下列选项，退出并重新启动游戏。两项默认关闭，适用于所有游戏。

- **保留双遍绘制** 可尝试缓解闪烁和残影，可能降低性能。
- **关闭绘制跳过优化** 适合模型或贴图仍短暂消失的情况，包含上一项的效果，可能明显降低性能。

## 来源与贡献

- [Azahar](https://github.com/azahar-emu/azahar) 和 Citra 提供模拟器基础。
- [Azahar RF 的起始提交](https://github.com/rfandango/azahar-rf/commit/b36570a5ad88ab60a60714a3f1634e0df85a6371) 来自 `experimental` 分支。此 Fork 保留了原始 `experimental` 和 `master` 分支。
- [AzaharPlus 的移植来源](https://github.com/f4mrfaux/AzaharPlus/tree/d9e6c5cb0b74d966a2ebcbd0e1f066ee5b85d256) 记录在独立的移植提交和 [版本清单](tools/rf-plus/baseline.json) 中。

感谢各上游项目的作者和贡献者。请参阅 [许可证](LICENSE.txt) 及各源码文件的版权声明，第三方组件和子模块保留各自的许可证。
