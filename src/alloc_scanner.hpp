// SPDX-License-Identifier: MIT
// AllocSight - High-Concurrency Disk Allocation & AI Space Cleanup Engine
// Copyright (c) 2026 AllocSight Contributors

#pragma once
#include "alloc_types.hpp"
#include <winternl.h>
#include <atomic>
#include <array>
#include <mutex>
#include <thread>
#include <queue>
#include <deque>
#include <unordered_set>
#include <condition_variable>
#include <chrono>
#include <io.h>

#ifndef FILE_ATTRIBUTE_RECALL_ON_OPEN
#define FILE_ATTRIBUTE_RECALL_ON_OPEN 0x00040000UL
#endif
#ifndef FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS
#define FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS 0x00400000UL
#endif
#ifndef IsReparseTagNameSurrogate
#define IsReparseTagNameSurrogate(_tag) (((_tag) & 0x20000000UL) != 0)
#endif
#ifndef FILE_DIRECTORY_FILE
#define FILE_DIRECTORY_FILE 0x00000001UL
#endif
#ifndef FILE_SYNCHRONOUS_IO_NONALERT
#define FILE_SYNCHRONOUS_IO_NONALERT 0x00000020UL
#endif
#ifndef FILE_OPEN_FOR_BACKUP_INTENT
#define FILE_OPEN_FOR_BACKUP_INTENT 0x00004000UL
#endif
#ifndef FILE_OPEN_REPARSE_POINT
#define FILE_OPEN_REPARSE_POINT 0x00200000UL
#endif
#ifndef IO_REPARSE_TAG_WOF
#define IO_REPARSE_TAG_WOF 0x80000017UL
#endif

namespace allocsight {

// Global cancellation flag for graceful Ctrl+C handling
inline std::atomic<bool> g_cancelRequested{false};

inline BOOL WINAPI ConsoleCtrlHandler(DWORD ctrlType) {
    if (ctrlType == CTRL_C_EVENT || ctrlType == CTRL_BREAK_EVENT) {
        g_cancelRequested.store(true, std::memory_order_relaxed);
        return TRUE;
    }
    return FALSE;
}

struct AltStreamEntry {
    std::wstring streamName;
    int64_t byteLength = 0;
};

// Enumerates NTFS Alternate Data Streams using documented Win32 FindFirstStreamW / FindNextStreamW API
class NtfsStreamInspector {
public:
    static std::vector<AltStreamEntry> enumerateStreams(const std::wstring& path, uint32_t attrs) {
        std::vector<AltStreamEntry> out;
        if ((attrs & (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN)) != 0) {
            return out;
        }

        std::wstring longPath = ensureLongPathPrefix(path);
        WIN32_FIND_STREAM_DATA streamData{};
        HANDLE hFind = FindFirstStreamW(longPath.c_str(), FindStreamInfoStandard, &streamData, 0);
        if (hFind == INVALID_HANDLE_VALUE) {
            return out;
        }

        do {
            std::wstring sname(streamData.cStreamName);
            // Skip the primary default file stream ("::$DATA") and directory index streams
            if (!sname.empty() && sname != L"::$DATA" && sname.rfind(L"::$", 0) != 0) {
                out.push_back(AltStreamEntry{sname, streamData.StreamSize.QuadPart});
            }
        } while (FindNextStreamW(hFind, &streamData));

        FindClose(hFind);
        return out;
    }
};

struct ScanConfig {
    bool includeAltStreams        = false;
    bool detectHardLinks          = false;
    int  workerThreads            = 0; // 0 = auto-detect hardware concurrency (up to 16)
    int  maxScanDepth             = -1;
    bool quietMode                = false;
    bool needModifiedTime         = true;  // False for tree/categories without time filters (2x faster on MTP)
    bool noCache                  = false; // Bypass 180s ADB/MTP snapshot cache and force live rescan
    bool directIoMft              = false; // Opt-in FILE_FLAG_NO_BUFFERING for raw $MFT DMA reads
    bool forceInteractiveProgress = false; // Enabled by UAC Named Pipe relay when parent stderr is an interactive TTY
};

struct ScanTelemetry {
    std::atomic<uint64_t> filesCount{0};
    std::atomic<uint64_t> dirsCount{0};
    std::atomic<uint64_t> altStreamsCount{0};
    std::atomic<uint64_t> hardLinksCount{0};
    std::atomic<int64_t>  hardLinksBytesSaved{0};
    std::atomic<uint64_t> accessErrors{0};
    std::atomic<uint64_t> reparsePointsSkipped{0};
    std::atomic<uint64_t> cloudPlaceholdersCount{0};
    std::atomic<int64_t>  cloudPlaceholdersLogicalBytes{0};
    std::atomic<int64_t>  logicalTotal{0};
    std::atomic<int64_t>  allocatedTotal{0};
    std::atomic<bool>     wasCancelled{false};
    bool     backupPrivilegeEnabled   = false;
    int      threadsUsed              = 1;
    int64_t  diskstatsCacheAgeSec     = -1;
    bool     diskstatsStale           = false;
    bool     diskstatsExceedsLiveDf   = false;
    int64_t  diskstatsOverflowBytes   = 0;
    int64_t  crossPartitionDedupBytes = 0;
    bool     fromSnapshotCache        = false;
    int64_t  snapshotCacheAgeSec      = -1;
    int64_t  ntfsMetadataBytes        = 0;

    // High safety ceiling only against pathological infinite loops; preserves full untruncated lists on real disks
    static constexpr size_t kMaxInaccessibleEntries = 100000;
    static constexpr size_t kMaxReparseEntries      = 100000;
    std::atomic<size_t> inaccessibleRecorded{0};
    std::atomic<size_t> reparseRecorded{0};
    std::mutex sampleMtx;
    std::vector<std::string> inaccessiblePaths;
    std::vector<std::string> reparsePoints;

