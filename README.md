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

## Performance Benchmarks

> **Open-Source Peers, Industry Tools & Honest Trade-Offs**

Comparing a native C++ tool only against shell scripts creates an inflated sense of speed. True engineering transparency means testing AllocSight head-to-head against the **strongest open-source CLI disk analyzers** (`dua`, `gdu`, `erdtree`, `diskus`, `pdu`, `dust`, plus `fd` as a pure traversal ceiling), **Microsoft Sysinternals `du64`**, and **Windows `$MFT` / live-index leaders** (`WizTree`, `Everything`) — so users can make informed choices and we have concrete benchmarks to chase.

### 1. Subtree Benchmark (100,000-File Synthetic NTFS Corpus, Non-Admin)

A deterministic corpus of **100,000 files across 1,101 directories** (512 bytes/file; 4 KB NTFS clusters) was created on a non-system NTFS volume on **Windows 11 x64 NVMe SSD (12C/16T)**. All 16 runs were executed **on the same volume, in the same session, with native `> NUL` output redirection** under warm cache (5-run median for `< 1 s` tools, 2–3 runs for `> 1 s`; reproducible via [`benchmarks/run_benchmark.ps1`](benchmarks/run_benchmark.ps1)):

![AllocSight Benchmark Comparison](assets/benchmark.png?v=1.2.0-peers)

