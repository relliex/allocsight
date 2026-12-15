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

**AllocSight** is a high-concurrency, zero-dependency command-line disk allocation analyzer and automated space reclamation engine for Windows. Written in native C++17 directly against the Win32 File Management APIs, it is engineered for software developers, systems administrators, and autonomous AI agents that require sub-second storage telemetry without graphical rendering overhead.

Unlike conventional directory size utilities that report only logical file lengths (`nFileSizeLow` / `nFileSizeHigh`), AllocSight computes true **physical NTFS cluster allocations**, accurately accounting for filesystem cluster alignment, NTFS LZNT1/XPRESS compression, sparse file regions, cloud-only recall placeholders, and alternate data streams (ADS).

![AllocSight Terminal Output](assets/terminal-demo.png?v=1.1.3-2)

---

## Core Capabilities

1. **Multi-Threaded Kernel Directory Enumeration**
   Dispatches an 8-to-16 worker thread pool over a lock-minimized work queue (`ParallelScanner`). Each worker invokes `FindFirstFileExW` with `FindExInfoBasic` (omitting 8.3 short-name lookups) and `FIND_FIRST_EX_LARGE_FETCH` (enabling large kernel directory buffer reads).
2. **True Physical Cluster Allocation Accounting**
   - Aligns file allocations to the target volume's exact cluster size (`GetDiskFreeSpaceW`).
   - Queries actual on-disk compressed/sparse extents via `GetCompressedFileSizeW` when `FILE_ATTRIBUTE_COMPRESSED` or `FILE_ATTRIBUTE_SPARSE_FILE` is present.
   - Identifies cloud-only storage placeholders (`FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS`, `FILE_ATTRIBUTE_RECALL_ON_OPEN`, `FILE_ATTRIBUTE_OFFLINE`) as `0` local bytes to prevent inflated usage metrics on OneDrive or cloud-mounted volumes.
   - Optionally enumerates secondary NTFS Alternate Data Streams (`:$DATA`) using documented `FindFirstStreamW` / `FindNextStreamW` APIs (`--ads`).
3. **Reparse Point Cycle Prevention**
   Inspects `WIN32_FIND_DATAW::dwReserved0` against `<winnt.h>` name-surrogate reparse macros (`IsReparseTagNameSurrogate`, `IO_REPARSE_TAG_SYMLINK`, `IO_REPARSE_TAG_MOUNT_POINT`) to prevent infinite directory recursion across symbolic links and volume mount junctions.
4. **Heuristic Space Reclamation Engine**
   Classifies reclaimable disk space into two actionable tiers:
   - **`[SAFE]`**: Deterministic package caches (`uv`, `pip`, `conda/pkgs`, `npm/_cacache`, `pnpm-cache`), shader caches (`DXCache`, `ShaderCache`), crash dumps, and orphaned staging directories.
   - **`[REVIEW]`**: Archives that have already been extracted into a sibling directory of the same stem name, duplicate backup directories, rebuildable build artifacts (`target`, `node_modules`, `.venv`), and stale large files unmodified for more than 180 days.
5. **Direct-Navigation Markdown & JSON Reports**
   Generates structured Markdown tables (`allocsight report`) and machine-readable JSON payloads (`-j`) where every directory and file path is accompanied by an RFC 8089 percent-encoded `file:///` URI for single-click navigation in modern IDEs and Markdown viewers.

---

## System Architecture

![AllocSight System Architecture](assets/architecture.png?v=1.1.3-2)

The codebase is organized as a header-modular C++17 pipeline under [`src/`](src/):

| Module | Primary Responsibility |
| :--- | :--- |
| [`src/alloc_types.hpp`](src/alloc_types.hpp) | `NodeArena` chunk pool (`64 KB`–`1 MB`), trivially destructible `FsNode` (`104 B`) with `FsNodePtr` deleter, `VolumeMetrics` cluster geometry, `ScanSummary`, `SeBackupPrivilege` token acquisition, safe numeric parsers, and RFC 8089 URI encoding (`file:///`, `wpd:///`, `adb:///`). |
| [`src/alloc_scanner.hpp`](src/alloc_scanner.hpp) | `ParallelScanner` adaptive multi-threaded work queue, Win32 `FindFirstFileExW` large-fetch enumeration, 64-shard hardlink deduplication, reparse-point loop guards, and `NtfsStreamInspector` (`FindFirstStreamW`). |
| [`src/alloc_wpd.hpp`](src/alloc_wpd.hpp) | `WpdManager` & `WpdScanner` zero-dependency COM traversal for MTP/WPD portable devices (`--unlocaldisk`) with RAII `ComScope` lifecycle management. |
| [`src/alloc_adb.hpp`](src/alloc_adb.hpp) | `AdbManager` & `AdbScanner` Android ADB storage breakdown (`dumpsys diskstats` + `stat` leftover detection) with handle-restricted `CreateProcessW` execution and per-serial snapshot caching. |
| [`src/alloc_filter.hpp`](src/alloc_filter.hpp) | `QueryFilter` non-recursive two-pointer wildcard matcher (`wildcardMatch`), `MetricPredicate` & `AttributePredicate` evaluation pipeline, hardlink-preserving subtree pruning, and safe bounds parsing. |
| [`src/alloc_views.hpp`](src/alloc_views.hpp) | `ReportEngine` output formatters (`drives`, `tree`, `top`, `categories`, `analyze`, `report`), structured JSON `"telemetry"` emission, and heuristic space reclamation rules. |
| [`src/allocsight.cpp`](src/allocsight.cpp) | Wide-character CLI entry point (`wmain`), single-pass option parser, JSON error reporting, and execution telemetry summary. |