    void recordInaccessiblePath(const std::wstring& pathW) {
        if (inaccessibleRecorded.load(std::memory_order_relaxed) >= kMaxInaccessibleEntries) return;
        std::lock_guard<std::mutex> lk(sampleMtx);
        if (inaccessiblePaths.size() < kMaxInaccessibleEntries) {
            inaccessiblePaths.push_back(wideToUtf8(pathW));
            inaccessibleRecorded.store(inaccessiblePaths.size(), std::memory_order_relaxed);
        }
    }

    void recordInaccessiblePathUtf8(std::string pathUtf8) {
        if (inaccessibleRecorded.load(std::memory_order_relaxed) >= kMaxInaccessibleEntries) return;
        std::lock_guard<std::mutex> lk(sampleMtx);
        if (inaccessiblePaths.size() < kMaxInaccessibleEntries) {
            inaccessiblePaths.push_back(std::move(pathUtf8));
            inaccessibleRecorded.store(inaccessiblePaths.size(), std::memory_order_relaxed);
        }
    }

    void recordReparsePoint(const std::wstring& pathW) {
        if (reparseRecorded.load(std::memory_order_relaxed) >= kMaxReparseEntries) return;
        std::lock_guard<std::mutex> lk(sampleMtx);
        if (reparsePoints.size() < kMaxReparseEntries) {
            reparsePoints.push_back(wideToUtf8(pathW));
            reparseRecorded.store(reparsePoints.size(), std::memory_order_relaxed);
        }
    }
};

// Native NT directory enumeration structs & function pointers (resolved dynamically from ntdll.dll)
namespace nt_detail {

struct AllocFileFullDirInfo {
    ULONG         NextEntryOffset;
    ULONG         FileIndex;
    LARGE_INTEGER CreationTime;
    LARGE_INTEGER LastAccessTime;
    LARGE_INTEGER LastWriteTime;
    LARGE_INTEGER ChangeTime;
    LARGE_INTEGER EndOfFile;
    LARGE_INTEGER AllocationSize;
    ULONG         FileAttributes;
    ULONG         FileNameLength;
    ULONG         EaSize; // Holds ReparseTag when FILE_ATTRIBUTE_REPARSE_POINT is set
    WCHAR         FileName[1];
};

struct AllocFileIdFullDirInfo {
    ULONG         NextEntryOffset;
    ULONG         FileIndex;
    LARGE_INTEGER CreationTime;
    LARGE_INTEGER LastAccessTime;
    LARGE_INTEGER LastWriteTime;
    LARGE_INTEGER ChangeTime;
    LARGE_INTEGER EndOfFile;
    LARGE_INTEGER AllocationSize;
    ULONG         FileAttributes;
    ULONG         FileNameLength;
    ULONG         EaSize; // Holds ReparseTag when FILE_ATTRIBUTE_REPARSE_POINT is set
    LARGE_INTEGER FileId;
    WCHAR         FileName[1];
};

using PFN_NtQueryDirectoryFile = NTSTATUS (NTAPI *)(
    HANDLE FileHandle,
    HANDLE Event,
    PIO_APC_ROUTINE ApcRoutine,
    PVOID ApcContext,
    PIO_STATUS_BLOCK IoStatusBlock,
    PVOID FileInformation,
    ULONG Length,
    ULONG FileInformationClass,
    BOOLEAN ReturnSingleEntry,
    PUNICODE_STRING FileName,
    BOOLEAN RestartScan
);

using PFN_NtOpenFile = NTSTATUS (NTAPI *)(
    PHANDLE FileHandle,
    ACCESS_MASK DesiredAccess,
    POBJECT_ATTRIBUTES ObjectAttributes,
    PIO_STATUS_BLOCK IoStatusBlock,
    ULONG ShareAccess,
    ULONG OpenOptions
);

using PFN_NtClose = NTSTATUS (NTAPI *)(HANDLE Handle);

constexpr ULONG kFileFullDirectoryInformation   = 2;
constexpr ULONG kFileIdFullDirectoryInformation = 38;
constexpr NTSTATUS kStatusNoMoreFiles      = static_cast<NTSTATUS>(0x80000006L);
constexpr NTSTATUS kStatusInvalidInfoClass = static_cast<NTSTATUS>(0xC0000003L);
constexpr NTSTATUS kStatusInvalidParameter = static_cast<NTSTATUS>(0xC000000DL);
constexpr NTSTATUS kStatusNotSupported     = static_cast<NTSTATUS>(0xC00000BBL);

struct NtApiTable {
    PFN_NtQueryDirectoryFile queryDirectoryFile = nullptr;
    PFN_NtOpenFile           openFile           = nullptr;
    PFN_NtClose              closeHandle        = nullptr;

    bool available() const noexcept {
        return queryDirectoryFile != nullptr && openFile != nullptr && closeHandle != nullptr;
    }

    static const NtApiTable& instance() {
        static const NtApiTable tbl = []() {
            NtApiTable t{};
            HMODULE h = GetModuleHandleW(L"ntdll.dll");
            if (h) {
                t.queryDirectoryFile = reinterpret_cast<PFN_NtQueryDirectoryFile>(
                    reinterpret_cast<void*>(GetProcAddress(h, "NtQueryDirectoryFile")));
                t.openFile           = reinterpret_cast<PFN_NtOpenFile>(
                    reinterpret_cast<void*>(GetProcAddress(h, "NtOpenFile")));
                t.closeHandle        = reinterpret_cast<PFN_NtClose>(
                    reinterpret_cast<void*>(GetProcAddress(h, "NtClose")));
            }
            return t;
        }();
        return tbl;
    }
};

} // namespace nt_detail

class ParallelScanner {
public:
    static int defaultThreadCount() {
        unsigned int hw = std::thread::hardware_concurrency();
        if (hw == 0) return 12;
        return static_cast<int>((std::min)(16u, (std::max)(8u, hw)));
    }

    static std::wstring normalizePath(std::wstring p) {
        for (wchar_t& c : p) {
            if (c == L'/') c = L'\\';
        }
        while (p.size() > 1 && p.back() == L'\\') {
            p.pop_back();
        }
        return p;
    }

