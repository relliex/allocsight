// SPDX-License-Identifier: MIT
// AllocSight - High-Concurrency Disk Allocation & AI Space Cleanup Engine
// Copyright (c) 2026 AllocSight Contributors

#pragma once
#include "alloc_types.hpp"
#include "alloc_filter.hpp"
#include "alloc_wpd.hpp"
#include "alloc_adb.hpp"
#include <iostream>
#include <fstream>
#include <unordered_set>

namespace allocsight {

struct RenderOptions {
    int  maxDepth    = 2;
    int  topLimit    = 0; // 0 = unlimited (full untruncated output for AI decision-making)
    int64_t minBytes = 0;
    bool filesOnly   = false;
    bool dirsOnly    = false;
    bool useLogical  = false;
    bool jsonOutput  = false;
};

struct CleanupFinding {
    std::string category;
    std::string tier;          // "SAFE", "REVIEW", or "PROTECTED"
    std::string rationale;
    const FsNode* node = nullptr;
    std::string actionability = "direct_delete"; // "direct_delete", "force_stop_then_delete", "clear_cache", "in_app_or_pm_clear", "uninstall_candidate", "protected"
    std::string safetyHint;

    CleanupFinding() = default;
    CleanupFinding(std::string cat, std::string tr, std::string rat, const FsNode* nd,
                   std::string act = "direct_delete", std::string hint = "")
        : category(std::move(cat)), tier(std::move(tr)), rationale(std::move(rat)),
          node(nd), actionability(std::move(act)), safetyHint(std::move(hint)) {}
};

struct UnclassifiedDirInfo {
    const FsNode* node = nullptr;
    uint64_t filesCount = 0;
    uint64_t dirsCount  = 0;
    FILETIME latestModified{};
    std::vector<std::string> topExtensions;
};

struct DirRollup {
    uint64_t filesCount = 0;
    uint64_t dirsCount  = 0;
    FILETIME latestModified{};
};

class ReportEngine {
public:
    static bool isAndroidRootNode(const FsNode* root) {
        if (!root) return false;
        return wideStartsWithIgnoreCaseAscii(root->name, L"Android:") ||
               wideStartsWithIgnoreCaseAscii(root->name, L"/sdcard") ||
               wideStartsWithIgnoreCaseAscii(root->name, L"[Public User Storage") ||
               wideStartsWithIgnoreCaseAscii(root->name, L"[wpd:") ||
               wideStartsWithIgnoreCaseAscii(root->name, L"[mtp:");
    }

    static const char* diagTagToString(NodeDiagTag tag) noexcept {
        switch (tag) {
            case NodeDiagTag::AndroidAppCache:   return "android_app_cache";
            case NodeDiagTag::AndroidAppData:    return "android_app_data";
            case NodeDiagTag::AndroidLeftover:   return "android_leftover";
            case NodeDiagTag::AndroidOrphanApp:  return "android_orphan_app";
            case NodeDiagTag::AndroidOrphanObb:  return "android_orphan_obb";
            case NodeDiagTag::AndroidDormantApp: return "android_dormant_app";
            default:                             return "";
        }
    }

    // Embedded AI safety & decision prompt emitted directly inside JSON output so any AI agent
    // (even without reading SKILL.md first) immediately knows high-risk zones and safe protocols.
    static void emitAiGuidanceJson(bool isAndroid, std::ostream& out, int indent = 2) {
        std::string pad(indent, ' ');
        out << ",\n" << pad << "\"aiGuidance\": {\n"
            << pad << "  \"role\": \"AllocSight outputs complete, untruncated scan data. The AI agent decides what to recommend and MUST obtain explicit user confirmation before any destructive or high-risk cleanup.\",\n"
            << pad << "  \"platform\": \"" << (isAndroid ? "android" : "windows") << "\",\n"
            << pad << "  \"highRiskDoNotManualDelete\": [\n";
        if (isAndroid) {
            out << pad << "    \"DCIM/Camera, CallRecord/Recordings, Documents, and device backups (HuaweiBackup/MiBackup/etc.): irreplaceable personal user data.\",\n"
                << pad << "    \"Private /data/data/<pkg> (non-root): DO NOT run 'adb shell pm clear <pkg>' without explicit user consent — it logs out the user and permanently wipes chat history, local DBs, and drafts. Use the app's built-in storage cleaner instead.\",\n"
                << pad << "    \"[system] pre-installed packages in /data/app: cannot be uninstalled without root; only [3rd-party] packages are valid 'adb uninstall' candidates.\",\n"
                << pad << "    \"Gallery recycle bins (recycle/.File_Recycle/.Trash) & theme caches (Themes/.cache containing .hwt/.mtz): confirm with the user before deleting.\",\n"
                << pad << "    \"Messenger media caches (chatpic/shortvideo/MicroMsg/QQ): expired server media cannot be re-downloaded once deleted.\"\n";
        } else {
            out << pad << "    \"Windows\\\\WinSxS: NEVER delete manually — reclaim safely via elevated 'dism /Online /Cleanup-Image /StartComponentCleanup'.\",\n"
                << pad << "    \"Windows\\\\Installer, ProgramData\\\\Package Cache, AppData\\\\Local\\\\Package Cache, and *\\\\InstallerCache: NEVER delete manually — required by MSI/WiX to repair or uninstall software.\",\n"
                << pad << "    \"Windows\\\\System32, SysWOW64, servicing, Boot, Recovery: core OS & recovery stores — DO NOT delete.\",\n"
                << pad << "    \"System Volume Information: Windows VSS Shadow Copies / Restore Points — manage only via 'vssadmin list shadowstorage' or System Protection UI.\",\n"
                << pad << "    \"hiberfil.sys / pagefile.sys / swapfile.sys: kernel-managed files — adjust only via 'powercfg /h off' or Windows Virtual Memory settings.\",\n"
                << pad << "    \"Program Files*, AppData\\\\Local\\\\Programs, WindowsApps, IDE extensions, and bundled app node_modules: uninstall via Windows Settings, winget, or Remove-AppxPackage instead of deleting folders directly.\"\n";
        }
        out << pad << "  ],\n"
            << pad << "  \"safetyRules\": [\n";
        if (isAndroid) {
            out << pad << "    \"SQLite thumbnail DBs (thumbdb / .thumbnails / *.db-wal / *.db-shm): ALWAYS run 'adb shell am force-stop <gallery_pkg>' BEFORE deleting to avoid lock corruption or instant regeneration.\",\n"
                << pad << "    \"If diskstatsStale or diskstatsExceedsLiveDf is true, /data per-app totals lag recent cleanups while /sdcard sizes are live — verify current app cache size in Settings before re-clearing.\",\n"
                << pad << "    \"Consecutive ADB/MTP scans reuse a 180s cache (auto-invalidated on >4 MB free-space shift); pass --no-cache immediately after deleting files to verify exact freed space.\",\n"
                << pad << "    \"On No-ADB MTP scans, private /data partitions are OS-hidden; check unaccountedPrivateBytes and suggest ADB mode ('adb:0') for full per-app visibility.\"\n";
        } else {
            out << pad << "    \"Windows Delivery Optimization cache (DeliveryOptimization\\\\Cache): stop service ('net stop DoSvc') or use Windows Storage Sense before deleting locked files.\",\n"
                << pad << "    \"$Recycle.Bin under Administrator mode may hold multiple user SID subfolders; PowerShell Clear-RecycleBin only empties the current user's SID.\",\n"
                << pad << "    \"Files flagged 'cloud_placeholder' (OneDrive/iCloud unpinned stubs) occupy 0 local disk clusters — deleting them frees 0 local space and may delete cloud files.\",\n"
                << pad << "    \"Inspect telemetry.inaccessiblePaths on Non-Admin scans: if large system directories were access-denied, recommend re-running with '--admin' (NTFS $MFT) for 100% visibility.\",\n"
                << pad << "    \"Always inspect unclassified directories and ambiguous temp/cache folders before suggesting deletion, and present clickable fileUri links with clear risk tiers.\"\n";
        }
        out << pad << "  ]\n"
            << pad << "}";
    }

    static void emitAiGuidanceText(bool isAndroid, std::ostream& out) {
        out << "\n--- AI Agent Risk & Cleanup Safety Guidance ---\n";
        out << " * Role: Full untruncated scan provided for AI reasoning; confirm with user before destructive deletion.\n";
        if (isAndroid) {
            out << " * DO NOT auto-delete: DCIM/Camera, CallRecord/Recordings, Documents, device backups, or [system] packages.\n";
            out << " * Non-root /data/data: NEVER run 'pm clear' without explicit consent (logs out & wipes chats/drafts).\n";
            out << " * SQLite thumbnails (thumbdb/.thumbnails): ALWAYS 'adb shell am force-stop <gallery_pkg>' before deleting.\n";
            out << " * Post-cleanup verification: pass '--no-cache' to force a fresh live scan.\n";
        } else {
            out << " * DO NOT manually delete: Windows\\WinSxS (use dism), Windows\\Installer, Package Cache, InstallerCache, System32, Recovery, System Volume Information (use vssadmin), hiberfil.sys (use powercfg /h off), or Program Files* (uninstall via Settings/winget).\n";
            out << " * DeliveryOptimization\\Cache: run 'net stop DoSvc' first; $Recycle.Bin: check multiple SID subfolders in Admin mode.\n";
            out << " * Cloud placeholders ('cloud_placeholder' flag): occupy 0 local disk space.\n";
        }
    }

    static std::vector<const char*> collectNodeFlags(const FsNode* n) {
        std::vector<const char*> flags;
        if (!n) return flags;
        if (n->winAttrs & FILE_ATTRIBUTE_HIDDEN)     flags.push_back("hidden");
        if (n->winAttrs & FILE_ATTRIBUTE_SYSTEM)     flags.push_back("system");
        if (n->winAttrs & FILE_ATTRIBUTE_COMPRESSED) flags.push_back("compressed");
        if (n->winAttrs & FILE_ATTRIBUTE_SPARSE_FILE) flags.push_back("sparse");
        if (n->winAttrs & (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN)) {
            flags.push_back("cloud_placeholder");
        }
        if (n->isAltStream) flags.push_back("alt_stream");
        if (n->isHardLink)  flags.push_back("hardlink");
        return flags;
    }

    static void emitFlagsJsonField(const FsNode* n, std::ostream& out) {
        auto flags = collectNodeFlags(n);
        if (flags.empty()) return;
        out << ", \"flags\": [";
        for (size_t i = 0; i < flags.size(); ++i) {
            if (i > 0) out << ", ";
            out << "\"" << flags[i] << "\"";
        }
        out << "]";
    }

    static DirRollup computeDirRollupMap(
        const FsNode* node,
        int curDepth,
        int maxRecordDepth,
        std::unordered_map<const FsNode*, DirRollup>& outMap)
    {
        DirRollup r{};
        if (!node) return r;
        r.latestModified = node->modifiedAt;
        uint64_t bestTicks = fileTimeToTicks(r.latestModified);
        for (const auto& c : node->children) {
            if (c->isFile()) {
                ++r.filesCount;
                uint64_t ct = fileTimeToTicks(c->modifiedAt);
                if (ct > bestTicks) {
                    bestTicks = ct;
                    r.latestModified = c->modifiedAt;
                }
            } else if (c->isContainer()) {
                ++r.dirsCount;
                DirRollup sub = computeDirRollupMap(c, curDepth + 1, maxRecordDepth, outMap);
                r.filesCount += sub.filesCount;
                r.dirsCount  += sub.dirsCount;
                uint64_t st = fileTimeToTicks(sub.latestModified);
                if (st > bestTicks) {
                    bestTicks = st;
                    r.latestModified = sub.latestModified;
                }
            }
        }
        if (maxRecordDepth < 0 || curDepth <= maxRecordDepth) {
            outMap.emplace(node, r);
        }
        return r;
    }

    static DirRollup computeSingleSubtreeRollup(const FsNode* node) {
        DirRollup r{};
        if (!node) return r;
        r.latestModified = node->modifiedAt;
        uint64_t bestTicks = fileTimeToTicks(r.latestModified);
        auto walk = [&](auto& self, const FsNode* cur) -> void {
            for (const auto& c : cur->children) {
                if (c->isFile()) {
                    ++r.filesCount;
                    uint64_t ct = fileTimeToTicks(c->modifiedAt);
                    if (ct > bestTicks) {
                        bestTicks = ct;
                        r.latestModified = c->modifiedAt;
                    }
                } else if (c->isContainer()) {
                    ++r.dirsCount;
                    uint64_t dt = fileTimeToTicks(c->modifiedAt);
                    if (dt > bestTicks) {
                        bestTicks = dt;
                        r.latestModified = c->modifiedAt;
                    }
                    self(self, c);
                }
            }
        };
        walk(walk, node);
        return r;
    }

    static int64_t metricBytes(const FsNode* n, bool logical) {
        return logical ? n->logicalBytes : n->allocatedBytes;
    }

    static std::string progressBar(double pct, int width = 12) {
        int filled = static_cast<int>(std::round((pct / 100.0) * width));
        if (filled < 0) filled = 0;
        if (filled > width) filled = width;
        return std::string(filled, '#') + std::string(width - filled, '.');
    }

    // 0. Enumerate all logical drives on the system (and portable devices if includeUnlocal is true)
    static void renderDrives(bool jsonMode, std::ostream& out = std::cout, bool includeUnlocal = false) {
        wchar_t buf[512]{};
        DWORD len = GetLogicalDriveStringsW(511, buf);
        struct DriveRow {
            std::string root;
            std::string fs;
            int64_t total = 0;
            int64_t used  = 0;
            int64_t free  = 0;
            int64_t cluster = 0;
        };
        std::vector<DriveRow> rows;
        for (const wchar_t* p = buf; *p != L'\0' && (p - buf) < static_cast<ptrdiff_t>(len); p += wcslen(p) + 1) {
            UINT dtype = GetDriveTypeW(p);
            if (dtype != DRIVE_FIXED && dtype != DRIVE_REMOVABLE && dtype != DRIVE_RAMDISK) continue;
            VolumeMetrics vm(p);
            if (vm.totalCapacity <= 0) continue;
            rows.push_back(DriveRow{
                wideToUtf8(p),
                vm.fileSystemName.empty() ? "UNKNOWN" : vm.fileSystemName,
                vm.totalCapacity,
                vm.totalCapacity - vm.freeBytes,
                vm.freeBytes,
                vm.clusterBytes
            });
        }

        std::vector<WpdDeviceInfo> wpdDevices;
        std::vector<AdbDeviceInfo> adbDevices;
        if (includeUnlocal) {
            std::thread tWpd([&]() { wpdDevices = WpdManager::enumerateDevices(true); });
            std::thread tAdb([&]() { adbDevices = AdbManager::enumerateDevices(true); });
            tWpd.join();
            tAdb.join();
        }

        bool elevated = isProcessElevated();
        if (jsonMode) {
            out << "{\n  \"isAdmin\": " << (elevated ? "true" : "false") << ",\n  \"drives\": [\n";
            for (size_t i = 0; i < rows.size(); ++i) {
                const auto& r = rows[i];
                double pct = (r.total > 0) ? (static_cast<double>(r.used) * 100.0 / static_cast<double>(r.total)) : 0.0;
                out << "    {\"drive\": \"" << escapeJson(r.root) << "\", \"fileSystem\": \"" << escapeJson(r.fs)
                    << "\", \"totalBytes\": " << r.total << ", \"totalFormatted\": \"" << humanBytes(r.total)
                    << "\", \"usedBytes\": " << r.used << ", \"usedFormatted\": \"" << humanBytes(r.used)
                    << "\", \"freeBytes\": " << r.free << ", \"freeFormatted\": \"" << humanBytes(r.free)
                    << "\", \"usedPercent\": " << std::fixed << std::setprecision(1) << pct
                    << ", \"clusterBytes\": " << r.cluster << "}"
                    << (i + 1 < rows.size() ? "," : "") << "\n";
            }
            if (includeUnlocal) {
                out << "  ],\n";
                WpdManager::renderWpdDrivesJson(out, &wpdDevices);
                out << ",\n";
                AdbManager::renderAdbDrivesJson(out, &adbDevices);
                out << "}\n";
            } else {
                out << "  ]\n}\n";
            }
            return;
        }

        out << "================================================================================\n";
        out << " AllocSight - Logical Volumes Overview ("
            << (elevated ? "Administrator / NTFS MFT Ready" : "Standard Non-Admin Mode") << ")\n";
        out << "================================================================================\n";
        out << "Drive   FS       Total Cap     Allocated     Free Space    Usage\n";
        out << "------  -------  ------------  ------------  ------------  ---------------------\n";
        for (const auto& r : rows) {
            double pct = (r.total > 0) ? (static_cast<double>(r.used) * 100.0 / static_cast<double>(r.total)) : 0.0;
            char line[160];
            std::snprintf(line, sizeof(line), "%-6s  %-7s  %12s  %12s  %12s  [%s] %5.1f%%\n",
                r.root.c_str(),
                r.fs.c_str(),
                humanBytes(r.total).c_str(),
                humanBytes(r.used).c_str(),
                humanBytes(r.free).c_str(),
                progressBar(pct, 12).c_str(),
                pct
            );
            out << line;
        }

        if (includeUnlocal) {
            WpdManager::renderWpdDrivesText(out, &wpdDevices);
            AdbManager::renderAdbDrivesText(out, &adbDevices);
        }
    }

