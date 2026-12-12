# RF Plus Perf2.1 桌面回归测试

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
