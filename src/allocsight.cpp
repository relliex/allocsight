#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define INITGUID
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <propidl.h>
#include <portabledevice.h>
#include <portabledeviceapi.h>
#include <portabledevicetypes.h>

#include "alloc_types.hpp"
#include "alloc_scanner.hpp"
#include "alloc_wpd.hpp"
#include "alloc_adb.hpp"
#include "alloc_filter.hpp"
#include "alloc_views.hpp"
#include <chrono>
#include <fstream>

using namespace allocsight;

static bool parseSizeOption(const std::string& raw, int64_t& outBytes) {
    std::string low = asciiLower(trimWhitespace(raw));
    if (low.empty()) return false;
    size_t i = 0;
    while (i < low.size() && ((low[i] >= '0' && low[i] <= '9') || low[i] == '.')) ++i;
    if (i == 0) return false;
    double val = 0.0;
    if (!parseNonNegDoubleSafe(std::string_view(low).substr(0, i), val)) return false;
    std::string unit = trimWhitespace(low.substr(i));
    int64_t mult = 1;
    if (unit.empty() || unit == "b" || unit == "byte" || unit == "bytes") mult = 1LL;
    else if (unit == "k" || unit == "kb" || unit == "kib") mult = 1024LL;
    else if (unit == "m" || unit == "mb" || unit == "mib") mult = 1024LL * 1024LL;
    else if (unit == "g" || unit == "gb" || unit == "gib") mult = 1024LL * 1024LL * 1024LL;
    else if (unit == "t" || unit == "tb" || unit == "tib") mult = 1024LL * 1024LL * 1024LL * 1024LL;
    else return false;
    double scaled = val * static_cast<double>(mult);
    if (!std::isfinite(scaled) || scaled > static_cast<double>(INT64_MAX)) return false;
    outBytes = static_cast<int64_t>(scaled);
    return true;
}

static bool isKnownCommand(const std::string& s) {
    return s == "drives" || s == "tree" || s == "top" ||
           s == "categories" || s == "analyze" || s == "report" || s == "scan";
}

static void printBannerHelp() {
    std::cout <<
R"(================================================================================
 AllocSight v1.1.3 - High-Concurrency Disk Allocation & AI Space Cleanup CLI
 License: MIT (Zero-Dependency Native Win32 C++17 Implementation)
================================================================================

USAGE:
  allocsight drives                         List all logical volumes & capacity
  allocsight tree       <path> [options]    Hierarchical cluster-allocation tree
  allocsight top        <path> [options]    Top-N largest files & directories
  allocsight categories <path> [options]    Breakdown by AI/dev categories & exts
  allocsight analyze    <path> [options]    Smart cleanup & redundancy diagnostic
  allocsight report     <path> [options]    Generate clickable Markdown report

OPTIONS:
  -f, --filter "<expr>"    Filter expression (e.g. "*.whl;>100mb;dir:node_modules")
  -d, --depth <N>          Max directory tree depth to display (default: 2, -1=unlimited)
      --scan-depth <N>     Limit directory traversal depth during scan (default: unlimited)
  -n, --top <N>            Max items per level or list (default: 20)
  -m, --min-size <size>    Minimum allocated size to display (e.g. 50mb, 1gb)
  -t, --threads <N>        Worker threads for parallel Win32 scan (default: auto)
  -o, --output <file>      Write output (e.g. Markdown report or JSON) to file
      --files              Include only regular files in top/tree
      --folders            Include only directories in top/tree
      --ads                Inspect NTFS Alternate Data Streams (FindFirstStreamW)
      --hardlinks          Deduplicate NTFS hard links (prevents WinSxS double counting)
      --logical            Rank/display by logical size instead of cluster size
      --unlocaldisk        Enable scanning portable devices (MTP/WPD or Android ADB)
  -j, --json               Emit structured JSON (with file:/// URIs) for AI agents
  -q, --quiet              Suppress stderr scan telemetry summary

FILTER SYNTAX EXAMPLES:
  - File globs   : *.gguf;*.safetensors  !*.log (prefix '!' or '-' to exclude)
  - Folder globs : dir:node_modules;dir:.venv  !dir:windows (or trailing '/')
  - Size bounds  : >100mb  <4kb  allocated>1gb  logical>500mb
  - Time / Age   : >6months  <7days  created>30days  modified>1year
  - Categories   : category:AI Models    category:Archives    category:Virtual
  - Attributes   : attr:hidden+system    attr:compressed      attr:sparse+ads
================================================================================
)";
}

