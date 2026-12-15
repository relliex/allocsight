// SPDX-License-Identifier: MIT
// AllocSight - High-Concurrency Disk Allocation & AI Space Cleanup Engine
// Copyright (c) 2026 AllocSight Contributors

#pragma once
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cerrno>
#include <cstring>
#include <cmath>
#include <charconv>
#include <type_traits>
#include <string>
#include <string_view>
#include <vector>
#include <memory>
#include <algorithm>
#include <sstream>
#include <iomanip>
#include <map>
#include <thread>
#include <atomic>

namespace allocsight {

enum class EntryKind : uint8_t {
    Volume      = 1,
    Directory   = 2,
    RegularFile = 3
};

enum class NodeDiagTag : uint8_t {
    None            = 0,
    AndroidAppCache = 1,
    AndroidAppData  = 2,
    AndroidLeftover = 3
};

struct ScanSummary {
    double   elapsedMs           = 0.0;
    uint64_t filesCount          = 0;
    uint64_t dirsCount           = 0;
    uint64_t altStreamsCount     = 0;
    uint64_t hardLinksDeduped    = 0;
    int64_t  hardLinksBytesSaved = 0;
    uint64_t accessErrors        = 0;
    int      threadsUsed         = 1;
    bool     backupPrivilege     = false;
    bool     wasCancelled        = false;
};

inline std::string wideToUtf8(std::wstring_view wstr) {
    if (wstr.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, wstr.data(), static_cast<int>(wstr.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr.data(), static_cast<int>(wstr.size()), out.data(), len, nullptr, nullptr);
    return out;
}

inline std::wstring utf8ToWide(std::string_view str) {
    if (str.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, str.data(), static_cast<int>(str.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str.data(), static_cast<int>(str.size()), out.data(), len);
    return out;
}

inline std::string asciiLower(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

inline std::wstring wideLower(std::wstring_view s) {
    std::wstring out(s);
    for (wchar_t& c : out) {
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return out;
}

inline std::string trimWhitespace(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return s.substr(b, e - b);
}

inline bool parseInt64Safe(std::string_view sv, int64_t& out) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) sv.remove_prefix(1);
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) sv.remove_suffix(1);
    if (sv.empty()) return false;
    int64_t val = 0;
    auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), val);
    if (ec != std::errc{} || ptr != sv.data() + sv.size()) return false;
    out = val;
    return true;
}

inline bool parseNonNegDoubleSafe(std::string_view sv, double& out) {
    if (sv.empty()) return false;
    bool seenDigit = false;
    bool seenDot = false;
    for (char c : sv) {
        if (c >= '0' && c <= '9') {
            seenDigit = true;
        } else if (c == '.' && !seenDot) {
            seenDot = true;
        } else {
            return false;
        }
    }
    if (!seenDigit) return false;
    std::string tmp(sv);
    errno = 0;
    char* end = nullptr;
    double val = std::strtod(tmp.c_str(), &end);
    if (errno == ERANGE || end != tmp.c_str() + tmp.size() || !std::isfinite(val) || val < 0.0) {
        return false;
    }
    out = val;
    return true;
}

inline std::string escapeJson(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    return out;
}

