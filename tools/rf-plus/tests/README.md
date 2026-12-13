# RF Plus 桌面回归测试

## Compat1 · GP 1.0.1 Android ARM64

本版本接续 SaveFix1.2，保留图形后端、分辨率倍率、双遍绘制和存档设置。

- Vulkan 提交、同步、显示及图形管线出现已处理的致命错误时，记录首个故障，退出相关等待并尝试结束本局。单次等待超时仍会重试。故障退出不会自动写入即时存档，未保存的进度可能丢失。
- 按实际分配容量检查映射和提交。超出范围的加速绘制可回退到已有 CPU 路径，CPU 三角形列表可分批处理。上传和下载缓冲区按需扩容，延迟回读完成后在下次映射时释放旧缓冲区。扩容时新旧缓冲区可能同时占用内存。无法满足请求时会尝试结束本局。
- 在 Android 应用私有目录记录会话。正常退出清除标记。已识别的故障在退出时归档，其他中断在下次初始化日志前归档。每份包含版本、会话、游戏 ID 和最多 512 KiB 的日志末尾，只保留最近三份。进程被系统回收或强制停止也会留下中断标记。没有刷入磁盘的日志可能丢失。应用不会自动上传记录。
- 从主页设置选择「分享日志文件」，有记录时按时间选择。日志可能含游戏、设备信息和文件路径，分享前请检查。

### 桌面测试

发布前增加了交换链获取图像的返回值测试，覆盖成功、次优图像、显示过期、表面丢失、设备丢失与窗口关闭。内存测试增加了非一致性内存对齐和普通映射对照。

使用 Python 3 运行本目录的 `compat1.py compat.cpp`，按文件开头的命令编译运行 C++20 测试。用 Kotlin/JVM 同时编译 `CrashArchiveTest.kt` 与 Android 源码下的 `utils/CrashArchive.kt`，运行 `org.citra.citra_emu.utils.CrashArchiveTestKt`。在相同环境重跑 `perf3.py` 和 `savefix1.py`。输出见 `compat1-results.txt`。

C++ 用例提取实际代码段，使用模拟队列、缓冲区和绘制目标。日志测试使用本机临时文件。尚未用真实游戏、安卓存储提供方或 GPU 驱动注入故障。分批和 CPU 回退可能造成短时卡顿。正常场景帧率和峰值内存仍需实机对照。驱动内部崩溃、永久阻塞或系统杀进程仍可能中断应用。

## SaveFix1.2 · GP 1.0.1

### SaveFix1.2 修复与兼容性检查

- Android 存档菜单把无法读取的主档标成受保护的槽位。菜单选槽后，核心在开始序列化和最终替换前检查槽位。快速保存会在执行时记录目标并于替换前复核。目标消失、空槽被占用、文件头或末尾特征变化时中止。写入和读档共用 1 GiB 解压大小上限。
- 检查使用文件头、文件长度和末尾四字节。它不会完整解压旧档，也不能阻止其他应用在最后一次检查后同时改文件。请勿把运行中的即时存档目录交给同步软件并发写入。正常覆盖前请另行备份重要进度。
- 旧 3DS 和新 3DS 的内存布局不同。跨机型读档时，在关闭当前模拟系统前停止并提示切回原机型。在游戏启动流程里处理缺失的硬件参数、无效的内存模式、资源类别和缺失的文件系统服务。合法游戏继续走原来的启动流程。
- Vulkan 缓冲区分配失败重试前，按实际分配阶段解除映射、销毁缓冲区及释放显存，并遵守驱动的专用分配要求。Android 文件接口释放目录列表和路径查询的 JNI 字符串，减少重复获取构建类型。
- 未复现用户反馈的具体游戏闪退。Compat1 增加了对设备丢失和缓冲区分配失败的处理。没有更改全局渲染设置、GPU 驱动或强制切换后端。

### 即时存档使用与恢复

