// SPDX-License-Identifier: MIT
// AllocSight - High-Concurrency Disk Allocation & AI Space Cleanup Engine
// Copyright (c) 2026 AllocSight Contributors

#pragma once
#include "alloc_types.hpp"
#include <string_view>
#include <unordered_map>

namespace allocsight {

struct FileCategory {
    std::string name;
    std::vector<std::string> extensions;
};

inline std::vector<FileCategory> defaultFileCategories() {
    return {
        {"AI Models & Weights",      {"gguf","safetensors","pt","pth","onnx","ckpt","tflite","pb","h5"}},
        {"Archives & Packages",      {"zip","7z","rar","tar","gz","tgz","bz2","xz","zst","whl","conda","nupkg","vsix","cab"}},
        {"Virtual Disks & Images",   {"vmdk","vhd","vhdx","vdi","qcow2","iso","img","vmem","nvram"}},
        {"Installers & Binaries",    {"exe","msi","dll","sys","lib","pdb","so","a","ocx"}},
        {"Datasets & Databases",     {"jsonl","ndjson","parquet","arrow","feather","csv","tsv","db","sqlite","sqlite3","mdf","ldf"}},
        {"Video & Audio Media",      {"mp4","mkv","mov","avi","wmv","flv","webm","m4v","mp3","flac","wav","aac","ogg","m4a","ncm"}},
        {"Images & Textures",        {"png","jpg","jpeg","webp","gif","bmp","tif","tiff","psd","svg","ico","dds","hdr","exr"}},
        {"Logs, Dumps & Temp",       {"log","dmp","tmp","temp","bak","old","crdownload","part","ushaderprecache"}}
    };
}

enum class MetricKind : uint8_t {
    AllocatedBytes,
    LogicalBytes,
    ModifiedAgeTicks,
    CreatedAgeTicks,
    AccessedAgeTicks
};

struct MetricPredicate {
    MetricKind kind;
    bool       isUpperBound; // true: value <= threshold, false: value >= threshold
    uint64_t   threshold;
};

struct AttributePredicate {
    uint32_t winAttrMask = 0;
    bool     matchAltStream = false;
    bool     mustBeAbsent = false;
};

class QueryFilter {
public:
    explicit QueryFilter(const std::string& expr = "", const std::vector<FileCategory>& categories = defaultFileCategories())
        : rawExpr_(expr), categories_(categories) {
        nowTicks_ = fileTimeToTicks(nowFileTime());
        buildCategoryExtIndex();
        parseExpression(expr);
    }

    bool isEmpty() const { return empty_; }
    const std::string& rawExpression() const { return rawExpr_; }
    const std::vector<std::string>& warnings() const { return warnings_; }

    // Non-recursive, linear-space iterative two-pointer wildcard matcher
    static bool wildcardMatch(std::string_view text, std::string_view pattern) {
        size_t tIdx = 0;
        size_t pIdx = 0;
        size_t starIdx = std::string_view::npos;
        size_t matchIdx = 0;

        while (tIdx < text.size()) {
            if (pIdx < pattern.size() && (pattern[pIdx] == '?' || foldAscii(pattern[pIdx]) == foldAscii(text[tIdx]))) {
                ++tIdx;
                ++pIdx;
            } else if (pIdx < pattern.size() && pattern[pIdx] == '*') {
                starIdx = pIdx;
                matchIdx = tIdx;
                ++pIdx;
            } else if (starIdx != std::string_view::npos) {
                pIdx = starIdx + 1;
                ++matchIdx;
                tIdx = matchIdx;
            } else {
                return false;
            }
        }

        while (pIdx < pattern.size() && pattern[pIdx] == '*') {
            ++pIdx;
        }
        return pIdx == pattern.size();
    }

    static inline wchar_t foldWide(wchar_t c) {
        return (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c - L'A' + L'a') : c;
    }

