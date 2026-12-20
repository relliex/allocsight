// SPDX-License-Identifier: MIT
// AllocSight - High-Concurrency Disk Allocation & AI Space Cleanup Engine
// Copyright (c) 2026 AllocSight Contributors

#pragma once
#include "alloc_types.hpp"
#include "alloc_scanner.hpp"
#ifndef FSCTL_GET_NTFS_VOLUME_DATA
#include <winioctl.h>
#endif
#include <vector>
#include <string>
#include <string_view>
#include <memory>
#include <mutex>
#include <condition_variable>
#include <deque>
#include <unordered_map>
#include <thread>
#include <atomic>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <io.h>

#ifndef IO_REPARSE_TAG_WOF
#define IO_REPARSE_TAG_WOF 0x80000017UL
#endif

namespace allocsight {

// Admin-Mode Native NTFS Raw $MFT Sequential DMA + Parallel Parser Engine
// Reads raw $MFT extents sequentially in 4 MB chunks overlapped with multi-core parsing.
// Zero per-record heap allocations via inline primary name + per-worker arena/overflow pools.
// Requires Administrator elevation (GENERIC_READ on \\.\X: + SeManageVolumePrivilege / SeBackupPrivilege).
class MftScanner {
public:
    struct MftExtent {
        uint64_t startVcn = 0;
        int64_t  startLcn = 0; // -1 for sparse run
        uint64_t clusterCount = 0;
    };

    struct NameEntry {
        uint64_t parentFrn = 0;
        std::wstring_view name; // Arena-owned UTF-16LE buffer
        uint8_t nameSpace = 3;  // 0=POSIX, 1=Win32, 2=DOS, 3=Win32&DOS
    };

    struct AdsEntry {
        std::wstring_view streamName; // Arena-owned ":name:$DATA"
        int64_t logicalBytes = 0;
        int64_t allocatedBytes = 0;
    };

    // Compact, zero-heap-allocation parsed record (handles 99%+ of files inline with zero malloc!)
    struct ParsedRecord {
        uint64_t frn = 0;
        uint64_t baseFrn = 0; // 0 = base record; != 0 = extension record referencing baseFrn
        uint32_t winAttrs = 0;
        uint32_t reparseTag = 0;
        FILETIME createdAt{};
        FILETIME accessedAt{};
        FILETIME modifiedAt{};
        int64_t logicalBytes = 0;
        int64_t allocatedBytes = 0;
        int64_t wofAllocatedBytes = 0; // True compressed physical size from :WofCompressedData:$DATA
        int64_t fnLogicalBytes = 0;
        int64_t fnAllocatedBytes = 0;
        NameEntry primaryName{};       // Inline primary name (avoids std::vector alloc on 99% of records)
        uint32_t extraNamesOff = 0;    // Slice into worker's flat extraNames pool
        uint16_t extraNamesCount = 0;
        uint32_t adsOff = 0;           // Slice into worker's flat ads pool
        uint16_t adsCount = 0;
        uint8_t  flags = 0;            // Bit0=isDir, Bit1=hasPrimaryData, Bit2=hasReparseTag, Bit3=hasPrimaryName

        bool isDirectory()    const noexcept { return (flags & 0x01) != 0; }
        bool hasPrimaryData() const noexcept { return (flags & 0x02) != 0; }
        bool hasReparseTag()  const noexcept { return (flags & 0x04) != 0; }
        bool hasPrimaryName() const noexcept { return (flags & 0x08) != 0; }

        void setDirectory()    noexcept { flags |= 0x01; }
        void setPrimaryData()  noexcept { flags |= 0x02; }
        void setReparseTag()   noexcept { flags |= 0x04; }
        void setPrimaryName()  noexcept { flags |= 0x08; }
    };

    struct WorkerParseResult {
        NodeArena arena;
        std::vector<ParsedRecord> baseRecords;
        std::vector<ParsedRecord> extRecords;
        std::vector<NameEntry> extraNames;
        std::vector<AdsEntry> adsEntries;
    };

    // Unaligned little-endian readers
    static inline uint16_t readU16(const uint8_t* p) noexcept {
        uint16_t v = 0;
        std::memcpy(&v, p, sizeof(v));
        return v;
    }
    static inline uint32_t readU32(const uint8_t* p) noexcept {
        uint32_t v = 0;
        std::memcpy(&v, p, sizeof(v));
        return v;
    }
    static inline uint64_t readU64(const uint8_t* p) noexcept {
        uint64_t v = 0;
        std::memcpy(&v, p, sizeof(v));
        return v;
    }
    static inline int64_t readI64(const uint8_t* p) noexcept {
        int64_t v = 0;
        std::memcpy(&v, p, sizeof(v));
        return v;
    }
    static inline void writeU16(uint8_t* p, uint16_t v) noexcept {
        std::memcpy(p, &v, sizeof(v));
    }

    static inline FILETIME ticksToFileTime(uint64_t ticks) noexcept {
        FILETIME ft{};
        ft.dwLowDateTime  = static_cast<DWORD>(ticks & 0xFFFFFFFFULL);
        ft.dwHighDateTime = static_cast<DWORD>(ticks >> 32);
        return ft;
    }

    // Apply NTFS Multi-Sector Transfer Update Sequence Array (USA) fixup in-place
    static bool applyUsaFixup(uint8_t* rec, size_t recSize) noexcept {
        if (recSize < 48 || std::memcmp(rec, "FILE", 4) != 0) return false;
        uint16_t usaOffset = readU16(rec + 4);
        uint16_t usaCount  = readU16(rec + 6);
        if (usaCount < 1) return false;
        if (static_cast<size_t>(usaOffset) + static_cast<size_t>(usaCount) * 2 > recSize) return false;

        uint16_t usn = readU16(rec + usaOffset);
        for (uint16_t s = 1; s < usaCount; ++s) {
            size_t sectorEnd = static_cast<size_t>(s) * 512 - 2;
            if (sectorEnd + 2 > recSize) return false;
            if (readU16(rec + sectorEnd) != usn) {
                return false;
            }
            writeU16(rec + sectorEnd, readU16(rec + usaOffset + static_cast<size_t>(s) * 2));
        }
        return true;
    }

    // Decode NTFS non-resident Data Runs (mapping pairs) into physical (VCN, LCN, clusterCount) extents
    static bool decodeDataRuns(const uint8_t* runs, size_t maxBytes, uint64_t startVcn, std::vector<MftExtent>& outExtents) {
        size_t pos = 0;
        int64_t curLcn = 0;
        uint64_t curVcn = startVcn;

        while (pos < maxBytes) {
            uint8_t header = runs[pos++];
            if (header == 0) break;

            uint8_t lenBytes = header & 0x0F;
            uint8_t offBytes = (header >> 4) & 0x0F;
            if (lenBytes == 0 || lenBytes > 8 || offBytes > 8) return false;
            if (pos + lenBytes + offBytes > maxBytes) return false;

            uint64_t runLen = 0;
            for (uint8_t i = 0; i < lenBytes; ++i) {
                runLen |= (static_cast<uint64_t>(runs[pos + i]) << (i * 8));
            }
            pos += lenBytes;

            if (offBytes == 0) {
                outExtents.push_back(MftExtent{curVcn, -1, runLen});
            } else {
                uint64_t rawOff = 0;
                for (uint8_t i = 0; i < offBytes; ++i) {
                    rawOff |= (static_cast<uint64_t>(runs[pos + i]) << (i * 8));
                }
                pos += offBytes;
                if (offBytes < 8 && (rawOff & (1ULL << (offBytes * 8 - 1))) != 0) {
                    rawOff |= (~0ULL << (offBytes * 8));
                }
                curLcn += static_cast<int64_t>(rawOff);
                if (curLcn < 0) return false;
                outExtents.push_back(MftExtent{curVcn, curLcn, runLen});
            }
            curVcn += runLen;
        }
        return true;
    }

