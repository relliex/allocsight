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
#include <string>
#include <string_view>
#include <vector>
#include <memory>
#include <sstream>
#include <iostream>
#include <iomanip>
#include <algorithm>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <fstream>
#include <chrono>
#include <thread>
#include <mutex>
#include <atomic>
#include <ctime>
#include <io.h>

#include "alloc_types.hpp"
#include "alloc_scanner.hpp"

namespace allocsight {

struct AdbExecResult {
    int exitCode = -1;
    std::string output;
    bool success = false;
    bool cancelled = false;
};

struct AdbAppInfo {
    std::string packageName;
    std::string friendlyName;
    int64_t codeBytes     = 0;
    int64_t dataBytes     = 0;
    int64_t cacheBytes    = 0;
    int64_t origDataBytes = 0; // Combined data before cross-partition /sdcard/Android/data deduction

    int64_t totalBytes() const { return codeBytes + dataBytes + cacheBytes; }
};

struct AdbDiskStats {
    int64_t dataFreeBytes        = 0;
    int64_t dataTotalBytes       = 0;
    int64_t dfFreeBytes          = -1; // Live `df -k /data` Available bytes (used for apples-to-apples cache validation)
    int64_t appCodeBytes         = 0;
    int64_t appDataBytes         = 0;
    int64_t appCacheBytes        = 0;
    int64_t photosBytes          = 0;
    int64_t videosBytes          = 0;
    int64_t audioBytes           = 0;
    int64_t downloadsBytes       = 0;
    int64_t systemBytes          = 0;
    int64_t otherBytes           = 0;
    int64_t deviceEpochSec       = 0;
    int64_t cacheMtimeEpochSec   = 0;
    int64_t diskstatsCacheAgeSec = -1; // -1 = unknown; > 3600 = stale (> 1 hour)
    std::vector<AdbAppInfo> apps;
    std::unordered_set<std::string> installedPackages;
    std::unordered_set<std::string> userInstalledPackages; // Populated by `pm list packages -3` (uninstallable 3rd-party apps)
    bool hasUserPackageList      = false;
    bool isValid                 = false;
};

struct AdbDeviceInfo {
    uint32_t index = 0;
    std::string serial;
    std::string state; // "device", "offline", "unauthorized", etc.
    std::string model;
    std::string product;
    std::string transportId;
    AdbDiskStats diskStats;
    std::string rawDiskStats;
};

class AdbManager {
public:
    // Resolve and cache location of adb.exe (avoids repeated filesystem & PATH probes on every call)
    static std::wstring findAdbExecutable() {
        static std::mutex cacheMtx;
        static std::wstring cachedPath;
        {
            std::lock_guard<std::mutex> lk(cacheMtx);
            if (!cachedPath.empty() && GetFileAttributesW(cachedPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
                return cachedPath;
            }
        }

        std::wstring foundPath;
        // 1. Check relative to allocsight.exe binary location
        wchar_t exePath[MAX_PATH]{};
        if (GetModuleFileNameW(NULL, exePath, MAX_PATH) > 0) {
            std::wstring exeDir = exePath;
            size_t lastSlash = exeDir.find_last_of(L"\\/");
            if (lastSlash != std::wstring::npos) {
                exeDir = exeDir.substr(0, lastSlash);
                std::wstring candidate = exeDir + L"\\ADB\\platform-tools\\adb.exe";
                if (GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES) {
                    foundPath = candidate;
                } else {
                    candidate = exeDir + L"\\platform-tools\\adb.exe";
                    if (GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES) {
                        foundPath = candidate;
                    }
                }
            }
        }
        // 2. Check current working directory
        if (foundPath.empty()) {
            const std::wstring cwdCandidates[] = {
                L".\\ADB\\platform-tools\\adb.exe",
                L"ADB\\platform-tools\\adb.exe",
                L".\\platform-tools\\adb.exe",
                L"platform-tools\\adb.exe"
            };
            for (const auto& cand : cwdCandidates) {
                if (GetFileAttributesW(cand.c_str()) != INVALID_FILE_ATTRIBUTES) {
                    foundPath = cand;
                    break;
                }
            }
        }
        // 3. Check system PATH
        if (foundPath.empty()) {
            wchar_t searchBuf[MAX_PATH]{};
            DWORD found = SearchPathW(NULL, L"adb.exe", NULL, MAX_PATH, searchBuf, NULL);
            if (found > 0 && found < MAX_PATH) {
                foundPath = searchBuf;
            }
        }

        if (!foundPath.empty()) {
            std::lock_guard<std::mutex> lk(cacheMtx);
            cachedPath = foundPath;
        }
        return foundPath;
    }

    // Execute adb command via high-throughput Win32 pipes (256 KB pipe, 64 KB read chunk, adaptive wait, Ctrl+C safe)
    static AdbExecResult runAdb(const std::wstring& arguments, DWORD timeoutMs = 30000) {
        AdbExecResult result{};
        std::wstring adbExe = findAdbExecutable();
        if (adbExe.empty()) {
            result.exitCode = -2;
            result.output = "adb.exe not found in ADB/platform-tools or system PATH.";
            return result;
        }

        HANDLE hChildStdOutRead = NULL;
        HANDLE hChildStdOutWrite = NULL;
        SECURITY_ATTRIBUTES saAttr{};
        saAttr.nLength = sizeof(SECURITY_ATTRIBUTES);
        saAttr.bInheritHandle = TRUE;
        saAttr.lpSecurityDescriptor = NULL;

        if (!CreatePipe(&hChildStdOutRead, &hChildStdOutWrite, &saAttr, 256 * 1024)) {
            result.exitCode = -3;
            result.output = "Failed to create Win32 pipe for ADB.";
            return result;
        }
        SetHandleInformation(hChildStdOutRead, HANDLE_FLAG_INHERIT, 0);

        HANDLE hNulInput = CreateFileW(
            L"NUL",
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            &saAttr,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            NULL
        );

        STARTUPINFOEXW siEx{};
        siEx.StartupInfo.cb = sizeof(STARTUPINFOEXW);
        siEx.StartupInfo.hStdOutput = hChildStdOutWrite;
        siEx.StartupInfo.hStdError = hChildStdOutWrite;
        siEx.StartupInfo.hStdInput = (hNulInput != INVALID_HANDLE_VALUE) ? hNulInput : NULL;
        siEx.StartupInfo.dwFlags |= STARTF_USESTDHANDLES;

        // Restrict handle inheritance strictly to our pipe/NUL handles so spawned adb daemon never inherits unrelated handles
        SIZE_T attrSize = 0;
        InitializeProcThreadAttributeList(NULL, 1, 0, &attrSize);
        std::vector<BYTE> attrBuf(attrSize);
        LPPROC_THREAD_ATTRIBUTE_LIST attrList = attrSize > 0
            ? reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data())
            : NULL;
        bool hasAttrList = false;
        HANDLE inheritHandles[2] = { hChildStdOutWrite, hNulInput };
        DWORD inheritCount = (hNulInput != INVALID_HANDLE_VALUE) ? 2 : 1;
        if (attrList && InitializeProcThreadAttributeList(attrList, 1, 0, &attrSize)) {
            if (UpdateProcThreadAttribute(
                    attrList,
                    0,
                    PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                    inheritHandles,
                    inheritCount * sizeof(HANDLE),
                    NULL,
                    NULL)) {
                siEx.lpAttributeList = attrList;
                hasAttrList = true;
            } else {
                DeleteProcThreadAttributeList(attrList);
            }
        }

        PROCESS_INFORMATION pi{};
        std::wstring cmdLine = L"\"" + adbExe + L"\" " + arguments;
        std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
        cmdBuf.push_back(L'\0');

        DWORD creationFlags = CREATE_NO_WINDOW | (hasAttrList ? EXTENDED_STARTUPINFO_PRESENT : 0);
        BOOL success = CreateProcessW(
            NULL,
            cmdBuf.data(),
            NULL,
            NULL,
            TRUE,
            creationFlags,
            NULL,
            NULL,
            &siEx.StartupInfo,
            &pi
        );

        if (hasAttrList) {
            DeleteProcThreadAttributeList(attrList);
        }
        if (hNulInput != INVALID_HANDLE_VALUE) {
            CloseHandle(hNulInput);
        }

        if (!success) {
            CloseHandle(hChildStdOutRead);
            CloseHandle(hChildStdOutWrite);
            result.exitCode = static_cast<int>(GetLastError());
            result.output = "CreateProcessW failed for adb.exe.";
            return result;
        }

        // Parent must close the write handle so EOF detection works properly
        CloseHandle(hChildStdOutWrite);
        hChildStdOutWrite = NULL;

        std::vector<char> buffer(65536);
        result.output.reserve(65536);
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        bool timedOut = false;
        DWORD idleWaitMs = 1;

        while (true) {
            if (g_cancelRequested.load(std::memory_order_relaxed)) {
                result.cancelled = true;
                TerminateProcess(pi.hProcess, 1);
                WaitForSingleObject(pi.hProcess, 500);
                break;
            }

            DWORD avail = 0;
            if (PeekNamedPipe(hChildStdOutRead, NULL, 0, NULL, &avail, NULL) && avail > 0) {
                DWORD toRead = (std::min)(avail, static_cast<DWORD>(buffer.size()));
                DWORD bytesRead = 0;
                if (ReadFile(hChildStdOutRead, buffer.data(), toRead, &bytesRead, NULL) && bytesRead > 0) {
                    result.output.append(buffer.data(), bytesRead);
                    idleWaitMs = 1; // Keep hot while streaming
                    continue;
                }
            }

            DWORD waitRes = WaitForSingleObject(pi.hProcess, idleWaitMs);
            if (waitRes == WAIT_OBJECT_0) {
                // Process exited: drain remaining buffered bytes then exit even if background adb server kept handle open
                while (PeekNamedPipe(hChildStdOutRead, NULL, 0, NULL, &avail, NULL) && avail > 0) {
                    DWORD toRead = (std::min)(avail, static_cast<DWORD>(buffer.size()));
                    DWORD bytesRead = 0;
                    if (ReadFile(hChildStdOutRead, buffer.data(), toRead, &bytesRead, NULL) && bytesRead > 0) {
                        result.output.append(buffer.data(), bytesRead);
                    } else {
                        break;
                    }
                }
                break;
            }

            if (idleWaitMs < 10) {
                idleWaitMs = (std::min)(DWORD(10), idleWaitMs * 2);
            }

            if (std::chrono::steady_clock::now() >= deadline) {
                timedOut = true;
                TerminateProcess(pi.hProcess, 1);
                WaitForSingleObject(pi.hProcess, 1000);
                break;
            }
        }

        if (result.cancelled) {
            result.exitCode = -5;
            result.success = false;
        } else if (timedOut) {
            result.exitCode = -4;
            result.success = false;
        } else {
            DWORD exitCode = 0;
            GetExitCodeProcess(pi.hProcess, &exitCode);
            result.exitCode = static_cast<int>(exitCode);
            result.success = (result.exitCode == 0);
        }

        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        CloseHandle(hChildStdOutRead);

        return result;
    }

    static std::string sanitizeFileToken(std::string_view token) {
        std::string out;
        out.reserve(token.size());
        for (unsigned char c : token) {
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                (c >= '0' && c <= '9') || c == '-' || c == '_') {
                out.push_back(static_cast<char>(c));
            } else {
                out.push_back('_');
            }
        }
        return out.empty() ? "default" : out;
    }

    static std::wstring quoteSerialArg(const std::string& serial) {
        std::string clean;
        clean.reserve(serial.size());
        for (char c : serial) {
            if (c != '"' && c != '\r' && c != '\n') clean.push_back(c);
        }
        return L"-s \"" + utf8ToWide(clean) + L"\"";
    }

    // POSIX single-quote escaping for remote Android shell paths
    static std::string shellSingleQuote(std::string_view raw) {
        std::string out;
        out.reserve(raw.size() + 8);
        out.push_back('\'');
        for (char c : raw) {
            if (c == '\0' || c == '\r' || c == '\n') continue;
            if (c == '\'') {
                out.append("'\\''");
            } else {
                out.push_back(c);
            }
        }
        out.push_back('\'');
        return out;
    }

    static FILETIME unixEpochToFileTime(int64_t unixSecs) noexcept {
        if (unixSecs <= 0) return FILETIME{0, 0};
        uint64_t ticks = (static_cast<uint64_t>(unixSecs) + 11644473600ULL) * 10000000ULL;
        FILETIME ft{};
        ft.dwLowDateTime  = static_cast<DWORD>(ticks & 0xFFFFFFFFULL);
        ft.dwHighDateTime = static_cast<DWORD>(ticks >> 32);
        return ft;
    }

