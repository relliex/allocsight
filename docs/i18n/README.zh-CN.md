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

**AllocSight** 是一款面向 Windows 平台的高并发、零第三方依赖的磁盘簇空间分析与自动化清理诊断命令行引擎。项目采用原生 C++17 标准直接构建于 Win32 文件管理内核接口之上，专为软件工程师、系统管理员以及自动化 AI Agent 打造，在彻底剥离图形渲染开销的同时提供亚秒级到秒级的全盘存储遥测能力。

不同于仅统计文件逻辑字节长度（`nFileSizeLow` / `nFileSizeHigh`）的传统目录统计工具，AllocSight 直接按目标卷的真实 **NTFS 物理簇分配（Physical Cluster Allocation）** 进行空间核算，精确处理文件系统簇对齐、NTFS LZNT1/XPRESS 透明压缩、稀疏文件（Sparse Files）、云端零占用占位符以及 NTFS 备用数据流（ADS）。

![AllocSight Terminal Output](assets/zh-CN/terminal-demo.png?v=1.1.3-2)

---

## 核心技术特性

1. **高并发内核级目录枚举**
   通过最小化锁竞争的多线程工作队列（`ParallelScanner`）调度 8 至 16 个工作线程。每个工作线程调用 `FindFirstFileExW`，并启用 `FindExInfoBasic`（跳过 8.3 短文件名查询）与 `FIND_FIRST_EX_LARGE_FETCH`（开启内核大页目录缓冲批量读取）。
2. **精确的物理磁盘簇核算**
   - 根据 `GetDiskFreeSpaceW` 获取的目标卷簇大小（Cluster Size）精确计算物理对齐字节数。
   - 对带有 `FILE_ATTRIBUTE_COMPRESSED` 或 `FILE_ATTRIBUTE_SPARSE_FILE` 属性的文件，通过 `GetCompressedFileSizeW` 读取真实磁盘落盘字节。
   - 自动识别未落盘的云同步占位文件（`FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS`、`FILE_ATTRIBUTE_RECALL_ON_OPEN`、`FILE_ATTRIBUTE_OFFLINE`）并将其物理簇占用记为 `0`，避免 OneDrive 等云盘虚增占用统计。
   - 支持通过公开的 `FindFirstStreamW` / `FindNextStreamW` 接口（`--ads`）审计隐藏在文件或目录背后的 NTFS 备用数据流（`:$DATA`）。
3. **重解析点（Reparse Point）死循环防护**
   基于 `<winnt.h>` 标准宏（`IsReparseTagNameSurrogate`、`IO_REPARSE_TAG_SYMLINK`、`IO_REPARSE_TAG_MOUNT_POINT`）校验重解析标签，严格阻断由符号链接与目录交接点（Junctions）引发的无限递归死循环。
4. **双层启发式空间清理诊断引擎**
   自动将可回收空间划分为两个明确的安全等级：
   - **`[SAFE]`（安全直清）**：包管理器缓存（`uv`、`pip`、`conda/pkgs`、`npm/_cacache`、`pnpm-cache`）、着色器与图形缓存（`DXCache`、`ShaderCache`）、崩溃转储以及残留的临时安装目录。
   - **`[REVIEW]`（建议审阅）**：同级目录下已存在同名解压文件夹的冗余压缩包、带有副本后缀（`- 副本` / `- Copy`）的备份目录、可随时重建的构建与依赖产物（`target`、`node_modules`、`.venv`）以及超过 180 天未修改的陈旧大文件。
5. **支持一键跳转的 Markdown 与 JSON 报告**
   支持一键导出结构化 Markdown 报告（`allocsight report`）与机器可读的 JSON 数据流（`-j`）。所有目录与文件路径均附带符合 RFC 8089 标准的百分号编码 `file:///` URI，支持在现代 IDE 与 Markdown 阅读器中直接点击打开对应文件夹。

---

## 系统架构与执行管线

![AllocSight System Architecture](assets/zh-CN/architecture.png?v=1.1.3-2)

代码库采用模块化头文件架构，位于 [`src/`](../../src/) 目录下：