    // Parse a single USA-fixed-up NTFS MFT record with ZERO per-record heap allocations
    static bool parseFixedRecord(
        const uint8_t* rec,
        size_t recSize,
        uint64_t frn,
        const VolumeMetrics& vol,
        bool includeAltStreams,
        WorkerParseResult& wk,
        ParsedRecord& out)
    {
        if (recSize < 48 || std::memcmp(rec, "FILE", 4) != 0) return false;
        uint16_t recFlags = readU16(rec + 22);
        if ((recFlags & 0x0001) == 0) return false; // Unused / deleted record

        out = ParsedRecord{};
        out.frn = frn;
        if ((recFlags & 0x0002) != 0) out.setDirectory();
        out.baseFrn = readU64(rec + 32) & 0x0000FFFFFFFFFFFFULL;

        size_t off = readU16(rec + 20);
        if (off < 42 || off >= recSize) return false;

        // Small stack scratch for multi-name records (DOS 8.3 + Win32 or hardlinks) to deduplicate inline
        NameEntry localNames[16];
        size_t localNameCount = 0;
        std::vector<NameEntry> spillNames;

        AdsEntry localAds[8];
        size_t localAdsCount = 0;
        std::vector<AdsEntry> spillAds;

        while (off + 8 <= recSize) {
            uint32_t attrType = readU32(rec + off);
            if (attrType == 0xFFFFFFFFUL) break;
            uint32_t attrLen = readU32(rec + off + 4);
            if (attrLen < 16 || off + attrLen > recSize) break;

            uint8_t  nonRes    = rec[off + 8];
            uint8_t  nameLen   = rec[off + 9];
            uint16_t nameOff   = readU16(rec + off + 10);
            uint16_t attrFlags = readU16(rec + off + 12);

            if (attrType == 0x10 && nonRes == 0 && attrLen >= 24) {
                uint32_t valLen = readU32(rec + off + 16);
                uint16_t valOff = readU16(rec + off + 20);
                if (valLen >= 36 && static_cast<size_t>(valOff) + 36 <= attrLen) {
                    const uint8_t* v = rec + off + valOff;
                    out.createdAt  = ticksToFileTime(readU64(v + 0));
                    out.modifiedAt = ticksToFileTime(readU64(v + 8));
                    out.accessedAt = ticksToFileTime(readU64(v + 24));
                    out.winAttrs   = readU32(v + 32);
                }
            } else if (attrType == 0x30 && nonRes == 0 && attrLen >= 24) {
                uint32_t valLen = readU32(rec + off + 16);
                uint16_t valOff = readU16(rec + off + 20);
                if (valLen >= 66 && static_cast<size_t>(valOff) + valLen <= attrLen) {
                    const uint8_t* v = rec + off + valOff;
                    uint64_t parentFrn = readU64(v + 0) & 0x0000FFFFFFFFFFFFULL;
                    uint8_t fnChars = v[64];
                    uint8_t ns = v[65];
                    if (fnChars > 0 && static_cast<size_t>(66) + static_cast<size_t>(fnChars) * 2 <= valLen) {
                        int64_t fnAlloc = readI64(v + 40);
                        int64_t fnLog   = readI64(v + 48);
                        if (fnLog > out.fnLogicalBytes) out.fnLogicalBytes = fnLog;
                        if (fnAlloc > out.fnAllocatedBytes) out.fnAllocatedBytes = fnAlloc;

                        if (out.modifiedAt.dwLowDateTime == 0 && out.modifiedAt.dwHighDateTime == 0) {
                            out.createdAt  = ticksToFileTime(readU64(v + 8));
                            out.modifiedAt = ticksToFileTime(readU64(v + 16));
                            out.accessedAt = ticksToFileTime(readU64(v + 32));
                        }

                        wchar_t stackName[260];
                        std::memcpy(stackName, v + 66, static_cast<size_t>(fnChars) * sizeof(wchar_t));
                        wchar_t* arenaStr = wk.arena.copyWideString(stackName, fnChars);
                        NameEntry ne{parentFrn, std::wstring_view(arenaStr, fnChars), ns};
                        if (localNameCount < 16) localNames[localNameCount++] = ne;
                        else spillNames.push_back(ne);
                    }
                }
            } else if (attrType == 0x80) {
                int64_t sLog = 0;
                int64_t sAlloc = 0;
                bool validData = false;

                if (nonRes == 0 && attrLen >= 24) {
                    uint32_t valLen = readU32(rec + off + 16);
                    sLog = static_cast<int64_t>(valLen);
                    // Resident $DATA lives inline inside the 1 KB $MFT record (0 external data clusters),
                    // matching Windows File Explorer 'Size on disk' and win32-nt NtQueryDirectoryFile.
                    sAlloc = 0;
                    validData = true;
                } else if (nonRes != 0 && attrLen >= 64) {
                    int64_t lowestVcn = readI64(rec + off + 16);
                    if (lowestVcn == 0) {
                        uint16_t runOff   = readU16(rec + off + 32);
                        int64_t  nrAlloc  = readI64(rec + off + 40);
                        int64_t  nrData   = readI64(rec + off + 48);
                        bool isCompOrSparse = (attrFlags & (0x0001 | 0x8000)) != 0;
                        // CompressedSize/TotalAllocated at +64 exists ONLY when the non-resident
                        // header actually extends to 72 bytes (before name/mapping pairs).
                        uint16_t minHeaderEnd = (nameLen > 0) ? (std::min)(runOff, nameOff) : runOff;
                        if (isCompOrSparse && minHeaderEnd >= 72 && attrLen >= 72) {
                            nrAlloc = readI64(rec + off + 64);
                        }
                        sLog = (nrData > 0) ? nrData : 0;
                        sAlloc = vol.alignToCluster((nrAlloc > 0) ? nrAlloc : 0);
                        validData = true;
                    }
                }

                if (validData) {
                    if (nameLen == 0) {
                        out.logicalBytes = sLog;
                        out.allocatedBytes = sAlloc;
                        out.setPrimaryData();
                    } else if (static_cast<size_t>(nameOff) + static_cast<size_t>(nameLen) * 2 <= attrLen) {
                        wchar_t rawStream[260];
                        std::memcpy(rawStream, rec + off + nameOff, static_cast<size_t>(nameLen) * sizeof(wchar_t));
                        std::wstring_view rawSv(rawStream, nameLen);
                        // Capture Windows Overlay Filter (CompactOS) compressed backing stream regardless of --ads
                        if (nameLen == 17 && wideEqualsIgnoreCaseAscii(rawSv, L"WofCompressedData")) {
                            out.wofAllocatedBytes = sAlloc;
                        } else if (includeAltStreams) {
                            wchar_t sBuf[280];
                            sBuf[0] = L':';
                            std::memcpy(sBuf + 1, rawStream, static_cast<size_t>(nameLen) * sizeof(wchar_t));
                            constexpr wchar_t kSuffix[] = L":$DATA";
                            std::memcpy(sBuf + 1 + nameLen, kSuffix, 6 * sizeof(wchar_t));
                            size_t fullLen = static_cast<size_t>(nameLen) + 7;
                            wchar_t* arenaStr = wk.arena.copyWideString(sBuf, fullLen);
                            AdsEntry ae{std::wstring_view(arenaStr, fullLen), sLog, sAlloc};
                            if (localAdsCount < 8) localAds[localAdsCount++] = ae;
                            else spillAds.push_back(ae);
                        }
                    }
                }
            } else if (attrType == 0xC0 && nonRes == 0 && attrLen >= 24) {
                uint32_t valLen = readU32(rec + off + 16);
                uint16_t valOff = readU16(rec + off + 20);
                if (valLen >= 4 && static_cast<size_t>(valOff) + 4 <= attrLen) {
                    out.reparseTag = readU32(rec + off + valOff);
                    out.setReparseTag();
                }
            }

            off += attrLen;
        }

        // Fast inline DOS 8.3 suppression & storage (no heap allocs on single-name records!)
        size_t totalNames = localNameCount + spillNames.size();
        auto getNameAt = [&](size_t i) -> const NameEntry& {
            return (i < localNameCount) ? localNames[i] : spillNames[i - localNameCount];
        };

        if (totalNames == 1) {
            out.primaryName = localNames[0];
            out.setPrimaryName();
        } else if (totalNames > 1) {
            uint32_t extraStart = static_cast<uint32_t>(wk.extraNames.size());
            uint16_t extraCnt = 0;
            for (size_t i = 0; i < totalNames; ++i) {
                const NameEntry& n = getNameAt(i);
                if (n.nameSpace == 2) {
                    bool hasLong = false;
                    for (size_t j = 0; j < totalNames; ++j) {
                        const NameEntry& o = getNameAt(j);
                        if (o.parentFrn == n.parentFrn && o.nameSpace != 2) {
                            hasLong = true;
                            break;
                        }
                    }
                    if (hasLong) continue;
                }
                if (!out.hasPrimaryName()) {
                    out.primaryName = n;
                    out.setPrimaryName();
                } else {
                    wk.extraNames.push_back(n);
                    ++extraCnt;
                }
            }
            if (extraCnt > 0) {
                out.extraNamesOff = extraStart;
                out.extraNamesCount = extraCnt;
            }
        }

        size_t totalAds = localAdsCount + spillAds.size();
        if (totalAds > 0) {
            out.adsOff = static_cast<uint32_t>(wk.adsEntries.size());
            out.adsCount = static_cast<uint16_t>(totalAds);
            for (size_t i = 0; i < localAdsCount; ++i) wk.adsEntries.push_back(localAds[i]);
            for (const auto& ae : spillAds) wk.adsEntries.push_back(ae);
        }

        return true;
    }

