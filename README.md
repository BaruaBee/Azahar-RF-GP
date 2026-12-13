# Azahar-RF-GP

> 当前查看的是 Compat2 分支。下文介绍 GP 1.0.0，请在 [performance](https://github.com/BaruaBee/Azahar-RF-GP/tree/performance) 获取 GP 源码。

**1.0.0 · Android 10+ · ARM64 · Vulkan**

[下载 APK](https://github.com/BaruaBee/Azahar-RF-GP/releases/download/gp-v1.0.0/Azahar-RF-GP-1.0.0-arm64.apk) · [发布说明与校验文件](https://github.com/BaruaBee/Azahar-RF-GP/releases/tag/gp-v1.0.0) · [与原版 RF 对比](https://github.com/BaruaBee/Azahar-RF-GP/compare/b36570a5ad88ab60a60714a3f1634e0df85a6371...gp-v1.0.0) · [构建指南](https://github.com/BaruaBee/Azahar-RF-GP/blob/gp-v1.0.0/tools/rf-plus/BUILD.md) · [回归测试](https://github.com/BaruaBee/Azahar-RF-GP/tree/gp-v1.0.0/tools/rf-plus/tests)

Azahar-RF-GP 是 [Azahar RF](https://github.com/rfandango/azahar-rf) 的非官方 Android fork。1.0.0 从 Stability1 整理而来，接替原来的 RF Plus 性能实验版。首版集中处理三个日常问题，分别是首次进入新场景时的着色器卡顿、双屏渲染的额外开销，以及覆盖安装中断后的数据恢复。

> **升级前请先在游戏内保存进度，并备份整个用户目录。** 本包沿用旧版 AOSP 公开测试签名，持有公开密钥材料的第三方也能签出同证书 APK。请从本仓库 Releases 下载并核对 SHA-256。

## 选哪个分支

| 分支 | 内容 |
| --- | --- |
| [performance](https://github.com/BaruaBee/Azahar-RF-GP/tree/performance) | GP 的开发分支。要复现 1.0.0，请检出 [gp-v1.0.0](https://github.com/BaruaBee/Azahar-RF-GP/tree/gp-v1.0.0)。 |
| [main](https://github.com/BaruaBee/Azahar-RF-GP/tree/main) | 保留 [Compat2](https://github.com/BaruaBee/Azahar-RF-Plus-Compat2/releases/tag/compat2-settings-b36570a5a) 的代码和 RF 性能策略，适合做兼容性对照。 |
| [upstream-rf](https://github.com/BaruaBee/Azahar-RF-GP/tree/upstream-rf) | 本次比对的 RF 原始提交 `b36570a5a`，对应 [b36570a5a-rc](https://github.com/rfandango/azahar-rf/releases/tag/b36570a5a-rc)。 |

## 相对原版 RF 的改动

### 让当前画面先拿到需要的着色器

RF 已有异步编译与磁盘缓存。GP 调整了任务顺序、等待方式和写入时机。

- **当前绘制优先**。当前帧急需的管线可以优先处理，减少被后台准备任务挡住的机会。顶点与片元着色器的独立工作可重叠执行，同一任务只由一个线程领取。遇到必须等编译结果的首次绘制仍会停顿。
- **合并缓冲区等待**。合并同一次 GPU 提交内相邻的占用记录。环形缓冲区回绕后，找出本次映射需要等到的提交进度，减少逐条调用调度器的开销。覆盖旧数据前仍需确认 GPU 已完成相关工作。
- **减少小写入**。排队的缓存记录最多合并 4 条，以 64 KiB 为批量阈值。队列排空就写出，单条记录无需等到凑满一批。
- **损坏后恢复**。检查记录长度、条数和文件尾。能确认损坏时保留有效部分，必要时将异常文件隔离为 `.bad`。遇到读写状态不明或替换失败时保留可恢复文件，暂停有风险的追加。重建缓存可能带来一次新的编译开销。

### 减少 Vulkan 纹理回收与显存分配开销

纹理回收时复用已完成的 GPU 进度，减少重复查询和帧缓冲遍历。显存池扩容失败后保留已有块供复用，并走备用分配路径，避免连续申请失败。实际峰值显存仍取决于游戏、分辨率、驱动和可用内存。

**双屏掌机**可以先试「双屏适配」，按下屏实际画面尺寸限制倍率。还想降低负载时再试「双屏节能」，将适配倍率乘以 75%，向上取整到 0.25 倍。两项仅用于 Vulkan 且上下屏分开显示的情况。下屏倍率不超过上屏，未分屏时跟随上屏。小字变糊时请切回适配或跟随上屏。

### 按需解决画面闪烁

在 **设置 → 图形 → 渲染器** 中调整，退出并重启游戏。两项默认关闭，任何游戏都可以使用。

| 现象 | 建议 | 代价 |
| --- | --- | --- |
| 法庭人物闪烁、动作后有残影 | 先开「保留双遍绘制」 | 绘制量增加，帧率可能下降 |
| 模型或贴图仍会短暂消失 | 再试「关闭绘制跳过优化」，已包含前一项效果 | 可能明显降低性能 |

例如《大逆转裁判》两作可以在同一段法庭对白前后对照。画面正常时建议保留默认设置。

### 批量安装、取消与卸载

1. **选择文件夹**。递归查找授权目录及所有可访问子目录中的 CIA 和 ZCIA，预览本体、更新和 DLC。遇到版本冲突或多个候选时先确认选择。
2. **覆盖前暂存**。新内容先写入暂存区，校验后再切换。请为暂存内容保留额外空间。旧版未开始的队列若缺少清单指纹，需要重新扫描。
3. **停止有边界**。提交前可取消，已进入切换阶段的项目先完成或恢复。安装回执用于识别已经提交的项目，停止不会撤销此前已安装的游戏。关联项目与其他游戏分开处理。
4. **中断后恢复**。按游戏 ID 检查未完成的替换记录。恢复状态不明确时阻止该游戏的冲突操作，避免卸载或清理破坏恢复所需文件。安装期间限制会同时改写数据的操作。请留意卸载确认中单独选择的删除内容。
5. **息屏期间**使用 Android 前台任务并显示进度。系统省电、强制停止、存储断开或权限失效仍可能打断安装。重新打开应用后先检查结果，保留异常目录和日志。

### Plus 功能、共享字体与日志

- 移植 [AzaharPlus 文件与系统组件支持](https://github.com/BaruaBee/Azahar-RF-GP/commit/340913ad0615b03edd42628f1d09e831358396d1)，补充 `.z3ds` 识别和内容加载逻辑。在系统文件页面可按地区选择最小系统、旧版或新版 3DS 组件。系统组件安装中断时已完成的组件会保留。请仅使用有权使用的内容。
- 遇到部分汉字显示为问号，可以**长按该游戏 → 单独设置 → 系统 → 共享字体 → 内置中文**。重启后从游戏内存档读档。内置字库有 12,585 个字符，其中 11,450 个汉字，覆盖 GB 2312 的全部 6,763 个汉字。保留原有 7,479 个字符的排版前进宽度与行距，修正特殊符号边缘裁剪。自带字库或自定义编码的游戏仍可能缺字。
- 支持校验后导入共享字体，导入副本由各游戏共用，保留原机 NAND 文件。只想修复一款游戏时优先用单独设置。[字库来源、许可与回退顺序](https://github.com/BaruaBee/Azahar-RF-GP/blob/gp-v1.0.0/tools/font1/README.md)
- 分享日志时生成可供接收应用读取的快照。排查字体问题可搜索 `[Font1]`，其中 `loaded=bundled-zh` 表示游戏已请求并收到内置字库。公开日志前请检查个人路径等信息。

## 性能数据怎么读

**首版尚无同机 RF 与 GP 的帧率、功耗、温度或显存实测对照。** 下表来自桌面固定负载的算法回归，统计的是操作次数。各行比较不同阶段的改动，降幅不能相加，也不能换算成 FPS 提升。

| 测试与指标 | 对照逻辑 | 对照次数 | GP 次数 | 减少 |
| --- | --- | ---: | ---: | ---: |
| 20 万次缓冲映射，跟踪记录 | RF 与 Perf2.1 相同的逐条记录逻辑 | 200,000 | 31,724 | 84.1% |
| 同一负载，调用 `scheduler.Wait` | RF 与 Perf2.1 相同的逐条等待逻辑 | 193,874 | 11,009 | 94.3% |
| 25,000 组纹理回收，查询 GPU 进度 | Perf1 | 166,957 | 24,222 | 85.5% |
| 同一负载，访问帧缓冲条目 | Perf1 | 4,977,031 | 1,176,039 | 76.4% |
| 513 条集中排队的缓存记录，写入调用 | Perf1 | 513 | 129 | 74.9% |

缓冲测试包含 10,667 次回绕，每次映射所需的完成进度均与旧逻辑相同。等待调用包含已经完成、可立即返回的检查。缓存测试的输出逐字节一致，新旧读写可交叉验证。[RF 缓冲区实现](https://github.com/rfandango/azahar-rf/blob/b36570a5ad88ab60a60714a3f1634e0df85a6371/src/video_core/renderer_vulkan/vk_stream_buffer.cpp) · [测试方法](https://github.com/BaruaBee/Azahar-RF-GP/blob/gp-v1.0.0/tools/rf-plus/tests/README.md) · [原始记录](https://github.com/BaruaBee/Azahar-RF-GP/blob/gp-v1.0.0/tools/rf-plus/tests/stability1-results.txt)

### 理想条件下能省多少

| 适用条件 | 可计算的收益 | 限制 |
| --- | --- | --- |
| 连续排队，每 4 条小记录刚好合并写出 | 4 次变 1 次，写入调用减少 75% | 零散写入可能没有收益，写入字节数基本不变 |
| 双屏节能将下屏从 4× 降到 3× | 1280 × 960 降到 960 × 720，下屏目标像素减少 43.75% | 上屏不变，实际帧率还受 CPU 和其他绘制步骤限制 |

### 掌机验证目标 · 尚待实测

以 RP Duo Lite Plus 默认驱动为首轮测试环境。以下数字是希望达到的验收目标，供复测时参考。

| 场景 | 相对原版 RF 的目标 |
| --- | --- |
| 冷缓存进入同一场景 | P95 帧间隔缩短至少 10%，P99 缩短至少 15% |
| 首次播放同一段动画 | 每分钟超过 50 ms 的帧数减少至少 20%，基线为零时保持零 |
| 热缓存连续游玩 | 平均 FPS 降幅不超过 3%，检查画面、音频和存档是否正常 |

两版使用相同游戏版本、存档、相机路线、驱动、性能模式和倍率，关闭额外绘制开关，下屏先跟随上屏。分开准备测试目录，分别做冷缓存首次进入与热缓存重复进入，交替测试至少 5 组，每段 60 秒。用同一工具采集两版完整帧间隔，分别计算每轮指标后取中位数，同时记录峰值内存与温度。P99 表示 99% 的帧间隔不超过该值。GP 的 Perf3 统计最多显示最近 5 秒内的 120 帧，适合现场定位卡顿，整段统计应使用完整采样。双屏节能另做一组画质与功耗对照。

### 稳定性回归

- 40 个模拟覆盖安装、取消、崩溃和回滚用例通过，测试存档及扩展数据摘要保持一致。另测卸载互斥、恢复失败与其他游戏隔离。
- 模拟扫描 20,001 个目录，覆盖循环目录、取消、版本与 DLC 冲突。缓存测试覆盖 3,000 个截断尾部、20 组替换异常以及读写失败、重命名失败等情况。
- 桌面测试无法覆盖特定 Android 文件提供器、系统杀后台和设备断电行为。重要游戏请始终保留独立备份。

## 安装与构建

包名 `io.github.rfandango.azahar`，本次发布的 versionCode 为 `34554269`。同包名、同签名且版本号允许时可以覆盖更新 Perf2.1 或 Stability1。同一 Android 用户下无法并排安装，降级通常会被系统拒绝。若提示签名冲突，请先核对来源并备份，避免直接卸载。应用内更新检查仍指向 RF 上游，GP 更新请看 [Releases](https://github.com/BaruaBee/Azahar-RF-GP/releases)。

```powershell
Get-FileHash .\Azahar-RF-GP-1.0.0-arm64.apk -Algorithm SHA256
```

本次 APK 的 SHA-256 为 `2dc8d48a0e4c67b49314dd3e00c17040672177488d159680617da6f2711ac4c5`。自行编译时版本号与签名可能不同。

```sh
git clone --recursive --branch gp-v1.0.0 https://github.com/BaruaBee/Azahar-RF-GP.git
```

[构建和同步上游](https://github.com/BaruaBee/Azahar-RF-GP/blob/gp-v1.0.0/tools/rf-plus/BUILD.md) · [版本与依赖清单](https://github.com/BaruaBee/Azahar-RF-GP/blob/gp-v1.0.0/tools/rf-plus/baseline.json) · [RF 原始说明](README-RF.md)

## 来源与许可

感谢 [Citra 与 Azahar](https://github.com/azahar-emu/azahar)、[rfandango 的 Azahar RF](https://github.com/rfandango/azahar-rf/tree/b36570a5ad88ab60a60714a3f1634e0df85a6371) 和 [f4mrfaux 的 AzaharPlus](https://github.com/f4mrfaux/AzaharPlus/tree/d9e6c5cb0b74d966a2ebcbd0e1f066ee5b85d256) 的作者和贡献者。此 fork 保留 RF 提交历史与上游版权声明。请参阅 [许可证](LICENSE.txt)，字体、子模块与其他第三方组件各自遵循随附许可。
