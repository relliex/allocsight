---
name: allocsight-disk-cleanup
description: High-speed Windows PC (Non-Admin NT & Admin UAC NTFS $MFT) and Android mobile (ADB & No-ADB MTP) disk allocation analyzer and 3-tier AI space cleanup CLI (allocsight.exe). Use when checking disk space, auditing C:/D:/E:/F: drives or connected phones, finding caches/orphaned app leftovers/large files, or generating clickable Markdown/JSON cleanup reports while protecting personal data.
---

# AllocSight v1.2.0 Disk & Mobile Space Cleanup Skill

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
2. **Standard Non-Admin PC tree & cleanup diagnostic**:
   ```powershell
   .\allocsight.exe tree D:\ -d 3 -m 100mb -n 20 -j
   .\allocsight.exe analyze D:\ -n 40 -j
   ```
3. **Administrator / Raw NTFS `$MFT` full system-drive audit (auto-triggers UAC consent)**:
   ```powershell
   .\allocsight.exe analyze C:\ --admin -n 40 -j
   .\allocsight.exe tree C:\ --admin --hardlinks -d 2 -j
   ```
4. **Smartphone full audit (ADB USB/Wireless or No-ADB MTP)**:
   ```powershell
   # Unified entry (auto-picks ADB else MTP)
   .\allocsight.exe analyze "mobile:0" --unlocaldisk -n 30 -j

   # Explicit ADB (USB or wireless IP:PORT with auto-connect)
   .\allocsight.exe tree "adb:0" --unlocaldisk -d 2 -j
   .\allocsight.exe analyze "adb:192.168.x.x:5555" --unlocaldisk -n 30 -j
   .\allocsight.exe tree "adb:0/DCIM" --unlocaldisk -d 2 -j

   # Explicit No-ADB MTP (zero USB debugging)
   .\allocsight.exe analyze "mtp:0" --unlocaldisk -n 30 -j
   .\allocsight.exe tree "mtp:0\Download" --unlocaldisk -d 2 -j
   ```
5. **Generate a clickable Markdown report (`file:///` links + 3-tier tables)**:
   ```powershell
   .\allocsight.exe report D:\ -n 40 -o cleanup_report.md -q
   ```

## Best Practices for Autonomous AI Space Cleanup

1. **Respect the 3-Tier Classification (`[SAFE]` / `[REVIEW]` / `[PROTECTED]`)**:
   - **`[SAFE]`**: Deterministic caches, temp folders, recycle bins, gallery thumbnails, rotated debug logs, clearable Android app caches, and orphaned OBBs of uninstalled games.
   - **`[REVIEW]`**: Messenger media folders, `.apk`/`.exe`/`.msi` installers, extracted archives, build artifacts (`node_modules`, `.venv`, `target`), orphaned `Android/data` leftovers, and stale large files — always confirm with the user before deleting.
   - **`[PROTECTED]`**: Check `protectedPaths` in `analyze -j` (`DCIM\Camera`, `CallRecord`/`Recordings`, `Documents`, device backups). **NEVER recommend auto-deleting protected personal directories.**
2. **Check `visibilityNote` on No-ADB MTP Scans**:
   - No-ADB MTP can only read shared `/sdcard` storage. If `unaccountedPrivateBytes` in `analyze -j` is large, inform the user that the remaining space lives in OS-private Android `/data/data` and `/data/app` partitions and recommend enabling ADB (`adb:0`) for 100% visibility.
3. **Verify Ambiguous `temp` or `cache` Folders**:
   - Before recommending whole-folder deletion of a user-created `temp` or `cache` folder, drill down (`.\allocsight.exe tree "<folder>" -d 3 -q`) to confirm it contains no source code, weights, or databases.
4. **Always Provide Clickable `file:///` Links**:
   - Use the percent-encoded `fileUri` fields emitted by `-j` so users can open any folder directly.

## Multi-Agent & Multi-Drive Scanning Best Practices

1. **Thread Budgeting (`-t <cores / agents>`)**:
   - Divide logical cores across concurrent agents (e.g. `-t 4` per agent when 4 subagents scan simultaneously on a 16-thread CPU) to avoid context-switch thrashing.
2. **Physical Disk Colocation Awareness**:
   - Concurrently scan partitions on *distinct physical disks*; scan partitions sharing the *same physical SSD* sequentially (`Get-Partition | Select DiskNumber, DriveLetter`).
3. **Structured JSON & Telemetry (`-j`)**:
   - Every `-j` payload includes `telemetry` (`version`, `scanMode`, `isAdmin`, `elapsedMs`, `filesCount`, `dirsCount`, `accessErrors`, `hardLinksDeduped`, `backupPrivilege`, `wasCancelled`).
   - If `--admin` is declined at UAC or blocked by `--no-elevate`, `allocsight` exits with code `1` and emits structured JSON (`{"error": "...", "requiresAdmin": true, "uacCancelled": true}`) so agents can fall back cleanly to `--non-admin`.
4. **Targeted Device Selection**:
   - Never scan all mobile devices blindly when multiple phones are attached; target an exact index (`adb:0`, `mtp:0`) or explicit endpoint (`adb:192.168.x.x:5555`).
