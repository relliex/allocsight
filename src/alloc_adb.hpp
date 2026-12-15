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
#include <fstream>
#include <chrono>

#include "alloc_types.hpp"

namespace allocsight {

struct AdbExecResult {
    int exitCode = -1;
    std::string output;
    bool success = false;
};

struct AdbAppInfo {
    std::string packageName;
    std::string friendlyName;
    int64_t codeBytes  = 0;
    int64_t dataBytes  = 0;
    int64_t cacheBytes = 0;

    int64_t totalBytes() const { return codeBytes + dataBytes; }
};

struct AdbDiskStats {
    int64_t dataFreeBytes   = 0;
    int64_t dataTotalBytes  = 0;
    int64_t appCodeBytes    = 0;
    int64_t appDataBytes    = 0;
    int64_t appCacheBytes   = 0;
    int64_t photosBytes     = 0;
    int64_t videosBytes     = 0;
    int64_t audioBytes      = 0;
    int64_t downloadsBytes  = 0;
    int64_t systemBytes     = 0;
    int64_t otherBytes      = 0;
    std::vector<AdbAppInfo> apps;
    bool isValid            = false;
};

struct AdbDeviceInfo {
    uint32_t index = 0;
    std::string serial;
    std::string state; // "device", "offline", "unauthorized", etc.
    std::string model;
    std::string product;
    std::string transportId;
    AdbDiskStats diskStats;
};

class AdbManager {
public:
    // Resolve location of adb.exe
    static std::wstring findAdbExecutable() {
        // 1. Check relative to allocsight.exe binary location
        wchar_t exePath[MAX_PATH]{};
        if (GetModuleFileNameW(NULL, exePath, MAX_PATH) > 0) {
            std::wstring exeDir = exePath;
            size_t lastSlash = exeDir.find_last_of(L"\\/");
            if (lastSlash != std::wstring::npos) {
                exeDir = exeDir.substr(0, lastSlash);
                std::wstring candidate = exeDir + L"\\ADB\\platform-tools\\adb.exe";
                if (GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES) {
                    return candidate;
                }
                candidate = exeDir + L"\\platform-tools\\adb.exe";
                if (GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES) {
                    return candidate;
                }
            }
        }
        // 2. Check current working directory
        std::wstring cwdCandidates[] = {
            L".\\ADB\\platform-tools\\adb.exe",
            L"ADB\\platform-tools\\adb.exe",
            L".\\platform-tools\\adb.exe",
            L"platform-tools\\adb.exe"
        };
        for (const auto& cand : cwdCandidates) {
            if (GetFileAttributesW(cand.c_str()) != INVALID_FILE_ATTRIBUTES) {
                return cand;
            }
        }
        // 3. Check system PATH
        wchar_t searchBuf[MAX_PATH]{};
        DWORD found = SearchPathW(NULL, L"adb.exe", NULL, MAX_PATH, searchBuf, NULL);
        if (found > 0 && found < MAX_PATH) {
            return searchBuf;
        }
        return L"";
    }