// Convert a Windows file path into a clickable file:/// URI (or wpd:/// / adb:/// for non-local devices)
inline std::string pathToFileUri(std::wstring_view winPath) {
    std::string utf8 = wideToUtf8(winPath);
    std::string uri;
    std::string_view sub = utf8;
    bool isUnc = false;
    if (sub.rfind("wpd:", 0) == 0 || sub.rfind("WPD:", 0) == 0) {
        uri = "wpd:///";
        sub.remove_prefix(4);
    } else if (sub.rfind("[wpd:", 0) == 0 || sub.rfind("[WPD:", 0) == 0) {
        uri = "wpd:///";
        size_t closeB = sub.find(']');
        if (closeB != std::string_view::npos) {
            sub.remove_prefix(closeB + 1);
        }
    } else if (sub.rfind("adb:", 0) == 0 || sub.rfind("ADB:", 0) == 0) {
        uri = "adb:///";
        sub.remove_prefix(4);
    } else if (sub.rfind("Android:", 0) == 0) {
        uri = "adb:///";
        sub.remove_prefix(8);
    } else if (sub.size() >= 2 && sub[0] == '\\' && sub[1] == '\\') {
        if (sub.rfind("\\\\?\\UNC\\", 0) == 0) {
            sub.remove_prefix(8);
            uri = "file://";
            isUnc = true;
        } else if (sub.rfind("\\\\?\\", 0) == 0) {
            sub.remove_prefix(4);
            uri = "file:///";
        } else {
            sub.remove_prefix(2);
            uri = "file://";
            isUnc = true;
        }
    } else {
        uri = "file:///";
    }
    if (!isUnc) {
        while (!sub.empty() && (sub.front() == '\\' || sub.front() == '/' || sub.front() == ' ')) {
            sub.remove_prefix(1);
        }
    } else {
        while (!sub.empty() && (sub.front() == '\\' || sub.front() == '/')) {
            sub.remove_prefix(1);
        }
    }
    uri.reserve(uri.size() + sub.size() + 16);
    for (size_t i = 0; i < sub.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(sub[i]);
        if (c == '\\') {
            uri += '/';
        } else if (c == ' ') {
            uri += "%20";
        } else if (c == '%') {
            uri += "%25";
        } else if (c == '#') {
            uri += "%23";
        } else if (c == '?') {
            uri += "%3F";
        } else if (c == '[' || c == ']') {
            char hex[4];
            std::snprintf(hex, sizeof(hex), "%%%02X", c);
            uri += hex;
        } else {
            uri += static_cast<char>(c);
        }
    }
    return uri;
}

struct VolumeMetrics {
    int64_t clusterBytes   = 4096;
    int64_t totalCapacity  = 0;
    int64_t freeBytes      = 0;
    bool    supportsStreams = false;
    bool    isVolumeRoot    = false;
    DWORD   volumeSerialNumber = 0;
    std::string fileSystemName;

    VolumeMetrics() = default;

    explicit VolumeMetrics(const std::wstring& targetPath) {
        std::wstring root = extractRootPath(targetPath);
        isVolumeRoot = checkIsVolumeRoot(targetPath);
        if (!root.empty()) {
            DWORD spc = 0, bps = 0, freeClusters = 0, totalClusters = 0;
            if (GetDiskFreeSpaceW(root.c_str(), &spc, &bps, &freeClusters, &totalClusters)) {
                clusterBytes = static_cast<int64_t>(spc) * static_cast<int64_t>(bps);
            }
            ULARGE_INTEGER avail{}, total{}, freeTotal{};
            if (GetDiskFreeSpaceExW(root.c_str(), &avail, &total, &freeTotal)) {
                totalCapacity = static_cast<int64_t>(total.QuadPart);
                freeBytes     = static_cast<int64_t>(freeTotal.QuadPart);
            }
            DWORD fsFlags = 0;
            wchar_t fsNameBuf[64]{};
            DWORD serial = 0;
            if (GetVolumeInformationW(root.c_str(), nullptr, 0, &serial, nullptr, &fsFlags, fsNameBuf, 64)) {
                supportsStreams = (fsFlags & FILE_NAMED_STREAMS) != 0;
                fileSystemName = wideToUtf8(fsNameBuf);
                volumeSerialNumber = serial;
            }
        }
    }

    static std::wstring extractRootPath(const std::wstring& p) {
        if (p.size() >= 2 && p[1] == L':') {
            return p.substr(0, 2) + L"\\";
        }
        if (p.size() >= 2 && p[0] == L'\\' && p[1] == L'\\') {
            size_t s1 = p.find(L'\\', 2);
            if (s1 != std::wstring::npos) {
                size_t s2 = p.find(L'\\', s1 + 1);
                if (s2 != std::wstring::npos) return p.substr(0, s2 + 1);
                return p + L"\\";
            }
        }
        return L"";
    }

    static bool checkIsVolumeRoot(std::wstring p) {
        while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
        return (p.size() == 2 && p[1] == L':') ||
               (p.size() == 3 && p[1] == L':' && (p[2] == L'\\' || p[2] == L'/'));
    }

    int64_t alignToCluster(int64_t rawBytes) const {
        if (clusterBytes <= 0 || rawBytes <= 0) return 0;
        if ((clusterBytes & (clusterBytes - 1)) == 0) {
            return (rawBytes + clusterBytes - 1) & ~(clusterBytes - 1);
        }
        int64_t rem = rawBytes % clusterBytes;
        return (rem == 0) ? rawBytes : (rawBytes + (clusterBytes - rem));
    }
};