    static bool wildcardMatchW(std::wstring_view text, std::wstring_view pattern) {
        size_t tIdx = 0;
        size_t pIdx = 0;
        size_t starIdx = std::wstring_view::npos;
        size_t matchIdx = 0;

        while (tIdx < text.size()) {
            if (pIdx < pattern.size() && (pattern[pIdx] == L'?' || foldWide(pattern[pIdx]) == foldWide(text[tIdx]))) {
                ++tIdx;
                ++pIdx;
            } else if (pIdx < pattern.size() && pattern[pIdx] == L'*') {
                starIdx = pIdx;
                matchIdx = tIdx;
                ++pIdx;
            } else if (starIdx != std::wstring_view::npos) {
                pIdx = starIdx + 1;
                ++matchIdx;
                tIdx = matchIdx;
            } else {
                return false;
            }
        }

        while (pIdx < pattern.size() && pattern[pIdx] == L'*') {
            ++pIdx;
        }
        return pIdx == pattern.size();
    }

    static bool globMatch(std::string_view text, std::string_view pattern) {
        return wildcardMatch(text, pattern);
    }

    bool matchesFile(const FsNode* node) const {
        return matchesFileInternal(node, false, true);
    }

    FsNodePtr applyToTree(const FsNode* root, bool hasHardLinks = false) const {
        if (!root) return nullptr;
        auto outArena = std::make_unique<NodeArena>();
        std::vector<FsNode*> keptStack;
        keptStack.reserve(1024);

        bool rootDirMatched = includeDirGlobsW_.empty();
        if (!rootDirMatched && !root->isVolume()) {
            for (const auto& inD : includeDirGlobsW_) {
                if (wildcardMatchW(root->name, inD)) {
                    rootDirMatched = true;
                    break;
                }
            }
        }

        FsNode* out = outArena->create<FsNode>();
        out->kind = root->kind;
        wchar_t* rootNameBuf = outArena->copyWideString(root->name.data(), root->name.size());
        out->name = std::wstring_view(rootNameBuf, root->name.size());
        out->winAttrs = root->winAttrs;
        out->createdAt = root->createdAt;
        out->accessedAt = root->accessedAt;
        out->modifiedAt = root->modifiedAt;
        out->isAltStream = root->isAltStream;
        out->isHardLink = root->isHardLink;
        out->diagTag = root->diagTag;
        out->volumeTotalBytes = root->volumeTotalBytes;
        out->volumeFreeBytes = root->volumeFreeBytes;

        const size_t base = keptStack.size();
        for (const auto& c : root->children) {
            FsNode* fc = cloneSubtree(c, false, rootDirMatched, hasHardLinks, *outArena, keptStack);
            if (fc) {
                fc->parent = out;
                keptStack.push_back(fc);
            }
        }
        const size_t nKept = keptStack.size() - base;
        if (nKept > 0) {
            FsNode** ptrArray = outArena->allocNodePointers(nKept);
            std::memcpy(ptrArray, keptStack.data() + base, nKept * sizeof(FsNode*));
            out->children.assignFromArena(ptrArray, static_cast<uint32_t>(nKept));
        }
        keptStack.resize(base);

        if (out->children.empty() && root->isContainer() && !root->isVolume() && !excludeDirGlobsW_.empty()) {
            return nullptr;
        }
        out->aggregateBottomUp();
        return FsNodePtr(out, FsNodeDeleter{std::move(outArena)});
    }

    size_t categoryCount() const noexcept { return categories_.size(); }

    const std::string& categoryName(size_t idx) const {
        static const std::string kOther = "Other / Unclassified";
        return (idx < categories_.size()) ? categories_[idx].name : kOther;
    }

    // O(1) category lookup by pre-lowercased extension (without leading '.')
    size_t classifyLowerExt(std::string_view lowerExt) const {
        if (lowerExt.empty()) return categories_.size();
        const size_t* p = extToCategory_.find(lowerExt);
        return p ? *p : categories_.size();
    }

