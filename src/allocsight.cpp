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
#include <shellapi.h>
#include <sddl.h>
#include <fcntl.h>
#include <io.h>
#include <propidl.h>
#include <portabledevice.h>
#include <portabledeviceapi.h>
#include <portabledevicetypes.h>

#include "alloc_types.hpp"
#include "alloc_scanner.hpp"
#include "alloc_mft.hpp"
#include "alloc_wpd.hpp"
#include "alloc_adb.hpp"
#include "alloc_filter.hpp"
#include "alloc_views.hpp"
#include <chrono>
#include <fstream>
#include <thread>

using namespace allocsight;

enum class PcEntryMode : uint8_t {
    Auto = 0,     // Elevated NTFS volume root -> MFT; otherwise Win32 NT relative handles
    NonAdmin = 1, // Explicit Non-Admin Win32 NT relative-handle engine (zero UAC)
    Admin = 2,    // Explicit Admin mode (NTFS $MFT on NTFS volumes, SeBackupPrivilege Win32 elsewhere)
    Mft = 3       // Explicit Admin NTFS Raw $MFT engine (even on subdirectories)
};

enum class MobileEntryMode : uint8_t {
    Auto = 0,     // Prefer online ADB if available, otherwise No-ADB WPD/MTP
    Adb = 1,      // Explicit ADB Mode (dumpsys diskstats + concurrent on-device /sdcard scan)
    NoAdbMtp = 2  // Explicit No-ADB Mode (WPD/MTP bulk property scanner, zero USB debugging)
};

static std::wstring quoteWin32Arg(const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
        return arg;
    }
    std::wstring out;
    out.reserve(arg.size() + 4);
    out.push_back(L'"');
    for (size_t i = 0; i < arg.size(); ++i) {
        size_t backslashes = 0;
        while (i < arg.size() && arg[i] == L'\\') {
            ++backslashes;
            ++i;
        }
        if (i == arg.size()) {
            // Escape all trailing backslashes so they don't escape the closing quote
            out.append(backslashes * 2, L'\\');
            break;
        } else if (arg[i] == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
        } else {
            out.append(backslashes, L'\\');
            out.push_back(arg[i]);
        }
    }
    out.push_back(L'"');
    return out;
}

static bool relayTempFileToStream(const std::wstring& path, FILE* dst) {
    std::ifstream in(path.c_str(), std::ios::binary);
    if (!in) return false;
    char buf[65536];
    while (in) {
        in.read(buf, sizeof(buf));
        std::streamsize got = in.gcount();
        if (got > 0) {
            std::fwrite(buf, 1, static_cast<size_t>(got), dst);
        }
    }
    std::fflush(dst);
    return true;
}