| 模块文件 | 核心职责说明 |
| :--- | :--- |
| [`src/alloc_types.hpp`](../../src/alloc_types.hpp) | 定义 `NodeArena` 内存池（`64 KB`–`1 MB`）、可平凡析构的 `FsNode`（`104 B`）与 `FsNodePtr`、`VolumeMetrics` 簇对齐几何计算、`ScanSummary`、安全数值解析以及 RFC 8089 URI 编码（`file:///`、`wpd:///`、`adb:///`）。 |
| [`src/alloc_scanner.hpp`](../../src/alloc_scanner.hpp) | 实现 `ParallelScanner` 自适应多线程工作队列、Win32 `FindFirstFileExW` 大页枚举、64 分片硬链接去重、重解析点死循环拦截及 `NtfsStreamInspector`（`FindFirstStreamW`）。 |
| [`src/alloc_wpd.hpp`](../../src/alloc_wpd.hpp) | 实现 `WpdManager` 与 `WpdScanner` 零依赖 MTP/WPD 便携设备 COM 遍历引擎（`--unlocaldisk`），配合 RAII `ComScope` 生命周期管理。 |
| [`src/alloc_adb.hpp`](../../src/alloc_adb.hpp) | 实现 `AdbManager` 与 `AdbScanner` Android ADB 存储透视（`dumpsys diskstats` + `stat` 残留探测），支持句柄隔离的 `CreateProcessW` 与按序列号隔离的离线快照。 |
| [`src/alloc_filter.hpp`](../../src/alloc_filter.hpp) | 实现 `QueryFilter` 非递归双指针通配符匹配器（`wildcardMatch`）、`MetricPredicate` 与 `AttributePredicate` 规则求值、保留硬链接标记的子树裁剪及安全边界解析。 |
| [`src/alloc_views.hpp`](../../src/alloc_views.hpp) | 实现 `ReportEngine` 六大视图渲染器（`drives`、`tree`、`top`、`categories`、`analyze`、`report`）、JSON `"telemetry"` 遥测输出及空间清理诊断规则。 |
| [`src/allocsight.cpp`](../../src/allocsight.cpp) | 宽字符命令行入口（`wmain`）、单遍参数解析器、结构化 JSON 错误输出及执行遥测摘要。 |

---

## 性能基准测试：与主流 AI 扫盘方案的横向对比

当主流 AI Agent（如 Claude Code、Cursor、Codex、Antigravity 等）在 Windows 平台上执行磁盘空间诊断与清理任务时，通常只能临时调用系统 Shell 管道（`PowerShell Get-ChildItem`）、现场编写脚本（`Python os.walk` / `Node.js fs`），或调用通用的 CLI 工具。

为了提供 100% 真实、严禁作弊、完全可复现的对比数据，我们在配置 4 KB 簇大小的 NTFS 固态硬盘上生成了包含 **100,000 个文件、1,101 个目录**（`1,100` 个嵌套子目录 + 根目录）的确定性基准测试语料库（每个文件 512 字节：**逻辑数据 48.8 MB，真实物理簇占用 390.6 MB**）。在 **Windows 11 x64 NVMe SSD（Intel Core i5-12500H，12 核 16 线程）** 完全相同的热缓存环境下，对本机已安装的全部扫描方案进行了基准实测（快工具取 5 次运行中位数，多秒级脚本取 2～3 次运行中位数；可通过 [`benchmarks/run_benchmark.ps1`](../../benchmarks/run_benchmark.ps1) 复现）：

![AllocSight Benchmark Comparison](assets/zh-CN/benchmark.png?v=1.1.3-2)