    std::string classifyFile(std::wstring_view fileName) const {
        auto dot = fileName.find_last_of(L'.');
        if (dot == std::wstring_view::npos || dot + 1 >= fileName.size()) return "Other / Unclassified";
        std::wstring_view extW = fileName.substr(dot + 1);
        // Fast stack-buffered ASCII path (zero heap allocs & zero WideCharToMultiByte)
        if (extW.size() <= 48) {
            char buf[48];
            bool allAscii = true;
            for (size_t i = 0; i < extW.size(); ++i) {
                wchar_t wc = extW[i];
                if (wc > 127) { allAscii = false; break; }
                buf[i] = (wc >= L'A' && wc <= L'Z') ? static_cast<char>(wc - L'A' + L'a') : static_cast<char>(wc);
            }
            if (allAscii) {
                return categoryName(classifyLowerExt(std::string_view(buf, extW.size())));
            }
        }
        std::string ext = asciiLower(wideToUtf8(extW));
        return categoryName(classifyLowerExt(ext));
    }

private:
    static char foldAscii(char c) {
        return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    }

    uint64_t extractNodeMetric(const FsNode* node, MetricKind kind) const {
        switch (kind) {
            case MetricKind::AllocatedBytes:
                return (node->allocatedBytes > 0) ? static_cast<uint64_t>(node->allocatedBytes) : 0ULL;
            case MetricKind::LogicalBytes:
                return (node->logicalBytes > 0) ? static_cast<uint64_t>(node->logicalBytes) : 0ULL;
            case MetricKind::ModifiedAgeTicks: {
                uint64_t t = fileTimeToTicks(node->modifiedAt);
                return (nowTicks_ > t) ? (nowTicks_ - t) : 0ULL;
            }
            case MetricKind::CreatedAgeTicks: {
                uint64_t t = fileTimeToTicks(node->createdAt);
                return (nowTicks_ > t) ? (nowTicks_ - t) : 0ULL;
            }
            case MetricKind::AccessedAgeTicks: {
                uint64_t t = fileTimeToTicks(node->accessedAt);
                return (nowTicks_ > t) ? (nowTicks_ - t) : 0ULL;
            }
        }
        return 0ULL;
    }

    void buildCategoryExtIndex() {
        extToCategory_.clear();
        for (size_t ci = 0; ci < categories_.size(); ++ci) {
            for (const auto& ext : categories_[ci].extensions) {
                extToCategory_.getOrInsert(ext) = ci;
            }
        }
    }

    bool matchesFileInternal(const FsNode* node, bool skipDirChecks, bool ancestorDirMatched) const {
        if (empty_ || !node->isFile()) return true;

        // 1. Cheap O(1) integer metric predicates first (rejects 99%+ of files in a few cycles)
        for (const auto& pred : metricPredicates_) {
            uint64_t actual = extractNodeMetric(node, pred.kind);
            if (pred.isUpperBound) {
                if (actual > pred.threshold) return false;
            } else {
                if (actual < pred.threshold) return false;
            }
        }

        // 2. Cheap O(1) bitmask attribute predicates
        for (const auto& attrPred : attrPredicates_) {
            bool hasAttr = attrPred.matchAltStream
                ? node->isAltStream
                : ((node->winAttrs & attrPred.winAttrMask) != 0);
            if (attrPred.mustBeAbsent && hasAttr) return false;
            if (!attrPred.mustBeAbsent && !hasAttr) return false;
        }

        // 3. Top-down ancestor directory check (already tracked when called from cloneSubtree)
        if (skipDirChecks) {
            if (!ancestorDirMatched) return false;
        } else if (!excludeDirGlobsW_.empty() || !includeDirGlobsW_.empty()) {
            bool matchedDir = includeDirGlobsW_.empty();
            for (const FsNode* cur = node->parent; cur != nullptr; cur = cur->parent) {
                if (!cur->isVolume()) {
                    std::wstring_view dname = cur->name;
                    for (const auto& exD : excludeDirGlobsW_) {
                        if (wildcardMatchW(dname, exD)) return false;
                    }
                    if (!matchedDir) {
                        for (const auto& inD : includeDirGlobsW_) {
                            if (wildcardMatchW(dname, inD)) {
                                matchedDir = true;
                                break;
                            }
                        }
                    }
                }
            }
            if (!matchedDir) return false;
        }

        // 4. Filename wildcard globs last
        std::wstring_view fname = node->name;
        for (const auto& exMask : excludeFileGlobsW_) {
            if (wildcardMatchW(fname, exMask)) return false;
        }

        if (!includeFileGlobsW_.empty()) {
            bool anyMatch = false;
            for (const auto& inMask : includeFileGlobsW_) {
                if (wildcardMatchW(fname, inMask)) {
                    anyMatch = true;
                    break;
                }
            }
            if (!anyMatch) return false;
        }

        return true;
    }