    static void emitTelemetryJson(const ScanSummary* summary, std::ostream& out, int indent = 2) {
        if (!summary) return;
        std::string pad(indent, ' ');
        out << ",\n" << pad << "\"telemetry\": {\n"
            << pad << "  \"version\": \"1.2.1\",\n"
            << pad << "  \"scanMode\": \"" << escapeJson(summary->scanMode) << "\",\n"
            << pad << "  \"isAdmin\": " << (summary->isAdmin ? "true" : "false") << ",\n"
            << pad << "  \"elapsedMs\": " << std::fixed << std::setprecision(2) << summary->elapsedMs << ",\n"
            << pad << "  \"filesCount\": " << summary->filesCount << ",\n"
            << pad << "  \"dirsCount\": " << summary->dirsCount << ",\n"
            << pad << "  \"altStreamsCount\": " << summary->altStreamsCount << ",\n"
            << pad << "  \"hardLinksDeduped\": " << summary->hardLinksDeduped << ",\n"
            << pad << "  \"hardLinksBytesSaved\": " << summary->hardLinksBytesSaved << ",\n"
            << pad << "  \"accessErrors\": " << summary->accessErrors << ",\n"
            << pad << "  \"threadsUsed\": " << summary->threadsUsed << ",\n"
            << pad << "  \"backupPrivilege\": " << (summary->backupPrivilege ? "true" : "false") << ",\n";
        if (summary->diskstatsCacheAgeSec >= 0) {
            out << pad << "  \"diskstatsCacheAgeSec\": " << summary->diskstatsCacheAgeSec << ",\n";
        }
        if (summary->diskstatsCacheAgeSec >= 0 || summary->diskstatsStale) {
            out << pad << "  \"diskstatsStale\": " << (summary->diskstatsStale ? "true" : "false") << ",\n";
        }
        if (summary->diskstatsExceedsLiveDf) {
            out << pad << "  \"diskstatsExceedsLiveDf\": true,\n"
                << pad << "  \"diskstatsOverflowBytes\": " << summary->diskstatsOverflowBytes << ",\n";
        }
        if (summary->crossPartitionDedupBytes > 0) {
            out << pad << "  \"crossPartitionDedupBytes\": " << summary->crossPartitionDedupBytes << ",\n";
        }
        if (summary->fromSnapshotCache) {
            out << pad << "  \"fromSnapshotCache\": true,\n"
                << pad << "  \"snapshotCacheAgeSec\": " << summary->snapshotCacheAgeSec << ",\n";
        }
        if (summary->reparsePointsSkipped > 0) {
            out << pad << "  \"reparsePointsSkipped\": " << summary->reparsePointsSkipped << ",\n";
        }
        if (summary->cloudPlaceholdersCount > 0) {
            out << pad << "  \"cloudPlaceholdersCount\": " << summary->cloudPlaceholdersCount << ",\n"
                << pad << "  \"cloudPlaceholdersLogicalBytes\": " << summary->cloudPlaceholdersLogicalBytes << ",\n";
        }
        if (summary->ntfsMetadataBytes > 0) {
            out << pad << "  \"ntfsMetadataBytes\": " << summary->ntfsMetadataBytes << ",\n";
        }
        if (!summary->inaccessiblePaths.empty()) {
            out << pad << "  \"inaccessiblePaths\": [";
            for (size_t i = 0; i < summary->inaccessiblePaths.size(); ++i) {
                if (i > 0) out << ", ";
                out << "\"" << escapeJson(summary->inaccessiblePaths[i]) << "\"";
            }
            out << "],\n";
        }
        if (!summary->reparsePoints.empty()) {
            out << pad << "  \"reparsePoints\": [";
            for (size_t i = 0; i < summary->reparsePoints.size(); ++i) {
                if (i > 0) out << ", ";
                out << "\"" << escapeJson(summary->reparsePoints[i]) << "\"";
            }
            out << "],\n";
        }
        out << pad << "  \"wasCancelled\": " << (summary->wasCancelled ? "true" : "false") << "\n"
            << pad << "}";
    }

    // 1. Hierarchical proportional tree view
    static void renderTree(const FsNode* root, const RenderOptions& opts, std::ostream& out = std::cout, const ScanSummary* summary = nullptr) {
        if (!root) return;
        int64_t rootTotal = metricBytes(root, opts.useLogical);
        if (opts.jsonOutput) {
            std::unordered_map<const FsNode*, DirRollup> rollupMap;
            computeDirRollupMap(root, 0, opts.maxDepth, rollupMap);
            out << "{\n";
            emitNodeJson(root, 0, opts, rootTotal, 2, out, root->fullPath(), &rollupMap);
            emitAiGuidanceJson(isAndroidRootNode(root), out, 2);
            emitTelemetryJson(summary, out, 2);
            out << "\n}\n";
            return;
        }

        uint64_t totalFiles = 0, totalDirs = 0;
        root->countSubtree(totalFiles, totalDirs);

        out << "================================================================================\n";
        out << " AllocSight - Hierarchical Allocation Tree\n";
        out << " Root      : " << wideToUtf8(root->fullPath()) << "\n";
        out << " Allocated : " << humanBytes(root->allocatedBytes)
            << " (Logical: " << humanBytes(root->logicalBytes) << ")\n";
        if (root->isVolume() && root->volumeTotalBytes > 0) {
            out << " Volume Cap: " << humanBytes(root->volumeTotalBytes)
                << " | Free: " << humanBytes(root->volumeFreeBytes)
                << " | System/Unaccounted: " << humanBytes(root->unaccountedSystemBytes()) << "\n";
        }
        out << " Elements  : " << totalDirs << " directories, " << totalFiles << " files\n";
        out << "================================================================================\n";

        emitTreeLevel(root, "", 1, opts, rootTotal, out);
    }

    // 2. Top-N largest files / directories (online min-heap + per-subtree hardlink-aware pruning)
    static void renderTop(const FsNode* root, const RenderOptions& opts, std::ostream& out = std::cout, const ScanSummary* summary = nullptr) {
        if (!root) return;
        const bool hasHardLinks = (summary != nullptr && summary->hardLinksDeduped > 0);
        const bool hlFlagReliable = (!hasHardLinks || root->hasHardLinkInSubtree != 0);
        const bool useLog = opts.useLogical;
        const size_t kLimit = (opts.topLimit > 0) ? static_cast<size_t>(opts.topLimit) : 0;

        std::vector<const FsNode*> items;
        if (kLimit > 0) {
            items.reserve(kLimit + 1);
            auto minHeapCmp = [useLog](const FsNode* a, const FsNode* b) {
                return metricBytes(a, useLog) > metricBytes(b, useLog);
            };
            int64_t threshold = opts.minBytes;

            auto visit = [&](auto& self, const FsNode* node, bool isRoot) -> void {
                if (!isRoot) {
                    bool eligible = (opts.filesOnly && node->isFile()) ||
                                    (opts.dirsOnly && node->isDirectory()) ||
                                    (!opts.filesOnly && !opts.dirsOnly);
                    if (eligible) {
                        int64_t sz = metricBytes(node, useLog);
                        if (items.size() < kLimit) {
                            if (sz >= opts.minBytes) {
                                items.push_back(node);
                                std::push_heap(items.begin(), items.end(), minHeapCmp);
                                if (items.size() == kLimit) {
                                    threshold = (std::max)(opts.minBytes, metricBytes(items.front(), useLog));
                                }
                            }
                        } else if (sz > threshold) {
                            std::pop_heap(items.begin(), items.end(), minHeapCmp);
                            items.back() = node;
                            std::push_heap(items.begin(), items.end(), minHeapCmp);
                            threshold = (std::max)(opts.minBytes, metricBytes(items.front(), useLog));
                        }
                    }
                }

                for (const auto& c : node->children) {
                    if (c->isContainer()) {
                        bool canPruneChild = useLog || !hasHardLinks || (hlFlagReliable && !c->hasHardLinkInSubtree);
                        if (canPruneChild) {
                            int64_t csz = metricBytes(c, useLog);
                            if (items.size() >= kLimit ? (csz <= threshold) : (csz < opts.minBytes)) {
                                continue;
                            }
                        }
                        self(self, c, false);
                    } else if (!opts.dirsOnly) {
                        int64_t sz = metricBytes(c, useLog);
                        if (items.size() < kLimit) {
                            if (sz >= opts.minBytes) {
                                items.push_back(c);
                                std::push_heap(items.begin(), items.end(), minHeapCmp);
                                if (items.size() == kLimit) {
                                    threshold = (std::max)(opts.minBytes, metricBytes(items.front(), useLog));
                                }
                            }
                        } else if (sz > threshold) {
                            std::pop_heap(items.begin(), items.end(), minHeapCmp);
                            items.back() = c;
                            std::push_heap(items.begin(), items.end(), minHeapCmp);
                            threshold = (std::max)(opts.minBytes, metricBytes(items.front(), useLog));
                        }
                    }
                }
            };
            visit(visit, root, true);
        } else {
            gatherNodes(root, items, opts.filesOnly, opts.dirsOnly, true, opts.minBytes, useLog, hasHardLinks, hlFlagReliable);
        }

        std::sort(items.begin(), items.end(), [useLog](const FsNode* a, const FsNode* b) {
            return metricBytes(a, useLog) > metricBytes(b, useLog);
        });

        int64_t rootTotal = (std::max<int64_t>)(1, metricBytes(root, opts.useLogical));
        if (opts.jsonOutput) {
            out << "{\n  \"root\": \"" << escapeJson(wideToUtf8(root->fullPath())) << "\",\n"
                << "  \"totalAllocatedBytes\": " << root->allocatedBytes << ",\n"
                << "  \"totalLogicalBytes\": " << root->logicalBytes << ",\n"
                << "  \"items\": [\n";
            for (size_t i = 0; i < items.size(); ++i) {
                const auto* n = items[i];
                double pct = static_cast<double>(metricBytes(n, opts.useLogical)) * 100.0 / static_cast<double>(rootTotal);
                std::wstring fullP = n->fullPath();
                out << "    {\"rank\": " << (i + 1)
                    << ", \"type\": \"" << (n->isHardLink ? "hardlink" : (n->isFile() ? "file" : "directory")) << "\""
                    << ", \"allocatedBytes\": " << n->allocatedBytes
                    << ", \"logicalBytes\": " << n->logicalBytes
                    << ", \"allocatedFormatted\": \"" << humanBytes(n->allocatedBytes) << "\""
                    << ", \"percent\": " << std::fixed << std::setprecision(2) << pct
                    << ", \"created\": \"" << formatDateYMD(n->createdAt) << "\""
                    << ", \"modified\": \"" << formatDateYMD(n->modifiedAt) << "\""
                    << ", \"accessed\": \"" << formatDateYMD(n->accessedAt) << "\"";
                if (n->isContainer()) {
                    DirRollup r = computeSingleSubtreeRollup(n);
                    out << ", \"filesCount\": " << r.filesCount
                        << ", \"dirsCount\": " << r.dirsCount;
                }
                emitFlagsJsonField(n, out);
                out << ", \"path\": \"" << escapeJson(wideToUtf8(fullP)) << "\""
                    << ", \"fileUri\": \"" << escapeJson(pathToFileUri(fullP)) << "\"}"
                    << (i + 1 < items.size() ? "," : "") << "\n";
            }
            out << "  ]";
            emitAiGuidanceJson(isAndroidRootNode(root), out, 2);
            emitTelemetryJson(summary, out, 2);
            out << "\n}\n";
            return;
        }

        out << "Rank  Type     Allocated    Pct      Modified     Path\n";
        out << "----  -------  -----------  -------  -----------  ----------------------------------------\n";
        for (size_t i = 0; i < items.size(); ++i) {
            const auto* n = items[i];
            int64_t sz = metricBytes(n, opts.useLogical);
            double pct = static_cast<double>(sz) * 100.0 / static_cast<double>(rootTotal);
            char line[128];
            const char* typeTag = n->isHardLink ? "[HLINK]" : (n->isFile() ? "[FILE]" : "[DIR]");
            std::snprintf(line, sizeof(line), "%4zu  %-7s  %11s  %6.2f%%  %-11s  ",
                i + 1,
                typeTag,
                humanBytes(sz).c_str(),
                pct,
                formatDateYMD(n->modifiedAt).c_str()
            );
            out << line << wideToUtf8(n->fullPath()) << "\n";
        }
    }

    // 3. Breakdown by File Categories & Extensions (O(1) stack-buffered ASCII fast path)
    static void renderCategories(const FsNode* root, const QueryFilter& filter, const RenderOptions& opts, std::ostream& out = std::cout, const ScanSummary* summary = nullptr) {
        if (!root) return;
        struct StatBucket {
            uint64_t count = 0;
            int64_t allocatedBytes = 0;
            int64_t logicalBytes = 0;
        };
        const size_t nCats = filter.categoryCount();
        std::vector<StatBucket> catBuckets(nCats + 1);
        FlatStringMap<StatBucket> extMap;

        auto traverse = [&](auto& self, const FsNode* n) -> void {
            if (n->isFile()) {
                std::wstring_view fname = n->name;
                auto dot = fname.find_last_of(L'.');
                size_t catIdx = nCats;
                StatBucket* eb = nullptr;

                if (dot != std::wstring_view::npos && dot + 1 < fname.size()) {
                    std::wstring_view extW = fname.substr(dot + 1);
                    if (extW.size() <= 56) {
                        char buf[64];
                        buf[0] = '.';
                        bool allAscii = true;
                        for (size_t i = 0; i < extW.size(); ++i) {
                            wchar_t wc = extW[i];
                            if (wc > 127) { allAscii = false; break; }
                            buf[i + 1] = (wc >= L'A' && wc <= L'Z')
                                ? static_cast<char>(wc - L'A' + L'a')
                                : static_cast<char>(wc);
                        }
                        if (allAscii) {
                            catIdx = filter.classifyLowerExt(std::string_view(buf + 1, extW.size()));
                            eb = &extMap.getOrInsert(std::string_view(buf, extW.size() + 1));
                        }
                    }
                    if (!eb) {
                        std::string lowerExt = asciiLower(wideToUtf8(extW));
                        catIdx = filter.classifyLowerExt(lowerExt);
                        std::string dotExt;
                        dotExt.reserve(lowerExt.size() + 1);
                        dotExt.push_back('.');
                        dotExt.append(lowerExt);
                        eb = &extMap.getOrInsert(dotExt);
                    }
                } else {
                    eb = &extMap.getOrInsert("(no ext)");
                }

                auto& cb = catBuckets[catIdx];
                cb.count++;
                cb.allocatedBytes += n->allocatedBytes;
                cb.logicalBytes += n->logicalBytes;

                eb->count++;
                eb->allocatedBytes += n->allocatedBytes;
                eb->logicalBytes += n->logicalBytes;
                return;
            }
            for (const auto& c : n->children) self(self, c);
        };
        traverse(traverse, root);

        std::vector<std::pair<std::string, StatBucket>> sortedCats;
        sortedCats.reserve(nCats + 1);
        for (size_t i = 0; i <= nCats; ++i) {
            if (catBuckets[i].count > 0) {
                sortedCats.emplace_back(filter.categoryName(i), catBuckets[i]);
            }
        }
        std::sort(sortedCats.begin(), sortedCats.end(), [](const auto& a, const auto& b) {
            return a.second.allocatedBytes > b.second.allocatedBytes;
        });

        std::vector<std::pair<std::string, StatBucket>> sortedExts;
        sortedExts.reserve(extMap.size());
        for (const auto& slot : extMap.slots()) {
            if (slot.occupied) {
                sortedExts.emplace_back(slot.key, slot.value);
            }
        }
        auto extCmp = [](const auto& a, const auto& b) {
            return a.second.allocatedBytes > b.second.allocatedBytes;
        };
        if (opts.topLimit > 0 && static_cast<int>(sortedExts.size()) > opts.topLimit) {
            std::partial_sort(sortedExts.begin(), sortedExts.begin() + opts.topLimit, sortedExts.end(), extCmp);
            sortedExts.resize(opts.topLimit);
        } else {
            std::sort(sortedExts.begin(), sortedExts.end(), extCmp);
        }

        int64_t totalAlloc = (std::max<int64_t>)(1, root->allocatedBytes);
        if (opts.jsonOutput) {
            out << "{\n  \"categories\": [\n";
            for (size_t i = 0; i < sortedCats.size(); ++i) {
                const auto& [name, b] = sortedCats[i];
                double pct = static_cast<double>(b.allocatedBytes) * 100.0 / static_cast<double>(totalAlloc);
                out << "    {\"category\": \"" << escapeJson(name) << "\", \"files\": " << b.count
                    << ", \"allocatedBytes\": " << b.allocatedBytes << ", \"allocatedFormatted\": \"" << humanBytes(b.allocatedBytes)
                    << "\", \"percent\": " << std::fixed << std::setprecision(2) << pct << "}"
                    << (i + 1 < sortedCats.size() ? "," : "") << "\n";
            }
            out << "  ],\n  \"topExtensions\": [\n";
            for (size_t i = 0; i < sortedExts.size(); ++i) {
                const auto& [ext, b] = sortedExts[i];
                double pct = static_cast<double>(b.allocatedBytes) * 100.0 / static_cast<double>(totalAlloc);
                out << "    {\"ext\": \"" << escapeJson(ext) << "\", \"files\": " << b.count
                    << ", \"allocatedBytes\": " << b.allocatedBytes << ", \"allocatedFormatted\": \"" << humanBytes(b.allocatedBytes)
                    << "\", \"percent\": " << std::fixed << std::setprecision(2) << pct << "}"
                    << (i + 1 < sortedExts.size() ? "," : "") << "\n";
            }
            out << "  ]";
            emitTelemetryJson(summary, out, 2);
            out << "\n}\n";
            return;
        }

        out << "=== AllocSight File Categories ===\n";
        for (const auto& [name, b] : sortedCats) {
            double pct = static_cast<double>(b.allocatedBytes) * 100.0 / static_cast<double>(totalAlloc);
            char buf[128];
            std::snprintf(buf, sizeof(buf), "  %-26s  %11s  (%6.2f%%)  [%llu files]\n",
                name.c_str(), humanBytes(b.allocatedBytes).c_str(), pct, static_cast<unsigned long long>(b.count));
            out << buf;
        }
        out << "\n=== Top Extensions by Disk Allocation ===\n";
        for (const auto& [ext, b] : sortedExts) {
            double pct = static_cast<double>(b.allocatedBytes) * 100.0 / static_cast<double>(totalAlloc);
            char buf[128];
            std::snprintf(buf, sizeof(buf), "  %-16s  %11s  (%6.2f%%)  [%llu files]\n",
                ext.c_str(), humanBytes(b.allocatedBytes).c_str(), pct, static_cast<unsigned long long>(b.count));
            out << buf;
        }
    }