    // Assemble full FsNode tree directly across per-worker ParsedRecord vectors (ZERO merge copy!)
    static FsNodePtr assembleTree(
        const std::wstring& normRootPath,
        const VolumeMetrics& vol,
        const ScanConfig& cfg,
        ScanTelemetry& telemetry,
        uint64_t totalRecords,
        uint64_t targetRootFrn,
        std::vector<WorkerParseResult>& workers)
    {
        if (totalRecords == 0 || targetRootFrn >= totalRecords) return nullptr;

        auto rootArena = std::make_unique<NodeArena>();
        for (auto& wk : workers) {
            rootArena->mergeFrom(std::move(wk.arena));
        }

        // 1. Flat FRN -> (workerIdx, recIdx) lookup table
        struct BaseRef {
            uint16_t workerIdx = UINT16_MAX;
            uint32_t recIdx    = UINT32_MAX;
        };
        std::vector<BaseRef> baseRefByFrn(static_cast<size_t>(totalRecords));
        size_t totalBaseCount = 0;
        for (size_t wi = 0; wi < workers.size(); ++wi) {
            const auto& br = workers[wi].baseRecords;
            totalBaseCount += br.size();
            for (size_t ri = 0; ri < br.size(); ++ri) {
                uint64_t f = br[ri].frn;
                if (f < totalRecords) {
                    baseRefByFrn[static_cast<size_t>(f)] = BaseRef{static_cast<uint16_t>(wi), static_cast<uint32_t>(ri)};
                }
            }
        }

        // 2. Merge overflow extension records into their base records (rare: < 0.5% of records)
        struct MergedExtra {
            std::vector<NameEntry> names;
            std::vector<AdsEntry> ads;
        };
        std::unordered_map<uint64_t, MergedExtra> mergedExtByFrn;

        for (size_t wi = 0; wi < workers.size(); ++wi) {
            const auto& wk = workers[wi];
            for (const auto& ext : wk.extRecords) {
                if (ext.baseFrn >= totalRecords) continue;
                BaseRef bref = baseRefByFrn[static_cast<size_t>(ext.baseFrn)];
                if (bref.workerIdx == UINT16_MAX) continue;
                ParsedRecord& base = workers[bref.workerIdx].baseRecords[bref.recIdx];

                if (!base.hasPrimaryData() && ext.hasPrimaryData()) {
                    base.logicalBytes = ext.logicalBytes;
                    base.allocatedBytes = ext.allocatedBytes;
                    base.setPrimaryData();
                }
                if (base.wofAllocatedBytes == 0 && ext.wofAllocatedBytes > 0) {
                    base.wofAllocatedBytes = ext.wofAllocatedBytes;
                }
                if (!base.hasReparseTag() && ext.hasReparseTag()) {
                    base.reparseTag = ext.reparseTag;
                    base.setReparseTag();
                }
                if (ext.hasPrimaryName() || ext.extraNamesCount > 0 || ext.adsCount > 0) {
                    auto& me = mergedExtByFrn[ext.baseFrn];
                    if (ext.hasPrimaryName()) me.names.push_back(ext.primaryName);
                    for (uint16_t k = 0; k < ext.extraNamesCount; ++k) {
                        me.names.push_back(wk.extraNames[ext.extraNamesOff + k]);
                    }
                    for (uint16_t k = 0; k < ext.adsCount; ++k) {
                        me.ads.push_back(wk.adsEntries[ext.adsOff + k]);
                    }
                }
            }
        }

        // Helper to invoke fn(const NameEntry&) over all deduplicated names of a base record
        auto forEachRecordName = [&](const WorkerParseResult& wk, const ParsedRecord& r, auto&& fn) {
            auto meIt = mergedExtByFrn.empty() ? mergedExtByFrn.end() : mergedExtByFrn.find(r.frn);
            if (r.extraNamesCount == 0 && meIt == mergedExtByFrn.end()) {
                if (r.hasPrimaryName()) fn(r.primaryName);
                return;
            }
            std::vector<NameEntry> all;
            all.reserve(1 + r.extraNamesCount + (meIt != mergedExtByFrn.end() ? meIt->second.names.size() : 0));
            if (r.hasPrimaryName()) all.push_back(r.primaryName);
            for (uint16_t k = 0; k < r.extraNamesCount; ++k) all.push_back(wk.extraNames[r.extraNamesOff + k]);
            if (meIt != mergedExtByFrn.end()) {
                for (const auto& en : meIt->second.names) all.push_back(en);
            }
            for (const auto& n : all) {
                if (n.nameSpace == 2) {
                    bool hasLong = false;
                    for (const auto& o : all) {
                        if (o.parentFrn == n.parentFrn && o.nameSpace != 2) { hasLong = true; break; }
                    }
                    if (hasLong) continue;
                }
                fn(n);
            }
        };

        // 3. Create root FsNode
        FsNode* root = rootArena->create<FsNode>();
        root->kind = (targetRootFrn == 5 && vol.isVolumeRoot) ? EntryKind::Volume : EntryKind::Directory;
        wchar_t* rBuf = rootArena->copyWideString(normRootPath.c_str(), normRootPath.size());
        root->name = std::wstring_view(rBuf, normRootPath.size());
        root->volumeTotalBytes = vol.totalCapacity;
        root->volumeFreeBytes  = vol.freeBytes;
        FILETIME nowFt = nowFileTime();
        root->createdAt  = nowFt;
        root->accessedAt = nowFt;
        root->modifiedAt = nowFt;

        // 4. Register valid directories
        struct DirLink {
            uint64_t frn;
            uint64_t parentFrn;
            FsNode* node;
        };
        std::vector<FsNode*> dirNodeByFrn(static_cast<size_t>(totalRecords), nullptr);
        std::vector<uint64_t> dirParentByFrn(static_cast<size_t>(totalRecords), UINT64_MAX);
        std::vector<DirLink> validDirs;
        validDirs.reserve(totalBaseCount / 6 + 64);

        dirNodeByFrn[static_cast<size_t>(targetRootFrn)] = root;
        dirParentByFrn[static_cast<size_t>(targetRootFrn)] = targetRootFrn;

        auto isSystemMetadataFrn = [](uint64_t frn) noexcept -> bool {
            return frn != 5 && frn < 24;
        };

        for (const auto& wk : workers) {
            for (const auto& r : wk.baseRecords) {
                if (!r.isDirectory()) continue;
                if (r.frn == targetRootFrn || isSystemMetadataFrn(r.frn)) continue;
                if (r.hasReparseTag() && !ParallelScanner::isSafeReparseTag(r.winAttrs | FILE_ATTRIBUTE_REPARSE_POINT, r.reparseTag)) {
                    continue;
                }

                NameEntry chosen{};
                bool hasChosen = false;
                forEachRecordName(wk, r, [&](const NameEntry& nm) {
                    if (!hasChosen) { chosen = nm; hasChosen = true; }
                });
                if (!hasChosen) continue;
                if (chosen.parentFrn >= totalRecords || chosen.parentFrn == r.frn || chosen.parentFrn == 11) continue;

                FsNode* dNode = rootArena->create<FsNode>();
                dNode->kind = EntryKind::Directory;
                dNode->name = chosen.name;
                dNode->winAttrs = r.winAttrs | FILE_ATTRIBUTE_DIRECTORY;
                dNode->createdAt  = r.createdAt;
                dNode->accessedAt = r.accessedAt;
                dNode->modifiedAt = r.modifiedAt;

                dirNodeByFrn[static_cast<size_t>(r.frn)] = dNode;
                dirParentByFrn[static_cast<size_t>(r.frn)] = chosen.parentFrn;
                validDirs.push_back(DirLink{r.frn, chosen.parentFrn, dNode});
            }
        }

        // 5. Memoized reachability & depth from targetRootFrn
        std::vector<int32_t> depthByFrn(static_cast<size_t>(totalRecords), -2);
        depthByFrn[static_cast<size_t>(targetRootFrn)] = 0;

        std::vector<uint64_t> walkChain;
        walkChain.reserve(64);
        auto resolveDirDepth = [&](uint64_t frn) -> int32_t {
            if (frn >= totalRecords) return -1;
            int32_t cached = depthByFrn[static_cast<size_t>(frn)];
            if (cached >= -1) return cached;

            walkChain.clear();
            uint64_t cur = frn;
            int32_t baseDepth = -1;
            while (true) {
                if (cur >= totalRecords || dirNodeByFrn[static_cast<size_t>(cur)] == nullptr) {
                    baseDepth = -1;
                    break;
                }
                int32_t st = depthByFrn[static_cast<size_t>(cur)];
                if (st >= 0) { baseDepth = st; break; }
                if (st == -1 || st == -3) { baseDepth = -1; break; }
                depthByFrn[static_cast<size_t>(cur)] = -3;
                walkChain.push_back(cur);
                uint64_t p = dirParentByFrn[static_cast<size_t>(cur)];
                if (p == cur) { baseDepth = -1; break; }
                cur = p;
            }
            if (baseDepth < 0) {
                for (uint64_t x : walkChain) depthByFrn[static_cast<size_t>(x)] = -1;
                return -1;
            }
            int32_t d = baseDepth;
            for (auto it = walkChain.rbegin(); it != walkChain.rend(); ++it) {
                ++d;
                depthByFrn[static_cast<size_t>(*it)] = d;
            }
            return depthByFrn[static_cast<size_t>(frn)];
        };

        std::vector<uint32_t> childDirCount(static_cast<size_t>(totalRecords), 0);
        std::vector<uint32_t> childFileCount(static_cast<size_t>(totalRecords), 0);

        uint64_t totalDirsCounted = 1;
        uint64_t totalFilesCounted = 0;
        uint64_t totalAdsCounted = 0;
        uint64_t totalHardLinks = 0;
        uint64_t totalReparseSkipped = 0;
        uint64_t totalCloudCount = 0;
        int64_t  totalCloudLogBytes = 0;
        int64_t  totalNtfsMetaBytes = 0;
        int64_t  totalHardLinkSaved = 0;
        int64_t  totalLogBytes = 0;
        int64_t  totalAllocBytes = 0;

        std::vector<DirLink> keptDirs;
        keptDirs.reserve(validDirs.size());
        for (const auto& dl : validDirs) {
            int32_t depth = resolveDirDepth(dl.frn);
            if (depth <= 0) continue;
            if (cfg.maxScanDepth >= 0 && depth > cfg.maxScanDepth + 1) continue;
            childDirCount[static_cast<size_t>(dl.parentFrn)]++;
            keptDirs.push_back(dl);
            ++totalDirsCounted;
        }

        struct FileLink {
            uint64_t parentFrn;
            FsNode* node;
        };
        std::vector<FileLink> keptFiles;
        keptFiles.reserve(totalBaseCount);

        auto appendOneAds = [&](const ParsedRecord& r, uint64_t parentFrn, std::wstring_view ownerName, const AdsEntry& ads) {
            std::wstring fullN;
            fullN.reserve(ownerName.size() + ads.streamName.size());
            fullN.append(ownerName.data(), ownerName.size());
            fullN.append(ads.streamName.data(), ads.streamName.size());
            wchar_t* sBuf = rootArena->copyWideString(fullN.c_str(), fullN.size());
            FsNode* sNode = rootArena->create<FsNode>();
            sNode->kind = EntryKind::RegularFile;
            sNode->name = std::wstring_view(sBuf, fullN.size());
            sNode->logicalBytes = ads.logicalBytes;
            sNode->allocatedBytes = ads.allocatedBytes;
            sNode->winAttrs = r.winAttrs;
            sNode->createdAt  = r.createdAt;
            sNode->accessedAt = r.accessedAt;
            sNode->modifiedAt = r.modifiedAt;
            sNode->isAltStream = true;
            childFileCount[static_cast<size_t>(parentFrn)]++;
            keptFiles.push_back(FileLink{parentFrn, sNode});
            ++totalAdsCounted;
            totalLogBytes += sNode->logicalBytes;
            totalAllocBytes += sNode->allocatedBytes;
        };

        auto appendRecordAds = [&](const WorkerParseResult& wk, const ParsedRecord& r, uint64_t parentFrn, std::wstring_view ownerName) {
            if (!cfg.includeAltStreams) return;
            for (uint16_t k = 0; k < r.adsCount; ++k) {
                appendOneAds(r, parentFrn, ownerName, wk.adsEntries[r.adsOff + k]);
            }
            if (!mergedExtByFrn.empty()) {
                auto meIt = mergedExtByFrn.find(r.frn);
                if (meIt != mergedExtByFrn.end()) {
                    for (const auto& ads : meIt->second.ads) {
                        appendOneAds(r, parentFrn, ownerName, ads);
                    }
                }
            }
        };

        for (const auto& wk : workers) {
            for (const auto& r : wk.baseRecords) {
                if (isSystemMetadataFrn(r.frn)) {
                    if (r.hasPrimaryData() && r.allocatedBytes > 0) {
                        totalNtfsMetaBytes += r.allocatedBytes;
                    }
                    continue;
                }
                if (r.hasReparseTag() && !ParallelScanner::isSafeReparseTag(r.winAttrs | FILE_ATTRIBUTE_REPARSE_POINT, r.reparseTag)) {
                    ++totalReparseSkipped;
                    if (r.hasPrimaryName() &&
                        telemetry.reparseRecorded.load(std::memory_order_relaxed) < ScanTelemetry::kMaxReparseEntries) {
                        int32_t pDepth = resolveDirDepth(r.primaryName.parentFrn);
                        if (pDepth >= 0 && r.primaryName.parentFrn < totalRecords &&
                            dirNodeByFrn[static_cast<size_t>(r.primaryName.parentFrn)] != nullptr) {
                            std::wstring rp;
                            // Reconstruct parent chain up to root (only runs for <= 32 sample reparse points!)
                            std::vector<std::wstring_view> segs;
                            segs.push_back(r.primaryName.name);
                            uint64_t cur = r.primaryName.parentFrn;
                            for (int guard = 0; guard < 128 && cur < totalRecords; ++guard) {
                                FsNode* dn = dirNodeByFrn[static_cast<size_t>(cur)];
                                if (!dn) break;
                                segs.push_back(dn->name);
                                if (cur == targetRootFrn) break;
                                uint64_t nxt = dirParentByFrn[static_cast<size_t>(cur)];
                                if (nxt == cur) break;
                                cur = nxt;
                            }
                            for (auto it = segs.rbegin(); it != segs.rend(); ++it) {
                                if (!rp.empty() && rp.back() != L'\\') rp.push_back(L'\\');
                                rp.append(it->data(), it->size());
                            }
                            if (!rp.empty()) telemetry.recordReparsePoint(rp);
                        }
                    }
                    continue;
                }

                if (r.isDirectory()) {
                    if (cfg.includeAltStreams && (r.adsCount > 0 || (!mergedExtByFrn.empty() && mergedExtByFrn.count(r.frn) > 0)) && r.frn != targetRootFrn) {
                        int32_t dDepth = resolveDirDepth(r.frn);
                        if (dDepth > 0 && (cfg.maxScanDepth < 0 || dDepth <= cfg.maxScanDepth + 1)) {
                            bool doneFirst = false;
                            forEachRecordName(wk, r, [&](const NameEntry& nm) {
                                if (!doneFirst) {
                                    appendRecordAds(wk, r, nm.parentFrn, nm.name);
                                    doneFirst = true;
                                }
                            });
                        }
                    }
                    continue;
                }

                int64_t logSz = r.hasPrimaryData() ? r.logicalBytes : r.fnLogicalBytes;
                int64_t allocSz = r.hasPrimaryData() ? r.allocatedBytes
                    : ((r.fnAllocatedBytes >= vol.clusterBytes) ? vol.alignToCluster(r.fnAllocatedBytes) : 0);
                // Windows CompactOS (WOF): primary $DATA is sparse 0B while true compressed payload is in :WofCompressedData
                if (r.wofAllocatedBytes > 0 && (allocSz == 0 || (r.hasReparseTag() && r.reparseTag == IO_REPARSE_TAG_WOF))) {
                    allocSz = r.wofAllocatedBytes;
                }
                if ((r.winAttrs & (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN)) != 0) {
                    allocSz = 0;
                    ++totalCloudCount;
                    totalCloudLogBytes += logSz;
                }

                bool emittedPrimaryLink = false;
                forEachRecordName(wk, r, [&](const NameEntry& nm) {
                    int32_t pDepth = resolveDirDepth(nm.parentFrn);
                    if (pDepth < 0) return;
                    if (cfg.maxScanDepth >= 0 && pDepth > cfg.maxScanDepth) return;

                    bool isDupHardLink = (cfg.detectHardLinks && emittedPrimaryLink);
                    FsNode* fNode = rootArena->create<FsNode>();
                    fNode->kind = EntryKind::RegularFile;
                    fNode->name = nm.name;
                    fNode->logicalBytes = logSz;
                    fNode->allocatedBytes = allocSz;
                    fNode->winAttrs = r.winAttrs;
                    fNode->createdAt  = r.createdAt;
                    fNode->accessedAt = r.accessedAt;
                    fNode->modifiedAt = r.modifiedAt;
                    fNode->isHardLink = isDupHardLink;

                    childFileCount[static_cast<size_t>(nm.parentFrn)]++;
                    keptFiles.push_back(FileLink{nm.parentFrn, fNode});
                    ++totalFilesCounted;
                    totalLogBytes += logSz;
                    if (isDupHardLink) {
                        ++totalHardLinks;
                        totalHardLinkSaved += allocSz;
                    } else {
                        totalAllocBytes += allocSz;
                        appendRecordAds(wk, r, nm.parentFrn, nm.name);
                    }
                    emittedPrimaryLink = true;
                });
            }
        }

        // 6. Allocate exact partitioned [dirs..., files...] pointer slices in rootArena
        std::vector<FsNode**> dirWritePos(static_cast<size_t>(totalRecords), nullptr);
        std::vector<FsNode**> fileWritePos(static_cast<size_t>(totalRecords), nullptr);

        auto initContainerChildren = [&](uint64_t frn, FsNode* node) {
            uint32_t nd = childDirCount[static_cast<size_t>(frn)];
            uint32_t nf = childFileCount[static_cast<size_t>(frn)];
            uint32_t tot = nd + nf;
            if (tot == 0) return;
            FsNode** arr = rootArena->allocNodePointers(tot);
            node->children.assignFromArena(arr, tot);
            dirWritePos[static_cast<size_t>(frn)]  = arr;
            fileWritePos[static_cast<size_t>(frn)] = arr + nd;
        };

        initContainerChildren(targetRootFrn, root);
        for (const auto& dl : keptDirs) {
            initContainerChildren(dl.frn, dl.node);
        }

        for (const auto& dl : keptDirs) {
            dl.node->parent = dirNodeByFrn[static_cast<size_t>(dl.parentFrn)];
            *(dirWritePos[static_cast<size_t>(dl.parentFrn)]++) = dl.node;
        }
        for (const auto& fl : keptFiles) {
            fl.node->parent = dirNodeByFrn[static_cast<size_t>(fl.parentFrn)];
            *(fileWritePos[static_cast<size_t>(fl.parentFrn)]++) = fl.node;
        }

        telemetry.dirsCount.store(totalDirsCounted, std::memory_order_relaxed);
        telemetry.filesCount.store(totalFilesCounted, std::memory_order_relaxed);
        telemetry.altStreamsCount.store(totalAdsCounted, std::memory_order_relaxed);
        telemetry.hardLinksCount.store(totalHardLinks, std::memory_order_relaxed);
        telemetry.hardLinksBytesSaved.store(totalHardLinkSaved, std::memory_order_relaxed);
        telemetry.reparsePointsSkipped.store(totalReparseSkipped, std::memory_order_relaxed);
        telemetry.cloudPlaceholdersCount.store(totalCloudCount, std::memory_order_relaxed);
        telemetry.cloudPlaceholdersLogicalBytes.store(totalCloudLogBytes, std::memory_order_relaxed);
        telemetry.ntfsMetadataBytes = totalNtfsMetaBytes;
        telemetry.logicalTotal.store(totalLogBytes, std::memory_order_relaxed);
        telemetry.allocatedTotal.store(totalAllocBytes, std::memory_order_relaxed);

        int aggThreads = (cfg.workerThreads > 0) ? cfg.workerThreads : ParallelScanner::defaultThreadCount();
        root->aggregateParallel(aggThreads);
        return FsNodePtr(root, FsNodeDeleter{std::move(rootArena)});
    }