| 扫盘方案 / 工具类型 | 扫描实测耗时 | 文件吞吐率 | 相对耗时倍率 | 物理簇核算 (390.6 MB) | 结构化 JSON 输出 | 死循环与云占位安全 |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **AllocSight v1.1.3 (`-t 16`)** | **78.1 ms** | **1,280,410 个/秒** | **1.00x (基准)** | **100% 精确 (物理+逻辑双核算)** | **内置 (`file:///` + `telemetry`)** | **内核代号校验 + 云占位 0 字节保护** |
| **AllocSight v1.1.3 (`-t 4`)** | **112.3 ms** | 890,472 个/秒 | 慢 1.44 倍 | **100% 精确 (物理+逻辑双核算)** | **内置 (`file:///` + `telemetry`)** | **内核代号校验 + 云占位 0 字节保护** |
| **AllocSight v1.1.3 (`-t 2`)** | **137.0 ms** | 729,927 个/秒 | 慢 1.75 倍 | **100% 精确 (物理+逻辑双核算)** | **内置 (`file:///` + `telemetry`)** | **内核代号校验 + 云占位 0 字节保护** |
| **Robocopy (`/L /S /BYTES /MT:16`)** | **188.8 ms** | 529,661 个/秒 | 慢 2.42 倍 | 仅逻辑大小 (48.8 MB) | 无 (仅扁平文本汇总) | 内置基础遍历 |
| **PowerShell 7.6 (`.NET EnumerateFiles`)** | **199.4 ms** | 501,505 个/秒 | 慢 2.55 倍 | 仅逻辑大小 (48.8 MB) | 无 (需编写脚本) | 遇只读/权限拒绝目录直接崩溃 |
| **AllocSight v1.1.3 (`-t 1`)** | **216.0 ms** | 462,963 个/秒 | 慢 2.77 倍 | **100% 精确 (物理+逻辑双核算)** | **内置 (`file:///` + `telemetry`)** | **内核代号校验 + 云占位 0 字节保护** |
| **Python 3.13.3 (`os.scandir` + 缓存 stat)** | **330.9 ms** | 302,206 个/秒 | 慢 4.24 倍 | 仅逻辑大小 (48.8 MB) | 需编写脚本 | 单线程受 GIL 限制 |
| **CMD (`cmd.exe /c dir /s /a /-c`)** | **981.0 ms** | 101,937 个/秒 | 慢 12.56 倍 | 仅逻辑大小 (48.8 MB) | 无 (倾倒数千行文本撑爆上下文) | 无法处理深层循环符号链接 |
| **PowerShell 7.6 (`Get-ChildItem -Recurse`)** | **1,557.5 ms** | 64,205 个/秒 | 慢 19.94 倍 | 仅逻辑大小 (48.8 MB) | 无 (`FileInfo` 对象开销极大) | 默认深入交接点引发死循环 |
| **Python 3.13.3 (`os.walk` + `os.path.getsize`)** | **12,199.2 ms** | 8,197 个/秒 | 慢 156.20 倍 | 仅逻辑大小 (48.8 MB) | 需编写脚本 | 触发 10 万次冗余 `GetFileAttributesExW` 调用 |
| **Node.js v24.19 (`fs.readdirSync` + stat)** | **12,291.1 ms** | 8,136 个/秒 | 慢 157.38 倍 | 仅逻辑大小 (48.8 MB) | 需编写脚本 | `Dirent` 无大小，触发 10 万次 stat 系统调用 |

> **真实大分区全盘实测校验（同宿主机、非管理员 `BackupPriv=OFF`）**：扫描一个 465.7 GB NTFS 分区（含 **2,754,399 个文件、333,612 个目录**，已分配空间 **367.7 GB**），16 线程冷缓存首次扫描耗时 **26.32 秒**，热缓存复扫耗时 **15.60 秒**。

### 多核扩展性与老旧设备算力模拟（1 ~ 16 工作线程实测）

为确保在老旧低配设备（如单核云虚拟机、双核办公笔记本）及多 Agent 线程预算场景下依然具备亚秒级性能，AllocSight 支持通过 `-t <N>` 参数显式限制并发工作线程数。以下为在基准测试集（100,000 个文件，NTFS 4 KB 簇）上实测的多线程扩展数据：

| 硬件配置画像 / 线程参数 | 工作线程数 | 10万文件实测耗时 | 文件吞吐率 | 相对单线程加速 | 对比主流扫描方式优势 |
| :--- | :---: | :---: | :---: | :---: | :--- |
| **AllocSight (`-t 1`)** | **1 线程** (单核虚拟机 / 老旧单核 PC) | **216.0 ms** | 462,963 个/秒 | 1.00x | **单线程下依然快于 Python `os.scandir`（1.5x）、`Get-ChildItem`（7.2x）和 Node.js/`os.walk`（56x）** |
| **AllocSight (`-t 2`)** | **2 线程** (双核轻薄本 / 低功耗设备) | **137.0 ms** | 729,927 个/秒 | 1.58x | **反超 16 线程 Robocopy（1.4x），比 Python `os.scandir` 快 2.4x** |
| **AllocSight (`-t 4`)** | **4 线程** (四核电脑 / 4 Agent 配额) | **112.3 ms** | 890,472 个/秒 | 1.92x | **比 Robocopy `/MT:16` 快 1.7x，同时留出 12 个逻辑核余量** |
| **AllocSight v1.1.3 (`-t 16`)** | **16 线程** (现代多核处理器) | **78.1 ms** | **1,280,410 个/秒** | **2.77x** | **顶层自适应任务分发 + 64KB–1MB `NodeArena` + `104 B` 平凡析构 `FsNode`** |