    // Friendly Chinese/English mapping for well-known Android packages
    static std::string resolveFriendlyName(const std::string& pkg) {
        static const std::unordered_map<std::string, std::string> kAppNames = {
            {"com.tencent.mm", "微信 (WeChat)"},
            {"com.tencent.mobileqq", "QQ"},
            {"com.ss.android.ugc.aweme", "抖音 (Douyin)"},
            {"com.zhiliaoapp.musically", "TikTok"},
            {"com.dragon.read", "番茄免费小说"},
            {"com.phoenix.read", "红果免费短剧"},
            {"tv.danmaku.bili", "哔哩哔哩 (Bilibili)"},
            {"com.taobao.taobao", "手机淘宝"},
            {"com.taobao.litetao", "淘特 (淘宝特价版)"},
            {"com.taobao.idlefish", "闲鱼 (Idle Fish)"},
            {"com.eg.android.AlipayGphone", "支付宝 (Alipay)"},
            {"com.sankuai.meituan", "美团 (Meituan)"},
            {"com.sankuai.meituan.takeoutnew", "美团外卖"},
            {"com.jingdong.app.mall", "京东 (JD.com)"},
            {"com.autonavi.minimap", "高德地图 (Amap)"},
            {"com.quark.browser", "夸克浏览器 (Quark)"},
            {"com.netease.cloudmusic", "网易云音乐"},
            {"com.tencent.qqmusic", "QQ音乐"},
            {"com.spotify.music", "Spotify"},
            {"bin.mt.plus.canary", "MT管理器 (Canary)"},
            {"bin.mt.plus", "MT管理器"},
            {"com.kuro.cloudgame", "鸣潮/库洛云游戏"},
            {"com.kurogame.kjq", "库街区 (Kuro Game)"},
            {"com.miHoYo.Yuanshen", "原神 (Genshin Impact)"},
            {"com.miHoYo.hkrpg", "崩坏：星穹铁道"},
            {"com.tencent.tmgp.sgame", "王者荣耀"},
            {"com.tencent.tmgp.pubgmhd", "和平精英"},
            {"com.ss.android.lark", "飞书 (Lark)"},
            {"com.alibaba.android.rimet", "钉钉 (DingTalk)"},
            {"com.tencent.wemeet.app", "腾讯会议 (VooV Meeting)"},
            {"com.zhihu.android", "知乎 (Zhihu)"},
            {"com.xunmeng.pinduoduo", "拼多多 (Pinduoduo)"},
            {"com.baidu.BaiduMap", "百度地图"},
            {"com.baidu.netdisk", "百度网盘"},
            {"com.alicloud.databox", "阿里云盘"},
            {"com.baidu.input_huawei", "百度输入法华为版"},
            {"com.sohu.inputmethod.sogou", "搜狗输入法"},
            {"com.huawei.photos", "华为相册 (Gallery)"},
            {"com.huawei.camera", "华为相机 (Camera)"},
            {"com.huawei.browser", "华为浏览器"},
            {"com.huawei.music", "华为音乐"},
            {"com.huawei.appmarket", "华为应用市场"},
            {"com.huawei.hidisk", "华为云空间"},
            {"com.huawei.wallet", "华为钱包"},
            {"com.huawei.health", "华为运动健康"},
            {"com.huawei.himovie", "华为视频"},
            {"com.huawei.hwread.dz", "华为阅读"},
            {"com.huawei.filemanager", "华为文件管理"},
            {"com.huawei.systemmanager", "华为手机管家"},
            {"com.huawei.desktop.explorer", "桌面抽屉/搜索"},
            {"com.huawei.desktop.systemui", "桌面系统UI"},
            {"com.huawei.android.launcher", "华为桌面启动器"},
            {"com.tencent.qqlive", "腾讯视频"},
            {"com.tencent.qqlivehuawei", "腾讯视频华为版"},
            {"com.youku.phone", "优酷视频"},
            {"com.qiyi.video", "爱奇艺"},
            {"com.smile.gifmaker", "快手 (Kuaishou)"},
            {"com.xingin.xhs", "小红书 (Xiaohongshu)"},
            {"com.valvesoftware.android.steam.community", "Steam Mobile"},
            {"com.valvesoftware.steamlink", "Steam Link"},
            {"com.openai.chatgpt", "ChatGPT"},
            {"com.deepseek.chat", "DeepSeek"},
            {"com.aliyun.tongyi", "通义千问 (Tongyi)"},
            {"com.github.android", "GitHub Mobile"},
            {"org.telegram.messenger", "Telegram"},
            {"com.whatsapp", "WhatsApp"},
            {"com.instagram.android", "Instagram"},
            {"com.discord", "Discord"},
            {"com.android.chrome", "Google Chrome"},
            {"moe.shizuku.privileged.api", "Shizuku API"},
            {"com.termux", "Termux 终端"},
            {"com.larus.nova", "豆包 (Doubao)"},
            {"com.iflytek.spark", "讯飞星火 (iFlytek Spark)"},
            {"com.iflytek.sparkdesk", "讯飞星火 (iFlytek Spark)"},
            {"com.ss.android.ugc.aweme.lite", "抖音极速版"},
            {"com.ss.android.ugc.live", "抖音火山版"},
            {"com.bytedance.live", "直播伴侣"},
            {"com.kuaishou.nebula", "快手极速版"},
            {"com.microsoft.office.outlook", "Microsoft Outlook"},
            {"cn.wps.moffice_eng", "WPS Office"},
            {"com.unionpay", "云闪付 (UnionPay)"},
            {"com.icbc", "中国工商银行"},
            {"cmb.pb", "招商银行"},
            {"com.cib.cibmb", "兴业银行"},
            {"com.cebbank.mobile.cemb", "光大银行"},
            {"com.android.bankabc", "中国农业银行"},
            {"com.MobileTicket", "铁路12306"},
            {"com.hpbr.bosszhipin", "BOSS直聘"},
            {"com.zhaopin.social", "智联招聘"},
            {"com.chaoxing.mobile", "学习通 (超星)"},
            {"com.fenbi.android.servant", "粉笔公考"},
            {"com.tplink.ipc", "TP-LINK 安防"},
            {"com.tplink.cloudrouter", "TP-LINK 路由器"},
            {"com.xiaomi.smarthome", "米家 (Mi Home)"},
            {"com.sgcc.wsgw.cn", "网上国网"},
            {"cn.gov.tax.its", "个人所得税 (国家税务总局)"},
            {"cn.gov.pbc.dcep", "数字人民币 (央行)"},
            {"com.hicorenational.antifraud", "国家反诈中心"},
            {"com.google.android.gms", "Google Play 服务"},
            {"com.android.vending", "Google Play 商店"},
            {"com.google.android.youtube", "YouTube"}
        };
        auto it = kAppNames.find(pkg);
        if (it != kAppNames.end()) return it->second;

        // Fallback: extract last segment of package name
        size_t dot = pkg.rfind('.');
        if (dot != std::string::npos && dot + 1 < pkg.size()) {
            return pkg.substr(dot + 1) + " (" + pkg + ")";
        }
        return pkg;
    }

    // Helper to parse string array from dumpsys diskstats line: ["pkg1","pkg2",...]
    static std::vector<std::string> parseStringArray(const std::string& line) {
        std::vector<std::string> res;
        size_t start = line.find('[');
        size_t end = line.rfind(']');
        if (start == std::string::npos || end == std::string::npos || start >= end) return res;
        size_t i = start + 1;
        while (i < end) {
            while (i < end && (line[i] == ' ' || line[i] == ',' || line[i] == '\t')) ++i;
            if (i >= end) break;
            if (line[i] == '"') {
                size_t j = i + 1;
                while (j < end && line[j] != '"') {
                    if (line[j] == '\\' && j + 1 < end) j += 2;
                    else ++j;
                }
                res.push_back(line.substr(i + 1, j - (i + 1)));
                i = (j < end) ? (j + 1) : end;
            } else {
                // Unquoted token or unexpected character: advance until delimiter so loop never stalls
                size_t j = i;
                while (j < end && line[j] != ',' && line[j] != ' ' && line[j] != '\t') ++j;
                if (j > i) res.push_back(line.substr(i, j - i));
                i = j + 1;
            }
        }
        return res;
    }

    // Helper to parse int64 array from dumpsys diskstats line: [123,456,...]
    static std::vector<int64_t> parseIntArray(const std::string& line) {
        std::vector<int64_t> res;
        size_t start = line.find('[');
        size_t end = line.rfind(']');
        if (start == std::string::npos || end == std::string::npos || start >= end) return res;
        size_t i = start + 1;
        while (i < end) {
            while (i < end && (line[i] == ' ' || line[i] == ',' || line[i] == '\t')) ++i;
            if (i >= end) break;
            size_t j = i;
            if (line[j] == '-') ++j;
            while (j < end && (line[j] >= '0' && line[j] <= '9')) ++j;
            if (j > i) {
                int64_t val = 0;
                if (parseInt64Safe(std::string_view(line).substr(i, j - i), val)) {
                    res.push_back(val > 0 ? val : 0);
                } else {
                    res.push_back(0);
                }
                i = j;
            } else {
                ++i;
            }
        }
        return res;
    }

    // Snapshot helpers scoped per device serial
    static std::wstring resolveSnapshotDir() {
        std::wstring adbExe = findAdbExecutable();
        if (!adbExe.empty()) {
            size_t slash = adbExe.find_last_of(L"\\/");
            if (slash != std::wstring::npos) {
                std::wstring dir = adbExe.substr(0, slash);
                size_t pSlash = dir.find_last_of(L"\\/");
                if (pSlash != std::wstring::npos) {
                    return dir.substr(0, pSlash);
                }
                return dir;
            }
        }
        return L"ADB";
    }

    static std::wstring getAdbSnapshotPath(const std::string& serial) {
        std::wstring dir = resolveSnapshotDir();
        std::wstring tag = utf8ToWide(sanitizeFileToken(serial));
        return dir + L"\\.adb_diskstats_" + tag + L".log";
    }

    static std::wstring getAdbSdcardSnapshotPath(const std::string& serial) {
        std::wstring dir = resolveSnapshotDir();
        std::wstring tag = utf8ToWide(sanitizeFileToken(serial));
        return dir + L"\\.adb_sdcard_" + tag + L".log";
    }