    FsNode* cloneSubtree(const FsNode* node, bool isRoot, bool ancestorDirMatched,
                         bool hasHardLinks, NodeArena& arena, std::vector<FsNode*>& keptStack) const {
        if (node->isFile()) {
            if (!matchesFileInternal(node, true, ancestorDirMatched)) return nullptr;
            FsNode* copy = arena.create<FsNode>();
            copy->kind = node->kind;
            wchar_t* nameBuf = arena.copyWideString(node->name.data(), node->name.size());
            copy->name = std::wstring_view(nameBuf, node->name.size());
            copy->logicalBytes = node->logicalBytes;
            copy->allocatedBytes = node->allocatedBytes;
            copy->winAttrs = node->winAttrs;
            copy->createdAt = node->createdAt;
            copy->accessedAt = node->accessedAt;
            copy->modifiedAt = node->modifiedAt;
            copy->isAltStream = node->isAltStream;
            copy->isHardLink = node->isHardLink;
            copy->diagTag = node->diagTag;
            return copy;
        }

        if (node->isContainer()) {
            // Subtree size pruning: if entire directory is smaller than minimum size bound, no file inside can match
            if (minLogicalBound_ > 0) {
                uint64_t dirLog = (node->logicalBytes > 0) ? static_cast<uint64_t>(node->logicalBytes) : 0ULL;
                if (dirLog < minLogicalBound_) return nullptr;
            }
            if ((!hasHardLinks || !node->hasHardLinkInSubtree) && minAllocatedBound_ > 0) {
                uint64_t dirAlloc = (node->allocatedBytes > 0) ? static_cast<uint64_t>(node->allocatedBytes) : 0ULL;
                if (dirAlloc < minAllocatedBound_) return nullptr;
            }

            if (!isRoot && !node->isVolume() && !excludeDirGlobsW_.empty()) {
                for (const auto& exD : excludeDirGlobsW_) {
                    if (wildcardMatchW(node->name, exD)) return nullptr;
                }
            }

            bool dirMatched = ancestorDirMatched;
            if (!dirMatched && !node->isVolume()) {
                for (const auto& inD : includeDirGlobsW_) {
                    if (wildcardMatchW(node->name, inD)) {
                        dirMatched = true;
                        break;
                    }
                }
            }

            // Defer arena node allocation until at least one descendant matches (zero wasted arena memory!)
            const size_t base = keptStack.size();
            for (const auto& c : node->children) {
                FsNode* fc = cloneSubtree(c, false, dirMatched, hasHardLinks, arena, keptStack);
                if (fc) {
                    keptStack.push_back(fc);
                }
            }
            const size_t nKept = keptStack.size() - base;
            if (nKept == 0 && !isRoot) {
                return nullptr;
            }

            FsNode* copy = arena.create<FsNode>();
            copy->kind = node->kind;
            wchar_t* nameBuf = arena.copyWideString(node->name.data(), node->name.size());
            copy->name = std::wstring_view(nameBuf, node->name.size());
            copy->winAttrs = node->winAttrs;
            copy->createdAt = node->createdAt;
            copy->accessedAt = node->accessedAt;
            copy->modifiedAt = node->modifiedAt;
            copy->isAltStream = node->isAltStream;
            copy->isHardLink = node->isHardLink;
            copy->diagTag = node->diagTag;
            copy->volumeTotalBytes = node->volumeTotalBytes;
            copy->volumeFreeBytes = node->volumeFreeBytes;

            if (nKept > 0) {
                FsNode** ptrArray = arena.allocNodePointers(nKept);
                for (size_t i = 0; i < nKept; ++i) {
                    FsNode* fc = keptStack[base + i];
                    fc->parent = copy;
                    ptrArray[i] = fc;
                }
                copy->children.assignFromArena(ptrArray, static_cast<uint32_t>(nKept));
            }
            keptStack.resize(base);
            return copy;
        }
        return nullptr;
    }

