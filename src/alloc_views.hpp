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
    int  topLimit    = 20;
    int64_t minBytes = 0;
    bool filesOnly   = false;
    bool dirsOnly    = false;
    bool useLogical  = false;
    bool jsonOutput  = false;
};

struct CleanupFinding {
    std::string category;
    std::string tier; // "SAFE" or "REVIEW"
    std::string rationale;
    const FsNode* node = nullptr;
};

class ReportEngine {
public:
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
            << pad << "  \"version\": \"1.2.0\",\n"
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
            << pad << "  \"backupPrivilege\": " << (summary->backupPrivilege ? "true" : "false") << ",\n"
            << pad << "  \"wasCancelled\": " << (summary->wasCancelled ? "true" : "false") << "\n"
            << pad << "}";
    }

    // 1. Hierarchical proportional tree view
    static void renderTree(const FsNode* root, const RenderOptions& opts, std::ostream& out = std::cout, const ScanSummary* summary = nullptr) {
        if (!root) return;
        int64_t rootTotal = metricBytes(root, opts.useLogical);
        if (opts.jsonOutput) {
            out << "{\n";
            emitNodeJson(root, 0, opts, rootTotal, 2, out, root->fullPath());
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

    // 2. Top-N largest files / directories (online min-heap + exact subtree pruning)
    static void renderTop(const FsNode* root, const RenderOptions& opts, std::ostream& out = std::cout, const ScanSummary* summary = nullptr) {
        if (!root) return;
        const bool canPrune = opts.useLogical || (summary == nullptr || summary->hardLinksDeduped == 0);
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
                        if (canPrune) {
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
            gatherNodes(root, items, opts.filesOnly, opts.dirsOnly, true, opts.minBytes, useLog, canPrune);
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
                    << ", \"modified\": \"" << formatDateYMD(n->modifiedAt) << "\""
                    << ", \"path\": \"" << escapeJson(wideToUtf8(fullP)) << "\""
                    << ", \"fileUri\": \"" << escapeJson(pathToFileUri(fullP)) << "\"}"
                    << (i + 1 < items.size() ? "," : "") << "\n";
            }
            out << "  ]";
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

    // Collect cleanup diagnostic candidates across the tree (zero-alloc wstring_view rules + small-subtree pruning)
    // Optionally collects vital user-content [PROTECTED] paths so AI agents never delete irreplaceable personal files.
    static std::vector<CleanupFinding> collectDiagnosticCandidates(
        const FsNode* root,
        bool hasHardLinks = false,
        std::vector<CleanupFinding>* outProtected = nullptr)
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
        const bool canPruneSmallDirs = (!hasHardLinks && !isAndroidRoot);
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

        auto inspectNode = [&](auto& self, const FsNode* n, bool isRoot, bool insideProtected, bool insideReview) -> void {
            std::wstring_view nameW = n->name;

            if (n->isDirectory()) {
                if (n->diagTag == NodeDiagTag::AndroidAppCache) {
                    for (const auto& ch : n->children) {
                        findings.push_back({"android_app_cache", "SAFE", "Application clearable runtime cache", ch});
                    }
                    return;
                }
                if (n->diagTag == NodeDiagTag::AndroidLeftover) {
                    for (const auto& ch : n->children) {
                        findings.push_back({"android_junk_logs", "SAFE", "Detected temporary or debug trace log file", ch});
                    }
                    return;
                }
                if (n->diagTag == NodeDiagTag::AndroidOrphanObb) {
                    findings.push_back({"android_orphan_obb", "SAFE", "Orphaned game OBB expansion folder from an UNINSTALLED app", n});
                    return;
                }
                if (n->diagTag == NodeDiagTag::AndroidOrphanApp) {
                    findings.push_back({"android_orphan_app_data", "REVIEW", "Leftover Android/data or media folder from an UNINSTALLED app (verify no exported user files)", n});
                    return;
                }
                if (n->diagTag == NodeDiagTag::AndroidAppData) {
                    if (n->allocatedBytes >= 500LL * 1024 * 1024) {
                        findings.push_back({"android_app_data_hog", "REVIEW", "Large app private data (chat records, offline media, local database)", n});
                    }
                }
                if (wideEqualsIgnoreCaseAscii(nameW, L"$recycle.bin") || wideEqualsIgnoreCaseAscii(nameW, L"recycler")) {
                    if (n->allocatedBytes > 0) {
                        findings.push_back({"recycle_bin", "SAFE", "Windows Recycle Bin contents", n});
                    }
                    return;
                }
                if (isAndroidRoot && n->allocatedBytes >= 1LL * 1024 * 1024 && (
                    wideEqualsIgnoreCaseAscii(nameW, L".recyclebinhw") ||
                    wideEqualsIgnoreCaseAscii(nameW, L".trash") ||
                    wideEqualsIgnoreCaseAscii(nameW, L".trashbin") ||
                    wideEqualsIgnoreCaseAscii(nameW, L".recycle") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"trashbin") ||
                    wideEqualsIgnoreCaseAscii(nameW, L".thumbnails") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"thumbnails") ||
                    wideEqualsIgnoreCaseAscii(nameW, L"thumbcache") ||
                    (wideEqualsIgnoreCaseAscii(nameW, L"thumb") && n->parent &&
                     wideEqualsIgnoreCaseAscii(n->parent->name, L".photoshare")))) {
                    findings.push_back({"mobile_trash_thumbnails", "SAFE", "Mobile recycle bin or regenerable gallery thumbnail cache (>= 1 MB)", n});
                    return;
                }

                // Detect [PROTECTED] personal data folders so neither AllocSight nor AI agents auto-delete vital user content
                if (!isRoot && !insideProtected) {
                    if (const char* protReason = isProtectedPersonalDir(n)) {
                        if (outProtected && n->allocatedBytes >= 1LL * 1024 * 1024) {
                            outProtected->push_back({"protected_personal_data", "PROTECTED", protReason, n});
                        }
                        insideProtected = true;
                    }
                }

                // Prune small subtrees (< 10 MB) on PC that cannot trigger any remaining directory or file threshold
                if (!isRoot && canPruneSmallDirs && n->allocatedBytes < kMinDiagBytes && n->diagTag == NodeDiagTag::None) {
                    return;
                }

                if (!insideProtected && n->allocatedBytes >= kCacheDirThreshold) {
                    if (wideEqualsIgnoreCaseAscii(nameW, L"temp") || wideEqualsIgnoreCaseAscii(nameW, L"tmp") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"_tmp") || wideEqualsIgnoreCaseAscii(nameW, L"cache") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"caches") || wideEqualsIgnoreCaseAscii(nameW, L"code_cache") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"dxcache") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"ota-artifacts") || wideEqualsIgnoreCaseAscii(nameW, L"squirreltemp") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"_cacache") || wideEqualsIgnoreCaseAscii(nameW, L"node_cache") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"pnpm-cache") || wideEqualsIgnoreCaseAscii(nameW, L"cachedextensionvsixs") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"crashpad") || wideEqualsIgnoreCaseAscii(nameW, L"crashdumps") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"shadercache") || wideEqualsIgnoreCaseAscii(nameW, L"gpucache") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"code cache") || wideEqualsIgnoreCaseAscii(nameW, L"htmlcache") ||
                        wideEqualsIgnoreCaseAscii(nameW, L".bu-chrome-profile") ||
                        (isAndroidRoot && (
                            wideEqualsIgnoreCaseAscii(nameW, L"image_cache") || wideEqualsIgnoreCaseAscii(nameW, L"img_cache") ||
                            wideEqualsIgnoreCaseAscii(nameW, L"video_cache") || wideEqualsIgnoreCaseAscii(nameW, L"glide_cache") ||
                            wideEqualsIgnoreCaseAscii(nameW, L"fresco_cache") || wideEqualsIgnoreCaseAscii(nameW, L"okhttp_cache") ||
                            wideEqualsIgnoreCaseAscii(nameW, L"exo_cache") || wideEqualsIgnoreCaseAscii(nameW, L"ad_cache") ||
                            wideEqualsIgnoreCaseAscii(nameW, L"adcache") || wideEqualsIgnoreCaseAscii(nameW, L"splash_ad") ||
                            wideEqualsIgnoreCaseAscii(nameW, L"xlog") || wideEqualsIgnoreCaseAscii(nameW, L"tlog") ||
                            wideEqualsIgnoreCaseAscii(nameW, L"flog") || wideEqualsIgnoreCaseAscii(nameW, L"msflogs") ||
                            wideEqualsIgnoreCaseAscii(nameW, L"wxacache") || wideEqualsIgnoreCaseAscii(nameW, L"bugly") ||
                            wideEqualsIgnoreCaseAscii(nameW, L"tombstones") || wideEqualsIgnoreCaseAscii(nameW, L"anr")))) {
                        findings.push_back({"safe_temp_cache", "SAFE",
                            isAndroidRoot ? "Mobile app cache / ad cache / debug log directory (>= 2 MB)"
                                          : "Cache / temporary / crash-dump directory (>= 10 MB)", n});
                        return;
                    }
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
                    findings.push_back({"mobile_app_media_cache", "REVIEW", "Messenger/social app saved media or cached files (>= 50 MB) — review before clearing", n});
                    insideReview = true; // Still inspect inside for specific SAFE junk logs/caches, but don't double-flag REVIEW children
                }
                if (!insideProtected && n->allocatedBytes >= 20LL * 1024 * 1024 &&
                    (wideStartsWithIgnoreCaseAscii(nameW, L"codex-runtime-install-") ||
                     wideStartsWithIgnoreCaseAscii(nameW, L"edge-profile"))) {
                    findings.push_back({"orphan_staging", "SAFE", "Orphaned runtime staging or automation browser profile", n});
                    return;
                }
                if (!insideProtected && n->allocatedBytes >= 50LL * 1024 * 1024) {
                    if (nameW.find(L" - \u526F\u672C") != std::wstring_view::npos ||
                        wideContainsIgnoreCaseAscii(nameW, L" - copy") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"old_backup")) {
                        findings.push_back({"duplicate_copy_folder", "REVIEW", "Duplicate backup / copy folder (>= 50 MB)", n});
                        return;
                    }
                    if (wideEqualsIgnoreCaseAscii(nameW, L"node_modules") || wideEqualsIgnoreCaseAscii(nameW, L".venv") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"venv") || wideEqualsIgnoreCaseAscii(nameW, L"__pycache__") ||
                        wideEqualsIgnoreCaseAscii(nameW, L"target")) {
                        findings.push_back({"dev_artifacts", "REVIEW", "Rebuildable developer dependency or build directory (>= 50 MB)", n});
                        return;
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
                if (!insideProtected && n->allocatedBytes >= 200LL * 1024 * 1024 &&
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
                        findings.push_back({"android_app_cache", "SAFE", "Android application clearable runtime cache", c});
                        continue;
                    }
                    if (insideProtected) continue; // Never suggest deleting files inside [PROTECTED] personal folders!

                    if (c->diagTag == NodeDiagTag::AndroidLeftover) {
                        findings.push_back({"android_junk_logs", "SAFE", "Detected temporary or debug trace log file", c});
                        continue;
                    }
                    if (c->allocatedBytes < kJunkFileThreshold) continue;
                    std::wstring_view fnW = c->name;

                    if (wideEndsWithIgnoreCaseAscii(fnW, L".log") ||
                        wideContainsIgnoreCaseAscii(fnW, L".log.") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".xlog") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".xcrash") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".dmp") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".tmp") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".bak") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".old") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".crdownload") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".part") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".downloading") ||
                        wideEndsWithIgnoreCaseAscii(fnW, L".ushaderprecache")) {
                        findings.push_back({"logs_and_temp_files", "SAFE", "Large log, crash dump, incomplete download, or temp file", c});
                        continue;
                    }

                    if (insideReview || c->allocatedBytes < kMinDiagBytes) continue;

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
                    self(self, c, false, insideProtected, insideReview);
                }
            }
        };

        inspectNode(inspectNode, root, true, false, false);
        std::sort(findings.begin(), findings.end(), [](const CleanupFinding& a, const CleanupFinding& b) {
            return a.node->allocatedBytes > b.node->allocatedBytes;
        });
        if (outProtected) {
            std::sort(outProtected->begin(), outProtected->end(), [](const CleanupFinding& a, const CleanupFinding& b) {
                return a.node->allocatedBytes > b.node->allocatedBytes;
            });
        }
        return findings;
    }

    // 4. Smart Space Cleanup Diagnostic Analyzer
    static void renderAnalyze(const FsNode* root, const RenderOptions& opts, std::ostream& out = std::cout, const ScanSummary* summary = nullptr) {
        if (!root) return;
        bool hasHardLinks = (summary != nullptr && summary->hardLinksDeduped > 0);
        std::vector<CleanupFinding> protectedPaths;
        auto findings = collectDiagnosticCandidates(root, hasHardLinks, &protectedPaths);

        int64_t safeSum = 0;
        int64_t reviewSum = 0;
        int64_t protectedSum = 0;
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

        bool isMtpRoot = wideStartsWithIgnoreCaseAscii(root->name, L"[mtp:") ||
                         wideStartsWithIgnoreCaseAscii(root->name, L"[wpd:");
        int64_t unaccountedPrivate = (isMtpRoot && root->isVolume()) ? root->unaccountedSystemBytes() : 0;

        if (opts.jsonOutput) {
            out << "{\n  \"root\": \"" << escapeJson(wideToUtf8(root->fullPath())) << "\",\n"
                << "  \"totalAllocatedBytes\": " << root->allocatedBytes << ",\n"
                << "  \"safeReclaimableBytes\": " << safeSum << ",\n"
                << "  \"safeReclaimableFormatted\": \"" << humanBytes(safeSum) << "\",\n"
                << "  \"reviewReclaimableBytes\": " << reviewSum << ",\n"
                << "  \"reviewReclaimableFormatted\": \"" << humanBytes(reviewSum) << "\",\n"
                << "  \"protectedPersonalBytes\": " << protectedSum << ",\n"
                << "  \"protectedPersonalFormatted\": \"" << humanBytes(protectedSum) << "\",\n";
            if (unaccountedPrivate > 1024LL * 1024 * 1024) {
                out << "  \"unaccountedPrivateBytes\": " << unaccountedPrivate << ",\n"
                    << "  \"unaccountedPrivateFormatted\": \"" << humanBytes(unaccountedPrivate) << "\",\n"
                    << "  \"visibilityNote\": \"No-ADB MTP mode can only access shared user storage (/sdcard). "
                    << humanBytes(unaccountedPrivate)
                    << " resides in private Android /data/data & /data/app partitions (or deeper unscanned folders). Switch to ADB mode ('adb:0') for 100% per-app data & cache visibility.\",\n";
            }
            out << "  \"candidates\": [\n";
            size_t limit = (opts.topLimit > 0 && static_cast<int>(findings.size()) > opts.topLimit)
                ? static_cast<size_t>(opts.topLimit) : findings.size();
            for (size_t i = 0; i < limit; ++i) {
                const auto& f = findings[i];
                std::wstring fullP = f.node->fullPath();
                out << "    {\"tier\": \"" << f.tier << "\", \"category\": \"" << f.category
                    << "\", \"reason\": \"" << escapeJson(f.rationale)
                    << "\", \"type\": \"" << (f.node->isFile() ? "file" : "directory")
                    << "\", \"allocatedBytes\": " << f.node->allocatedBytes
                    << ", \"allocatedFormatted\": \"" << humanBytes(f.node->allocatedBytes)
                    << "\", \"modified\": \"" << formatDateYMD(f.node->modifiedAt)
                    << "\", \"path\": \"" << escapeJson(wideToUtf8(fullP))
                    << "\", \"fileUri\": \"" << escapeJson(pathToFileUri(fullP)) << "\"}"
                    << (i + 1 < limit ? "," : "") << "\n";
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
            out << "  ]";
            emitTelemetryJson(summary, out, 2);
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
        out << "================================================================================\n";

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
        if (findings.empty()) {
            out << " No cleanup candidates exceeding thresholds were found in this path.\n";
        } else {
            size_t limit = (opts.topLimit > 0 && static_cast<int>(findings.size()) > opts.topLimit)
                ? static_cast<size_t>(opts.topLimit) : findings.size();
            for (size_t i = 0; i < limit; ++i) {
                const auto& f = findings[i];
                char buf[128];
                std::snprintf(buf, sizeof(buf), "[%-6s] %11s  %-26s  ",
                    f.tier.c_str(), humanBytes(f.node->allocatedBytes).c_str(), f.category.c_str());
                out << buf << wideToUtf8(f.node->fullPath()) << "\n"
                    << "         Reason: " << f.rationale << " (Modified: " << formatDateYMD(f.node->modifiedAt) << ")\n";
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
    }

    // 5. Generate Clickable Markdown Cleanup Report (`allocsight report <path> -o report.md`)
    static void renderMarkdownReport(const FsNode* root, const RenderOptions& opts, std::ostream& out = std::cout, const ScanSummary* summary = nullptr) {
        if (!root) return;
        bool hasHardLinks = (summary != nullptr && summary->hardLinksDeduped > 0);
        std::vector<CleanupFinding> protectedList;
        auto findings = collectDiagnosticCandidates(root, hasHardLinks, &protectedList);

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
        out << "\n";

        auto emitTable = [&](const std::string& title, const std::vector<CleanupFinding>& list) {
            out << "## " << title << "\n\n";
            if (list.empty()) {
                out << "_No items exceeding diagnostic thresholds were detected._\n\n";
                return;
            }
            out << "| # | Path (Direct File URI) | Allocated | Category | Diagnostic Rationale & Last Modified |\n";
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
                    << "` | " << f.rationale << " (`" << formatDateYMD(f.node->modifiedAt) << "`) |\n";
            }
            out << "\n";
        };

        emitTable("1. Safe-to-Clean Candidates (Caches, Temp Directories, Orphaned OBBs, Logs & Trash)", safeList);
        emitTable("2. Review-Required Candidates (Messenger Media, Installers, Orphaned App Data & Stale Files)", reviewList);
        if (!protectedList.empty()) {
            emitTable("3. Protected Personal Directories (Guarded — DO NOT Auto-Delete)", protectedList);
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
        bool canPrune = false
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
                if (canPrune && minBytes > 0 && metricBytes(c, useLogical) < minBytes) continue;
                gatherNodes(c, out, filesOnly, dirsOnly, false, minBytes, useLogical, canPrune);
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

    static void emitNodeJson(
        const FsNode* n,
        int curDepth,
        const RenderOptions& opts,
        int64_t rootTotal,
        int indent,
        std::ostream& out,
        const std::wstring& currentFullPath = L""
    ) {
        std::string pad(indent, ' ');
        int64_t sz = metricBytes(n, opts.useLogical);
        double pct = (rootTotal > 0) ? (static_cast<double>(sz) * 100.0 / static_cast<double>(rootTotal)) : 0.0;
        std::wstring fullP = currentFullPath.empty() ? n->fullPath() : currentFullPath;
        out << pad << "\"name\": \"" << escapeJson(wideToUtf8(n->name)) << "\",\n"
            << pad << "\"path\": \"" << escapeJson(wideToUtf8(fullP)) << "\",\n"
            << pad << "\"fileUri\": \"" << escapeJson(pathToFileUri(fullP)) << "\",\n"
            << pad << "\"type\": \"" << (n->isVolume() ? "volume" : (n->isDirectory() ? "directory" : "file")) << "\",\n"
            << pad << "\"allocatedBytes\": " << n->allocatedBytes << ",\n"
            << pad << "\"logicalBytes\": " << n->logicalBytes << ",\n"
            << pad << "\"allocatedFormatted\": \"" << humanBytes(n->allocatedBytes) << "\",\n"
            << pad << "\"percent\": " << std::fixed << std::setprecision(2) << pct;

        if (n->isContainer() && (opts.maxDepth < 0 || curDepth < opts.maxDepth) && !n->children.empty()) {
            std::vector<const FsNode*> sorted;
            for (const auto& c : n->children) {
                if (opts.dirsOnly && !c->isContainer()) continue;
                if (metricBytes(c, opts.useLogical) >= opts.minBytes) {
                    sorted.push_back(c);
                }
            }
            std::sort(sorted.begin(), sorted.end(), [&](const FsNode* a, const FsNode* b) {
                return metricBytes(a, opts.useLogical) > metricBytes(b, opts.useLogical);
            });
            if (opts.topLimit > 0 && static_cast<int>(sorted.size()) > opts.topLimit) sorted.resize(opts.topLimit);

            if (!sorted.empty()) {
                out << ",\n" << pad << "\"children\": [\n";
                for (size_t i = 0; i < sorted.size(); ++i) {
                    out << pad << "  {\n";
                    std::wstring childPath = (fullP.empty() || fullP.back() == L'\\')
                        ? (fullP + std::wstring(sorted[i]->name))
                        : (fullP + L"\\" + std::wstring(sorted[i]->name));
                    emitNodeJson(sorted[i], curDepth + 1, opts, rootTotal, indent + 4, out, childPath);
                    out << "\n" << pad << "  }" << (i + 1 < sorted.size() ? "," : "") << "\n";
                }
                out << pad << "]";
            }
        }
    }
};

} // namespace allocsight