### 多 Agent 与多盘高并发扫描拓扑优化指南

在复杂的智能体系统（如多个 AI 子代理同时启动并发扫描多个逻辑驱动器分区）中，常见现象是“某一盘飞速完成，而其余盘耗时较长”。经过系统级工程诊断，这主要源自四大物理与系统架构因素：

1. **物理固态硬盘通道与总线竞争（磁盘共宿主）**：
   - 多个 Windows 逻辑驱动器分区通常共享同一块物理 NVMe/SATA 固态硬盘（例如同一物理硬盘划分出的两个分区）。
   - 同时对同一物理磁盘上的两个逻辑分区发起高并发 I/O 扫描，会打满闪存主控队列深度并彻底破坏操作系统的顺序预读机制。
   - **优化建议**：优先并发扫描**位于不同物理磁盘上的分区**；而对共享同一物理磁盘的分区则建议顺序串行扫描。可通过 `Get-Partition | Select DiskNumber, DriveLetter` 查询硬件映射。
2. **CPU 线程过度争用（线程配额控制）**：
   - 默认情况下 AllocSight 会按系统 CPU 逻辑核心数（如 16 核）启动全量工作线程池。
   - 多个子代理并发启动时若不设限，将产生数十个工作线程强行抢占 CPU 核心，导致剧烈的内核上下文切换与 CPU L1/L2/L3 缓存淘汰。
   - **优化建议**：为每个并发 Agent 分配线程配额 `-t <总核心数 / 并发Agent数>`。例如 16 核机器运行 4 个 Agent 时，每个实例指定 `-t 4`（`allocsight tree C:\ -t 4 -q`），耗时可降低高达 70%。
3. **盘符文件总量悬殊（数据体量天然差异）**：
   - 不同卷的文件数往往存在数量级差距（例如小型数据分区仅有数万文件，亚秒级即可完成；而包含深层开发依赖的分区可达数百万文件，需数秒完成）。耗时差异反映的是文件客观体量，而非扫描卡死。
4. **系统卷（C: 盘）Minifilter 与安全开销**：
   - 扫描 C 盘系统分区时，Windows Defender 安全微过滤驱动（`WdFilter.sys`）会实时截获文件遍历调用，加上系统目录严格的 ACL 安全描述符权限校验，系统盘开销天然高于纯数据盘。

### 性能差异与工程实现机制分析

1. **百毫秒内构建完整目录树与簇统计（10 万文件仅 78.1 ms）**：
   不同于 `robocopy /L` 等纯标量累加工具，AllocSight 在 **78.1 ms**（约 128 万文件/秒）内同时完成了完整的 `FsNode` 层次树构建、4 KB 物理簇对齐、重解析点安全校验以及 JSON 序列化——实测仍比 16 线程 Robocopy 快 **2.4 倍**，比 `.NET EnumerateFiles` 快 **2.5 倍**。v1.1.3 修复了宽树顶层线程饥饿问题，`NodeArena` 支持 `64 KB` 起步按需倍增，`FsNode` 节点瘦身至 `104 B` 且无需析构遍历。
2. **物理簇对齐 vs. 逻辑大小**：
   在 NTFS 文件系统中，小文件占用整块物理簇（默认 4 KB）。本基准测试包含 10 万个 512 字节文件：
   - 仅统计逻辑大小时显示为 48.8 MB，无法反映磁盘真实空间消耗。
   - AllocSight 兼顾输出 **48.8 MB 逻辑大小**与 **390.6 MB 真实物理簇占用**，避免 Agent 误判磁盘可用空间。
3. **原生 Win32 大页目录流批处理 (`FIND_FIRST_EX_LARGE_FETCH`)**：
   AllocSight 批量汲取目录项。Python `os.walk` 与 Node.js `fs` 丢弃了底层目录流已包含的文件大小元数据，导致后续触发了 100,000 次冗余属性系统调用，耗时均达到 12 秒以上（慢超 150 倍）。