inline std::wstring ensureLongPathPrefix(const std::wstring& p) {
    if (p.empty()) return p;
    if (p.rfind(L"\\\\?\\", 0) == 0 || p.rfind(L"\\\\.\\", 0) == 0) return p;
    if (p.size() >= 2 && p[0] == L'\\' && p[1] == L'\\') {
        return L"\\\\?\\UNC\\" + p.substr(2);
    }
    return L"\\\\?\\" + p;
}

struct FsNode;

class NodeArena {
public:
    struct Chunk {
        Chunk* next = nullptr;
        size_t capacity = 0;
        size_t used = 0;
        char* data() { return reinterpret_cast<char*>(this + 1); }
    };

    Chunk* head = nullptr;
    Chunk* current = nullptr;
    size_t totalBytes = 0;
    size_t nextChunkBytes = 64 * 1024;

    NodeArena() = default;
    ~NodeArena() { reset(); }

    NodeArena(const NodeArena&) = delete;
    NodeArena& operator=(const NodeArena&) = delete;

    NodeArena(NodeArena&& other) noexcept
        : head(other.head), current(other.current), totalBytes(other.totalBytes), nextChunkBytes(other.nextChunkBytes) {
        other.head = nullptr;
        other.current = nullptr;
        other.totalBytes = 0;
        other.nextChunkBytes = 64 * 1024;
    }

    NodeArena& operator=(NodeArena&& other) noexcept {
        if (this != &other) {
            reset();
            head = other.head;
            current = other.current;
            totalBytes = other.totalBytes;
            nextChunkBytes = other.nextChunkBytes;
            other.head = nullptr;
            other.current = nullptr;
            other.totalBytes = 0;
            other.nextChunkBytes = 64 * 1024;
        }
        return *this;
    }

    void reset() {
        Chunk* c = head;
        while (c) {
            Chunk* nxt = c->next;
            ::operator delete(c);
            c = nxt;
        }
        head = nullptr;
        current = nullptr;
        totalBytes = 0;
        nextChunkBytes = 64 * 1024;
    }

    void mergeFrom(NodeArena&& other) {
        if (!other.head) return;
        if (!head) {
            head = other.head;
            current = other.current;
            totalBytes = other.totalBytes;
        } else {
            current->next = other.head;
            current = other.current;
            totalBytes += other.totalBytes;
        }
        other.head = nullptr;
        other.current = nullptr;
        other.totalBytes = 0;
        other.nextChunkBytes = 64 * 1024;
    }

    void* allocate(size_t bytes, size_t alignment = 8) {
        if (!current) {
            size_t cap = (std::max)(nextChunkBytes, bytes + alignment);
            void* raw = ::operator new(sizeof(Chunk) + cap);
            Chunk* c = new (raw) Chunk();
            c->capacity = cap;
            head = c;
            current = c;
            totalBytes += (sizeof(Chunk) + cap);
            nextChunkBytes = (std::min)(size_t(1024 * 1024), nextChunkBytes * 2);
        }
        size_t aligned = (current->used + alignment - 1) & ~(alignment - 1);
        if (aligned + bytes > current->capacity) {
            size_t cap = (std::max)(nextChunkBytes, bytes + alignment);
            void* raw = ::operator new(sizeof(Chunk) + cap);
            Chunk* newChunk = new (raw) Chunk();
            newChunk->capacity = cap;
            current->next = newChunk;
            current = newChunk;
            totalBytes += (sizeof(Chunk) + cap);
            nextChunkBytes = (std::min)(size_t(1024 * 1024), nextChunkBytes * 2);
            aligned = 0;
        }
        void* ptr = current->data() + aligned;
        current->used = aligned + bytes;
        return ptr;
    }

    template <typename T, typename... Args>
    T* create(Args&&... args) {
        void* mem = allocate(sizeof(T), alignof(T));
        return new (mem) T(std::forward<Args>(args)...);
    }

    wchar_t* copyWideString(const wchar_t* src, size_t len) {
        size_t bytes = (len + 1) * sizeof(wchar_t);
        void* mem = allocate(bytes, alignof(wchar_t));
        wchar_t* dst = static_cast<wchar_t*>(mem);
        std::memcpy(dst, src, len * sizeof(wchar_t));
        dst[len] = L'\0';
        return dst;
    }