- 快速槽为 0，普通槽为 1～10。Android 在读档菜单保留旧版槽 11，禁止向它写入。快速键长按只触发一次，已有请求时新请求会提示未受理。
- 主档、`.gp-bak` 备份和 `.gp-prev` 恢复副本独立列出。菜单检查文件头、压缩标识、大小和尾部，读档时再校验内容。即使主档打不开，仍可手动选取可识别的副本。加载副本不会覆盖主档。确认进度正确后请另存到空槽，再用游戏自身的存档功能保存。
- 新档先写入同目录 `.gp-tmp`，同步、关闭并逐字节回读。支持原子替换的存储直接重命名。非原子存储先把主档移到空闲的备份位置，替换后再次比对，失败时尝试回滚。若主档存在且两个备份位置均被占用，则停止覆盖，请换槽。只在成功后清理本次操作产生的临时备份。已有备份会保留。正常覆盖不提供永久的上一版副本。
- 保留 256 字节 CST 头、序列化顺序和版本判断。支持旧版空版本字段、无校验和的单帧 Zstd 数据。无校验和的旧档仍有静默损坏风险。游戏更新、补丁、核心版本差异也可能阻止恢复。未修改游戏内存档格式。
- 预检在重建模拟系统前完成，拒绝截断、附加压缩帧、尾随数据和解压结果超过 1 GiB 的文件。若恢复已进入系统重建阶段且出现错误，将结束本局，避免继续运行不完整的状态。

### 开销和测试范围

存档直接压缩序列化数据，省去输出缓冲区预清零。读档保留两遍解压，第一遍进行预检。压缩数据不超过 8 MiB 时临时保留并复用该数据，更大的文件分块读两遍。8 MiB 是额外压缩缓存的上限。Android 只查询当前游戏的 36 个候选路径，含旧槽和副本。占用的槽位需要额外读取文件尾。正常游戏循环没有增加逐帧文件检查。

此前 SaveFix1.1 的 Windows 桌面压缩测试使用两组 96 MiB 合成数据，开头分别为 2 和 12 MiB 伪随机字节，其余填零。两种压缩函数交替运行，预热一轮后各测 9 次。中位耗时分别从 34.68 降至 19.27 ms，从 36.79 降至 21.89 ms，输出逐字节一致。这里只测压缩函数，未计入序列化、写盘、回读和游戏恢复时间。真实掌机的完整耗时、旧游戏档和帧率仍需实测。

### 桌面回归

使用 Visual Studio x64 开发者命令行，在仓库根目录运行。设置 ZSTD 指向本机含 include、lib 和 bin 的安装目录。启用断言，按本机文件名选择 zstd.lib 或 libzstd.lib。

~~~bat
python tools/rf-plus/tests/savefix1.py savefix11.cpp
python tools/rf-plus/tests/bench_savefix11.py savefix11.cpp
set "PATH=%ZSTD%\bin;%PATH%"
cl /nologo /std:c++20 /O2 /EHsc /utf-8 /DFMT_HEADER_ONLY /Iexternals\fmt\include /I"%ZSTD%\include" savefix11.cpp /link /LIBPATH:"%ZSTD%\lib" zstd.lib
savefix11.exe
cl /nologo /std:c++20 /O2 /EHsc /utf-8 /DFMT_HEADER_ONLY /Iexternals\fmt\include /I"%ZSTD%\include" bench11.cpp /link /LIBPATH:"%ZSTD%\lib" zstd.lib
bench11.exe
python tools/rf-plus/tests/perf3.py perf3.cpp
cl /nologo /std:c++20 /O2 /EHsc /utf-8 perf3.cpp
perf3.exe
~~~

测试提取核心代码，使用模拟文件系统和真实 Zstd，覆盖槽位边界、游戏与录像隔离、旧档头、损坏数据、同槽覆盖、改名失败、中断、回滚和遗留备份。结果见 [savefix1-results.txt](savefix1-results.txt)。Vulkan 清理测试使用模拟对象。没有运行 Android 文件提供器、真实 GPU 驱动或模拟器游戏。

### 实机复测

先备份用户目录并在游戏内保存。用副本测试 GP 1.0.0、SaveFix1 和旧槽 11，读档后检查剧情进度、声音与画面。另存新槽后重启读回，再测试快速键、连续读档和息屏恢复。故障模拟仅使用可丢弃的副本。出现问题时附设备型号、游戏与存档版本、槽位、日志中的 `[SaveFix1]` 及 `LoadState phases`。

## Stability1

沿用下方的 Installer 2.1、Perf2.1 和 Perf3 测试命令。当前 recovery21.py 包括内容目录暂时缺失、恢复失败时按标题隔离及损坏日志拒绝放行的检查。worker21.py 另测线程互斥、停止时补记回执和关联项目跳过。cache21.cpp 增加文件尾部损坏隔离、记录数与长度不符、隔离失败及重建后写入的测试。

在仓库根目录用 Visual Studio x64 开发者命令行运行以下补充测试。保留断言。测试提取 Android 的卸载与清理函数，模拟文件系统和卸载后端。没有连接掌机。

~~~bat
python tools/rf-plus/tests/stability1.py stability1.cpp
cl /std:c++20 /EHsc /utf-8 /O2 /Iexternals\fmt\include stability1.cpp
stability1.exe
~~~

