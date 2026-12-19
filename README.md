![AllocSight Banner](assets/banner.png?v=1.1.3-2)

[![License: MIT](https://img.shields.io/badge/License-MIT-0284c7.svg?style=flat-square)](LICENSE)
[![Standard: C++17](https://img.shields.io/badge/C%2B%2B-17-4f46e5.svg?style=flat-square)](src/allocsight.cpp)
[![Platform: Windows x64](https://img.shields.io/badge/Platform-Windows%20x64-0f766e.svg?style=flat-square)](CMakeLists.txt)
[![Dependencies: Zero](https://img.shields.io/badge/Dependencies-None-059669.svg?style=flat-square)](build.ps1)

[**English**](README.md) | [**简体中文**](docs/i18n/README.zh-CN.md) | [**Español**](docs/i18n/README.es.md) | [**Français**](docs/i18n/README.fr.md) | [**Русский**](docs/i18n/README.ru.md) | [**العربية**](docs/i18n/README.ar.md)

---

## Table of Contents

- [Overview](#overview)
- [Core Capabilities](#core-capabilities)
- [System Architecture](#system-architecture)
- [Performance Benchmarks](#performance-benchmarks)
- [Command-Line Interface](#command-line-interface)
- [Query Filter Grammar](#query-filter-grammar)
- [Diagnostic Heuristics](#diagnostic-heuristics)
- [AI Agent & JSON Integration](#ai-agent--json-integration)
- [Building from Source](#building-from-source)
- [License](#license)

---

## Overview

**AllocSight** is a high-concurrency, zero-dependency command-line disk allocation analyzer and precision AI space cleanup engine for Windows PCs and connected Android smartphones. Written in native C++17 directly against Windows NT/Win32 kernel APIs, raw NTFS `$MFT` records, Windows Portable Devices (WPD/MTP), and Android Debug Bridge (ADB), it is engineered for software developers, systems administrators, and autonomous AI agents that require sub-second storage telemetry without graphical rendering overhead.

Unlike conventional directory size utilities that report only logical file lengths (`nFileSizeLow` / `nFileSizeHigh`), AllocSight computes true **physical NTFS cluster allocations**, accurately accounting for filesystem cluster alignment, NTFS LZNT1/XPRESS compression, Windows CompactOS (`WofCompressedData`), sparse file regions, cloud-only recall placeholders, hard links, and alternate data streams (ADS).

![AllocSight Terminal Output](assets/terminal-demo.png?v=1.1.3-2)

---

## Core Capabilities

1. **2x2 Dual Entry Architecture (PC & Mobile)**
   - **PC Mode 1 — Non-Admin (`--non-admin`, default)**: Zero UAC prompts; uses dynamically resolved `ntdll.dll` `NtOpenFile` parent-relative directory handles and `NtQueryDirectoryFile` (`FileFullDirectoryInformation` / `FileIdFullDirectoryInformation`) with automatic Win32 fallback.
   - **PC Mode 2 — Administrator / Raw NTFS `$MFT` (`--admin` / `--mft`)**: Streams raw NTFS Master File Table extents in 4 MB sequential DMA chunks overlapped with zero-malloc parallel parsing (`accessErrors = 0`, full `C:\` system visibility). When invoked by an AI agent or standard user, AllocSight automatically triggers the official Windows UAC consent prompt via `ShellExecuteExW("runas")` and relays elevated stdout/stderr/JSON/exit code back to the calling terminal (pass `--no-elevate` in headless CI).
   - **Mobile Mode 1 — Android ADB (`"adb:0"`, `"adb:<IP>:<PORT>"`, `--adb`)**: Full 100% phone storage audit combining `df -k`, `dumpsys diskstats`, `pm list packages` (orphaned uninstalled app detection), and single-process zero-fork `find -printf` across `/sdcard` (including `Android/data` and `Android/obb`) over USB or wireless ADB.
   - **Mobile Mode 2 — No-ADB MTP/WPD (`"mtp:0"` / `"wpd:0"`, `--no-adb`)**: Zero USB debugging required; cross-folder 512-object bulk property coalescing (`IPortableDevicePropertiesBulk`), automatic `fast-5key` mode, and resilient USB stall recovery.
   - **Unified Auto-Entry**: Target `"mobile:0" --unlocaldisk` (or `--mode <auto|non-admin|admin|mft|adb|no-adb|mtp>`) to auto-select online ADB and seamlessly fall back to No-ADB MTP.
2. **True Physical Cluster Allocation & Zero-Open Hardlink Dedup**
   - Aligns file allocations to exact volume cluster geometry (`GetDiskFreeSpaceW`), queries NTFS compressed/sparse/WOF CompactOS physical bytes, and treats un-hydrated cloud recall placeholders as `0 B` local disk usage.
   - `--hardlinks` reads 64-bit NTFS `FileId` inline from `FileIdFullDirectoryInformation` (or `$MFT` records) into 64 sharded open-addressing `FlatUint64Set` tables — zero extra `CreateFileW` calls per file.
   - `--ads` inspects secondary NTFS Alternate Data Streams (`:$DATA`) via `FindFirstStreamW` or raw `$MFT` `$DATA` attributes.
3. **Reparse Point Cycle Prevention**
   Inspects reparse tags against `<winnt.h>` name-surrogate macros (`IsReparseTagNameSurrogate`, `IO_REPARSE_TAG_SYMLINK`, `IO_REPARSE_TAG_MOUNT_POINT`) to prevent infinite directory recursion across symbolic links and volume mount junctions.
4. **3-Tier Precision AI Cleanup Engine (`[SAFE]` / `[REVIEW]` / `[PROTECTED]`)**
   - **`[SAFE]`**: Deterministic caches (`uv`, `pip`, `conda/pkgs`, `npm/_cacache`, `pnpm-cache`, `DXCache`, `ShaderCache`), recycle bins, mobile thumbnail caches (`.thumbnails`, `.photoShare\thumb`), clearable Android app caches, orphaned game OBBs of uninstalled apps, rotated logs, and crash dumps.
   - **`[REVIEW]`**: Extracted archives, duplicate copy folders, rebuildable build artifacts (`node_modules`, `.venv`, `target`), messenger media folders, `.apk`/`.exe`/`.msi` installers, orphaned `Android/data` leftovers, and stale large files (zero double-counting when `[SAFE]` items reside inside `[REVIEW]` folders).
   - **`[PROTECTED]`**: Explicit personal data guardrails (`DCIM\Camera`, `CallRecord`/`Recordings`, `Documents`, device backups) that are excluded from automatic cleanup and emitted under `"protectedPaths"` in JSON and Markdown reports so AI agents never delete irreplaceable user files.
5. **Direct-Navigation Markdown & JSON Reports**
   Generates structured Markdown tables (`allocsight report`) and machine-readable JSON payloads (`-j`) with RFC 8089 percent-encoded `file:///` URIs and full execution `telemetry`.

---

## System Architecture

![AllocSight System Architecture](assets/architecture.png?v=1.1.3-2)

The codebase is organized as a header-modular C++17 pipeline under [`src/`](src/):

| Module | Primary Responsibility |
| :--- | :--- |
| [`src/alloc_types.hpp`](src/alloc_types.hpp) | `NodeArena` chunk pool (`64 KB`–`1 MB`), trivially destructible `FsNode` (`104 B`) with `FsNodePtr`, 2-level skew-aware `aggregateParallel()`, `FlatUint64Set` / `FlatStringMap`, `VolumeMetrics`, `ScanSummary`, elevation & privilege helpers (`SeBackupPrivilege`, `SeManageVolumePrivilege`), and RFC 8089 URI encoding. |
| [`src/alloc_scanner.hpp`](src/alloc_scanner.hpp) | `ParallelScanner` native NT relative-handle directory traversal (`NtOpenFile` + `NtQueryDirectoryFile` with automatic `FindFirstFileExW` fallback), zero-`CreateFileW` 64-shard hardlink deduplication, reparse-point loop guards, and `NtfsStreamInspector`. |
| [`src/alloc_mft.hpp`](src/alloc_mft.hpp) | `MftScanner` Admin-mode raw NTFS `$MFT` sequential 4 MB DMA + zero-malloc parallel parser (USA fixups, extension record merging, DOS 8.3 suppression, hardlink dedup, ADS, and CompactOS `WofCompressedData`). |
| [`src/alloc_wpd.hpp`](src/alloc_wpd.hpp) | `WpdManager` & `WpdScanner` zero-dependency No-ADB MTP/WPD engine (`mtp:` / `wpd:`) featuring cross-folder 512-object bulk coalescing (`IPortableDevicePropertiesBulk`), `fast-5key` mode, read-only sessions, and USB stall/disconnect recovery. |
| [`src/alloc_adb.hpp`](src/alloc_adb.hpp) | `AdbManager` & `AdbScanner` Android ADB full-storage engine (`adb:0`, `adb:<IP>:<PORT>`) combining `df -k`, `dumpsys diskstats`, `pm list packages` orphan detection, and single-process zero-fork `find -printf` `/sdcard` tree reconstruction. |
| [`src/alloc_filter.hpp`](src/alloc_filter.hpp) | `QueryFilter` non-recursive wildcard matcher, `FlatStringMap` extension lookup, lower-bound size subtree pruning, numeric-first predicate evaluation, and hardlink-preserving filtering. |
| [`src/alloc_views.hpp`](src/alloc_views.hpp) | `ReportEngine` output formatters (`drives`, `tree`, `top`, `categories`, `analyze`, `report`), online Top-K heap pruning, O(1) category buckets, 3-tier `[SAFE]`/`[REVIEW]`/`[PROTECTED]` heuristics, and structured JSON telemetry. |
| [`src/allocsight.cpp`](src/allocsight.cpp) | Wide-character CLI entry point (`wmain`), 2x2 dual-entry routing, Windows UAC `ShellExecuteExW("runas")` self-elevation & stdout/JSON relay, and structured error reporting. |

---

## Performance Benchmarks: AllocSight vs. Mainstream AI Scanning Methods

When AI coding agents (such as Claude Code, Cursor, Codex, Antigravity, or Copilot) execute disk space diagnostics on Windows, they typically invoke shell pipelines (`PowerShell Get-ChildItem`), write one-off scripts (`Python os.walk` / `Node.js fs`), or call general-purpose CLI utilities.

To evaluate real-world performance with 100% rigor and zero fabrication, a deterministic test corpus of **100,000 files across 1,101 directories** (`1,100` nested subdirectories + root) was generated on an NTFS volume with default 4 KB clusters (512 bytes per file: **48.8 MB logical data vs. 390.6 MB physical cluster allocation**). Wall-clock latency was measured on **Windows 11 x64 NVMe SSD (12C/16T)** across all locally installed scanners under identical warm-cache conditions (median of 5 runs for fast tools, 2–3 runs for multi-second script scanners; reproducible via [`benchmarks/run_benchmark.ps1`](benchmarks/run_benchmark.ps1)):

![AllocSight Benchmark Comparison](assets/benchmark.png?v=1.2.0)

| Tool / Execution Method | Wall-Clock Latency | Throughput | Relative Speed | Physical Cluster Size (390.6 MB) | Structured JSON Output | Loop & Cloud Recall Safety |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **AllocSight v1.2.0 (`-t 16`)** | **62.9 ms** *(45.2 ms scan)* | **1,589,825 files/s** | **1.00x (Baseline)** | **Exact (Dual Physical + Logical)** | **Built-in (`file:///` + `telemetry`)** | **Kernel surrogate check + 0 B cloud recall** |
| **AllocSight v1.2.0 (`-t 4`)** | **82.6 ms** | **1,210,654 files/s** | 1.31x slower | **Exact (Dual Physical + Logical)** | **Built-in (`file:///` + `telemetry`)** | **Kernel surrogate check + 0 B cloud recall** |
| **AllocSight v1.2.0 (`-t 2`)** | **130.5 ms** | 766,284 files/s | 2.07x slower | **Exact (Dual Physical + Logical)** | **Built-in (`file:///` + `telemetry`)** | **Kernel surrogate check + 0 B cloud recall** |
| **Robocopy (`/L /S /BYTES /MT:16`)** | **188.8 ms** | 529,661 files/s | 3.00x slower | Logical only (48.8 MB) | No (Flat summary text only) | Built-in traversal |
| **PowerShell 7.6 (`.NET EnumerateFiles`)** | **199.4 ms** | 501,505 files/s | 3.17x slower | Logical only (48.8 MB) | No (Requires script) | Crashes on ACL denial without custom catch |
| **AllocSight v1.2.0 (`-t 1`)** | **201.6 ms** | 496,032 files/s | 3.21x slower | **Exact (Dual Physical + Logical)** | **Built-in (`file:///` + `telemetry`)** | **Kernel surrogate check + 0 B cloud recall** |
| **Python 3.13.3 (`os.scandir` + cached stat)** | **330.9 ms** | 302,206 files/s | 5.26x slower | Logical only (48.8 MB) | Requires custom script | Single-threaded GIL bound |
| **CMD (`cmd.exe /c dir /s /a /-c`)** | **981.0 ms** | 101,937 files/s | 15.60x slower | Logical only (48.8 MB) | No (Overwhelms context window) | Prone to loop / deep path errors |
| **PowerShell 7.6 (`Get-ChildItem -Recurse`)** | **1,557.5 ms** | 64,205 files/s | 24.76x slower | Logical only (48.8 MB) | No (`FileInfo` pipeline overhead) | Traverses junctions by default; high memory |
| **Python 3.13.3 (`os.walk` + `os.path.getsize`)** | **12,199.2 ms** | 8,197 files/s | 193.95x slower | Logical only (48.8 MB) | Requires custom script | Triggers 100,000 `GetFileAttributesExW` calls |
| **Node.js v24.19 (`fs.readdirSync` + stat)** | **12,291.1 ms** | 8,136 files/s | 195.41x slower | Logical only (48.8 MB) | Requires custom script | `Dirent` lacks size; triggers 100k stat syscalls |

> **Multi-Million-File Full-Volume & Mobile Stress Tests (Anonymized)**:
> - **Large NTFS Volume (~2.75M files, ~333k directories, warm cache)**: v1.2.0 Non-Admin `win32-nt` dropped `tree` from **14.02 s -> 7.54 s (1.86x faster)**, `top`/`categories`/`analyze` by **1.98x–2.09x**, and `--hardlinks` ran in **7.27 s** with zero extra `CreateFileW` calls; Admin raw `$MFT` mode (`--admin`) completed in **4.96 s (2.83x faster)** with `accessErrors = 0`.
> - **Android Smartphone (~56k `/sdcard` files + full `/data` partitions)**: Wireless ADB mode scanned 100% of device storage (including `Android/data`, `/data/data`, `/data/app`, and clearable app caches) in **24.05 s** (`accessErrors = 0`); No-ADB MTP mode achieved **5.4x faster** bulk property queries than per-object `GetValues` plus **2.3x faster** per-object metadata fetch in `fast-5key` mode.

### Multi-Core Scaling & Legacy Device Simulation (1 ~ 16 Worker Threads)

To evaluate how AllocSight performs on older, lower-spec hardware (such as single-core cloud VMs, dual-core laptops, or budget IPCs) and multi-agent thread budgets, AllocSight provides explicit worker thread control via `-t <N>`. Below is the empirical scaling curve measured on the 100,000-file NTFS corpus:

| Hardware Profile / Thread Config | Worker Threads | Latency (100k Files) | Throughput | Speedup vs `-t 1` | Advantage vs. Mainstream Script Scanners |
| :--- | :---: | :---: | :---: | :---: | :--- |
| **AllocSight (`-t 1`)** | **1 Thread** (Single-core VM / legacy PC) | **201.6 ms** | 496,032 files/s | 1.00x | **Still 1.6x faster than Python `os.scandir`, 7.7x faster than `Get-ChildItem`, and 60x faster than Node.js/`os.walk`** |
| **AllocSight (`-t 2`)** | **2 Threads** (Dual-core laptop / low-power) | **130.5 ms** | 766,284 files/s | 1.54x faster | **1.4x faster than 16-thread Robocopy and 2.5x faster than Python `os.scandir`** |
| **AllocSight (`-t 4`)** | **4 Threads** (Quad-core PC / 4-agent budget) | **82.6 ms** | **1,210,654 files/s** | **2.44x faster** | **2.3x faster than Robocopy `/MT:16` while keeping 12 logical cores free** |
| **AllocSight v1.2.0 (`-t 16`)** | **16 Threads** (Modern multi-core CPU) | **62.9 ms** | **1,589,825 files/s** | **3.21x faster** | **NT `NtOpenFile` relative handles + `NtQueryDirectoryFile` + 64KB–1MB `NodeArena` + `104 B` `FsNode`** |

### Multi-Agent & Multi-Drive High-Concurrency Scanning (Agent Topology Guide)

When autonomous AI agent swarms (e.g. multi-agent systems scanning multiple drive partitions simultaneously via background subagents) perform whole-system disk reconnaissance, a common phenomenon is that one drive finishes very quickly while other drives appear to slow down. AllocSight's engineering diagnostic reveals four primary physical and architectural factors:

1. **Physical SSD Colocation (Bus & Flash Channel Contention)**:
   - Multiple logical drive partitions frequently share the same underlying physical NVMe controller (for example, two logical partitions residing on the same physical SSD).
   - Running concurrent I/O scanners against two partitions residing on the *same physical disk* saturates the NVMe controller queue depth and destroys kernel read-ahead prefetching.
   - **Best Practice**: Concurrently scan partitions located on *distinct physical disks*. Partitions sharing the same physical disk should be scanned sequentially. Check disk topology beforehand via `Get-Partition | Select DiskNumber, DriveLetter`.
2. **CPU Thread Oversubscription (Thread Budgeting)**:
   - Each AllocSight process auto-detects system CPU cores (e.g. 16 cores) and launches a matching worker pool.
   - Multiple concurrent processes without thread limits spawn dozens of threads, causing fierce contention for CPU cores and thrashing L1/L2/L3 caches.
   - **Best Practice**: Budget worker threads across agents with `-t <cores / agents>`. For example, on a 16-core workstation running 4 subagents, pass `-t 4` (`allocsight tree C:\ -t 4 -q`), which reduces thread switching overhead by up to 70%.
3. **Partition File Count Asymmetry**:
   - Different volumes have drastically different file counts. For example, a small data volume may contain only tens of thousands of files (finishing in sub-second time), whereas a large volume with deep development dependencies contains millions of files (taking 10+ seconds). The difference in completion time reflects file count disparity rather than performance degradation.
4. **System Volume (C:) Minifilter Overhead**:
   - The OS system drive (`C:\`) incurs substantial latency from Windows Defender minifilter driver inspection (`WdFilter.sys`), active OS virtual memory paging, and NTFS access control list (ACL) security checks on protected system directories.

### Performance Analysis & Architectural Trade-offs

1. **Full Hierarchy & Cluster Accounting in Sub-65 ms (`62.9 ms` for 100k Files)**:
   Unlike flat scalar counters such as `robocopy /L`, AllocSight builds a complete in-memory `FsNode` hierarchy, aligns every file to its NTFS cluster size (4 KB), checks reparse-point surrogate tags, and formats structured JSON in **62.9 ms** (~1.59M files/s wall-clock; 45.2 ms / 2.21M files/s internal scan) — **3.00x faster than 16-thread Robocopy** and **3.17x faster than `.NET DirectoryInfo.EnumerateFiles`**.
   In v1.2.0, `NtOpenFile` parent-relative directory handles and `NtQueryDirectoryFile` bypass Win32 path re-parsing on every subdirectory, while Admin mode (`--admin` / `--mft`) streams the raw NTFS `$MFT` directly via 4 MB sequential DMA.
2. **Physical Cluster Allocation vs. Logical Size**:
   On NTFS volumes, files occupy full physical clusters (default 4 KB). For 100,000 files of 512 bytes:
   - Tools reporting only logical size show 48.8 MB, understating actual disk usage by 87.5%.
   - AllocSight dual-accounts both **48.8 MB logical data** and **390.6 MB physical cluster footprint**, giving AI agents accurate ground truth.
3. **Batched Win32 Directory Streaming (`FIND_FIRST_EX_LARGE_FETCH`)**:
   AllocSight batches kernel directory query buffers to minimize filesystem round-trips. Script-based approaches (Python `os.walk`, Node.js `fs`) issue 100,000 individual `stat` syscalls per file, resulting in ~12-second latencies (>150x slower).
4. **Cloud Recall Protection (`FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS`)**:
   Un-hydrated cloud placeholders (OneDrive, iCloud) report full logical file sizes while consuming 0 bytes of physical disk. AllocSight records zero cluster allocation for cloud recall files, preventing AI agents from falsely flagging cloud libraries as disk hogs.

---


## Command-Line Interface

### Synopsis

```text
allocsight <command> [path] [options]
```

### Commands

| Command | Description |
| :--- | :--- |
| `drives` | Enumerate all mounted logical volumes with filesystem type, cluster size, capacity, and usage ratio. |
| `tree <path>` | Render a hierarchical proportional directory tree ordered by physical cluster allocation. |
| `top <path>` | List the Top-N largest files and/or directories across the scanned subtree. |
| `categories <path>` | Aggregate physical and logical storage usage by developer/AI file categories and extensions. |
| `analyze <path>` | Execute heuristic space cleanup diagnostics (`[SAFE]` vs. `[REVIEW]`) in terminal or JSON format. |
| `report <path>` | Generate a comprehensive Markdown cleanup report with clickable `file:///` navigation links. |

### Options

| Flag | Argument | Default | Description |
| :--- | :--- | :--- | :--- |
| `-f`, `--filter` | `<expr>` | *(none)* | Apply semicolon-delimited filter predicates before aggregation/rendering. |
| `-d`, `--depth` | `<int>` | `2` | Maximum directory tree depth to **display** in `tree` mode (`-1` = unlimited). Does not truncate scan accuracy. |
| `--scan-depth` | `<int>` | `-1` (unlimited) | Explicitly limit directory traversal depth during scan (useful for slow MTP devices). |
| `-n`, `--top` | `<int>` | `20` | Maximum number of entries displayed per level or ranked table. |
| `-m`, `--min-size` | `<size>` | `0` | Minimum allocated size threshold to display (e.g., `50mb`, `1gb`). |
| `-t`, `--threads` | `<int>` | `auto` | Explicit worker thread count `1..256` (defaults to hardware concurrency, clamped to `8..16`). |
| `-o`, `--output` | `<file>` | `stdout` | Write output directly to the specified file path (UTF-8). |
| `--files` | *(none)* | `false` | Restrict `top` or `tree` output to regular files only. |
| `--folders` | *(none)* | `false` | Restrict `top` or `tree` output to directories only. |
| `--ads` | *(none)* | `false` | Inspect NTFS Alternate Data Streams via `FindFirstStreamW`. |
| `--hardlinks` | *(none)* | `false` | Deduplicate NTFS hard links (avoids double counting in WinSxS/system folders). |
| `--logical` | *(none)* | `false` | Sort and report by logical byte length instead of cluster-allocated size. |
| `--non-admin` | *(none)* | `auto` | Force standard Non-Admin `win32-nt` engine (zero UAC prompts). |
| `--admin`, `--mft` | *(none)* | `auto` | Force Admin raw NTFS `$MFT` DMA engine; automatically prompts official Windows UAC consent if not elevated. |
| `--no-elevate` | *(none)* | `false` | Fail fast with JSON `requiresAdmin: true` instead of popping a UAC prompt (ideal for headless CI). |
| `--adb` | *(none)* | `auto` | Force Android ADB deep storage mode (implies `--unlocaldisk`). |
| `--no-adb`, `--mtp` | *(none)* | `auto` | Force No-ADB bulk WPD/MTP mode without USB debugging (implies `--unlocaldisk`). |
| `--mode` | `<name>` | `auto` | Unified entry selector: `auto`, `non-admin`, `admin`, `mft`, `adb`, `no-adb`, `mtp`. |
| `--unlocaldisk` | *(none)* | `false` | Enable scanning portable/Android devices (`mobile:0`, `adb:0`, `adb:<IP>:<PORT>`, `mtp:0`, `wpd:0`). |
| `-j`, `--json` | *(none)* | `false` | Emit structured JSON output (including `telemetry`, `protectedPaths`, and JSON error objects) for AI agents. |
| `-q`, `--quiet` | *(none)* | `false` | Suppress scan telemetry summary on `stderr`. |

### Usage Examples

```powershell
# 1. Inspect all logical volumes (add --unlocaldisk to include connected phones)
allocsight drives
allocsight drives --unlocaldisk

# 2. Standard Non-Admin PC scan (zero UAC)
allocsight tree D:\ --non-admin -d 3 -m 100mb -n 20

# 3. Administrator / Raw NTFS $MFT audit of C:\ (auto-requests UAC confirmation)
allocsight analyze C:\ --admin -n 40 -j
allocsight tree C:\ --admin --hardlinks -d 2

# 4. Identify Top 30 largest individual files filtered by AI model weights
allocsight top D:\ --files -f "category:AI Models; allocated>500mb; modified>30days" -n 30

# 5. Export a clickable Markdown cleanup report with [SAFE] / [REVIEW] / [PROTECTED] tables
allocsight report C:\ --admin -n 40 -o cleanup_report.md -q

# 6. Unified mobile scan (auto-picks ADB if online, else falls back to No-ADB MTP)
allocsight analyze "mobile:0" --unlocaldisk -n 30

# 7. Explicit ADB Mode (USB or wireless IP:PORT with auto-connect; 100% /data + /sdcard + orphan apps)
allocsight tree "adb:0" --unlocaldisk -d 2
allocsight analyze "adb:192.168.x.x:5555" --unlocaldisk -n 30 -j
allocsight tree "adb:0/DCIM" --unlocaldisk -d 2

# 8. Explicit No-ADB Mode (MTP/WPD — zero USB debugging required)
allocsight analyze "mtp:0" --unlocaldisk -n 30
allocsight tree "mtp:0\Download" --unlocaldisk -d 2
```

### Smartphone & Portable Storage Inspection (Dual Mobile Entry: ADB & No-ADB MTP)

AllocSight provides **two complementary mobile engines** gated behind `--unlocaldisk` (or `--adb` / `--no-adb`):

- **ADB Mode (`"adb:0"`, `"adb:<IP>:<PORT>"`, `--adb`) — 100% Full-Device Visibility**:
  - Combines `df -k`, `dumpsys diskstats`, `pm list packages`, and single-process zero-fork `find -printf` across `/storage/emulated/0` (including `Android/data` and `Android/obb`).
  - Exposes private `/data/data`, `/data/app`, clearable per-app caches (`>= 2 MB`), full `/sdcard` directory trees, and **orphaned folders left behind by uninstalled apps**.
  - Supports both USB ADB and wireless TCP ADB (`"adb:<IP>:<PORT>"` auto-connects automatically).
- **No-ADB / MTP Mode (`"mtp:0"` / `"wpd:0"`, `--no-adb`) — Zero USB Debugging Setup**:
  - Uses Windows Portable Devices COM with **cross-folder 512-object bulk property coalescing**, `fast-5key` mode, read-only sessions, and resilient USB stall/disconnect recovery (`0x802A0006`).
  - Explicitly reports OS-hidden private `/data` partition bytes (`visibilityNote`) so AI agents never confuse MTP OS visibility limits with missing files.
- **Unified Entry (`"mobile:0"`) & Subfolder Targeting**: `"mobile:0" --unlocaldisk` automatically selects online ADB when available and falls back cleanly to No-ADB MTP. Both modes support direct subfolder targeting (e.g. `"adb:0/DCIM"`, `"mtp:0\Download"`).

---

## Query Filter Grammar

Filter expressions (`-f "<expr>"`) consist of one or more clauses separated by semicolons (`;`). Prefixing any clause with `!` or `-` negates the condition (exclusion).

| Clause Type | Syntax | Examples | Semantics |
| :--- | :--- | :--- | :--- |
| **File Glob** | `<pattern>` | `*.gguf;*.safetensors` / `!*.log` | Iterative two-pointer wildcard match (`*`, `?`) against file names. |
| **Directory Glob** | `dir:<pattern>` or `<pattern>/` | `dir:node_modules;dir:.venv` / `!dir:windows` | Match or exclude files residing inside matching ancestor directories. |
| **Size Bound** | `[metric]<op><value><unit>` | `>100mb` / `allocated>1gb` / `logical<4kb` | Metrics: `allocated` (`alloc`, `cluster`, `disk`), `logical` (`log`, `size`). Units: `b`, `kb`, `mb`, `gb`, `tb`. |
| **Age Bound** | `[field]<op><value><unit>` | `>6months` / `created>30days` / `accessed<7d` | Fields: `modified` (`mtime`, `mod`, `age`), `created` (`ctime`), `accessed` (`atime`). Units: `s`, `m`, `h`, `d`, `w`, `mo`, `y`. |
| **Category** | `category:<name>` | `category:AI Models` / `!category:Archives` | Matches built-in file classification groups (AI weights, archives, virtual disks, media, etc.). |
| **Attributes** | `attr:<flags>` | `attr:hidden+system` / `attr:sparse-readonly` | Flags: `archive`, `system`, `readonly`, `hidden`, `compressed`, `encrypted`, `offline`, `temporary`, `sparse`, `ads`. |

---

## Diagnostic Heuristics

The `analyze` and `report` commands evaluate the scanned `FsNode` hierarchy against deterministic structural rules:

| Rule Identifier | Tier | Detection Logic |
| :--- | :---: | :--- |
| `recycle_bin` | `SAFE` | Non-empty `$Recycle.Bin` or `RECYCLER` volume containers. |
| `mobile_trash_thumbnails` | `SAFE` | Mobile recycle bins and regenerable gallery thumbnail caches (`.RecycleBinHW`, `.Trash`, `.thumbnails`, `.photoShare\thumb` $\ge 1\text{ MB}$). |
| `android_orphan_obb` | `SAFE` | Orphaned game OBB expansion folders (`Android/obb/<pkg>`) belonging to uninstalled apps (ADB `pm list packages` cross-check). |
| `safe_temp_cache` | `SAFE` | Known cache/temporary/log directories (`temp`, `cache`, `dxcache`, `_cacache`, `crashpad`, `shadercache`, `xlog`, `flog`, `msflogs`, `ad_cache`) $\ge 10\text{ MB}$ (PC) / $\ge 2\text{ MB}$ (Mobile). |
| `orphan_staging` | `SAFE` | Interrupted installer staging or temporary browser automation profiles $\ge 20\text{ MB}$. |
| `logs_and_temp_files` | `SAFE` | Individual `.log`, `.log.*` rotated logs, `.xlog`, `.xcrash`, `.dmp`, `.tmp`, `.bak`, `.old`, `.crdownload`, `.part` files $\ge 10\text{ MB}$ (PC) / $\ge 1\text{ MB}$ (Mobile). |
| `android_orphan_app_data` | `REVIEW` | Leftover `Android/data/<pkg>` or `Android/media/<pkg>` folders belonging to uninstalled apps (verify no exported user files). |
| `mobile_app_media_cache` | `REVIEW` | Large messenger/social saved media folders (`WeiXin`, `MicroMsg`, `QQ`, `Telegram`, `Screenshots` $\ge 50\text{ MB}$). |
| `mobile_installers` | `REVIEW` | Mobile installer packages (`.apk`, `.xapk`, `.apks`, `.exe`, `.msi` $\ge 10\text{ MB}$) — never blindly auto-deleted. |
| `already_extracted_archive` | `REVIEW` | Archive (`.zip`, `.7z`, `.rar`, `.tar.gz`, `.tgz`) $\ge 50\text{ MB}$ whose base stem matches an existing sibling directory in the same parent folder. |
| `duplicate_copy_folder` | `REVIEW` | Directories containing copy suffixes (`- Copy`, `- 副本`, `old_backup`) $\ge 50\text{ MB}$. |
| `dev_artifacts` | `REVIEW` | Rebuildable build/dependency trees (`node_modules`, `.venv`, `venv`, `__pycache__`, `target`) $\ge 50\text{ MB}$. |
| `large_archives_installers` | `REVIEW` | Standalone disk images, wheel packages, debug symbols, or installers (`.iso`, `.whl`, `.conda`, `.msi`, `.pdb`) $\ge 100\text{ MB}$. |
| `wsl_docker_vhdx` | `REVIEW` | WSL2 or Docker virtual disk images (`ext4.vhdx` $\ge 2\text{ GB}$); reclaimable via `wsl --shutdown` and `diskpart compact`. |
| `package_manager_caches` | `REVIEW` | Build tool, package manager, and ML model caches (`.gradle`, `.m2`, `go-build`, `huggingface` $\ge 50\text{ MB}$). |
| `ide_system_caches` | `REVIEW` | IDE workspace and symbol indexing caches (`.vs`, `.idea`, `workspaceStorage` $\ge 50\text{ MB}$). |
| `bloated_git_pack` | `REVIEW` | Bloated Git object pack storage (`.git/objects/pack` $\ge 200\text{ MB}$); reclaimable via `git gc --prune=now`. |
| `stale_large_files` | `REVIEW` | Individual files $\ge 250\text{ MB}$ (PC) / $\ge 50\text{ MB}$ (Mobile, outside protected folders) unmodified for $> 180$ days. |
| `protected_personal_data` | `PROTECTED` | Vital personal data guardrails (`DCIM\Camera`, `CallRecord`/`Recordings`, `Documents`, device backups) — excluded from cleanup and emitted in `"protectedPaths"`. |

---

## AI Agent & JSON Integration

Passing `-j` / `--json` to any command emits deterministic, strictly escaped UTF-8 JSON to `stdout` while suppressing progress logs on `stderr`. Every scan payload includes a `telemetry` object (`version`, `elapsedMs`, `filesCount`, `dirsCount`, `accessErrors`, `hardLinksDeduped`, `threadsUsed`, `wasCancelled`), and CLI/target errors also emit structured JSON (`{"error": "..."}`) so autonomous agent parsers never break on empty `stdout`:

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
  "telemetry": {
    "version": "1.2.0",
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

For AI Agent integration instructions, see [`SKILL.md`](SKILL.md) and [`CHANGELOG.md`](CHANGELOG.md).

---

## Building from Source

AllocSight requires a C++17 compiler targeting Windows x64 (`MinGW-w64 GCC/Clang` or `MSVC`) and links exclusively against standard Windows OS libraries (`kernel32`, `advapi32`, `shell32`, `ole32`, `oleaut32`, `portabledeviceguids`, `uuid`).

### Option 1: PowerShell Build Script (MinGW-w64)

```powershell
.\build.ps1
```

Or compile directly in a single invocation:

```powershell
g++ -O3 -s -std=c++17 -municode -static src/allocsight.cpp -lole32 -loleaut32 -lportabledeviceguids -luuid -ladvapi32 -lshell32 -o allocsight.exe
```

### Option 2: CMake (MSVC or MinGW-w64)

```powershell
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

---

## License

Distributed under the terms of the [MIT License](LICENSE). Copyright (c) 2026 AllocSight Contributors.