// Launch an elevated child via official Windows UAC prompt (ShellExecuteExW "runas") and relay
// its stderr live over a Win32 Named Pipe (streaming real-time progress ticker) plus stdout & exit code.
static int runSelfElevatedWithUac(
    const std::vector<std::wstring>& origArgs,
    bool jsonMode,
    bool quietMode,
    std::ostream* errOut)
{
    wchar_t exeBuf[MAX_PATH]{};
    DWORD exeLen = GetModuleFileNameW(nullptr, exeBuf, MAX_PATH);
    if (exeLen == 0 || exeLen >= MAX_PATH) {
        if (jsonMode) {
            (errOut ? *errOut : std::cout) << "{\"error\": \"Failed to resolve executable path for UAC elevation.\", \"requiresAdmin\": true}\n";
        } else {
            std::cerr << "[ERROR] Failed to resolve executable path for UAC elevation.\n";
        }
        return 1;
    }

    wchar_t tmpDir[MAX_PATH]{};
    DWORD tmpLen = GetTempPathW(MAX_PATH, tmpDir);
    if (tmpLen == 0 || tmpLen >= MAX_PATH) {
        if (jsonMode) {
            (errOut ? *errOut : std::cout) << "{\"error\": \"Failed to resolve TEMP directory for UAC relay.\", \"requiresAdmin\": true}\n";
        } else {
            std::cerr << "[ERROR] Failed to resolve TEMP directory for UAC relay.\n";
        }
        return 1;
    }

    wchar_t cwdBuf[32768]{};
    DWORD cwdLen = GetCurrentDirectoryW(32768, cwdBuf);
    std::wstring callerCwd = (cwdLen > 0 && cwdLen < 32768) ? std::wstring(cwdBuf, cwdLen) : L"";

    std::wstring tag = std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(GetTickCount64());
    std::wstring prefix = std::wstring(tmpDir) + L"allocsight_uac_" + tag;
    std::wstring outFile = prefix + L"_out.tmp";
    std::wstring errFile = prefix + L"_err.tmp";

    // Pre-create stdout temp relay file (keeps stdout JSON/Markdown pure with zero interleaving)
    HANDLE hOutTmp = CreateFileW(outFile.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (hOutTmp != INVALID_HANDLE_VALUE) CloseHandle(hOutTmp);

    // Create Win32 Named Pipe for real-time live stderr progress streaming from the elevated child
    std::wstring pipeName = L"\\\\.\\pipe\\allocsight_uac_err_" + tag;
    PSECURITY_DESCRIPTOR pSd = nullptr;
    SECURITY_ATTRIBUTES pipeSa{};
    pipeSa.nLength = sizeof(pipeSa);
    pipeSa.bInheritHandle = FALSE;
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;OW)", SDDL_REVISION_1, &pSd, nullptr)) {
        pipeSa.lpSecurityDescriptor = pSd;
    }

    HANDLE hErrPipe = CreateNamedPipeW(
        pipeName.c_str(),
        PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
        1,
        0,
        65536,
        0,
        pSd ? &pipeSa : nullptr
    );
    if (pSd) {
        LocalFree(pSd);
        pSd = nullptr;
    }

    bool usingLivePipe = (hErrPipe != INVALID_HANDLE_VALUE);
    if (!usingLivePipe) {
        HANDLE hErrTmp = CreateFileW(errFile.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                     nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
        if (hErrTmp != INVALID_HANDLE_VALUE) CloseHandle(hErrTmp);
    }

    bool parentErrIsTty = (!jsonMode && !quietMode && _isatty(_fileno(stderr)) != 0);
    if (usingLivePipe && parentErrIsTty) {
        HANDLE hErrCon = GetStdHandle(STD_ERROR_HANDLE);
        DWORD mode = 0;
        if (GetConsoleMode(hErrCon, &mode)) {
            SetConsoleMode(hErrCon, mode | 0x0004 /* ENABLE_VIRTUAL_TERMINAL_PROCESSING */);
        }
    }

    struct TempCleanup {
        std::wstring a, b;
        ~TempCleanup() {
            if (!a.empty()) DeleteFileW(a.c_str());
            if (!b.empty()) DeleteFileW(b.c_str());
        }
    } cleanup{outFile, usingLivePipe ? std::wstring{} : errFile};

    HANDLE hPipeStopEvent = usingLivePipe ? CreateEventW(nullptr, TRUE, FALSE, nullptr) : nullptr;
    HANDLE hPipeDoneEvent = usingLivePipe ? CreateEventW(nullptr, TRUE, FALSE, nullptr) : nullptr;
    std::atomic<bool> pipeConnected{false};
    std::thread pipeReader;

    if (usingLivePipe) {
        pipeReader = std::thread([hErrPipe, hPipeStopEvent, hPipeDoneEvent, &pipeConnected]() {
            HANDLE hIoEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (!hIoEvent) {
                if (hPipeDoneEvent) SetEvent(hPipeDoneEvent);
                return;
            }
            OVERLAPPED ov{};
            ov.hEvent = hIoEvent;
            bool connected = false;
            BOOL cOk = ConnectNamedPipe(hErrPipe, &ov);
            if (cOk) {
                connected = true;
            } else {
                DWORD err = GetLastError();
                if (err == ERROR_PIPE_CONNECTED) {
                    connected = true;
                } else if (err == ERROR_IO_PENDING) {
                    HANDLE waits[2] = { hIoEvent, hPipeStopEvent };
                    DWORD wr = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                    if (wr == WAIT_OBJECT_0) {
                        DWORD dummy = 0;
                        connected = (GetOverlappedResult(hErrPipe, &ov, &dummy, FALSE) != 0);
                    } else {
                        CancelIoEx(hErrPipe, &ov);
                    }
                }
            }

            if (connected) {
                pipeConnected.store(true, std::memory_order_release);
                char buf[4096];
                while (true) {
                    ResetEvent(hIoEvent);
                    OVERLAPPED rov{};
                    rov.hEvent = hIoEvent;
                    DWORD got = 0;
                    BOOL rOk = ReadFile(hErrPipe, buf, sizeof(buf), &got, &rov);
                    if (!rOk) {
                        DWORD rErr = GetLastError();
                        if (rErr == ERROR_IO_PENDING) {
                            HANDLE waits[2] = { hIoEvent, hPipeStopEvent };
                            DWORD wr = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                            if (wr == WAIT_OBJECT_0) {
                                if (!GetOverlappedResult(hErrPipe, &rov, &got, FALSE)) {
                                    break;
                                }
                            } else {
                                CancelIoEx(hErrPipe, &rov);
                                break;
                            }
                        } else {
                            break; // ERROR_BROKEN_PIPE or EOF
                        }
                    }
                    if (got == 0) break;
                    std::fwrite(buf, 1, static_cast<size_t>(got), stderr);
                    std::fflush(stderr);
                }
                DisconnectNamedPipe(hErrPipe);
            }

            CloseHandle(hIoEvent);
            if (hPipeDoneEvent) SetEvent(hPipeDoneEvent);
        });
    }

    auto shutdownPipe = [&](bool childExitedCleanly) {
        if (!usingLivePipe) return;
        if (childExitedCleanly && pipeConnected.load(std::memory_order_acquire) && hPipeDoneEvent) {
            // Allow reader thread to naturally drain final bytes until ERROR_BROKEN_PIPE
            WaitForSingleObject(hPipeDoneEvent, 1500);
        }
        if (hPipeStopEvent) SetEvent(hPipeStopEvent);
        if (pipeReader.joinable()) pipeReader.join();
        if (hErrPipe != INVALID_HANDLE_VALUE) CloseHandle(hErrPipe);
        if (hPipeStopEvent) CloseHandle(hPipeStopEvent);
        if (hPipeDoneEvent) CloseHandle(hPipeDoneEvent);
    };

    std::wstring params;
    params += L"--internal-uac-out " + quoteWin32Arg(outFile);
    params += L" --internal-uac-err " + quoteWin32Arg(usingLivePipe ? pipeName : errFile);
    if (usingLivePipe && parentErrIsTty) {
        params += L" --internal-uac-tty";
    }
    if (!callerCwd.empty()) {
        params += L" --internal-uac-cwd " + quoteWin32Arg(callerCwd);
    }
    for (const auto& a : origArgs) {
        params.push_back(L' ');
        params += quoteWin32Arg(a);
    }

    if (!jsonMode && !quietMode) {
        std::cerr << "[AllocSight] Requesting Windows Administrator (UAC) confirmation... Please approve the prompt.\n";
        std::cerr.flush();
    }

    SHELLEXECUTEINFOW sei{};
    sei.cbSize       = sizeof(sei);
    sei.fMask        = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    sei.hwnd         = GetConsoleWindow();
    sei.lpVerb       = L"runas";
    sei.lpFile       = exeBuf;
    sei.lpParameters = params.c_str();
    sei.lpDirectory  = callerCwd.empty() ? nullptr : callerCwd.c_str();
    sei.nShow        = SW_HIDE;

    if (!ShellExecuteExW(&sei) || !sei.hProcess) {
        DWORD err = GetLastError();
        shutdownPipe(false);
        bool cancelled = (err == ERROR_CANCELLED);
        std::string msg = cancelled
            ? "Windows UAC elevation prompt was declined by the user. Re-run with '--non-admin' for standard scanning."
            : ("Failed to launch elevated AllocSight process via UAC (Win32 error " + std::to_string(err) + ").");
        if (jsonMode) {
            (errOut ? *errOut : std::cout)
                << "{\"error\": \"" << escapeJson(msg) << "\", \"requiresAdmin\": true, \"uacCancelled\": "
                << (cancelled ? "true" : "false") << "}\n";
        } else {
            std::cerr << "[ERROR] " << msg << "\n";
        }
        return 1;
    }

    // Wait for elevated child while respecting Ctrl+C cancellation
    while (true) {
        DWORD wr = WaitForSingleObject(sei.hProcess, 50);
        if (wr == WAIT_OBJECT_0) break;
        if (g_cancelRequested.load(std::memory_order_relaxed)) {
            TerminateProcess(sei.hProcess, 1);
            WaitForSingleObject(sei.hProcess, 1000);
            break;
        }
    }

    DWORD exitCode = 1;
    GetExitCodeProcess(sei.hProcess, &exitCode);
    CloseHandle(sei.hProcess);

    if (usingLivePipe) {
        shutdownPipe(true);
    } else {
        relayTempFileToStream(errFile, stderr);
    }
    relayTempFileToStream(outFile, stdout);
    return static_cast<int>(exitCode);
}

