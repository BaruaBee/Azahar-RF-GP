# RF Plus 桌面回归测试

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