4. **云同步占位文件零落盘保护 (`FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS`)**：
   未本地下载的 OneDrive / iCloud 云端文件逻辑大小巨大，但实际磁盘占用为 0。AllocSight 自动识别云占位属性并将其实际物理占用计为 0 字节，防止 AI 产生误判决策。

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
| `tree <path>` | 按物理磁盘簇占用从大到小输出多级目录比例树视图。 |
| `top <path>` | 跨子树全局排序并列出占用最大的 Top-N 文件或目录。 |
| `categories <path>` | 按 AI/开发者文件分类（模型权重、压缩包、虚拟磁盘、数据库等）及扩展名汇总占用。 |
| `analyze <path>` | 运行启发式空间清理诊断引擎（区分 `[SAFE]` 与 `[REVIEW]`），支持终端或 JSON 输出。 |
| `report <path>` | 生成包含可点击 `file:///` 路径链接的结构化 Markdown 磁盘清理报告。 |

### 参数选项

| 选项标志 | 参数值 | 默认值 | 说明 |
| :--- | :--- | :--- | :--- |
| `-f`, `--filter` | `<expr>` | *(无)* | 在聚合与渲染前应用分号分隔的过滤条件表达式。 |
| `-d`, `--depth` | `<int>` | `2` | `tree` 模式下展开**显示**的最大目录层级深度（`-1` 为不限制），不再截断物理扫描范围。 |
| `--scan-depth` | `<int>` | `-1`（不限制） | 显式限制扫描阶段遍历深度（适合慢速 MTP 便携设备按浅层探测）。 |
| `-n`, `--top` | `<int>` | `20` | 每个层级或排行榜输出的最大条目数。 |
| `-m`, `--min-size` | `<size>` | `0` | 最小显示空间阈值（如 `50mb`、`1gb`）。 |
| `-t`, `--threads` | `<int>` | `auto` | 指定并发扫描工作线程数 `1..256`（默认根据 CPU 硬件并发数自动设定为 `8..16`）。 |
| `-o`, `--output` | `<file>` | `stdout` | 将输出结果直接写入指定文件（UTF-8 编码）。 |
| `--files` | *(无)* | `false` | 在 `top` 或 `tree` 视图中仅包含普通文件。 |
| `--folders` | *(无)* | `false` | 在 `top` 或 `tree` 视图中仅包含目录。 |
| `--ads` | *(无)* | `false` | 使用 `FindFirstStreamW` 扫描 NTFS 备用数据流。 |
| `--hardlinks` | *(无)* | `false` | 去重 NTFS 硬链接（防止 WinSxS / 系统目录重复累加物理大小）。 |
| `--logical` | *(无)* | `false` | 按逻辑字节大小而非物理簇分配大小进行排序和展示。 |
| `--unlocaldisk` | *(无)* | `false` | 启用非本地 / 便携式设备扫描（支持 `wpd:` MTP/WPD 与 `adb:` Android ADB）。 |
| `-j`, `--json` | *(无)* | `false` | 输出结构化 JSON（包含 `telemetry` 遥测字段与 JSON 错误对象），供程序或 AI Agent 解析调用。 |
| `-q`, `--quiet` | *(无)* | `false` | 静默模式，不在 `stderr` 输出扫描耗时与遥测摘要。 |

### 常用命令示例

```powershell
# 1. 查看所有逻辑磁盘分区概览
allocsight drives

# 2. 扫描 D:\ 前 3 层目录树，仅显示占用 >= 100 MB 的目录或文件
allocsight tree D:\ -d 3 -m 100mb -n 20

# 3. 找出 D:\ 盘中体积最大的前 30 个单文件
allocsight top D:\ --files -n 30

# 4. 诊断 C:\ 盘可回收空间并导出可点击跳转的 Markdown 报告
allocsight report C:\ -n 40 -o cleanup_report.md -q

# 5. 筛选 D:\ 盘中大于 500 MB 且超过 30 天未修改的 AI 模型权重文件
allocsight top D:\ --files -f "category:AI Models; allocated>500mb; modified>30days"

# 6. 查看所有本地磁盘以及当前已连接的便携设备（手机 / MTP 内部存储）
allocsight drives --unlocaldisk

# 7. 扫描连接的手机（如相册照片目录）
allocsight tree "wpd:0\DCIM" -d 2 -n 20 --unlocaldisk -q

# 8. 对手机内部存储运行智能清理诊断（排查冗余安装包 APK、大视频、重复下载）
allocsight analyze "wpd:0" -n 30 --unlocaldisk -q
```

### 智能手机与便携式存储扫描（MTP / WPD）

通过 USB 连接的智能手机在 Windows 中基于媒体传输协议（MTP）运作于 **Windows 便携设备命名空间（WPD）**，并没有本地盘符。AllocSight 实现了原生的零依赖 WPD COM 遍历引擎：

