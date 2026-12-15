# Changelog

All notable changes to **AllocSight** are documented in this file.

## [v1.1.3] - 2026-12-16

### Performance & Memory Architecture
- **Adaptive Top-Level Work Sharing (`ParallelScanner`)**: Fixed top-level worker thread starvation when scanning directories with `<= 16` immediate subdirectories by sharing excess child tasks immediately when idle workers exist and adapting global-queue batch dequeue size (`1..8`) to queue depth.
- **Trivially Destructible `FsNode` (`104 B`) & `FsNodePtr`**: Moved `NodeArena` ownership into `FsNodeDeleter` (`FsNodePtr`), switched `NodeChildren` to arena-only pointer arrays, and shrunk `FsNode` from `120 B` to `104 B` with `static_assert(std::is_trivially_destructible_v<FsNode>)`.
- **On-Demand `NodeArena` Chunk Scaling**: Reduced initial per-worker arena chunk allocation from `1 MB` to `64 KB` (doubling up to `1 MB`), lowering baseline memory footprint on small directory scans by up to 16x.
- **64-Shard Hardlink Deduplication**: Replaced the single global hardlink mutex with 64 sharded `(fileId, volumeSerial)` buckets, eliminating thread contention on hardlink-heavy volumes (`WinSxS`, package caches).
- **Lazy Sibling Archive Check (`ReportEngine::analyze`)**: Deferred `siblingDirNames` hash-set construction and UTF-8 conversion until a container actually holds a `>= 50 MB` archive file.
- **100k-File NTFS Benchmark (Windows 11 x64, i5-12500H 12C/16T, NVMe SSD, warm-cache median)**: **78.1 ms** (`1,280,410 files/s`) at 16 threads; **112.3 ms** at 4 threads; **137.0 ms** at 2 threads; **216.0 ms** at 1 thread.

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