    // Collect cleanup diagnostic candidates across the tree (zero-alloc wstring_view rules + per-subtree pruning)
    // Optionally collects vital user-content [PROTECTED] paths and read-only [OS_MANAGED] accounting so AI agents
    // get full-disk visibility without ever deleting critical OS or personal files.
    static std::vector<CleanupFinding> collectDiagnosticCandidates(
        const FsNode* root,
        bool hasHardLinks = false,
        std::vector<CleanupFinding>* outProtected = nullptr,
        bool diskstatsExceedsLiveDf = false,
        std::vector<CleanupFinding>* outOsManaged = nullptr)
    {
        std::vector<CleanupFinding> findings;
        if (!root) return findings;

        FILETIME nowFt = nowFileTime();
        uint64_t nowTicks = fileTimeToTicks(nowFt);
        constexpr uint64_t kDayTicks = 86400ULL * 10000000ULL;
        constexpr int64_t kMinDiagBytes = 10LL * 1024 * 1024;
        const bool isAndroidRoot = wideStartsWithIgnoreCaseAscii(root->name, L"Android:") ||
                                   wideStartsWithIgnoreCaseAscii(root->name, L"/sdcard") ||
                                   wideStartsWithIgnoreCaseAscii(root->name, L"[Public User Storage") ||
                                   wideStartsWithIgnoreCaseAscii(root->name, L"[wpd:") ||
                                   wideStartsWithIgnoreCaseAscii(root->name, L"[mtp:");
        const bool hlFlagReliable = (!hasHardLinks || root->hasHardLinkInSubtree != 0);
        const int64_t kCacheDirThreshold = isAndroidRoot ? (2LL * 1024 * 1024) : kMinDiagBytes;
        const int64_t kJunkFileThreshold = isAndroidRoot ? (1LL * 1024 * 1024) : kMinDiagBytes;
        const int64_t kStaleFileThreshold = isAndroidRoot ? (50LL * 1024 * 1024) : (250LL * 1024 * 1024);

        auto isProtectedPersonalDir = [&](const FsNode* n) -> const char* {
            if (!isAndroidRoot || !n->isDirectory()) return nullptr;
            std::wstring_view w = n->name;
            if (wideEqualsIgnoreCaseAscii(w, L"camera") && n->parent && wideEqualsIgnoreCaseAscii(n->parent->name, L"dcim")) {
                return "Original camera photos and videos (DO NOT auto-delete)";
            }
            if (wideEqualsIgnoreCaseAscii(w, L"callrecord") || wideEqualsIgnoreCaseAscii(w, L"recordings") ||
                wideEqualsIgnoreCaseAscii(w, L"recorder")) {
                return "Personal voice and call recordings (DO NOT auto-delete)";
            }
            if (wideEqualsIgnoreCaseAscii(w, L"documents")) {
                return "Personal documents folder (DO NOT auto-delete)";
            }
            if (wideEqualsIgnoreCaseAscii(w, L"huaweibackup") || wideEqualsIgnoreCaseAscii(w, L"mibackup") ||
                wideEqualsIgnoreCaseAscii(w, L"honorbackup") || wideEqualsIgnoreCaseAscii(w, L"titaniumbackup") ||
                (wideEqualsIgnoreCaseAscii(w, L"backup") && n->parent && (n->parent == root || wideEqualsIgnoreCaseAscii(n->parent->name, L"[Public User Storage (/sdcard)]")))) {
                return "Device/app backup archive directory (DO NOT auto-delete)";
            }
            return nullptr;
        };

        auto stripArchiveExtW = [](std::wstring_view fname) -> std::wstring_view {
            static constexpr std::wstring_view kExts[] = {
                L".tar.gz", L".tar.xz", L".tar.bz2", L".zip", L".7z", L".rar", L".tar", L".tgz"
            };
            for (std::wstring_view ext : kExts) {
                if (fname.size() > ext.size() && wideEndsWithIgnoreCaseAscii(fname, ext)) {
                    return fname.substr(0, fname.size() - ext.size());
                }
            }
            return {};
        };

        auto hasAncestorNamed = [](const FsNode* n, std::wstring_view target) -> bool {
            for (const FsNode* p = n ? n->parent : nullptr; p != nullptr; p = p->parent) {
                if (wideEqualsIgnoreCaseAscii(p->name, target)) return true;
            }
            return false;
        };

        auto hasParentNamed = [](const FsNode* n, std::wstring_view target) -> bool {
            return n && n->parent && wideEqualsIgnoreCaseAscii(n->parent->name, target);
        };

        auto hasSiblingFile = [](const FsNode* parentDir, std::wstring_view target) -> bool {
            if (!parentDir || !parentDir->isContainer()) return false;
            for (const auto& ch : parentDir->children) {
                if (ch->isFile() && wideEqualsIgnoreCaseAscii(ch->name, target)) return true;
            }
            return false;
        };

        // PC OS/Installer critical store guard (never suggest manual deletion inside these OS-managed directories)
        auto isPcSystemCriticalDir = [&](const FsNode* n) -> bool {
            if (isAndroidRoot || !n || !n->isDirectory()) return false;
            std::wstring_view w = n->name;
            if (wideEqualsIgnoreCaseAscii(w, L"system volume information") ||
                wideEqualsIgnoreCaseAscii(w, L"windowsapps") ||
                wideEqualsIgnoreCaseAscii(w, L"installercache")) {
                return true;
            }
            if (wideEqualsIgnoreCaseAscii(w, L"package cache") &&
                (hasParentNamed(n, L"programdata") || hasAncestorNamed(n, L"programdata") ||
                 (hasParentNamed(n, L"local") && hasAncestorNamed(n, L"appdata")))) {
                return true;
            }
            if (wideEqualsIgnoreCaseAscii(w, L"packages") &&
                hasParentNamed(n, L"visualstudio") && hasAncestorNamed(n, L"programdata")) {
                return true;
            }
            if (wideEqualsIgnoreCaseAscii(w, L"recovery") && n->parent &&
                (n->parent->isVolume() || (n->parent->name.size() >= 2 && n->parent->name.size() <= 3 && n->parent->name[1] == L':'))) {
                return true;
            }
            if (hasParentNamed(n, L"windows") && (
                wideEqualsIgnoreCaseAscii(w, L"winsxs") ||
                wideEqualsIgnoreCaseAscii(w, L"installer") ||
                wideEqualsIgnoreCaseAscii(w, L"system32") ||
                wideEqualsIgnoreCaseAscii(w, L"syswow64") ||
                wideEqualsIgnoreCaseAscii(w, L"servicing") ||
                wideEqualsIgnoreCaseAscii(w, L"systemapps") ||
                wideEqualsIgnoreCaseAscii(w, L"systemresources") ||
                wideEqualsIgnoreCaseAscii(w, L"assembly") ||
                wideEqualsIgnoreCaseAscii(w, L"microsoft.net") ||
                wideEqualsIgnoreCaseAscii(w, L"boot") ||
                wideEqualsIgnoreCaseAscii(w, L"infusedapps") ||
                wideEqualsIgnoreCaseAscii(w, L"policydefinitions") ||
                wideEqualsIgnoreCaseAscii(w, L"fonts"))) {
                return true;
            }
            return false;
        };

        // PC installed software/runtime directory guard (shields bundled .iso/.vhd/.msi/target/node_modules from non-cache rules)
        auto isPcInstalledProgramDir = [&](const FsNode* n) -> bool {
            if (isAndroidRoot || !n || !n->isDirectory()) return false;
            std::wstring_view w = n->name;
            if (wideEqualsIgnoreCaseAscii(w, L"program files") ||
                wideEqualsIgnoreCaseAscii(w, L"program files (x86)")) {
                return true;
            }
            if (wideEqualsIgnoreCaseAscii(w, L"programs") && hasParentNamed(n, L"local")) {
                return true;
            }
            if ((wideEqualsIgnoreCaseAscii(w, L"app") || wideEqualsIgnoreCaseAscii(w, L"app.asar.unpacked")) &&
                hasParentNamed(n, L"resources")) {
                return true;
            }
            if (wideEqualsIgnoreCaseAscii(w, L"extensions") && n->parent && (
                wideEqualsIgnoreCaseAscii(n->parent->name, L".vscode") ||
                wideEqualsIgnoreCaseAscii(n->parent->name, L".vscode-insiders") ||
                wideEqualsIgnoreCaseAscii(n->parent->name, L".cursor") ||
                wideEqualsIgnoreCaseAscii(n->parent->name, L".antigravity") ||
                wideEqualsIgnoreCaseAscii(n->parent->name, L".windsurf") ||
                wideEqualsIgnoreCaseAscii(n->parent->name, L".trae") ||
                wideEqualsIgnoreCaseAscii(n->parent->name, L".kiro") ||
                wideEqualsIgnoreCaseAscii(n->parent->name, L".codex") ||
                wideEqualsIgnoreCaseAscii(n->parent->name, L"codex"))) {
                return true;
            }
            return false;
        };

        // Check if root itself was invoked directly inside a PC system/installed-program path
        auto initialPcContextFromRoot = [&](const FsNode* r) -> uint8_t {
            if (isAndroidRoot || !r) return 0;
            std::wstring_view rn = r->name;
            if (wideContainsIgnoreCaseAscii(rn, L"\\windows\\winsxs") ||
                wideContainsIgnoreCaseAscii(rn, L"\\windows\\installer") ||
                wideContainsIgnoreCaseAscii(rn, L"\\windows\\system32") ||
                wideContainsIgnoreCaseAscii(rn, L"\\windows\\syswow64") ||
                wideContainsIgnoreCaseAscii(rn, L"\\programdata\\package cache") ||
                wideContainsIgnoreCaseAscii(rn, L"\\installercache") ||
                wideContainsIgnoreCaseAscii(rn, L"\\windowsapps") ||
                wideContainsIgnoreCaseAscii(rn, L"\\recovery")) {
                return 1;
            }
            if (wideContainsIgnoreCaseAscii(rn, L"\\program files") ||
                wideContainsIgnoreCaseAscii(rn, L"\\appdata\\local\\programs") ||
                wideContainsIgnoreCaseAscii(rn, L"\\resources\\app")) {
                return 2;
            }
            return 0;
        };

        // Detect whether a node_modules folder belongs to an installed app/extension/runtime rather than a user dev project
        auto isBundledRuntimeNodeModules = [&](const FsNode* n) -> bool {
            for (const FsNode* p = n ? n->parent : nullptr; p != nullptr; p = p->parent) {
                std::wstring_view pw = p->name;
                if (wideEqualsIgnoreCaseAscii(pw, L"appdata") ||
                    wideEqualsIgnoreCaseAscii(pw, L"resources") ||
                    wideEqualsIgnoreCaseAscii(pw, L"app.asar.unpacked") ||
                    wideEqualsIgnoreCaseAscii(pw, L"extensions") ||
                    wideEqualsIgnoreCaseAscii(pw, L"extension") ||
                    wideEqualsIgnoreCaseAscii(pw, L"plugins") ||
                    wideEqualsIgnoreCaseAscii(pw, L"binaries") ||
                    wideEqualsIgnoreCaseAscii(pw, L"node_modules") ||
                    wideEqualsIgnoreCaseAscii(pw, L"windowsapps") ||
                    wideEqualsIgnoreCaseAscii(pw, L"program files") ||
                    wideEqualsIgnoreCaseAscii(pw, L"program files (x86)") ||
                    wideStartsWithIgnoreCaseAscii(pw, L"app-") ||
                    wideContainsIgnoreCaseAscii(pw, L"\\appdata\\") ||
                    wideContainsIgnoreCaseAscii(pw, L"\\program files")) {
                    return true;
                }
            }
            return false;
        };

        auto isThemeCacheDir = [&](const FsNode* n) -> bool {
            if (!n || !n->isDirectory()) return false;
            if (hasAncestorNamed(n, L"themes") || hasAncestorNamed(n, L"theme")) return true;
            for (const auto& ch : n->children) {
                if (ch->isFile() && (wideEndsWithIgnoreCaseAscii(ch->name, L".hwt") ||
                                     wideEndsWithIgnoreCaseAscii(ch->name, L".mtz"))) {
                    return true;
                }
            }
            return false;
        };

        auto isRawDebugDumpFile = [](std::wstring_view fnW) -> bool {
            return wideEndsWithIgnoreCaseAscii(fnW, L".pcm") ||
                   wideEndsWithIgnoreCaseAscii(fnW, L".raw") ||
                   wideEndsWithIgnoreCaseAscii(fnW, L".log") ||
                   wideContainsIgnoreCaseAscii(fnW, L".log.") ||
                   wideEndsWithIgnoreCaseAscii(fnW, L".xlog") ||
                   wideEndsWithIgnoreCaseAscii(fnW, L".xcrash") ||
                   wideEndsWithIgnoreCaseAscii(fnW, L".dmp") ||
                   wideEndsWithIgnoreCaseAscii(fnW, L".hprof") ||
                   wideEndsWithIgnoreCaseAscii(fnW, L".trace") ||
                   wideEndsWithIgnoreCaseAscii(fnW, L".tombstone");
        };

        auto isDebugDumpExcludedDir = [](std::wstring_view w) -> bool {
            return wideStartsWithIgnoreCaseAscii(w, L"[public user storage") ||
                   wideStartsWithIgnoreCaseAscii(w, L"android:") ||
                   wideEqualsIgnoreCaseAscii(w, L"android") ||
                   wideEqualsIgnoreCaseAscii(w, L"data") ||
                   wideEqualsIgnoreCaseAscii(w, L"media") ||
                   wideEqualsIgnoreCaseAscii(w, L"obb") ||
                   wideEqualsIgnoreCaseAscii(w, L"dcim") ||
                   wideEqualsIgnoreCaseAscii(w, L"pictures") ||
                   wideEqualsIgnoreCaseAscii(w, L"movies") ||
                   wideEqualsIgnoreCaseAscii(w, L"music") ||
                   wideEqualsIgnoreCaseAscii(w, L"download") ||
                   wideEqualsIgnoreCaseAscii(w, L"downloads") ||
                   wideEqualsIgnoreCaseAscii(w, L"documents") ||
                   wideEqualsIgnoreCaseAscii(w, L"recordings") ||
                   wideEqualsIgnoreCaseAscii(w, L"callrecord") ||
                   wideEqualsIgnoreCaseAscii(w, L"recorder");
        };

        // Generic deep-subtree detector (bounded iterative DFS, max 4096 nodes) for directories dominated
        // (>= 75% bytes, >= 3 dump files, >= 50 MB) by raw debug / audio PCM / log dump files at arbitrary nesting depth.
        auto isDebugDumpDominatedDir = [&](const FsNode* dir) -> bool {
            if (!dir || !dir->isDirectory() || dir->allocatedBytes < 50LL * 1024 * 1024) return false;
            if (isDebugDumpExcludedDir(dir->name)) return false;
            constexpr size_t kMaxDfsNodes = 4096;
            std::vector<const FsNode*> stack;
            stack.reserve(128);
            stack.push_back(dir);
            int64_t dumpBytes = 0;
            int64_t seenFileBytes = 0;
            size_t dumpFiles = 0;
            size_t visited = 0;
            bool hitCap = false;
            while (!stack.empty()) {
                const FsNode* cur = stack.back();
                stack.pop_back();
                for (const auto& ch : cur->children) {
                    if (++visited > kMaxDfsNodes) {
                        hitCap = true;
                        break;
                    }
                    if (ch->isFile()) {
                        seenFileBytes += ch->allocatedBytes;
                        if (isRawDebugDumpFile(ch->name)) {
                            dumpBytes += ch->allocatedBytes;
                            ++dumpFiles;
                        }
                    } else if (ch->isDirectory()) {
                        stack.push_back(ch);
                    }
                }
                if (hitCap) break;
            }
            if (dumpFiles < 3 || dumpBytes < 50LL * 1024 * 1024) return false;
            int64_t denom = hitCap ? seenFileBytes : dir->allocatedBytes;
            return denom > 0 && (dumpBytes * 4 >= denom * 3);
        };

        // pcCtx: 0 = normal user/project dir, 1 = OS/installer critical store, 2 = installed program dir
        auto inspectNode = [&](auto& self, const FsNode* n, bool isRoot, bool insideProtected, bool insideReview, uint8_t pcCtx) -> void {
            std::wstring_view nameW = n->name;

            if (n->isDirectory()) {
                if (n->diagTag == NodeDiagTag::AndroidAppCache) {
                    for (const auto& ch : n->children) {
                        if (diskstatsExceedsLiveDf) {
                            findings.push_back({
                                "android_app_cache", "REVIEW",
                                "Application clearable runtime cache (stale dumpsys exceeds live df — verify current size)", ch,
                                "clear_cache",
                                "Android dumpsys diskstats lags behind live df (recently cleared caches may still appear here). Verify current cache size in phone Settings before re-clearing."
                            });
                        } else {
                            findings.push_back({
                                "android_app_cache", "SAFE",
                                "Application clearable runtime cache", ch,
                                "clear_cache",
                                "Clear via phone Settings or 'adb shell pm trim-caches' (non-destructive)."
                            });
                        }
                    }
                    return;
                }
                if (n->diagTag == NodeDiagTag::AndroidLeftover) {
                    for (const auto& ch : n->children) {
                        findings.push_back({
                            "android_junk_logs", "SAFE",
                            "Detected temporary or debug trace log file", ch,
                            "direct_delete",
                            "Directly removable on /sdcard via 'adb shell rm -f'."
                        });
                    }
                    return;
                }
                if (n->diagTag == NodeDiagTag::AndroidOrphanObb) {
                    findings.push_back({
                        "android_orphan_obb", "SAFE",
                        "Orphaned game OBB expansion folder from an UNINSTALLED app", n,
                        "direct_delete",
                        "Directly removable on /sdcard via 'adb shell rm -rf'."
                    });
                    return;
                }
                if (n->diagTag == NodeDiagTag::AndroidOrphanApp) {
                    findings.push_back({
                        "android_orphan_app_data", "REVIEW",
                        "Leftover Android/data or media folder from an UNINSTALLED app (verify no exported user files)", n,
                        "direct_delete",
                        "Inspect files first, then remove via 'adb shell rm -rf'."
                    });
                    return;
                }
                if (n->diagTag == NodeDiagTag::AndroidAppData) {
                    if (n->allocatedBytes >= 500LL * 1024 * 1024) {
                        findings.push_back({
                            "android_app_data_hog", "REVIEW",
                            "Large private /data/data storage (deduplicated from /sdcard; chat DBs, offline media)", n,
                            "in_app_or_pm_clear",
                            "Non-root cannot prune /data/data subfiles directly. DO NOT run 'pm clear' without explicit user confirmation (logs out & wipes chats/drafts); use the app's built-in storage cleaner instead."
                        });
                    }
                }
                if (wideEqualsIgnoreCaseAscii(nameW, L"$recycle.bin") || wideEqualsIgnoreCaseAscii(nameW, L"recycler")) {
                    if (n->allocatedBytes > 0) {
                        findings.push_back({
                            "recycle_bin", "SAFE", "Windows Recycle Bin contents", n,
                            "direct_delete",
                            "Under Administrator mode, $Recycle.Bin may contain multiple user SID subfolders (e.g. S-1-5-21-...); PowerShell Clear-RecycleBin only empties the current user's SID — inspect or clear other SID folders if space remains."
                        });
                    }
                    return;
                }

                // Windows Delivery Optimization P2P cache (explicit service-stop hint before generic cache rule)
                if (!isAndroidRoot && n->allocatedBytes >= 20LL * 1024 * 1024 &&
                    wideEqualsIgnoreCaseAscii(nameW, L"cache") &&
                    hasParentNamed(n, L"deliveryoptimization")) {
                    findings.push_back({
                        "delivery_optimization", "SAFE",
                        "Windows Delivery Optimization P2P update cache (>= 20 MB)", n,
                        "service_stop_then_delete",
                        "Files may be locked by DoSvc; stop service first ('net stop DoSvc') or clear via Windows Storage Sense / Disk Cleanup before deleting."
                    });
                    return;
                }

                // Shield OS-critical stores (Windows\Installer, WinSxS, System32, Recovery, ProgramData\Package Cache, InstallerCache, WindowsApps)
                // Record OS-managed stores (and individual installed UWP apps inside WindowsApps) into outOsManaged for full AI visibility!
                if (!isAndroidRoot && (pcCtx == 1 || (!isRoot && isPcSystemCriticalDir(n)))) {
                    if (outOsManaged && !isRoot && pcCtx == 0 && n->allocatedBytes >= 10LL * 1024 * 1024) {
                        const char* osReason = "OS-managed system store (do NOT delete manually)";
                        const char* osHint   = "Managed by Windows OS; do not remove files directly.";
                        if (wideEqualsIgnoreCaseAscii(nameW, L"system volume information")) {
                            osReason = "Windows VSS Shadow Copies & System Restore storage";
                            osHint   = "Inspect/resize safely via 'vssadmin list shadowstorage' or Windows System Protection UI (never delete manually).";
                        } else if (wideEqualsIgnoreCaseAscii(nameW, L"winsxs")) {
                            osReason = "Windows Component Store (WinSxS)";
                            osHint   = "Reduce safely via elevated 'dism /Online /Cleanup-Image /StartComponentCleanup' (never delete files manually).";
                        } else if (wideEqualsIgnoreCaseAscii(nameW, L"installer") ||
                                   wideEqualsIgnoreCaseAscii(nameW, L"package cache") ||
                                   wideEqualsIgnoreCaseAscii(nameW, L"installercache")) {
                            osReason = "MSI / WiX installer repair & uninstall cache";
                            osHint   = "Required for repairing and uninstalling installed software; do NOT delete manually.";
                        } else if (wideEqualsIgnoreCaseAscii(nameW, L"recovery")) {
                            osReason = "Windows Recovery Environment / OEM recovery store";
                            osHint   = "Required for system reset/recovery; do NOT delete manually.";
                        } else if (wideEqualsIgnoreCaseAscii(nameW, L"windowsapps")) {
                            osReason = "Microsoft Store / UWP installed applications";
                            osHint   = "Uninstall unwanted Store apps via Windows Settings or 'Remove-AppxPackage' (never delete folder manually).";
                        }
                        outOsManaged->push_back({"os_managed_store", "OS_MANAGED", osReason, n, "os_tool_only", osHint});
                        if (wideEqualsIgnoreCaseAscii(nameW, L"windowsapps")) {
                            for (const auto& ch : n->children) {
                                if (ch->isDirectory() && ch->allocatedBytes >= 20LL * 1024 * 1024) {
                                    outOsManaged->push_back({
                                        "installed_application", "OS_MANAGED",
                                        "Microsoft Store / UWP installed app package", ch,
                                        "uninstall_via_settings",
                                        "Uninstall via Windows Settings or PowerShell Remove-AppxPackage (never delete folder manually)."
                                    });
                                }
                            }
                        }
                    }
                    return;
                }
                if (!isAndroidRoot && pcCtx == 0 && !isRoot && isPcInstalledProgramDir(n)) {
                    if (outOsManaged && n->allocatedBytes >= 10LL * 1024 * 1024 &&
                        (wideEqualsIgnoreCaseAscii(nameW, L"program files") ||
                         wideEqualsIgnoreCaseAscii(nameW, L"program files (x86)") ||
                         (wideEqualsIgnoreCaseAscii(nameW, L"programs") && hasParentNamed(n, L"local")))) {
                        outOsManaged->push_back({
                            "installed_software_root", "OS_MANAGED",
                            "Installed applications binaries directory", n,
                            "uninstall_via_settings",
                            "Uninstall unused programs cleanly via Windows Settings or 'winget uninstall' rather than deleting folders directly."
                        });
                        // Expose individual installed application folders (>= 20 MB) so AI sees every installed program's footprint!
                        for (const auto& ch : n->children) {
                            if (ch->isDirectory() && ch->allocatedBytes >= 20LL * 1024 * 1024) {
                                outOsManaged->push_back({
                                    "installed_application", "OS_MANAGED",
                                    "Installed application directory", ch,
                                    "uninstall_via_settings",
                                    "Uninstall cleanly via Windows Settings or 'winget uninstall' — do NOT delete installed binaries manually."
                                });
                            }
                        }
                    }
                    pcCtx = 2;
                }

                // Mobile gallery/file recycle bins -> [REVIEW] (never blindly delete photos/files awaiting recovery!)
                if (isAndroidRoot && n->allocatedBytes >= 1LL * 1024 * 1024 && (
                    wideEqualsIgnoreCaseAscii(nameW, L".recyclebinhw") ||
                    wideEqualsIgnoreCaseAscii(nameW, L".file_recycle") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"recycle") ||
                    wideEqualsIgnoreCaseAscii(nameW, L".recycle") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"recyclebin") ||
                    wideEqualsIgnoreCaseAscii(nameW, L".trash") ||
                    wideEqualsIgnoreCaseAscii(nameW, L".trashbin") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"trashbin"))) {
                    findings.push_back({
                        "mobile_recycle_bin", "REVIEW",
                        "Mobile gallery/file recycle bin (>= 1 MB) — verify no deleted photos/files need recovery before emptying", n,
                        "direct_delete",
                        "Confirm user does not need recently deleted items before emptying via gallery app or 'adb shell rm -rf'."
                    });
                    return;
                }