    void parseExpression(const std::string& expr) {
        std::string trimmed = trimWhitespace(expr);
        if (trimmed.empty()) {
            empty_ = true;
            return;
        }
        empty_ = false;

        size_t pos = 0;
        while (pos <= trimmed.size()) {
            size_t semi = trimmed.find(';', pos);
            std::string tok = (semi == std::string::npos)
                ? trimmed.substr(pos)
                : trimmed.substr(pos, semi - pos);
            tok = trimWhitespace(tok);
            if (!tok.empty()) parseClause(tok);
            if (semi == std::string::npos) break;
            pos = semi + 1;
        }
    }

    void parseClause(const std::string& rawClause) {
        bool negated = false;
        std::string tok = rawClause;
        if (!tok.empty() && (tok[0] == '!' || tok[0] == '-')) {
            negated = true;
            tok = trimWhitespace(tok.substr(1));
        }
        if (tok.empty()) return;

        std::string low = asciiLower(tok);

        // Directory filter via explicit key ("dir:<glob>" or "folder:<glob>") or trailing slash ("node_modules/")
        if (low.rfind("dir:", 0) == 0 || low.rfind("folder:", 0) == 0 || low.rfind("@dir:", 0) == 0) {
            size_t colon = low.find(':');
            std::string mask = trimWhitespace(low.substr(colon + 1));
            if (!mask.empty()) {
                addDirGlobInternal(mask, negated);
            }
            return;
        }
        if (low.size() > 1 && low.back() == '/') {
            std::string mask = low.substr(0, low.size() - 1);
            addDirGlobInternal(mask, negated);
            return;
        }

        if (low.rfind("@category:", 0) == 0 || low.rfind("category:", 0) == 0) {
            size_t colon = low.find(':');
            std::string qname = asciiLower(trimWhitespace(tok.substr(colon + 1)));
            bool matchedCat = false;
            for (const auto& cat : categories_) {
                std::string cname = asciiLower(cat.name);
                if (cname == qname || cname.find(qname) != std::string::npos) {
                    matchedCat = true;
                    for (const auto& ext : cat.extensions) {
                        addFileGlobInternal("*." + ext, negated);
                    }
                }
            }
            if (!matchedCat) warnings_.push_back("Unknown category filter: " + tok);
            return;
        }

        if (low.rfind("@attr:", 0) == 0 || low.rfind("attr:", 0) == 0) {
            size_t colon = low.find(':');
            parseAttributeClause(low.substr(colon + 1), negated);
            return;
        }

        size_t opIdx = tok.find_first_of("<>");
        if (opIdx != std::string::npos) {
            char op = tok[opIdx];
            std::string lhs = asciiLower(trimWhitespace(tok.substr(0, opIdx)));
            std::string rhs = asciiLower(trimWhitespace(tok.substr(opIdx + 1)));
            if (parseMetricComparison(lhs, op, rhs)) return;
            warnings_.push_back("Invalid size or age clause: " + rawClause);
            return;
        }

        addFileGlobInternal(low, negated);
    }

    void addDirGlobInternal(const std::string& mask, bool negated) {
        if (mask.empty()) return;
        if (negated) {
            excludeDirGlobs_.push_back(mask);
            excludeDirGlobsW_.push_back(utf8ToWide(mask));
        } else {
            includeDirGlobs_.push_back(mask);
            includeDirGlobsW_.push_back(utf8ToWide(mask));
        }
    }