    FsNode** allocNodePointers(size_t count) {
        if (count == 0) return nullptr;
        size_t bytes = count * sizeof(FsNode*);
        void* mem = allocate(bytes, alignof(FsNode*));
        return static_cast<FsNode**>(mem);
    }
};

class NodeChildren {
private:
    FsNode** data_ = nullptr;
    uint32_t size_ = 0;
    uint32_t capacity_ = 0;

public:
    NodeChildren() = default;
    ~NodeChildren() = default;

    NodeChildren(const NodeChildren&) = default;
    NodeChildren& operator=(const NodeChildren&) = default;
    NodeChildren(NodeChildren&&) noexcept = default;
    NodeChildren& operator=(NodeChildren&&) noexcept = default;

    FsNode** begin() { return data_; }
    FsNode** end() { return data_ + size_; }
    const FsNode* const* begin() const { return const_cast<const FsNode* const*>(data_); }
    const FsNode* const* end() const { return const_cast<const FsNode* const*>(data_ + size_); }

    size_t size() const { return size_; }
    bool empty() const { return size_ == 0; }
    FsNode* operator[](size_t i) const { return data_[i]; }

    void assignFromArena(FsNode** ptrs, uint32_t count) {
        data_ = ptrs;
        size_ = count;
        capacity_ = count;
    }

    void push_back(FsNode* child, NodeArena& arena) {
        if (size_ >= capacity_) {
            size_t nextCap = (capacity_ == 0) ? 4 : (static_cast<size_t>(capacity_) * 2);
            FsNode** newData = arena.allocNodePointers(nextCap);
            if (size_ > 0 && data_) {
                std::memcpy(newData, data_, size_ * sizeof(FsNode*));
            }
            data_ = newData;
            capacity_ = static_cast<uint32_t>(nextCap);
        }
        data_[size_++] = child;
    }
};

struct FsNode {
    EntryKind kind = EntryKind::Directory;
    bool isAltStream       = false;
    bool isHardLink        = false;
    NodeDiagTag diagTag    = NodeDiagTag::None;
    uint32_t winAttrs      = 0;
    std::wstring_view name;
    int64_t logicalBytes   = 0;
    int64_t allocatedBytes = 0;
    FILETIME createdAt{};
    FILETIME accessedAt{};
    FILETIME modifiedAt{};

    FsNode* parent = nullptr;
    NodeChildren children;

    int64_t volumeTotalBytes = 0;
    int64_t volumeFreeBytes  = 0;

    bool isVolume() const { return kind == EntryKind::Volume; }
    bool isDirectory() const { return kind == EntryKind::Directory; }
    bool isFile() const { return kind == EntryKind::RegularFile; }
    bool isContainer() const { return kind == EntryKind::Volume || kind == EntryKind::Directory; }

    FsNode* appendChild(FsNode* child, NodeArena& arena) {
        child->parent = this;
        children.push_back(child, arena);
        return child;
    }

    std::wstring fullPath() const {
        std::vector<const FsNode*> chain;
        for (const FsNode* cur = this; cur != nullptr; cur = cur->parent) {
            chain.push_back(cur);
        }
        std::reverse(chain.begin(), chain.end());
        std::wstring res;
        for (size_t i = 0; i < chain.size(); ++i) {
            std::wstring_view seg = chain[i]->name;
            if (i > 0 && !res.empty() && res.back() != L'\\' && !seg.empty() && seg.front() != L':') {
                res += L'\\';
            }
            res.append(seg.data(), seg.size());
        }
        return res;
    }

    std::wstring parentPath() const {
        return parent ? parent->fullPath() : L"";
    }

    int64_t unaccountedSystemBytes() const {
        if (!isVolume() || volumeTotalBytes <= 0) return 0;
        int64_t accounted = allocatedBytes + volumeFreeBytes;
        return (volumeTotalBytes > accounted) ? (volumeTotalBytes - accounted) : 0;
    }

    void aggregateBottomUp() {
        if (isContainer()) {
            int64_t logTotal = 0;
            int64_t allocTotal = 0;
            for (auto& c : children) {
                c->aggregateBottomUp();
                logTotal   += c->logicalBytes;
                if (!c->isHardLink) {
                    allocTotal += c->allocatedBytes;
                }
            }
            logicalBytes   = logTotal;
            allocatedBytes = allocTotal;
        }
    }