static bool isUnifiedMobileTarget(std::wstring_view p) {
    while (!p.empty() && (p.front() == L' ' || p.front() == L'"' || p.front() == L'\'')) p.remove_prefix(1);
    while (!p.empty() && (p.back() == L' ' || p.back() == L'"' || p.back() == L'\'')) p.remove_suffix(1);
    return wideEqualsIgnoreCaseAscii(p, L"mobile") ||
           wideEqualsIgnoreCaseAscii(p, L"phone") ||
           wideStartsWithIgnoreCaseAscii(p, L"mobile:") ||
           wideStartsWithIgnoreCaseAscii(p, L"phone:");
}

static std::wstring extractMobileRest(std::wstring_view p) {
    while (!p.empty() && (p.front() == L' ' || p.front() == L'"' || p.front() == L'\'')) p.remove_prefix(1);
    while (!p.empty() && (p.back() == L' ' || p.back() == L'"' || p.back() == L'\'')) p.remove_suffix(1);
    size_t colon = p.find(L':');
    if (colon == std::wstring_view::npos) return L"0";
    std::wstring_view rest = p.substr(colon + 1);
    return rest.empty() ? L"0" : std::wstring(rest);
}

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
           s == "categories" || s == "analyze" || s == "report" ||
           s == "audit" || s == "dump" || s == "scan";
}