    void addFileGlobInternal(const std::string& mask, bool negated) {
        if (mask.empty()) return;
        if (negated) {
            excludeFileGlobs_.push_back(mask);
            excludeFileGlobsW_.push_back(utf8ToWide(mask));
        } else {
            includeFileGlobs_.push_back(mask);
            includeFileGlobsW_.push_back(utf8ToWide(mask));
        }
    }

    static bool isTimeFieldKeyword(const std::string& k) {
        return k == "age" || k == "modified" || k == "mtime" || k == "mod" ||
               k == "created" || k == "ctime" || k == "accessed" || k == "atime";
    }

    bool parseMetricComparison(const std::string& lhs, char op, const std::string& rhs) {
        size_t i = 0;
        while (i < rhs.size() && ((rhs[i] >= '0' && rhs[i] <= '9') || rhs[i] == '.')) ++i;
        if (i == 0) return false;
        double val = 0.0;
        if (!parseNonNegDoubleSafe(std::string_view(rhs).substr(0, i), val)) return false;
        std::string unit = trimWhitespace(rhs.substr(i));
        if (unit.empty()) unit = "b";

        uint64_t byteScale = 0;
        if (unit == "b" || unit == "byte" || unit == "bytes") byteScale = 1ULL;
        else if (unit == "k" || unit == "kb" || unit == "kib") byteScale = 1024ULL;
        else if (unit == "m" || unit == "mb" || unit == "mib") byteScale = 1024ULL * 1024ULL;
        else if (unit == "g" || unit == "gb" || unit == "gib") byteScale = 1024ULL * 1024ULL * 1024ULL;
        else if (unit == "t" || unit == "tb" || unit == "tib") byteScale = 1024ULL * 1024ULL * 1024ULL * 1024ULL;

        if (byteScale > 0 && !(unit == "m" && isTimeFieldKeyword(lhs))) {
            MetricKind kind = MetricKind::AllocatedBytes;
            if (!lhs.empty()) {
                if (lhs == "logical" || lhs == "log" || lhs == "size") {
                    kind = MetricKind::LogicalBytes;
                } else if (lhs == "allocated" || lhs == "alloc" || lhs == "cluster" || lhs == "disk") {
                    kind = MetricKind::AllocatedBytes;
                } else {
                    return false;
                }
            }
            double scaled = val * static_cast<double>(byteScale);
            if (!std::isfinite(scaled) || scaled > static_cast<double>(UINT64_MAX)) return false;
            uint64_t threshold = static_cast<uint64_t>(scaled);
            bool isUpper = (op == '<');
            if (!isUpper) {
                if (kind == MetricKind::AllocatedBytes && threshold > minAllocatedBound_) {
                    minAllocatedBound_ = threshold;
                } else if (kind == MetricKind::LogicalBytes && threshold > minLogicalBound_) {
                    minLogicalBound_ = threshold;
                }
            }
            metricPredicates_.push_back(MetricPredicate{kind, isUpper, threshold});
            return true;
        }

        constexpr uint64_t kSecTicks = 10000000ULL;
        uint64_t timeScale = 0;
        if (unit == "s" || unit == "sec" || unit == "secs" || unit == "second" || unit == "seconds") timeScale = kSecTicks;
        else if (unit == "m" || unit == "min" || unit == "mins" || unit == "minute" || unit == "minutes") timeScale = 60ULL * kSecTicks;
        else if (unit == "h" || unit == "hr" || unit == "hrs" || unit == "hour" || unit == "hours") timeScale = 3600ULL * kSecTicks;
        else if (unit == "d" || unit == "day" || unit == "days") timeScale = 86400ULL * kSecTicks;
        else if (unit == "w" || unit == "wk" || unit == "wks" || unit == "week" || unit == "weeks") timeScale = 7ULL * 86400ULL * kSecTicks;
        else if (unit == "mo" || unit == "mon" || unit == "month" || unit == "months") timeScale = 30ULL * 86400ULL * kSecTicks;
        else if (unit == "y" || unit == "yr" || unit == "yrs" || unit == "year" || unit == "years") timeScale = 365ULL * 86400ULL * kSecTicks;

        if (timeScale == 0) return false;
        double scaledTicks = val * static_cast<double>(timeScale);
        if (!std::isfinite(scaledTicks) || scaledTicks > static_cast<double>(UINT64_MAX)) return false;
        uint64_t ticks = static_cast<uint64_t>(scaledTicks);

        MetricKind kind = MetricKind::ModifiedAgeTicks;
        if (!lhs.empty()) {
            if (lhs == "created" || lhs == "ctime") kind = MetricKind::CreatedAgeTicks;
            else if (lhs == "accessed" || lhs == "atime") kind = MetricKind::AccessedAgeTicks;
            else if (lhs == "modified" || lhs == "mtime" || lhs == "mod" || lhs == "age") kind = MetricKind::ModifiedAgeTicks;
            else return false;
        }

        metricPredicates_.push_back(MetricPredicate{kind, (op == '<'), ticks});
        return true;
    }

