---
name: allocsight-disk-cleanup
description: High-speed Windows disk space inspection and intelligent cleanup analysis using AllocSight CLI (allocsight.exe). Use when the user asks to check disk space, analyze what is occupying C:/D:/E:/F: drives, find caches/duplicate archives/large files, or generate a clickable Markdown cleanup report.
---

# AllocSight Disk Space & Cleanup Skill

Use `allocsight.exe` to perform sub-second, cluster-accurate disk space analysis on Windows and generate structured, clickable cleanup recommendations without modifying user files unless explicitly instructed.

## Core Commands

1. **Overview of all mounted drives**:
   ```powershell
   .\allocsight.exe drives
   ```
2. **Hierarchical allocation tree of a drive or directory**:
   ```powershell
   .\allocsight.exe tree C:\ -d 3 -m 300mb -n 20 -q
   ```
3. **Smart cleanup diagnostic (SAFE caches vs. REVIEW archives/artifacts)**:
   ```powershell
   .\allocsight.exe analyze D:\ -n 40 -q
   ```
4. **Generate a clickable Markdown report (`file:///` links)**:
   ```powershell
   .\allocsight.exe report D:\ -n 40 -o cleanup_report.md -q
   ```

## Best Practices for Automated Space Cleanup

1. **Read-Only Inspection First**: Never delete user files during inspection. Always present findings grouped by safety tier (`[SAFE] Caches & Temporary Data`, `[REVIEW] Redundant Archives / Duplicate Directories / Build Artifacts`, `[CAUTION] User Data`).
2. **Verify Ambiguous `temp` or `cache` Folders**: Before recommending whole-folder deletion of a user-created `temp` or `cache` folder, drill down (`.\allocsight.exe tree "<folder>" -d 3 -q`) to verify it does not contain source code, model weights, or active databases.
3. **Always Provide Clickable `file:///` Links**: Format every folder and file using percent-encoded `file:///` URIs (`%20` for spaces) so the user can jump directly to any location from the report.

## Multi-Agent & Multi-Drive Scanning Best Practices

When coordinating multiple autonomous agents or subagents to scan multiple partitions concurrently:

1. **Thread Budgeting (`-t <cores / agents>`)**:
   - By default, AllocSight auto-detects total logical CPU cores (e.g. 16 cores) and allocates worker threads accordingly.
   - If 4 subagents launch 4 AllocSight instances simultaneously without `-t`, $4 \times 16 = 64$ worker threads will fiercely contend for 16 CPU cores, causing extreme context switching and CPU cache thrashing.
   - **Recommendation**: Explicitly divide available CPU cores among concurrent agents. For example, on a 16-core system scanning 4 drives, specify `-t 4` for each agent: `.\allocsight.exe tree C:\ -t 4 -q`.

2. **Physical Disk Colocation Awareness**:
   - Multiple logical drive partitions often share the same underlying physical NVMe/SATA SSD (for example, two logical partitions sharing the same physical drive).
   - Running concurrent I/O scans on two partitions on the *same physical disk* saturates the NVMe controller and flash memory channels, destroying read-ahead caching and degrading throughput.
   - **Recommendation**: Concurrently scan partitions located on *distinct physical disks*, while scanning partitions on the same physical disk sequentially. Check disk topology beforehand via `Get-Partition | Select DiskNumber, DriveLetter`.

3. **Expect File Count & System Drive Asymmetry**:
   - Partition file counts vary by orders of magnitude (e.g., a lightweight data partition with 50k files finishes in sub-second time, while a heavily loaded partition with 1M+ files takes 10+ seconds). Do not mistake large file-count volume traversal for a stalled subagent.
   - The system drive (C:\) incurs additional latency from Windows Defender minifilter inspections (`WdFilter.sys`), OS background I/O, and ACL access checks on protected system directories.

4. **Always Use Structured JSON (`-j`) or Quiet Mode (`-q`) in Autonomous Pipelines**:
   - AllocSight automatically disables its interactive ANSI progress ticker when `stderr` is piped (non-TTY). Passing `-j` emits machine-readable JSON with `file:///` URIs, a `telemetry` summary (`filesCount`, `dirsCount`, `accessErrors`, `elapsedMs`, `hardLinksDeduped`, `wasCancelled`), and structured `{"error": "..."}` errors.
   - Note that `-d <N>` only limits `tree` display depth without truncating scan totals; use `--scan-depth <N>` only when intentionally pruning slow portable-device scans.

5. **Scanning Smartphones & Portable Devices (`--unlocaldisk`)**:
   - Smartphones connected via USB use MTP (Windows Portable Devices) and do not have drive letters.
   - To list connected portable devices:
     ```powershell
     .\allocsight.exe drives --unlocaldisk
     ```
   - To scan a mobile device, the `--unlocaldisk` flag is **strictly required**:
     ```powershell
     # Scan device 0 (entire internal storage)
     .\allocsight.exe tree "wpd:0" -d 2 -m 100mb -n 20 --unlocaldisk -q

     # Scan specific folder (e.g., Photos or Downloads)
     .\allocsight.exe tree "wpd:0\DCIM" -d 2 -n 20 --unlocaldisk -q

     # Smart cleanup diagnostic for APKs, large videos, downloads
     .\allocsight.exe analyze "wpd:0" -n 30 --unlocaldisk -q
     ```
   - **Never scan all devices blindly**: If multiple phones are connected, specify the exact target index (`wpd:0`) or model name (`wpd:Xiaomi`).