    static inline bool needsPhysicalQuery(uint32_t attrs, uint32_t reparseTag = 0) noexcept {
        return (attrs & (FILE_ATTRIBUTE_SPARSE_FILE | FILE_ATTRIBUTE_COMPRESSED)) != 0 ||
               ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0 && reparseTag == IO_REPARSE_TAG_WOF);
    }

    static inline int64_t computeAllocatedFast(
        uint32_t attrs,
        int64_t logicalSize,
        const VolumeMetrics& vol
    ) {
        if ((attrs & (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN)) != 0) {
            return 0;
        }
        return vol.alignToCluster(logicalSize);
    }

    // Use kernel-reported AllocationSize from NtQueryDirectoryFile directly:
    // On NTFS, small MFT-resident files (< ~700 B) report AllocationSize = roundUp8(EoF) < clusterBytes
    // and consume 0 external data clusters (exact parity with Windows Explorer & raw $MFT nonRes == 0).
    static inline int64_t computeAllocatedFromNt(
        uint32_t attrs,
        int64_t logicalSize,
        int64_t ntAlloc,
        const VolumeMetrics& vol,
        bool isNtfs
    ) noexcept {
        if ((attrs & (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN)) != 0) {
            return 0;
        }
        if (logicalSize <= 0 && ntAlloc <= 0) return 0;
        if (isNtfs && ntAlloc >= 0 && ntAlloc < vol.clusterBytes) {
            return 0;
        }
        if (ntAlloc > 0) {
            return vol.alignToCluster(ntAlloc);
        }
        if (ntAlloc == 0) {
            return 0;
        }
        return vol.alignToCluster(logicalSize);
    }

    static int64_t computeAllocatedBytes(
        const std::wstring& fullPath,
        uint32_t attrs,
        int64_t logicalSize,
        const VolumeMetrics& vol
    ) {
        // Cloud-only unpinned placeholders occupy 0 local disk clusters
        if ((attrs & (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN)) != 0) {
            return 0;
        }
        int64_t rawBytes = logicalSize;
        if ((attrs & (FILE_ATTRIBUTE_SPARSE_FILE | FILE_ATTRIBUTE_COMPRESSED | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) {
            DWORD high = 0;
            std::wstring longPath = ensureLongPathPrefix(fullPath);
            DWORD low = GetCompressedFileSizeW(longPath.c_str(), &high);
            if (low != INVALID_FILE_SIZE || GetLastError() == NO_ERROR) {
                rawBytes = (static_cast<int64_t>(high) << 32) | static_cast<int64_t>(low);
            }
        }
        return vol.alignToCluster(rawBytes);
    }

    static inline bool isSafeReparseTag(uint32_t attrs, uint32_t tag) noexcept {
        if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            if (IsReparseTagNameSurrogate(tag) ||
                tag == IO_REPARSE_TAG_SYMLINK ||
                tag == IO_REPARSE_TAG_MOUNT_POINT) {
                return false;
            }
        }
        return true;
    }

    // Prevent directory cycles caused by symbolic links or volume mount junctions
    // using standard <winnt.h> reparse tag classification macros
    static bool isSafeDirectoryTraversal(const WIN32_FIND_DATAW& fd) {
        return isSafeReparseTag(fd.dwFileAttributes, fd.dwReserved0);
    }

    static FsNodePtr scan(
        const std::wstring& targetPath,
        const ScanConfig& cfg,
        ScanTelemetry& telemetry,
        VolumeMetrics* outVol = nullptr
    ) {
        telemetry.backupPrivilegeEnabled = tryAcquireBackupPrivilege();
        std::wstring norm = normalizePath(targetPath);

        std::wstring query = (norm.size() == 2 && norm[1] == L':') ? (norm + L"\\") : norm;
        DWORD reqLen = GetFullPathNameW(query.c_str(), 0, nullptr, nullptr);
        if (reqLen > 0) {
            std::wstring resolved(reqLen, L'\0');
            DWORD written = GetFullPathNameW(query.c_str(), reqLen, resolved.data(), nullptr);
            if (written > 0 && written < reqLen) {
                resolved.resize(written);
                norm = normalizePath(std::move(resolved));
            }
        }

        std::wstring longNorm = ensureLongPathPrefix(norm);
        DWORD rootAttrs = GetFileAttributesW(longNorm.c_str());
        if (rootAttrs == INVALID_FILE_ATTRIBUTES) {
            DWORD err = GetLastError();
            if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND ||
                err == ERROR_INVALID_NAME || err == ERROR_BAD_NETPATH || err == ERROR_NOT_READY) {
                if (!cfg.quietMode) {
                    std::fprintf(stderr, "[ERROR] Target path does not exist or device is not ready: %s\n", wideToUtf8(norm).c_str());
                }
                return nullptr;
            }
        } else if ((rootAttrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            if (!cfg.quietMode) {
                std::fprintf(stderr, "[ERROR] Target path is a file, expected a directory or volume: %s\n", wideToUtf8(norm).c_str());
            }
            return nullptr;
        }

        VolumeMetrics vol(norm);
        if (outVol) *outVol = vol;

        const bool isNtfs = (asciiLower(vol.fileSystemName) == "ntfs");
        bool checkStreams = cfg.includeAltStreams && vol.supportsStreams;
        const auto& ntApi = nt_detail::NtApiTable::instance();

        auto rootArena = std::make_unique<NodeArena>();
        FsNode* root = rootArena->create<FsNode>();
        root->kind = vol.isVolumeRoot ? EntryKind::Volume : EntryKind::Directory;
        wchar_t* rootNameBuf = rootArena->copyWideString(norm.c_str(), norm.size());
        root->name = std::wstring_view(rootNameBuf, norm.size());
        root->volumeTotalBytes = vol.totalCapacity;
        root->volumeFreeBytes  = vol.freeBytes;

        FILETIME nowFt = nowFileTime();
        root->createdAt  = nowFt;
        root->accessedAt = nowFt;
        root->modifiedAt = nowFt;

        // Zero-string work item: full paths are only reconstructed on queue steals or rare metadata fallbacks
        struct DirTask {
            FsNode* dirNode;
            int depth;
        };

        std::mutex mtx;
        std::condition_variable cv;
        std::deque<DirTask> taskQueue;
        std::atomic<int> busyWorkers{0};
        bool finished = false;

        // 64-shard open-addressing uint64_t FileId set (zero per-element malloc; 0-CreateFileW hardlink dedup)
        struct HardLinkShard {
            std::mutex mtx;
            FlatUint64Set seen;
        };
        constexpr size_t kHardLinkShards = 64;
        std::array<HardLinkShard, kHardLinkShards> hardLinkShards;

        // Track if volume supports FileIdFullDirectoryInformation (automatically degrades on FAT32/exFAT/legacy SMB)
        std::atomic<bool> fileIdSupported{cfg.detectHardLinks && ntApi.available()};

        taskQueue.push_back(DirTask{root, 0});
        telemetry.dirsCount.fetch_add(1, std::memory_order_relaxed);

        int nThreads = (cfg.workerThreads > 0) ? cfg.workerThreads : defaultThreadCount();
        telemetry.threadsUsed = nThreads;
        std::vector<std::thread> pool;
        pool.reserve(nThreads);

        std::atomic<bool> progressDone{false};
        std::thread ticker;
        bool isInteractive = (!cfg.quietMode && (cfg.forceInteractiveProgress || _isatty(_fileno(stderr)) != 0));
        if (isInteractive) {
            HANDLE hErr = GetStdHandle(STD_ERROR_HANDLE);
            DWORD mode = 0;
            if (GetConsoleMode(hErr, &mode)) {
                SetConsoleMode(hErr, mode | 0x0004 /* ENABLE_VIRTUAL_TERMINAL_PROCESSING */);
            }
            ticker = std::thread([&]() {
                auto t0 = std::chrono::steady_clock::now();
                while (!progressDone.load(std::memory_order_relaxed)) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(120));
                    if (progressDone.load(std::memory_order_relaxed)) break;
                    auto now = std::chrono::steady_clock::now();
                    double sec = std::chrono::duration<double>(now - t0).count();
                    uint64_t fc = telemetry.filesCount.load(std::memory_order_relaxed);
                    uint64_t dc = telemetry.dirsCount.load(std::memory_order_relaxed);
                    int64_t allocTot = telemetry.allocatedTotal.load(std::memory_order_relaxed);
                    std::fprintf(stderr, "\r\x1b[2K[Scanning: %llu files, %llu dirs | %s | %.1fs | %d threads] ",
                                 static_cast<unsigned long long>(fc),
                                 static_cast<unsigned long long>(dc),
                                 humanBytes(allocTot).c_str(),
                                 sec,
                                 telemetry.threadsUsed);
                    std::fflush(stderr);
                }
                std::fprintf(stderr, "\r\x1b[2K");
                std::fflush(stderr);
            });
        }