    void parseAttributeClause(const std::string& expr, bool globalNeg) {
        size_t i = 0;
        char op = '+';
        while (i < expr.size()) {
            if (expr[i] == '+' || expr[i] == '-' || expr[i] == ',') {
                if (expr[i] != ',') op = expr[i];
                ++i;
                continue;
            }
            size_t j = i;
            while (j < expr.size() && expr[j] != '+' && expr[j] != '-' && expr[j] != ',') ++j;
            std::string token = trimWhitespace(expr.substr(i, j - i));
            i = j;
            if (token.empty()) continue;

            uint32_t flag = 0;
            bool streamFlag = false;
            if (token == "archive") flag = FILE_ATTRIBUTE_ARCHIVE;
            else if (token == "system" || token == "sys") flag = FILE_ATTRIBUTE_SYSTEM;
            else if (token == "readonly" || token == "ro") flag = FILE_ATTRIBUTE_READONLY;
            else if (token == "hidden" || token == "hid") flag = FILE_ATTRIBUTE_HIDDEN;
            else if (token == "compressed" || token == "comp") flag = FILE_ATTRIBUTE_COMPRESSED;
            else if (token == "encrypted" || token == "enc") flag = FILE_ATTRIBUTE_ENCRYPTED;
            else if (token == "offline") flag = FILE_ATTRIBUTE_OFFLINE;
            else if (token == "temporary" || token == "temp") flag = FILE_ATTRIBUTE_TEMPORARY;
            else if (token == "sparse") flag = FILE_ATTRIBUTE_SPARSE_FILE;
            else if (token == "ads" || token == "stream" || token == "streams") streamFlag = true;
            else {
                warnings_.push_back("Unknown attribute flag: " + token);
                continue;
            }

            bool mustBeAbsent = globalNeg ^ (op == '-');
            attrPredicates_.push_back(AttributePredicate{flag, streamFlag, mustBeAbsent});
        }
    }

    std::string rawExpr_;
    std::vector<FileCategory> categories_;
    bool empty_ = true;
    uint64_t nowTicks_ = 0;
    std::vector<std::string> warnings_;

    std::vector<std::string> includeFileGlobs_;
    std::vector<std::string> excludeFileGlobs_;
    std::vector<std::string> includeDirGlobs_;
    std::vector<std::string> excludeDirGlobs_;

    std::vector<std::wstring> includeFileGlobsW_;
    std::vector<std::wstring> excludeFileGlobsW_;
    std::vector<std::wstring> includeDirGlobsW_;
    std::vector<std::wstring> excludeDirGlobsW_;

    std::vector<MetricPredicate> metricPredicates_;
    std::vector<AttributePredicate> attrPredicates_;

    uint64_t minAllocatedBound_ = 0;
    uint64_t minLogicalBound_   = 0;
    FlatStringMap<size_t> extToCategory_;
};

} // namespace allocsight