| Tool / Project | License / Lang | Wall-Clock Latency | Throughput | Relative | Cross-Platform | Key Strengths & Trade-Offs |
| :--- | :---: | :---: | :---: | :---: | :---: | :--- |
| **AllocSight v1.2.0 (`-t 16`)** | MIT / C++17 | **61.0 ms** | **1,638,675 /s** | **1.00x (Base)** | Windows (+Android) | NT relative handles + 4 KB cluster accounting + JSON + 3-tier AI cleanup |
| **[`dua` v3.2.0](https://github.com/Byron/dua-cli)** (`aggregate`) | MIT / Rust | **77.4 ms** | **1,291,601 /s** | **1.27x** | **Win / Linux / macOS** | **Beats AllocSight `-t 4`**; interactive TUI (`dua i`), SVG flamegraphs, snapshots (logical size on Win) |
| **AllocSight v1.2.0 (`-t 4`)** | MIT / C++17 | **80.1 ms** | **1,248,995 /s** | 1.31x | Windows (+Android) | Quad-thread AI agent budget leaving 12 logical cores free |
| **[`fd` v10.5.2](https://github.com/sharkdp/fd)** *(traversal ref)* | MIT / Rust | **89.4 ms** | **1,118,750 /s** | 1.47x | **Win / Linux / macOS** | Pure parallel walker reference (`ignore` crate; lists paths, does not sum sizes) |
| **[`gdu` v6.0.0](https://github.com/dundee/gdu)** (`-n -p -c`) | MIT / Go | **127.9 ms** | **782,048 /s** | 2.10x | **Win / Linux / macOS** | Interactive TUI, built-in **Web UI**, SQLite/BadgerDB cache, archive browsing |
| **Robocopy** (`/MT:16 /NFL /NDL`) | Windows Built-in | **165.1 ms** | 605,764 /s | 2.71x | Windows | Zero install; flat summary text only, logical bytes only |
| **PowerShell 7.6** (`.NET EnumFiles`) | MIT / .NET | **165.7 ms** | 603,413 /s | 2.72x | Cross-platform | Fast iterator; logical bytes only, requires custom ACL error handling |
| **AllocSight v1.2.0 (`-t 1`)** | MIT / C++17 | **170.1 ms** | 587,923 /s | 2.79x | Windows (+Android) | Single-thread mode; closely trades places with Robocopy MT:16 and .NET |
| **Python 3.13** (`os.scandir`) | PSF / Python | **261.1 ms** | 382,980 /s | 4.28x | Cross-platform | Single-threaded GIL; cached `DirEntry.stat`, logical bytes only |
| **[`erdtree` v3.1.2](https://github.com/solidiquis/erdtree)** (`logical`) | MIT / Rust | **262.7 ms** | 380,734 /s | 4.31x | **Win / Linux / macOS** | Rich colored tree & `.gitignore` awareness *(Win physical mode: 23.3 s via per-file query)* |
| **Node.js v24** (`fs.readdir+stat`) | MIT / JS | **1,001.5 ms** | 99,850 /s | 16.42x | Cross-platform | Same non-system NTFS volume (no `C:\` Defender penalty); 100k extra `stat` calls |
| **[`diskus` v0.9.0](https://github.com/sharkdp/diskus)** | MIT / Rust | **1,558.0 ms** | 64,185 /s | 25.54x | **Win / Linux / macOS** | Minimalist `du -sh`; calls per-file Win32 filesize query on Windows (very fast on Linux) |
| **[`pdu` v0.24.1](https://github.com/KSXGitHub/parallel-disk-usage)** | Apache-2.0 / Rust | **1,566.8 ms** | 63,822 /s | 25.69x | **Win / Linux / macOS** | Visual tree chart & JSON I/O; incurs per-file Win32 metadata overhead on Windows |
| **[`dust` v1.2.8](https://github.com/bootandy/dust)** | Apache-2.0 / Rust | **1,573.7 ms** | 63,544 /s | 25.80x | **Win / Linux / macOS** | Widely loved visual bar tree; excels on Linux/macOS (per-file Win32 metadata on Windows) |
| **PowerShell 7.6** (`Get-ChildItem`) | MIT / .NET | **2,399.5 ms** | 41,675 /s | 39.34x | Cross-platform | Heavy `FileInfo` object allocation + process startup; follows junctions by default |
| **Sysinternals `du64`** (`-q`) | Microsoft | **17,687.2 ms** | 5,654 /s | 289.95x | Windows | Official Microsoft Win32 CLI; single-threaded + per-file `GetCompressedFileSizeW` |

### 2. Full-Volume Multi-Million-File Showdown (~2.75M Files, ~333k Dirs, Anonymized)

Real-world NTFS volumes with millions of files expose architectural differences between **persistent live indexes**, **raw NTFS `$MFT` readers**, and **non-admin directory walkers**. Measured on the same ~2.75M-file NTFS volume (warm cache unless noted):

| Tool / Engine | Access Tier | Latency (~2.75M Files) | Notes & Honest Trade-Offs |
| :--- | :---: | :---: | :--- |
| **[`Everything`](https://www.voidtools.com/)** *(arch. reference)* | Resident Service (`$MFT` + USN) | **< 0.05 s** *(query)* | **Unbeatable query latency** via an always-on elevated RAM index service; ideal for instant desktop search |
| **AllocSight v1.2.0 (`--admin`)** | Raw NTFS `$MFT` (`SEQUENTIAL_SCAN`) | **2.04 s** *(warm)* / **~4.96 s** *(cold+UAC)* | Zero-daemon CLI (`1.95 s` internal warm scan, `accessErrors = 0`); structured JSON & 3-tier AI cleanup |
| **[`WizTree` v4.35](https://diskanalyzer.com/)** (`/admin=1`) | Raw NTFS `$MFT` (`/exportmaxdepth=2`) | **4.77 s** *(steady across runs)* | Industry-leading visual Treemap GUI + CLI CSV export; likely uses unbuffered direct I/O (steady cold/warm) |
| **AllocSight v1.2.0 (`--non-admin`)** | Win32 NT relative handles (`-t 16`) | **7.63 s** | Zero UAC; full in-memory tree + dual physical/logical sizes (`--hardlinks`: `7.27 s`) |
| **[`fd` v10.5.2](https://github.com/sharkdp/fd)** (`--unrestricted`) | Non-Admin Rust `ignore` (`> NUL`) | **8.38 s** | Pure parallel traversal ceiling reference (does not aggregate sizes) |
| **[`dua` v3.2.0](https://github.com/Byron/dua-cli)** (`aggregate`) | Non-Admin Rust `jwalk`/rayon | **8.78 s** | Within **15%** of AllocSight non-admin while offering cross-platform TUI & flamegraphs |
| **[`gdu` v6.0.0](https://github.com/dundee/gdu)** (`-n -p -c`) | Non-Admin Go goroutines | **9.89 s** | Cross-platform Go with interactive TUI, Web UI & DB cache |
| **Robocopy** (`/MT:16 /NFL /NDL`) | Non-Admin Windows Built-in | **28.34 s** | Flat summary text only |
| **[`erdtree` v3.1.2](https://github.com/solidiquis/erdtree)** (`logical`) | Non-Admin Rust tree | **33.44 s** | Feature-rich colored tree view |

> **Android Mobile Validation (~56k `/sdcard` files + full `/data` partitions, Anonymized)**: Wireless ADB mode audited 100% of phone storage (`Android/data`, `/data/data`, `/data/app`, clearable app caches, uninstalled orphan folders) in **24.05 s** (`accessErrors = 0`); No-ADB MTP mode achieved **5.4x faster** bulk property queries than per-object `GetValues` and **2.3x faster** per-object metadata fetch in `fast-5key` mode.

### 3. Choosing the Right Tool (Alternatives & Trade-Offs)

Our goal is not to claim AllocSight is the best tool for every job, but to give users clear facts so they can pick the right tool:

| If your primary need is... | Better / Recommended Choice | Why |
| :--- | :--- | :--- |
| **Instant (<50 ms) whole-PC file/size search all day** | **[Everything](https://www.voidtools.com/)** | Maintains a persistent NTFS `$MFT` + USN Journal RAM index; orders of magnitude faster than any one-shot scanner. |
| **Interactive visual Treemap & point-and-click exploration** | **[WizTree](https://diskanalyzer.com/)** or **[WinDirStat 2.x](https://github.com/windirstat/windirstat)** (OSS) | AllocSight is CLI-only with zero GUI; WizTree and open-source WinDirStat 2.x excel at visual human exploration. |
| **Cross-platform (Linux / macOS / Windows) CLI + interactive TUI** | **[dua](https://github.com/Byron/dua-cli)**, **[gdu](https://github.com/dundee/gdu)**, or **[dust](https://github.com/bootandy/dust)** | AllocSight is Windows-only (+ connected Android); `dua` and `gdu` run everywhere with rich TUI/Web UI/flamegraphs and near-native Windows speed. |
| **Zero-daemon Windows + Android CLI built for AI agents & safe cleanup** | **AllocSight** | Combines NT relative handles, UAC-relayed `$MFT`, physical cluster/CompactOS/hardlink accounting, Android ADB/MTP, and `[SAFE]`/`[REVIEW]`/`[PROTECTED]` JSON guardrails. |

### Multi-Agent & Multi-Drive Concurrency Guide

When autonomous AI agent swarms scan multiple drive partitions concurrently:

1. **Physical SSD Colocation**: Scan partitions on *distinct physical disks* in parallel (`Get-Partition | Select DiskNumber, DriveLetter`), and scan partitions sharing the same physical NVMe controller sequentially to avoid queue contention.
2. **CPU Thread Budgeting**: Allocate `-t <cores / agents>` (e.g. `-t 4` for 4 concurrent agents on a 16-thread CPU: `allocsight tree C:\ -t 4 -q`), reducing context-switch overhead by up to 70%.
3. **System Volume (`C:`) Minifilter Overhead**: Standard non-admin scans on `C:\` incur Windows Defender (`WdFilter.sys`) and ACL overhead; passing `--admin` (`ntfs-mft`) bypasses per-file minifilter interception directly.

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
| `audit <path>` | **Recommended for AI**: Single-pass full untruncated briefing (`volume`, `tree`, all categories/extensions, heavy files & dirs, 3-tier diagnostics, `osManagedPaths`, `topUnclassifiedDirs`, embedded `aiGuidance`, and full `telemetry`). |
| `dump <path>` | Stream 100% of every scanned directory and file as NDJSON/JSONL with zero truncation and O(1) extra RAM (for AI scripts & full-disk queries). |
| `tree <path>` | Render a hierarchical proportional directory tree ordered by physical cluster allocation (defaults to depth `2` PC / `4` Mobile; untruncated siblings). |
| `top <path>` | List the largest files and/or directories across the scanned subtree (untruncated when `-m` or `-n 0` is used). |
| `categories <path>` | Aggregate physical and logical storage usage across all developer/AI categories and file extensions (untruncated). |
| `analyze <path>` | Execute full untruncated 3-tier cleanup diagnostics plus `osManagedPaths`, `topUnclassifiedDirs`, and embedded `aiGuidance`. |
| `report <path>` | Generate a comprehensive Markdown cleanup report with clickable `file:///` links and embedded AI safety guidance. |

### Options

| Flag | Argument | Default | Description |
| :--- | :--- | :--- | :--- |
| `-f`, `--filter` | `<expr>` | *(none)* | Apply semicolon-delimited filter predicates before aggregation/rendering. |
| `-d`, `--depth` | `<int>` | `2` PC / `4` Mobile (`3` PC for `audit`) | Maximum directory tree depth to **display** (`-1` = unlimited). Does not truncate scan accuracy. |
| `--scan-depth` | `<int>` | `-1` (unlimited) | Explicitly limit directory traversal depth during scan (useful for slow MTP devices). |
| `-n`, `--top` | `<int>` | `0` (unlimited) | Limit entries per level/list (`0` = unlimited across `audit`/`analyze`/`tree`/`categories`/`report`/`dump`; plain `top` without `-m` defaults to `100`). |
| `-m`, `--min-size` | `<size>` | `0` | Minimum allocated size threshold to display (e.g., `50mb`, `1gb`). |
| `-t`, `--threads` | `<int>` | `auto` | Explicit worker thread count `1..256` (defaults to hardware concurrency, clamped to `8..16`). |
| `-o`, `--output` | `<file>` | `stdout` | Write output directly to the specified file path (UTF-8). |
| `--files` | *(none)* | `false` | Restrict `top`, `tree`, or `dump` output to regular files only. |
| `--folders` | *(none)* | `false` | Restrict `top`, `tree`, or `dump` output to directories only. |
| `--ads` | *(none)* | `false` | Inspect NTFS Alternate Data Streams via `FindFirstStreamW` or raw `$MFT`. |
| `--hardlinks` | *(none)* | `false` | Deduplicate NTFS hard links with per-directory `hasHardLinkInSubtree` pruning. |
| `--logical` | *(none)* | `false` | Sort and report by logical byte length instead of cluster-allocated size. |
| `--no-cache` | *(none)* | `false` | Bypass the 180s auto-invalidating ADB/MTP local snapshot cache and force a live rescan. |
| `--direct-io` | *(none)* | `false` | Use `FILE_FLAG_NO_BUFFERING` for Admin raw `$MFT` DMA reads (keeps OS page cache untouched). |
| `--non-admin` | *(none)* | `auto` | Force standard Non-Admin `win32-nt` engine (zero UAC prompts). |
| `--admin`, `--mft` | *(none)* | `auto` | Force Admin raw NTFS `$MFT` async DMA engine; prompts Windows UAC consent with real-time Named Pipe progress streaming if not elevated. |
| `--no-elevate` | *(none)* | `false` | Fail fast with JSON `requiresAdmin: true` instead of popping a UAC prompt (ideal for headless CI). |
| `--adb` | *(none)* | `auto` | Force Android ADB deep storage mode (implies `--unlocaldisk`). |
| `--no-adb`, `--mtp` | *(none)* | `auto` | Force No-ADB bulk WPD/MTP mode without USB debugging (implies `--unlocaldisk`). |
| `--mode` | `<name>` | `auto` | Unified entry selector: `auto`, `non-admin`, `admin`, `mft`, `adb`, `no-adb`, `mtp`. |
| `--unlocaldisk` | *(none)* | `false` | Enable scanning portable/Android devices (`mobile:0`, `adb:0`, `adb:<IP>:<PORT>`, `mtp:0`, `wpd:0`). |
| `-j`, `--json` | *(none)* | `false` | Emit structured JSON (including embedded `aiGuidance`, `osManagedPaths`, `topUnclassifiedDirs`, `protectedPaths`, and full `telemetry`) for AI agents. |
| `-q`, `--quiet` | *(none)* | `false` | Suppress scan telemetry summary on `stderr`. |

### Usage Examples

```powershell
# 1. Inspect all logical volumes (add --unlocaldisk to include connected phones)
allocsight drives
allocsight drives --unlocaldisk

# 2. Recommended single-pass full untruncated AI briefing (zero blind spots)
allocsight audit D:\ -d 3 -j
allocsight audit C:\ --admin --hardlinks --ads -d 3 -j
allocsight audit "mobile:0" --unlocaldisk -j

# 3. Stream 100% of every file & directory as NDJSON/JSONL for AI scripts
allocsight dump C:\ --admin --hardlinks -o c_full.jsonl
allocsight dump "adb:0" --unlocaldisk -o phone_full.jsonl

# 4. Standard Non-Admin PC scan (zero UAC)
allocsight tree D:\ --non-admin -d 3 -m 100mb

# 5. Administrator / Raw NTFS $MFT audit of C:\ (auto-requests UAC with live progress)
allocsight analyze C:\ --admin --direct-io -j
allocsight tree C:\ --admin --hardlinks -d 2

# 6. Identify all AI model weights >= 500 MB unmodified for > 30 days
allocsight top D:\ --files -f "category:AI Models; allocated>500mb; modified>30days"

# 7. Export a clickable Markdown cleanup report with [SAFE] / [REVIEW] / [PROTECTED] & AI safety notes
allocsight report C:\ --admin -o cleanup_report.md -q

# 8. Explicit ADB Mode (USB or wireless IP:PORT; includes /data/local/tmp & external /storage/*)
allocsight tree "adb:0" --unlocaldisk
allocsight analyze "adb:192.168.x.x:5555" --unlocaldisk -j
allocsight analyze "adb:0" --unlocaldisk --no-cache -j
allocsight tree "adb:0/DCIM" --unlocaldisk -d 2

# 9. Explicit No-ADB Mode (MTP/WPD — zero USB debugging required; 180s local snapshot cache)
allocsight analyze "mtp:0" --unlocaldisk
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