        std::mutex arenaMtx;

        auto openFullDirHandle = [](FsNode* node) -> HANDLE {
            std::wstring fp = ensureLongPathPrefix(node->fullPath());
            if ((fp.size() == 6 && fp[5] == L':') ||
                (node->isVolume() && !fp.empty() && fp.back() != L'\\')) {
                fp.push_back(L'\\');
            }
            return CreateFileW(
                fp.c_str(),
                FILE_LIST_DIRECTORY | SYNCHRONIZE,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr,
                OPEN_EXISTING,
                FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
                nullptr
            );
        };

        auto checkHardLinkId = [&](uint64_t fid, FsNode* fileNode, int64_t allocSz,
                                   uint64_t& lHardLinks, int64_t& lHardLinkSaved) {
            if (fid == 0) return;
            uint64_t mix = (fid ^ (fid >> 17)) * 0x9e3779b97f4a7c15ULL;
            size_t shardIdx = static_cast<size_t>(mix >> 58) & (kHardLinkShards - 1);
            bool isDup = false;
            {
                std::lock_guard<std::mutex> lk(hardLinkShards[shardIdx].mtx);
                isDup = !hardLinkShards[shardIdx].seen.insert(fid);
            }
            if (isDup) {
                fileNode->isHardLink = true;
                ++lHardLinks;
                lHardLinkSaved += allocSz;
            }
        };

        auto checkHardLinkFallback = [&](FsNode* fileNode, int64_t allocSz,
                                         uint64_t& lHardLinks, int64_t& lHardLinkSaved) {
            std::wstring longP = ensureLongPathPrefix(fileNode->fullPath());
            HANDLE hF = CreateFileW(
                longP.c_str(),
                FILE_READ_ATTRIBUTES,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr,
                OPEN_EXISTING,
                FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
                nullptr
            );
            if (hF != INVALID_HANDLE_VALUE) {
                BY_HANDLE_FILE_INFORMATION bhfi{};
                if (GetFileInformationByHandle(hF, &bhfi) && bhfi.nNumberOfLinks > 1) {
                    uint64_t fid = (static_cast<uint64_t>(bhfi.nFileIndexHigh) << 32) | bhfi.nFileIndexLow;
                    checkHardLinkId(fid, fileNode, allocSz, lHardLinks, lHardLinkSaved);
                }
                CloseHandle(hF);
            }
        };