    // Parse an in-memory raw $MFT buffer (for unit tests and deterministic verification)
    static FsNodePtr scanFromRawBuffer(
        const uint8_t* mftBytes,
        size_t mftByteLen,
        size_t recordSize,
        const std::wstring& normRootPath,
        const VolumeMetrics& vol,
        const ScanConfig& cfg,
        ScanTelemetry& telemetry,
        uint64_t targetRootFrn = 5)
    {
        if (!mftBytes || recordSize < 512 || mftByteLen < recordSize) return nullptr;
        uint64_t totalRecs = mftByteLen / recordSize;
        std::vector<WorkerParseResult> workers(1);
        workers[0].baseRecords.reserve(static_cast<size_t>(totalRecs));
        std::vector<uint8_t> scratch(recordSize);

        for (uint64_t frn = 0; frn < totalRecs; ++frn) {
            std::memcpy(scratch.data(), mftBytes + frn * recordSize, recordSize);
            if (!applyUsaFixup(scratch.data(), recordSize)) continue;
            ParsedRecord pr{};
            if (parseFixedRecord(scratch.data(), recordSize, frn, vol, cfg.includeAltStreams, workers[0], pr)) {
                if (pr.baseFrn == 0) workers[0].baseRecords.push_back(pr);
                else workers[0].extRecords.push_back(pr);
            }
        }
        return assembleTree(normRootPath, vol, cfg, telemetry, totalRecs, targetRootFrn, workers);
    }