---

## Performance Benchmarks: AllocSight vs. Mainstream AI Scanning Methods

When AI coding agents (such as Claude Code, Cursor, Codex, Antigravity, or Copilot) execute disk space diagnostics on Windows, they typically invoke shell pipelines (`PowerShell Get-ChildItem`), write one-off scripts (`Python os.walk` / `Node.js fs`), or call general-purpose CLI utilities.

To evaluate real-world performance with 100% rigor and zero fabrication, a deterministic test corpus of **100,000 files across 1,101 directories** (`1,100` nested subdirectories + root) was generated on an NTFS volume with default 4 KB clusters (512 bytes per file: **48.8 MB logical data vs. 390.6 MB physical cluster allocation**). Wall-clock latency was measured on **Windows 11 x64 NVMe SSD (Intel Core i5-12500H, 12C/16T)** across all locally installed scanners under identical warm-cache conditions (median of 5 runs for fast tools, 2–3 runs for multi-second script scanners; reproducible via [`benchmarks/run_benchmark.ps1`](benchmarks/run_benchmark.ps1)):

![AllocSight Benchmark Comparison](assets/benchmark.png?v=1.1.3-2)

| Tool / Execution Method | Wall-Clock Latency | Throughput | Relative Speed | Physical Cluster Size (390.6 MB) | Structured JSON Output | Loop & Cloud Recall Safety |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **AllocSight v1.1.3 (`-t 16`)** | **78.1 ms** | **1,280,410 files/s** | **1.00x (Baseline)** | **Exact (Dual Physical + Logical)** | **Built-in (`file:///` + `telemetry`)** | **Kernel surrogate check + 0 B cloud recall** |
| **AllocSight v1.1.3 (`-t 4`)** | **112.3 ms** | 890,472 files/s | 1.44x slower | **Exact (Dual Physical + Logical)** | **Built-in (`file:///` + `telemetry`)** | **Kernel surrogate check + 0 B cloud recall** |
| **AllocSight v1.1.3 (`-t 2`)** | **137.0 ms** | 729,927 files/s | 1.75x slower | **Exact (Dual Physical + Logical)** | **Built-in (`file:///` + `telemetry`)** | **Kernel surrogate check + 0 B cloud recall** |
| **Robocopy (`/L /S /BYTES /MT:16`)** | **188.8 ms** | 529,661 files/s | 2.42x slower | Logical only (48.8 MB) | No (Flat summary text only) | Built-in traversal |
| **PowerShell 7.6 (`.NET EnumerateFiles`)** | **199.4 ms** | 501,505 files/s | 2.55x slower | Logical only (48.8 MB) | No (Requires script) | Crashes on ACL denial without custom catch |
| **AllocSight v1.1.3 (`-t 1`)** | **216.0 ms** | 462,963 files/s | 2.77x slower | **Exact (Dual Physical + Logical)** | **Built-in (`file:///` + `telemetry`)** | **Kernel surrogate check + 0 B cloud recall** |
| **Python 3.13.3 (`os.scandir` + cached stat)** | **330.9 ms** | 302,206 files/s | 4.24x slower | Logical only (48.8 MB) | Requires custom script | Single-threaded GIL bound |
| **CMD (`cmd.exe /c dir /s /a /-c`)** | **981.0 ms** | 101,937 files/s | 12.56x slower | Logical only (48.8 MB) | No (Overwhelms context window) | Prone to loop / deep path errors |
| **PowerShell 7.6 (`Get-ChildItem -Recurse`)** | **1,557.5 ms** | 64,205 files/s | 19.94x slower | Logical only (48.8 MB) | No (`FileInfo` pipeline overhead) | Traverses junctions by default; high memory |
| **Python 3.13.3 (`os.walk` + `os.path.getsize`)** | **12,199.2 ms** | 8,197 files/s | 156.20x slower | Logical only (48.8 MB) | Requires custom script | Triggers 100,000 `GetFileAttributesExW` calls |
| **Node.js v24.19 (`fs.readdirSync` + stat)** | **12,291.1 ms** | 8,136 files/s | 157.38x slower | Logical only (48.8 MB) | Requires custom script | `Dirent` lacks size; triggers 100k stat syscalls |