        auto workerLoop = [&]() {
            NodeArena localArena;
            std::vector<DirTask> localTasks;
            // Flat reusable pointer stacks indexed by recursion base (zero per-dir std::vector heap allocs)
            std::vector<FsNode*> dirStack;
            std::vector<FsNode*> fileStack;
            constexpr ULONG kFirstBufBytes = 64 * 1024;
            constexpr ULONG kNextBufBytes  = 128 * 1024;
            std::vector<BYTE> ioBuf(ntApi.available() ? kNextBufBytes : 0);

            localTasks.reserve(64);
            dirStack.reserve(1024);
            fileStack.reserve(1024);

            // Thread-local batched telemetry counters (eliminates per-file cross-core atomic cache-line bouncing)
            uint64_t lFiles = 0, lDirs = 0, lErrs = 0, lAds = 0, lHardLinks = 0, lReparse = 0, lCloudCnt = 0;
            int64_t  lLog = 0, lAlloc = 0, lHardLinkSaved = 0, lCloudLog = 0;

            auto flushTelemetry = [&](bool force) {
                if (!force && lFiles < 256 && lDirs < 32 && lErrs < 8) return;
                if (lFiles)         { telemetry.filesCount.fetch_add(lFiles, std::memory_order_relaxed); lFiles = 0; }
                if (lDirs)          { telemetry.dirsCount.fetch_add(lDirs, std::memory_order_relaxed); lDirs = 0; }
                if (lErrs)          { telemetry.accessErrors.fetch_add(lErrs, std::memory_order_relaxed); lErrs = 0; }
                if (lAds)           { telemetry.altStreamsCount.fetch_add(lAds, std::memory_order_relaxed); lAds = 0; }
                if (lHardLinks)     { telemetry.hardLinksCount.fetch_add(lHardLinks, std::memory_order_relaxed); lHardLinks = 0; }
                if (lHardLinkSaved) { telemetry.hardLinksBytesSaved.fetch_add(lHardLinkSaved, std::memory_order_relaxed); lHardLinkSaved = 0; }
                if (lReparse)       { telemetry.reparsePointsSkipped.fetch_add(lReparse, std::memory_order_relaxed); lReparse = 0; }
                if (lCloudCnt)      { telemetry.cloudPlaceholdersCount.fetch_add(lCloudCnt, std::memory_order_relaxed); lCloudCnt = 0; }
                if (lCloudLog)      { telemetry.cloudPlaceholdersLogicalBytes.fetch_add(lCloudLog, std::memory_order_relaxed); lCloudLog = 0; }
                if (lLog)           { telemetry.logicalTotal.fetch_add(lLog, std::memory_order_relaxed); lLog = 0; }
                if (lAlloc)         { telemetry.allocatedTotal.fetch_add(lAlloc, std::memory_order_relaxed); lAlloc = 0; }
            };

            bool isBusy = false;

            auto finalizeThread = [&]() {
                flushTelemetry(true);
                std::lock_guard<std::mutex> lk(arenaMtx);
                rootArena->mergeFrom(std::move(localArena));
            };

            auto appendAltStreams = [&](FsNode* entryNode, FsNode* parentDir, uint32_t attrs,
                                        const FILETIME& cFt, const FILETIME& aFt, const FILETIME& wFt) {
                std::wstring fullP = entryNode->fullPath();
                for (const auto& s : NtfsStreamInspector::enumerateStreams(fullP, attrs)) {
                    std::wstring streamFullName;
                    streamFullName.reserve(entryNode->name.size() + s.streamName.size());
                    streamFullName.append(entryNode->name.data(), entryNode->name.size());
                    streamFullName.append(s.streamName);
                    wchar_t* sBuf = localArena.copyWideString(streamFullName.c_str(), streamFullName.size());
                    FsNode* sNode = localArena.create<FsNode>();
                    sNode->kind = EntryKind::RegularFile;
                    sNode->name = std::wstring_view(sBuf, streamFullName.size());
                    sNode->logicalBytes = s.byteLength;
                    sNode->allocatedBytes = vol.alignToCluster(s.byteLength);
                    sNode->winAttrs = attrs;
                    sNode->createdAt = cFt;
                    sNode->accessedAt = aFt;
                    sNode->modifiedAt = wFt;
                    sNode->isAltStream = true;
                    sNode->parent = parentDir;
                    fileStack.push_back(sNode);
                    ++lAds;
                    lLog += sNode->logicalBytes;
                    lAlloc += sNode->allocatedBytes;
                }
            };

            // Fallback enumerator using FindFirstFileExW (used if ntdll API unavailable or unsupported on exotic FS)
            auto enumerateWithFindFirst = [&](FsNode* dirNode, size_t& outDirCount, size_t& outFileCount) {
                size_t dirBase = dirStack.size();
                size_t fileBase = fileStack.size();
                std::wstring pat = ensureLongPathPrefix(dirNode->fullPath());
                if (!pat.empty() && pat.back() != L'\\') pat.push_back(L'\\');
                pat.push_back(L'*');

                WIN32_FIND_DATAW fd{};
                HANDLE hFind = FindFirstFileExW(
                    pat.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
                if (hFind == INVALID_HANDLE_VALUE) {
                    ++lErrs;
                    if (telemetry.inaccessibleRecorded.load(std::memory_order_relaxed) < ScanTelemetry::kMaxInaccessibleEntries) {
                        telemetry.recordInaccessiblePath(dirNode->fullPath());
                    }
                } else {
                    do {
                        const wchar_t* entryName = fd.cFileName;
                        if (entryName[0] == L'.' && (entryName[1] == L'\0' || (entryName[1] == L'.' && entryName[2] == L'\0'))) {
                            continue;
                        }
                        if (!isSafeDirectoryTraversal(fd)) {
                            ++lReparse;
                            if (telemetry.reparseRecorded.load(std::memory_order_relaxed) < ScanTelemetry::kMaxReparseEntries) {
                                std::wstring rp = dirNode->fullPath();
                                if (!rp.empty() && rp.back() != L'\\') rp.push_back(L'\\');
                                rp.append(entryName);
                                telemetry.recordReparsePoint(rp);
                            }
                            continue;
                        }

                        size_t nameLen = wcslen(entryName);
                        wchar_t* nameBuf = localArena.copyWideString(entryName, nameLen);
                        FsNode* node = localArena.create<FsNode>();
                        node->name = std::wstring_view(nameBuf, nameLen);
                        node->winAttrs = fd.dwFileAttributes;
                        node->createdAt = fd.ftCreationTime;
                        node->accessedAt = fd.ftLastAccessTime;
                        node->modifiedAt = fd.ftLastWriteTime;
                        node->parent = dirNode;

                        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                            node->kind = EntryKind::Directory;
                            if (checkStreams) {
                                appendAltStreams(node, dirNode, fd.dwFileAttributes, fd.ftCreationTime, fd.ftLastAccessTime, fd.ftLastWriteTime);
                            }
                            dirStack.push_back(node);
                            ++lDirs;
                        } else {
                            int64_t logSz = (static_cast<int64_t>(fd.nFileSizeHigh) << 32) | static_cast<int64_t>(fd.nFileSizeLow);
                            if ((fd.dwFileAttributes & (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN)) != 0) {
                                ++lCloudCnt;
                                lCloudLog += logSz;
                            }
                            int64_t allocSz = needsPhysicalQuery(fd.dwFileAttributes, fd.dwReserved0)
                                ? computeAllocatedBytes(node->fullPath(), fd.dwFileAttributes, logSz, vol)
                                : computeAllocatedFast(fd.dwFileAttributes, logSz, vol);
                            node->kind = EntryKind::RegularFile;
                            node->logicalBytes = logSz;
                            node->allocatedBytes = allocSz;
                            if (cfg.detectHardLinks) {
                                checkHardLinkFallback(node, allocSz, lHardLinks, lHardLinkSaved);
                            }
                            if (checkStreams && !node->isHardLink) {
                                appendAltStreams(node, dirNode, fd.dwFileAttributes, fd.ftCreationTime, fd.ftLastAccessTime, fd.ftLastWriteTime);
                            }
                            fileStack.push_back(node);
                            ++lFiles;
                            lLog += logSz;
                            if (!node->isHardLink) lAlloc += allocSz;
                        }
                    } while (FindNextFileW(hFind, &fd));
                    FindClose(hFind);
                }
                outDirCount  = dirStack.size() - dirBase;
                outFileCount = fileStack.size() - fileBase;
            };

            // Fast native NT recursive directory scanner using parent-relative NtOpenFile handles
            auto scanDirHandle = [&](auto& self, HANDLE hDir, FsNode* dirNode, int depth, int recDepth) -> void {
                if (g_cancelRequested.load(std::memory_order_relaxed)) return;

                const size_t dirBase  = dirStack.size();
                const size_t fileBase = fileStack.size();

                bool useFileId = fileIdSupported.load(std::memory_order_relaxed);
                ULONG infoClass = useFileId
                    ? nt_detail::kFileIdFullDirectoryInformation
                    : nt_detail::kFileFullDirectoryInformation;

                IO_STATUS_BLOCK iosb{};
                BOOLEAN restart = TRUE;
                ULONG curBufLen = kFirstBufBytes;
                bool fallbackFind = false;

                while (true) {
                    if (g_cancelRequested.load(std::memory_order_relaxed)) break;

                    NTSTATUS st = ntApi.queryDirectoryFile(
                        hDir, nullptr, nullptr, nullptr, &iosb,
                        ioBuf.data(), curBufLen, infoClass, FALSE, nullptr, restart);

                    if (restart && st < 0 &&
                        (st == nt_detail::kStatusInvalidInfoClass ||
                         st == nt_detail::kStatusNotSupported ||
                         st == nt_detail::kStatusInvalidParameter)) {
                        if (useFileId) {
                            // Volume (e.g. FAT32/exFAT) doesn't support FileIdFullDirectoryInformation: retry with class 2
                            fileIdSupported.store(false, std::memory_order_relaxed);
                            useFileId = false;
                            infoClass = nt_detail::kFileFullDirectoryInformation;
                            continue;
                        } else {
                            fallbackFind = true;
                            break;
                        }
                    }

                    restart = FALSE;
                    curBufLen = kNextBufBytes;

                    if (st == nt_detail::kStatusNoMoreFiles || st < 0 || iosb.Information == 0) {
                        break;
                    }

                    BYTE* ptr = ioBuf.data();
                    while (true) {
                        ULONG nextOff = 0, attrs = 0, nameBytes = 0, eaSize = 0;
                        int64_t eof = 0;
                        int64_t ntAlloc = -1;
                        uint64_t fid = 0;
                        LARGE_INTEGER cTime{}, aTime{}, wTime{};
                        const wchar_t* fname = nullptr;

                        if (useFileId) {
                            const auto* inf = reinterpret_cast<const nt_detail::AllocFileIdFullDirInfo*>(ptr);
                            nextOff   = inf->NextEntryOffset;
                            attrs     = inf->FileAttributes;
                            nameBytes = inf->FileNameLength;
                            eaSize    = inf->EaSize;
                            eof       = inf->EndOfFile.QuadPart;
                            ntAlloc   = inf->AllocationSize.QuadPart;
                            fid       = static_cast<uint64_t>(inf->FileId.QuadPart);
                            cTime     = inf->CreationTime;
                            aTime     = inf->LastAccessTime;
                            wTime     = inf->LastWriteTime;
                            fname     = inf->FileName;
                        } else {
                            const auto* inf = reinterpret_cast<const nt_detail::AllocFileFullDirInfo*>(ptr);
                            nextOff   = inf->NextEntryOffset;
                            attrs     = inf->FileAttributes;
                            nameBytes = inf->FileNameLength;
                            eaSize    = inf->EaSize;
                            eof       = inf->EndOfFile.QuadPart;
                            ntAlloc   = inf->AllocationSize.QuadPart;
                            cTime     = inf->CreationTime;
                            aTime     = inf->LastAccessTime;
                            wTime     = inf->LastWriteTime;
                            fname     = inf->FileName;
                        }

                        size_t nlen = nameBytes / sizeof(wchar_t);
                        bool isDot = (nlen == 1 && fname[0] == L'.') ||
                                     (nlen == 2 && fname[0] == L'.' && fname[1] == L'.');
                        if (!isDot && !isSafeReparseTag(attrs, eaSize)) {
                            ++lReparse;
                            if (telemetry.reparseRecorded.load(std::memory_order_relaxed) < ScanTelemetry::kMaxReparseEntries) {
                                std::wstring rp = dirNode->fullPath();
                                if (!rp.empty() && rp.back() != L'\\') rp.push_back(L'\\');
                                rp.append(fname, nlen);
                                telemetry.recordReparsePoint(rp);
                            }
                        } else if (!isDot) {
                            wchar_t* nameBuf = localArena.copyWideString(fname, nlen);
                            FsNode* node = localArena.create<FsNode>();
                            node->name = std::wstring_view(nameBuf, nlen);
                            node->winAttrs = attrs;
                            node->createdAt  = { cTime.LowPart, static_cast<DWORD>(cTime.HighPart) };
                            node->accessedAt = { aTime.LowPart, static_cast<DWORD>(aTime.HighPart) };
                            node->modifiedAt = { wTime.LowPart, static_cast<DWORD>(wTime.HighPart) };
                            node->parent = dirNode;

                            if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                                node->kind = EntryKind::Directory;
                                if (checkStreams) {
                                    appendAltStreams(node, dirNode, attrs, node->createdAt, node->accessedAt, node->modifiedAt);
                                }
                                dirStack.push_back(node);
                                ++lDirs;
                            } else {
                                node->kind = EntryKind::RegularFile;
                                node->logicalBytes = eof;
                                int64_t allocSz = 0;
                                bool isWof = ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0 && eaSize == IO_REPARSE_TAG_WOF);
                                if ((attrs & (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN)) != 0) {
                                    allocSz = 0;
                                    ++lCloudCnt;
                                    lCloudLog += eof;
                                } else if (isNtfs && !isWof && ntAlloc >= 0 && ntAlloc < vol.clusterBytes) {
                                    allocSz = 0; // Resident in 1 KB $MFT record (0 external data clusters)
                                } else if (needsPhysicalQuery(attrs, eaSize)) {
                                    allocSz = computeAllocatedBytes(node->fullPath(), attrs, eof, vol);
                                } else {
                                    allocSz = computeAllocatedFromNt(attrs, eof, ntAlloc, vol, isNtfs);
                                }
                                node->allocatedBytes = allocSz;

                                if (cfg.detectHardLinks) {
                                    if (useFileId && fid != 0) {
                                        checkHardLinkId(fid, node, allocSz, lHardLinks, lHardLinkSaved);
                                    } else {
                                        checkHardLinkFallback(node, allocSz, lHardLinks, lHardLinkSaved);
                                    }
                                }
                                if (checkStreams && !node->isHardLink) {
                                    appendAltStreams(node, dirNode, attrs, node->createdAt, node->accessedAt, node->modifiedAt);
                                }
                                fileStack.push_back(node);
                                ++lFiles;
                                lLog += eof;
                                if (!node->isHardLink) lAlloc += allocSz;
                            }
                        }

                        if (nextOff == 0) break;
                        ptr += nextOff;
                    }
                }