    // Live Admin-mode NTFS Raw $MFT scan of a local NTFS volume (or subdirectory on it)
    static FsNodePtr scan(
        const std::wstring& targetPath,
        const ScanConfig& cfg,
        ScanTelemetry& telemetry,
        VolumeMetrics* outVol = nullptr,
        std::string* outFailReason = nullptr)
    {
        auto setFail = [&](const std::string& r) {
            if (outFailReason) *outFailReason = r;
        };

        telemetry.backupPrivilegeEnabled = tryAcquireBackupPrivilege();
        tryAcquireManageVolumePrivilege();

        std::wstring norm = ParallelScanner::normalizePath(targetPath);
        std::wstring query = (norm.size() == 2 && norm[1] == L':') ? (norm + L"\\") : norm;
        DWORD reqLen = GetFullPathNameW(query.c_str(), 0, nullptr, nullptr);
        if (reqLen > 0) {
            std::wstring resolved(reqLen, L'\0');
            DWORD written = GetFullPathNameW(query.c_str(), reqLen, resolved.data(), nullptr);
            if (written > 0 && written < reqLen) {
                resolved.resize(written);
                norm = ParallelScanner::normalizePath(std::move(resolved));
            }
        }

        if (norm.size() < 2 || norm[1] != L':') {
            setFail("NTFS MFT scan requires a local drive letter path (e.g. C:\\ or F:\\).");
            return nullptr;
        }

        VolumeMetrics vol(norm);
        if (outVol) *outVol = vol;
        if (asciiLower(vol.fileSystemName) != "ntfs") {
            setFail("Target volume filesystem is '" + vol.fileSystemName + "', not NTFS.");
            return nullptr;
        }

        uint64_t targetRootFrn = 5;
        if (!vol.isVolumeRoot) {
            std::wstring longNorm = ensureLongPathPrefix(norm);
            HANDLE hSub = CreateFileW(
                longNorm.c_str(), FILE_READ_ATTRIBUTES,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
            if (hSub == INVALID_HANDLE_VALUE) {
                setFail("Cannot open target subdirectory to resolve NTFS File Reference Number.");
                return nullptr;
            }
            BY_HANDLE_FILE_INFORMATION bhfi{};
            bool ok = GetFileInformationByHandle(hSub, &bhfi) != 0;
            CloseHandle(hSub);
            if (!ok) {
                setFail("Failed to query target subdirectory NTFS File Reference Number.");
                return nullptr;
            }
            targetRootFrn = ((static_cast<uint64_t>(bhfi.nFileIndexHigh) << 32) | bhfi.nFileIndexLow) & 0x0000FFFFFFFFFFFFULL;
        }

        std::wstring volDevice = L"\\\\.\\" + norm.substr(0, 2);
        HANDLE hVol = CreateFileW(
            volDevice.c_str(),
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            FILE_FLAG_SEQUENTIAL_SCAN,
            nullptr
        );
        if (hVol == INVALID_HANDLE_VALUE) {
            DWORD err = GetLastError();
            setFail("Cannot open raw volume '" + wideToUtf8(volDevice) + "' (Win32 error " + std::to_string(err) +
                    "; Administrator elevation required).");
            return nullptr;
        }

        NTFS_VOLUME_DATA_BUFFER volData{};
        DWORD bytesRet = 0;
        if (!DeviceIoControl(hVol, FSCTL_GET_NTFS_VOLUME_DATA, nullptr, 0,
                             &volData, sizeof(volData), &bytesRet, nullptr)) {
            CloseHandle(hVol);
            setFail("FSCTL_GET_NTFS_VOLUME_DATA failed on volume.");
            return nullptr;
        }

        const uint64_t bytesPerCluster = static_cast<uint64_t>(volData.BytesPerCluster);
        const uint64_t bytesPerSector  = (volData.BytesPerSector >= 512) ? static_cast<uint64_t>(volData.BytesPerSector) : 512ULL;
        const size_t   recSize         = static_cast<size_t>(volData.BytesPerFileRecordSegment);
        const uint64_t mftValidBytes   = static_cast<uint64_t>(volData.MftValidDataLength.QuadPart);

        if (bytesPerCluster == 0 || recSize < 512 || recSize > 65536 || mftValidBytes < recSize) {
            CloseHandle(hVol);
            setFail("Unexpected NTFS volume geometry reported by kernel.");
            return nullptr;
        }

        const uint64_t totalRecords = mftValidBytes / recSize;
        if (totalRecords > 50000000ULL) {
            CloseHandle(hVol);
            setFail("MFT record count exceeds safety ceiling (50M records).");
            return nullptr;
        }

        auto fetchFixedRecord = [&](uint64_t frn, std::vector<uint8_t>& outBuf) -> bool {
            NTFS_FILE_RECORD_INPUT_BUFFER inBuf{};
            inBuf.FileReferenceNumber.QuadPart = static_cast<LONGLONG>(frn);
            std::vector<uint8_t> rawOut(sizeof(NTFS_FILE_RECORD_OUTPUT_BUFFER) + recSize + 64, 0);
            DWORD br = 0;
            if (!DeviceIoControl(hVol, FSCTL_GET_NTFS_FILE_RECORD, &inBuf, sizeof(inBuf),
                                 rawOut.data(), static_cast<DWORD>(rawOut.size()), &br, nullptr)) {
                return false;
            }
            const auto* outHdr = reinterpret_cast<const NTFS_FILE_RECORD_OUTPUT_BUFFER*>(rawOut.data());
            if ((static_cast<uint64_t>(outHdr->FileReferenceNumber.QuadPart) & 0x0000FFFFFFFFFFFFULL) != frn) {
                return false;
            }
            if (outHdr->FileRecordLength < recSize) return false;
            outBuf.assign(outHdr->FileRecordBuffer, outHdr->FileRecordBuffer + recSize);
            return true;
        };

        std::vector<MftExtent> extents;
        std::vector<uint8_t> rec0;
        if (!fetchFixedRecord(0, rec0)) {
            CloseHandle(hVol);
            setFail("Failed to read $MFT Record #0 via FSCTL_GET_NTFS_FILE_RECORD.");
            return nullptr;
        }

        auto extractUnnamedDataExtents = [&](const std::vector<uint8_t>& recBuf, std::vector<uint64_t>& outExtFrns) {
            size_t off = readU16(recBuf.data() + 20);
            while (off + 8 <= recBuf.size()) {
                uint32_t attrType = readU32(recBuf.data() + off);
                if (attrType == 0xFFFFFFFFUL) break;
                uint32_t attrLen = readU32(recBuf.data() + off + 4);
                if (attrLen < 16 || off + attrLen > recBuf.size()) break;

                uint8_t nonRes  = recBuf[off + 8];
                uint8_t nameLen = recBuf[off + 9];

                if (attrType == 0x80 && nameLen == 0 && nonRes != 0 && attrLen >= 64) {
                    uint64_t startVcn = static_cast<uint64_t>(readI64(recBuf.data() + off + 16));
                    uint16_t runOff   = readU16(recBuf.data() + off + 32);
                    if (runOff < attrLen) {
                        decodeDataRuns(recBuf.data() + off + runOff, attrLen - runOff, startVcn, extents);
                    }
                } else if (attrType == 0x20 && attrLen >= 24) {
                    std::vector<uint8_t> alData;
                    if (nonRes == 0) {
                        uint32_t vLen = readU32(recBuf.data() + off + 16);
                        uint16_t vOff = readU16(recBuf.data() + off + 20);
                        if (static_cast<size_t>(vOff) + vLen <= attrLen) {
                            alData.assign(recBuf.data() + off + vOff, recBuf.data() + off + vOff + vLen);
                        }
                    } else if (attrLen >= 64) {
                        uint64_t sVcn = static_cast<uint64_t>(readI64(recBuf.data() + off + 16));
                        uint16_t rOff = readU16(recBuf.data() + off + 32);
                        int64_t  dSz  = readI64(recBuf.data() + off + 48);
                        std::vector<MftExtent> alRuns;
                        if (rOff < attrLen && dSz > 0 && dSz < 16 * 1024 * 1024 &&
                            decodeDataRuns(recBuf.data() + off + rOff, attrLen - rOff, sVcn, alRuns)) {
                            alData.reserve(static_cast<size_t>(dSz));
                            for (const auto& ar : alRuns) {
                                if (ar.startLcn < 0 || ar.clusterCount == 0) continue;
                                size_t chunkB = static_cast<size_t>(ar.clusterCount * bytesPerCluster);
                                std::vector<uint8_t> tmp(chunkB);
                                LARGE_INTEGER li{};
                                li.QuadPart = ar.startLcn * static_cast<int64_t>(bytesPerCluster);
                                DWORD br = 0;
                                if (SetFilePointerEx(hVol, li, nullptr, FILE_BEGIN) &&
                                    ReadFile(hVol, tmp.data(), static_cast<DWORD>(chunkB), &br, nullptr)) {
                                    alData.insert(alData.end(), tmp.begin(), tmp.begin() + br);
                                }
                            }
                            if (alData.size() > static_cast<size_t>(dSz)) alData.resize(static_cast<size_t>(dSz));
                        }
                    }
                    size_t ap = 0;
                    while (ap + 26 <= alData.size()) {
                        uint32_t eType = readU32(alData.data() + ap);
                        uint16_t eLen  = readU16(alData.data() + ap + 4);
                        uint8_t  eNLen = alData[ap + 6];
                        if (eLen < 26 || ap + eLen > alData.size()) break;
                        if (eType == 0x80 && eNLen == 0) {
                            uint64_t eFrn = readU64(alData.data() + ap + 16) & 0x0000FFFFFFFFFFFFULL;
                            if (eFrn != 0) outExtFrns.push_back(eFrn);
                        }
                        ap += eLen;
                    }
                }
                off += attrLen;
            }
        };

        std::vector<uint64_t> mftExtFrns;
        extractUnnamedDataExtents(rec0, mftExtFrns);
        std::sort(mftExtFrns.begin(), mftExtFrns.end());
        mftExtFrns.erase(std::unique(mftExtFrns.begin(), mftExtFrns.end()), mftExtFrns.end());
        for (uint64_t ef : mftExtFrns) {
            std::vector<uint8_t> eRec;
            if (fetchFixedRecord(ef, eRec)) {
                std::vector<uint64_t> unused;
                extractUnnamedDataExtents(eRec, unused);
            }
        }

        if (extents.empty()) {
            CloseHandle(hVol);
            setFail("Failed to decode $MFT cluster extents from Record #0.");
            return nullptr;
        }
        std::sort(extents.begin(), extents.end(), [](const MftExtent& a, const MftExtent& b) {
            return a.startVcn < b.startVcn;
        });

        int nThreads = (cfg.workerThreads > 0) ? cfg.workerThreads : ParallelScanner::defaultThreadCount();
        int parseThreads = (std::min)(nThreads, 12);
        telemetry.threadsUsed = parseThreads;

        constexpr size_t kChunkBytes = 4 * 1024 * 1024;
        const size_t alignUnit = static_cast<size_t>((std::max)(bytesPerCluster, bytesPerSector));
        const size_t alignedChunk = (kChunkBytes / alignUnit) * alignUnit;
        constexpr size_t kPoolSlots = 8;

        // Page-aligned RAII slab buffer (required for FILE_FLAG_NO_BUFFERING DMA and zero-copy async OVERLAPPED reads)
        struct AlignedSlab {
            uint8_t* ptr = nullptr;
            size_t   cap = 0;
            AlignedSlab() = default;
            explicit AlignedSlab(size_t sz) {
                if (sz > 0) {
                    ptr = static_cast<uint8_t*>(VirtualAlloc(nullptr, sz, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
                    if (ptr) cap = sz;
                }
            }
            ~AlignedSlab() {
                if (ptr) VirtualFree(ptr, 0, MEM_RELEASE);
            }
            AlignedSlab(const AlignedSlab&) = delete;
            AlignedSlab& operator=(const AlignedSlab&) = delete;
            AlignedSlab(AlignedSlab&& o) noexcept : ptr(o.ptr), cap(o.cap) { o.ptr = nullptr; o.cap = 0; }
            AlignedSlab& operator=(AlignedSlab&& o) noexcept {
                if (this != &o) {
                    if (ptr) VirtualFree(ptr, 0, MEM_RELEASE);
                    ptr = o.ptr; cap = o.cap;
                    o.ptr = nullptr; o.cap = 0;
                }
                return *this;
            }
            uint8_t* data() const noexcept { return ptr; }
        };

        struct ChunkSlot {
            AlignedSlab data;
            size_t validBytes = 0;
            uint64_t startFrn = 0;
        };

        // Open dedicated async OVERLAPPED handle for double-buffered DMA streaming (with optional FILE_FLAG_NO_BUFFERING)
        DWORD asyncFlags = FILE_FLAG_OVERLAPPED | (cfg.directIoMft ? FILE_FLAG_NO_BUFFERING : FILE_FLAG_SEQUENTIAL_SCAN);
        HANDLE hVolRead = CreateFileW(
            volDevice.c_str(),
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            asyncFlags,
            nullptr
        );
        bool useAsyncOverlapped = (hVolRead != INVALID_HANDLE_VALUE);
        if (!useAsyncOverlapped && cfg.directIoMft) {
            hVolRead = CreateFileW(
                volDevice.c_str(),
                GENERIC_READ,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr,
                OPEN_EXISTING,
                FILE_FLAG_OVERLAPPED | FILE_FLAG_SEQUENTIAL_SCAN,
                nullptr
            );
            useAsyncOverlapped = (hVolRead != INVALID_HANDLE_VALUE);
        }

        std::mutex pipeMtx;
        std::condition_variable cvFree;
        std::condition_variable cvReady;
        std::deque<ChunkSlot> freeSlots;
        std::deque<ChunkSlot> readySlots;
        bool readerDone = false;

        for (size_t i = 0; i < kPoolSlots; ++i) {
            ChunkSlot slot;
            slot.data = AlignedSlab(alignedChunk);
            if (!slot.data.data()) {
                if (hVolRead != INVALID_HANDLE_VALUE) CloseHandle(hVolRead);
                CloseHandle(hVol);
                setFail("VirtualAlloc failed for MFT DMA chunk buffer.");
                return nullptr;
            }
            freeSlots.push_back(std::move(slot));
        }

        std::atomic<uint64_t> recordsRead{0};
        std::atomic<bool> progressDone{false};
        std::thread ticker;
        bool isInteractive = (!cfg.quietMode && (cfg.forceInteractiveProgress || _isatty(_fileno(stderr)) != 0));
        if (isInteractive) {
            HANDLE hErr = GetStdHandle(STD_ERROR_HANDLE);
            DWORD mode = 0;
            if (GetConsoleMode(hErr, &mode)) SetConsoleMode(hErr, mode | 0x0004);
            ticker = std::thread([&]() {
                auto t0 = std::chrono::steady_clock::now();
                while (!progressDone.load(std::memory_order_relaxed)) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    if (progressDone.load(std::memory_order_relaxed)) break;
                    double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
                    uint64_t rr = recordsRead.load(std::memory_order_relaxed);
                    double pct = (totalRecords > 0) ? (static_cast<double>(rr) * 100.0 / static_cast<double>(totalRecords)) : 0.0;
                    if (pct > 100.0) pct = 100.0;
                    std::fprintf(stderr, "\r\x1b[2K[Scanning NTFS $MFT (Admin): %.1f%% (%llu / %llu records) | %.1fs | %d threads] ",
                                 pct, static_cast<unsigned long long>(rr), static_cast<unsigned long long>(totalRecords),
                                 sec, parseThreads);
                    std::fflush(stderr);
                }
                std::fprintf(stderr, "\r\x1b[2K");
                std::fflush(stderr);
            });
        }

        std::vector<WorkerParseResult> workers(parseThreads);
        size_t estPerWorker = static_cast<size_t>((totalRecords / static_cast<uint64_t>(parseThreads)) + 4096);
        for (auto& wk : workers) {
            wk.baseRecords.reserve((std::min)(estPerWorker, size_t(500000)));
        }

        std::vector<std::thread> parsers;
        parsers.reserve(parseThreads);
        for (int ti = 0; ti < parseThreads; ++ti) {
            parsers.emplace_back([&, ti]() {
                WorkerParseResult& wk = workers[ti];
                while (true) {
                    ChunkSlot slot;
                    {
                        std::unique_lock<std::mutex> lk(pipeMtx);
                        cvReady.wait(lk, [&]() { return !readySlots.empty() || readerDone; });
                        if (readySlots.empty() && readerDone) break;
                        slot = std::move(readySlots.front());
                        readySlots.pop_front();
                    }

                    size_t numRecs = slot.validBytes / recSize;
                    for (size_t i = 0; i < numRecs; ++i) {
                        uint8_t* rp = slot.data.data() + i * recSize;
                        if (!applyUsaFixup(rp, recSize)) continue;
                        ParsedRecord pr{};
                        if (parseFixedRecord(rp, recSize, slot.startFrn + i, vol, cfg.includeAltStreams, wk, pr)) {
                            if (pr.baseFrn == 0) wk.baseRecords.push_back(pr);
                            else wk.extRecords.push_back(pr);
                        }
                    }

                    {
                        std::lock_guard<std::mutex> lk(pipeMtx);
                        freeSlots.push_back(std::move(slot));
                    }
                    cvFree.notify_one();
                }
            });
        }

        // Pre-flatten all $MFT extent read operations (sector-aligned for FILE_FLAG_NO_BUFFERING + double-buffered OVERLAPPED DMA)
        struct MftReadOp {
            uint64_t diskOffset  = 0;
            uint64_t vcnOffset   = 0;
            DWORD    ioBytes     = 0;
            DWORD    validLimit  = 0;
        };
        std::vector<MftReadOp> readOps;
        readOps.reserve(static_cast<size_t>(mftValidBytes / alignedChunk) + extents.size() + 4);

        uint64_t bytesRemaining = mftValidBytes;
        for (const auto& ext : extents) {
            if (bytesRemaining == 0) break;
            uint64_t extBytes = ext.clusterCount * bytesPerCluster;
            uint64_t extStartByte = ext.startVcn * bytesPerCluster;
            if (extStartByte >= mftValidBytes) break;
            uint64_t toProcess = (std::min)(extBytes, mftValidBytes - extStartByte);
            if (ext.startLcn < 0) {
                bytesRemaining = (bytesRemaining > toProcess) ? (bytesRemaining - toProcess) : 0;
                continue;
            }
            uint64_t diskBase = static_cast<uint64_t>(ext.startLcn) * bytesPerCluster;
            uint64_t offInExt = 0;
            while (offInExt < toProcess) {
                uint64_t remValid = toProcess - offInExt;
                uint64_t remExt   = extBytes - offInExt;
                uint64_t want     = (std::min)(static_cast<uint64_t>(alignedChunk), remValid);
                uint64_t validLim = (want / recSize) * recSize;
                if (validLim == 0) break;

                // Round I/O transfer up to sector boundary within the extent so FILE_FLAG_NO_BUFFERING always succeeds
                uint64_t ioSz = ((want + bytesPerSector - 1) / bytesPerSector) * bytesPerSector;
                if (ioSz > alignedChunk) ioSz = alignedChunk;
                if (ioSz > remExt) ioSz = (remExt / bytesPerSector) * bytesPerSector;
                if (ioSz == 0) break;

                readOps.push_back(MftReadOp{
                    diskBase + offInExt,
                    extStartByte + offInExt,
                    static_cast<DWORD>(ioSz),
                    static_cast<DWORD>(validLim)
                });
                offInExt += want;
                bytesRemaining = (bytesRemaining > want) ? (bytesRemaining - want) : 0;
            }
        }

        if (useAsyncOverlapped && !readOps.empty()) {
            // Double-buffered async OVERLAPPED DMA producer: keeps 2 x 4 MB reads in flight simultaneously across extents!
            constexpr size_t kMaxInFlight = 2;
            struct InFlight {
                bool       active        = false;
                bool       completedSync = false;
                DWORD      syncBytes     = 0;
                ChunkSlot  slot;
                MftReadOp  op{};
                OVERLAPPED ov{};
                HANDLE     hEvent        = nullptr;
            };
            InFlight ring[kMaxInFlight]{};
            for (size_t i = 0; i < kMaxInFlight; ++i) {
                ring[i].hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            }

            size_t nextOp = 0;
            size_t head   = 0;
            size_t tail   = 0;
            size_t activeCount = 0;

            enum class SubmitStatus { Submitted, FailedContinue, Stop };

            auto submitOne = [&]() -> SubmitStatus {
                if (nextOp >= readOps.size() || activeCount >= kMaxInFlight) return SubmitStatus::Stop;
                if (g_cancelRequested.load(std::memory_order_relaxed)) {
                    telemetry.wasCancelled.store(true, std::memory_order_relaxed);
                    return SubmitStatus::Stop;
                }

                ChunkSlot slot;
                {
                    std::unique_lock<std::mutex> lk(pipeMtx);
                    cvFree.wait(lk, [&]() { return !freeSlots.empty(); });
                    slot = std::move(freeSlots.front());
                    freeSlots.pop_front();
                }

                InFlight& inf = ring[tail];
                inf.op = readOps[nextOp++];
                inf.slot = std::move(slot);
                inf.ov = OVERLAPPED{};
                inf.ov.Offset     = static_cast<DWORD>(inf.op.diskOffset & 0xFFFFFFFFULL);
                inf.ov.OffsetHigh = static_cast<DWORD>(inf.op.diskOffset >> 32);
                inf.ov.hEvent     = inf.hEvent;
                inf.completedSync = false;
                inf.syncBytes     = 0;
                if (inf.hEvent) ResetEvent(inf.hEvent);

                DWORD got = 0;
                BOOL ok = ReadFile(hVolRead, inf.slot.data.data(), inf.op.ioBytes, &got, &inf.ov);
                if (ok) {
                    inf.completedSync = true;
                    inf.syncBytes = got;
                    inf.active = true;
                    tail = (tail + 1) % kMaxInFlight;
                    ++activeCount;
                    return SubmitStatus::Submitted;
                }
                DWORD err = GetLastError();
                if (err == ERROR_IO_PENDING) {
                    inf.active = true;
                    tail = (tail + 1) % kMaxInFlight;
                    ++activeCount;
                    return SubmitStatus::Submitted;
                }
                // Single bad readOp: record access error and continue to remaining extents instead of aborting whole-disk scan
                telemetry.accessErrors.fetch_add(1, std::memory_order_relaxed);
                {
                    std::lock_guard<std::mutex> lk(pipeMtx);
                    freeSlots.push_back(std::move(inf.slot));
                }
                cvFree.notify_one();
                return SubmitStatus::FailedContinue;
            };

            while ((nextOp < readOps.size() && !g_cancelRequested.load(std::memory_order_relaxed)) || activeCount > 0) {
                while (activeCount < kMaxInFlight && nextOp < readOps.size() &&
                       !g_cancelRequested.load(std::memory_order_relaxed)) {
                    SubmitStatus st = submitOne();
                    if (st == SubmitStatus::Stop) break;
                    // On FailedContinue, loop advances to the next readOp without aborting remaining extents
                }
                if (activeCount == 0) {
                    if (nextOp >= readOps.size() || g_cancelRequested.load(std::memory_order_relaxed)) {
                        break;
                    }
                    continue;
                }

                InFlight& inf = ring[head];
                DWORD bytesRead = 0;
                bool readOk = false;
                if (inf.completedSync) {
                    bytesRead = inf.syncBytes;
                    readOk = (bytesRead > 0);
                } else {
                    while (true) {
                        DWORD wr = inf.hEvent ? WaitForSingleObject(inf.hEvent, 50) : WAIT_OBJECT_0;
                        if (wr == WAIT_OBJECT_0) {
                            readOk = (GetOverlappedResult(hVolRead, &inf.ov, &bytesRead, TRUE) != 0 && bytesRead > 0);
                            break;
                        }
                        if (g_cancelRequested.load(std::memory_order_relaxed)) {
                            telemetry.wasCancelled.store(true, std::memory_order_relaxed);
                            CancelIoEx(hVolRead, &inf.ov);
                            GetOverlappedResult(hVolRead, &inf.ov, &bytesRead, TRUE);
                            readOk = false;
                            break;
                        }
                    }
                }

                inf.active = false;
                head = (head + 1) % kMaxInFlight;
                --activeCount;

                if (readOk) {
                    size_t clamped = static_cast<size_t>((std::min)(bytesRead, inf.op.validLimit));
                    inf.slot.validBytes = (clamped / recSize) * recSize;
                    inf.slot.startFrn   = inf.op.vcnOffset / recSize;
                    recordsRead.fetch_add(inf.slot.validBytes / recSize, std::memory_order_relaxed);
                    {
                        std::lock_guard<std::mutex> lk(pipeMtx);
                        readySlots.push_back(std::move(inf.slot));
                    }
                    cvReady.notify_one();
                } else {
                    if (!g_cancelRequested.load(std::memory_order_relaxed)) {
                        telemetry.accessErrors.fetch_add(1, std::memory_order_relaxed);
                    }
                    {
                        std::lock_guard<std::mutex> lk(pipeMtx);
                        freeSlots.push_back(std::move(inf.slot));
                    }
                    cvFree.notify_one();
                }
            }

            for (size_t i = 0; i < kMaxInFlight; ++i) {
                if (ring[i].hEvent) CloseHandle(ring[i].hEvent);
            }
        } else {
            // Synchronous sequential fallback if overlapped volume handle could not be opened
            for (const auto& op : readOps) {
                if (g_cancelRequested.load(std::memory_order_relaxed)) {
                    telemetry.wasCancelled.store(true, std::memory_order_relaxed);
                    break;
                }
                ChunkSlot slot;
                {
                    std::unique_lock<std::mutex> lk(pipeMtx);
                    cvFree.wait(lk, [&]() { return !freeSlots.empty(); });
                    slot = std::move(freeSlots.front());
                    freeSlots.pop_front();
                }
                LARGE_INTEGER seekPos{};
                seekPos.QuadPart = static_cast<LONGLONG>(op.diskOffset);
                DWORD bytesRead = 0;
                if (!SetFilePointerEx(hVol, seekPos, nullptr, FILE_BEGIN) ||
                    !ReadFile(hVol, slot.data.data(), op.ioBytes, &bytesRead, nullptr) || bytesRead == 0) {
                    telemetry.accessErrors.fetch_add(1, std::memory_order_relaxed);
                    std::lock_guard<std::mutex> lk(pipeMtx);
                    freeSlots.push_back(std::move(slot));
                    continue;
                }
                size_t clamped = static_cast<size_t>((std::min)(bytesRead, op.validLimit));
                slot.validBytes = (clamped / recSize) * recSize;
                slot.startFrn   = op.vcnOffset / recSize;
                recordsRead.fetch_add(slot.validBytes / recSize, std::memory_order_relaxed);
                {
                    std::lock_guard<std::mutex> lk(pipeMtx);
                    readySlots.push_back(std::move(slot));
                }
                cvReady.notify_one();
            }
        }

        {
            std::lock_guard<std::mutex> lk(pipeMtx);
            readerDone = true;
        }
        cvReady.notify_all();
        for (auto& t : parsers) t.join();
        if (hVolRead != INVALID_HANDLE_VALUE) CloseHandle(hVolRead);
        CloseHandle(hVol);

        if (isInteractive && ticker.joinable()) {
            progressDone.store(true, std::memory_order_relaxed);
            ticker.join();
        }

        if (telemetry.wasCancelled.load(std::memory_order_relaxed)) {
            std::fprintf(stderr, "\n[AllocSight: Admin MFT scan interrupted by Ctrl+C. Compiling partial report...]\n");
            std::fflush(stderr);
        }

        return assembleTree(norm, vol, cfg, telemetry, totalRecords, targetRootFrn, workers);
    }
};

} // namespace allocsight