> **Real-World Full-Volume Sanity Check (Same Host, Non-Admin `BackupPriv=OFF`)**: Scanning a 465.7 GB NTFS partition containing **2,754,399 files and 333,612 directories** (`367.7 GB` allocated) completed in **26.32 s** (cold cache) and **15.60 s** (warm cache).

### Multi-Core Scaling & Legacy Device Simulation (1 ~ 16 Worker Threads)

To evaluate how AllocSight performs on older, lower-spec hardware (such as single-core cloud VMs, dual-core laptops, or budget IPCs) and multi-agent thread budgets, AllocSight provides explicit worker thread control via `-t <N>`. Below is the empirical scaling curve measured on the 100,000-file NTFS corpus:

| Hardware Profile / Thread Config | Worker Threads | Latency (100k Files) | Throughput | Speedup vs `-t 1` | Advantage vs. Mainstream Script Scanners |
| :--- | :---: | :---: | :---: | :---: | :--- |
| **AllocSight (`-t 1`)** | **1 Thread** (Single-core VM / legacy PC) | **216.0 ms** | 462,963 files/s | 1.00x | **Still 1.5x faster than Python `os.scandir`, 7.2x faster than `Get-ChildItem`, and 56x faster than Node.js/`os.walk`** |
| **AllocSight (`-t 2`)** | **2 Threads** (Dual-core laptop / low-power) | **137.0 ms** | 729,927 files/s | 1.58x faster | **1.4x faster than 16-thread Robocopy and 2.4x faster than Python `os.scandir`** |
| **AllocSight (`-t 4`)** | **4 Threads** (Quad-core PC / 4-agent budget) | **112.3 ms** | 890,472 files/s | 1.92x faster | **1.7x faster than Robocopy `/MT:16` while keeping 12 logical cores free** |
| **AllocSight v1.1.3 (`-t 16`)** | **16 Threads** (Modern multi-core CPU) | **78.1 ms** | **1,280,410 files/s** | **2.77x faster** | **Adaptive top-level work sharing + 64KB–1MB `NodeArena` + trivially destructible `104 B` `FsNode`** |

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

1. **Full Hierarchy & Cluster Accounting in Sub-100 ms (`78.1 ms` for 100k Files)**:
   Unlike flat scalar counters such as `robocopy /L`, AllocSight builds a complete in-memory `FsNode` hierarchy, aligns every file to its NTFS cluster size (4 KB), checks reparse-point surrogate tags, and formats structured JSON in **78.1 ms** (~1.28M files/s) — **2.4x faster than 16-thread Robocopy** and **2.5x faster than `.NET DirectoryInfo.EnumerateFiles`**.
   In v1.1.3, adaptive top-level queue sharing eliminates worker starvation on wide directory trees, `NodeArena` scales chunks from `64 KB` up to `1 MB`, and `FsNode` is trimmed to `104 B` trivially destructible memory.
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
| `--unlocaldisk` | *(none)* | `false` | Enable scanning portable/Android devices (`wpd:` via MTP/WPD or `adb:` via ADB). |
| `-j`, `--json` | *(none)* | `false` | Emit structured JSON output (including `telemetry` and JSON error objects) for AI agents. |
| `-q`, `--quiet` | *(none)* | `false` | Suppress scan telemetry summary on `stderr`. |

### Usage Examples

```powershell
# 1. Inspect all logical volumes
allocsight drives

# 2. Render a 3-level allocation tree of D:\ showing items >= 100 MB
allocsight tree D:\ -d 3 -m 100mb -n 20

# 3. Identify Top 30 largest individual files on D:\
allocsight top D:\ --files -n 30

# 4. Run automated cleanup diagnostics on C:\ and export a Markdown report
allocsight report C:\ -n 40 -o cleanup_report.md -q

# 5. Filter for AI model weights (> 500 MB) modified more than 30 days ago
allocsight top D:\ --files -f "category:AI Models; allocated>500mb; modified>30days"

# 6. List mounted drives AND connected portable devices (smartphones/MTP)
allocsight drives --unlocaldisk

# 7. Scan a connected smartphone (e.g., photos folder in internal storage)
allocsight tree "wpd:0\DCIM" -d 2 -n 20 --unlocaldisk -q

# 8. Run smart cleanup diagnostics on a phone (APKs, large videos, downloads)
allocsight analyze "wpd:0" -n 30 --unlocaldisk -q
```

