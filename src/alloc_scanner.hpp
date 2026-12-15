// SPDX-License-Identifier: MIT
// AllocSight - High-Concurrency Disk Allocation & AI Space Cleanup Engine
// Copyright (c) 2026 AllocSight Contributors

#pragma once
#include "alloc_types.hpp"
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
    bool includeAltStreams = false;
    bool detectHardLinks   = false;
    int  workerThreads     = 0; // 0 = auto-detect hardware concurrency (up to 16)
    int  maxScanDepth      = -1;
    bool quietMode         = false;
};

struct ScanTelemetry {
    std::atomic<uint64_t> filesCount{0};
    std::atomic<uint64_t> dirsCount{0};
    std::atomic<uint64_t> altStreamsCount{0};
    std::atomic<uint64_t> hardLinksCount{0};
    std::atomic<int64_t>  hardLinksBytesSaved{0};
    std::atomic<uint64_t> accessErrors{0};
    std::atomic<int64_t>  logicalTotal{0};
    std::atomic<int64_t>  allocatedTotal{0};
    std::atomic<bool>     wasCancelled{false};
    bool backupPrivilegeEnabled = false;
    int  threadsUsed = 1;
};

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

    static inline bool needsPhysicalQuery(uint32_t attrs) {
        return (attrs & (FILE_ATTRIBUTE_SPARSE_FILE | FILE_ATTRIBUTE_COMPRESSED)) != 0;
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
        if ((attrs & (FILE_ATTRIBUTE_SPARSE_FILE | FILE_ATTRIBUTE_COMPRESSED)) != 0) {
            DWORD high = 0;
            std::wstring longPath = ensureLongPathPrefix(fullPath);
            DWORD low = GetCompressedFileSizeW(longPath.c_str(), &high);
            if (low != INVALID_FILE_SIZE || GetLastError() == NO_ERROR) {
                rawBytes = (static_cast<int64_t>(high) << 32) | static_cast<int64_t>(low);
            }
        }
        return vol.alignToCluster(rawBytes);
    }

    // Prevent directory cycles caused by symbolic links or volume mount junctions
    // using standard <winnt.h> reparse tag classification macros
    static bool isSafeDirectoryTraversal(const WIN32_FIND_DATAW& fd) {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            uint32_t tag = fd.dwReserved0;
            if (IsReparseTagNameSurrogate(tag) ||
                tag == IO_REPARSE_TAG_SYMLINK ||
                tag == IO_REPARSE_TAG_MOUNT_POINT) {
                return false;
            }
        }
        return true;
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

        bool checkStreams = cfg.includeAltStreams && vol.supportsStreams;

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

        struct DirTask {
            FsNode* dirNode;
            std::wstring dirPath;
            int depth;
        };

        std::mutex mtx;
        std::condition_variable cv;
        std::queue<DirTask> taskQueue;
        std::atomic<int> busyWorkers{0};
        bool finished = false;

        struct FileIdKey {
            uint64_t fileId;
            DWORD volumeSerial;
            bool operator==(const FileIdKey& o) const noexcept {
                return fileId == o.fileId && volumeSerial == o.volumeSerial;
            }
        };
        struct FileIdHash {
            size_t operator()(const FileIdKey& k) const noexcept {
                uint64_t x = k.fileId ^ (static_cast<uint64_t>(k.volumeSerial) * 0x9e3779b97f4a7c15ULL);
                x ^= (x >> 30);
                x *= 0xbf58476d1ce4e5b9ULL;
                x ^= (x >> 27);
                return static_cast<size_t>(x);
            }
        };
        struct HardLinkShard {
            std::mutex mtx;
            std::unordered_set<FileIdKey, FileIdHash> seen;
        };
        constexpr size_t kHardLinkShards = 64;
        std::array<HardLinkShard, kHardLinkShards> hardLinkShards;

        taskQueue.push(DirTask{root, longNorm, 0});
        telemetry.dirsCount.fetch_add(1, std::memory_order_relaxed);

        int nThreads = (cfg.workerThreads > 0) ? cfg.workerThreads : defaultThreadCount();
        telemetry.threadsUsed = nThreads;
        std::vector<std::thread> pool;
        pool.reserve(nThreads);

        std::atomic<bool> progressDone{false};
        std::thread ticker;
        bool isInteractive = (!cfg.quietMode && _isatty(_fileno(stderr)) != 0);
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

        auto workerLoop = [&]() {
            NodeArena localArena;
            std::vector<DirTask> localTasks;
            std::vector<FsNode*> discoveredNodes;
            std::vector<DirTask> childTasks;
            std::wstring pathPattern;
            std::wstring childPathBuf;
            pathPattern.reserve(512);
            childPathBuf.reserve(512);
            discoveredNodes.reserve(512);
            childTasks.reserve(64);
            localTasks.reserve(64);

            bool isBusy = false;

            auto finalizeThread = [&]() {
                std::lock_guard<std::mutex> lk(arenaMtx);
                rootArena->mergeFrom(std::move(localArena));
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
                    task = std::move(localTasks.back());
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
                        localTasks.push_back(std::move(taskQueue.front()));
                        taskQueue.pop();
                    }
                    busyWorkers.fetch_add(1, std::memory_order_relaxed);
                    isBusy = true;
                    task = std::move(localTasks.back());
                    localTasks.pop_back();
                }

                pathPattern.assign(task.dirPath);
                pathPattern.append(L"\\*");

                WIN32_FIND_DATAW fd{};
                HANDLE hFind = FindFirstFileExW(
                    pathPattern.c_str(),
                    FindExInfoBasic,
                    &fd,
                    FindExSearchNameMatch,
                    nullptr,
                    FIND_FIRST_EX_LARGE_FETCH
                );

                discoveredNodes.clear();
                childTasks.clear();

                if (hFind == INVALID_HANDLE_VALUE) {
                    telemetry.accessErrors.fetch_add(1, std::memory_order_relaxed);
                } else {
                    do {
                        const wchar_t* entryName = fd.cFileName;
                        if (entryName[0] == L'.' && (entryName[1] == L'\0' || (entryName[1] == L'.' && entryName[2] == L'\0'))) {
                            continue;
                        }
                        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 && !isSafeDirectoryTraversal(fd)) {
                            continue;
                        }

                        size_t nameLen = wcslen(entryName);
                        wchar_t* nameBuf = localArena.copyWideString(entryName, nameLen);
                        std::wstring_view segName(nameBuf, nameLen);

                        bool isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                        bool needsPath = isDir || checkStreams || cfg.detectHardLinks || needsPhysicalQuery(fd.dwFileAttributes);
                        std::wstring childFullPath;
                        if (needsPath) {
                            childPathBuf.assign(task.dirPath);
                            childPathBuf.push_back(L'\\');
                            childPathBuf.append(entryName, nameLen);
                            childFullPath = childPathBuf;
                        }

                        if (isDir) {
                            FsNode* dirNode = localArena.create<FsNode>();
                            dirNode->kind = EntryKind::Directory;
                            dirNode->name = segName;
                            dirNode->winAttrs = fd.dwFileAttributes;
                            dirNode->createdAt = fd.ftCreationTime;
                            dirNode->accessedAt = fd.ftLastAccessTime;
                            dirNode->modifiedAt = fd.ftLastWriteTime;
                            dirNode->parent = task.dirNode;

                            if (checkStreams) {
                                for (const auto& s : NtfsStreamInspector::enumerateStreams(childFullPath, fd.dwFileAttributes)) {
                                    std::wstring streamFullName = std::wstring(segName) + s.streamName;
                                    wchar_t* sBuf = localArena.copyWideString(streamFullName.c_str(), streamFullName.size());
                                    FsNode* sNode = localArena.create<FsNode>();
                                    sNode->kind = EntryKind::RegularFile;
                                    sNode->name = std::wstring_view(sBuf, streamFullName.size());
                                    sNode->logicalBytes = s.byteLength;
                                    sNode->allocatedBytes = vol.alignToCluster(s.byteLength);
                                    sNode->winAttrs = fd.dwFileAttributes;
                                    sNode->createdAt = fd.ftCreationTime;
                                    sNode->accessedAt = fd.ftLastAccessTime;
                                    sNode->modifiedAt = fd.ftLastWriteTime;
                                    sNode->isAltStream = true;
                                    sNode->parent = task.dirNode;
                                    discoveredNodes.push_back(sNode);
                                    telemetry.altStreamsCount.fetch_add(1, std::memory_order_relaxed);
                                    telemetry.logicalTotal.fetch_add(sNode->logicalBytes, std::memory_order_relaxed);
                                    telemetry.allocatedTotal.fetch_add(sNode->allocatedBytes, std::memory_order_relaxed);
                                }
                            }

                            discoveredNodes.push_back(dirNode);
                            telemetry.dirsCount.fetch_add(1, std::memory_order_relaxed);

                            if (cfg.maxScanDepth < 0 || task.depth < cfg.maxScanDepth) {
                                childTasks.push_back(DirTask{dirNode, std::move(childFullPath), task.depth + 1});
                            }
                        } else {
                            int64_t logSz = (static_cast<int64_t>(fd.nFileSizeHigh) << 32) | static_cast<int64_t>(fd.nFileSizeLow);
                            int64_t allocSz = needsPhysicalQuery(fd.dwFileAttributes)
                                ? computeAllocatedBytes(childFullPath, fd.dwFileAttributes, logSz, vol)
                                : computeAllocatedFast(fd.dwFileAttributes, logSz, vol);

                            FsNode* fileNode = localArena.create<FsNode>();
                            fileNode->kind = EntryKind::RegularFile;
                            fileNode->name = segName;
                            fileNode->logicalBytes = logSz;
                            fileNode->allocatedBytes = allocSz;
                            fileNode->winAttrs = fd.dwFileAttributes;
                            fileNode->createdAt = fd.ftCreationTime;
                            fileNode->accessedAt = fd.ftLastAccessTime;
                            fileNode->modifiedAt = fd.ftLastWriteTime;
                            fileNode->parent = task.dirNode;

                            if (cfg.detectHardLinks && !childFullPath.empty()) {
                                std::wstring longP = ensureLongPathPrefix(childFullPath);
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
                                        FileIdKey key{fid, bhfi.dwVolumeSerialNumber};
                                        size_t shardIdx = FileIdHash{}(key) & (kHardLinkShards - 1);
                                        bool isDup = false;
                                        {
                                            std::lock_guard<std::mutex> lk(hardLinkShards[shardIdx].mtx);
                                            isDup = !hardLinkShards[shardIdx].seen.insert(key).second;
                                        }
                                        if (isDup) {
                                            fileNode->isHardLink = true;
                                            telemetry.hardLinksCount.fetch_add(1, std::memory_order_relaxed);
                                            telemetry.hardLinksBytesSaved.fetch_add(allocSz, std::memory_order_relaxed);
                                        }
                                    }
                                    CloseHandle(hF);
                                }
                            }

                            if (checkStreams && !fileNode->isHardLink) {
                                for (const auto& s : NtfsStreamInspector::enumerateStreams(childFullPath, fd.dwFileAttributes)) {
                                    std::wstring streamFullName = std::wstring(segName) + s.streamName;
                                    wchar_t* sBuf = localArena.copyWideString(streamFullName.c_str(), streamFullName.size());
                                    FsNode* sNode = localArena.create<FsNode>();
                                    sNode->kind = EntryKind::RegularFile;
                                    sNode->name = std::wstring_view(sBuf, streamFullName.size());
                                    sNode->logicalBytes = s.byteLength;
                                    sNode->allocatedBytes = vol.alignToCluster(s.byteLength);
                                    sNode->winAttrs = fd.dwFileAttributes;
                                    sNode->createdAt = fd.ftCreationTime;
                                    sNode->accessedAt = fd.ftLastAccessTime;
                                    sNode->modifiedAt = fd.ftLastWriteTime;
                                    sNode->isAltStream = true;
                                    sNode->parent = task.dirNode;
                                    discoveredNodes.push_back(sNode);
                                    telemetry.altStreamsCount.fetch_add(1, std::memory_order_relaxed);
                                    telemetry.logicalTotal.fetch_add(sNode->logicalBytes, std::memory_order_relaxed);
                                    telemetry.allocatedTotal.fetch_add(sNode->allocatedBytes, std::memory_order_relaxed);
                                }
                            }

                            discoveredNodes.push_back(fileNode);
                            telemetry.filesCount.fetch_add(1, std::memory_order_relaxed);
                            telemetry.logicalTotal.fetch_add(logSz, std::memory_order_relaxed);
                            telemetry.allocatedTotal.fetch_add(allocSz, std::memory_order_relaxed);
                        }
                    } while (FindNextFileW(hFind, &fd));
                    FindClose(hFind);
                }

                if (!discoveredNodes.empty()) {
                    FsNode** ptrArray = localArena.allocNodePointers(discoveredNodes.size());
                    std::memcpy(ptrArray, discoveredNodes.data(), discoveredNodes.size() * sizeof(FsNode*));
                    task.dirNode->children.assignFromArena(ptrArray, static_cast<uint32_t>(discoveredNodes.size()));
                }

                // Hybrid work distribution: share work aggressively if idle workers exist, otherwise keep up to 16 locally
                if (!childTasks.empty()) {
                    size_t maxKeep = (localTasks.empty() && busyWorkers.load(std::memory_order_relaxed) < nThreads) ? 1 : 16;
                    size_t keep = (std::min)(maxKeep, childTasks.size());
                    for (size_t k = 0; k < keep; ++k) {
                        localTasks.push_back(std::move(childTasks.back()));
                        childTasks.pop_back();
                    }
                }

                if (!childTasks.empty()) {
                    size_t nPushed = childTasks.size();
                    {
                        std::lock_guard<std::mutex> lk(mtx);
                        for (auto& ct : childTasks) {
                            taskQueue.push(std::move(ct));
                        }
                    }
                    if (nPushed >= 2 && busyWorkers.load(std::memory_order_relaxed) < nThreads) {
                        cv.notify_all();
                    } else {
                        cv.notify_one();
                    }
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