- **显式安全隔离（`--unlocaldisk`）**：由于 MTP 走的是 USB 串行数据包传输且无物理簇分配，对非本地/便携设备的扫描强制要求显式添加 `--unlocaldisk` 标志，防止与本地 NVMe 极速物理扫描预期混淆。
- **多设备智能防呆**：如果用户同时连接了多台手机，AllocSight **绝不会**盲目全盘扫描所有设备，而是会枚举已连接设备列表，并引导用户指定特定设备编号（如 `wpd:0`、`wpd:1`）或型号名称（如 `wpd:Xiaomi`）。
- **精准子目录直达**：为避免整机扫描过长耗电，支持直接指定手机内部子目录（如 `"wpd:0\DCIM"` 或 `"wpd:0\Download"`），秒级完成大目录占用摸底。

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
| `safe_temp_cache` | `SAFE` | 明确的缓存与临时目录（`temp`, `tmp`, `cache`, `dxcache`, `_cacache`, `pnpm-cache`, `squirreltemp`, `crashpad`, `shadercache`, `gpucache`）且占用 $\ge 10\text{ MB}$。 |
| `orphan_staging` | `SAFE` | 安装中断残留的运行时暂存目录或自动化浏览器临时配置目录，且占用 $\ge 20\text{ MB}$。 |
| `logs_and_temp_files` | `SAFE` | 单个体积 $\ge 10\text{ MB}$ 的 `.log`、`.dmp`、`.tmp`、`.bak`、`.old`、`.crdownload`、`.ushaderprecache` 文件。 |
| `already_extracted_archive` | `REVIEW` | 体积 $\ge 50\text{ MB}$ 的压缩包（`.zip`, `.7z`, `.rar`, `.tar.gz`, `.tgz`），且同一父目录下已存在同名解压文件夹。 |
| `duplicate_copy_folder` | `REVIEW` | 目录名包含副本标记（`- 副本`, `- Copy`, `old_backup`）且占用 $\ge 50\text{ MB}$。 |
| `dev_artifacts` | `REVIEW` | 可通过包管理器或编译器随时重建的依赖与构建产物目录（`node_modules`, `.venv`, `venv`, `__pycache__`, `target`）且占用 $\ge 50\text{ MB}$。 |
| `large_archives_installers` | `REVIEW` | 体积 $\ge 100\text{ MB}$ 的独立镜像、Python Wheel 包、调试符号或安装程序（`.iso`, `.whl`, `.conda`, `.msi`, `.pdb`）。 |
| `wsl_docker_vhdx` | `REVIEW` | WSL2 或 Docker Desktop 虚拟磁盘镜像（`ext4.vhdx` $\ge 2\text{ GB}$）；可通过 `wsl --shutdown` 和 `diskpart compact` 回收稀疏空间。 |
| `package_manager_caches` | `REVIEW` | 构建工具、包管理器与 AI 模型缓存（`.gradle`, `.m2`, `go-build`, `huggingface` $\ge 50\text{ MB}$）。 |
| `ide_system_caches` | `REVIEW` | IDE 工作区索引与符号缓存（`.vs`, `.idea`, `workspaceStorage` $\ge 50\text{ MB}$）。 |
| `bloated_git_pack` | `REVIEW` | 膨胀的 Git 对象包存储（`.git/objects/pack` $\ge 200\text{ MB}$）；可运行 `git gc --prune=now` 回收空间。 |
| `stale_large_files` | `REVIEW` | 体积 $\ge 250\text{ MB}$ 且最后修改时间距今超过 180 天的陈旧文件。 |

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
  "telemetry": {
    "version": "1.1.3",
    "elapsedMs": 78.10,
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

AllocSight 仅需支持 C++17 的 Windows x64 编译器（`MinGW-w64 GCC/Clang` 或 `MSVC`），仅链接 Windows 标准系统库（`kernel32`、`advapi32`、`ole32`、`oleaut32`、`uuid`）。

### 方式一：PowerShell 构建脚本（MinGW-w64）

```powershell
.\build.ps1
```

或直接单行编译：

```powershell
g++ -O3 -s -std=c++17 -municode -static src/allocsight.cpp -lole32 -loleaut32 -luuid -o allocsight.exe
```

### 方式二：CMake（支持 MSVC 或 MinGW-w64）

```powershell
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

---

## 开源许可

本项目基于 [MIT License](../../LICENSE) 许可协议发布。Copyright (c) 2026 AllocSight Contributors.