    static int64_t getSnapshotAgeSeconds(const std::wstring& path) {
        if (path.empty()) return -1;
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) return -1;
        if (fad.nFileSizeHigh == 0 && fad.nFileSizeLow == 0) return -1;
        uint64_t nowT = fileTimeToTicks(nowFileTime());
        uint64_t modT = fileTimeToTicks(fad.ftLastWriteTime);
        if (nowT < modT) return 0;
        return static_cast<int64_t>((nowT - modT) / 10000000ULL);
    }

    static std::string loadSnapshot(const std::wstring& path) {
        if (path.empty() || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return {};
        std::ifstream in(path.c_str(), std::ios::binary);
        if (!in) return {};
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }

    static void saveSnapshot(const std::wstring& path, const std::string& content) {
        if (path.empty() || content.empty()) return;
        std::ofstream out(path.c_str(), std::ios::binary | std::ios::trunc);
        if (out) {
            out.write(content.data(), static_cast<std::streamsize>(content.size()));
            out.flush();
        }
    }

    // Pure integer UTC civil date -> Unix epoch seconds (timezone-independent; avoids host-TZ std::mktime bias)
    static int64_t utcDateTimeToEpoch(int64_t y, int64_t mo, int64_t d, int64_t hh = 0, int64_t mm = 0, int64_t ss = 0) noexcept {
        if (y < 1970 || mo < 1 || mo > 12 || d < 1 || d > 31) return 0;
        if (hh < 0 || hh > 23 || mm < 0 || mm > 59 || ss < 0 || ss > 60) return 0;
        int64_t yr = y - (mo <= 2 ? 1 : 0);
        int64_t era = (yr >= 0 ? yr : yr - 399) / 400;
        int64_t yoe = yr - era * 400;                                      // [0, 399]
        int64_t doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;    // [0, 365]
        int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;               // [0, 146096]
        int64_t days = era * 146097 + doe - 719468;                        // Days since 1970-01-01
        if (days < 0) return 0;
        return days * 86400LL + hh * 3600LL + mm * 60LL + ss;
    }

    static int64_t parseIsoDateTimeFallback(const std::string& line, int64_t refEpochSec = 0) {
        std::string_view sv(line);

        // 1. ISO format: "YYYY-MM-DD HH:MM" or "YYYY-MM-DD HH:MM:SS" (from `TZ=UTC ls -l` / `--full-time`)
        for (size_t i = 0; i + 16 <= sv.size(); ++i) {
            if (sv[i + 4] == '-' && sv[i + 7] == '-' && (sv[i + 10] == ' ' || sv[i + 10] == 'T') && sv[i + 13] == ':') {
                int64_t y = 0, mo = 0, d = 0, hh = 0, mm = 0, ss = 0;
                if (parseInt64Safe(sv.substr(i, 4), y) && parseInt64Safe(sv.substr(i + 5, 2), mo) &&
                    parseInt64Safe(sv.substr(i + 8, 2), d) && parseInt64Safe(sv.substr(i + 11, 2), hh) &&
                    parseInt64Safe(sv.substr(i + 14, 2), mm) && y >= 2018 && mo >= 1 && mo <= 12 && d >= 1 && d <= 31) {
                    if (i + 19 <= sv.size() && sv[i + 16] == ':') {
                        parseInt64Safe(sv.substr(i + 17, 2), ss);
                    }
                    int64_t ep = utcDateTimeToEpoch(y, mo, d, hh, mm, ss);
                    if (ep > 1500000000LL) return ep;
                }
            }
        }

        // 2. Date-only ISO format: "YYYY-MM-DD" (old file > 6 months without HH:MM)
        for (size_t i = 0; i + 10 <= sv.size(); ++i) {
            if (sv[i + 4] == '-' && sv[i + 7] == '-') {
                int64_t y = 0, mo = 0, d = 0;
                if (parseInt64Safe(sv.substr(i, 4), y) && parseInt64Safe(sv.substr(i + 5, 2), mo) &&
                    parseInt64Safe(sv.substr(i + 8, 2), d) && y >= 2018 && mo >= 1 && mo <= 12 && d >= 1 && d <= 31) {
                    int64_t ep = utcDateTimeToEpoch(y, mo, d, 0, 0, 0);
                    if (ep > 1500000000LL) return ep;
                }
            }
        }

        // 3. Classic POSIX `ls -l` format: "Mon DD YYYY" or "Mon DD HH:MM"
        static const char* kMonths[12] = {"Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"};
        std::istringstream iss(line);
        std::vector<std::string> toks;
        std::string tok;
        while (iss >> tok) toks.push_back(tok);
        for (size_t i = 0; i + 2 < toks.size(); ++i) {
            int mo = 0;
            for (int m = 0; m < 12; ++m) {
                if (toks[i] == kMonths[m]) { mo = m + 1; break; }
            }
            if (mo == 0) continue;
            int64_t d = 0;
            if (!parseInt64Safe(toks[i + 1], d) || d < 1 || d > 31) continue;
            const std::string& third = toks[i + 2];
            if (third.size() == 4) {
                int64_t y = 0;
                if (parseInt64Safe(third, y) && y >= 2018 && y <= 2100) {
                    int64_t ep = utcDateTimeToEpoch(y, mo, d, 0, 0, 0);
                    if (ep > 1500000000LL) return ep;
                }
            } else if (third.size() == 5 && third[2] == ':') {
                int64_t hh = 0, mm = 0;
                if (parseInt64Safe(std::string_view(third).substr(0, 2), hh) &&
                    parseInt64Safe(std::string_view(third).substr(3, 2), mm)) {
                    int64_t ref = (refEpochSec > 1500000000LL) ? refEpochSec : static_cast<int64_t>(std::time(nullptr));
                    int64_t approxYear = 1970 + ref / 31556952LL;
                    int64_t ep = utcDateTimeToEpoch(approxYear, mo, d, hh, mm, 0);
                    if (ep > ref + 86400LL) {
                        ep = utcDateTimeToEpoch(approxYear - 1, mo, d, hh, mm, 0);
                    }
                    if (ep > 1500000000LL) return ep;
                }
            }
        }
        return 0;
    }

    // Parse live `df -k /data` Available (and optional Total) bytes
    static bool parseDfAvailableBytes(const std::string& dfText, int64_t& outAvailBytes, int64_t* outTotalBytes = nullptr) {
        std::istringstream iss(dfText);
        std::string line;
        int64_t foundAvail = -1;
        int64_t foundTotal = 0;
        while (std::getline(iss, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            if (line.empty() || line.rfind("Filesystem", 0) == 0) continue;
            std::istringstream dls(line);
            std::string fs, totS, usedS, availS, pctS, mountS;
            if (dls >> fs >> totS >> usedS >> availS >> pctS >> mountS) {
                int64_t tKb = 0, aKb = 0;
                if (parseInt64Safe(totS, tKb) && parseInt64Safe(availS, aKb) && tKb > 0 && aKb >= 0) {
                    if (mountS == "/data" || foundAvail < 0) {
                        foundTotal = tKb * 1024LL;
                        foundAvail = aKb * 1024LL;
                        if (mountS == "/data") break;
                    }
                }
            }
        }
        if (foundAvail >= 0) {
            outAvailBytes = foundAvail;
            if (outTotalBytes) *outTotalBytes = foundTotal;
            return true;
        }
        return false;
    }

    // Parse compound (df -k + cache timestamp + dumpsys diskstats + pm list packages + pm list packages -3) output safely
    static AdbDiskStats parseDiskStats(const std::string& text) {
        AdbDiskStats res;
        std::istringstream stream(text);
        std::string line;
        std::vector<std::string> pkgNames;
        std::vector<int64_t> appSizes;
        std::vector<int64_t> appDataSizes;
        std::vector<int64_t> cacheSizes;

        auto parseLeadingDigits = [](std::string_view sv, int64_t& out) -> bool {
            size_t b = 0;
            while (b < sv.size() && (sv[b] < '0' || sv[b] > '9')) ++b;
            if (b >= sv.size()) return false;
            size_t e = b;
            while (e < sv.size() && sv[e] >= '0' && sv[e] <= '9') ++e;
            return parseInt64Safe(sv.substr(b, e - b), out);
        };

        int64_t dfTotalBytes = 0;
        int64_t dfFreeBytes  = -1;
        enum class Section { Df, CacheTs, DiskStats, Packages, UserPackages };
        Section section = (text.find("__ALLOCSIGHT_DISKSTATS__") == std::string::npos &&
                           text.find("__ALLOCSIGHT_CACHE_TS__") == std::string::npos)
            ? Section::DiskStats : Section::Df;

        while (std::getline(stream, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            if (line.empty()) continue;

            if (line == "__ALLOCSIGHT_CACHE_TS__") {
                section = Section::CacheTs;
                continue;
            }
            if (line == "__ALLOCSIGHT_DISKSTATS__") {
                section = Section::DiskStats;
                continue;
            }
            if (line == "__ALLOCSIGHT_PACKAGES__") {
                section = Section::Packages;
                continue;
            }
            if (line == "__ALLOCSIGHT_USER_PACKAGES__") {
                section = Section::UserPackages;
                res.hasUserPackageList = true;
                continue;
            }

            if (section == Section::CacheTs) {
                int64_t ep = 0;
                if (parseInt64Safe(line, ep) && ep > 1500000000LL) {
                    if (res.deviceEpochSec == 0) {
                        res.deviceEpochSec = ep;
                    } else if (res.cacheMtimeEpochSec == 0) {
                        res.cacheMtimeEpochSec = ep;
                    }
                } else if (res.cacheMtimeEpochSec == 0) {
                    int64_t parsed = parseIsoDateTimeFallback(line, res.deviceEpochSec);
                    if (parsed > 1500000000LL) res.cacheMtimeEpochSec = parsed;
                }
                continue;
            }

            if (section == Section::Packages) {
                if (line.rfind("package:", 0) == 0) {
                    std::string pkg = trimWhitespace(line.substr(8));
                    if (!pkg.empty()) res.installedPackages.insert(std::move(pkg));
                }
                continue;
            }

            if (section == Section::UserPackages) {
                if (line.rfind("package:", 0) == 0) {
                    std::string pkg = trimWhitespace(line.substr(8));
                    if (!pkg.empty()) {
                        res.userInstalledPackages.insert(pkg);
                        res.installedPackages.insert(std::move(pkg));
                    }
                }
                continue;
            }

            if (section == Section::Df) {
                // Parse `df -k /data /storage/emulated/0` rows: <fs> <1K-blocks> <Used> <Available> <Use%> <Mounted on>
                if (line.rfind("Filesystem", 0) == 0) continue;
                std::istringstream dls(line);
                std::string fs, totS, usedS, availS, pctS, mountS;
                if (dls >> fs >> totS >> usedS >> availS >> pctS >> mountS) {
                    int64_t tKb = 0, aKb = 0;
                    if (parseInt64Safe(totS, tKb) && parseInt64Safe(availS, aKb) && tKb > 0 && aKb >= 0) {
                        if (mountS == "/data" || dfTotalBytes == 0) {
                            dfTotalBytes = tKb * 1024LL;
                            dfFreeBytes  = aKb * 1024LL;
                        }
                    }
                }
                continue;
            }

            if (line.rfind("Data-Free:", 0) == 0) {
                size_t slash = line.find('/');
                if (slash != std::string::npos) {
                    int64_t freeKb = 0, totalKb = 0;
                    if (parseLeadingDigits(std::string_view(line).substr(0, slash), freeKb)) {
                        res.dataFreeBytes = freeKb * 1024LL;
                    }
                    if (parseLeadingDigits(std::string_view(line).substr(slash + 1), totalKb)) {
                        res.dataTotalBytes = totalKb * 1024LL;
                    }
                }
            } else if (line.rfind("App Size:", 0) == 0) {
                parseInt64Safe(std::string_view(line).substr(9), res.appCodeBytes);
            } else if (line.rfind("App Data Size:", 0) == 0) {
                parseInt64Safe(std::string_view(line).substr(14), res.appDataBytes);
            } else if (line.rfind("App Cache Size:", 0) == 0) {
                parseInt64Safe(std::string_view(line).substr(15), res.appCacheBytes);
            } else if (line.rfind("Photos Size:", 0) == 0) {
                parseInt64Safe(std::string_view(line).substr(12), res.photosBytes);
            } else if (line.rfind("Videos Size:", 0) == 0) {
                parseInt64Safe(std::string_view(line).substr(12), res.videosBytes);
            } else if (line.rfind("Audio Size:", 0) == 0) {
                parseInt64Safe(std::string_view(line).substr(11), res.audioBytes);
            } else if (line.rfind("Downloads Size:", 0) == 0) {
                parseInt64Safe(std::string_view(line).substr(15), res.downloadsBytes);
            } else if (line.rfind("System Size:", 0) == 0) {
                parseInt64Safe(std::string_view(line).substr(12), res.systemBytes);
            } else if (line.rfind("Other Size:", 0) == 0) {
                parseInt64Safe(std::string_view(line).substr(11), res.otherBytes);
            } else if (line.rfind("Package Names:", 0) == 0) {
                pkgNames = parseStringArray(line);
            } else if (line.rfind("App Sizes:", 0) == 0) {
                appSizes = parseIntArray(line);
            } else if (line.rfind("App Data Sizes:", 0) == 0) {
                appDataSizes = parseIntArray(line);
            } else if (line.rfind("Cache Sizes:", 0) == 0) {
                cacheSizes = parseIntArray(line);
            }
        }

        if (dfFreeBytes >= 0) {
            res.dfFreeBytes = dfFreeBytes;
        }
        // Fallback to df -k if OEM dumpsys diskstats omitted Data-Free line
        if (res.dataTotalBytes <= 0 && dfTotalBytes > 0) {
            res.dataTotalBytes = dfTotalBytes;
            res.dataFreeBytes  = (dfFreeBytes >= 0) ? dfFreeBytes : 0;
        }

        // Compute diskstats_cache.json staleness age when device & cache timestamps were readable
        if (res.deviceEpochSec > 0 && res.cacheMtimeEpochSec > 0) {
            res.diskstatsCacheAgeSec = (res.deviceEpochSec >= res.cacheMtimeEpochSec)
                ? (res.deviceEpochSec - res.cacheMtimeEpochSec) : 0;
        }

        size_t count = pkgNames.size();
        res.apps.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            AdbAppInfo app;
            app.packageName = pkgNames[i];
            app.friendlyName = resolveFriendlyName(app.packageName);
            if (i < appSizes.size()) app.codeBytes = appSizes[i];
            if (i < appDataSizes.size()) {
                app.dataBytes = appDataSizes[i];
                app.origDataBytes = appDataSizes[i];
            }
            if (i < cacheSizes.size()) app.cacheBytes = cacheSizes[i];
            res.installedPackages.insert(app.packageName);
            res.apps.push_back(std::move(app));
        }

        if (res.dataTotalBytes > 0 || !res.apps.empty()) {
            res.isValid = true;
        }
        return res;
    }

    static std::wstring buildDiskStatsCommand(const std::wstring& serialArg) {
        return serialArg +
            L" shell \"df -k /data /storage/emulated/0 2>/dev/null; "
            L"echo __ALLOCSIGHT_CACHE_TS__; date +%s 2>/dev/null; "
            L"stat -c %Y /data/system/diskstats_cache.json 2>/dev/null || "
            L"toybox stat -c %Y /data/system/diskstats_cache.json 2>/dev/null || "
            L"TZ=UTC ls -l --full-time /data/system/diskstats_cache.json 2>/dev/null || "
            L"TZ=UTC ls -l /data/system/diskstats_cache.json 2>/dev/null; "
            L"echo __ALLOCSIGHT_DISKSTATS__; dumpsys diskstats 2>/dev/null; "
            L"echo __ALLOCSIGHT_PACKAGES__; pm list packages 2>/dev/null; "
            L"echo __ALLOCSIGHT_USER_PACKAGES__; pm list packages -3 2>/dev/null\"";
    }

    // Enumerate connected ADB devices; pass fetchDiskStats=false when caller will query only one target device
    static std::vector<AdbDeviceInfo> enumerateDevices(bool fetchDiskStats = true) {
        std::vector<AdbDeviceInfo> devices;
        auto res = runAdb(L"devices -l", 8000);
        if (!res.success && res.exitCode != 0) {
            return devices;
        }

        std::istringstream iss(res.output);
        std::string line;
        uint32_t idx = 0;
        while (std::getline(iss, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            if (line.empty() || line.rfind("List of devices attached", 0) == 0 || line.rfind("* daemon", 0) == 0) {
                continue;
            }

            std::istringstream lineStream(line);
            std::string serial, state;
            if (!(lineStream >> serial >> state)) continue;

            AdbDeviceInfo dev{};
            dev.index = idx++;
            dev.serial = serial;
            dev.state = state;

            std::string token;
            while (lineStream >> token) {
                if (token.rfind("model:", 0) == 0) dev.model = token.substr(6);
                else if (token.rfind("product:", 0) == 0) dev.product = token.substr(8);
                else if (token.rfind("transport_id:", 0) == 0) dev.transportId = token.substr(13);
            }
            devices.push_back(std::move(dev));
        }

        if (fetchDiskStats && !devices.empty()) {
            auto probeOne = [](AdbDeviceInfo& dev) {
                if (dev.state != "device") return;
                std::wstring serialArg = quoteSerialArg(dev.serial);
                if (dev.model.empty()) {
                    auto mRes = runAdb(serialArg + L" shell getprop ro.product.model", 3000);
                    if (mRes.success) {
                        dev.model = trimWhitespace(mRes.output);
                    }
                }
                auto dsRes = runAdb(buildDiskStatsCommand(serialArg), 12000);
                if (dsRes.success && !dsRes.output.empty()) {
                    dev.rawDiskStats = dsRes.output;
                    dev.diskStats = parseDiskStats(dsRes.output);
                }
            };

            size_t onlineCount = 0;
            for (const auto& d : devices) if (d.state == "device") ++onlineCount;
            if (onlineCount > 1) {
                std::vector<std::thread> threads;
                for (auto& d : devices) {
                    if (d.state == "device") {
                        threads.emplace_back([&d, &probeOne]() { probeOne(d); });
                    }
                }
                for (auto& t : threads) t.join();
            } else {
                for (auto& d : devices) probeOne(d);
            }
        }
        return devices;
    }

    // Render text table for 'allocsight drives --unlocaldisk'
    static void renderAdbDrivesText(std::ostream& out, const std::vector<AdbDeviceInfo>* preEnumerated = nullptr) {
        std::vector<AdbDeviceInfo> owned;
        const auto& devices = preEnumerated ? *preEnumerated : (owned = enumerateDevices(true));
        out << "\nAndroid Debug Bridge Devices (ADB - Deep Storage & Junk Cleaner):\n";
        out << "---------------------------------------------------------------------------------------------------------\n";
        out << "Device ID   Serial / Transport      Model / Name     State       Data Partition   Free Space    Status\n";
        out << "----------  ----------------------  ---------------  ----------  ---------------  ------------  ---------\n";

        if (devices.empty()) {
            out << "No ADB devices currently detected.\n";
            out << "Ensure USB Debugging is ON in Developer Options, or use MTP (wpd:) mode.\n";
            out << "---------------------------------------------------------------------------------------------------------\n";
            return;
        }

        for (const auto& dev : devices) {
            std::string devTag = "adb:" + std::to_string(dev.index);
            std::string serial = dev.serial;
            if (serial.size() > 22) serial = serial.substr(0, 19) + "...";
            std::string model = dev.model.empty() ? "(Android)" : dev.model;
            if (model.size() > 15) model = model.substr(0, 12) + "...";

            char line[256];
            if (dev.state == "device") {
                std::string totalStr = dev.diskStats.isValid && dev.diskStats.dataTotalBytes > 0
                    ? humanBytes(dev.diskStats.dataTotalBytes) : "N/A";
                std::string freeStr  = dev.diskStats.isValid && dev.diskStats.dataTotalBytes > 0
                    ? humanBytes(dev.diskStats.dataFreeBytes) : "N/A";
                std::snprintf(line, sizeof(line), "%-10s  %-22s  %-15s  %-10s  %15s  %12s  %s\n",
                    devTag.c_str(), serial.c_str(), model.c_str(), dev.state.c_str(),
                    totalStr.c_str(), freeStr.c_str(),
                    dev.diskStats.isValid ? "Online (Authorized)" : "Online (Stats N/A)");
            } else if (dev.state == "offline") {
                std::snprintf(line, sizeof(line), "%-10s  %-22s  %-15s  %-10s  %15s  %12s  %s\n",
                    devTag.c_str(), serial.c_str(), model.c_str(), dev.state.c_str(),
                    "N/A", "N/A", "Offline (Unlock Phone Screen)");
            } else if (dev.state == "unauthorized") {
                std::snprintf(line, sizeof(line), "%-10s  %-22s  %-15s  %-10s  %15s  %12s  %s\n",
                    devTag.c_str(), serial.c_str(), model.c_str(), dev.state.c_str(),
                    "N/A", "N/A", "Unauthorized (Confirm Popup)");
            } else {
                std::snprintf(line, sizeof(line), "%-10s  %-22s  %-15s  %-10s  %15s  %12s  %s\n",
                    devTag.c_str(), serial.c_str(), model.c_str(), dev.state.c_str(),
                    "N/A", "N/A", dev.state.c_str());
            }
            out << line;
        }

        out << "---------------------------------------------------------------------------------------------------------\n";
        out << "* Deep Tree Scan : allocsight tree \"adb:0\" --unlocaldisk\n";
        out << "* Subpath Scan   : allocsight tree \"adb:0/DCIM\" --unlocaldisk\n";
        out << "* Smart Cleaner  : allocsight analyze \"adb:0\" --unlocaldisk\n";
    }

    // Render JSON for AI agents and scripts
    static void renderAdbDrivesJson(std::ostream& out, const std::vector<AdbDeviceInfo>* preEnumerated = nullptr) {
        std::vector<AdbDeviceInfo> owned;
        const auto& devices = preEnumerated ? *preEnumerated : (owned = enumerateDevices(true));
        out << "  \"adbDevices\": [\n";
        for (size_t i = 0; i < devices.size(); ++i) {
            const auto& d = devices[i];
            out << "    {\"id\": \"adb:" << d.index << "\", \"serial\": \"" << escapeJson(d.serial)
                << "\", \"state\": \"" << escapeJson(d.state)
                << "\", \"model\": \"" << escapeJson(d.model)
                << "\", \"totalBytes\": " << (d.diskStats.isValid ? d.diskStats.dataTotalBytes : 0)
                << ", \"freeBytes\": " << (d.diskStats.isValid ? d.diskStats.dataFreeBytes : 0)
                << ", \"appCodeBytes\": " << (d.diskStats.isValid ? d.diskStats.appCodeBytes : 0)
                << ", \"appDataBytes\": " << (d.diskStats.isValid ? d.diskStats.appDataBytes : 0)
                << ", \"appCacheBytes\": " << (d.diskStats.isValid ? d.diskStats.appCacheBytes : 0)
                << "}" << (i + 1 < devices.size() ? "," : "") << "\n";
        }
        out << "  ]\n";
    }
};

// Check if a path specifies an ADB target (e.g., "adb:0", "adb:0/DCIM", "adb:<serial>", "adb:")
inline bool isAdbTarget(std::wstring_view p) {
    while (!p.empty() && (p.front() == L' ' || p.front() == L'"' || p.front() == L'\'')) {
        p.remove_prefix(1);
    }
    while (!p.empty() && (p.back() == L' ' || p.back() == L'"' || p.back() == L'\'')) {
        p.remove_suffix(1);
    }
    if (p.size() >= 4) {
        if ((p[0] == L'a' || p[0] == L'A') &&
            (p[1] == L'd' || p[1] == L'D') &&
            (p[2] == L'b' || p[2] == L'B') &&
            (p[3] == L':')) {
            return true;
        }
    }
    if (p == L"adb" || p == L"ADB") return true;
    return false;
}

class AdbScanner {
public:
    // Build a real hierarchical FsNode tree from batched on-device `find ... -exec stat -c '%s|%b|%Y|%n' {} +`
    // or fallback `du -ak` output. Returns number of regular files inserted.
    static uint64_t populateTreeFromSdcardListing(
        const std::string& listing,
        const std::string& stripPrefix,
        FsNode* mountNode,
        NodeArena& arena)
    {
        if (listing.empty() || !mountNode) return 0;

        enum class ListingMode { StatPipe, FindPrintf4, FindPrintf, DuFallback };
        ListingMode listMode = ListingMode::StatPipe;
        std::unordered_map<std::string, FsNode*> dirCache;
        dirCache.reserve(1024);
        dirCache.emplace("", mountNode);

        auto getOrCreateDir = [&](std::string_view relDirPath) -> FsNode* {
            if (relDirPath.empty()) return mountNode;
            std::string key(relDirPath);
            auto it = dirCache.find(key);
            if (it != dirCache.end()) return it->second;

            // Walk path segments from root to create missing intermediate directory nodes
            FsNode* cur = mountNode;
            std::string curKey;
            curKey.reserve(relDirPath.size());
            size_t pos = 0;
            while (pos < relDirPath.size()) {
                size_t nextSlash = relDirPath.find('/', pos);
                std::string_view seg = (nextSlash == std::string_view::npos)
                    ? relDirPath.substr(pos)
                    : relDirPath.substr(pos, nextSlash - pos);
                if (!seg.empty()) {
                    if (!curKey.empty()) curKey.push_back('/');
                    curKey.append(seg.data(), seg.size());
                    auto dit = dirCache.find(curKey);
                    if (dit != dirCache.end()) {
                        cur = dit->second;
                    } else {
                        std::wstring segW = utf8ToWide(seg);
                        wchar_t* pName = arena.copyWideString(segW.c_str(), segW.size());
                        FsNode* dNode = arena.create<FsNode>();
                        dNode->kind = EntryKind::Directory;
                        dNode->name = std::wstring_view(pName, segW.size());
                        cur->appendChild(dNode, arena);
                        dirCache.emplace(curKey, dNode);
                        cur = dNode;
                    }
                }
                if (nextSlash == std::string_view::npos) break;
                pos = nextSlash + 1;
            }
            return cur;
        };

        // Strip /storage/emulated/0 or /sdcard (plus optional subpath) cleanly
        std::string normStrip = stripPrefix;
        while (!normStrip.empty() && normStrip.back() == '/') normStrip.pop_back();

        auto extractRelativePath = [&](std::string_view fullPath) -> std::string_view {
            if (fullPath.size() >= 2 && fullPath[0] == '.' && fullPath[1] == '/') {
                fullPath.remove_prefix(2);
                while (!fullPath.empty() && fullPath.front() == '/') fullPath.remove_prefix(1);
                return fullPath;
            }
            if (fullPath == ".") return {};
            if (!normStrip.empty() && fullPath.size() > normStrip.size() &&
                fullPath.compare(0, normStrip.size(), normStrip) == 0 &&
                fullPath[normStrip.size()] == '/') {
                fullPath.remove_prefix(normStrip.size() + 1);
                while (!fullPath.empty() && fullPath.front() == '/') fullPath.remove_prefix(1);
                return fullPath;
            }
            static constexpr std::string_view kPrefixes[] = {
                "/storage/emulated/0/", "/sdcard/"
            };
            for (auto pfx : kPrefixes) {
                if (fullPath.size() > pfx.size() && fullPath.compare(0, pfx.size(), pfx) == 0) {
                    fullPath.remove_prefix(pfx.size());
                    while (!fullPath.empty() && fullPath.front() == '/') fullPath.remove_prefix(1);
                    return fullPath;
                }
            }
            while (!fullPath.empty() && fullPath.front() == '/') fullPath.remove_prefix(1);
            return fullPath;
        };

        auto isLeftoverCandidate = [](std::wstring_view fnW, int64_t allocBytes) -> bool {
            if (allocBytes < 1024LL * 1024) return false; // Avoid flooding analyze with tiny KB logs
            // Note: .apk installers are classified as [REVIEW] in ReportEngine (never blindly auto-deleted!)
            return wideEndsWithIgnoreCaseAscii(fnW, L".tmp") ||
                   wideEndsWithIgnoreCaseAscii(fnW, L".dmp") ||
                   wideEndsWithIgnoreCaseAscii(fnW, L".log") ||
                   wideContainsIgnoreCaseAscii(fnW, L".log.") ||
                   wideEndsWithIgnoreCaseAscii(fnW, L".xlog") ||
                   wideEndsWithIgnoreCaseAscii(fnW, L".xcrash") ||
                   wideEndsWithIgnoreCaseAscii(fnW, L".crdownload") ||
                   wideEndsWithIgnoreCaseAscii(fnW, L".part") ||
                   wideEndsWithIgnoreCaseAscii(fnW, L".bak");
        };

        uint64_t insertedFiles = 0;
        size_t pos = 0;
        const size_t totalLen = listing.size();
        while (pos < totalLen) {
            size_t nl = listing.find('\n', pos);
            size_t end = (nl == std::string::npos) ? totalLen : nl;
            size_t len = end - pos;
            while (len > 0 && (listing[pos + len - 1] == '\r' || listing[pos + len - 1] == ' ')) --len;
            std::string_view line(listing.data() + pos, len);
            pos = (nl == std::string::npos) ? totalLen : (nl + 1);

            if (line.empty()) continue;
            if (line == "__ALLOCSIGHT_PRINTF4__") {
                listMode = ListingMode::FindPrintf4;
                continue;
            }
            if (line == "__ALLOCSIGHT_PRINTF__") {
                listMode = ListingMode::FindPrintf;
                continue;
            }
            if (line == "__ALLOCSIGHT_STATPIPE__") {
                listMode = ListingMode::StatPipe;
                continue;
            }
            if (line == "__ALLOCSIGHT_DU_FALLBACK__") {
                listMode = ListingMode::DuFallback;
                continue;
            }
            if (line.rfind("__ALLOCSIGHT_EXT_BEGIN__:", 0) == 0) {
                break; // End of this section when called on primary prefix directly
            }
            if (line.rfind("* daemon", 0) == 0 || line.rfind("List of", 0) == 0) continue;

            int64_t logicalSz = 0;
            int64_t allocSz   = 0;
            int64_t mtimeEpoch = 0;
            std::string_view rawPath;

            if (listMode == ListingMode::FindPrintf4) {
                // Format from single-process `find -printf '%s|%k|%T@|%p\n'`: bytes|1k_blocks|epoch.nsec|path
                // Captures true physical allocation on F2FS transparent compression & sparse SQLite databases!
                size_t p1 = line.find('|');
                if (p1 == std::string_view::npos) continue;
                size_t p2 = line.find('|', p1 + 1);
                if (p2 == std::string_view::npos) continue;
                size_t p3 = line.find('|', p2 + 1);
                if (p3 == std::string_view::npos) continue;

                if (!parseInt64Safe(line.substr(0, p1), logicalSz) || logicalSz < 0) continue;
                int64_t blocks1k = -1;
                bool hasBlocks = parseInt64Safe(line.substr(p1 + 1, p2 - p1 - 1), blocks1k) && blocks1k >= 0;
                std::string_view tsSv = line.substr(p2 + 1, p3 - p2 - 1);
                size_t dot = tsSv.find('.');
                if (dot != std::string_view::npos) tsSv = tsSv.substr(0, dot);
                parseInt64Safe(tsSv, mtimeEpoch);
                rawPath = line.substr(p3 + 1);
                allocSz = hasBlocks ? (blocks1k * 1024LL) : ((logicalSz > 0) ? ((logicalSz + 4095LL) & ~4095LL) : 0);
            } else if (listMode == ListingMode::FindPrintf) {
                // Format from single-process `find -printf '%s|%T@|%p\n'`: bytes|epoch.nsec|path
                size_t p1 = line.find('|');
                if (p1 == std::string_view::npos) continue;
                size_t p2 = line.find('|', p1 + 1);
                if (p2 == std::string_view::npos) continue;

                if (!parseInt64Safe(line.substr(0, p1), logicalSz) || logicalSz < 0) continue;
                std::string_view tsSv = line.substr(p1 + 1, p2 - p1 - 1);
                size_t dot = tsSv.find('.');
                if (dot != std::string_view::npos) tsSv = tsSv.substr(0, dot);
                parseInt64Safe(tsSv, mtimeEpoch);
                rawPath = line.substr(p2 + 1);
                allocSz = (logicalSz > 0) ? ((logicalSz + 4095LL) & ~4095LL) : 0;
            } else if (listMode == ListingMode::StatPipe) {
                // Format: %s|%b|%Y|%n  (parse first 3 '|' delimiters from left so filenames containing '|' or spaces stay intact)
                size_t p1 = line.find('|');
                if (p1 == std::string_view::npos) continue;
                size_t p2 = line.find('|', p1 + 1);
                if (p2 == std::string_view::npos) continue;
                size_t p3 = line.find('|', p2 + 1);
                if (p3 == std::string_view::npos) continue;

                int64_t blocks512 = 0;
                if (!parseInt64Safe(line.substr(0, p1), logicalSz) || logicalSz < 0) continue;
                parseInt64Safe(line.substr(p1 + 1, p2 - p1 - 1), blocks512);
                parseInt64Safe(line.substr(p2 + 1, p3 - p2 - 1), mtimeEpoch);
                rawPath = line.substr(p3 + 1);

                if (blocks512 > 0) {
                    allocSz = blocks512 * 512LL;
                } else if (logicalSz > 0) {
                    allocSz = (logicalSz + 4095LL) & ~4095LL;
                }
            } else {
                // Fallback format from `du -ak`: <kbytes>\t<path>
                size_t tab = line.find('\t');
                if (tab == std::string_view::npos) continue;
                int64_t kb = 0;
                if (!parseInt64Safe(line.substr(0, tab), kb) || kb < 0) continue;
                rawPath = line.substr(tab + 1);
                if (rawPath == normStrip || rawPath == "/storage/emulated/0" || rawPath == "/sdcard") continue;
                logicalSz = kb * 1024LL;
                allocSz = logicalSz;
            }

            std::string_view rel = extractRelativePath(rawPath);
            if (rel.empty()) continue;

            size_t lastSlash = rel.rfind('/');
            std::string_view dirPart = (lastSlash == std::string_view::npos) ? std::string_view{} : rel.substr(0, lastSlash);
            std::string_view filePart = (lastSlash == std::string_view::npos) ? rel : rel.substr(lastSlash + 1);
            if (filePart.empty()) continue;

            // In du -ak fallback, skip directory summary lines that already exist as created directories
            if (listMode == ListingMode::DuFallback) {
                std::string fullRelKey(rel);
                if (dirCache.find(fullRelKey) != dirCache.end()) continue;
            }

            FsNode* parentDir = getOrCreateDir(dirPart);
            std::wstring fileW = utf8ToWide(filePart);
            wchar_t* pName = arena.copyWideString(fileW.c_str(), fileW.size());
            FsNode* fNode = arena.create<FsNode>();
            fNode->kind = EntryKind::RegularFile;
            fNode->name = std::wstring_view(pName, fileW.size());
            fNode->logicalBytes = logicalSz;
            fNode->allocatedBytes = allocSz;
            fNode->modifiedAt = AdbManager::unixEpochToFileTime(mtimeEpoch);
            if (isLeftoverCandidate(fNode->name, allocSz)) {
                fNode->diagTag = NodeDiagTag::AndroidLeftover;
            }
            parentDir->appendChild(fNode, arena);
            ++insertedFiles;
        }

        return insertedFiles;
    }

    // Cross-reference /sdcard/Android/{data,obb,media}/<pkg> against `pm list packages` to detect
    // orphaned leftovers from UNINSTALLED apps (often gigabytes of dead game OBBs & app data!)
    static void markOrphanedAppFolders(FsNode* publicDir, const std::unordered_set<std::string>& installedPkgs) {
        if (!publicDir || installedPkgs.size() < 5) return; // Require reliable package list
        FsNode* androidDir = nullptr;
        for (FsNode* ch : publicDir->children) {
            if (ch->isDirectory() && wideEqualsIgnoreCaseAscii(ch->name, L"android")) {
                androidDir = ch;
                break;
            }
        }
        if (!androidDir) return;

        auto looksLikePackageName = [](std::string_view s) -> bool {
            if (s.size() < 5 || s.find('.') == std::string_view::npos) return false;
            if (s.front() == '.' || s.back() == '.') return false;
            for (unsigned char c : s) {
                if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                      (c >= '0' && c <= '9') || c == '.' || c == '_')) {
                    return false;
                }
            }
            return true;
        };

        for (FsNode* sub : androidDir->children) {
            if (!sub->isDirectory()) continue;
            bool isObb   = wideEqualsIgnoreCaseAscii(sub->name, L"obb");
            bool isData  = wideEqualsIgnoreCaseAscii(sub->name, L"data");
            bool isMedia = wideEqualsIgnoreCaseAscii(sub->name, L"media");
            if (!isObb && !isData && !isMedia) continue;

            for (FsNode* pkgNode : sub->children) {
                if (!pkgNode->isDirectory() || pkgNode->allocatedBytes < 1024LL * 1024) continue;
                std::string pkg = wideToUtf8(pkgNode->name);
                if (!looksLikePackageName(pkg)) continue;
                if (installedPkgs.find(pkg) == installedPkgs.end()) {
                    pkgNode->diagTag = isObb ? NodeDiagTag::AndroidOrphanObb : NodeDiagTag::AndroidOrphanApp;
                }
            }
        }
    }

    struct ExtraListingSection {
        std::string mountPath;
        std::string body;
    };

    // Split a multi-volume ADB listing into primary /sdcard body + optional extra mounts (/data/local/tmp, /storage/<UUID>)
    static void splitExtraListingSections(
        const std::string& fullListing,
        std::string& outPrimary,
        std::vector<ExtraListingSection>& outExtras)
    {
        outPrimary.clear();
        outExtras.clear();
        static constexpr std::string_view kMarker = "__ALLOCSIGHT_EXT_BEGIN__:";
        size_t firstPos = fullListing.find(kMarker);
        if (firstPos == std::string::npos) {
            outPrimary = fullListing;
            return;
        }
        outPrimary = fullListing.substr(0, firstPos);

        size_t cur = firstPos;
        while (cur != std::string::npos && cur < fullListing.size()) {
            size_t nl = fullListing.find('\n', cur);
            size_t hdrEnd = (nl == std::string::npos) ? fullListing.size() : nl;
            std::string mountPath = fullListing.substr(cur + kMarker.size(), hdrEnd - (cur + kMarker.size()));
            while (!mountPath.empty() && (mountPath.back() == '\r' || mountPath.back() == ' ')) mountPath.pop_back();
            size_t bodyStart = (nl == std::string::npos) ? fullListing.size() : (nl + 1);
            size_t nextMarker = fullListing.find(kMarker, bodyStart);
            std::string body = (nextMarker == std::string::npos)
                ? fullListing.substr(bodyStart)
                : fullListing.substr(bodyStart, nextMarker - bodyStart);
            if (!mountPath.empty() && !body.empty()) {
                outExtras.push_back(ExtraListingSection{std::move(mountPath), std::move(body)});
            }
            cur = nextMarker;
        }
    }

    static std::wstring buildSdcardScanCommand(const std::wstring& serialArg, const std::string& subPath, int maxScanDepth) {
        std::string depthArg = (maxScanDepth >= 0) ? (" -maxdepth " + std::to_string(maxScanDepth)) : "";
        std::string duDepthArg = (maxScanDepth >= 0) ? (" -d " + std::to_string(maxScanDepth)) : "";
        // 4-tier self-probing shell scanner (zero nested double quotes; omits -xdev so Android 11+ FUSE Android/data & obb bind mounts are ALWAYS traversed):
        //   Tier 1a: single-process `find -printf '%s|%k|%T@|%p\n'` (zero stat forks + true 1 KB physical blocks %k for F2FS compression/sparse DBs)
        //   Tier 1b: single-process `find -printf '%s|%T@|%p\n'` (if Toybox find lacks %k)
        //   Tier 2: batched `find -exec stat -c '%s|%b|%Y|%n' {} +`
        //   Tier 3: universal `du -ak` fallback
        std::string body =
            "T=$(find . -maxdepth 0 -printf '%s|%k|%T@|%p\\n' 2>/dev/null); "
            "case $T in [0-9]*\\|[0-9]*\\|[0-9]*\\|*) echo __ALLOCSIGHT_PRINTF4__; "
            "find ." + depthArg + " -type f -printf '%s|%k|%T@|%p\\n' 2>/dev/null;; "
            "*) T3=$(find . -maxdepth 0 -printf '%s|%T@|%p\\n' 2>/dev/null); "
            "case $T3 in [0-9]*\\|[0-9]*\\|*) echo __ALLOCSIGHT_PRINTF__; "
            "find ." + depthArg + " -type f -printf '%s|%T@|%p\\n' 2>/dev/null;; "
            "*) S=$(find . -maxdepth 0 -exec stat -c '%s|%b|%Y|%n' {} + 2>/dev/null); "
            "case $S in *\\|*) echo __ALLOCSIGHT_STATPIPE__; "
            "find ." + depthArg + " -type f -exec stat -c '%s|%b|%Y|%n' {} + 2>/dev/null;; "
            "*) echo __ALLOCSIGHT_DU_FALLBACK__; du -ak" + duDepthArg + " . 2>/dev/null;; esac;; esac;; esac";

        std::string script;
        if (subPath.empty()) {
            // Whole-device scan: /sdcard + /data/local/tmp + any mounted external SD / USB OTG storage under /storage/<UUID>
            script =
                "f(){ " + body + "; }; "
                "{ cd /storage/emulated/0 2>/dev/null || cd /sdcard 2>/dev/null; } && f; "
                "cd /data/local/tmp 2>/dev/null && { echo __ALLOCSIGHT_EXT_BEGIN__:/data/local/tmp; f; }; "
                "for V in /storage/*; do "
                "B=${V#/storage/}; "
                "case $B in emulated|self|enc_emulated|\\*) continue;; esac; "
                "[ -d $V ] && [ -r $V ] && cd $V 2>/dev/null && { echo __ALLOCSIGHT_EXT_BEGIN__:$V; f; }; "
                "done";
        } else {
            std::string cleanSub = subPath;
            for (char& c : cleanSub) if (c == '\\') c = '/';
            while (!cleanSub.empty() && cleanSub.front() == '/') cleanSub.erase(cleanSub.begin());
            while (!cleanSub.empty() && cleanSub.back() == '/') cleanSub.pop_back();
            std::string quotedSub = AdbManager::shellSingleQuote(cleanSub);
            script =
                "{ cd /storage/emulated/0 2>/dev/null || cd /sdcard 2>/dev/null; } && "
                "cd " + quotedSub + " 2>/dev/null || { echo __ALLOCSIGHT_PATH_NOT_FOUND__; exit 2; }; " + body;
        }
        return serialArg + L" shell \"" + utf8ToWide(script) + L"\"";
    }

    static FsNodePtr scan(
        const std::wstring& targetPath,
        const ScanConfig& cfg,
        ScanTelemetry& telemetry,
        VolumeMetrics* outVol)
    {
        // 1. Locate ADB executable
        std::wstring adbExe = AdbManager::findAdbExecutable();
        if (adbExe.empty()) {
            if (!cfg.quietMode) {
                std::cerr << "[ERROR] Cannot locate 'adb.exe' in ADB/platform-tools or system PATH.\n"
                          << "Please ensure ADB files are placed in the project 'ADB\\platform-tools' directory.\n";
            }
            return nullptr;
        }

        // 2. Parse optional explicit wireless IP:PORT target (e.g. "adb:192.168.x.x:5555") & enumerate devices
        std::string subPath;
        std::string requestedIdent;
        std::wstring clean = targetPath;
        while (!clean.empty() && (clean.front() == L' ' || clean.front() == L'"' || clean.front() == L'\'')) clean.erase(clean.begin());
        while (!clean.empty() && (clean.back() == L' ' || clean.back() == L'"' || clean.back() == L'\'')) clean.pop_back();

        if (clean.rfind(L"adb:", 0) == 0 || clean.rfind(L"ADB:", 0) == 0) {
            std::string sub = wideToUtf8(clean.substr(4));
            size_t slash = sub.find_first_of("/\\");
            requestedIdent = trimWhitespace((slash != std::string::npos) ? sub.substr(0, slash) : sub);
            if (slash != std::string::npos) {
                subPath = trimWhitespace(sub.substr(slash + 1));
                for (char& c : subPath) if (c == '\\') c = '/';
                while (!subPath.empty() && subPath.front() == '/') subPath.erase(subPath.begin());
                while (!subPath.empty() && subPath.back() == '/') subPath.pop_back();
            }
        }

        // Fast device list enumeration (skip per-device diskstats until target device is resolved)
        auto devices = AdbManager::enumerateDevices(/*fetchDiskStats=*/false);

        // Auto-connect if caller passed an explicit wireless TCP endpoint (e.g. "adb:192.168.x.x:5555") that isn't online yet
        bool looksLikeTcpEndpoint = (!requestedIdent.empty() && requestedIdent.find(':') != std::string::npos);
        if (looksLikeTcpEndpoint) {
            bool alreadyOnline = false;
            for (const auto& d : devices) {
                if (d.serial == requestedIdent && d.state == "device") { alreadyOnline = true; break; }
            }
            if (!alreadyOnline) {
                AdbManager::runAdb(L"connect " + utf8ToWide(requestedIdent), 8000);
                devices = AdbManager::enumerateDevices(/*fetchDiskStats=*/false);
            }
        }

        if (devices.empty()) {
            if (!cfg.quietMode) {
                std::cerr << "[ERROR] No Android ADB devices detected.\n"
                          << "Please connect your phone via USB, enable Developer Options -> USB Debugging,\n"
                          << "or connect wireless ADB via: allocsight tree \"adb:<IP>:<PORT>\" --unlocaldisk\n";
            }
            return nullptr;
        }

        // 3. Resolve target device & optional subpath ("adb:0/DCIM" or "adb:192.168.x.x:5555/DCIM")
        AdbDeviceInfo* targetDev = nullptr;
        if (clean == L"adb" || clean == L"ADB" || requestedIdent.empty() || requestedIdent == "0") {
            targetDev = &devices[0];
        } else {
            for (auto& d : devices) {
                if (std::to_string(d.index) == requestedIdent || d.serial == requestedIdent) {
                    targetDev = &d;
                    break;
                }
            }
        }

        if (!targetDev) {
            if (!cfg.quietMode) {
                std::cerr << "[ERROR] Specified ADB device not found.\n";
            }
            return nullptr;
        }

        std::wstring serialArg = AdbManager::quoteSerialArg(targetDev->serial);
        std::wstring snapPath = AdbManager::getAdbSnapshotPath(targetDev->serial);
        std::wstring sdcardSnapPath = AdbManager::getAdbSdcardSnapshotPath(targetDev->serial);

        // Fetch model name if missing & device online
        if (targetDev->state == "device" && targetDev->model.empty()) {
            auto mRes = AdbManager::runAdb(serialArg + L" shell getprop ro.product.model", 3000);
            if (mRes.success) {
                targetDev->model = trimWhitespace(mRes.output);
            }
        }

        // Interactive progress ticker for live ADB operations
        std::atomic<bool> progressDone{false};
        std::thread ticker;
        bool isInteractive = (!cfg.quietMode && targetDev->state == "device" && _isatty(_fileno(stderr)) != 0);
        if (isInteractive) {
            HANDLE hErr = GetStdHandle(STD_ERROR_HANDLE);
            DWORD mode = 0;
            if (GetConsoleMode(hErr, &mode)) {
                SetConsoleMode(hErr, mode | 0x0004);
            }
            ticker = std::thread([&]() {
                auto t0 = std::chrono::steady_clock::now();
                while (!progressDone.load(std::memory_order_relaxed)) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(150));
                    if (progressDone.load(std::memory_order_relaxed)) break;
                    double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
                    std::fprintf(stderr, "\r\x1b[2K[Scanning Android ADB (%s): streaming diskstats & /sdcard tree... %.1fs] ",
                                 (targetDev->model.empty() ? targetDev->serial : targetDev->model).c_str(), sec);
                    std::fflush(stderr);
                }
                std::fprintf(stderr, "\r\x1b[2K");
                std::fflush(stderr);
            });
        } else if (!cfg.quietMode && targetDev->state == "device") {
            std::cerr << "[AllocSight] Connected to Android device '"
                      << (targetDev->model.empty() ? targetDev->serial : targetDev->model)
                      << "' (" << targetDev->serial << ")\n"
                      << "[AllocSight] Streaming on-device storage telemetry & /sdcard tree over ADB...\n";
        }

        auto stopTicker = [&]() {
            if (isInteractive && ticker.joinable()) {
                progressDone.store(true, std::memory_order_relaxed);
                ticker.join();
            }
        };

        // 4A. Subpath-only live scan (e.g., "adb:0/DCIM" or "adb:0/Download")
        if (!subPath.empty()) {
            if (targetDev->state != "device") {
                stopTicker();
                if (!cfg.quietMode) {
                    std::cerr << "[ERROR] Subpath scan 'adb:" << targetDev->index << "/" << subPath
                              << "' requires device to be online (current state: " << targetDev->state << ").\n";
                }
                return nullptr;
            }
            auto subRes = AdbManager::runAdb(buildSdcardScanCommand(serialArg, subPath, cfg.maxScanDepth), 150000);
            stopTicker();
            if (subRes.cancelled) {
                telemetry.wasCancelled.store(true, std::memory_order_relaxed);
            }
            if (subRes.output.find("__ALLOCSIGHT_PATH_NOT_FOUND__") != std::string::npos) {
                if (!cfg.quietMode) {
                    std::cerr << "[ERROR] Subpath '/storage/emulated/0/" << subPath << "' not found on Android device.\n";
                }
                return nullptr;
            }

            auto rootArena = std::make_unique<NodeArena>();
            FsNode* root = rootArena->create<FsNode>();
            std::wstring rootTitle = L"Android: " + (targetDev->model.empty() ? utf8ToWide(targetDev->serial) : utf8ToWide(targetDev->model))
                                   + L" (/sdcard/" + utf8ToWide(subPath) + L")";
            wchar_t* pRootName = rootArena->copyWideString(rootTitle.c_str(), rootTitle.size());
            root->kind = EntryKind::Directory;
            root->name = std::wstring_view(pRootName, rootTitle.size());

            populateTreeFromSdcardListing(subRes.output, "/storage/emulated/0/" + subPath, root, *rootArena);
            root->aggregateBottomUp();

            if (outVol) {
                outVol->clusterBytes = 4096;
                outVol->fileSystemName = "f2fs/ext4";
                outVol->isVolumeRoot = false;
            }
            uint64_t nFiles = 0, nDirs = 0;
            root->countSubtree(nFiles, nDirs);
            telemetry.filesCount.store(nFiles);
            telemetry.dirsCount.store(nDirs);
            telemetry.logicalTotal.store(root->logicalBytes);
            telemetry.allocatedTotal.store(root->allocatedBytes);
            telemetry.threadsUsed = 1;
            return FsNodePtr(root, FsNodeDeleter{std::move(rootArena)});
        }

        // 4B. Whole-device scan: reuse fresh (<= 180s) local snapshot cache unless --no-cache is set!
        AdbDiskStats diskStats{};
        std::string sdcardListing;
        constexpr int64_t kSnapshotCacheTtlSec = 180;

        if (targetDev->state == "device") {
            bool hitCache = false;
            if (!cfg.noCache && cfg.maxScanDepth < 0) {
                int64_t snapAge = AdbManager::getSnapshotAgeSeconds(snapPath);
                int64_t sdAge   = AdbManager::getSnapshotAgeSeconds(sdcardSnapPath);
                if (snapAge >= 0 && snapAge <= kSnapshotCacheTtlSec &&
                    sdAge >= 0 && sdAge <= kSnapshotCacheTtlSec) {
                    std::string cachedDs = AdbManager::loadSnapshot(snapPath);
                    std::string cachedSd = AdbManager::loadSnapshot(sdcardSnapPath);
                    if (!cachedDs.empty() && !cachedSd.empty()) {
                        AdbDiskStats parsed = AdbManager::parseDiskStats(cachedDs);
                        if (parsed.isValid) {
                            // Fast ~50 ms live `df -k /data` validation: auto-invalidate cache if Available changed > 4 MB!
                            bool cacheFreshVsLiveDf = true;
                            auto dfProbe = AdbManager::runAdb(serialArg + L" shell \"df -k /data 2>/dev/null\"", 3000);
                            if (dfProbe.cancelled) {
                                stopTicker();
                                telemetry.wasCancelled.store(true, std::memory_order_relaxed);
                                return nullptr;
                            }
                            int64_t liveFreeBytes = -1;
                            int64_t cachedRefFree = (parsed.dfFreeBytes >= 0) ? parsed.dfFreeBytes : parsed.dataFreeBytes;
                            if (dfProbe.success &&
                                AdbManager::parseDfAvailableBytes(dfProbe.output, liveFreeBytes) &&
                                cachedRefFree > 0) {
                                int64_t delta = (liveFreeBytes >= cachedRefFree)
                                    ? (liveFreeBytes - cachedRefFree) : (cachedRefFree - liveFreeBytes);
                                if (delta > 4LL * 1024 * 1024) {
                                    cacheFreshVsLiveDf = false;
                                    if (!cfg.quietMode && !isInteractive) {
                                        std::cerr << "[AllocSight ADB] Live free space changed by " << humanBytes(delta)
                                                  << " since cached snapshot — bypassing cache for live rescan...\n";
                                    }
                                }
                            }
                            if (cacheFreshVsLiveDf) {
                                diskStats = std::move(parsed);
                                sdcardListing = std::move(cachedSd);
                                hitCache = true;
                                int64_t ageSec = (std::max)(snapAge, sdAge);
                                if (diskStats.diskstatsCacheAgeSec >= 0) {
                                    diskStats.diskstatsCacheAgeSec += snapAge;
                                }
                                telemetry.fromSnapshotCache = true;
                                telemetry.snapshotCacheAgeSec = ageSec;
                                telemetry.threadsUsed = 1;
                                stopTicker();
                                if (!cfg.quietMode) {
                                    std::cerr << "[AllocSight ADB] Reused cached snapshot (" << ageSec
                                              << "s old, TTL=" << kSnapshotCacheTtlSec
                                              << "s; pass --no-cache to force live rescan).\n";
                                }
                            }
                        }
                    }
                }
            }

            if (!hitCache) {
                AdbExecResult dsRes{};
                AdbExecResult sdRes{};
                bool isWirelessTcp = (targetDev->serial.find(':') != std::string::npos);

                if (isWirelessTcp) {
                    // Over WiFi/TCP ADB, run lightweight diskstats (~0.25s) before streaming /sdcard to keep wireless adbd rock-solid
                    dsRes = AdbManager::runAdb(AdbManager::buildDiskStatsCommand(serialArg), 25000);
                    if (!g_cancelRequested.load(std::memory_order_relaxed)) {
                        sdRes = AdbManager::runAdb(buildSdcardScanCommand(serialArg, "", cfg.maxScanDepth), 150000);
                    }
                    telemetry.threadsUsed = 1;
                } else {
                    std::thread tDisk([&]() {
                        dsRes = AdbManager::runAdb(AdbManager::buildDiskStatsCommand(serialArg), 25000);
                    });
                    std::thread tSdcard([&]() {
                        sdRes = AdbManager::runAdb(buildSdcardScanCommand(serialArg, "", cfg.maxScanDepth), 150000);
                    });
                    tDisk.join();
                    tSdcard.join();
                    telemetry.threadsUsed = 2;
                }
                stopTicker();

                if (dsRes.cancelled || sdRes.cancelled) {
                    telemetry.wasCancelled.store(true, std::memory_order_relaxed);
                }
                if (dsRes.success && !dsRes.output.empty()) {
                    diskStats = AdbManager::parseDiskStats(dsRes.output);
                    if (diskStats.isValid && cfg.maxScanDepth < 0) {
                        AdbManager::saveSnapshot(snapPath, dsRes.output);
                    }
                }
                if (!sdRes.output.empty()) {
                    sdcardListing = std::move(sdRes.output);
                    if (cfg.maxScanDepth < 0 && !sdRes.cancelled) {
                        AdbManager::saveSnapshot(sdcardSnapPath, sdcardListing);
                    }
                }
                if (!diskStats.isValid && sdcardListing.empty()) {
                    if (!cfg.quietMode) {
                        std::cerr << "[ERROR] Connected device '" << targetDev->serial << "' returned empty or unreadable storage stats.\n";
                    }
                    return nullptr;
                }
            }
        } else {
            stopTicker();
            // Device is offline or unauthorized: load cached snapshots strictly scoped to this serial
            std::string snapContent = AdbManager::loadSnapshot(snapPath);
            if (!snapContent.empty()) {
                diskStats = AdbManager::parseDiskStats(snapContent);
            }
            sdcardListing = AdbManager::loadSnapshot(sdcardSnapPath);

            if (diskStats.isValid && !cfg.quietMode) {
                std::cerr << "\n[AllocSight ADB] Device '" << targetDev->serial << "' is currently " << targetDev->state << ".\n"
                          << "[AllocSight ADB] Loaded cached snapshot (" << humanBytes(diskStats.dataTotalBytes)
                          << " partition) for this device.\n"
                          << "[AllocSight ADB] (Tip: Unlock screen & authorize USB debugging to refresh live state.)\n\n";
            }
            if (!diskStats.isValid) {
                if (!cfg.quietMode) {
                    if (targetDev->state == "offline") {
                        std::cerr << "\n[AllocSight ADB] Device '" << targetDev->serial << "' is currently OFFLINE.\n"
                                  << "================================================================================\n"
                                  << "Diagnostic Instructions:\n"
                                  << "  1. Turn ON your phone screen and UNLOCK it.\n"
                                  << "  2. If a popup prompt appears ('Allow USB debugging?'), check 'Always allow' and tap 'OK'.\n"
                                  << "  3. In Phone Settings -> Developer Options:\n"
                                  << "     - Enable 'USB Debugging'\n"
                                  << "     - Enable 'Allow ADB debugging in charge only mode' (if applicable)\n"
                                  << "  4. Unplug and replug the USB cable, then re-run this command.\n"
                                  << "================================================================================\n\n";
                    } else {
                        std::cerr << "\n[AllocSight ADB] Device '" << targetDev->serial << "' is UNAUTHORIZED.\n"
                                  << "Please check your phone screen and tap 'Allow' on the USB debugging authorization dialog.\n\n";
                    }
                }
                return nullptr;
            }
            telemetry.threadsUsed = 1;
        }

        // 5. Construct unified FsNode tree backed by NodeArena (zero double-counting between App Data & App Cache)
        auto rootArena = std::make_unique<NodeArena>();
        FsNode* root = rootArena->create<FsNode>();
        std::wstring rootTitle = L"Android: " + (targetDev->model.empty() ? utf8ToWide(targetDev->serial) : utf8ToWide(targetDev->model)) + L" (Internal Storage)";
        wchar_t* pRootName = rootArena->copyWideString(rootTitle.c_str(), rootTitle.size());

        root->kind = EntryKind::Volume;
        root->name = std::wstring_view(pRootName, rootTitle.size());
        root->volumeTotalBytes = diskStats.dataTotalBytes;
        root->volumeFreeBytes  = diskStats.dataFreeBytes;
        int64_t usedBytes      = (diskStats.dataTotalBytes > diskStats.dataFreeBytes)
                                     ? (diskStats.dataTotalBytes - diskStats.dataFreeBytes) : 0;

        if (outVol) {
            outVol->totalCapacity = diskStats.dataTotalBytes;
            outVol->freeBytes     = diskStats.dataFreeBytes;
            outVol->clusterBytes  = 4096;
            outVol->fileSystemName = "f2fs/ext4";
            outVol->isVolumeRoot = true;
        }

        auto makeDetachedDir = [&](const std::wstring& name, int64_t allocBytes, NodeDiagTag tag = NodeDiagTag::None) -> FsNode* {
            wchar_t* pName = rootArena->copyWideString(name.c_str(), name.size());
            FsNode* node = rootArena->create<FsNode>();
            node->kind = EntryKind::Directory;
            node->diagTag = tag;
            node->name = std::wstring_view(pName, name.size());
            node->allocatedBytes = allocBytes;
            node->logicalBytes = allocBytes;
            return node;
        };

        auto makeDir = [&](FsNode* parent, const std::wstring& name, int64_t allocBytes, NodeDiagTag tag = NodeDiagTag::None) -> FsNode* {
            FsNode* node = makeDetachedDir(name, allocBytes, tag);
            parent->appendChild(node, *rootArena);
            return node;
        };

        auto makeFile = [&](FsNode* parent, const std::wstring& name, int64_t allocBytes, NodeDiagTag tag = NodeDiagTag::None) -> FsNode* {
            wchar_t* pName = rootArena->copyWideString(name.c_str(), name.size());
            FsNode* node = rootArena->create<FsNode>();
            node->kind = EntryKind::RegularFile;
            node->diagTag = tag;
            node->name = std::wstring_view(pName, name.size());
            node->allocatedBytes = allocBytes;
            node->logicalBytes = allocBytes;
            parent->appendChild(node, *rootArena);
            return node;
        };

        // Split primary /sdcard listing from optional extra mounts (/data/local/tmp and mounted /storage/<UUID>)
        std::string primarySdcardListing;
        std::vector<ExtraListingSection> extraListings;
        splitExtraListingSections(sdcardListing, primarySdcardListing, extraListings);

        // Build Public User Storage (/sdcard) FIRST so we can deduct /sdcard/Android/{data,media,obb}/<pkg>
        // from dumpsys diskstats per-app buckets (splitting external cache/ into app.cacheBytes per Android StorageStatsManager!)
        FsNode* publicDir = makeDetachedDir(L"[Public User Storage (/sdcard)]", 0);
        uint64_t sdcardFiles = populateTreeFromSdcardListing(primarySdcardListing, "/storage/emulated/0", publicDir, *rootArena);
        std::unordered_map<std::string, int64_t> sdcardDataByPkg;
        std::unordered_map<std::string, int64_t> sdcardCacheByPkg;
        std::unordered_map<std::string, int64_t> sdcardObbByPkg;
        if (sdcardFiles > 0) {
            publicDir->aggregateBottomUp();
            markOrphanedAppFolders(publicDir, diskStats.installedPackages);

            for (FsNode* ch : publicDir->children) {
                if (ch->isDirectory() && wideEqualsIgnoreCaseAscii(ch->name, L"android")) {
                    for (FsNode* sub : ch->children) {
                        if (!sub->isDirectory()) continue;
                        bool isData  = wideEqualsIgnoreCaseAscii(sub->name, L"data");
                        bool isMedia = wideEqualsIgnoreCaseAscii(sub->name, L"media");
                        bool isObb   = wideEqualsIgnoreCaseAscii(sub->name, L"obb");
                        if (!isData && !isMedia && !isObb) continue;
                        for (FsNode* pkgNode : sub->children) {
                            if (!pkgNode->isDirectory() || pkgNode->allocatedBytes <= 0) continue;
                            std::string pkg = wideToUtf8(pkgNode->name);
                            if (isData) {
                                int64_t extCacheBytes = 0;
                                for (FsNode* pkgChild : pkgNode->children) {
                                    if (pkgChild->isDirectory() &&
                                        (wideEqualsIgnoreCaseAscii(pkgChild->name, L"cache") ||
                                         wideEqualsIgnoreCaseAscii(pkgChild->name, L"code_cache"))) {
                                        extCacheBytes += pkgChild->allocatedBytes;
                                    }
                                }
                                if (extCacheBytes > 0) {
                                    sdcardCacheByPkg[pkg] += extCacheBytes;
                                }
                                int64_t extNonCacheData = (pkgNode->allocatedBytes > extCacheBytes)
                                    ? (pkgNode->allocatedBytes - extCacheBytes) : 0;
                                if (extNonCacheData > 0) {
                                    sdcardDataByPkg[pkg] += extNonCacheData;
                                }
                            } else if (isMedia) {
                                sdcardDataByPkg[pkg] += pkgNode->allocatedBytes;
                            } else {
                                sdcardObbByPkg[pkg] += pkgNode->allocatedBytes;
                            }
                        }
                    }
                    break;
                }
            }
        } else {
            int64_t publicTotal = diskStats.photosBytes + diskStats.videosBytes + diskStats.audioBytes + diskStats.downloadsBytes;
            publicDir->allocatedBytes = publicTotal;
            publicDir->logicalBytes = publicTotal;
            if (diskStats.photosBytes > 0) {
                FsNode* dcimNode = makeDir(publicDir, L"DCIM & Pictures", diskStats.photosBytes);
                makeFile(dcimNode, L"Photos & Camera Media", diskStats.photosBytes);
            }
            if (diskStats.videosBytes > 0) {
                FsNode* vidNode = makeDir(publicDir, L"Movies & Videos", diskStats.videosBytes);
                makeFile(vidNode, L"Video Files & Screen Recordings", diskStats.videosBytes);
            }
            if (diskStats.audioBytes > 0) {
                makeFile(publicDir, L"Audio & Recordings", diskStats.audioBytes);
            }
            if (diskStats.downloadsBytes > 0) {
                makeFile(publicDir, L"Downloads", diskStats.downloadsBytes);
            }
        }

        // Deduct already-scanned /sdcard/Android/{data,media,obb}/<pkg> bytes from dumpsys app buckets (zero double-count!)
        int64_t totalExtDataDedup  = 0;
        int64_t totalExtCacheDedup = 0;
        int64_t totalExtObbDedup   = 0;
        for (auto& app : diskStats.apps) {
            app.origDataBytes = app.dataBytes;
            auto cit = sdcardCacheByPkg.find(app.packageName);
            if (cit != sdcardCacheByPkg.end() && cit->second > 0 && app.cacheBytes > 0) {
                int64_t dedup = (std::min)(app.cacheBytes, cit->second);
                app.cacheBytes -= dedup;
                totalExtCacheDedup += dedup;
            }
            auto dit = sdcardDataByPkg.find(app.packageName);
            if (dit != sdcardDataByPkg.end() && dit->second > 0 && app.dataBytes > 0) {
                int64_t dedup = (std::min)(app.dataBytes, dit->second);
                app.dataBytes -= dedup;
                totalExtDataDedup += dedup;
            }
            auto oit = sdcardObbByPkg.find(app.packageName);
            if (oit != sdcardObbByPkg.end() && oit->second > 0 && app.codeBytes > 0) {
                int64_t dedup = (std::min)(app.codeBytes, oit->second);
                app.codeBytes -= dedup;
                totalExtObbDedup += dedup;
            }
        }
        if (totalExtCacheDedup > 0) {
            diskStats.appCacheBytes = (diskStats.appCacheBytes > totalExtCacheDedup) ? (diskStats.appCacheBytes - totalExtCacheDedup) : 0;
        }
        if (totalExtDataDedup > 0) {
            diskStats.appDataBytes = (diskStats.appDataBytes > totalExtDataDedup) ? (diskStats.appDataBytes - totalExtDataDedup) : 0;
        }
        if (totalExtObbDedup > 0) {
            diskStats.appCodeBytes = (diskStats.appCodeBytes > totalExtObbDedup) ? (diskStats.appCodeBytes - totalExtObbDedup) : 0;
        }
        telemetry.crossPartitionDedupBytes = totalExtDataDedup + totalExtCacheDedup + totalExtObbDedup;
        telemetry.diskstatsCacheAgeSec     = diskStats.diskstatsCacheAgeSec;
        telemetry.diskstatsStale           = (diskStats.diskstatsCacheAgeSec > 3600);

        // Branch 1: App Private User Data (/data/data/) — excludes Clearable Cache & /sdcard/Android/data (zero double-count!)
        FsNode* appDataDir = makeDir(root, L"[App Private Data (/data/data)]", diskStats.appDataBytes);
        std::vector<AdbAppInfo> sortedData = diskStats.apps;
        std::sort(sortedData.begin(), sortedData.end(), [](const auto& a, const auto& b) {
            return a.dataBytes > b.dataBytes;
        });

        int64_t appDataSum = 0;
        for (const auto& app : sortedData) {
            if (app.dataBytes <= 0) continue;
            appDataSum += app.dataBytes;
            std::wstring appNameW = utf8ToWide(app.friendlyName) + L" [" + utf8ToWide(app.packageName) + L"]";
            FsNode* appNode = makeDir(appDataDir, appNameW, app.dataBytes, NodeDiagTag::AndroidAppData);
            makeFile(appNode, L"Private UserData (Internal /data/data)", app.dataBytes);
        }
        if (appDataSum > 0 && (appDataDir->allocatedBytes <= 0 || appDataDir->allocatedBytes < appDataSum)) {
            appDataDir->allocatedBytes = appDataSum;
            appDataDir->logicalBytes = appDataSum;
        }

        // Branch 2: Installed App Binaries (/data/app/) + Dormant Heavy Shell App detection
        auto isCoreSystemPackage = [](std::string_view pkg) -> bool {
            return pkg == "android" || pkg == "androidhwext" ||
                   pkg.rfind("com.android.", 0) == 0 ||
                   pkg.rfind("com.google.android.gms", 0) == 0 ||
                   pkg.rfind("com.google.android.webview", 0) == 0 ||
                   pkg.rfind("com.huawei.harmonyos.", 0) == 0 ||
                   pkg.rfind("com.huawei.hmos.", 0) == 0 ||
                   pkg.rfind("com.huawei.system", 0) == 0 ||
                   pkg.rfind("com.huawei.android.launcher", 0) == 0 ||
                   pkg.rfind("com.miui.core", 0) == 0 ||
                   pkg.rfind("com.oplus.system", 0) == 0 ||
                   pkg.rfind("com.coloros.system", 0) == 0;
        };

        FsNode* appCodeDir = makeDir(root, L"[Installed App Binaries (/data/app)]", diskStats.appCodeBytes);
        std::vector<AdbAppInfo> sortedCode = diskStats.apps;
        std::sort(sortedCode.begin(), sortedCode.end(), [](const auto& a, const auto& b) {
            return a.codeBytes > b.codeBytes;
        });

        int64_t appCodeSum = 0;
        for (const auto& app : sortedCode) {
            if (app.codeBytes <= 0) continue;
            appCodeSum += app.codeBytes;
            // Only flag user-installed third-party apps (`pm list packages -3`) as uninstallable dormant heavy apps!
            bool isUserThirdParty = diskStats.hasUserPackageList
                ? (diskStats.userInstalledPackages.count(app.packageName) > 0)
                : !isCoreSystemPackage(app.packageName);
            bool isDormantHeavy = (isUserThirdParty &&
                                   app.codeBytes >= 150LL * 1024 * 1024 &&
                                   app.origDataBytes <= 15LL * 1024 * 1024 &&
                                   app.origDataBytes * 15 < app.codeBytes);
            std::wstring appNameW = utf8ToWide(app.friendlyName) + L" [" + utf8ToWide(app.packageName) + L"]";
            if (diskStats.hasUserPackageList) {
                appNameW += isUserThirdParty ? L" [3rd-party]" : L" [system]";
            }
            if (isDormantHeavy) {
                appNameW += L" (APK+ART, Data: " + utf8ToWide(humanBytes(app.origDataBytes)) + L")";
                makeFile(appCodeDir, appNameW, app.codeBytes, NodeDiagTag::AndroidDormantApp);
            } else {
                appNameW += L" (Base APK & ART Code)";
                makeFile(appCodeDir, appNameW, app.codeBytes);
            }
        }
        if (appCodeSum > 0 && (appCodeDir->allocatedBytes <= 0 || appCodeDir->allocatedBytes < appCodeSum)) {
            appCodeDir->allocatedBytes = appCodeSum;
            appCodeDir->logicalBytes = appCodeSum;
        }

        // Branch 3: Attach Public User Storage (/sdcard) + optional /data/local/tmp & mounted external /storage/* volumes
        root->appendChild(publicDir, *rootArena);

        int64_t adbLocalTmpBytes = 0;
        for (const auto& ex : extraListings) {
            bool isLocalTmp = (ex.mountPath == "/data/local/tmp");
            std::wstring label = isLocalTmp
                ? L"[ADB Temp (/data/local/tmp)]"
                : (L"[External Storage (" + utf8ToWide(ex.mountPath) + L")]");
            FsNode* exDir = makeDetachedDir(label, 0);
            uint64_t exFiles = populateTreeFromSdcardListing(ex.body, ex.mountPath, exDir, *rootArena);
            if (exFiles > 0) {
                exDir->aggregateBottomUp();
                root->appendChild(exDir, *rootArena);
                if (isLocalTmp) {
                    adbLocalTmpBytes += exDir->allocatedBytes;
                }
            }
        }

        // Branch 4: Safe Clearable Caches (sorted strictly by cacheBytes descending; includes [packageName] for AI actionability!)
        FsNode* cacheDir = makeDir(root, L"[Safe Clearable Caches]", diskStats.appCacheBytes, NodeDiagTag::AndroidAppCache);
        std::vector<AdbAppInfo> sortedCache = diskStats.apps;
        std::sort(sortedCache.begin(), sortedCache.end(), [](const auto& a, const auto& b) {
            return a.cacheBytes > b.cacheBytes;
        });

        int64_t cacheSum = 0;
        for (const auto& app : sortedCache) {
            if (app.cacheBytes <= 0) continue;
            cacheSum += app.cacheBytes;
            std::wstring appNameW = utf8ToWide(app.friendlyName) + L" [" + utf8ToWide(app.packageName) + L"] (App Cache)";
            makeFile(cacheDir, appNameW, app.cacheBytes, NodeDiagTag::AndroidAppCache);
        }
        if (cacheDir->allocatedBytes <= 0 && cacheSum > 0) {
            cacheDir->allocatedBytes = cacheSum;
            cacheDir->logicalBytes = cacheSum;
        }

        // Branch 5: System & Other Partition Usage (+ detect stale dumpsys exceeding live df!)
        int64_t accounted = appDataDir->allocatedBytes + appCodeDir->allocatedBytes +
                            publicDir->allocatedBytes + cacheDir->allocatedBytes + adbLocalTmpBytes;
        constexpr int64_t kStaleOverflowMargin = 128LL * 1024 * 1024;
        if (usedBytes > 0 && accounted > usedBytes + kStaleOverflowMargin) {
            telemetry.diskstatsStale = true;
            telemetry.diskstatsExceedsLiveDf = true;
            telemetry.diskstatsOverflowBytes = accounted - usedBytes;
        }
        int64_t sysBytes = 0;
        if (usedBytes > accounted) {
            sysBytes = usedBytes - accounted;
        } else if (usedBytes <= 0) {
            sysBytes = (diskStats.otherBytes > 0) ? diskStats.otherBytes : diskStats.systemBytes;
        }
        if (sysBytes > 0) {
            makeFile(root, L"[System & OS Runtime Reserved]", sysBytes);
        }

        // Final root size: anchor to actual /data used bytes when available, else exact child sum
        if (usedBytes > 0) {
            root->allocatedBytes = usedBytes;
            root->logicalBytes   = usedBytes;
        } else {
            root->aggregateBottomUp();
        }

        // Update telemetry
        uint64_t nFiles = 0, nDirs = 0;
        root->countSubtree(nFiles, nDirs);
        telemetry.filesCount.store(nFiles);
        telemetry.dirsCount.store(nDirs);
        telemetry.logicalTotal.store(root->logicalBytes);
        telemetry.allocatedTotal.store(root->allocatedBytes);

        return FsNodePtr(root, FsNodeDeleter{std::move(rootArena)});
    }
};

} // namespace allocsight