                if (fallbackFind) {
                    dirStack.resize(dirBase);
                    fileStack.resize(fileBase);
                    size_t tmpD = 0, tmpF = 0;
                    enumerateWithFindFirst(dirNode, tmpD, tmpF);
                }

                const size_t nDirs  = dirStack.size() - dirBase;
                const size_t nFiles = fileStack.size() - fileBase;
                const size_t totalCh = nDirs + nFiles;

                // Store children partitioned as [subdirectories..., regular files...]
                if (totalCh > 0) {
                    FsNode** ptrArray = localArena.allocNodePointers(totalCh);
                    if (nDirs > 0) {
                        std::memcpy(ptrArray, dirStack.data() + dirBase, nDirs * sizeof(FsNode*));
                    }
                    if (nFiles > 0) {
                        std::memcpy(ptrArray + nDirs, fileStack.data() + fileBase, nFiles * sizeof(FsNode*));
                    }
                    dirNode->children.assignFromArena(ptrArray, static_cast<uint32_t>(totalCh));
                }

                // Reclaim fileStack slice immediately before recursing into subdirectories
                fileStack.resize(fileBase);
                flushTelemetry(false);

                if (nDirs > 0 && (cfg.maxScanDepth < 0 || depth < cfg.maxScanDepth) &&
                    !g_cancelRequested.load(std::memory_order_relaxed)) {
                    size_t shareFrom = nDirs;
                    if (nThreads > 1) {
                        if (busyWorkers.load(std::memory_order_relaxed) < nThreads && nDirs > 1) {
                            shareFrom = 1;
                        } else if (nDirs > 8 && depth < 4) {
                            shareFrom = 4;
                        }
                    }

                    if (shareFrom < nDirs) {
                        size_t nPushed = nDirs - shareFrom;
                        {
                            std::lock_guard<std::mutex> lk(mtx);
                            for (size_t i = shareFrom; i < nDirs; ++i) {
                                taskQueue.push_back(DirTask{dirStack[dirBase + i], depth + 1});
                            }
                        }
                        if (nPushed >= 2 && busyWorkers.load(std::memory_order_relaxed) < nThreads) {
                            cv.notify_all();
                        } else {
                            cv.notify_one();
                        }
                    }

                    for (size_t i = 0; i < shareFrom; ++i) {
                        if (g_cancelRequested.load(std::memory_order_relaxed)) break;
                        FsNode* ch = dirStack[dirBase + i];
                        if (recDepth < 32 && ch->name.size() <= 32767) {
                            UNICODE_STRING uName{};
                            uName.Buffer = const_cast<wchar_t*>(ch->name.data());
                            uName.Length = static_cast<USHORT>(ch->name.size() * sizeof(wchar_t));
                            uName.MaximumLength = uName.Length;
                            OBJECT_ATTRIBUTES oa{};
                            InitializeObjectAttributes(&oa, &uName, OBJ_CASE_INSENSITIVE, hDir, nullptr);

                            HANDLE hChild = nullptr;
                            IO_STATUS_BLOCK iosbOpen{};
                            NTSTATUS ost = ntApi.openFile(
                                &hChild,
                                FILE_LIST_DIRECTORY | SYNCHRONIZE,
                                &oa,
                                &iosbOpen,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT |
                                    FILE_OPEN_FOR_BACKUP_INTENT | FILE_OPEN_REPARSE_POINT
                            );
                            if (ost >= 0 && hChild) {
                                self(self, hChild, ch, depth + 1, recDepth + 1);
                                ntApi.closeHandle(hChild);
                            } else {
                                ++lErrs;
                                if (telemetry.inaccessibleRecorded.load(std::memory_order_relaxed) < ScanTelemetry::kMaxInaccessibleEntries) {
                                    telemetry.recordInaccessiblePath(ch->fullPath());
                                }
                            }
                        } else {
                            localTasks.push_back(DirTask{ch, depth + 1});
                        }
                    }
                }