                // Regenerable gallery thumbnail caches & SQLite thumbdb -> [SAFE] with force-stop hint
                if (isAndroidRoot && n->allocatedBytes >= 1LL * 1024 * 1024 && (
                    wideEqualsIgnoreCaseAscii(nameW, L".thumbnails") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"thumbnails") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"thumbcache") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"thumbnail_cache") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"thumb_cache") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"thumbdb") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"thumb_db") ||
                    (wideEqualsIgnoreCaseAscii(nameW, L"thumb") && n->parent &&
                     wideEqualsIgnoreCaseAscii(n->parent->name, L".photoshare")))) {
                    findings.push_back({
                        "mobile_thumbnail_cache", "SAFE",
                        "Regenerable gallery thumbnail cache/DB (>= 1 MB)", n,
                        "force_stop_then_delete",
                        "Before deleting SQLite thumbnail DBs (thumbdb / *.db-wal / *.db-shm), run 'adb shell am force-stop <gallery_pkg>' to prevent lock corruption or instant regeneration."
                    });
                    return;
                }

                // Detect [PROTECTED] personal data folders so neither AllocSight nor AI agents auto-delete vital user content
                if (!isRoot && !insideProtected) {
                    if (const char* protReason = isProtectedPersonalDir(n)) {
                        if (outProtected && n->allocatedBytes >= 1LL * 1024 * 1024) {
                            outProtected->push_back({"protected_personal_data", "PROTECTED", protReason, n, "protected", "DO NOT auto-delete personal user data."});
                        }
                        insideProtected = true;
                    }
                }

                // Per-directory small-subtree pruning (< 10 MB) on PC: still prunes ~95% of dirs even when --hardlinks is active!
                if (!isRoot && !isAndroidRoot && n->allocatedBytes < kMinDiagBytes && n->diagTag == NodeDiagTag::None &&
                    (!hasHardLinks || (hlFlagReliable && !n->hasHardLinkInSubtree))) {
                    return;
                }

                // Electron auto-updater caches (AppData\Local\*-updater containing installer.exe / pending)
                if (!isAndroidRoot && !insideProtected && pcCtx == 0 && n->allocatedBytes >= 20LL * 1024 * 1024 &&
                    wideEndsWithIgnoreCaseAscii(nameW, L"-updater")) {
                    bool looksLikeElectronUpdater = hasAncestorNamed(n, L"appdata");
                    if (!looksLikeElectronUpdater) {
                        for (const auto& ch : n->children) {
                            if ((ch->isDirectory() && wideEqualsIgnoreCaseAscii(ch->name, L"pending")) ||
                                (ch->isFile() && (wideEndsWithIgnoreCaseAscii(ch->name, L".exe") ||
                                                  wideEndsWithIgnoreCaseAscii(ch->name, L".msi") ||
                                                  wideEndsWithIgnoreCaseAscii(ch->name, L".nupkg")))) {
                                looksLikeElectronUpdater = true;
                                break;
                            }
                        }
                    }
                    if (looksLikeElectronUpdater) {
                        findings.push_back({
                            "electron_updater_cache", "SAFE",
                            "Electron auto-updater downloaded installer cache (>= 20 MB)", n,
                            "direct_delete",
                            "Safe to delete when the owning app is closed (downloaded update installers in *-updater/pending are re-fetched if needed)."
                        });
                        return;
                    }
                }

                if (!insideProtected && n->allocatedBytes >= kCacheDirThreshold) {
                    bool isDotOrNamedCache =
                        wideEqualsIgnoreCaseAscii(nameW, L".cache") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"cache") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"caches");
                    bool isMobileCacheSuffix = isAndroidRoot && (
                        wideEndsWithIgnoreCaseAscii(nameW, L"_cache") ||
                        wideEndsWithIgnoreCaseAscii(nameW, L"_caches") ||
                        wideEndsWithIgnoreCaseAscii(nameW, L"-cache") ||
                        wideEndsWithIgnoreCaseAscii(nameW, L"-caches"));

                    if (isAndroidRoot && (isDotOrNamedCache || isMobileCacheSuffix) && isThemeCacheDir(n)) {
                        findings.push_back({
                            "mobile_theme_cache", "REVIEW",
                            "Theme/skin package cache (>= 2 MB; may contain active .hwt/.mtz themes) — review before clearing", n,
                            "direct_delete",
                            "Verify active system theme is not stored here before removing via 'adb shell rm -rf'."
                        });
                        return;
                    }

                    if (isDotOrNamedCache || isMobileCacheSuffix ||
                        wideEqualsIgnoreCaseAscii(nameW, L"temp") || wideEqualsIgnoreCaseAscii(nameW, L"tmp") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"_tmp") || wideEqualsIgnoreCaseAscii(nameW, L"code_cache") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"dxcache") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"ota-artifacts") || wideEqualsIgnoreCaseAscii(nameW, L"squirreltemp") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"_cacache") || wideEqualsIgnoreCaseAscii(nameW, L"node_cache") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"pnpm-cache") || wideEqualsIgnoreCaseAscii(nameW, L"cachedextensionvsixs") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"crashpad") || wideEqualsIgnoreCaseAscii(nameW, L"crashdumps") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"shadercache") || wideEqualsIgnoreCaseAscii(nameW, L"gpucache") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"code cache") || wideEqualsIgnoreCaseAscii(nameW, L"htmlcache") ||
                        wideEqualsIgnoreCaseAscii(nameW, L".bu-chrome-profile") ||
                        (isAndroidRoot && (
                            wideEqualsIgnoreCaseAscii(nameW, L"adcache") || wideEqualsIgnoreCaseAscii(nameW, L"splash_ad") ||
                            wideEqualsIgnoreCaseAscii(nameW, L"xlog") || wideEqualsIgnoreCaseAscii(nameW, L"tlog") ||
                            wideEqualsIgnoreCaseAscii(nameW, L"flog") || wideEqualsIgnoreCaseAscii(nameW, L"msflogs") ||
                            wideEqualsIgnoreCaseAscii(nameW, L"wxacache") || wideEqualsIgnoreCaseAscii(nameW, L"bugly") ||
                            wideEqualsIgnoreCaseAscii(nameW, L"tombstones") || wideEqualsIgnoreCaseAscii(nameW, L"anr")))) {
                        findings.push_back({
                            "safe_temp_cache", "SAFE",
                            isAndroidRoot ? "Mobile app cache / ad cache / debug log directory (>= 2 MB)"
                                          : "Cache / temporary / crash-dump directory (>= 10 MB)", n,
                            "direct_delete",
                            isAndroidRoot ? "Directly removable on /sdcard via 'adb shell rm -rf'." : ""
                        });
                        return;
                    }
                }

                // Deep messenger chat media cache folders (chatpic, shortvideo, imgcache >= 20 MB) -> [REVIEW]
                if (!insideProtected && !insideReview && isAndroidRoot && n->allocatedBytes >= 20LL * 1024 * 1024 && (
                    wideEqualsIgnoreCaseAscii(nameW, L"chatpic") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"shortvideo") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"chatimg") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"chatvideo") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"imgcache") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"pic_cache") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"thumb_img"))) {
                    findings.push_back({
                        "mobile_app_media_cache", "REVIEW",
                        "Messenger chat picture / short-video cache (>= 20 MB) — review before clearing", n,
                        "direct_delete",
                        "Directly removable on /sdcard via 'adb shell rm -rf', but expired server media cannot be re-downloaded."
                    });
                    insideReview = true;
                }

                if (!insideProtected && !insideReview && isAndroidRoot && n->allocatedBytes >= 50LL * 1024 * 1024 && (
                    wideEqualsIgnoreCaseAscii(nameW, L"weixin") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"micromsg") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"qq") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"qqfile_recv") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"qq_images") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"telegram") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"screenshots") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"pixiv") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"douyin"))) {
                    findings.push_back({
                        "mobile_app_media_cache", "REVIEW",
                        "Messenger/social app saved media or cached files (>= 50 MB) — review before clearing", n,
                        "direct_delete",
                        "Inspect subfolders before clearing; may include user-saved photos or received files."
                    });
                    insideReview = true; // Still inspect inside for specific SAFE junk logs/caches, but don't double-flag REVIEW children
                }

                // Generic directory-level debug / raw audio PCM / log dump aggregation (>= 50 MB, >= 75% dump files across full subtree)
                if (!isRoot && !insideProtected && !insideReview && isAndroidRoot && isDebugDumpDominatedDir(n)) {
                    findings.push_back({
                        "mobile_debug_dump_dir", "REVIEW",
                        "Directory dominated by raw debug / audio PCM / log dump files (>= 50 MB, >= 75% dump files)", n,
                        "direct_delete",
                        "Likely leftover SDK audio/debug dump directory; verify not actively needed before 'adb shell rm -rf'."
                    });
                    insideReview = true;
                }
                if (!insideProtected && pcCtx == 0 && n->allocatedBytes >= 20LL * 1024 * 1024 &&
                    (wideStartsWithIgnoreCaseAscii(nameW, L"codex-runtime-install-") ||
                     wideStartsWithIgnoreCaseAscii(nameW, L"edge-profile"))) {
                    findings.push_back({"orphan_staging", "SAFE", "Orphaned runtime staging or automation browser profile", n});
                    return;
                }
                if (!insideProtected && pcCtx == 0 && n->allocatedBytes >= 50LL * 1024 * 1024) {
                    if (nameW.find(L" - \u526F\u672C") != std::wstring_view::npos ||
                        wideContainsIgnoreCaseAscii(nameW, L" - copy") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"old_backup")) {
                        findings.push_back({"duplicate_copy_folder", "REVIEW", "Duplicate backup / copy folder (>= 50 MB)", n});
                        return;
                    }
                    if (wideEqualsIgnoreCaseAscii(nameW, L"node_modules")) {
                        // Require sibling package.json AND exclude bundled app/IDE/extension/AppData runtimes
                        if (n->parent && hasSiblingFile(n->parent, L"package.json") && !isBundledRuntimeNodeModules(n)) {
                            findings.push_back({"dev_artifacts", "REVIEW", "Rebuildable Node.js dependency directory (>= 50 MB)", n});
                            return;
                        }
                    } else if (wideEqualsIgnoreCaseAscii(nameW, L"target")) {
                        // Require sibling Cargo.toml / pom.xml / build.sbt to avoid false positives on vendor tool 'target' dirs
                        if (n->parent && (hasSiblingFile(n->parent, L"Cargo.toml") ||
                                          hasSiblingFile(n->parent, L"pom.xml") ||
                                          hasSiblingFile(n->parent, L"build.sbt"))) {
                            findings.push_back({"dev_artifacts", "REVIEW", "Rebuildable Rust/Maven build target directory (>= 50 MB)", n});
                            return;
                        }
                    } else if (wideEqualsIgnoreCaseAscii(nameW, L".venv") || wideEqualsIgnoreCaseAscii(nameW, L"venv") ||
                               wideEqualsIgnoreCaseAscii(nameW, L"__pycache__")) {
                        if (!hasAncestorNamed(n, L"resources") && !hasAncestorNamed(n, L"extensions")) {
                            findings.push_back({"dev_artifacts", "REVIEW", "Rebuildable Python virtual environment or cache directory (>= 50 MB)", n});
                            return;
                        }
                    }
                    if (wideEqualsIgnoreCaseAscii(nameW, L".gradle") || wideEqualsIgnoreCaseAscii(nameW, L"gradle_cache") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"go-build") || wideEqualsIgnoreCaseAscii(nameW, L".m2") ||
                        wideEqualsIgnoreCaseAscii(nameW, L".nuget") || wideEqualsIgnoreCaseAscii(nameW, L"nuget_packages") ||
                        wideEqualsIgnoreCaseAscii(nameW, L".cargo_cache") || wideEqualsIgnoreCaseAscii(nameW, L"huggingface") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"torch_cache")) {
                        findings.push_back({"package_manager_caches", "REVIEW", "Package manager / ML cache (>= 50 MB); safe to delete if rebuild is planned", n});
                        return;
                    }
                    if (wideEqualsIgnoreCaseAscii(nameW, L".vs") || wideEqualsIgnoreCaseAscii(nameW, L"workspacestorage") ||
                        wideEqualsIgnoreCaseAscii(nameW, L".idea")) {
                        findings.push_back({"ide_system_caches", "REVIEW", "IDE workspace / indexing cache (>= 50 MB); safe to delete and regenerate", n});
                        return;
                    }
                }
                if (!insideProtected && pcCtx == 0 && n->allocatedBytes >= 200LL * 1024 * 1024 &&
                    wideEqualsIgnoreCaseAscii(nameW, L"pack") &&
                    n->parent && wideEqualsIgnoreCaseAscii(n->parent->name, L"objects")) {
                    findings.push_back({"bloated_git_pack", "REVIEW", "Large Git pack objects (>= 200 MB); run 'git gc --prune=now' to reclaim", n});
                    return;
                }
            }

            // Build sibling directory set lazily ONLY if an archive >= 50 MB is actually encountered in this folder
            bool builtSiblings = false;
            std::unordered_set<std::wstring> siblingDirNames;
            auto hasSiblingDir = [&](std::wstring_view stemW) -> bool {
                if (!builtSiblings) {
                    builtSiblings = true;
                    if (n->isContainer()) {
                        for (const auto& ch : n->children) {
                            if (ch->isDirectory()) {
                                siblingDirNames.insert(wideLower(ch->name));
                            }
                        }
                    }
                }
                return siblingDirNames.count(wideLower(stemW)) > 0;
            };

            // Inspect child files and recurse into subdirectories
            for (const auto& c : n->children) {
                if (c->isFile()) {
                    if (c->diagTag == NodeDiagTag::AndroidAppCache) {
                        if (diskstatsExceedsLiveDf) {
                            findings.push_back({
                                "android_app_cache", "REVIEW",
                                "Android application clearable runtime cache (stale dumpsys exceeds live df — verify current size)", c,
                                "clear_cache",
                                "Android dumpsys diskstats lags behind live df (recently cleared caches may still appear here). Verify current cache size in phone Settings before re-clearing."
                            });
                        } else {
                            findings.push_back({
                                "android_app_cache", "SAFE",
                                "Android application clearable runtime cache", c,
                                "clear_cache",
                                "Clear via phone Settings or 'adb shell pm trim-caches' (non-destructive)."
                            });
                        }
                        continue;
                    }
                    if (c->diagTag == NodeDiagTag::AndroidDormantApp) {
                        findings.push_back({
                            "android_dormant_heavy_app", "REVIEW",
                            "Low-usage heavy third-party app (APK+ART >= 150 MB with <= 15 MB user data) — candidate for uninstall", c,
                            "uninstall_candidate",
                            "Uninstall via phone Settings or 'adb uninstall <pkg>' if no longer used."
                        });
                        continue;
                    }
                    if (insideProtected || pcCtx == 1) continue; // Never suggest deleting files inside [PROTECTED] or OS-critical folders!

                    // Account for root-level Windows system files (hiberfil.sys, pagefile.sys, swapfile.sys) as read-only OS_MANAGED info
                    if (!isAndroidRoot && isRoot && c->allocatedBytes >= 50LL * 1024 * 1024) {
                        if (wideEqualsIgnoreCaseAscii(c->name, L"hiberfil.sys")) {
                            if (outOsManaged) {
                                outOsManaged->push_back({
                                    "os_system_file", "OS_MANAGED",
                                    "Windows Hibernation image file (hiberfil.sys)", c,
                                    "os_tool_only",
                                    "Disable via elevated 'powercfg /h off' (or shrink via 'powercfg /h /type reduced') if hibernation is not needed."
                                });
                            }
                            continue;
                        }
                        if (wideEqualsIgnoreCaseAscii(c->name, L"pagefile.sys") ||
                            wideEqualsIgnoreCaseAscii(c->name, L"swapfile.sys")) {
                            if (outOsManaged) {
                                outOsManaged->push_back({
                                    "os_system_file", "OS_MANAGED",
                                    "Windows Virtual Memory paging/swap file", c,
                                    "os_tool_only",
                                    "Managed by Windows kernel; adjust size only via System Properties -> Performance -> Virtual Memory."
                                });
                            }
                            continue;
                        }
                    }

                    if (c->diagTag == NodeDiagTag::AndroidLeftover) {
                        findings.push_back({
                            "android_junk_logs", "SAFE",
                            "Detected temporary or debug trace log file", c,
                            "direct_delete",
                            "Directly removable on /sdcard via 'adb shell rm -f'."
                        });
                        continue;
                    }
                    if (c->allocatedBytes < kJunkFileThreshold) continue;
                    std::wstring_view fnW = c->name;

                    bool isSafeDumpOrLog =
                        wideEndsWithIgnoreCaseAscii(fnW, L".log") ||
                        wideContainsIgnoreCaseAscii(fnW, L".log.") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".xlog") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".xcrash") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".dmp") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".crdownload") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".part") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".downloading") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".ushaderprecache");
                    bool isTempOrBak =
                        wideEndsWithIgnoreCaseAscii(fnW, L".tmp") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".bak") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".old");

                    if (isSafeDumpOrLog || (pcCtx == 0 && isTempOrBak)) {
                        findings.push_back({"logs_and_temp_files", "SAFE", "Large log, crash dump, incomplete download, or temp file", c});
                        continue;
                    }

                    // Shield non-cache rules inside installed software directories (Program Files*, AppData\Local\Programs, etc.)
                    if (pcCtx != 0 || insideReview || c->allocatedBytes < kMinDiagBytes) continue;

                    if (c->allocatedBytes >= 2LL * 1024 * 1024 * 1024 &&
                        (wideEqualsIgnoreCaseAscii(fnW, L"ext4.vhdx") ||
                         wideContainsIgnoreCaseAscii(fnW, L"docker_data.vhdx") ||
                         wideContainsIgnoreCaseAscii(fnW, L"docker-desktop-data.vhdx"))) {
                        findings.push_back({"wsl_docker_vhdx", "REVIEW", "WSL2/Docker virtual disk (>= 2 GB); reclaimable via 'wsl --shutdown' + diskpart compact", c});
                        continue;
                    }

                    std::wstring_view stemW = stripArchiveExtW(fnW);
                    if (!stemW.empty() && c->allocatedBytes >= 50LL * 1024 * 1024 && hasSiblingDir(stemW)) {
                        findings.push_back({"already_extracted_archive", "REVIEW", "Archive already extracted to sibling folder '" + wideToUtf8(stemW) + "'", c});
                        continue;
                    }

                    if (isAndroidRoot && c->allocatedBytes >= kMinDiagBytes && (
                        wideEndsWithIgnoreCaseAscii(fnW, L".apk") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".xapk") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".apks") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".exe") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".msi"))) {
                        findings.push_back({"mobile_installers", "REVIEW", "Installer package on phone storage (>= 10 MB) — safe to delete if already installed/transferred", c});
                        continue;
                    }
                    if (isAndroidRoot && c->allocatedBytes >= 20LL * 1024 * 1024 && (
                        wideEndsWithIgnoreCaseAscii(fnW, L".zip") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".rar") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".7z") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".tar") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".iso") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".obb"))) {
                        findings.push_back({"mobile_large_archives", "REVIEW", "Large archive or package on mobile storage (>= 20 MB)", c});
                        continue;
                    }
                    if (c->allocatedBytes >= 100LL * 1024 * 1024 && (
                        wideEndsWithIgnoreCaseAscii(fnW, L".iso") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".zip") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".7z") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".rar") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".tar") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".tar.gz") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".whl") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".conda") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".msi") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".apk") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".pdb") ||
                        (wideEndsWithIgnoreCaseAscii(fnW, L".exe") &&
                         (wideContainsIgnoreCaseAscii(fnW, L"setup") || wideContainsIgnoreCaseAscii(fnW, L"install"))))) {
                        findings.push_back({"large_archives_installers", "REVIEW", "Large archive, wheel package, debug symbol, or installer (>= 100 MB)", c});
                        continue;
                    }

                    if (c->allocatedBytes >= kStaleFileThreshold) {
                        uint64_t modTicks = fileTimeToTicks(c->modifiedAt);
                        uint64_t ageDays = (nowTicks > modTicks && modTicks > 0) ? ((nowTicks - modTicks) / kDayTicks) : 0;
                        if (ageDays >= 180) {
                            findings.push_back({"stale_large_files", "REVIEW",
                                isAndroidRoot ? "Large mobile file (>= 50 MB) unmodified for > 6 months"
                                              : "Large file (>= 250 MB) unmodified for > 6 months", c});
                        }
                    }
                } else {
                    self(self, c, false, insideProtected, insideReview, pcCtx);
                }
            }
        };

        uint8_t rootPcCtx = initialPcContextFromRoot(root);
        inspectNode(inspectNode, root, true, false, false, rootPcCtx);
        std::sort(findings.begin(), findings.end(), [](const CleanupFinding& a, const CleanupFinding& b) {
            return a.node->allocatedBytes > b.node->allocatedBytes;
        });
        if (outProtected) {
            std::sort(outProtected->begin(), outProtected->end(), [](const CleanupFinding& a, const CleanupFinding& b) {
                return a.node->allocatedBytes > b.node->allocatedBytes;
            });
        }
        if (outOsManaged) {
            std::sort(outOsManaged->begin(), outOsManaged->end(), [](const CleanupFinding& a, const CleanupFinding& b) {
                return a.node->allocatedBytes > b.node->allocatedBytes;
            });
        }
        return findings;
    }

    // Surface ALL heavy directories that did NOT match any hardcoded cleanup/protected/OS rule,
    // complete with file/dir counts, latest modification date, and top-3 extensions by size,
    // so AI agents have zero blind spots (maxCount == 0 means unlimited / full untruncated list).
    static std::vector<UnclassifiedDirInfo> collectUnclassifiedHeavyDirs(
        const FsNode* root,
        const std::vector<CleanupFinding>& findings,
        const std::vector<CleanupFinding>& protectedPaths,
        const std::vector<CleanupFinding>& osManagedPaths,
        bool isAndroidRoot,
        size_t maxCount = 0)
    {
        std::vector<UnclassifiedDirInfo> result;
        if (!root) return result;

        std::unordered_set<const FsNode*> covered;
        std::unordered_set<const FsNode*> hasCoveredDesc;
        covered.reserve((findings.size() + protectedPaths.size() + osManagedPaths.size()) * 2 + 16);
        auto markCovered = [&](const std::vector<CleanupFinding>& list) {
            for (const auto& f : list) {
                if (!f.node) continue;
                covered.insert(f.node);
                for (const FsNode* p = f.node->parent; p != nullptr; p = p->parent) {
                    hasCoveredDesc.insert(p);
                }
            }
        };
        markCovered(findings);
        markCovered(protectedPaths);
        markCovered(osManagedPaths);

        auto isUmbrellaDir = [&](const FsNode* n) -> bool {
            std::wstring_view w = n->name;
            if (isAndroidRoot) {
                return wideStartsWithIgnoreCaseAscii(w, L"[public user storage") ||
                       wideStartsWithIgnoreCaseAscii(w, L"[app private data") ||
                       wideStartsWithIgnoreCaseAscii(w, L"[installed app binaries") ||
                       wideStartsWithIgnoreCaseAscii(w, L"[safe clearable caches") ||
                       wideStartsWithIgnoreCaseAscii(w, L"[external storage") ||
                       wideEqualsIgnoreCaseAscii(w, L"android") ||
                       wideEqualsIgnoreCaseAscii(w, L"data") ||
                       wideEqualsIgnoreCaseAscii(w, L"media") ||
                       wideEqualsIgnoreCaseAscii(w, L"obb");
            }
            return wideEqualsIgnoreCaseAscii(w, L"windows") ||
                   wideEqualsIgnoreCaseAscii(w, L"users") ||
                   wideEqualsIgnoreCaseAscii(w, L"programdata") ||
                   wideEqualsIgnoreCaseAscii(w, L"appdata") ||
                   wideEqualsIgnoreCaseAscii(w, L"local") ||
                   wideEqualsIgnoreCaseAscii(w, L"locallow") ||
                   wideEqualsIgnoreCaseAscii(w, L"roaming") ||
                   wideEqualsIgnoreCaseAscii(w, L"microsoft") ||
                   wideEqualsIgnoreCaseAscii(w, L"packages") ||
                   wideEqualsIgnoreCaseAscii(w, L"public") ||
                   wideEqualsIgnoreCaseAscii(w, L"downloads") ||
                   wideEqualsIgnoreCaseAscii(w, L"desktop");
        };

        const int64_t minHeavyBytes = isAndroidRoot ? (10LL * 1024 * 1024) : (50LL * 1024 * 1024);
        std::vector<const FsNode*> rawDirs;
        rawDirs.reserve(64);

        auto walk = [&](auto& self, const FsNode* n, int depth) -> void {
            if (!n || !n->isContainer()) return;
            if (depth > 0) {
                if (covered.count(n) > 0) return;
                if (n->allocatedBytes < minHeavyBytes) return;

                bool umbrella = isUmbrellaDir(n) || (depth == 1 && !isAndroidRoot && n->parent == root && wideEqualsIgnoreCaseAscii(n->parent->name, L"users"));
                bool parentIsUsers = (n->parent && wideEqualsIgnoreCaseAscii(n->parent->name, L"users"));
                bool hasCov = (hasCoveredDesc.count(n) > 0);

                // Count subdirectories and check if one child dominates >= 85% of bytes (drill through single-child wrappers)
                const FsNode* dominantChild = nullptr;
                for (const auto& c : n->children) {
                    if (c->isDirectory() && c->allocatedBytes * 100 >= n->allocatedBytes * 85) {
                        dominantChild = c;
                        break;
                    }
                }

                if (!umbrella && !parentIsUsers && !hasCov && (!dominantChild || depth >= 5)) {
                    rawDirs.push_back(n);
                    return;
                }
            }
            for (const auto& c : n->children) {
                if (c->isDirectory() && c->allocatedBytes >= minHeavyBytes && covered.count(c) == 0) {
                    self(self, c, depth + 1);
                }
            }
        };
        walk(walk, root, 0);

        std::sort(rawDirs.begin(), rawDirs.end(), [](const FsNode* a, const FsNode* b) {
            return a->allocatedBytes > b->allocatedBytes;
        });
        if (maxCount > 0 && rawDirs.size() > maxCount) rawDirs.resize(maxCount);

        result.reserve(rawDirs.size());
        for (const FsNode* d : rawDirs) {
            UnclassifiedDirInfo info{};
            info.node = d;
            info.latestModified = d->modifiedAt;
            uint64_t bestTicks = fileTimeToTicks(info.latestModified);
            FlatStringMap<int64_t> extBytes;

            auto summarize = [&](auto& self, const FsNode* cur) -> void {
                for (const auto& c : cur->children) {
                    if (c->isFile()) {
                        ++info.filesCount;
                        uint64_t ct = fileTimeToTicks(c->modifiedAt);
                        if (ct > bestTicks) { bestTicks = ct; info.latestModified = c->modifiedAt; }
                        std::wstring_view fn = c->name;
                        auto dot = fn.find_last_of(L'.');
                        if (dot != std::wstring_view::npos && dot + 1 < fn.size() && (fn.size() - dot) <= 24) {
                            char buf[32];
                            buf[0] = '.';
                            bool ascii = true;
                            size_t elen = fn.size() - dot - 1;
                            for (size_t i = 0; i < elen; ++i) {
                                wchar_t wc = fn[dot + 1 + i];
                                if (wc > 127) { ascii = false; break; }
                                buf[i + 1] = (wc >= L'A' && wc <= L'Z')
                                    ? static_cast<char>(wc - L'A' + L'a') : static_cast<char>(wc);
                            }
                            if (ascii) {
                                extBytes.getOrInsert(std::string_view(buf, elen + 1)) += c->allocatedBytes;
                            } else {
                                extBytes.getOrInsert("." + asciiLower(wideToUtf8(fn.substr(dot + 1)))) += c->allocatedBytes;
                            }
                        } else {
                            extBytes.getOrInsert("(no ext)") += c->allocatedBytes;
                        }
                    } else if (c->isContainer()) {
                        ++info.dirsCount;
                        self(self, c);
                    }
                }
            };
            summarize(summarize, d);

            std::vector<std::pair<std::string, int64_t>> exts;
            exts.reserve(extBytes.size());
            for (const auto& sl : extBytes.slots()) {
                if (sl.occupied && sl.value > 0) exts.emplace_back(sl.key, sl.value);
            }
            std::sort(exts.begin(), exts.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
            int64_t denom = (std::max<int64_t>)(1, d->allocatedBytes);
            for (size_t i = 0; i < exts.size() && i < 3; ++i) {
                double pct = static_cast<double>(exts[i].second) * 100.0 / static_cast<double>(denom);
                char ebuf[96];
                std::snprintf(ebuf, sizeof(ebuf), "%s (%.1f%%)", exts[i].first.c_str(), pct);
                info.topExtensions.emplace_back(ebuf);
            }
            result.push_back(std::move(info));
        }
        return result;
    }

    // Balanced quota selector for mobile analyze: prevents non-directly-deletable /data/data app hogs
    // from crowding directly actionable /sdcard caches & junk out of the Top-N display list.
    static std::vector<CleanupFinding> selectDisplayFindings(
        const std::vector<CleanupFinding>& all,
        int topLimit,
        bool isAndroidRoot)
    {
        if (topLimit <= 0 || static_cast<int>(all.size()) <= topLimit) {
            return all;
        }
        const size_t limit = static_cast<size_t>(topLimit);
        if (!isAndroidRoot) {
            return std::vector<CleanupFinding>(all.begin(), all.begin() + limit);
        }

        std::vector<CleanupFinding> directBucket;
        std::vector<CleanupFinding> pkgBucket;
        directBucket.reserve(all.size());
        pkgBucket.reserve(all.size());
        for (const auto& f : all) {
            bool isPkgAdvisory = (f.actionability == "in_app_or_pm_clear" ||
                                  f.actionability == "uninstall_candidate" ||
                                  f.category == "android_app_data_hog" ||
                                  f.category == "android_dormant_heavy_app");
            if (isPkgAdvisory) pkgBucket.push_back(f);
            else directBucket.push_back(f);
        }

        // Reserve at least 65% of display slots for directly actionable /sdcard & clearable cache items
        size_t targetDirect = (std::max<size_t>)(1, (limit * 65 + 99) / 100);
        size_t takeDirect = (std::min)(directBucket.size(), targetDirect);
        size_t takePkg    = (std::min)(pkgBucket.size(), limit - takeDirect);
        if (takeDirect + takePkg < limit && takeDirect < directBucket.size()) {
            takeDirect = (std::min)(directBucket.size(), limit - takePkg);
        }

        std::vector<CleanupFinding> out;
        out.reserve(takeDirect + takePkg);
        out.insert(out.end(), directBucket.begin(), directBucket.begin() + takeDirect);
        out.insert(out.end(), pkgBucket.begin(), pkgBucket.begin() + takePkg);
        return out;
    }

    static std::string buildDiskstatsStaleWarning(const ScanSummary* summary) {
        if (!summary || !summary->diskstatsStale) return {};
        char wbuf[512];
        if (summary->diskstatsExceedsLiveDf && summary->diskstatsCacheAgeSec > 3600) {
            double hrs = static_cast<double>(summary->diskstatsCacheAgeSec) / 3600.0;
            std::snprintf(wbuf, sizeof(wbuf),
                "Android dumpsys diskstats cache is stale (~%.1f hours old) and exceeds live df used bytes by %s. Per-app /data totals lag recent cleanups (/sdcard is live; android_app_cache downgraded to [REVIEW]).",
                hrs, humanBytes(summary->diskstatsOverflowBytes).c_str());
            return wbuf;
        }
        if (summary->diskstatsExceedsLiveDf) {
            std::snprintf(wbuf, sizeof(wbuf),
                "Android dumpsys diskstats app totals exceed live df used bytes by %s (cache lags behind live df after recent cleanups). /sdcard tree sizes are live; android_app_cache downgraded to [REVIEW].",
                humanBytes(summary->diskstatsOverflowBytes).c_str());
            return wbuf;
        }
        if (summary->diskstatsCacheAgeSec > 3600) {
            double hrs = static_cast<double>(summary->diskstatsCacheAgeSec) / 3600.0;
            std::snprintf(wbuf, sizeof(wbuf),
                "Android dumpsys diskstats cache is stale (~%.1f hours old; OS refreshes /data/system/diskstats_cache.json only when idle+charging). Per-app /data totals may lag recent cleanups; /sdcard tree sizes are live.",
                hrs);
            return wbuf;
        }
        return "Android dumpsys diskstats cache may lag recent cleanups; /sdcard tree sizes are live.";
    }

    // 4. Smart Space Cleanup Diagnostic Analyzer (full untruncated inventory by default; pass -n N to cap)
    static void renderAnalyze(
        const FsNode* root,
        const RenderOptions& opts,
        std::ostream& out = std::cout,
        const ScanSummary* summary = nullptr,
        bool embedGuidanceAndTelemetry = true)
    {
        if (!root) return;
        bool hasHardLinks = (summary != nullptr && summary->hardLinksDeduped > 0);
        bool dsExceedsLiveDf = (summary != nullptr && summary->diskstatsExceedsLiveDf);
        std::vector<CleanupFinding> protectedPaths;
        std::vector<CleanupFinding> osManagedPaths;
        auto findings = collectDiagnosticCandidates(root, hasHardLinks, &protectedPaths, dsExceedsLiveDf, &osManagedPaths);

        const bool isAndroidRoot = isAndroidRootNode(root);

        int64_t safeSum = 0;
        int64_t reviewSum = 0;
        int64_t protectedSum = 0;
        int64_t osManagedSum = 0;
        std::unordered_set<const FsNode*> reviewNodes;
        for (const auto& f : findings) {
            if (f.tier == "SAFE") {
                safeSum += f.node->allocatedBytes;
            } else {
                reviewSum += f.node->allocatedBytes;
                reviewNodes.insert(f.node);
            }
        }
        // Prevent double-counting when a SAFE child (e.g. MicroMsg\xlog) lives inside a REVIEW parent (MicroMsg)
        if (!reviewNodes.empty()) {
            for (const auto& f : findings) {
                if (f.tier != "SAFE") continue;
                for (const FsNode* p = f.node->parent; p != nullptr; p = p->parent) {
                    if (reviewNodes.count(p) > 0) {
                        reviewSum = (std::max)(int64_t(0), reviewSum - f.node->allocatedBytes);
                        break;
                    }
                }
            }
        }
        for (const auto& p : protectedPaths) {
            protectedSum += p.node->allocatedBytes;
        }
        // Avoid double-counting installed_application children inside installed_software_root / WindowsApps in osManagedSum
        std::unordered_set<const FsNode*> osManagedSet;
        osManagedSet.reserve(osManagedPaths.size() * 2 + 8);
        for (const auto& o : osManagedPaths) osManagedSet.insert(o.node);
        for (const auto& o : osManagedPaths) {
            bool hasOsAncestor = false;
            for (const FsNode* p = o.node->parent; p != nullptr; p = p->parent) {
                if (osManagedSet.count(p) > 0) { hasOsAncestor = true; break; }
            }
            if (!hasOsAncestor) osManagedSum += o.node->allocatedBytes;
        }

        size_t unclassifiedLimit = (opts.topLimit > 0) ? static_cast<size_t>(opts.topLimit) : 0;
        auto unclassifiedDirs = collectUnclassifiedHeavyDirs(root, findings, protectedPaths, osManagedPaths, isAndroidRoot, unclassifiedLimit);

        bool isMtpRoot = wideStartsWithIgnoreCaseAscii(root->name, L"[mtp:") ||
                         wideStartsWithIgnoreCaseAscii(root->name, L"[wpd:");
        int64_t unaccountedPrivate = (isMtpRoot && root->isVolume()) ? root->unaccountedSystemBytes() : 0;

        auto displayFindings = selectDisplayFindings(findings, opts.topLimit, isAndroidRoot);

        std::string staleWarning = buildDiskstatsStaleWarning(summary);

        if (opts.jsonOutput) {
            out << "{\n  \"root\": \"" << escapeJson(wideToUtf8(root->fullPath())) << "\",\n"
                << "  \"totalAllocatedBytes\": " << root->allocatedBytes << ",\n"
                << "  \"totalLogicalBytes\": " << root->logicalBytes << ",\n"
                << "  \"safeReclaimableBytes\": " << safeSum << ",\n"
                << "  \"safeReclaimableFormatted\": \"" << humanBytes(safeSum) << "\",\n"
                << "  \"reviewReclaimableBytes\": " << reviewSum << ",\n"
                << "  \"reviewReclaimableFormatted\": \"" << humanBytes(reviewSum) << "\",\n"
                << "  \"protectedPersonalBytes\": " << protectedSum << ",\n"
                << "  \"protectedPersonalFormatted\": \"" << humanBytes(protectedSum) << "\",\n"
                << "  \"osManagedBytes\": " << osManagedSum << ",\n"
                << "  \"osManagedFormatted\": \"" << humanBytes(osManagedSum) << "\",\n"
                << "  \"totalCandidatesCount\": " << findings.size() << ",\n"
                << "  \"returnedCandidatesCount\": " << displayFindings.size() << ",\n";
            if (!staleWarning.empty()) {
                out << "  \"diskstatsStale\": true,\n";
                if (summary->diskstatsCacheAgeSec >= 0) {
                    out << "  \"diskstatsCacheAgeSec\": " << summary->diskstatsCacheAgeSec << ",\n";
                }
                if (summary->diskstatsExceedsLiveDf) {
                    out << "  \"diskstatsExceedsLiveDf\": true,\n"
                        << "  \"diskstatsOverflowBytes\": " << summary->diskstatsOverflowBytes << ",\n";
                }
                out << "  \"diskstatsWarning\": \"" << escapeJson(staleWarning) << "\",\n";
            }
            if (summary && summary->crossPartitionDedupBytes > 0) {
                out << "  \"crossPartitionDedupBytes\": " << summary->crossPartitionDedupBytes << ",\n"
                    << "  \"crossPartitionDedupFormatted\": \"" << humanBytes(summary->crossPartitionDedupBytes) << "\",\n";
            }
            if (unaccountedPrivate > 1024LL * 1024 * 1024) {
                out << "  \"unaccountedPrivateBytes\": " << unaccountedPrivate << ",\n"
                    << "  \"unaccountedPrivateFormatted\": \"" << humanBytes(unaccountedPrivate) << "\",\n"
                    << "  \"visibilityNote\": \"No-ADB MTP mode can only access shared user storage (/sdcard). "
                    << humanBytes(unaccountedPrivate)
                    << " resides in private Android /data/data & /data/app partitions (or deeper unscanned folders). Switch to ADB mode ('adb:0') for 100% per-app data & cache visibility.\",\n";
            }
            out << "  \"candidates\": [\n";
            for (size_t i = 0; i < displayFindings.size(); ++i) {
                const auto& f = displayFindings[i];
                std::wstring fullP = f.node->fullPath();
                std::string act = f.actionability.empty() ? "direct_delete" : f.actionability;
                out << "    {\"tier\": \"" << f.tier << "\", \"category\": \"" << f.category
                    << "\", \"actionability\": \"" << escapeJson(act)
                    << "\", \"reason\": \"" << escapeJson(f.rationale) << "\"";
                if (!f.safetyHint.empty()) {
                    out << ", \"safetyHint\": \"" << escapeJson(f.safetyHint) << "\"";
                }
                out << ", \"type\": \"" << (f.node->isFile() ? "file" : "directory")
                    << "\", \"allocatedBytes\": " << f.node->allocatedBytes
                    << ", \"allocatedFormatted\": \"" << humanBytes(f.node->allocatedBytes)
                    << "\", \"modified\": \"" << formatDateYMD(f.node->modifiedAt)
                    << "\", \"path\": \"" << escapeJson(wideToUtf8(fullP))
                    << "\", \"fileUri\": \"" << escapeJson(pathToFileUri(fullP)) << "\"}"
                    << (i + 1 < displayFindings.size() ? "," : "") << "\n";
            }
            out << "  ],\n  \"protectedPaths\": [\n";
            for (size_t i = 0; i < protectedPaths.size(); ++i) {
                const auto& p = protectedPaths[i];
                std::wstring fullP = p.node->fullPath();
                out << "    {\"tier\": \"PROTECTED\", \"category\": \"" << p.category
                    << "\", \"reason\": \"" << escapeJson(p.rationale)
                    << "\", \"allocatedBytes\": " << p.node->allocatedBytes
                    << ", \"allocatedFormatted\": \"" << humanBytes(p.node->allocatedBytes)
                    << "\", \"path\": \"" << escapeJson(wideToUtf8(fullP)) << "\"}"
                    << (i + 1 < protectedPaths.size() ? "," : "") << "\n";
            }
            out << "  ],\n  \"osManagedPaths\": [\n";
            for (size_t i = 0; i < osManagedPaths.size(); ++i) {
                const auto& o = osManagedPaths[i];
                std::wstring fullP = o.node->fullPath();
                out << "    {\"tier\": \"OS_MANAGED\", \"category\": \"" << o.category
                    << "\", \"actionability\": \"" << escapeJson(o.actionability)
                    << "\", \"reason\": \"" << escapeJson(o.rationale)
                    << "\", \"safetyHint\": \"" << escapeJson(o.safetyHint)
                    << "\", \"allocatedBytes\": " << o.node->allocatedBytes
                    << ", \"allocatedFormatted\": \"" << humanBytes(o.node->allocatedBytes)
                    << "\", \"path\": \"" << escapeJson(wideToUtf8(fullP)) << "\"}"
                    << (i + 1 < osManagedPaths.size() ? "," : "") << "\n";
            }
            out << "  ],\n  \"topUnclassifiedDirs\": [\n";
            for (size_t i = 0; i < unclassifiedDirs.size(); ++i) {
                const auto& u = unclassifiedDirs[i];
                std::wstring fullP = u.node->fullPath();
                out << "    {\"allocatedBytes\": " << u.node->allocatedBytes
                    << ", \"logicalBytes\": " << u.node->logicalBytes
                    << ", \"allocatedFormatted\": \"" << humanBytes(u.node->allocatedBytes)
                    << "\", \"filesCount\": " << u.filesCount
                    << ", \"dirsCount\": " << u.dirsCount
                    << ", \"modified\": \"" << formatDateYMD(u.latestModified)
                    << "\", \"topExtensions\": [";
                for (size_t k = 0; k < u.topExtensions.size(); ++k) {
                    if (k > 0) out << ", ";
                    out << "\"" << escapeJson(u.topExtensions[k]) << "\"";
                }
                out << "], \"path\": \"" << escapeJson(wideToUtf8(fullP))
                    << "\", \"fileUri\": \"" << escapeJson(pathToFileUri(fullP)) << "\"}"
                    << (i + 1 < unclassifiedDirs.size() ? "," : "") << "\n";
            }
            out << "  ]";
            if (embedGuidanceAndTelemetry) {
                emitAiGuidanceJson(isAndroidRoot, out, 2);
                emitTelemetryJson(summary, out, 2);
            }
            out << "\n}\n";
            return;
        }

        out << "================================================================================\n";
        out << " AllocSight - Smart Space Cleanup Diagnostic\n";
        out << " Scanned Root            : " << wideToUtf8(root->fullPath()) << " [" << humanBytes(root->allocatedBytes) << "]\n";
        out << " Safe-to-Clean Estimate  : " << humanBytes(safeSum) << "\n";
        out << " Review-Needed Estimate  : " << humanBytes(reviewSum) << "\n";
        if (protectedSum > 0) {
            out << " Protected Personal Data : " << humanBytes(protectedSum) << " (Guarded — excluded from cleanup)\n";
        }
        if (osManagedSum > 0) {
            out << " OS-Managed / Apps Space : " << humanBytes(osManagedSum) << " (System/installed stores — OS tools only)\n";
        }
        if (summary && summary->crossPartitionDedupBytes > 0) {
            out << " Cross-Partition Dedup   : Deducted " << humanBytes(summary->crossPartitionDedupBytes)
                << " of /sdcard/Android/* from /data app totals (0 double-count)\n";
        }
        if (findings.size() > displayFindings.size()) {
            out << " Candidates Shown        : " << displayFindings.size() << " of " << findings.size()
                << " (pass -n 0 to list all)\n";
        }
        out << "================================================================================\n";

        if (!staleWarning.empty()) {
            out << " [WARNING - Stale Cache] : " << staleWarning << "\n";
        }
        if (root->isVolume() && root->volumeTotalBytes > 0) {
            int64_t totalCap = root->volumeTotalBytes;
            int64_t freeSpc = root->volumeFreeBytes;
            int64_t pctFree = (totalCap > 0) ? (freeSpc * 100 / totalCap) : 0;
            out << " Volume Capacity         : " << humanBytes(totalCap)
                << " | Free: " << humanBytes(freeSpc) << " (" << pctFree << "% free)\n";
            if (unaccountedPrivate > 1024LL * 1024 * 1024) {
                out << " [MTP Visibility Note]   : " << humanBytes(unaccountedPrivate)
                    << " is inside private Android /data/data & /data/app partitions (OS-hidden over MTP).\n"
                    << "                           Run without '--scan-depth' for full /sdcard depth, or use ADB mode ('adb:0') for 100% app breakdown.\n";
            }
        }
        if (displayFindings.empty()) {
            out << " No cleanup candidates exceeding thresholds were found in this path.\n";
        } else {
            bool emittedPkgDivider = false;
            for (size_t i = 0; i < displayFindings.size(); ++i) {
                const auto& f = displayFindings[i];
                bool isPkgAdvisory = (f.actionability == "in_app_or_pm_clear" || f.actionability == "uninstall_candidate");
                if (isAndroidRoot && isPkgAdvisory && !emittedPkgDivider) {
                    emittedPkgDivider = true;
                    out << "\n--- Package-Level /data Advisory (Non-Root: In-App Cleanup / Uninstall Only) ---\n";
                }
                char buf[128];
                std::snprintf(buf, sizeof(buf), "[%-6s] %11s  %-26s  ",
                    f.tier.c_str(), humanBytes(f.node->allocatedBytes).c_str(), f.category.c_str());
                out << buf << wideToUtf8(f.node->fullPath()) << "\n"
                    << "         Reason: " << f.rationale << " (Modified: " << formatDateYMD(f.node->modifiedAt) << ")\n";
                if (!f.safetyHint.empty()) {
                    out << "         Safety: " << f.safetyHint << "\n";
                }
            }
        }
        if (!osManagedPaths.empty()) {
            out << "\n--- OS-Managed Stores & Installed Programs (Informational — Use Official OS Tools Only) ---\n";
            for (const auto& o : osManagedPaths) {
                char buf[128];
                std::snprintf(buf, sizeof(buf), "[OS-MGD ] %10s  %-26s  ",
                    humanBytes(o.node->allocatedBytes).c_str(), o.category.c_str());
                out << buf << wideToUtf8(o.node->fullPath()) << "\n"
                    << "          Note: " << o.rationale << " | " << o.safetyHint << "\n";
            }
        }
        if (!unclassifiedDirs.empty()) {
            out << "\n--- Top Unclassified Heavy Directories (Full Visibility for AI / Manual Inspection) ---\n";
            for (const auto& u : unclassifiedDirs) {
                char buf[128];
                std::snprintf(buf, sizeof(buf), "[UNCLSF ] %10s  %6llu files  %-10s  ",
                    humanBytes(u.node->allocatedBytes).c_str(),
                    static_cast<unsigned long long>(u.filesCount),
                    formatDateYMD(u.latestModified).c_str());
                out << buf << wideToUtf8(u.node->fullPath());
                if (!u.topExtensions.empty()) {
                    out << "  [Exts: ";
                    for (size_t k = 0; k < u.topExtensions.size(); ++k) {
                        if (k > 0) out << ", ";
                        out << u.topExtensions[k];
                    }
                    out << "]";
                }
                out << "\n";
            }
        }
        if (!protectedPaths.empty()) {
            out << "\n--- Protected Personal Directories (Guarded from AI Auto-Cleanup) ---\n";
            for (const auto& p : protectedPaths) {
                char buf[128];
                std::snprintf(buf, sizeof(buf), "[PROTECT] %10s  %-26s  ",
                    humanBytes(p.node->allocatedBytes).c_str(), p.category.c_str());
                out << buf << wideToUtf8(p.node->fullPath()) << "\n"
                    << "          Reason: " << p.rationale << "\n";
            }
        }
        if (embedGuidanceAndTelemetry) {
            emitAiGuidanceText(isAndroidRoot, out);
        }
    }

    // 6. Single-Pass Full Untruncated AI Audit (`allocsight audit <path> -j`):
    // Combines Volume + Tree (untruncated children per level) + Full Categories/Exts + Heavy Files & Dirs
    // + Full 3-Tier Diagnostics + OS-Managed Breakdown (incl. per-app Program Files) + Unclassified Heavy Dirs
    // + Embedded AI High-Risk Safety Guidance + Full Completeness Telemetry in ONE scan!
    static void renderAudit(
        const FsNode* root,
        const QueryFilter& filter,
        const RenderOptions& opts,
        const VolumeMetrics& volInfo,
        std::ostream& out = std::cout,
        const ScanSummary* summary = nullptr)
    {
        if (!root) return;
        const bool isAndroid = isAndroidRootNode(root);
        if (!opts.jsonOutput) {
            renderTree(root, opts, out, summary);
            out << "\n";
            renderCategories(root, filter, opts, out, summary);
            out << "\n=== Largest Files ===\n";
            RenderOptions tfOpts = opts;
            tfOpts.filesOnly = true;
            tfOpts.dirsOnly = false;
            if (tfOpts.topLimit == 0 && tfOpts.minBytes == 0) {
                tfOpts.minBytes = isAndroid ? (10LL * 1024 * 1024) : (50LL * 1024 * 1024);
            }
            renderTop(root, tfOpts, out, summary);
            out << "\n";
            renderAnalyze(root, opts, out, summary, true);
            return;
        }

        int64_t rootTotal = metricBytes(root, opts.useLogical);
        std::unordered_map<const FsNode*, DirRollup> rollupMap;
        computeDirRollupMap(root, 0, opts.maxDepth, rollupMap);

        out << "{\n";
        out << "  \"root\": \"" << escapeJson(wideToUtf8(root->fullPath())) << "\",\n";
        out << "  \"volume\": {\n"
            << "    \"fileSystem\": \"" << escapeJson(volInfo.fileSystemName.empty() ? "UNKNOWN" : volInfo.fileSystemName) << "\",\n"
            << "    \"clusterBytes\": " << volInfo.clusterBytes << ",\n"
            << "    \"totalCapacityBytes\": " << root->volumeTotalBytes << ",\n"
            << "    \"freeBytes\": " << root->volumeFreeBytes << ",\n"
            << "    \"allocatedBytes\": " << root->allocatedBytes << ",\n"
            << "    \"logicalBytes\": " << root->logicalBytes << ",\n"
            << "    \"unaccountedSystemBytes\": " << root->unaccountedSystemBytes() << "\n"
            << "  },\n";

        out << "  \"tree\": {\n";
        emitNodeJson(root, 0, opts, rootTotal, 4, out, root->fullPath(), &rollupMap);
        out << "\n  },\n";

        // Full categories & ALL extensions (untruncated unless -n was passed)
        {
            RenderOptions catOpts = opts;
            catOpts.jsonOutput = true;
            std::ostringstream catOss;
            renderCategories(root, filter, catOpts, catOss, nullptr);
            out << "  \"breakdown\": " << trimJsonOuterObject(catOss.str()) << ",\n";
        }

        // All heavy files (>= 50 MB PC / >= 10 MB Mobile when -n 0 & -m 0, or exact -n / -m if specified)
        {
            RenderOptions fOpts = opts;
            fOpts.filesOnly = true;
            fOpts.dirsOnly = false;
            fOpts.jsonOutput = true;
            if (fOpts.topLimit == 0 && fOpts.minBytes == 0) {
                fOpts.minBytes = isAndroid ? (10LL * 1024 * 1024) : (50LL * 1024 * 1024);
            }
            std::ostringstream fOss;
            renderTop(root, fOpts, fOss, summary);
            out << "  \"topFiles\": " << extractJsonArrayField(fOss.str(), "\"items\":") << ",\n";
        }

        // All heavy directories (>= 50 MB PC / >= 10 MB Mobile when -n 0 & -m 0, or exact -n / -m if specified)
        {
            RenderOptions dOpts = opts;
            dOpts.filesOnly = false;
            dOpts.dirsOnly = true;
            dOpts.jsonOutput = true;
            if (dOpts.topLimit == 0 && dOpts.minBytes == 0) {
                dOpts.minBytes = isAndroid ? (10LL * 1024 * 1024) : (50LL * 1024 * 1024);
            }
            std::ostringstream dOss;
            renderTop(root, dOpts, dOss, summary);
            out << "  \"topDirs\": " << extractJsonArrayField(dOss.str(), "\"items\":") << ",\n";
        }

        // Full untruncated 3-tier diagnostics + OS-managed stores + unclassified heavy dirs
        {
            RenderOptions anOpts = opts;
            anOpts.jsonOutput = true;
            std::ostringstream anOss;
            renderAnalyze(root, anOpts, anOss, summary, /*embedGuidanceAndTelemetry=*/false);
            out << "  \"diagnostics\": " << trimJsonOuterObject(anOss.str());
        }

        emitAiGuidanceJson(isAndroid, out, 2);
        emitTelemetryJson(summary, out, 2);
        out << "\n}\n";
    }

    // 7. Full Raw Untruncated NDJSON / JSONL Stream Export (`allocsight dump <path> [-o scan.jsonl]`):
    // Streams 100% of every scanned directory and file in the entire tree with ZERO truncation & O(1) extra RAM!
    static void renderDump(
        const FsNode* root,
        const RenderOptions& opts,
        const VolumeMetrics& volInfo,
        std::ostream& out = std::cout,
        const ScanSummary* summary = nullptr)
    {
        if (!root) return;
        const bool isAndroid = isAndroidRootNode(root);

        // Line 1: self-contained header object (volume + embedded aiGuidance + full telemetry)
        std::ostringstream hdr;
        hdr << "{\"recordType\":\"header\",\"root\":\"" << escapeJson(wideToUtf8(root->fullPath())) << "\""
            << ",\"volume\":{\"fileSystem\":\"" << escapeJson(volInfo.fileSystemName.empty() ? "UNKNOWN" : volInfo.fileSystemName) << "\""
            << ",\"clusterBytes\":" << volInfo.clusterBytes
            << ",\"totalCapacityBytes\":" << root->volumeTotalBytes
            << ",\"freeBytes\":" << root->volumeFreeBytes
            << ",\"allocatedBytes\":" << root->allocatedBytes
            << ",\"logicalBytes\":" << root->logicalBytes
            << ",\"unaccountedSystemBytes\":" << root->unaccountedSystemBytes() << "}";
        emitAiGuidanceJson(isAndroid, hdr, 0);
        emitTelemetryJson(summary, hdr, 0);
        hdr << "}";
        std::string hdrLine = hdr.str();
        std::string compactHdr;
        compactHdr.reserve(hdrLine.size());
        bool inStr = false, esc = false;
        for (char c : hdrLine) {
            if (inStr) {
                compactHdr.push_back(c);
                if (esc) esc = false;
                else if (c == '\\') esc = true;
                else if (c == '"') inStr = false;
            } else {
                if (c == '\n' || c == '\r') continue;
                if (c == '"') inStr = true;
                compactHdr.push_back(c);
            }
        }
        out << compactHdr << "\n";

        // Stream EVERY directory & file in DFS order with zero truncation (respecting optional -m / --files / --folders)
        auto emitStreamNode = [&](auto& self, const FsNode* n, const std::wstring& fullP) -> void {
            bool eligible = true;
            if (opts.filesOnly && !n->isFile()) eligible = false;
            if (opts.dirsOnly && !n->isContainer()) eligible = false;
            if (eligible && opts.minBytes > 0 && metricBytes(n, opts.useLogical) < opts.minBytes) eligible = false;

            if (eligible) {
                out << "{\"recordType\":\"node\",\"type\":\""
                    << (n->isVolume() ? "volume" : (n->isDirectory() ? "directory" : "file"))
                    << "\",\"allocatedBytes\":" << n->allocatedBytes
                    << ",\"logicalBytes\":" << n->logicalBytes
                    << ",\"created\":\"" << formatDateYMD(n->createdAt)
                    << "\",\"modified\":\"" << formatDateYMD(n->modifiedAt)
                    << "\",\"accessed\":\"" << formatDateYMD(n->accessedAt) << "\"";
                const char* dtag = diagTagToString(n->diagTag);
                if (dtag && *dtag) {
                    out << ",\"diagTag\":\"" << dtag << "\"";
                }
                emitFlagsJsonField(n, out);
                out << ",\"path\":\"" << escapeJson(wideToUtf8(fullP)) << "\"}\n";
            }

            if (n->isContainer()) {
                for (const auto& c : n->children) {
                    std::wstring childPath = (fullP.empty() || fullP.back() == L'\\')
                        ? (fullP + std::wstring(c->name))
                        : (fullP + L"\\" + std::wstring(c->name));
                    self(self, c, childPath);
                }
            }
        };
        emitStreamNode(emitStreamNode, root, root->fullPath());
    }

    // 5. Generate Clickable Markdown Cleanup Report (`allocsight report <path> -o report.md`)
    static void renderMarkdownReport(const FsNode* root, const RenderOptions& opts, std::ostream& out = std::cout, const ScanSummary* summary = nullptr) {
        if (!root) return;
        bool hasHardLinks = (summary != nullptr && summary->hardLinksDeduped > 0);
        bool dsExceedsLiveDf = (summary != nullptr && summary->diskstatsExceedsLiveDf);
        std::vector<CleanupFinding> protectedList;
        auto findings = collectDiagnosticCandidates(root, hasHardLinks, &protectedList, dsExceedsLiveDf);

        int64_t safeSum = 0;
        int64_t reviewSum = 0;
        int64_t protectedSum = 0;
        std::vector<CleanupFinding> safeList, reviewList;
        std::unordered_set<const FsNode*> reviewNodes;
        for (const auto& f : findings) {
            if (f.tier == "SAFE") {
                safeSum += f.node->allocatedBytes;
                safeList.push_back(f);
            } else {
                reviewSum += f.node->allocatedBytes;
                reviewList.push_back(f);
                reviewNodes.insert(f.node);
            }
        }
        if (!reviewNodes.empty()) {
            for (const auto& f : safeList) {
                for (const FsNode* p = f.node->parent; p != nullptr; p = p->parent) {
                    if (reviewNodes.count(p) > 0) {
                        reviewSum = (std::max)(int64_t(0), reviewSum - f.node->allocatedBytes);
                        break;
                    }
                }
            }
        }
        for (const auto& p : protectedList) {
            protectedSum += p.node->allocatedBytes;
        }

        std::wstring rootP = root->fullPath();
        out << "# AllocSight Disk Allocation & Space Reclamation Report\n\n";
        out << "- **Target Path**: [" << wideToUtf8(rootP) << "](" << pathToFileUri(rootP) << ")\n";
        out << "- **Allocated Space**: `" << humanBytes(root->allocatedBytes) << "` (Logical Size: `" << humanBytes(root->logicalBytes) << "`)\n";
        if (root->isVolume() && root->volumeTotalBytes > 0) {
            out << "- **Volume Capacity**: `" << humanBytes(root->volumeTotalBytes) << "` | **Free Space**: `" << humanBytes(root->volumeFreeBytes) << "`\n";
        }
        out << "- **Safe-to-Reclaim Estimate (`[SAFE]`)**: **`" << humanBytes(safeSum) << "`**\n";
        out << "- **Review-Required Estimate (`[REVIEW]`)**: **`" << humanBytes(reviewSum) << "`**\n";
        if (protectedSum > 0) {
            out << "- **Protected Personal Data (`[PROTECTED]`)**: **`" << humanBytes(protectedSum) << "`** _(Guarded — excluded from cleanup)_\n";
        }
        if (summary && summary->crossPartitionDedupBytes > 0) {
            out << "- **Cross-Partition Deduplication**: Deducted `" << humanBytes(summary->crossPartitionDedupBytes)
                << "` of `/sdcard/Android/*` from `/data` app totals (zero double-counting)\n";
        }
        std::string mdStaleWarn = buildDiskstatsStaleWarning(summary);
        if (!mdStaleWarn.empty()) {
            out << "\n> **WARNING (Stale Android Cache)**: " << mdStaleWarn << "\n";
        }
        out << "\n";

        const bool isAndroidRoot = wideStartsWithIgnoreCaseAscii(root->name, L"Android:") ||
                                   wideStartsWithIgnoreCaseAscii(root->name, L"/sdcard") ||
                                   wideStartsWithIgnoreCaseAscii(root->name, L"[Public User Storage") ||
                                   wideStartsWithIgnoreCaseAscii(root->name, L"[wpd:") ||
                                   wideStartsWithIgnoreCaseAscii(root->name, L"[mtp:");
        auto displayReview = selectDisplayFindings(reviewList, opts.topLimit, isAndroidRoot);

        auto emitTable = [&](const std::string& title, const std::vector<CleanupFinding>& list) {
            out << "## " << title << "\n\n";
            if (list.empty()) {
                out << "_No items exceeding diagnostic thresholds were detected._\n\n";
                return;
            }
            out << "| # | Path (Direct File URI) | Allocated | Category | Diagnostic Rationale & Safety Guidance |\n";
            out << "| :---: | :--- | :---: | :---: | :--- |\n";
            size_t lim = (opts.topLimit > 0 && static_cast<int>(list.size()) > opts.topLimit)
                ? static_cast<size_t>(opts.topLimit) : list.size();
            for (size_t i = 0; i < lim; ++i) {
                const auto& f = list[i];
                std::wstring fullP = f.node->fullPath();
                std::wstring parentP = f.node->parentPath();
                out << "| " << (i + 1) << " | ";
                if (f.node->isDirectory()) {
                    out << "[`[DIR]` " << wideToUtf8(fullP) << "](" << pathToFileUri(fullP) << ")";
                    if (!parentP.empty()) {
                        out << "<br>Parent: [" << wideToUtf8(parentP) << "](" << pathToFileUri(parentP) << ")";
                    }
                } else {
                    if (!parentP.empty()) {
                        out << "Dir: [" << wideToUtf8(parentP) << "](" << pathToFileUri(parentP) << ")<br>";
                    }
                    out << "[`[FILE]` " << wideToUtf8(f.node->name) << "](" << pathToFileUri(fullP) << ")";
                }
                out << " | **" << humanBytes(f.node->allocatedBytes) << "** | `" << f.category
                    << "` | " << f.rationale << " (`" << formatDateYMD(f.node->modifiedAt) << "`)";
                if (!f.safetyHint.empty()) {
                    out << "<br>_Safety: " << f.safetyHint << "_";
                }
                out << " |\n";
            }
            out << "\n";
        };

        emitTable("1. Safe-to-Clean Candidates (Caches, Thumbnails, Temp Directories, Orphaned OBBs & Logs)", safeList);
        emitTable("2. Review-Required Candidates (Recycle Bins, Messenger Media, Installers, Debug Dumps & Package Advisory)", displayReview);
        if (!protectedList.empty()) {
            emitTable("3. Protected Personal Directories (Guarded — DO NOT Auto-Delete)", protectedList);
        }
        out << "## AI Risk & Cleanup Safety Guidance\n\n";
        if (isAndroidRoot) {
            out << "- **DO NOT auto-delete**: `DCIM/Camera`, `CallRecord`/`Recordings`, `Documents`, device backups, or `[system]` pre-installed packages.\n";
            out << "- **Non-root `/data/data`**: NEVER run `adb shell pm clear` without explicit user consent (logs out & permanently wipes chat history/drafts).\n";
            out << "- **SQLite Thumbnails (`thumbdb` / `.thumbnails`)**: ALWAYS run `adb shell am force-stop <gallery_pkg>` BEFORE deleting.\n";
            out << "- **Post-cleanup verification**: Pass `--no-cache` to bypass the 180s snapshot cache.\n\n";
        } else {
            out << "- **DO NOT manually delete OS stores**: `Windows\\WinSxS` (use `dism /Online /Cleanup-Image /StartComponentCleanup`), `Windows\\Installer`, `Package Cache`, `InstallerCache`, `System32`, `Recovery`, `System Volume Information` (use `vssadmin`), `hiberfil.sys` (use `powercfg /h off`), or `Program Files*` / `WindowsApps` (uninstall via Windows Settings / `winget`).\n";
            out << "- **Windows Delivery Optimization (`DeliveryOptimization\\Cache`)**: Stop `DoSvc` (`net stop DoSvc`) or use Storage Sense before deleting locked files.\n";
            out << "- **`$Recycle.Bin` under Admin mode**: May contain multiple user SID subfolders that `Clear-RecycleBin` skips.\n";
            out << "- **Cloud placeholders (`cloud_placeholder`)**: Occupy `0 B` locally.\n\n";
        }
    }

private:
    static void gatherNodes(
        const FsNode* node,
        std::vector<const FsNode*>& out,
        bool filesOnly,
        bool dirsOnly,
        bool isRoot,
        int64_t minBytes = 0,
        bool useLogical = false,
        bool hasHardLinks = false,
        bool hlFlagReliable = true
    ) {
        if (!isRoot) {
            int64_t sz = metricBytes(node, useLogical);
            if (sz >= minBytes) {
                if (filesOnly && node->isFile()) out.push_back(node);
                else if (dirsOnly && node->isDirectory()) out.push_back(node);
                else if (!filesOnly && !dirsOnly) out.push_back(node);
            }
        }
        for (const auto& c : node->children) {
            if (c->isContainer()) {
                bool canPruneChild = useLogical || !hasHardLinks || (hlFlagReliable && !c->hasHardLinkInSubtree);
                if (canPruneChild && minBytes > 0 && metricBytes(c, useLogical) < minBytes) continue;
                gatherNodes(c, out, filesOnly, dirsOnly, false, minBytes, useLogical, hasHardLinks, hlFlagReliable);
            } else if (!dirsOnly) {
                if (metricBytes(c, useLogical) >= minBytes) {
                    out.push_back(c);
                }
            }
        }
    }

    static void emitTreeLevel(
        const FsNode* parent,
        const std::string& prefix,
        int curDepth,
        const RenderOptions& opts,
        int64_t rootTotal,
        std::ostream& out
    ) {
        if (opts.maxDepth >= 0 && curDepth > opts.maxDepth) return;

        std::vector<const FsNode*> sorted;
        for (const auto& c : parent->children) {
            if (opts.filesOnly && !c->isFile() && !c->isContainer()) continue;
            if (opts.dirsOnly && !c->isContainer()) continue;
            if (metricBytes(c, opts.useLogical) < opts.minBytes) continue;
            sorted.push_back(c);
        }

        std::sort(sorted.begin(), sorted.end(), [&](const FsNode* a, const FsNode* b) {
            return metricBytes(a, opts.useLogical) > metricBytes(b, opts.useLogical);
        });

        size_t totalCount = sorted.size();
        size_t limit = (opts.topLimit > 0 && static_cast<int>(totalCount) > opts.topLimit)
            ? static_cast<size_t>(opts.topLimit) : totalCount;

        for (size_t i = 0; i < limit; ++i) {
            const auto* child = sorted[i];
            bool isLast = (i + 1 == limit) && (limit == totalCount);
            int64_t sz = metricBytes(child, opts.useLogical);
            double pct = (rootTotal > 0) ? (static_cast<double>(sz) * 100.0 / static_cast<double>(rootTotal)) : 0.0;

            out << prefix << (isLast ? "`-- " : "|-- ")
                << "[" << std::setw(10) << humanBytes(sz) << " | "
                << std::fixed << std::setprecision(1) << std::setw(5) << pct << "% "
                << progressBar(pct, 12) << "] "
                << (child->isContainer() ? "[DIR] " : "")
                << wideToUtf8(child->name) << "\n";

            if (child->isContainer() && (opts.maxDepth < 0 || curDepth < opts.maxDepth)) {
                emitTreeLevel(child, prefix + (isLast ? "    " : "|   "), curDepth + 1, opts, rootTotal, out);
            }
        }
        if (limit < totalCount) {
            out << prefix << "`-- ... (" << (totalCount - limit) << " smaller items omitted)\n";
        }
    }

    static std::string trimJsonOuterObject(std::string s) {
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
        return s.empty() ? "{}" : s;
    }

    static std::string extractJsonArrayField(const std::string& jsonObj, const std::string& keyToken) {
        size_t kp = jsonObj.find(keyToken);
        if (kp == std::string::npos) return "[]";
        size_t lb = jsonObj.find('[', kp + keyToken.size());
        if (lb == std::string::npos) return "[]";
        int depth = 0;
        bool inStr = false;
        bool esc = false;
        for (size_t i = lb; i < jsonObj.size(); ++i) {
            char c = jsonObj[i];
            if (inStr) {
                if (esc) { esc = false; continue; }
                if (c == '\\') { esc = true; continue; }
                if (c == '"') inStr = false;
            } else {
                if (c == '"') inStr = true;
                else if (c == '[') ++depth;
                else if (c == ']') {
                    --depth;
                    if (depth == 0) return jsonObj.substr(lb, i - lb + 1);
                }
            }
        }
        return "[]";
    }

    static void emitNodeJson(
        const FsNode* n,
        int curDepth,
        const RenderOptions& opts,
        int64_t rootTotal,
        int indent,
        std::ostream& out,
        const std::wstring& currentFullPath = L"",
        const std::unordered_map<const FsNode*, DirRollup>* rollupMap = nullptr
    ) {
        std::string pad(indent, ' ');
        int64_t sz = metricBytes(n, opts.useLogical);
        double pct = (rootTotal > 0) ? (static_cast<double>(sz) * 100.0 / static_cast<double>(rootTotal)) : 0.0;
        std::wstring fullP = currentFullPath.empty() ? n->fullPath() : currentFullPath;
        FILETIME effMod = n->modifiedAt;
        const DirRollup* rup = nullptr;
        if (n->isContainer() && rollupMap) {
            auto it = rollupMap->find(n);
            if (it != rollupMap->end()) {
                rup = &it->second;
                if (fileTimeToTicks(rup->latestModified) > fileTimeToTicks(effMod)) {
                    effMod = rup->latestModified;
                }
            }
        }
        out << pad << "\"name\": \"" << escapeJson(wideToUtf8(n->name)) << "\",\n"
            << pad << "\"path\": \"" << escapeJson(wideToUtf8(fullP)) << "\",\n"
            << pad << "\"fileUri\": \"" << escapeJson(pathToFileUri(fullP)) << "\",\n"
            << pad << "\"type\": \"" << (n->isVolume() ? "volume" : (n->isDirectory() ? "directory" : "file")) << "\",\n"
            << pad << "\"allocatedBytes\": " << n->allocatedBytes << ",\n"
            << pad << "\"logicalBytes\": " << n->logicalBytes << ",\n"
            << pad << "\"allocatedFormatted\": \"" << humanBytes(n->allocatedBytes) << "\",\n"
            << pad << "\"percent\": " << std::fixed << std::setprecision(2) << pct << ",\n"
            << pad << "\"modified\": \"" << formatDateYMD(effMod) << "\"";

        if (rup) {
            out << ",\n" << pad << "\"filesCount\": " << rup->filesCount
                << ",\n" << pad << "\"dirsCount\": " << rup->dirsCount;
        }
        auto nFlags = collectNodeFlags(n);
        if (!nFlags.empty()) {
            out << ",\n" << pad << "\"flags\": [";
            for (size_t i = 0; i < nFlags.size(); ++i) {
                if (i > 0) out << ", ";
                out << "\"" << nFlags[i] << "\"";
            }
            out << "]";
        }

        if (n->isContainer() && (opts.maxDepth < 0 || curDepth < opts.maxDepth) && !n->children.empty()) {
            std::vector<const FsNode*> sorted;
            for (const auto& c : n->children) {
                if (opts.filesOnly && !c->isFile() && !c->isContainer()) continue;
                if (opts.dirsOnly && !c->isContainer()) continue;
                if (metricBytes(c, opts.useLogical) >= opts.minBytes) {
                    sorted.push_back(c);
                }
            }
            std::sort(sorted.begin(), sorted.end(), [&](const FsNode* a, const FsNode* b) {
                return metricBytes(a, opts.useLogical) > metricBytes(b, opts.useLogical);
            });
            size_t totalMatching = sorted.size();
            int64_t omittedBytes = 0;
            size_t omittedCount = 0;
            if (opts.topLimit > 0 && static_cast<int>(sorted.size()) > opts.topLimit) {
                omittedCount = sorted.size() - static_cast<size_t>(opts.topLimit);
                for (size_t i = static_cast<size_t>(opts.topLimit); i < sorted.size(); ++i) {
                    omittedBytes += metricBytes(sorted[i], opts.useLogical);
                }
                sorted.resize(opts.topLimit);
            }

            if (omittedCount > 0) {
                out << ",\n" << pad << "\"omittedCount\": " << omittedCount
                    << ",\n" << pad << "\"omittedBytes\": " << omittedBytes
                    << ",\n" << pad << "\"totalMatchingChildren\": " << totalMatching;
            }

            if (!sorted.empty()) {
                out << ",\n" << pad << "\"children\": [\n";
                for (size_t i = 0; i < sorted.size(); ++i) {
                    out << pad << "  {\n";
                    std::wstring childPath = (fullP.empty() || fullP.back() == L'\\')
                        ? (fullP + std::wstring(sorted[i]->name))
                        : (fullP + L"\\" + std::wstring(sorted[i]->name));
                    emitNodeJson(sorted[i], curDepth + 1, opts, rootTotal, indent + 4, out, childPath, rollupMap);
                    out << "\n" << pad << "  }" << (i + 1 < sorted.size() ? "," : "") << "\n";
                }
                out << pad << "]";
            }
        }
    }
};

} // namespace allocsight