### Smartphone & Portable Storage Inspection (MTP / WPD)

Smartphones connected via USB operate via the Media Transfer Protocol (MTP) within the Windows Portable Devices (WPD) namespace rather than standard block storage volumes with drive letters. AllocSight provides native zero-dependency WPD COM traversal:

- **Explicit Safety Gating (`--unlocaldisk`)**: Because MTP devices communicate over serialized USB packet transactions without physical cluster allocation, scanning portable devices strictly requires the `--unlocaldisk` flag.
- **Multiple Device Safety**: When multiple smartphones are connected, AllocSight never initiates an unbounded multi-device sweep; it lists detected devices and requires targeting a specific index (`wpd:0`, `wpd:1`) or model name (`wpd:Xiaomi`).
- **Subfolder Targeting**: To avoid battery drain and slow USB transfers, users can directly inspect subtrees like `"wpd:0\DCIM"` or `"wpd:Xiaomi\Download"`.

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
| `safe_temp_cache` | `SAFE` | Known cache/temporary directories (`temp`, `tmp`, `cache`, `dxcache`, `_cacache`, `pnpm-cache`, `squirreltemp`, `crashpad`, `shadercache`, `gpucache`) $\ge 10\text{ MB}$. |
| `orphan_staging` | `SAFE` | Interrupted installer staging or temporary browser automation profiles $\ge 20\text{ MB}$. |
| `logs_and_temp_files` | `SAFE` | Individual `.log`, `.dmp`, `.tmp`, `.bak`, `.old`, `.crdownload`, `.ushaderprecache` files $\ge 10\text{ MB}$. |
| `already_extracted_archive` | `REVIEW` | Archive (`.zip`, `.7z`, `.rar`, `.tar.gz`, `.tgz`) $\ge 50\text{ MB}$ whose base stem matches an existing sibling directory in the same parent folder. |
| `duplicate_copy_folder` | `REVIEW` | Directories containing copy suffixes (`- Copy`, `- 副本`, `old_backup`) $\ge 50\text{ MB}$. |
| `dev_artifacts` | `REVIEW` | Rebuildable build/dependency trees (`node_modules`, `.venv`, `venv`, `__pycache__`, `target`) $\ge 50\text{ MB}$. |
| `large_archives_installers` | `REVIEW` | Standalone disk images, wheel packages, debug symbols, or installers (`.iso`, `.whl`, `.conda`, `.msi`, `.pdb`) $\ge 100\text{ MB}$. |
| `wsl_docker_vhdx` | `REVIEW` | WSL2 or Docker virtual disk images (`ext4.vhdx` $\ge 2\text{ GB}$); reclaimable via `wsl --shutdown` and `diskpart compact`. |
| `package_manager_caches` | `REVIEW` | Build tool, package manager, and ML model caches (`.gradle`, `.m2`, `go-build`, `huggingface` $\ge 50\text{ MB}$). |
| `ide_system_caches` | `REVIEW` | IDE workspace and symbol indexing caches (`.vs`, `.idea`, `workspaceStorage` $\ge 50\text{ MB}$). |
| `bloated_git_pack` | `REVIEW` | Bloated Git object pack storage (`.git/objects/pack` $\ge 200\text{ MB}$); reclaimable via `git gc --prune=now`. |
| `stale_large_files` | `REVIEW` | Individual files $\ge 250\text{ MB}$ with last-write timestamps older than 180 days. |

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

For AI Agent integration instructions, see [`SKILL.md`](SKILL.md) and [`CHANGELOG.md`](CHANGELOG.md).

---

## Building from Source

AllocSight requires a C++17 compiler targeting Windows x64 (`MinGW-w64 GCC/Clang` or `MSVC`) and links exclusively against standard Windows OS libraries (`kernel32`, `advapi32`, `ole32`, `oleaut32`, `uuid`).

### Option 1: PowerShell Build Script (MinGW-w64)

```powershell
.\build.ps1
```

Or compile directly in a single invocation:

```powershell
g++ -O3 -s -std=c++17 -municode -static src/allocsight.cpp -lole32 -loleaut32 -luuid -o allocsight.exe
```

### Option 2: CMake (MSVC or MinGW-w64)

```powershell
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

---

## License

Distributed under the terms of the [MIT License](LICENSE). Copyright (c) 2026 AllocSight Contributors.
