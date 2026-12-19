# Changelog

All notable changes to **AllocSight** are documented in this file.

## [v1.2.0] - 2026-12-20

### 2x2 Dual Entry Modes & Native Windows UAC Self-Elevation
- **PC Mode 1 — Non-Admin (`--non-admin`, default)**: Zero UAC prompts; upgraded from `FindFirstFileExW` to dynamically resolved `ntdll.dll` `NtOpenFile` (parent-relative directory handles up to depth 32) + `NtQueryDirectoryFile` (`FileFullDirectoryInformation`, 64 KB -> 128 KB reusable buffers) with automatic Win32 fallback.
- **PC Mode 2 — Administrator / Raw NTFS `$MFT` (`--admin` / `--mft`)**:
  - New direct NTFS Master File Table engine ([`src/alloc_mft.hpp`](src/alloc_mft.hpp)) reading raw `$MFT` extents sequentially in 4 MB DMA chunks overlapped with multi-core parsing, USA multi-sector fixup, extension-record merging, DOS 8.3 suppression, hardlink deduplication, ADS extraction, and Windows CompactOS (`IO_REPARSE_TAG_WOF` / `:WofCompressedData`) physical size support.
  - Zero per-record heap allocations via inline primary names + per-worker flat overflow pools and zero-copy tree assembly.
  - **Native Windows UAC Elevation Relay**: When an AI agent or standard user runs `--admin` / `--mft`, AllocSight automatically invokes `ShellExecuteExW("runas")` to display the official Windows UAC consent prompt and seamlessly relays elevated stdout/stderr/JSON/exit code back to the calling terminal (add `--no-elevate` for headless CI scripts to receive structured `{"error": "...", "requiresAdmin": true}` without prompting).
- **Mobile Mode 1 — Android ADB (`"adb:0"`, `"adb:<IP>:<PORT>"`, `--adb`)**:
  - Single-process zero-fork 3-tier `/sdcard` scanner preferring `find . -type f -printf '%s|%T@|%p\n'` (with batched `find -exec stat {} +` and `du -ak` fallbacks) and omitting `-xdev` so Android 11+ FUSE/bind-mounted `Android/data` and `Android/obb` directories are fully traversed.
  - Combines `df -k`, `dumpsys diskstats`, and `pm list packages` in one shell call; cross-references installed packages against `/sdcard/Android/{data,obb,media}/<pkg>` to detect orphaned folders left behind by uninstalled apps.
  - Native wireless ADB auto-connect for explicit `"adb:<IP>:<PORT>"` endpoints, wireless-safe sequential stream scheduling, subpath scans (`"adb:0/DCIM"`), fixed 2x app cache double-counting, and lowered individual app visibility threshold to `2 MB`.
- **Mobile Mode 2 — No-ADB MTP/WPD (`"mtp:0"` / `"wpd:0"`, `--no-adb` / `--mtp`)**:
  - Cross-folder 512-object bulk property coalescing via `IPortableDevicePropertiesBulk::QueueGetValuesByObjectList`, eliminating single-child per-object fallback RPCs.
  - Automatic `fast-5key` profile (`ScanConfig::needModifiedTime = false`) on `tree`/`categories` without time filters (omitting expensive per-object `WPD_OBJECT_DATE_MODIFIED` queries).
  - Read-only session opening (`GENERIC_READ`), single-connection reuse, USB MTP hang/disconnect detection (`0x802A0006` / device disconnect) with liveness probing so a single unresponsive folder is skipped instead of aborting or stalling the entire scan.
- **Unified Mobile & Mode Routing**: Added `"mobile:0"` / `"phone:0"` (auto-selects online ADB, seamlessly falls back to No-ADB MTP) and unified `--mode <auto|non-admin|admin|mft|adb|no-adb|mtp>`.

### Core Algorithm & Post-Processing Optimizations
- **Zero-`CreateFileW` Hardlink Deduplication (`--hardlinks`)**: Switches `NtQueryDirectoryFile` to `FileIdFullDirectoryInformation` (class 38) paired with 64 sharded open-addressing `FlatUint64Set` tables — scanning hardlink-heavy multi-million-file volumes at virtually the same speed as standard scans.
- **Faster Filtering, Ranking & Diagnostics**:
  - `QueryFilter`: Pre-built `FlatStringMap` extension lookup, lower-bound size subtree pruning, numeric/attribute checks before filename wildcards, and top-down directory match propagation.
  - `ReportEngine`: Online Top-K min-heap with exact subtree pruning in `top`, stack-buffered O(1) category buckets in `categories`, and 2-level skew-aware `FsNode::aggregateParallel()`.