结果见 stability1-results.txt。旧版未开始的队列缺少清单指纹，需要重新扫描确认。实机回归请使用有独立备份的测试目录，覆盖同一游戏时检查停止、强制退出后的恢复、未完成回执、DLC 候选选择以及其他游戏缓存是否保持不变。

## Installer 2.1

在仓库根目录打开 Visual Studio x64 开发者命令提示符，使用 Python 3、Kotlin/JVM 和 C++20。编译时保留断言。

~~~bat
kotlinc src/android/app/src/main/java/org/citra/citra_emu/utils/CiaPlan.kt tools/rf-plus/tests/InstallerTest.kt -include-runtime -d installer-tests.jar
java -jar installer-tests.jar
python tools/rf-plus/tests/installer_test.py installer_test.cpp
cl /std:c++20 /EHsc /O2 /utf-8 installer_test.cpp
installer_test.exe
python tools/rf-plus/tests/recovery21.py
python tools/rf-plus/tests/worker21.py WorkerCheck.kt
kotlinc WorkerCheck.kt -include-runtime -d worker-tests.jar
java -jar worker-tests.jar
~~~

恢复测试编译原生事务头文件，在独立目录中创建模拟标题文件、存档及扩展数据，按文件重命名顺序中断进程，重启另一个进程检查恢复、重复恢复和重试。使用真实桌面文件和重命名，平台同步接口使用测试替身，未模拟物理断电造成的设备缓存丢失。队列测试提取生产代码中的停止、提交、重试、回执和排队逻辑，模拟安卓服务与文件安装。传输测试使用模拟读写。

实机回归请在单独备份的用户目录中进行。先安装可验证的本体和更新，建立游戏内存档，再测试覆盖中取消、提交阶段停止后续项目、锁屏安装和回到前台。核对安装记录、游戏版本、存档读取以及是否出现残留文件。请保留原始备份。

## Perf3

在仓库根目录用 Python 3 生成测试文件，在 Visual Studio x64 开发者命令提示符中执行以下命令。保留断言。

```bat
python tools/rf-plus/tests/perf3.py "%TEMP%\perf3_test.cpp"
cl /std:c++20 /O2 /EHsc /utf-8 /Fo"%TEMP%\perf3_test.obj" /Fe"%TEMP%\perf3_test.exe" "%TEMP%\perf3_test.cpp"
"%TEMP%\perf3_test.exe"
```

脚本从当前源码提取任务领取、完成通知、着色器等待、缓冲区记录和帧统计逻辑。线程竞争测试要求片元着色器只能编译一次。缓冲区测试用固定种子的随机操作，对比 Perf2.1 逐条等待模型和 Perf3 每次映射所需的提交进度。帧间隔测试覆盖分位数、50 毫秒边界、暂停和窗口长度。测试使用模拟调度器，不调用真实 Vulkan 驱动。调用次数包含对已经完成的提交进行检查的次数，不能换算为设备加速比例。

## Perf2.1

这两个独立 C++ 测试程序包含 Perf1 和 Perf2.1 的相关代码片段。请在有 RF Plus 源码和子模块的机器上，从 Visual Studio 2022 x64 Native Tools 命令行进入本目录。RF 指向项目根目录，ZSTD 指向含 include、lib 和 bin 的 Zstd 安装目录。启用断言，使用 C++20。

```bat
set "PATH=%ZSTD%\bin;%PATH%"
cl.exe /nologo /std:c++20 /O2 /utf-8 /EHsc /I"%RF%\src" /I"%RF%\externals\xxHash" /I"%ZSTD%\include" cache21.cpp /link /LIBPATH:"%ZSTD%\lib" libzstd.lib
cache21.exe
cl.exe /nologo /std:c++20 /O2 /utf-8 /EHsc /I"%RF%\externals\boost" gpu21.cpp
gpu21.exe
```

cache21 使用真实 Zstd 和 XXH3，文件系统和工作队列由测试代码模拟。测试覆盖中途短读、缓存损坏、短写、同步或重命名失败、备份回滚与恢复、跨读取窗口的替换和后续追加。文件写入调用次数为集中排队时的模拟值。gpu21 使用模拟时序、容器和驱动返回值测试纹理回收、并发申请、低内存回退和已有内存块的复用。测试没有连接 Android 掌机。

当前结果来自桌面模拟测试。实机对照建议固定设备、驱动、倍率和测试场景，分别记录首次进入、再次进入及切后台恢复后的帧耗时与峰值内存。