    void aggregateParallel(int threadCount = 0) {
        if (!isContainer() || children.empty()) return;
        if (threadCount <= 0) threadCount = static_cast<int>(std::thread::hardware_concurrency());
        if (threadCount > 1 && children.size() >= 2) {
            int nThreads = (std::min)(threadCount, static_cast<int>(children.size()));
            std::vector<std::thread> workers;
            workers.reserve(nThreads);
            std::atomic<size_t> nextIdx{0};
            for (int t = 0; t < nThreads; ++t) {
                workers.emplace_back([this, &nextIdx]() {
                    while (true) {
                        size_t idx = nextIdx.fetch_add(1, std::memory_order_relaxed);
                        if (idx >= children.size()) break;
                        children[idx]->aggregateBottomUp();
                    }
                });
            }
            for (auto& w : workers) {
                w.join();
            }
            int64_t logTotal = 0;
            int64_t allocTotal = 0;
            for (auto& c : children) {
                logTotal += c->logicalBytes;
                if (!c->isHardLink) {
                    allocTotal += c->allocatedBytes;
                }
            }
            logicalBytes = logTotal;
            allocatedBytes = allocTotal;
        } else {
            aggregateBottomUp();
        }
    }

    void countSubtree(uint64_t& outFiles, uint64_t& outDirs) const {
        for (const auto& c : children) {
            if (c->isFile()) {
                ++outFiles;
            } else if (c->isDirectory() || c->isVolume()) {
                ++outDirs;
                c->countSubtree(outFiles, outDirs);
            }
        }
    }
};

static_assert(std::is_trivially_destructible_v<FsNode>, "FsNode must remain trivially destructible for NodeArena");

struct FsNodeDeleter {
    mutable std::unique_ptr<NodeArena> arena;

    void operator()(FsNode* p) const noexcept {
        if (p) {
            if (arena) {
                arena.reset();
            } else {
                delete p;
            }
        }
    }
};

using FsNodePtr = std::unique_ptr<FsNode, FsNodeDeleter>;

inline FsNodePtr makeArenaTreeRoot(std::unique_ptr<NodeArena> arena, FsNode*& outRawRoot) {
    outRawRoot = arena->create<FsNode>();
    return FsNodePtr(outRawRoot, FsNodeDeleter{std::move(arena)});
}

inline bool tryAcquireBackupPrivilege() {
    HANDLE hToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hToken)) {
        return false;
    }
    LUID luid{};
    if (!LookupPrivilegeValueW(nullptr, L"SeBackupPrivilege", &luid)) {
        CloseHandle(hToken);
        return false;
    }
    TOKEN_PRIVILEGES tp{};
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Luid = luid;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    BOOL ok = AdjustTokenPrivileges(hToken, FALSE, &tp, sizeof(TOKEN_PRIVILEGES), nullptr, nullptr);
    DWORD err = GetLastError();
    CloseHandle(hToken);
    return ok && (err == ERROR_SUCCESS);
}

inline std::string humanBytes(int64_t bytes) {
    if (bytes < 0) bytes = 0;
    static const char* kUnits[] = {"B", "KB", "MB", "GB", "TB", "PB"};
    double val = static_cast<double>(bytes);
    int idx = 0;
    while (val >= 1024.0 && idx < 5) {
        val /= 1024.0;
        ++idx;
    }
    char buf[64];
    if (idx == 0) {
        std::snprintf(buf, sizeof(buf), "%lld B", static_cast<long long>(bytes));
    } else {
        std::snprintf(buf, sizeof(buf), "%.1f %s", val, kUnits[idx]);
    }
    return buf;
}

inline uint64_t fileTimeToTicks(const FILETIME& ft) {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | static_cast<uint64_t>(ft.dwLowDateTime);
}

inline FILETIME nowFileTime() {
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    return ft;
}

inline std::string formatDateYMD(const FILETIME& ft) {
    if (ft.dwLowDateTime == 0 && ft.dwHighDateTime == 0) return "N/A";
    FILETIME localFt{};
    SYSTEMTIME st{};
    FileTimeToLocalFileTime(&ft, &localFt);
    FileTimeToSystemTime(&localFt, &st);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d/%02d/%02d", st.wYear, st.wMonth, st.wDay);
    return buf;
}

} // namespace allocsight
