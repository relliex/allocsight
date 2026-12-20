![AllocSight Banner](assets/zh-CN/banner.png?v=1.1.3-2)

[![License: MIT](https://img.shields.io/badge/License-MIT-0284c7.svg?style=flat-square)](../../LICENSE)
[![Standard: C++17](https://img.shields.io/badge/C%2B%2B-17-4f46e5.svg?style=flat-square)](../../src/allocsight.cpp)
[![Platform: Windows x64](https://img.shields.io/badge/Platform-Windows%20x64-0f766e.svg?style=flat-square)](../../CMakeLists.txt)
[![Dependencies: Zero](https://img.shields.io/badge/Dependencies-None-059669.svg?style=flat-square)](../../build.ps1)

[**English**](../../README.md) | [**简体中文**](README.zh-CN.md) | [**Español**](README.es.md) | [**Français**](README.fr.md) | [**Русский**](README.ru.md) | [**العربية**](README.ar.md)

---

## 目录

- [项目概述](#项目概述)
- [核心技术特性](#核心技术特性)
- [系统架构与执行管线](#系统架构与执行管线)
- [性能基准测试](#性能基准测试)
- [命令行接口参考](#命令行接口参考)
- [查询过滤器语法规范](#查询过滤器语法规范)
- [空间回收启发式诊断规则](#空间回收启发式诊断规则)
- [AI Agent 与 JSON 遥测集成](#ai-agent-与-json-遥测集成)
- [源码编译指南](#源码编译指南)
- [开源许可](#开源许可)

---

## 项目概述

**AllocSight** 是一款面向 Windows PC 与 Android 手机的高并发、零第三方依赖磁盘簇空间分析与 AI 精准空间清理命令行引擎。项目采用原生 C++17 标准直接构建于 Windows NT/Win32 内核接口、NTFS 原始 `$MFT`、Windows 便携设备（WPD/MTP）与 Android ADB 之上，专为开发者、系统管理员与自主 AI Agent 打造，在彻底剥离图形界面开销的同时提供亚秒级全盘存储遥测与三层精准清理诊断能力。

不同于仅统计文件逻辑字节长度的传统工具，AllocSight 直接按目标卷的真实 **NTFS 物理簇分配（Physical Cluster Allocation）** 进行空间核算，精确处理文件系统簇对齐、NTFS LZNT1/XPRESS 压缩、Windows CompactOS（`WofCompressedData`）、稀疏文件、云端零占用占位符、硬链接去重以及 NTFS 备用数据流（ADS）。

![AllocSight Terminal Output](assets/zh-CN/terminal-demo.png?v=1.1.3-2)

---

## 核心技术特性

1. **2×2 全平台双入口架构（电脑端 & 手机端）**
   - **PC 无管理员模式（`--non-admin`，默认）**：零 UAC 弹窗；动态调用 `ntdll.dll` 的 `NtOpenFile` 父句柄相对打开与 `NtQueryDirectoryFile`（自动回退 Win32 API），大幅降低路径解析与内核开销。
   - **PC 管理员 / NTFS 原始 `$MFT` 模式（`--admin` / `--mft`）**：以 4 MB 顺序 DMA 直接读取 NTFS 主文件表并结合零堆分配多核解析，彻底解决 `C:\` 系统盘权限拒访问题（`accessErrors = 0`）。非管理员或 AI Agent 调用时自动通过官方 `ShellExecuteExW("runas")` 发起 Windows UAC 确认框，授权后将提权结果与 JSON 无缝中继回原终端（无头 CI 可加 `--no-elevate` 禁弹窗）。
   - **手机 ADB 模式（`"adb:0"` / `"adb:<IP>:<PORT>"` / `--adb`）**：100% 全盘透视 `/data/data`、`/data/app`、应用可清理缓存与全深度 `/sdcard`（含 `Android/data` 与 `Android/obb`）；采用单进程零 `fork` 的 `find -printf` 引擎，并结合 `pm list packages` 交叉检测已卸载应用的残留孤儿目录，支持 USB 与无线 ADB 自动连接。
   - **手机 无 ADB / MTP 模式（`"mtp:0"` / `"wpd:0"` / `--no-adb`）**：无需开启 USB 调试与 `adb.exe`；采用跨目录 512 对象聚合批量拉取（`IPortableDevicePropertiesBulk`）、`fast-5key` 高速属性模式以及锁屏/USB 假死容错熔断保护。
   - **统一自动入口**：使用 `"mobile:0" --unlocaldisk`（或 `--mode <auto|non-admin|admin|mft|adb|no-adb|mtp>`）可自动优先选择在线 ADB 并在无调试时无缝回退至无 ADB MTP。
2. **精确物理簇核算 & 零 `CreateFileW` 硬链接去重**
   - 按目标卷簇大小精确对齐，准确计量 NTFS 压缩、稀疏文件、CompactOS `WofCompressedData` 以及云端 0 字节占位符。
   - `--hardlinks` 直接从 `FileIdFullDirectoryInformation`（或 `$MFT` 记录）内联提取 64 位 `FileId` 并写入 64 分片开放寻址 `FlatUint64Set`，无需对每个文件额外打开句柄。
   - `--ads` 通过 `FindFirstStreamW` 或原始 `$MFT` `$DATA` 属性审计 NTFS 备用数据流。
3. **重解析点（Reparse Point）死循环防护**
   基于 `<winnt.h>` 标准宏（`IsReparseTagNameSurrogate`、`IO_REPARSE_TAG_SYMLINK`、`IO_REPARSE_TAG_MOUNT_POINT`）严格阻断符号链接与目录交接点引发的无限递归死循环。
4. **三层 AI 精准空间清理引擎（`[SAFE]` / `[REVIEW]` / `[PROTECTED]`）**
   - **`[SAFE]`（零风险垃圾直清）**：包管理器与图形着色器缓存（`uv`、`pip`、`npm/_cacache`、`DXCache`、`ShaderCache`）、回收站、手机缩略图与云相册预览缓存（`.thumbnails`、`.photoShare\thumb`）、Android 应用运行缓存、已卸载游戏残留孤儿 OBB、轮转调试日志与崩溃转储。
   - **`[REVIEW]`（建议确认）**：已解压冗余压缩包、副本目录、可重建构建产物（`node_modules`、`.venv`、`target`）、社交软件大媒体目录、`.apk`/`.exe`/`.msi` 安装包（不盲目自动删）、已卸载应用残留 `Android/data` 与陈旧大文件（嵌套目录自动零重复累加）。
   - **`[PROTECTED]`（个人重要数据护栏）**：自动锁定 `DCIM\Camera`、`CallRecord`/`Recordings`、`Documents`、设备备份等重要个人目录，禁止进入自动清理候选并在 JSON 的 `protectedPaths` 与 Markdown 报告保护表中显式标明，确保 AI 绝不误删重要文件。
5. **一键跳转 Markdown 与结构化 JSON 报告**
   导出带 RFC 8089 百分号编码 `file:///` URI 的 Markdown 报告（`allocsight report`）与完整遥测 JSON（`-j`）。

---

## 系统架构与执行管线

![AllocSight System Architecture](assets/zh-CN/architecture.png?v=1.1.3-2)

代码库采用模块化头文件架构，位于 [`src/`](../../src/) 目录下：

| 模块文件 | 核心职责说明 |
| :--- | :--- |
| [`src/alloc_types.hpp`](../../src/alloc_types.hpp) | `NodeArena` 内存池（`64 KB`–`1 MB`）、可平凡析构 `FsNode`（`104 B`）、两级倾斜感知 `aggregateParallel()`、`FlatUint64Set`/`FlatStringMap`、`VolumeMetrics`、提权检测与 `SeBackupPrivilege`/`SeManageVolumePrivilege` 权限获取、RFC 8089 URI 编码。 |
| [`src/alloc_scanner.hpp`](../../src/alloc_scanner.hpp) | `ParallelScanner` 原生 NT 相对句柄目录遍历（`NtOpenFile` + `NtQueryDirectoryFile`，自动回退 `FindFirstFileExW`）、零 `CreateFileW` 64 分片硬链接去重、重解析点死循环拦截及 `NtfsStreamInspector`。 |
| [`src/alloc_mft.hpp`](../../src/alloc_mft.hpp) | `MftScanner` 管理员模式原始 NTFS `$MFT` 4 MB 顺序 DMA + 零堆分配并行解析器（USA 扇区校验、扩展记录合并、DOS 8.3 去重、硬链接、ADS 与 CompactOS `WofCompressedData`）。 |
| [`src/alloc_wpd.hpp`](../../src/alloc_wpd.hpp) | `WpdManager` 与 `WpdScanner` 零依赖无 ADB MTP/WPD 引擎（`mtp:` / `wpd:`），支持跨目录 512 对象聚合批量属性拉取、`fast-5key` 高速模式、只读会话与 USB 假死容错熔断。 |
| [`src/alloc_adb.hpp`](../../src/alloc_adb.hpp) | `AdbManager` 与 `AdbScanner` Android ADB 全盘扫描引擎（`adb:0`、`adb:<IP>:<PORT>`），整合 `df -k`、`dumpsys diskstats`、`pm list packages` 孤儿残留比对与单进程零 `fork` `find -printf` 真实 `/sdcard` 建树。 |
| [`src/alloc_filter.hpp`](../../src/alloc_filter.hpp) | `QueryFilter` 非递归双指针通配符匹配、`FlatStringMap` 扩展名映射、大小下界子树剪枝、数值优先求值与硬链接保真过滤。 |
| [`src/alloc_views.hpp`](../../src/alloc_views.hpp) | `ReportEngine` 六大视图渲染器、在线 Top-K 最小堆剪枝、O(1) 分类桶、三层 `[SAFE]`/`[REVIEW]`/`[PROTECTED]` 诊断引擎与 JSON 遥测。 |
| [`src/allocsight.cpp`](../../src/allocsight.cpp) | 宽字符命令行入口（`wmain`）、2×2 双入口路由、Windows 原生 UAC `ShellExecuteExW("runas")` 自动提权与输出/JSON 中继、结构化错误报告。 |

---

## 性能基准测试

> **开源同行、业界标杆横评与坦诚选型指南**

只拿原生 C++ 工具去和脚本对比很容易产生“第一名幻觉”。真正极客、坦诚的做法，是把开源社区与业界公认最快、最成熟的扫盘工具——包括 Rust/Go 开源 CLI 标杆（**`dua`**、**`gdu`**、**`erdtree`**、**`diskus`**、**`pdu`**、**`dust`**，以及纯遍历天花板参考 **`fd`**）、微软官方 **`Sysinternals du64`**，以及 Windows `$MFT`/常驻索引王者（**`WizTree`**、**`Everything`**）——全部请上同一张测试台。**我们的目标不是证明自己天下第一，而是把真实数据摊开，让用户拥有自由选择更好工具的权力，也让我们自己明确下一轮赶超的方向。**

### 1. 十万文件子树同盘基准（无管理员，合成 NTFS 语料库）

在 **Windows 11 x64 NVMe SSD（12 核 16 线程）** 的同一块非系统 NTFS 卷（4 KB 簇）上生成包含 **100,000 个文件、1,101 个目录**（单文件 512 B）的确定性测试集。全部 16 项对比均在**同一卷、同一会话、统一原生 `> NUL` 输出重定向**的热缓存下实测（`< 1 s` 工具取 5 轮中位数，`> 1 s` 取 2–3 轮中位数；可通过 [`benchmarks/run_benchmark.ps1`](../../benchmarks/run_benchmark.ps1) 一键复现）：

![AllocSight Benchmark Comparison](assets/zh-CN/benchmark.png?v=1.2.0-peers)

| 工具 / 开源项目 | 协议 / 语言 | 端到端耗时 | 吞吐速率 | 相对倍率 | 跨平台支持 | 核心特点与客观取舍 |
| :--- | :---: | :---: | :---: | :---: | :---: | :--- |
| **AllocSight v1.2.0 (`-t 16`)** | MIT / C++17 | **61.0 ms** | **1,638,675 /s** | **1.00x (基准)** | Windows (+Android) | NT 相对句柄 + 4 KB 物理簇计量 + JSON + 3 级 AI 清理 |
| **[`dua` v3.2.0](https://github.com/Byron/dua-cli)** (`aggregate`) | MIT / Rust | **77.4 ms** | **1,291,601 /s** | **慢 1.27x** | **Win / Linux / macOS** | **实测反超 AllocSight `-t 4`**；自带交互 TUI (`dua i`)、SVG 火焰图、快照对比（Win 下为逻辑字节） |
| **AllocSight v1.2.0 (`-t 4`)** | MIT / C++17 | **80.1 ms** | **1,248,995 /s** | 慢 1.31x | Windows (+Android) | AI 智能体 4 线程配额模式，留出 12 个逻辑核余量 |
| **[`fd` v10.5.2](https://github.com/sharkdp/fd)** *(纯遍历参考)* | MIT / Rust | **89.4 ms** | **1,118,750 /s** | 慢 1.47x | **Win / Linux / macOS** | Rust `ignore` 库纯并行遍历参考（仅列路径，不累加体积） |
| **[`gdu` v6.0.0](https://github.com/dundee/gdu)** (`-n -p -c`) | MIT / Go | **127.9 ms** | **782,048 /s** | 慢 2.10x | **Win / Linux / macOS** | 交互式 TUI、内置 **Web UI**、SQLite/BadgerDB 持久化缓存、压缩包浏览 |
| **Robocopy** (`/MT:16 /NFL /NDL`) | Windows 内置 | **165.1 ms** | 605,764 /s | 慢 2.71x | Windows | 零安装；仅扁平文本汇总、仅逻辑字节 |
| **PowerShell 7.6** (`.NET EnumFiles`) | MIT / .NET | **165.7 ms** | 603,413 /s | 慢 2.72x | 跨平台 | 迭代迅速；仅逻辑字节，需手动捕获 ACL 异常 |
| **AllocSight v1.2.0 (`-t 1`)** | MIT / C++17 | **170.1 ms** | 587,923 /s | 慢 2.79x | Windows (+Android) | 单线程模式；与 16 线程 Robocopy 及 .NET 基本持平 |
| **Python 3.13** (`os.scandir`) | PSF / Python | **261.1 ms** | 382,980 /s | 慢 4.28x | 跨平台 | 受 GIL 单线程限制；复用 `DirEntry.stat` 缓存，仅逻辑字节 |
| **[`erdtree` v3.1.2](https://github.com/solidiquis/erdtree)** (`logical`) | MIT / Rust | **262.7 ms** | 380,734 /s | 慢 4.31x | **Win / Linux / macOS** | 精美彩色目录树与 `.gitignore` 感知 *(Windows 物理模式因逐文件查询为 23.3 s)* |
| **Node.js v24** (`fs.readdir+stat`) | MIT / JS | **1,001.5 ms** | 99,850 /s | 慢 16.42x | 跨平台 | 同块非系统盘实测（无 `C:\` Defender 额外惩罚）；触发 10 万次 stat |
| **[`diskus` v0.9.0](https://github.com/sharkdp/diskus)** | MIT / Rust | **1,558.0 ms** | 64,185 /s | 慢 25.54x | **Win / Linux / macOS** | 极简 `du -sh`；Windows 逐文件查询耗时较高（Linux 下极快） |
| **[`pdu` v0.24.1](https://github.com/KSXGitHub/parallel-disk-usage)** | Apache-2.0 / Rust | **1,566.8 ms** | 63,822 /s | 慢 25.69x | **Win / Linux / macOS** | 终端柱状树与 JSON 输入输出；Windows 存在逐文件元数据开销 |
| **[`dust` v1.2.8](https://github.com/bootandy/dust)** | Apache-2.0 / Rust | **1,573.7 ms** | 63,544 /s | 慢 25.80x | **Win / Linux / macOS** | 备受欢迎的树形条 CLI；Linux/macOS 表现优异（Windows 逐文件 stat 开销） |
| **PowerShell 7.6** (`Get-ChildItem`) | MIT / .NET | **2,399.5 ms** | 41,675 /s | 慢 39.34x | 跨平台 | 进程启动 + `FileInfo` 对象开销重；默认跟随交接点 |
| **Sysinternals `du64`** (`-q`) | 微软官方 | **17,687.2 ms** | 5,654 /s | 慢 289.95x | Windows | 微软官方 Win32 CLI；单线程 + 逐文件 `GetCompressedFileSizeW` |

### 2. 百万级全盘正面对决（约 275 万文件、33.3 万目录，脱敏实测）

在包含数百万文件的真实 NTFS 大卷上，**常驻内存索引**、**原始 `$MFT` 直读**与**无管理员目录遍历**之间的架构差异会被彻底放大（同一大卷，除注明外为热缓存实测）：

| 工具 / 引擎 | 访问层级 | 耗时 (~275 万文件) | 架构说明与客观对比 |
| :--- | :---: | :---: | :--- |
| **[`Everything`](https://www.voidtools.com/)** *(架构参照)* | 常驻服务 (`$MFT` + USN) | **< 0.05 s** *(查询)* | **瞬时查询天花板**：靠常驻提权后台服务维护内存索引，桌面秒搜无对手 |
| **AllocSight v1.2.0 (`--admin`)** | 原始 NTFS `$MFT` (`SEQUENTIAL_SCAN`) | **2.04 s** *(热)* / **~4.96 s** *(冷+UAC)* | 零常驻进程 CLI（热缓存内部解析 `1.95 s`，`accessErrors = 0`），直接输出 JSON 与 3 级清理报告 |
| **[`WizTree` v4.35](https://diskanalyzer.com/)** (`/admin=1`) | 原始 NTFS `$MFT` (`/exportmaxdepth=2`) | **4.77 s** *(多轮高度稳定)* | Windows 可视化矩形树图王者 + CLI 导出（个人免费）；推测采用无缓冲直读，冷热缓存表现稳定 |
| **AllocSight v1.2.0 (`--non-admin`)** | Win32 NT 相对句柄 (`-t 16`) | **7.63 s** | 无需 UAC；完整内存树 + 双口径大小（`--hardlinks` 为 `7.27 s`） |
| **[`fd` v10.5.2](https://github.com/sharkdp/fd)** (`--unrestricted`) | 无管理员 Rust `ignore` (`> NUL`) | **8.38 s** | 纯并行目录遍历参考（不计算文件大小） |
| **[`dua` v3.2.0](https://github.com/Byron/dua-cli)** (`aggregate`) | 无管理员 Rust `jwalk`/rayon | **8.78 s** | 仅比 AllocSight 无管理员慢 **15%**，且跨平台自带交互 TUI 与火焰图 |
| **[`gdu` v6.0.0](https://github.com/dundee/gdu)** (`-n -p -c`) | 无管理员 Go 协程 | **9.89 s** | 跨平台 Go，内置交互 TUI、Web UI 与持久化 DB 缓存 |
| **Robocopy** (`/MT:16 /NFL /NDL`) | 无管理员 Windows 内置 | **28.34 s** | 仅纯文本汇总 |
| **[`erdtree` v3.1.2](https://github.com/solidiquis/erdtree)** (`logical`) | 无管理员 Rust 树 | **33.44 s** | 丰富的彩色目录树视图 |

> **Android 移动端压测验证（约 5.6 万 `/sdcard` 文件 + 全量 `/data` 分区，脱敏实测）**：无线 ADB 模式 **24.05 s** 实现 100% 存储无死角审计（含 `Android/data`、`/data/data`、`/data/app`、可清理缓存与卸载残留目录，`accessErrors = 0`）；无 ADB MTP 模式批量属性查询提速 **5.4×**，`fast-5key` 再快 **2.3×**。

### 3. 坦诚选型指南：什么时候你应该选择别的工具？

每个工具都有最适合它的战场，我们把选择权完全交给用户：

| 如果你的核心需求是…… | 更推荐的选择 | 客观原因 |
| :--- | :--- | :--- |
| **全天候秒搜（<50 ms）全电脑任意文件与体积** | **[Everything](https://www.voidtools.com/)** | 常驻后台实时监听 NTFS USN 日志，查询速度比任何一次性扫描器快 1–2 个数量级。 |
| **人类鼠标点选、可视化矩形树图（Treemap）探索** | **[WizTree](https://diskanalyzer.com/)** 或开源 **[WinDirStat 2.x](https://github.com/windirstat/windirstat)** | AllocSight 是纯 CLI 工具、没有图形界面；肉眼直观排盘 WizTree 与新版 WinDirStat 2.x 体验无可替代。 |
| **跨平台（Linux / macOS / Windows）或终端交互式 TUI 清理** | **[dua](https://github.com/Byron/dua-cli)**、**[gdu](https://github.com/dundee/gdu)** 或 **[dust](https://github.com/bootandy/dust)** | AllocSight 仅面向 Windows（+ 连接的 Android）；`dua` 与 `gdu` 全平台通用且自带 TUI / Web UI / 火焰图，在 Windows 上同样极快。 |
| **面向 AI Agent / 自动化的零常驻 Windows + 手机精准空间清理** | **AllocSight** | 集合 NT 相对句柄、UAC 提权 `$MFT`、物理簇/CompactOS/硬链接精准计量、Android ADB/MTP 双模式与 `[SAFE]`/`[REVIEW]`/`[PROTECTED]` JSON 护栏。 |

### 多 Agent 与多盘高并发扫描拓扑指南

1. **物理 SSD 共宿主隔离**：优先并发扫描位于*不同物理磁盘*上的分区（`Get-Partition | Select DiskNumber, DriveLetter`），同一物理盘上的分区建议串行扫描，避免打满 NVMe 队列。
2. **CPU 线程配额控制**：多 Agent 并发时指定 `-t <核心数 / Agent 数>`（例如 16 线程机器跑 4 个 Agent 用 `allocsight tree C:\ -t 4 -q`），可减少高达 70% 上下文切换开销。
3. **系统盘（`C:`）微过滤开销**：无管理员扫描 `C:\` 会受 Windows Defender（`WdFilter.sys`）与 ACL 校验影响；传入 `--admin`（`$MFT` 模式）可直接绕过逐文件微过滤拦截。

---


## 命令行接口参考

### 命令格式

```text
allocsight <command> [path] [options]
```

### 子命令列表

| 子命令 | 功能描述 |
| :--- | :--- |
| `drives` | 列出本机所有已挂载逻辑卷的文件系统类型、簇大小、总容量、已分配空间与使用率。 |
| `audit <path>` | **AI 首选单次全景入口**：一次扫盘全量输出 `volume`、`tree`（含文件/目录数与最新修改日期）、全部类别/扩展名、重型文件/目录、3 级清理诊断、`osManagedPaths`、`topUnclassifiedDirs`、内置 `aiGuidance` 风险提示与完整 `telemetry`。 |
| `dump <path>` | 以流式 NDJSON/JSONL 零截断导出整棵树 100% 的每一个目录和文件（O(1) 内存），供 AI 脚本全盘分析。 |
| `tree <path>` | 按物理磁盘簇占用从大到小输出多级目录比例树视图（默认 PC `-d 2` / 手机 `-d 4`，同级零截断）。 |
| `top <path>` | 跨子树全局排序并列出占用最大的文件或目录（指定 `-m` 或 `-n 0` 时全量输出不截断）。 |
| `categories <path>` | 按 AI/开发者文件分类与全部扩展名全量汇总占用。 |
| `analyze <path>` | 执行全量无截断的 3 级清理诊断，同步输出 `osManagedPaths`、`topUnclassifiedDirs` 与内置 `aiGuidance`。 |
| `report <path>` | 生成包含可点击 `file:///` 路径链接与 AI 安全提示的结构化 Markdown 磁盘清理报告。 |

### 参数选项

| 选项标志 | 参数值 | 默认值 | 说明 |
| :--- | :--- | :--- | :--- |
| `-f`, `--filter` | `<expr>` | *(无)* | 在聚合与渲染前应用分号分隔的过滤条件表达式。 |
| `-d`, `--depth` | `<int>` | `2` PC / `4` 手机（`audit` PC 为 `3`） | 展开**显示**的最大目录层级深度（`-1` 为不限制），不截断物理扫描范围。 |
| `--scan-depth` | `<int>` | `-1`（不限制） | 显式限制扫描阶段遍历深度（适合慢速 MTP 便携设备按浅层探测）。 |
| `-n`, `--top` | `<int>` | `0`（不限） | 限制输出条数（`audit`/`analyze`/`tree`/`categories`/`report`/`dump` 默认 `0` 全量不截断；无 `-m` 的纯 `top` 默认 `100`）。 |
| `-m`, `--min-size` | `<size>` | `0` | 最小显示空间阈值（如 `50mb`、`1gb`）。 |
| `-t`, `--threads` | `<int>` | `auto` | 指定并发扫描工作线程数 `1..256`（默认根据 CPU 硬件并发数自动设定为 `8..16`）。 |
| `-o`, `--output` | `<file>` | `stdout` | 将输出结果直接写入指定文件（UTF-8 编码）。 |
| `--files` | *(无)* | `false` | 在 `top`、`tree` 或 `dump` 视图中仅包含普通文件。 |
| `--folders` | *(无)* | `false` | 在 `top`、`tree` 或 `dump` 视图中仅包含目录。 |
| `--ads` | *(无)* | `false` | 使用 `FindFirstStreamW` 或原始 `$MFT` 扫描 NTFS 备用数据流。 |
| `--hardlinks` | *(无)* | `false` | 去重 NTFS 硬链接（配合每目录 `hasHardLinkInSubtree` 位剪枝）。 |
| `--logical` | *(无)* | `false` | 按逻辑字节大小而非物理簇分配大小进行排序和展示。 |
| `--no-cache` | *(无)* | `false` | 绕过 180 秒自动失效的 ADB / MTP 本地快照缓存，强制实时重扫。 |
| `--direct-io` | *(无)* | `false` | 管理员原始 `$MFT` 扫描启用 `FILE_FLAG_NO_BUFFERING`（避免污染系统页缓存）。 |
| `--non-admin` | *(无)* | `auto` | 强制使用无管理员 `win32-nt` 引擎（零 UAC 弹窗）。 |
| `--admin`, `--mft` | *(无)* | `auto` | 强制使用管理员原始 NTFS `$MFT` 异步 DMA 引擎；非管理员时自动弹出官方 Windows UAC 确认框并通过命名管道实时转发进度。 |
| `--no-elevate` | *(无)* | `false` | 禁止弹窗并在无权限时直接返回 JSON `requiresAdmin: true`（适合无头 CI）。 |
| `--adb` | *(无)* | `auto` | 强制启用 Android ADB 深度存储模式（自动开启 `--unlocaldisk`）。 |
| `--no-adb`, `--mtp` | *(无)* | `auto` | 强制启用无 ADB 批量 WPD/MTP 模式（无需 USB 调试，自动开启 `--unlocaldisk`）。 |
| `--mode` | `<name>` | `auto` | 统一模式开关：`auto`、`non-admin`、`admin`、`mft`、`adb`、`no-adb`、`mtp`。 |
| `--unlocaldisk` | *(无)* | `false` | 启用非本地/手机设备扫描（支持 `mobile:0`、`adb:0`、`adb:<IP>:<PORT>`、`mtp:0`、`wpd:0`）。 |
| `-j`, `--json` | *(无)* | `false` | 输出全量结构化 JSON（内置 `aiGuidance`、`osManagedPaths`、`topUnclassifiedDirs`、`protectedPaths` 与完整 `telemetry`），供 AI Agent 调用。 |
| `-q`, `--quiet` | *(无)* | `false` | 静默模式，不在 `stderr` 输出扫描耗时与遥测摘要。 |

### 常用命令示例

```powershell
# 1. 查看本地磁盘概览（加 --unlocaldisk 同时探测已连接手机）
allocsight drives
allocsight drives --unlocaldisk

# 2. AI 推荐入口：单次全量无截断全景简报（零盲区 + 内置 aiGuidance 风险提示）
allocsight audit D:\ -d 3 -j
allocsight audit C:\ --admin --hardlinks --ads -d 3 -j
allocsight audit "mobile:0" --unlocaldisk -j

# 3. 100% 全树原始 NDJSON/JSONL 流式导出（供 AI 脚本深度检索）
allocsight dump C:\ --admin --hardlinks -o c_full.jsonl
allocsight dump "adb:0" --unlocaldisk -o phone_full.jsonl

# 4. 无管理员扫描 D:\（零 UAC）
allocsight tree D:\ --non-admin -d 3 -m 100mb

# 5. 管理员 / NTFS 原始 $MFT 深度审计 C:\（自动发起 UAC 确认并实时显示进度）
allocsight analyze C:\ --admin --direct-io -j
allocsight tree C:\ --admin --hardlinks -d 2

# 6. 筛选 D:\ 中大于 500 MB 且超过 30 天未修改的全部 AI 模型权重
allocsight top D:\ --files -f "category:AI Models; allocated>500mb; modified>30days"

# 7. 导出含 [SAFE] / [REVIEW] / [PROTECTED] 三层表格与 AI 安全提示的 Markdown 报告
allocsight report C:\ --admin -o cleanup_report.md -q

# 8. 显式 ADB 模式（支持 USB 与无线 IP:PORT；覆盖 /data/local/tmp 与外置 /storage/*）
allocsight tree "adb:0" --unlocaldisk
allocsight analyze "adb:192.168.x.x:5555" --unlocaldisk -j
allocsight analyze "adb:0" --unlocaldisk --no-cache -j
allocsight tree "adb:0/DCIM" --unlocaldisk -d 2

# 9. 显式无 ADB 模式（MTP/WPD — 无需 USB 调试，支持 180 秒本地快照缓存）
allocsight analyze "mtp:0" --unlocaldisk
allocsight tree "mtp:0\Download" --unlocaldisk -d 2
```

### 智能手机与便携式存储扫描（双入口：ADB 模式 & 无 ADB MTP 模式）

AllocSight 为手机端提供**互补双引擎**（通过 `--unlocaldisk` 或 `--adb` / `--no-adb` 显式启用）：

- **ADB 模式（`"adb:0"`、`"adb:<IP>:<PORT>"`、`--adb`）— 100% 全盘无死角透视**：
  - 单次复合调用整合 `df -k`、`dumpsys diskstats`、`pm list packages` 与单进程零 `fork` 的 `find -printf`，完整穿透 `/storage/emulated/0`（含 `Android/data` 与 `Android/obb`）。
  - 彻底透视 `/data/data`、`/data/app`、应用可清理缓存（细化至 `≥ 2 MB`）及**已卸载应用残留的孤儿目录**；支持 USB 与无线 TCP ADB 自动连接。
- **无 ADB / MTP 模式（`"mtp:0"` / `"wpd:0"`、`--no-adb`）— 零调试即插即扫**：
  - 无需开启开发者选项与 USB 调试，基于 `IPortableDevicePropertiesBulk` 跨目录 512 对象聚合拉取、`fast-5key` 高速属性模式与 USB 假死容错熔断（`0x802A0006`）。
  - 自动在结果与 JSON 中显式报告 MTP 不可见的系统私有 `/data` 空间（`visibilityNote`），避免 AI 误判。
- **统一入口（`"mobile:0"`）与子目录直达**：`"mobile:0" --unlocaldisk` 自动优先选择在线 ADB 并在未开调试时无缝回退至无 ADB MTP；两种模式均支持子目录直达（如 `"adb:0/DCIM"`、`"mtp:0\Download"`）。

---

## 查询过滤器语法规范

过滤表达式（`-f "<expr>"`）由一个或多个以分号（`;`）分隔的子句组成。在任意子句前添加 `!` 或 `-` 表示排除（取反）。

| 过滤类型 | 语法格式 | 示例 | 匹配语义 |
| :--- | :--- | :--- | :--- |
| **文件名通配** | `<pattern>` | `*.gguf;*.safetensors` / `!*.log` | 使用非递归双指针算法匹配文件名通配符（`*`、`?`）。 |
| **目录名通配** | `dir:<pattern>` 或 `<pattern>/` | `dir:node_modules;dir:.venv` / `!dir:windows` | 匹配或排除位于指定名称父目录（任意嵌套深度）下的文件。 |
| **空间上下界** | `[metric]<op><value><unit>` | `>100mb` / `allocated>1gb` / `logical<4kb` | 指标：`allocated`（`alloc`, `cluster`, `disk`）、`logical`（`log`, `size`）。单位：`b`, `kb`, `mb`, `gb`, `tb`。 |
| **时间与文件年龄** | `[field]<op><value><unit>` | `>6months` / `created>30days` / `accessed<7d` | 字段：`modified`（`mtime`, `mod`, `age`）、`created`（`ctime`）、`accessed`（`atime`）。单位：`s`, `m`, `h`, `d`, `w`, `mo`, `y`。 |
| **内置文件分类** | `category:<name>` | `category:AI Models` / `!category:Archives` | 匹配内置的开发者/AI 文件类型分组（模型权重、压缩包、虚拟磁盘、媒体等）。 |
| **系统文件属性** | `attr:<flags>` | `attr:hidden+system` / `attr:sparse-readonly` | 标志：`archive`, `system`, `readonly`, `hidden`, `compressed`, `encrypted`, `offline`, `temporary`, `sparse`, `ads`。 |

---

## 空间回收启发式诊断规则

`analyze` 与 `report` 子命令会对扫描生成的 `FsNode` 树执行以下确定性启发式规则检测：

| 规则标识 | 安全等级 | 判定逻辑说明 |
| :--- | :---: | :--- |
| `recycle_bin` | `SAFE` | 非空的系统回收站目录（`$Recycle.Bin` 或 `RECYCLER`）。 |
| `mobile_trash_thumbnails` | `SAFE` | 手机回收站与可重建相册缩略图/预览缓存（`.RecycleBinHW`、`.Trash`、`.thumbnails`、`.photoShare\thumb` $\ge 1\text{ MB}$）。 |
| `android_orphan_obb` | `SAFE` | 已卸载游戏残留的孤儿 `Android/obb/<包名>` 扩展包目录（经 ADB `pm list packages` 交叉校验）。 |
| `safe_temp_cache` | `SAFE` | 明确缓存与日志目录（`temp`, `cache`, `dxcache`, `_cacache`, `crashpad`, `shadercache`, `xlog`, `flog`, `msflogs`, `ad_cache`）$\ge 10\text{ MB}$（PC）/ $\ge 2\text{ MB}$（手机）。 |
| `orphan_staging` | `SAFE` | 安装中断残留的运行时暂存目录或自动化浏览器临时配置目录，且占用 $\ge 20\text{ MB}$。 |
| `logs_and_temp_files` | `SAFE` | `.log`、`.log.*` 轮转日志、`.xlog`、`.xcrash`、`.dmp`、`.tmp`、`.bak`、`.old`、`.crdownload`、`.part` 文件 $\ge 10\text{ MB}$（PC）/ $\ge 1\text{ MB}$（手机）。 |
| `android_orphan_app_data` | `REVIEW` | 已卸载应用残留的 `Android/data/<包名>` 或 `Android/media/<包名>` 目录（提醒确认无导出个人文件后清理）。 |
| `mobile_app_media_cache` | `REVIEW` | 社交/即时通讯软件大媒体目录（`WeiXin`、`MicroMsg`、`QQ`、`Telegram`、`Screenshots` $\ge 50\text{ MB}$）。 |
| `mobile_installers` | `REVIEW` | 手机端残留安装包（`.apk`、`.xapk`、`.apks`、`.exe`、`.msi` $\ge 10\text{ MB}$）——不盲目自动删除。 |
| `already_extracted_archive` | `REVIEW` | 体积 $\ge 50\text{ MB}$ 的压缩包（`.zip`, `.7z`, `.rar`, `.tar.gz`, `.tgz`），且同一父目录下已存在同名解压文件夹。 |
| `duplicate_copy_folder` | `REVIEW` | 目录名包含副本标记（`- 副本`, `- Copy`, `old_backup`）且占用 $\ge 50\text{ MB}$。 |
| `dev_artifacts` | `REVIEW` | 可通过包管理器或编译器随时重建的依赖与构建产物目录（`node_modules`, `.venv`, `venv`, `__pycache__`, `target`）且占用 $\ge 50\text{ MB}$。 |
| `large_archives_installers` | `REVIEW` | 体积 $\ge 100\text{ MB}$ 的独立镜像、Python Wheel 包、调试符号或安装程序（`.iso`, `.whl`, `.conda`, `.msi`, `.pdb`）。 |
| `wsl_docker_vhdx` | `REVIEW` | WSL2 或 Docker Desktop 虚拟磁盘镜像（`ext4.vhdx` $\ge 2\text{ GB}$）；可通过 `wsl --shutdown` 和 `diskpart compact` 回收稀疏空间。 |
| `package_manager_caches` | `REVIEW` | 构建工具、包管理器与 AI 模型缓存（`.gradle`, `.m2`, `go-build`, `huggingface` $\ge 50\text{ MB}$）。 |
| `ide_system_caches` | `REVIEW` | IDE 工作区索引与符号缓存（`.vs`, `.idea`, `workspaceStorage` $\ge 50\text{ MB}$）。 |
| `bloated_git_pack` | `REVIEW` | 膨胀的 Git 对象包存储（`.git/objects/pack` $\ge 200\text{ MB}$）；可运行 `git gc --prune=now` 回收空间。 |
| `stale_large_files` | `REVIEW` | 体积 $\ge 250\text{ MB}$（PC）/ $\ge 50\text{ MB}$（手机，保护区外）且超过 180 天未修改的陈旧文件。 |
| `protected_personal_data` | `PROTECTED` | 个人重要数据护栏（`DCIM\Camera`、`CallRecord`/`Recordings`、`Documents`、设备备份）——排除在自动清理之外并在 `protectedPaths` 显式列出。 |

---

## AI Agent 与 JSON 遥测集成

在任意子命令后附加 `-j` / `--json` 参数，程序将在标准输出生成严格转义的 UTF-8 JSON 数据，并自动关闭 `stderr` 进度输出。所有扫描响应均附带 `telemetry` 对象（包含 `version`、`elapsedMs`、`filesCount`、`dirsCount`、`accessErrors`、`hardLinksDeduped`、`wasCancelled` 等），且遇到参数或路径异常时也会在 `stdout` 返回结构化 `{"error": "..."}`，确保 Agent 解析器不会崩溃：

```json
{
  "root": "D:\\",
  "totalAllocatedBytes": 1429365116108,
  "safeReclaimableBytes": 34359738368,
  "safeReclaimableFormatted": "32.0 GB",
  "reviewReclaimableBytes": 103079215104,
  "reviewReclaimableFormatted": "96.0 GB",
  "protectedPersonalBytes": 0,
  "protectedPersonalFormatted": "0 B",
  "candidates": [
    {
      "tier": "SAFE",
      "category": "safe_temp_cache",
      "reason": "Cache / temporary / crash-dump directory (>= 10 MB)",
      "type": "directory",
      "allocatedBytes": 23085449216,
      "allocatedFormatted": "21.5 GB",
      "modified": "2026/09/15",
      "path": "D:\\Cache\\pip\\http-v2",
      "fileUri": "file:///D:/Cache/pip/http-v2"
    }
  ],
  "protectedPaths": [],
  "osManagedPaths": [],
  "topUnclassifiedDirs": [],
  "aiGuidance": {
    "platform": "windows",
    "highRiskDoNotManualDelete": [
      "Windows\\WinSxS: NEVER delete manually — reclaim safely via elevated 'dism /Online /Cleanup-Image /StartComponentCleanup'."
    ]
  },
  "telemetry": {
    "version": "1.2.1",
    "scanMode": "win32-nt",
    "isAdmin": false,
    "elapsedMs": 62.90,
    "filesCount": 100000,
    "dirsCount": 1101,
    "altStreamsCount": 0,
    "hardLinksDeduped": 0,
    "hardLinksBytesSaved": 0,
    "accessErrors": 0,
    "threadsUsed": 16,
    "backupPrivilege": false,
    "wasCancelled": false
  }
}
```

关于 AI Agent 的详细调用规范与版本更新记录，请参阅 [`SKILL.md`](../../SKILL.md) 与 [`CHANGELOG.md`](../../CHANGELOG.md)。

---

## 源码编译指南

AllocSight 仅需支持 C++17 的 Windows x64 编译器（`MinGW-w64 GCC/Clang` 或 `MSVC`），仅链接 Windows 标准系统库（`kernel32`、`advapi32`、`shell32`、`ole32`、`oleaut32`、`portabledeviceguids`、`uuid`）。

### 方式一：PowerShell 构建脚本（MinGW-w64）

```powershell
.\build.ps1
```

或直接单行编译：

```powershell
g++ -O3 -s -std=c++17 -municode -static src/allocsight.cpp -lole32 -loleaut32 -lportabledeviceguids -luuid -ladvapi32 -lshell32 -o allocsight.exe
```

### 方式二：CMake（支持 MSVC 或 MinGW-w64）

```powershell
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

---

## 开源许可

本项目基于 [MIT License](../../LICENSE) 许可协议发布。Copyright (c) 2026 AllocSight Contributors.