static void printBannerHelp() {
    std::cout <<
R"(================================================================================
 AllocSight v1.2.1 - High-Concurrency Disk Allocation & AI Space Cleanup CLI
 License: MIT (Zero-Dependency Native Win32 C++17 Implementation)
================================================================================

USAGE:
  allocsight drives                         List logical volumes (& mobile devices with --unlocaldisk)
  allocsight tree       <path> [options]    Hierarchical cluster-allocation tree
  allocsight top        <path> [options]    Top-N largest files & directories
  allocsight categories <path> [options]    Breakdown by AI/dev categories & exts
  allocsight analyze    <path> [options]    Full untruncated cleanup, OS-managed & unclassified diagnostic
  allocsight audit      <path> [options]    Single-pass full AI briefing (tree+cats+heavy+analyze+aiGuidance)
  allocsight dump       <path> [options]    Stream 100% of every file & dir as NDJSON/JSONL (zero truncation)
  allocsight report     <path> [options]    Generate clickable Markdown report

DUAL ENTRY MODES (PC & MOBILE):
  PC Mode 1 (Non-Admin)  : --non-admin        Native Win32 NT relative-handle engine (zero UAC)
  PC Mode 2 (Admin/MFT)  : --admin | --mft    Auto-requests UAC elevation -> Raw NTFS $MFT DMA
                           (add --no-elevate to fail without prompting UAC in headless CI)
  Mobile Mode 1 (ADB)    : "adb:0"  | --adb   Deep Android storage (diskstats + on-device /sdcard)
  Mobile Mode 2 (No-ADB) : "mtp:0" / "wpd:0" | --no-adb   Bulk WPD/MTP scanner (zero USB debugging)
  Unified Mobile Target  : "mobile:0" --unlocaldisk [--adb | --no-adb] (auto-picks ADB else MTP)
  Unified Flag           : --mode <auto|non-admin|admin|mft|adb|no-adb|mtp>

OPTIONS:
  -f, --filter "<expr>"    Filter expression (e.g. "*.whl;>100mb;dir:node_modules")
  -d, --depth <N>          Max directory tree depth to display (default: 2 PC / 4 mobile, -1=unlimited)
      --scan-depth <N>     Limit directory traversal depth during scan (default: unlimited)
  -n, --top <N>            Limit items per level/list (default: 0 = unlimited for AI; 100 for plain 'top')
  -m, --min-size <size>    Minimum allocated size to display (e.g. 50mb, 1gb)
  -t, --threads <N>        Worker threads for parallel Win32/MFT scan (default: auto)
  -o, --output <file>      Write output (e.g. Markdown report or JSON) to file
      --files              Include only regular files in top/tree
      --folders            Include only directories in top/tree
      --ads                Inspect NTFS Alternate Data Streams (FindFirstStreamW / MFT $DATA)
      --hardlinks          Deduplicate NTFS hard links (0-CreateFileW FileId / MFT links)
      --logical            Rank/display by logical size instead of cluster size
      --no-cache           Bypass 180s ADB/MTP snapshot cache and force live device rescan
      --direct-io          Use FILE_FLAG_NO_BUFFERING for Admin $MFT reads (avoids OS page cache pollution)
      --unlocaldisk        Enable scanning portable devices (ADB Mode or No-ADB MTP Mode)
  -j, --json               Emit structured JSON (with telemetry & file:/// URIs) for AI agents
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
    std::wstring uacOutFile, uacErrFile, uacCwd;
    bool isUacChild = false;
    bool uacForceTty = false;

    // Strip internal UAC relay arguments first and restore caller CWD + stdout/stderr capture
    for (int i = 1; i < argc; ++i) {
        std::wstring w(argv[i]);
        if (w == L"--internal-uac-out" && i + 1 < argc) {
            uacOutFile = argv[++i];
            isUacChild = true;
        } else if (w == L"--internal-uac-err" && i + 1 < argc) {
            uacErrFile = argv[++i];
            isUacChild = true;
        } else if (w == L"--internal-uac-cwd" && i + 1 < argc) {
            uacCwd = argv[++i];
            isUacChild = true;
        } else if (w == L"--internal-uac-tty") {
            uacForceTty = true;
            isUacChild = true;
        } else {
            args.push_back(std::move(w));
        }
    }

    if (isUacChild) {
        if (!uacCwd.empty()) {
            SetCurrentDirectoryW(uacCwd.c_str());
        }
        if (!uacOutFile.empty()) {
            FILE* f = nullptr;
            _wfreopen_s(&f, uacOutFile.c_str(), L"wb", stdout);
        }
        if (!uacErrFile.empty()) {
            bool isPipe = (uacErrFile.rfind(L"\\\\.\\pipe\\", 0) == 0);
            HANDLE hErr = CreateFileW(
                uacErrFile.c_str(),
                GENERIC_WRITE,
                isPipe ? 0 : (FILE_SHARE_READ | FILE_SHARE_WRITE),
                nullptr,
                isPipe ? OPEN_EXISTING : CREATE_ALWAYS,
                FILE_ATTRIBUTE_NORMAL,
                nullptr
            );
            if (hErr != INVALID_HANDLE_VALUE) {
                int fd = _open_osfhandle(reinterpret_cast<intptr_t>(hErr), _O_WRONLY | _O_BINARY);
                if (fd != -1) {
                    _dup2(fd, _fileno(stderr));
                    _close(fd);
                    SetStdHandle(STD_ERROR_HANDLE, reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(stderr))));
                    std::setvbuf(stderr, nullptr, _IONBF, 0);
                } else {
                    CloseHandle(hErr);
                }
            } else {
                FILE* f = nullptr;
                _wfreopen_s(&f, uacErrFile.c_str(), L"wb", stderr);
            }
        }
    }

    if (args.empty()) {
        printBannerHelp();
        return 0;
    }

    ScanConfig scanCfg{};
    scanCfg.forceInteractiveProgress = uacForceTty;
    RenderOptions renderOpts{};
    std::string filterExpr;
    std::wstring outputPath;
    std::vector<std::wstring> positional;
    bool unlocalDisk = false;
    bool endOfFlags = false;
    bool allowUacElevate = true;
    bool depthExplicitlySet = false;
    bool topLimitExplicitlySet = false;
    bool minBytesExplicitlySet = false;
    PcEntryMode pcMode = PcEntryMode::Auto;
    MobileEntryMode mobileMode = MobileEntryMode::Auto;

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
            a == "-o" || a == "--output" || a == "--mode") {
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
            std::cout << "{\"name\": \"AllocSight\", \"version\": \"1.2.1\", \"license\": \"MIT\", \"isAdmin\": "
                      << (isProcessElevated() ? "true" : "false") << "}\n";
        } else {
            std::cout << "AllocSight v1.2.1 (MIT License)\n";
        }
        return 0;
    }

    auto emitCliError = [&](const std::string& msg, std::ostream* out = nullptr, bool requiresAdmin = false) {
        if (renderOpts.jsonOutput) {
            std::ostream& target = out ? *out : std::cout;
            target << "{\"error\": \"" << escapeJson(msg) << "\"";
            if (requiresAdmin) target << ", \"requiresAdmin\": true";
            target << "}\n";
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
                std::cout << "{\"name\": \"AllocSight\", \"version\": \"1.2.1\", \"license\": \"MIT\", \"isAdmin\": "
                          << (isProcessElevated() ? "true" : "false") << "}\n";
            } else {
                std::cout << "AllocSight v1.2.1 (MIT License)\n";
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
            depthExplicitlySet = true;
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
            topLimitExplicitlySet = true;
        } else if (!endOfFlags && (a == "-m" || a == "--min-size")) {
            if (!requireValue(idx, a)) return 1;
            int64_t bytes = 0;
            if (!parseSizeOption(wideToUtf8(args[idx]), bytes)) {
                emitCliError("Invalid size for '" + a + "': " + wideToUtf8(args[idx]));
                return 1;
            }
            renderOpts.minBytes = bytes;
            minBytesExplicitlySet = true;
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
        } else if (!endOfFlags && a == "--mode") {
            if (!requireValue(idx, a)) return 1;
            std::string mv = asciiLower(trimWhitespace(wideToUtf8(args[idx])));
            if (mv == "auto") {
                pcMode = PcEntryMode::Auto;
                mobileMode = MobileEntryMode::Auto;
            } else if (mv == "non-admin" || mv == "nonadmin" || mv == "standard" || mv == "win32") {
                pcMode = PcEntryMode::NonAdmin;
            } else if (mv == "admin") {
                pcMode = PcEntryMode::Admin;
            } else if (mv == "mft") {
                pcMode = PcEntryMode::Mft;
            } else if (mv == "adb") {
                mobileMode = MobileEntryMode::Adb;
                unlocalDisk = true;
            } else if (mv == "no-adb" || mv == "noadb" || mv == "mtp" || mv == "wpd") {
                mobileMode = MobileEntryMode::NoAdbMtp;
                unlocalDisk = true;
            } else {
                emitCliError("Invalid --mode value '" + mv + "' (expected: auto, non-admin, admin, mft, adb, no-adb, mtp).");
                return 1;
            }
        } else if (!endOfFlags && (a == "--non-admin" || a == "--standard")) {
            pcMode = PcEntryMode::NonAdmin;
        } else if (!endOfFlags && a == "--admin") {
            pcMode = PcEntryMode::Admin;
        } else if (!endOfFlags && a == "--mft") {
            pcMode = PcEntryMode::Mft;
        } else if (!endOfFlags && a == "--no-elevate") {
            allowUacElevate = false;
        } else if (!endOfFlags && a == "--adb") {
            mobileMode = MobileEntryMode::Adb;
            unlocalDisk = true;
        } else if (!endOfFlags && (a == "--no-adb" || a == "--mtp" || a == "--wpd")) {
            mobileMode = MobileEntryMode::NoAdbMtp;
            unlocalDisk = true;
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
        } else if (!endOfFlags && a == "--no-cache") {
            scanCfg.noCache = true;
        } else if (!endOfFlags && (a == "--direct-io" || a == "--no-buffer")) {
            scanCfg.directIoMft = true;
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
    auto openOutputIfRequested = [&]() -> bool {
        if (!outputPath.empty() && !fileOut.is_open()) {
            fileOut.open(outputPath.c_str(), std::ios::out | std::ios::binary | std::ios::trunc);
            if (!fileOut) {
                emitCliError("Cannot open output file: " + wideToUtf8(outputPath));
                return false;
            }
            outStream = &fileOut;
        }
        return true;
    };

    if (cmd == "drives") {
        if (!openOutputIfRequested()) return 1;
        ReportEngine::renderDrives(renderOpts.jsonOutput, *outStream, unlocalDisk);
        return 0;
    }

    if (positional.empty()) {
        if (unlocalDisk) {
            // If user explicitly passed --adb or --no-adb/--mtp without a target, default directly to device 0!
            if (mobileMode == MobileEntryMode::Adb) {
                positional.push_back(L"adb:0");
            } else if (mobileMode == MobileEntryMode::NoAdbMtp) {
                positional.push_back(L"wpd:0");
            } else {
                if (renderOpts.jsonOutput) {
                    ReportEngine::renderDrives(true, *outStream, true);
                    return 0;
                }
                std::vector<WpdDeviceInfo> wpdDevices;
                std::vector<AdbDeviceInfo> adbDevices;
                std::thread tWpd([&]() { wpdDevices = WpdManager::enumerateDevices(false); });
                std::thread tAdb([&]() { adbDevices = AdbManager::enumerateDevices(false); });
                tWpd.join();
                tAdb.join();
                if (wpdDevices.empty() && adbDevices.empty()) {
                    std::cerr << "[ERROR] No portable (WPD/MTP) or Android (ADB) devices detected.\n"
                              << "Please connect your mobile device via USB and ensure it is set to 'File Transfer / MTP' mode or USB Debugging.\n"
                              << "Run 'allocsight drives --unlocaldisk' to check status.\n";
                    return 1;
                }
                std::cerr << "[INFO] Detected Mobile Devices (Dual Entry Modes):\n";
                for (const auto& ad : adbDevices) {
                    std::cerr << "  [ADB Mode]    \"adb:" << ad.index << "\" - " << (ad.model.empty() ? ad.serial : ad.model)
                              << " (Serial: " << ad.serial << ", State: " << ad.state << ")\n";
                }
                for (const auto& wd : wpdDevices) {
                    std::cerr << "  [No-ADB MTP]  \"mtp:" << wd.index << "\" (or \"wpd:" << wd.index << "\") - "
                              << wideToUtf8(wd.friendlyName) << "\n";
                }
                std::cerr << "\nTo scan, pick an entry mode:\n";
                if (!adbDevices.empty()) {
                    std::cerr << "  allocsight " << cmd << " \"adb:0\" --unlocaldisk        (ADB Mode: Deep App Data + /sdcard)\n";
                    std::cerr << "  allocsight analyze \"adb:0\" --unlocaldisk     (ADB Smart Cleanup Diagnostic)\n";
                }
                if (!wpdDevices.empty()) {
                    std::cerr << "  allocsight " << cmd << " \"mtp:0\" --unlocaldisk        (No-ADB Mode: Bulk WPD/MTP Storage)\n";
                }
                std::cerr << "  allocsight " << cmd << " \"mobile:0\" --unlocaldisk     (Auto: ADB if online, else No-ADB MTP)\n";
                return 0;
            }
        } else {
            if (renderOpts.jsonOutput) {
                emitCliError("Missing target directory or volume path.", outStream);
            } else {
                std::cerr << "[ERROR] Missing target directory or volume path.\n";
                printBannerHelp();
            }
            return 1;
        }
    }

    // Resolve unified mobile target ("mobile:0" / "phone:0") -> ADB Mode or No-ADB MTP Mode
    std::wstring scanTarget = positional[0];
    bool isUnifiedMobile = isUnifiedMobileTarget(scanTarget);
    if (isUnifiedMobile) {
        if (!unlocalDisk) {
            emitCliError("Mobile device target '" + wideToUtf8(scanTarget) + "' requires '--unlocaldisk' (or '--adb' / '--no-adb').", outStream);
            return 1;
        }
        std::wstring rest = extractMobileRest(scanTarget);
        if (mobileMode == MobileEntryMode::Adb) {
            scanTarget = L"adb:" + rest;
        } else if (mobileMode == MobileEntryMode::NoAdbMtp) {
            scanTarget = L"mtp:" + rest;
        } else {
            // Auto-select: prefer online ADB device for deep & fast scan; fallback seamlessly to No-ADB WPD/MTP
            auto adbDevs = AdbManager::enumerateDevices(/*fetchDiskStats=*/false);
            bool hasOnlineAdb = false;
            for (const auto& d : adbDevs) {
                if (d.state == "device") { hasOnlineAdb = true; break; }
            }
            if (hasOnlineAdb) {
                scanTarget = L"adb:" + rest;
            } else {
                auto wpdDevs = WpdManager::enumerateDevices(/*probeStorages=*/false);
                if (!wpdDevs.empty()) {
                    scanTarget = L"mtp:" + rest;
                } else if (!adbDevs.empty()) {
                    // Fallback to offline/unauthorized ADB to show snapshot or unlock guide
                    scanTarget = L"adb:" + rest;
                } else {
                    emitCliError("No mobile devices detected via ADB or No-ADB (WPD/MTP). Connect a phone via USB.", outStream);
                    return 1;
                }
            }
        }
    }

    bool isAdb = isAdbTarget(scanTarget);
    bool isWpd = !isAdb && isWpdTarget(scanTarget, unlocalDisk);

    // Validate explicit mobile mode flags against explicit target prefix
    if (isAdb && mobileMode == MobileEntryMode::NoAdbMtp) {
        emitCliError("Conflicting options: '--no-adb'/'--mtp' cannot be combined with explicit 'adb:' target.", outStream);
        return 1;
    }
    if (isWpd && mobileMode == MobileEntryMode::Adb) {
        emitCliError("Conflicting options: '--adb' cannot be combined with explicit 'wpd:'/'mtp:' target.", outStream);
        return 1;
    }
    if ((isWpd || isAdb) && !unlocalDisk) {
        emitCliError("Portable / Android device target '" + wideToUtf8(scanTarget) + "' requires '--unlocaldisk' (or '--adb' / '--no-adb').", outStream);
        return 1;
    }

    if (renderOpts.jsonOutput) {
        scanCfg.quietMode = true;
    }
    // Default to ZERO truncation (topLimit = 0) across AI-facing commands (analyze, audit, dump, categories,
    // report, tree, and top with -m). Only plain `top` without -n or -m defaults to 100 so raw terminal output stays readable.
    if (!topLimitExplicitlySet && cmd == "top" && !minBytesExplicitlySet) {
        renderOpts.topLimit = 100;
    }

    // Mobile trees include virtual buckets (Android -> [Public User Storage] -> Android -> data -> <pkg>),
    // so raise default display depth from 2 -> 4 unless the user explicitly passed -d/--depth.
    // Single-pass `audit` also defaults to depth 3 on PC / 4 on Mobile for comprehensive AI visibility.
    if (!depthExplicitlySet) {
        if ((cmd == "tree" || cmd == "audit") && (isAdb || isWpd)) {
            renderOpts.maxDepth = 4;
        } else if (cmd == "audit") {
            renderOpts.maxDepth = 3;
        }
    }
    // Skip expensive per-object modified timestamp queries on MTP when the command & filter don't use dates
    scanCfg.needModifiedTime = (cmd == "top" || cmd == "analyze" || cmd == "report" || cmd == "audit" || cmd == "dump" || !filterExpr.empty());

    const bool elevated = isProcessElevated();
    if (!isAdb && !isWpd && (pcMode == PcEntryMode::Admin || pcMode == PcEntryMode::Mft) && !elevated) {
        if (allowUacElevate && !isUacChild) {
            return runSelfElevatedWithUac(args, renderOpts.jsonOutput, scanCfg.quietMode, &std::cout);
        }
        if (!openOutputIfRequested()) return 1;
        emitCliError(
            "Administrator privileges are required for '--admin' / '--mft' NTFS MFT mode. "
            "Approve the UAC prompt (omit '--no-elevate'), run from an elevated Administrator terminal, or use '--non-admin'.",
            outStream,
            /*requiresAdmin=*/true);
        return 1;
    }

    if (!openOutputIfRequested()) return 1;

    auto tStart = std::chrono::steady_clock::now();
    ScanTelemetry telemetry{};
    VolumeMetrics volInfo{};
    FsNodePtr root;
    std::string activeScanMode = "win32-nt";

    if (isAdb) {
        activeScanMode = "adb";
        root = AdbScanner::scan(scanTarget, scanCfg, telemetry, &volInfo);
    } else if (isWpd) {
        activeScanMode = "wpd-mtp";
        root = WpdScanner::scan(scanTarget, scanCfg, telemetry, &volInfo);
    } else {
        // PC Dual-Entry Dispatch:
        //   - NonAdmin (--non-admin): always Win32 NT relative-handle engine ("win32-nt")
        //   - Mft (--mft): always NTFS Raw $MFT direct engine ("ntfs-mft")
        //   - Admin (--admin): NTFS Raw $MFT on local NTFS volume roots/paths, fallback to elevated Win32 NT ("win32-nt-admin")
        //   - Auto: Elevated + local NTFS volume root -> "ntfs-mft" (fallback "win32-nt-admin");
        //           Elevated + subdir/non-NTFS -> "win32-nt-admin";
        //           Standard user -> "win32-nt"
        bool tryMft = false;
        if (pcMode == PcEntryMode::Mft) {
            tryMft = true;
        } else if ((pcMode == PcEntryMode::Admin || pcMode == PcEntryMode::Auto) && elevated) {
            std::wstring probeNorm = ParallelScanner::normalizePath(scanTarget);
            VolumeMetrics probeVol(probeNorm);
            tryMft = (probeVol.isVolumeRoot && asciiLower(probeVol.fileSystemName) == "ntfs");
        }

        if (tryMft) {
            std::string mftFailReason;
            root = MftScanner::scan(scanTarget, scanCfg, telemetry, &volInfo, &mftFailReason);
            if (root) {
                activeScanMode = "ntfs-mft";
            } else if (pcMode == PcEntryMode::Mft) {
                emitCliError("NTFS MFT scan failed: " + (mftFailReason.empty() ? "unknown error" : mftFailReason), outStream);
                return 1;
            } else {
                // Graceful fallback to elevated Win32 NT engine if raw MFT was unavailable on this volume
                if (!renderOpts.jsonOutput && !scanCfg.quietMode && !mftFailReason.empty()) {
                    std::cerr << "[AllocSight] MFT direct read unavailable (" << mftFailReason
                              << "); falling back to elevated Win32 NT scanner.\n";
                }
                telemetry.filesCount.store(0);
                telemetry.dirsCount.store(0);
                telemetry.accessErrors.store(0);
                root = ParallelScanner::scan(scanTarget, scanCfg, telemetry, &volInfo);
                activeScanMode = "win32-nt-admin";
            }
        } else {
            root = ParallelScanner::scan(scanTarget, scanCfg, telemetry, &volInfo);
            activeScanMode = (elevated && pcMode != PcEntryMode::NonAdmin) ? "win32-nt-admin" : "win32-nt";
        }
    }

    auto tEnd = std::chrono::steady_clock::now();
    double secs = std::chrono::duration<double>(tEnd - tStart).count();

    if (!root) {
        emitCliError("Target scan failed or produced an empty/inaccessible tree.", outStream);
        return 1;
    }

    ScanSummary summary{};
    summary.scanMode            = activeScanMode;
    summary.isAdmin             = elevated;
    summary.elapsedMs           = secs * 1000.0;
    summary.filesCount          = telemetry.filesCount.load(std::memory_order_relaxed);
    summary.dirsCount           = telemetry.dirsCount.load(std::memory_order_relaxed);
    summary.altStreamsCount     = telemetry.altStreamsCount.load(std::memory_order_relaxed);
    summary.hardLinksDeduped    = telemetry.hardLinksCount.load(std::memory_order_relaxed);
    summary.hardLinksBytesSaved = telemetry.hardLinksBytesSaved.load(std::memory_order_relaxed);
    summary.accessErrors        = telemetry.accessErrors.load(std::memory_order_relaxed);
    summary.threadsUsed         = telemetry.threadsUsed;
    summary.backupPrivilege          = telemetry.backupPrivilegeEnabled;
    summary.wasCancelled             = telemetry.wasCancelled.load(std::memory_order_relaxed);
    summary.diskstatsCacheAgeSec     = telemetry.diskstatsCacheAgeSec;
    summary.diskstatsStale           = telemetry.diskstatsStale;
    summary.diskstatsExceedsLiveDf   = telemetry.diskstatsExceedsLiveDf;
    summary.diskstatsOverflowBytes   = telemetry.diskstatsOverflowBytes;
    summary.crossPartitionDedupBytes = telemetry.crossPartitionDedupBytes;
    summary.fromSnapshotCache        = telemetry.fromSnapshotCache;
    summary.snapshotCacheAgeSec      = telemetry.snapshotCacheAgeSec;
    summary.reparsePointsSkipped          = telemetry.reparsePointsSkipped.load(std::memory_order_relaxed);
    summary.cloudPlaceholdersCount        = telemetry.cloudPlaceholdersCount.load(std::memory_order_relaxed);
    summary.cloudPlaceholdersLogicalBytes = telemetry.cloudPlaceholdersLogicalBytes.load(std::memory_order_relaxed);
    summary.ntfsMetadataBytes             = telemetry.ntfsMetadataBytes;
    {
        std::lock_guard<std::mutex> lk(telemetry.sampleMtx);
        summary.inaccessiblePaths = telemetry.inaccessiblePaths;
        summary.reparsePoints     = telemetry.reparsePoints;
    }

    if (!renderOpts.jsonOutput && !scanCfg.quietMode) {
        if (isAdb) {
            std::cerr << "[AllocSight scanned Android (Mode=adb"
                      << (summary.fromSnapshotCache ? ", cached" : "") << ") in "
                      << std::fixed << std::setprecision(2) << secs << "s | "
                      << summary.dirsCount << " dirs/apps, "
                      << summary.filesCount << " storage items | "
                      << "Data=" << humanBytes(telemetry.logicalTotal.load());
            if (summary.crossPartitionDedupBytes > 0) {
                std::cerr << " | Dedup=" << humanBytes(summary.crossPartitionDedupBytes);
            }
            std::cerr << "]\n";
            std::string dsWarn = ReportEngine::buildDiskstatsStaleWarning(&summary);
            if (!dsWarn.empty()) {
                std::cerr << "[WARNING] " << dsWarn << "\n";
            }
        } else if (isWpd) {
            std::cerr << "[AllocSight scanned portable device (Mode=wpd-mtp, No-ADB"
                      << (summary.fromSnapshotCache ? ", cached" : "") << ") in "
                      << std::fixed << std::setprecision(2) << secs << "s | "
                      << summary.dirsCount << " dirs, "
                      << summary.filesCount << " files | "
                      << "Data=" << humanBytes(telemetry.logicalTotal.load()) << "]\n";
        } else {
            std::cerr << "[AllocSight scanned (Mode=" << summary.scanMode << ") in " << std::fixed << std::setprecision(2) << secs << "s | "
                      << summary.dirsCount << " dirs, "
                      << summary.filesCount << " files";
            if (summary.hardLinksDeduped > 0) {
                std::cerr << ", " << summary.hardLinksDeduped << " hardlinks deduped ("
                          << humanBytes(summary.hardLinksBytesSaved) << " saved)";
            }
            std::cerr << " | Threads=" << summary.threadsUsed << ", "
                      << "Cluster=" << volInfo.clusterBytes << "B, "
                      << "Admin=" << (summary.isAdmin ? "ON" : "OFF") << ", "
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
            root = qf->applyToTree(root.get(), summary.hardLinksDeduped > 0);
        }
    }

    if (!root) {
        if (renderOpts.jsonOutput) {
            *outStream << "{\n"
                       << "  \"root\": \"" << escapeJson(wideToUtf8(scanTarget)) << "\",\n"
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
    } else if (cmd == "audit") {
        if (!qf) qf = std::make_unique<QueryFilter>();
        ReportEngine::renderAudit(root.get(), *qf, renderOpts, volInfo, *outStream, &summary);
    } else if (cmd == "dump") {
        ReportEngine::renderDump(root.get(), renderOpts, volInfo, *outStream, &summary);
    } else if (cmd == "report") {
        ReportEngine::renderMarkdownReport(root.get(), renderOpts, *outStream, &summary);
        if (!outputPath.empty() && !scanCfg.quietMode) {
            std::cerr << "[Report written to " << wideToUtf8(outputPath) << "]\n";
        }
    } else {
        ReportEngine::renderTree(root.get(), renderOpts, *outStream, &summary);
    }

    return 0;
}
