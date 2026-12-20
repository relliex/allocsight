---
name: allocsight-disk-cleanup
description: High-speed Windows PC (Non-Admin NT & Admin UAC NTFS $MFT) and Android mobile (ADB & No-ADB MTP) disk allocation analyzer and 3-tier AI space cleanup CLI (allocsight.exe). Use when checking disk space, auditing C:/D:/E:/F: drives or connected phones, finding caches/orphaned app leftovers/large files, or generating clickable Markdown/JSON cleanup reports while protecting personal data.
---

# AllocSight v1.2.1 Disk & Mobile Space Cleanup Skill

Use `allocsight.exe` to perform sub-second, cluster-accurate disk space analysis on Windows PCs and connected Android smartphones, producing structured 3-tier (`[SAFE]` / `[REVIEW]` / `[PROTECTED]`) recommendations without modifying user files unless explicitly instructed.

## 2x2 Dual Entry Modes (PC & Mobile)

| Platform | Entry Mode | CLI Invocation | When to Use |
| :--- | :--- | :--- | :--- |
| **PC** | **Non-Admin (`win32-nt`)** | `--non-admin` (default) | Fast standard scans (`C:`, `D:`, project dirs) with zero UAC prompts. |
| **PC** | **Admin / NTFS `$MFT`** | `--admin` or `--mft` | Full `C:\` system audits (`WinSxS`, `ProgramData`, `System Volume Information`) with `accessErrors=0`. Automatically prompts official Windows UAC confirmation and relays JSON/stdout back to the agent. Pass `--no-elevate` in headless CI to fail fast without GUI prompts. |
| **Mobile** | **ADB Mode (`adb`)** | `"adb:0"`, `"adb:<IP>:<PORT>"`, or `--adb` | Full 100% phone storage audit (`/data/data`, `/data/app`, clearable app caches, full `/sdcard` tree including `Android/data`, plus uninstalled orphan app detection). |
| **Mobile** | **No-ADB / MTP (`wpd-mtp`)** | `"mtp:0"` / `"wpd:0"` or `--no-adb` | Zero-setup scanning when USB debugging is OFF (shared `/sdcard` user storage via 512-object coalesced bulk MTP). |
| **Mobile** | **Unified Auto-Entry** | `"mobile:0" --unlocaldisk` | Automatically picks online ADB if available, otherwise falls back seamlessly to No-ADB MTP. |

## Core Commands

1. **Overview of all local drives (plus connected phones with `--unlocaldisk`)**:
   ```powershell
   .\allocsight.exe drives -j
   .\allocsight.exe drives --unlocaldisk -j
   ```
2. **Recommended Single-Pass Full Untruncated AI Briefing (`audit` — zero truncation by default; 1 scan gives full tree + all categories/exts + heavy files & dirs + all 3-tier diagnostics + all OS-managed stores & installed apps + all unclassified dirs + embedded `aiGuidance` + full `telemetry`)**:
   ```powershell
   # Standard Non-Admin PC full untruncated briefing (omit -n for unlimited; pass -n N only if capping)
   .\allocsight.exe audit D:\ -d 3 -j

   # Administrator / Raw NTFS $MFT full C:\ system-drive briefing (zero blind spots)
   .\allocsight.exe audit C:\ --admin --hardlinks --ads -d 3 -j

   # Smartphone full single-pass briefing (ADB USB/Wireless or No-ADB MTP; all apps listed)
   .\allocsight.exe audit "mobile:0" --unlocaldisk -j
   ```
3. **100% Raw Full-Tree NDJSON Stream (`dump` — literally EVERY file & directory in the entire tree, zero truncation, O(1) RAM)**:
   ```powershell
   .\allocsight.exe dump C:\ --admin --hardlinks -o c_full.jsonl
   .\allocsight.exe dump "adb:0" --unlocaldisk -o phone_full.jsonl
   ```
4. **Focused commands (`tree`, `top`, `categories`, `analyze`) for fast follow-up drilling (all untruncated by default unless `-n N` is passed)**:
   ```powershell
   .\allocsight.exe tree D:\ -d 3 -j
   .\allocsight.exe analyze D:\ -j
   .\allocsight.exe analyze C:\ --admin -j
   .\allocsight.exe top C:\ -m 100mb -j
   ```
5. **Smartphone explicit mode commands (ADB USB/Wireless incl. `/data/local/tmp` & external `/storage/*`, or No-ADB MTP)**:
   ```powershell
   # Explicit ADB (USB or wireless IP:PORT with auto-connect; tree/audit auto-default to -d 4 on mobile)
   .\allocsight.exe tree "adb:0" --unlocaldisk -j
   .\allocsight.exe analyze "adb:192.168.x.x:5555" --unlocaldisk -j
   # Force fresh live rescan right after cleaning (bypass 180s snapshot cache)
   .\allocsight.exe analyze "adb:0" --unlocaldisk --no-cache -j
   .\allocsight.exe tree "adb:0/DCIM" --unlocaldisk -d 2 -j

   # Explicit No-ADB MTP (zero USB debugging; 180s local snapshot cache)
   .\allocsight.exe analyze "mtp:0" --unlocaldisk -j
   .\allocsight.exe tree "mtp:0\Download" --unlocaldisk -d 2 -j
   ```
6. **Generate a clickable Markdown report (`file:///` links + 3-tier tables + embedded AI risk guidance)**:
   ```powershell
   .\allocsight.exe report D:\ -o cleanup_report.md -q
   ```

## Best Practices & Operational Safety Protocol for Autonomous AI Space Cleanup

1. **Respect the 3-Tier Classification (`[SAFE]` / `[REVIEW]` / `[PROTECTED]`)**:
   - **`[SAFE]`**: Deterministic caches (`.cache` outside Themes, `*_cache`/`*_caches`), temp folders, Electron auto-updater caches (`AppData\Local\*-updater`), Windows Delivery Optimization cache (`delivery_optimization`, requires stopping `DoSvc` first), Recycle Bin (`$Recycle.Bin`, inspect all user SID folders in Admin mode), regenerable gallery thumbnails (`thumbdb`, `.thumbnails`, `thumbnail_cache`), rotated debug logs, clearable Android app caches (when `dumpsys` does not lag live `df`), and orphaned OBBs of uninstalled games.
   - **`[REVIEW]`**: Mobile gallery/file recycle bins (`recycle`, `.File_Recycle`, `.Trash`), theme caches (`Themes/.cache` containing `.hwt`/`.mtz`), messenger media caches (`chatpic`, `shortvideo`, `MicroMsg`, `QQ`), deep raw debug/audio PCM dump folders, `.apk`/`.exe`/`.msi` installers, extracted archives, verified developer build artifacts (`node_modules` with sibling `package.json` outside app runtimes, `target` with sibling `Cargo.toml`/`pom.xml`), orphaned `Android/data` leftovers, dormant heavy third-party apps (`android_dormant_heavy_app`, strictly filtered via `pm list packages -3`), stale `android_app_cache` (downgraded when `diskstatsExceedsLiveDf: true`), and stale large files — **always confirm with the user before deleting**.
   - **OS & Installed-Software Protection**: Critical PC stores (`Windows\Installer`, `Windows\WinSxS`, `Windows\System32`, `Recovery`, `ProgramData\Package Cache`, `InstallerCache`, `WindowsApps`) and non-cache binaries inside `Program Files*` / `AppData\Local\Programs` are automatically shielded from cleanup rules.
   - **`[PROTECTED]`**: Check `protectedPaths` in `analyze -j` (`DCIM\Camera`, `CallRecord`/`Recordings`, `Documents`, device backups). **NEVER recommend auto-deleting protected personal directories.**
2. **Distinguish Actionability on PC & Non-Root Android (`actionability` & `safetyHint` in `-j`)**:
   - **`direct_delete` (PC & `/sdcard/...`)**: Directly removable after tier check / user approval (note `$Recycle.Bin` under Admin mode may hold multiple user SID folders that `Clear-RecycleBin` skips).
   - **`service_stop_then_delete` (`delivery_optimization`)**: Stop Windows Delivery Optimization (`net stop DoSvc`) or use Storage Sense / Disk Cleanup before deleting locked P2P cache files.
   - **`force_stop_then_delete` (SQLite WAL caches such as gallery `thumbdb` / `.thumbnails` / `*.db-wal` / `*.db-shm`)**: **ALWAYS run `adb shell am force-stop <owning_gallery_pkg>` BEFORE deleting** SQLite thumbnail databases to prevent lock corruption or instant background regeneration.
   - **`clear_cache` (`android_app_cache`)**: Clear non-destructively via Phone Settings or `adb shell pm trim-caches`.
   - **`in_app_or_pm_clear` (`/data/data` private app hogs)**: On non-root Android, individual subfiles inside `/data/data/<pkg>` cannot be selectively deleted. **`adb shell pm clear <pkg>` resets the ENTIRE app, logs the user out, and permanently erases chat history and drafts!** NEVER run `pm clear` without explicit user consent; recommend the app's built-in storage cleanup menu instead.
   - **`uninstall_candidate` (`android_dormant_heavy_app`)**: User-installed third-party apps (`pm list packages -3`) with huge APK+ART binaries (`>= 150 MB`) and minimal user data (`<= 15 MB`); suggest uninstalling via Settings or `adb uninstall <pkg>` only if the user no longer needs the app.
3. **Check `diskstatsStale` & Auto-Invalidating 180s Snapshot Caching (ADB & MTP)**:
   - Android refreshes `/data/system/diskstats_cache.json` only during idle + charging (typically once per 24h). If `diskstatsStale: true` or `diskstatsExceedsLiveDf: true` appears in JSON (or `[WARNING - Stale Cache]` in CLI), tell the user that per-app `/data` sizes lag recent cleanups while `/sdcard` file sizes are live (and note `android_app_cache` is downgraded to `[REVIEW]` when `dumpsys` exceeds live `df`).
   - Consecutive ADB and No-ADB MTP commands within 180 seconds automatically reuse a local snapshot (`fromSnapshotCache: true`) and auto-invalidate whenever live free space shifts by `> 4 MB`; pass `--no-cache` to force an immediate full rescan.
4. **Check `visibilityNote` on No-ADB MTP Scans**:
   - No-ADB MTP can only read shared `/sdcard` storage. If `unaccountedPrivateBytes` in `analyze -j` is large, inform the user that the remaining space lives in OS-private Android `/data/data` and `/data/app` partitions and recommend enabling ADB (`adb:0`) for 100% visibility.
5. **Verify Ambiguous `temp` or `cache` Folders**:
   - Before recommending whole-folder deletion of a user-created `temp` or `cache` folder, drill down (`.\allocsight.exe tree "<folder>" -d 3 -q`) to confirm it contains no source code, weights, or databases.
6. **Always Provide Clickable `file:///` Links**:
   - Use the percent-encoded `fileUri` fields emitted by `-j` so users can open any folder directly.

## Multi-Agent & Multi-Drive Scanning Best Practices

1. **Thread Budgeting (`-t <cores / agents>`)**:
   - Divide logical cores across concurrent agents (e.g. `-t 4` per agent when 4 subagents scan simultaneously on a 16-thread CPU) to avoid context-switch thrashing.
2. **Physical Disk Colocation Awareness**:
   - Concurrently scan partitions on *distinct physical disks*; scan partitions sharing the *same physical SSD* sequentially (`Get-Partition | Select DiskNumber, DriveLetter`).
3. **Direct I/O `$MFT` Option (`--direct-io`)**:
   - Pass `--admin --direct-io` to read raw NTFS `$MFT` via double-buffered async `OVERLAPPED` DMA with `FILE_FLAG_NO_BUFFERING`, keeping the Windows OS page cache untouched during large volume audits.
4. **Full Untruncated JSON, Embedded `aiGuidance` & Completeness Telemetry (`-j`)**:
   - Every `-j` / `dump` payload includes an embedded **`aiGuidance`** block (tailored to Windows or Android) reminding the AI agent of high-risk zones and mandatory safety rules, plus full untruncated **`telemetry`** (`version`, `scanMode`, `isAdmin`, `elapsedMs`, `filesCount`, `dirsCount`, `accessErrors`, `inaccessiblePaths`, `reparsePointsSkipped`, `reparsePoints`, `cloudPlaceholdersCount`, `cloudPlaceholdersLogicalBytes`, `ntfsMetadataBytes`, `hardLinksDeduped`, `backupPrivilege`, `wasCancelled`, plus Android `diskstatsCacheAgeSec`, `diskstatsStale`, `diskstatsExceedsLiveDf`, `crossPartitionDedupBytes`, `fromSnapshotCache`).
   - `analyze -j` and `audit -j` return **all** `candidates`, **all** `osManagedPaths` (including individual installed program folders inside `Program Files*`, `AppData\Local\Programs`, and `WindowsApps` alongside `hiberfil.sys`, `pagefile.sys`, `WinSxS`, `System Volume Information`, `Windows\Installer`, `Package Cache`), and **all** `topUnclassifiedDirs` (`>= 50 MB` PC / `>= 10 MB` Mobile) with `filesCount`, `dirsCount`, `modified`, and `topExtensions`.
   - Check `telemetry.inaccessiblePaths` when running `--non-admin`: if high-value system folders were denied, offer to re-run with `--admin`.
   - If `--admin` is declined at UAC or blocked by `--no-elevate`, `allocsight` exits with code `1` and emits structured JSON (`{"error": "...", "requiresAdmin": true, "uacCancelled": true}`) so agents can fall back cleanly to `--non-admin`.
5. **Targeted Device Selection**:
   - Never scan all mobile devices blindly when multiple phones are attached; target an exact index (`adb:0`, `mtp:0`) or explicit endpoint (`adb:192.168.x.x:5555`).