- **Benchmarks (100k-File Deterministic NTFS Corpus, Win11 x64 NVMe SSD, 12C/16T, Warm-Cache Median)**:
  - **62.9 ms** (`1,589,825 files/s` wall-clock; **45.2 ms / 2.21M files/s** internal scan) at 16 threads — **24% faster than v1.1.3 (78.1 ms)**, **3.00x faster than Robocopy MT:16**, and **195x faster than Node.js**.
  - **82.6 ms** at 4 threads (`1.21M files/s`); **130.5 ms** at 2 threads; **201.6 ms** at 1 thread.
  - Multi-million-file real NTFS volume stress test (~2.75M files, ~333k dirs): Non-Admin `win32-nt` **1.86x–2.09x faster** than v1.1.3; Admin raw `$MFT` **2.83x faster** with `0` access errors.

### 3-Tier Precision AI Cleanup Engine (`[SAFE]` / `[REVIEW]` / `[PROTECTED]`)
- **Explicit `[PROTECTED]` Personal Data Guardrails**: Automatically guards vital mobile personal directories (`DCIM\Camera`, `CallRecord`/`Recordings`, `Documents`, device backups) from ever entering `[SAFE]` or stale-file cleanup candidates, and emits `"protectedPaths"` in `analyze -j` JSON and dedicated protection tables in Markdown reports.
- **Zero-Overlap Accounting & Mobile Heuristics**: Prevents double-counting when a `[SAFE]` cache lives inside a `[REVIEW]` folder; adds mobile recycle bins/thumbnail caches (`.RecycleBinHW`, `.Trash`, `.thumbnails`, `.photoShare\thumb`), rotated logs (`.log.*`), crash traces (`.xcrash`, `xlog`, `flog`, `msflogs`), uninstalled orphan OBB/data detection, and classifies `.apk` installers as `[REVIEW]` rather than auto-deleting.
- **Transparent MTP Visibility Reporting**: When scanning mobile volume roots over No-ADB MTP, reports unaccounted private Android `/data` partition space in both terminal and JSON (`unaccountedPrivateBytes`, `visibilityNote`).

---

## [v1.1.3] - 2026-12-16

### Performance & Memory Architecture
- **Adaptive Top-Level Work Sharing (`ParallelScanner`)**: Fixed top-level worker thread starvation when scanning directories with `<= 16` immediate subdirectories by sharing excess child tasks immediately when idle workers exist and adapting global-queue batch dequeue size (`1..8`) to queue depth.
- **Trivially Destructible `FsNode` (`104 B`) & `FsNodePtr`**: Moved `NodeArena` ownership into `FsNodeDeleter` (`FsNodePtr`), switched `NodeChildren` to arena-only pointer arrays, and shrunk `FsNode` from `120 B` to `104 B` with `static_assert(std::is_trivially_destructible_v<FsNode>)`.
- **On-Demand `NodeArena` Chunk Scaling**: Reduced initial per-worker arena chunk allocation from `1 MB` to `64 KB` (doubling up to `1 MB`), lowering baseline memory footprint on small directory scans by up to 16x.
- **64-Shard Hardlink Deduplication**: Replaced the single global hardlink mutex with 64 sharded `(fileId, volumeSerial)` buckets, eliminating thread contention on hardlink-heavy volumes (`WinSxS`, package caches).
- **Lazy Sibling Archive Check (`ReportEngine::analyze`)**: Deferred `siblingDirNames` hash-set construction and UTF-8 conversion until a container actually holds a `>= 50 MB` archive file.
- **100k-File NTFS Benchmark (Windows 11 x64, 12C/16T, NVMe SSD, warm-cache median)**: **78.1 ms** (`1,280,410 files/s`) at 16 threads; **112.3 ms** at 4 threads; **137.0 ms** at 2 threads; **216.0 ms** at 1 thread.