                dirStack.resize(dirBase);
            };

            while (true) {
                if (g_cancelRequested.load(std::memory_order_relaxed)) {
                    telemetry.wasCancelled.store(true, std::memory_order_relaxed);
                    std::unique_lock<std::mutex> lk(mtx);
                    finished = true;
                    cv.notify_all();
                    lk.unlock();
                    finalizeThread();
                    return;
                }

                DirTask task{};
                if (!localTasks.empty()) {
                    task = localTasks.back();
                    localTasks.pop_back();
                } else {
                    std::unique_lock<std::mutex> lk(mtx);
                    if (isBusy) {
                        busyWorkers.fetch_sub(1, std::memory_order_relaxed);
                        isBusy = false;
                    }
                    if (taskQueue.empty() && busyWorkers.load(std::memory_order_relaxed) == 0) {
                        finished = true;
                        cv.notify_all();
                        lk.unlock();
                        finalizeThread();
                        return;
                    }
                    cv.wait(lk, [&]() {
                        return !taskQueue.empty() || finished || g_cancelRequested.load(std::memory_order_relaxed);
                    });
                    if (g_cancelRequested.load(std::memory_order_relaxed)) {
                        telemetry.wasCancelled.store(true, std::memory_order_relaxed);
                        finished = true;
                        cv.notify_all();
                        lk.unlock();
                        finalizeThread();
                        return;
                    }
                    if (taskQueue.empty() && finished) {
                        lk.unlock();
                        finalizeThread();
                        return;
                    }

                    // Adaptive batch dequeue: spread small queues across idle workers, batch large queues to cut contention
                    size_t qsz = taskQueue.size();
                    size_t batch = (qsz <= static_cast<size_t>(nThreads))
                        ? 1
                        : (std::min)(size_t(8), qsz / static_cast<size_t>(nThreads));
                    for (size_t b = 0; b < batch; ++b) {
                        localTasks.push_back(taskQueue.front());
                        taskQueue.pop_front();
                    }
                    busyWorkers.fetch_add(1, std::memory_order_relaxed);
                    isBusy = true;
                    task = localTasks.back();
                    localTasks.pop_back();
                }

                if (ntApi.available()) {
                    HANDLE hDir = openFullDirHandle(task.dirNode);
                    if (hDir == INVALID_HANDLE_VALUE) {
                        ++lErrs;
                        if (telemetry.inaccessibleRecorded.load(std::memory_order_relaxed) < ScanTelemetry::kMaxInaccessibleEntries) {
                            telemetry.recordInaccessiblePath(task.dirNode->fullPath());
                        }
                        flushTelemetry(false);
                    } else {
                        scanDirHandle(scanDirHandle, hDir, task.dirNode, task.depth, 0);
                        CloseHandle(hDir);
                    }
                } else {
                    // Pure Win32 fallback path if ntdll entrypoints were somehow unavailable
                    size_t dirBase = dirStack.size();
                    size_t fileBase = fileStack.size();
                    size_t nDirs = 0, nFiles = 0;
                    enumerateWithFindFirst(task.dirNode, nDirs, nFiles);
                    size_t totalCh = nDirs + nFiles;
                    if (totalCh > 0) {
                        FsNode** ptrArray = localArena.allocNodePointers(totalCh);
                        if (nDirs > 0) std::memcpy(ptrArray, dirStack.data() + dirBase, nDirs * sizeof(FsNode*));
                        if (nFiles > 0) std::memcpy(ptrArray + nDirs, fileStack.data() + fileBase, nFiles * sizeof(FsNode*));
                        task.dirNode->children.assignFromArena(ptrArray, static_cast<uint32_t>(totalCh));
                    }
                    fileStack.resize(fileBase);
                    if (nDirs > 0 && (cfg.maxScanDepth < 0 || task.depth < cfg.maxScanDepth)) {
                        size_t maxKeep = (localTasks.empty() && busyWorkers.load(std::memory_order_relaxed) < nThreads) ? 1 : 16;
                        size_t keep = (std::min)(maxKeep, nDirs);
                        for (size_t k = 0; k < keep; ++k) {
                            localTasks.push_back(DirTask{dirStack[dirBase + k], task.depth + 1});
                        }
                        if (keep < nDirs) {
                            std::lock_guard<std::mutex> lk(mtx);
                            for (size_t k = keep; k < nDirs; ++k) {
                                taskQueue.push_back(DirTask{dirStack[dirBase + k], task.depth + 1});
                            }
                            cv.notify_all();
                        }
                    }
                    dirStack.resize(dirBase);
                    flushTelemetry(false);
                }
            }
        };

        for (int i = 0; i < nThreads; ++i) {
            pool.emplace_back(workerLoop);
        }
        for (auto& t : pool) {
            t.join();
        }

        if (isInteractive && ticker.joinable()) {
            progressDone.store(true, std::memory_order_relaxed);
            ticker.join();
        }

        if (telemetry.wasCancelled.load(std::memory_order_relaxed)) {
            std::fprintf(stderr, "\n[AllocSight: Scan interrupted by Ctrl+C. Compiling partial report...]\n");
            std::fflush(stderr);
        }

        root->aggregateParallel(nThreads);
        return FsNodePtr(root, FsNodeDeleter{std::move(rootArena)});
    }
};

} // namespace allocsight