    // Execute adb command via native Win32 pipes without console window flash
    static AdbExecResult runAdb(const std::wstring& arguments, DWORD timeoutMs = 25000) {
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

        if (!CreatePipe(&hChildStdOutRead, &hChildStdOutWrite, &saAttr, 0)) {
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

        // Restrict handle inheritance strictly to our pipe/NUL handles so spawned adb daemon never inherits parent console/pipe handles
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

        // Parent must close the write handle so PeekNamedPipe / ReadFile can detect EOF when process closes stdout
        CloseHandle(hChildStdOutWrite);
        hChildStdOutWrite = NULL;

        char buffer[4096];
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        bool timedOut = false;

        while (true) {
            DWORD avail = 0;
            if (PeekNamedPipe(hChildStdOutRead, NULL, 0, NULL, &avail, NULL) && avail > 0) {
                DWORD toRead = (std::min)(avail, static_cast<DWORD>(sizeof(buffer)));
                DWORD bytesRead = 0;
                if (ReadFile(hChildStdOutRead, buffer, toRead, &bytesRead, NULL) && bytesRead > 0) {
                    result.output.append(buffer, bytesRead);
                    continue;
                }
            }

            DWORD waitRes = WaitForSingleObject(pi.hProcess, 20);
            if (waitRes == WAIT_OBJECT_0) {
                // Process exited: drain any remaining buffered bytes, then break even if a background adb server inherited the handle
                while (PeekNamedPipe(hChildStdOutRead, NULL, 0, NULL, &avail, NULL) && avail > 0) {
                    DWORD toRead = (std::min)(avail, static_cast<DWORD>(sizeof(buffer)));
                    DWORD bytesRead = 0;
                    if (ReadFile(hChildStdOutRead, buffer, toRead, &bytesRead, NULL) && bytesRead > 0) {
                        result.output.append(buffer, bytesRead);
                    } else {
                        break;
                    }
                }
                break;
            }

            if (std::chrono::steady_clock::now() >= deadline) {
                timedOut = true;
                TerminateProcess(pi.hProcess, 1);
                WaitForSingleObject(pi.hProcess, 1000);
                break;
            }
        }

        if (timedOut) {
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

    // Friendly Chinese/English mapping for well-known Android packages
    static std::string resolveFriendlyName(const std::string& pkg) {
        static const std::unordered_map<std::string, std::string> kAppNames = {
            {"com.tencent.mm", "微信 (WeChat)"},
            {"com.tencent.mobileqq", "QQ"},
            {"com.ss.android.ugc.aweme", "抖音 (Douyin)"},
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
            {"bin.mt.plus.canary", "MT管理器 (Canary)"},
            {"bin.mt.plus", "MT管理器"},
            {"com.kuro.cloudgame", "鸣潮/库洛云游戏"},
            {"com.kurogame.kjq", "库街区 (Kuro Game)"},
            {"com.ss.android.lark", "飞书 (Lark)"},
            {"com.alibaba.android.rimet", "钉钉 (DingTalk)"},
            {"com.tencent.wemeet.app", "腾讯会议 (VooV Meeting)"},
            {"com.zhihu.android", "知乎 (Zhihu)"},
            {"com.xunmeng.pinduoduo", "拼多多 (Pinduoduo)"},
            {"com.baidu.BaiduMap", "百度地图"},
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
            {"moe.shizuku.privileged.api", "Shizuku API"},
            {"com.termux", "Termux 终端"},
            {"com.larus.nova", "星火认知 (Nova)"},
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
            while (i < end && (line[i] == ' ' || line[i] == ',')) ++i;
            if (i >= end) break;
            size_t j = i;
            while (j < end && (line[j] >= '0' && line[j] <= '9')) ++j;
            if (j > i) {
                int64_t val = 0;
                parseInt64Safe(std::string_view(line).substr(i, j - i), val);
                res.push_back(val);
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

    static std::wstring getAdbFindSnapshotPath(const std::string& serial) {
        std::wstring dir = resolveSnapshotDir();
        std::wstring tag = utf8ToWide(sanitizeFileToken(serial));
        return dir + L"\\.adb_find_" + tag + L".log";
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
        if (out) out << content;
    }

    // Parse dumpsys diskstats output safely (never throws on malformed OEM formats)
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

        while (std::getline(stream, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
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

        size_t count = pkgNames.size();
        for (size_t i = 0; i < count; ++i) {
            AdbAppInfo app;
            app.packageName = pkgNames[i];
            app.friendlyName = resolveFriendlyName(app.packageName);
            if (i < appSizes.size()) app.codeBytes = appSizes[i];
            if (i < appDataSizes.size()) app.dataBytes = appDataSizes[i];
            if (i < cacheSizes.size()) app.cacheBytes = cacheSizes[i];
            res.apps.push_back(std::move(app));
        }

        if (res.dataTotalBytes > 0) {
            res.isValid = true;
        }
        return res;
    }

    // Enumerate connected ADB devices
    static std::vector<AdbDeviceInfo> enumerateDevices() {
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

            // Line format: <serial> <state> [product:X] [model:Y] [device:Z] [transport_id:W]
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

            // If device is online/authorized, fetch diskstats and model
            if (dev.state == "device") {
                std::wstring serialArg = quoteSerialArg(dev.serial);
                if (dev.model.empty()) {
                    auto mRes = runAdb(serialArg + L" shell getprop ro.product.model", 3000);
                    if (mRes.success) {
                        dev.model = trimWhitespace(mRes.output);
                    }
                }
                auto dsRes = runAdb(serialArg + L" shell dumpsys diskstats", 10000);
                if (dsRes.success) {
                    dev.diskStats = parseDiskStats(dsRes.output);
                }
            }

            devices.push_back(std::move(dev));
        }
        return devices;
    }

    // Render text table for 'allocsight drives --unlocaldisk'
    static void renderAdbDrivesText(std::ostream& out) {
        auto devices = enumerateDevices();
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
                std::string totalStr = dev.diskStats.isValid ? humanBytes(dev.diskStats.dataTotalBytes) : "N/A";
                std::string freeStr  = dev.diskStats.isValid ? humanBytes(dev.diskStats.dataFreeBytes) : "N/A";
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
        out << "* Smart Cleaner  : allocsight analyze \"adb:0\" --unlocaldisk\n";
    }

    // Render JSON for AI agents and scripts
    static void renderAdbDrivesJson(std::ostream& out) {
        auto devices = enumerateDevices();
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

// Check if a path specifies an ADB target (e.g., "adb:0", "adb:NBLVB21114004516", "adb:")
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
    static FsNodePtr scan(
        const std::wstring& targetPath,
        const ScanConfig& cfg,
        ScanTelemetry& telemetry,
        VolumeMetrics* outVol)
    {
        // 1. Locate ADB executable
        std::wstring adbExe = AdbManager::findAdbExecutable();
        if (adbExe.empty()) {
            std::cerr << "[ERROR] Cannot locate 'adb.exe' in ADB/platform-tools or system PATH.\n"
                      << "Please ensure ADB files are placed in the project 'ADB\\platform-tools' directory.\n";
            return nullptr;
        }

        // 2. Enumerate devices
        auto devices = AdbManager::enumerateDevices();
        if (devices.empty()) {
            std::cerr << "[ERROR] No Android ADB devices detected.\n"
                      << "Please connect your phone via USB, enable Developer Options -> USB Debugging.\n"
                      << "If using Huawei/Honor, also enable 'Allow ADB debugging in charge only mode'.\n";
            return nullptr;
        }

        // 3. Resolve target device
        const AdbDeviceInfo* targetDev = nullptr;
        std::wstring clean = targetPath;
        while (!clean.empty() && (clean.front() == L' ' || clean.front() == L'"' || clean.front() == L'\'')) clean.erase(clean.begin());
        while (!clean.empty() && (clean.back() == L' ' || clean.back() == L'"' || clean.back() == L'\'')) clean.pop_back();

        if (clean.rfind(L"adb:", 0) == 0 || clean.rfind(L"ADB:", 0) == 0) {
            std::string sub = wideToUtf8(clean.substr(4));
            size_t slash = sub.find_first_of("/\\");
            std::string devIdent = (slash != std::string::npos) ? sub.substr(0, slash) : sub;
            devIdent = trimWhitespace(devIdent);

            if (devIdent.empty() || devIdent == "0") {
                targetDev = &devices[0];
            } else {
                for (const auto& d : devices) {
                    if (std::to_string(d.index) == devIdent || d.serial == devIdent) {
                        targetDev = &d;
                        break;
                    }
                }
            }
        } else if (clean == L"adb" || clean == L"ADB") {
            targetDev = &devices[0];
        }

        if (!targetDev) {
            std::cerr << "[ERROR] Specified ADB device not found.\n";
            return nullptr;
        }

        // 4. Query dumpsys diskstats if live, or fallback to per-serial snapshot
        AdbDiskStats diskStats = targetDev->diskStats;
        std::wstring snapPath = AdbManager::getAdbSnapshotPath(targetDev->serial);
        std::wstring serialArg = AdbManager::quoteSerialArg(targetDev->serial);

        if (targetDev->state == "device") {
            if (!diskStats.isValid) {
                auto dsRes = AdbManager::runAdb(serialArg + L" shell dumpsys diskstats", 15000);
                if (dsRes.success) {
                    diskStats = AdbManager::parseDiskStats(dsRes.output);
                    if (diskStats.isValid) {
                        AdbManager::saveSnapshot(snapPath, dsRes.output);
                    }
                }
            }
            if (!diskStats.isValid) {
                std::cerr << "[ERROR] Connected device '" << targetDev->serial << "' returned empty or unreadable diskstats.\n";
                return nullptr;
            }
        } else {
            // Device is offline or unauthorized: only load snapshot matching this exact serial
            std::string snapContent = AdbManager::loadSnapshot(snapPath);
            if (!snapContent.empty()) {
                diskStats = AdbManager::parseDiskStats(snapContent);
                if (diskStats.isValid && !cfg.quietMode) {
                    std::cerr << "\n[AllocSight ADB] Device '" << targetDev->serial << "' is currently " << targetDev->state << ".\n"
                              << "[AllocSight ADB] Loaded cached snapshot (" << humanBytes(diskStats.dataTotalBytes)
                              << " partition) for this device.\n"
                              << "[AllocSight ADB] (Tip: Unlock screen & authorize USB debugging to refresh live state.)\n\n";
                }
            }
            if (!diskStats.isValid) {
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
                return nullptr;
            }
        }

        if (!cfg.quietMode && targetDev->state == "device") {
            std::cerr << "[AllocSight] Connected to Android device '" << (targetDev->model.empty() ? targetDev->serial : targetDev->model)
                      << "' (" << targetDev->serial << ")\n"
                      << "[AllocSight] Querying kernel disk stats and package storage tables...\n";
        }

        // 5. Construct FsNode tree backed by NodeArena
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
        root->allocatedBytes   = usedBytes;
        root->logicalBytes     = usedBytes;

        if (outVol) {
            outVol->totalCapacity = diskStats.dataTotalBytes;
            outVol->freeBytes     = diskStats.dataFreeBytes;
            outVol->clusterBytes  = 4096;
            outVol->fileSystemName = "f2fs/ext4";
            outVol->isVolumeRoot = true;
        }

        auto makeDir = [&](FsNode* parent, const std::wstring& name, int64_t allocBytes, NodeDiagTag tag = NodeDiagTag::None) -> FsNode* {
            wchar_t* pName = rootArena->copyWideString(name.c_str(), name.size());
            FsNode* node = rootArena->create<FsNode>();
            node->kind = EntryKind::Directory;
            node->diagTag = tag;
            node->name = std::wstring_view(pName, name.size());
            node->allocatedBytes = allocBytes;
            node->logicalBytes = allocBytes;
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

        // Branch 1: App Private Data (/data/data/)
        FsNode* appDataDir = makeDir(root, L"[App Private Data (/data/data)]", diskStats.appDataBytes);

        std::vector<AdbAppInfo> sortedApps = diskStats.apps;
        std::sort(sortedApps.begin(), sortedApps.end(), [](const auto& a, const auto& b) {
            return a.dataBytes > b.dataBytes;
        });

        int64_t otherSmallData = 0;
        for (const auto& app : sortedApps) {
            if (app.dataBytes < 10LL * 1024 * 1024) {
                if (app.dataBytes > 0) otherSmallData += app.dataBytes;
                continue;
            }
            std::wstring appNameW = utf8ToWide(app.friendlyName) + L" [" + utf8ToWide(app.packageName) + L"]";
            FsNode* appNode = makeDir(appDataDir, appNameW, app.dataBytes, NodeDiagTag::AndroidAppData);

            int64_t userBytes = app.dataBytes - app.cacheBytes;
            if (userBytes > 0) {
                makeFile(appNode, L"UserData (Databases & App Storage)", userBytes);
            }
            if (app.cacheBytes > 0) {
                makeFile(appNode, L"Cache (Clearable App Cache)", app.cacheBytes, NodeDiagTag::AndroidAppCache);
            }
        }
        if (otherSmallData > 0) {
            makeFile(appDataDir, L"(Remaining Apps < 10 MB)", otherSmallData);
        }

        // Branch 2: Installed App Code (/data/app/)
        FsNode* appCodeDir = makeDir(root, L"[Installed App Binaries (/data/app)]", diskStats.appCodeBytes);
        std::vector<AdbAppInfo> sortedCode = diskStats.apps;
        std::sort(sortedCode.begin(), sortedCode.end(), [](const auto& a, const auto& b) {
            return a.codeBytes > b.codeBytes;
        });

        int64_t otherSmallCode = 0;
        for (const auto& app : sortedCode) {
            if (app.codeBytes < 50LL * 1024 * 1024) {
                if (app.codeBytes > 0) otherSmallCode += app.codeBytes;
                continue;
            }
            std::wstring appNameW = utf8ToWide(app.friendlyName) + L" (Base APK & ART Code)";
            makeFile(appCodeDir, appNameW, app.codeBytes);
        }
        if (otherSmallCode > 0) {
            makeFile(appCodeDir, L"(Remaining App Binaries < 50 MB)", otherSmallCode);
        }

        // Branch 3: Public Storage (/storage/emulated/0)
        int64_t publicTotal = diskStats.photosBytes + diskStats.videosBytes + diskStats.audioBytes + diskStats.downloadsBytes;
        FsNode* publicDir = makeDir(root, L"[Public User Storage (/sdcard)]", publicTotal);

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

        // Query public leftover files with actual byte sizes via stat
        std::string findOutput;
        std::wstring findSnapPath = AdbManager::getAdbFindSnapshotPath(targetDev->serial);
        if (targetDev->state == "device") {
            auto findRes = AdbManager::runAdb(serialArg +
                L" shell \"find /storage/emulated/0 -maxdepth 3 \\( -name '*.apk' -o -name '*.log*' -o -name '*.tmp' -o -name '*.dmp' \\) -exec stat -c '%s|%n' {} + 2>/dev/null\"", 10000);
            if (findRes.success && !findRes.output.empty()) {
                findOutput = findRes.output;
                AdbManager::saveSnapshot(findSnapPath, findOutput);
            }
        } else {
            findOutput = AdbManager::loadSnapshot(findSnapPath);
        }

        if (!findOutput.empty()) {
            FsNode* junkDir = makeDir(publicDir, L"[Detected Leftovers & Logs]", 0, NodeDiagTag::AndroidLeftover);
            std::istringstream fiss(findOutput);
            std::string entryLine;
            int countJunk = 0;
            while (std::getline(fiss, entryLine)) {
                while (!entryLine.empty() && (entryLine.back() == '\r' || entryLine.back() == ' ')) entryLine.pop_back();
                if (entryLine.empty() || entryLine.rfind("* daemon", 0) == 0 || entryLine.rfind("List of", 0) == 0) continue;

                int64_t fsize = 0;
                std::string fpath = entryLine;
                size_t bar = entryLine.find('|');
                if (bar != std::string::npos) {
                    int64_t parsedSz = 0;
                    if (parseInt64Safe(std::string_view(entryLine).substr(0, bar), parsedSz) && parsedSz >= 0) {
                        fsize = parsedSz;
                        fpath = entryLine.substr(bar + 1);
                    }
                }
                size_t slash = fpath.find_last_of('/');
                std::string fname = (slash != std::string::npos) ? fpath.substr(slash + 1) : fpath;
                if (fname.empty()) continue;
                makeFile(junkDir, utf8ToWide(fname), fsize, NodeDiagTag::AndroidLeftover);
                junkDir->allocatedBytes += fsize;
                junkDir->logicalBytes += fsize;
                if (++countJunk >= 40) break;
            }
        }

        // Branch 4: Safe Clearable Caches
        FsNode* cacheDir = makeDir(root, L"[Safe Clearable Caches]", diskStats.appCacheBytes, NodeDiagTag::AndroidAppCache);
        for (const auto& app : sortedApps) {
            if (app.cacheBytes < 10LL * 1024 * 1024) continue;
            std::wstring appNameW = utf8ToWide(app.friendlyName) + L" (App Cache)";
            makeFile(cacheDir, appNameW, app.cacheBytes, NodeDiagTag::AndroidAppCache);
        }

        // Branch 5: System & Other Partition Usage
        int64_t accounted = diskStats.appDataBytes + diskStats.appCodeBytes + publicTotal;
        int64_t sysBytes = (diskStats.otherBytes > 0)
            ? diskStats.otherBytes
            : ((diskStats.systemBytes > 0) ? diskStats.systemBytes : ((usedBytes > accounted) ? (usedBytes - accounted) : 0));
        if (sysBytes > 0) {
            makeFile(root, L"[System & OS Runtime Reserved]", sysBytes);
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