### Bug Fixes & Safety
- **Decoupled `-d / --depth` from Scan Depth**: Fixed a regression where `-d <N>` truncated `ParallelScanner` directory traversal (`maxScanDepth`), causing incomplete directory totals when `-d` was passed. Added explicit `--scan-depth <N>` for intentional shallow pruning.
- **Fixed `NodeChildren` Heap Leak**: Eliminated heap `new FsNode*[]` leaks in `QueryFilter::cloneSubtree`, `AdbScanner`, and directory ADS attachment.
- **Fixed Directory ADS Overwrite & Duplicate Hardlink ADS**: Directory Alternate Data Streams are now recorded cleanly as sibling stream entries instead of being overwritten by `assignFromArena`, and duplicate hardlinked files no longer double-count shared MFT ADS streams.
- **Fixed `busyWorkers` Data Race**: Converted `busyWorkers` in `ParallelScanner` to `std::atomic<int>` for C++17 data-race safety.
- **Fixed UNC Long-Path & URI Formatting**: `ensureLongPathPrefix` and `pathToFileUri` now properly handle UNC paths (`\\server\share` -> `\\?\UNC\server\share` and `file://server/share`).
- **Fixed `QueryFilter` Hardlink Preservation & Numeric Safety**: `cloneSubtree` now preserves `isHardLink` and `diagTag`; replaced uncaught `std::stoi`/`std::stod`/`std::stoll` calls across CLI, filter, WPD, and ADB parsers with bounds-checked `parseInt64Safe` / `parseNonNegDoubleSafe`.
- **Fixed CLI Single-Pass Option Parsing**: Option values such as `-o report` or `-f tree` can no longer be misinterpreted as subcommands; added `--` end-of-flags support and early validation on missing flag arguments or invalid numeric values.
- **Fixed WPD COM Lifecycle & Logging**: Added RAII `ComScope` (`CoUninitialize()` paired strictly with `CoInitializeEx` `S_OK`/`S_FALSE`) and UTF-8 `%s` logging in `WpdScanner`.
- **Fixed `-d 0` & JSON `--folders` Consistency**: `emitTreeLevel` now respects `-d 0`, and `emitNodeJson` respects `--folders`.

### Android ADB & AI Agent JSON Enhancements
- **Added Android ADB Storage Scanner (`src/alloc_adb.hpp`)**: Supports `"adb:0"` / `"adb:<serial>"` under `--unlocaldisk` using `dumpsys diskstats` and `find ... -exec stat -c '%s|%n'` without hardcoded device capacities or fake file sizes; added serial-scoped offline snapshot caching, non-blocking `PeekNamedPipe` timeout enforcement, `PROC_THREAD_ATTRIBUTE_HANDLE_LIST` handle isolation (preventing spawned `adb` server daemons from holding caller stdout pipes open), and fixed `parseStringArray` infinite loop on unquoted tokens.
- **Structured JSON `telemetry` & Error Payloads**: Every `-j` / `--json` scan response (`tree`, `top`, `categories`, `analyze`) now includes a `"telemetry"` object (`version`, `elapsedMs`, `filesCount`, `dirsCount`, `altStreamsCount`, `hardLinksDeduped`, `hardLinksBytesSaved`, `accessErrors`, `threadsUsed`, `backupPrivilege`, `wasCancelled`), `top` JSON includes `"fileUri"`, and CLI/target errors in `-j` mode emit valid `{"error": "..."}` JSON payloads.

### Visual Assets & Documentation
- Redesigned visual identity across all 6 documentation languages (`en`, `zh-CN`, `es`, `fr`, `ru`, `ar`) in a unified Carbon-Titanium, Electric Cyan, Solar Amber, and Mint Emerald aesthetic (`banner.png`, `terminal-demo.png`, `architecture.png`, `benchmark.png` under [assets/](assets/) and [docs/i18n/assets/](docs/i18n/assets/)).
- Generated master hero banner, architecture schematic, split-pane CLI/JSON showcase, benchmark backdrop, and localized `zh-CN`/`es`/`fr`/`ru` banners with Nano Banana, paired with localized Edge/Chromium typography composites and interactive 11-run NTFS benchmark charts (`benchmarks/generate_chart.py`).

---

## [v1.1.2] - 2026-10-07
- Added `NodeArena` chunk allocator and WPD/MTP portable device scanning (`--unlocaldisk`, `wpd:`).
- Updated multi-agent concurrency topology guide and sanitized benchmark documentation.

## [v1.1.0] - 2026-10-06
- Added `--hardlinks` NTFS hardlink deduplication and enhanced diagnostics.

## [v1.0.0] - 2026-09-30
- Initial native C++17 Win32 parallel NTFS cluster allocation analyzer and space cleanup CLI.