int wmain(int argc, wchar_t* argv[]) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCtrlHandler(ConsoleCtrlHandler, TRUE);

    if (argc <= 1) {
        printBannerHelp();
        return 0;
    }

    std::vector<std::wstring> args;
    for (int i = 1; i < argc; ++i) {
        args.emplace_back(argv[i]);
    }

    ScanConfig scanCfg{};
    RenderOptions renderOpts{};
    std::string filterExpr;
    std::wstring outputPath;
    std::vector<std::wstring> positional;
    bool unlocalDisk = false;
    bool endOfFlags = false;

    // Pre-scan for -j/--json so version and argument validation errors also emit structured JSON
    for (size_t idx = 0; idx < args.size(); ++idx) {
        std::string a = wideToUtf8(args[idx]);
        if (a == "--") break;
        if (a == "-j" || a == "--json") {
            renderOpts.jsonOutput = true;
            break;
        }
        if (a == "-f" || a == "--filter" || a == "-d" || a == "--depth" ||
            a == "--scan-depth" || a == "-n" || a == "--top" ||
            a == "-m" || a == "--min-size" || a == "-t" || a == "--threads" ||
            a == "-o" || a == "--output") {
            ++idx;
        }
    }

    std::string firstArg = asciiLower(wideToUtf8(args[0]));
    if (firstArg == "help" || firstArg == "-h" || firstArg == "--help" || firstArg == "/?") {
        printBannerHelp();
        return 0;
    }
    if (firstArg == "version" || firstArg == "-v" || firstArg == "--version") {
        if (renderOpts.jsonOutput) {
            std::cout << "{\"name\": \"AllocSight\", \"version\": \"1.1.3\", \"license\": \"MIT\"}\n";
        } else {
            std::cout << "AllocSight v1.1.3 (MIT License)\n";
        }
        return 0;
    }

    auto emitCliError = [&](const std::string& msg, std::ostream* out = nullptr) {
        if (renderOpts.jsonOutput) {
            std::ostream& target = out ? *out : std::cout;
            target << "{\"error\": \"" << escapeJson(msg) << "\"}\n";
        } else {
            std::cerr << "[ERROR] " << msg << "\n";
        }
    };

    auto requireValue = [&](size_t& idx, const std::string& flag) -> bool {
        if (idx + 1 >= args.size()) {
            emitCliError("Missing value for option '" + flag + "'.");
            return false;
        }
        ++idx;
        return true;
    };

    for (size_t idx = 0; idx < args.size(); ++idx) {
        std::string a = wideToUtf8(args[idx]);
        if (!endOfFlags && a == "--") {
            endOfFlags = true;
            continue;
        }
        if (!endOfFlags && (a == "-h" || a == "--help" || a == "/?")) {
            printBannerHelp();
            return 0;
        }
        if (!endOfFlags && (a == "-v" || a == "--version")) {
            if (renderOpts.jsonOutput) {
                std::cout << "{\"name\": \"AllocSight\", \"version\": \"1.1.3\", \"license\": \"MIT\"}\n";
            } else {
                std::cout << "AllocSight v1.1.3 (MIT License)\n";
            }
            return 0;
        }
        if (!endOfFlags && (a == "-f" || a == "--filter")) {
            if (!requireValue(idx, a)) return 1;
            filterExpr = wideToUtf8(args[idx]);
        } else if (!endOfFlags && (a == "-d" || a == "--depth")) {
            if (!requireValue(idx, a)) return 1;
            int64_t val = 0;
            if (!parseInt64Safe(wideToUtf8(args[idx]), val) || val < -1 || val > 10000) {
                emitCliError("Invalid depth value for '" + a + "': " + wideToUtf8(args[idx]));
                return 1;
            }
            renderOpts.maxDepth = static_cast<int>(val);
        } else if (!endOfFlags && a == "--scan-depth") {
            if (!requireValue(idx, a)) return 1;
            int64_t val = 0;
            if (!parseInt64Safe(wideToUtf8(args[idx]), val) || val < -1 || val > 10000) {
                emitCliError("Invalid value for '--scan-depth': " + wideToUtf8(args[idx]));
                return 1;
            }
            scanCfg.maxScanDepth = static_cast<int>(val);
        } else if (!endOfFlags && (a == "-n" || a == "--top")) {
            if (!requireValue(idx, a)) return 1;
            int64_t val = 0;
            if (!parseInt64Safe(wideToUtf8(args[idx]), val) || val < 0 || val > 1000000) {
                emitCliError("Invalid count for '" + a + "': " + wideToUtf8(args[idx]));
                return 1;
            }
            renderOpts.topLimit = static_cast<int>(val);
        } else if (!endOfFlags && (a == "-m" || a == "--min-size")) {
            if (!requireValue(idx, a)) return 1;
            int64_t bytes = 0;
            if (!parseSizeOption(wideToUtf8(args[idx]), bytes)) {
                emitCliError("Invalid size for '" + a + "': " + wideToUtf8(args[idx]));
                return 1;
            }
            renderOpts.minBytes = bytes;
        } else if (!endOfFlags && (a == "-t" || a == "--threads")) {
            if (!requireValue(idx, a)) return 1;
            int64_t val = 0;
            if (!parseInt64Safe(wideToUtf8(args[idx]), val) || val < 1 || val > 256) {
                emitCliError("Invalid thread count for '" + a + "' (expected 1..256): " + wideToUtf8(args[idx]));
                return 1;
            }
            scanCfg.workerThreads = static_cast<int>(val);
        } else if (!endOfFlags && (a == "-o" || a == "--output")) {
            if (!requireValue(idx, a)) return 1;
            outputPath = args[idx];
        } else if (!endOfFlags && a == "--files") {
            renderOpts.filesOnly = true;
        } else if (!endOfFlags && (a == "--folders" || a == "--dirs")) {
            renderOpts.dirsOnly = true;
        } else if (!endOfFlags && a == "--ads") {
            scanCfg.includeAltStreams = true;
        } else if (!endOfFlags && a == "--hardlinks") {
            scanCfg.detectHardLinks = true;
        } else if (!endOfFlags && a == "--logical") {
            renderOpts.useLogical = true;
        } else if (!endOfFlags && (a == "--unlocaldisk" || a == "--unlocal")) {
            unlocalDisk = true;
        } else if (!endOfFlags && (a == "-j" || a == "--json")) {
            renderOpts.jsonOutput = true;
        } else if (!endOfFlags && (a == "-q" || a == "--quiet")) {
            scanCfg.quietMode = true;
        } else if (!endOfFlags && !a.empty() && a[0] == '-') {
            emitCliError("Unknown option: " + a);
            return 1;
        } else {
            positional.push_back(args[idx]);
        }
    }

    std::string cmd = "tree";
    if (!positional.empty()) {
        std::string maybeCmd = asciiLower(wideToUtf8(positional[0]));
        if (isKnownCommand(maybeCmd)) {
            cmd = maybeCmd;
            positional.erase(positional.begin());
        }
    }

    std::ofstream fileOut;
    std::ostream* outStream = &std::cout;
    if (!outputPath.empty()) {
        fileOut.open(outputPath.c_str(), std::ios::out | std::ios::binary | std::ios::trunc);
        if (!fileOut) {
            emitCliError("Cannot open output file: " + wideToUtf8(outputPath));
            return 1;
        }
        outStream = &fileOut;
    }

    if (cmd == "drives") {
        ReportEngine::renderDrives(renderOpts.jsonOutput, *outStream, unlocalDisk);
        return 0;
    }

    if (positional.empty()) {
        if (unlocalDisk) {
            auto wpdDevices = WpdManager::enumerateDevices();
            auto adbDevices = AdbManager::enumerateDevices();
            if (wpdDevices.empty() && adbDevices.empty()) {
                if (renderOpts.jsonOutput) {
                    emitCliError("No portable (WPD/MTP) or Android (ADB) devices detected.", outStream);
                } else {
                    std::cerr << "[ERROR] No portable (WPD/MTP) or Android (ADB) devices detected.\n"
                              << "Please connect your mobile device via USB and ensure it is set to 'File Transfer / MTP' mode or USB Debugging.\n"
                              << "Run 'allocsight drives --unlocaldisk' to check status.\n";
                }
                return 1;
            }
            if (renderOpts.jsonOutput) {
                ReportEngine::renderDrives(true, *outStream, true);
                return 0;
            }
            std::cerr << "[INFO] Detected Mobile Devices:\n";
            for (const auto& ad : adbDevices) {
                std::cerr << "  [ADB] \"adb:" << ad.index << "\" - " << (ad.model.empty() ? ad.serial : ad.model)
                          << " (Serial: " << ad.serial << ", State: " << ad.state << ")\n";
            }
            for (const auto& wd : wpdDevices) {
                std::cerr << "  [MTP] \"wpd:" << wd.index << "\" - " << wideToUtf8(wd.friendlyName) << "\n";
            }
            std::cerr << "\nTo scan, specify target device, for example:\n";
            if (!adbDevices.empty()) {
                std::cerr << "  allocsight " << cmd << " \"adb:0\" --unlocaldisk    (Full Android Storage & App Data)\n";
                std::cerr << "  allocsight analyze \"adb:0\" --unlocaldisk (Smart Android Cleanup & Redundancy Diagnostic)\n";
            }
            if (!wpdDevices.empty()) {
                std::cerr << "  allocsight " << cmd << " \"wpd:0\" --unlocaldisk    (MTP Public Media Storage)\n";
            }
            return 0;
        }
        if (renderOpts.jsonOutput) {
            emitCliError("Missing target directory or volume path.", outStream);
        } else {
            std::cerr << "[ERROR] Missing target directory or volume path.\n";
            printBannerHelp();
        }
        return 1;
    }

    bool isWpd = isWpdTarget(positional[0]);
    bool isAdb = isAdbTarget(positional[0]);
    if ((isWpd || isAdb) && !unlocalDisk) {
        emitCliError("Portable / Android device target '" + wideToUtf8(positional[0]) + "' requires '--unlocaldisk'.", outStream);
        return 1;
    }

    if (renderOpts.jsonOutput) {
        scanCfg.quietMode = true;
    }

    auto tStart = std::chrono::steady_clock::now();
    ScanTelemetry telemetry{};
    VolumeMetrics volInfo{};
    FsNodePtr root;
    if (isAdb) {
        root = AdbScanner::scan(positional[0], scanCfg, telemetry, &volInfo);
    } else if (isWpd) {
        root = WpdScanner::scan(positional[0], scanCfg, telemetry, &volInfo);
    } else {
        root = ParallelScanner::scan(positional[0], scanCfg, telemetry, &volInfo);
    }
    auto tEnd = std::chrono::steady_clock::now();
    double secs = std::chrono::duration<double>(tEnd - tStart).count();

    if (!root) {
        emitCliError("Target scan failed or produced an empty/inaccessible tree.", outStream);
        return 1;
    }

    ScanSummary summary{};
    summary.elapsedMs           = secs * 1000.0;
    summary.filesCount          = telemetry.filesCount.load(std::memory_order_relaxed);
    summary.dirsCount           = telemetry.dirsCount.load(std::memory_order_relaxed);
    summary.altStreamsCount     = telemetry.altStreamsCount.load(std::memory_order_relaxed);
    summary.hardLinksDeduped    = telemetry.hardLinksCount.load(std::memory_order_relaxed);
    summary.hardLinksBytesSaved = telemetry.hardLinksBytesSaved.load(std::memory_order_relaxed);
    summary.accessErrors        = telemetry.accessErrors.load(std::memory_order_relaxed);
    summary.threadsUsed         = telemetry.threadsUsed;
    summary.backupPrivilege     = telemetry.backupPrivilegeEnabled;
    summary.wasCancelled        = telemetry.wasCancelled.load(std::memory_order_relaxed);

    if (!renderOpts.jsonOutput && !scanCfg.quietMode) {
        if (isAdb) {
            std::cerr << "[AllocSight scanned Android (ADB) device in " << std::fixed << std::setprecision(2) << secs << "s | "
                      << summary.dirsCount << " categories/apps, "
                      << summary.filesCount << " storage items | "
                      << "Data=" << humanBytes(telemetry.logicalTotal.load()) << "]\n";
        } else if (isWpd) {
            std::cerr << "[AllocSight scanned portable device in " << std::fixed << std::setprecision(2) << secs << "s | "
                      << summary.dirsCount << " dirs, "
                      << summary.filesCount << " files | "
                      << "Data=" << humanBytes(telemetry.logicalTotal.load()) << "]\n";
        } else {
            std::cerr << "[AllocSight scanned in " << std::fixed << std::setprecision(2) << secs << "s | "
                      << summary.dirsCount << " dirs, "
                      << summary.filesCount << " files";
            if (summary.hardLinksDeduped > 0) {
                std::cerr << ", " << summary.hardLinksDeduped << " hardlinks deduped ("
                          << humanBytes(summary.hardLinksBytesSaved) << " saved)";
            }
            std::cerr << " | Threads=" << summary.threadsUsed << ", "
                      << "Cluster=" << volInfo.clusterBytes << "B, "
                      << "BackupPriv=" << (summary.backupPrivilege ? "ON" : "OFF") << "]\n";
        }
    }

    std::unique_ptr<QueryFilter> qf;
    if (!filterExpr.empty()) {
        qf = std::make_unique<QueryFilter>(filterExpr);
        if (!renderOpts.jsonOutput) {
            for (const auto& w : qf->warnings()) {
                std::cerr << "[Filter Warning] " << w << "\n";
            }
        }
        if (!qf->isEmpty()) {
            root = qf->applyToTree(root.get());
        }
    }

    if (!root) {
        if (renderOpts.jsonOutput) {
            *outStream << "{\n"
                       << "  \"root\": \"" << escapeJson(wideToUtf8(positional[0])) << "\",\n"
                       << "  \"matchedItems\": 0";
            ReportEngine::emitTelemetryJson(&summary, *outStream, 2);
            *outStream << "\n}\n";
        } else {
            std::cerr << "[ERROR] Filter matched 0 items, tree is empty.\n";
        }
        return 0;
    }

    if (cmd == "top") {
        ReportEngine::renderTop(root.get(), renderOpts, *outStream, &summary);
    } else if (cmd == "categories") {
        if (!qf) qf = std::make_unique<QueryFilter>();
        ReportEngine::renderCategories(root.get(), *qf, renderOpts, *outStream, &summary);
    } else if (cmd == "analyze") {
        ReportEngine::renderAnalyze(root.get(), renderOpts, *outStream, &summary);
    } else if (cmd == "report") {
        ReportEngine::renderMarkdownReport(root.get(), renderOpts, *outStream);
        if (!outputPath.empty() && !scanCfg.quietMode) {
            std::cerr << "[Report written to " << wideToUtf8(outputPath) << "]\n";
        }
    } else {
        ReportEngine::renderTree(root.get(), renderOpts, *outStream, &summary);
    }

    return 0;
}
