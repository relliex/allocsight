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
#include <propidl.h>
#include <portabledevice.h>
#include <portabledeviceapi.h>
#include <portabledevicetypes.h>

#include "alloc_types.hpp"
#include "alloc_scanner.hpp"
#include <vector>
#include <string>
#include <string_view>
#include <memory>
#include <deque>
#include <iostream>
#include <iomanip>
#include <chrono>
#include <algorithm>

namespace allocsight {

// Forward declaration
class WpdManager;

// RAII COM apartment guard; automatically calls CoUninitialize() when initialized by this scope
struct ComScope {
    bool shouldUninit = false;
    explicit ComScope(DWORD coinit = COINIT_MULTITHREADED) {
        HRESULT hr = CoInitializeEx(nullptr, coinit);
        shouldUninit = (hr == S_OK || hr == S_FALSE);
    }
    ~ComScope() {
        if (shouldUninit) {
            CoUninitialize();
        }
    }
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;
};

// Lightweight COM pointer wrapper for automatic Release()
template <typename T>
class ComPtr {
    T* ptr_ = nullptr;
public:
    ComPtr() = default;
    ComPtr(T* p) : ptr_(p) {}
    ~ComPtr() { reset(); }
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    ComPtr(ComPtr&& o) noexcept : ptr_(o.ptr_) { o.ptr_ = nullptr; }
    ComPtr& operator=(ComPtr&& o) noexcept {
        if (this != &o) {
            reset();
            ptr_ = o.ptr_;
            o.ptr_ = nullptr;
        }
        return *this;
    }
    T* get() const { return ptr_; }
    T* operator->() const { return ptr_; }
    T** operator&() { reset(); return &ptr_; }
    operator bool() const { return ptr_ != nullptr; }
    void reset() {
        if (ptr_) {
            ptr_->Release();
            ptr_ = nullptr;
        }
    }
};

struct WpdStorageInfo {
    std::wstring objectId;
    std::wstring name;
    int64_t totalBytes = 0;
    int64_t freeBytes  = 0;
};

struct WpdDeviceInfo {
    uint32_t index = 0;
    std::wstring deviceId;
    std::wstring friendlyName;
    std::wstring manufacturer;
    std::wstring description;
    std::vector<WpdStorageInfo> storages;
};

class WpdManager {
public:
    static ComPtr<IPortableDeviceValues> makeClientInfo() {
        ComPtr<IPortableDeviceValues> pClientInfo;
        if (SUCCEEDED(CoCreateInstance(CLSID_PortableDeviceValues, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pClientInfo)))) {
            pClientInfo->SetStringValue(WPD_CLIENT_NAME, L"AllocSight");
            pClientInfo->SetUnsignedIntegerValue(WPD_CLIENT_MAJOR_VERSION, 1);
            pClientInfo->SetUnsignedIntegerValue(WPD_CLIENT_MINOR_VERSION, 1);
            pClientInfo->SetUnsignedIntegerValue(WPD_CLIENT_REVISION, 3);
        }
        return pClientInfo;
    }

    static ComPtr<IPortableDeviceKeyCollection> makeStorageKeyCollection() {
        ComPtr<IPortableDeviceKeyCollection> pKeys;
        if (SUCCEEDED(CoCreateInstance(CLSID_PortableDeviceKeyCollection, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pKeys)))) {
            pKeys->Add(WPD_OBJECT_NAME);
            pKeys->Add(WPD_OBJECT_ORIGINAL_FILE_NAME);
            pKeys->Add(WPD_OBJECT_CONTENT_TYPE);
            pKeys->Add(WPD_FUNCTIONAL_OBJECT_CATEGORY);
            pKeys->Add(WPD_STORAGE_DESCRIPTION);
            pKeys->Add(WPD_STORAGE_CAPACITY);
            pKeys->Add(WPD_STORAGE_FREE_SPACE_IN_BYTES);
        }
        return pKeys;
    }

    static ComPtr<IPortableDeviceKeyCollection> makeObjectKeyCollection() {
        ComPtr<IPortableDeviceKeyCollection> pKeys;
        if (SUCCEEDED(CoCreateInstance(CLSID_PortableDeviceKeyCollection, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pKeys)))) {
            pKeys->Add(WPD_OBJECT_NAME);
            pKeys->Add(WPD_OBJECT_ORIGINAL_FILE_NAME);
            pKeys->Add(WPD_OBJECT_CONTENT_TYPE);
            pKeys->Add(WPD_OBJECT_SIZE);
            pKeys->Add(WPD_OBJECT_DATE_MODIFIED);
        }
        return pKeys;
    }

    static std::vector<WpdDeviceInfo> enumerateDevices() {
        std::vector<WpdDeviceInfo> result;
        ComScope com;

        ComPtr<IPortableDeviceManager> pMgr;
        if (FAILED(CoCreateInstance(CLSID_PortableDeviceManager, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pMgr))) || !pMgr) {
            return result;
        }

        // Force PnP device list refresh to detect freshly plugged or mode-switched phones
        pMgr->RefreshDeviceList();

        DWORD devCount = 0;
        if (FAILED(pMgr->GetDevices(nullptr, &devCount)) || devCount == 0) {
            return result;
        }

        std::vector<PWSTR> devIDs(devCount, nullptr);
        if (FAILED(pMgr->GetDevices(devIDs.data(), &devCount))) {
            return result;
        }

        auto clientInfo = makeClientInfo();
        auto pStorageKeys = makeStorageKeyCollection();

        for (DWORD i = 0; i < devCount; ++i) {
            if (!devIDs[i]) continue;
            WpdDeviceInfo info;
            info.index = i;
            info.deviceId = devIDs[i];

            DWORD len = 0;
            if (SUCCEEDED(pMgr->GetDeviceFriendlyName(devIDs[i], nullptr, &len)) && len > 0) {
                std::wstring name(len, L'\0');
                if (SUCCEEDED(pMgr->GetDeviceFriendlyName(devIDs[i], name.data(), &len))) {
                    while (!name.empty() && name.back() == L'\0') name.pop_back();
                    info.friendlyName = name;
                }
            }
            if (info.friendlyName.empty()) {
                info.friendlyName = L"Portable Device " + std::to_wstring(i);
            }

            len = 0;
            if (SUCCEEDED(pMgr->GetDeviceManufacturer(devIDs[i], nullptr, &len)) && len > 0) {
                std::wstring mfg(len, L'\0');
                if (SUCCEEDED(pMgr->GetDeviceManufacturer(devIDs[i], mfg.data(), &len))) {
                    while (!mfg.empty() && mfg.back() == L'\0') mfg.pop_back();
                    info.manufacturer = mfg;
                }
            }

            len = 0;
            if (SUCCEEDED(pMgr->GetDeviceDescription(devIDs[i], nullptr, &len)) && len > 0) {
                std::wstring desc(len, L'\0');
                if (SUCCEEDED(pMgr->GetDeviceDescription(devIDs[i], desc.data(), &len))) {
                    while (!desc.empty() && desc.back() == L'\0') desc.pop_back();
                    info.description = desc;
                }
            }

            // Probe storages on this device
            ComPtr<IPortableDevice> pDev;
            if (SUCCEEDED(CoCreateInstance(CLSID_PortableDeviceFTM, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pDev))) && pDev) {
                if (SUCCEEDED(pDev->Open(devIDs[i], clientInfo.get()))) {
                    ComPtr<IPortableDeviceContent> pContent;
                    if (SUCCEEDED(pDev->Content(&pContent)) && pContent) {
                        ComPtr<IPortableDeviceProperties> pProps;
                        pContent->Properties(&pProps);

                        ComPtr<IEnumPortableDeviceObjectIDs> pEnum;
                        if (SUCCEEDED(pContent->EnumObjects(0, WPD_DEVICE_OBJECT_ID, nullptr, &pEnum)) && pEnum) {
                            LPWSTR objIds[32];
                            DWORD fetched = 0;
                            // Note: In COM, Next() returns S_FALSE when fetched < requested count, so we check SUCCEEDED and fetched > 0
                            while (SUCCEEDED(pEnum->Next(32, objIds, &fetched)) && fetched > 0) {
                                for (DWORD j = 0; j < fetched; ++j) {
                                    if (pProps) {
                                        ComPtr<IPortableDeviceValues> pVals;
                                        HRESULT hrVal = pProps->GetValues(objIds[j], pStorageKeys.get(), &pVals);
                                        if (FAILED(hrVal) || !pVals) {
                                            pProps->GetValues(objIds[j], nullptr, &pVals);
                                        }
                                        if (pVals) {
                                            GUID ct{}, fcat{};
                                            pVals->GetGuidValue(WPD_OBJECT_CONTENT_TYPE, &ct);
                                            pVals->GetGuidValue(WPD_FUNCTIONAL_OBJECT_CATEGORY, &fcat);
                                            ULONGLONG cap = 0, freeSpace = 0;
                                            pVals->GetUnsignedLargeIntegerValue(WPD_STORAGE_CAPACITY, &cap);
                                            pVals->GetUnsignedLargeIntegerValue(WPD_STORAGE_FREE_SPACE_IN_BYTES, &freeSpace);

                                            bool isStorageOrFolder = IsEqualGUID(fcat, WPD_FUNCTIONAL_CATEGORY_STORAGE) ||
                                                                    IsEqualGUID(ct, WPD_CONTENT_TYPE_FUNCTIONAL_OBJECT) ||
                                                                    IsEqualGUID(ct, WPD_CONTENT_TYPE_FOLDER) ||
                                                                    (cap > 0);
                                            if (isStorageOrFolder) {
                                                LPWSTR sName = nullptr;
                                                std::wstring strName;
                                                if (SUCCEEDED(pVals->GetStringValue(WPD_OBJECT_NAME, &sName)) && sName && *sName) {
                                                    strName = sName;
                                                    CoTaskMemFree(sName);
                                                    sName = nullptr;
                                                } else if (SUCCEEDED(pVals->GetStringValue(WPD_STORAGE_DESCRIPTION, &sName)) && sName && *sName) {
                                                    strName = sName;
                                                    CoTaskMemFree(sName);
                                                    sName = nullptr;
                                                } else if (SUCCEEDED(pVals->GetStringValue(WPD_OBJECT_ORIGINAL_FILE_NAME, &sName)) && sName && *sName) {
                                                    strName = sName;
                                                    CoTaskMemFree(sName);
                                                    sName = nullptr;
                                                }
                                                if (strName.empty()) {
                                                    strName = L"Storage " + std::to_wstring(info.storages.size() + 1);
                                                }

                                                WpdStorageInfo si;
                                                si.objectId = objIds[j];
                                                si.name = strName;
                                                si.totalBytes = static_cast<int64_t>(cap);
                                                si.freeBytes  = static_cast<int64_t>(freeSpace);
                                                info.storages.push_back(std::move(si));
                                            }
                                        }
                                    }
                                    CoTaskMemFree(objIds[j]);
                                }
                            }
                        }
                    }
                }
            }

            CoTaskMemFree(devIDs[i]);
            result.push_back(std::move(info));
        }

        return result;
    }

    static bool hasMatchingDeviceOrStorage(std::wstring_view seg) {
        if (seg.empty()) return false;
        auto devs = enumerateDevices();
        std::wstring lowSeg = wideLower(seg);
        for (const auto& d : devs) {
            if (wideLower(d.friendlyName) == lowSeg ||
                wideLower(d.friendlyName).find(lowSeg) != std::wstring::npos) {
                return true;
            }
            for (const auto& st : d.storages) {
                if (wideLower(st.name) == lowSeg) return true;
            }
        }
        return false;
    }

    static void renderWpdDrivesText(std::ostream& out) {
        auto devices = enumerateDevices();
        out << "\nPortable & Non-Local Devices (WPD / MTP):\n";
        out << "-----------------------------------------------------------------------------------------\n";
        out << "Device ID   Device Name / Model      Storage Area       Capacity      Free Space    Usage\n";
        out << "----------  -----------------------  -----------------  ------------  ------------  ---------\n";

        if (devices.empty()) {
            out << "No portable (WPD/MTP) devices currently detected.\n";
            out << "Ensure your mobile device is connected via USB and set to 'File Transfer / MTP' mode.\n";
            out << "-----------------------------------------------------------------------------------------\n";
            return;
        }

        for (const auto& dev : devices) {
            std::string devTag = "wpd:" + std::to_string(dev.index);
            std::string devName = wideToUtf8(dev.friendlyName);
            if (devName.size() > 23) devName = devName.substr(0, 20) + "...";

            if (dev.storages.empty()) {
                char line[200];
                std::snprintf(line, sizeof(line), "%-10s  %-23s  %-17s  %12s  %12s  %s\n",
                    devTag.c_str(), devName.c_str(), "(Check Phone Unlock)", "N/A", "N/A", "N/A");
                out << line;
            } else {
                for (size_t si = 0; si < dev.storages.size(); ++si) {
                    const auto& st = dev.storages[si];
                    std::string stName = wideToUtf8(st.name);
                    if (stName.size() > 17) stName = stName.substr(0, 14) + "...";
                    double pct = (st.totalBytes > 0) ? (static_cast<double>(st.totalBytes - st.freeBytes) * 100.0 / static_cast<double>(st.totalBytes)) : 0.0;
                    char pctBuf[16];
                    if (st.totalBytes > 0) {
                        std::snprintf(pctBuf, sizeof(pctBuf), "%5.1f%%", pct);
                    } else {
                        std::snprintf(pctBuf, sizeof(pctBuf), "N/A");
                    }

                    char line[200];
                    std::string tag = (si == 0) ? devTag : "";
                    std::string dname = (si == 0) ? devName : "";
                    std::snprintf(line, sizeof(line), "%-10s  %-23s  %-17s  %12s  %12s  %s\n",
                        tag.c_str(),
                        dname.c_str(),
                        stName.c_str(),
                        st.totalBytes > 0 ? humanBytes(st.totalBytes).c_str() : "N/A",
                        st.totalBytes > 0 ? humanBytes(st.freeBytes).c_str() : "N/A",
                        pctBuf
                    );
                    out << line;
                }
            }
        }
        out << "-----------------------------------------------------------------------------------------\n";
        out << "* To scan a portable device, run: allocsight tree \"wpd:0\" --unlocaldisk\n";
    }

    static void renderWpdDrivesJson(std::ostream& out) {
        auto devices = enumerateDevices();
        out << "  \"portableDevices\": [\n";
        for (size_t di = 0; di < devices.size(); ++di) {
            const auto& dev = devices[di];
            out << "    {\n";
            out << "      \"id\": \"wpd:" << dev.index << "\",\n";
            out << "      \"name\": \"" << escapeJson(wideToUtf8(dev.friendlyName)) << "\",\n";
            out << "      \"manufacturer\": \"" << escapeJson(wideToUtf8(dev.manufacturer)) << "\",\n";
            out << "      \"description\": \"" << escapeJson(wideToUtf8(dev.description)) << "\",\n";
            out << "      \"storages\": [\n";
            for (size_t si = 0; si < dev.storages.size(); ++si) {
                const auto& st = dev.storages[si];
                int64_t used = (st.totalBytes > st.freeBytes) ? (st.totalBytes - st.freeBytes) : 0;
                double pct = (st.totalBytes > 0) ? (static_cast<double>(used) * 100.0 / static_cast<double>(st.totalBytes)) : 0.0;
                out << "        {\"name\": \"" << escapeJson(wideToUtf8(st.name)) << "\""
                    << ", \"totalBytes\": " << st.totalBytes
                    << ", \"totalFormatted\": \"" << humanBytes(st.totalBytes) << "\""
                    << ", \"freeBytes\": " << st.freeBytes
                    << ", \"freeFormatted\": \"" << humanBytes(st.freeBytes) << "\""
                    << ", \"usedBytes\": " << used
                    << ", \"usedFormatted\": \"" << humanBytes(used) << "\""
                    << ", \"usedPercent\": " << std::fixed << std::setprecision(1) << pct << "}"
                    << (si + 1 < dev.storages.size() ? "," : "") << "\n";
            }
            out << "      ]\n";
            out << "    }" << (di + 1 < devices.size() ? "," : "") << "\n";
        }
        out << "  ]\n";
    }
};

// Check if a path specifies a WPD / MTP portable device (e.g., "wpd:0", "wpd:Phone\DCIM", "This PC\Phone\Internal Storage")
inline bool isWpdTarget(std::wstring_view p) {
    while (!p.empty() && (p.front() == L' ' || p.front() == L'"' || p.front() == L'\'')) {
        p.remove_prefix(1);
    }
    while (!p.empty() && (p.back() == L' ' || p.back() == L'"' || p.back() == L'\'')) {
        p.remove_suffix(1);
    }
    if (p.empty()) return false;

    // 1. Explicit wpd: prefix
    if (p.size() >= 4) {
        if ((p[0] == L'w' || p[0] == L'W') &&
            (p[1] == L'p' || p[1] == L'P') &&
            (p[2] == L'd' || p[2] == L'D') &&
            (p[3] == L':')) {
            return true;
        }
    }

    // 2. Windows Explorer Shell "This PC" / "此电脑" / "计算机" / "我的电脑" prefix
    if (p.rfind(L"此电脑\\", 0) == 0 || p.rfind(L"此电脑/", 0) == 0 || p == L"此电脑" ||
        p.rfind(L"This PC\\", 0) == 0 || p.rfind(L"This PC/", 0) == 0 || p == L"This PC" ||
        p.rfind(L"计算机\\", 0) == 0 || p.rfind(L"计算机/", 0) == 0 || p == L"计算机" ||
        p.rfind(L"我的电脑\\", 0) == 0 || p.rfind(L"我的电脑/", 0) == 0 || p == L"我的电脑" ||
        p.rfind(L"::{20D04FE0-3AEA-1069-A2D8-08002B30309D}", 0) == 0 ||
        p.rfind(L"\\\\?\\usb#", 0) == 0) {
        return true;
    }

    // 3. Local drive paths (e.g. C:\) or UNC paths (\\server\share) are NOT portable targets
    if (p.size() >= 2 && p[1] == L':') {
        return false;
    }
    if (p.rfind(L"\\\\", 0) == 0) {
        return false;
    }

    // 4. Check if first segment matches any detected portable device or storage
    std::wstring_view firstSeg = p;
    size_t sl = firstSeg.find_first_of(L"/\\");
    if (sl != std::wstring_view::npos) firstSeg = firstSeg.substr(0, sl);
    return WpdManager::hasMatchingDeviceOrStorage(firstSeg);
}

class WpdScanner {
private:
    struct FolderQueueItem {
        std::wstring objectId;
        FsNode* dirNode = nullptr;
        int depth = 0;
    };

    static bool isContainerContentType(const GUID& ct) {
        return IsEqualGUID(ct, WPD_CONTENT_TYPE_FOLDER) ||
               IsEqualGUID(ct, WPD_CONTENT_TYPE_FUNCTIONAL_OBJECT) ||
               IsEqualGUID(ct, WPD_CONTENT_TYPE_IMAGE_ALBUM) ||
               IsEqualGUID(ct, WPD_CONTENT_TYPE_VIDEO_ALBUM) ||
               IsEqualGUID(ct, WPD_CONTENT_TYPE_AUDIO_ALBUM) ||
               IsEqualGUID(ct, WPD_CONTENT_TYPE_MIXED_CONTENT_ALBUM);
    }

public:
    static FsNodePtr scan(const std::wstring& target,
                          const ScanConfig& cfg,
                          ScanTelemetry& telemetry,
                          VolumeMetrics* volMetrics) {
        ComScope com;

        // 1. Parse target "wpd:<selector>[\subpath]" or "此电脑\<dev>[\<subpath>]"
        std::wstring clean = target;
        while (!clean.empty() && (clean.front() == L' ' || clean.front() == L'"' || clean.front() == L'\'')) {
            clean.erase(clean.begin());
        }
        while (!clean.empty() && (clean.back() == L' ' || clean.back() == L'"' || clean.back() == L'\'')) {
            clean.pop_back();
        }

        std::wstring rest = clean;
        if (rest.size() >= 4 && (rest.substr(0, 4) == L"wpd:" || rest.substr(0, 4) == L"WPD:")) {
            rest = rest.substr(4);
        } else if (rest.rfind(L"此电脑\\", 0) == 0 || rest.rfind(L"此电脑/", 0) == 0) {
            rest = rest.substr(4);
        } else if (rest == L"此电脑") {
            rest.clear();
        } else if (rest.rfind(L"This PC\\", 0) == 0 || rest.rfind(L"This PC/", 0) == 0) {
            rest = rest.substr(8);
        } else if (rest == L"This PC") {
            rest.clear();
        } else if (rest.rfind(L"计算机\\", 0) == 0 || rest.rfind(L"计算机/", 0) == 0) {
            rest = rest.substr(4);
        } else if (rest == L"计算机") {
            rest.clear();
        } else if (rest.rfind(L"我的电脑\\", 0) == 0 || rest.rfind(L"我的电脑/", 0) == 0) {
            rest = rest.substr(5);
        } else if (rest == L"我的电脑") {
            rest.clear();
        } else if (rest.rfind(L"::{20D04FE0-3AEA-1069-A2D8-08002B30309D}\\", 0) == 0) {
            rest = rest.substr(40);
        }

        while (!rest.empty() && (rest.front() == L'/' || rest.front() == L'\\')) rest.erase(rest.begin());

        auto devices = WpdManager::enumerateDevices();
        if (devices.empty()) {
            std::cerr << "[ERROR] No portable (WPD/MTP) devices found.\n"
                      << "Please connect your mobile device via USB and ensure it is in 'File Transfer / MTP' mode.\n";
            return nullptr;
        }

        const WpdDeviceInfo* targetDev = nullptr;
        std::wstring subPath;

        size_t slashPos = rest.find_first_of(L"/\\");
        std::wstring firstSeg = (slashPos != std::wstring::npos) ? rest.substr(0, slashPos) : rest;
        std::wstring remainingSegs = (slashPos != std::wstring::npos) ? rest.substr(slashPos + 1) : L"";

        bool isIndex = !firstSeg.empty();
        for (wchar_t c : firstSeg) {
            if (c < L'0' || c > L'9') { isIndex = false; break; }
        }

        if (isIndex) {
            int64_t parsedIdx = -1;
            if (parseInt64Safe(wideToUtf8(firstSeg), parsedIdx) &&
                parsedIdx >= 0 &&
                static_cast<size_t>(parsedIdx) < devices.size()) {
                targetDev = &devices[static_cast<size_t>(parsedIdx)];
                subPath = remainingSegs;
            }
        } else if (!firstSeg.empty()) {
            std::wstring lowSeg = wideLower(firstSeg);
            for (const auto& d : devices) {
                if (wideLower(d.friendlyName) == lowSeg ||
                    wideLower(d.friendlyName).find(lowSeg) != std::wstring::npos ||
                    wideLower(d.description).find(lowSeg) != std::wstring::npos) {
                    targetDev = &d;
                    subPath = remainingSegs;
                    break;
                }
            }
        }

        if (!targetDev && devices.size() == 1) {
            // Sole device connected: target might be whole device or start directly with a storage/folder
            targetDev = &devices[0];
            subPath = rest;
        }

        if (!targetDev) {
            std::cerr << "[ERROR] Portable device '" << wideToUtf8(firstSeg) << "' not found.\n";
            std::cerr << "Connected portable devices:\n";
            for (const auto& d : devices) {
                std::cerr << "  [" << d.index << "] " << wideToUtf8(d.friendlyName) << "\n";
            }
            std::cerr << "Example: allocsight tree \"wpd:0\" --unlocaldisk\n";
            return nullptr;
        }

        // 2. Open the device
        ComPtr<IPortableDevice> pDev;
        if (FAILED(CoCreateInstance(CLSID_PortableDeviceFTM, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pDev))) || !pDev) {
            std::cerr << "[ERROR] Failed to initialize PortableDevice COM object.\n";
            return nullptr;
        }

        auto clientInfo = WpdManager::makeClientInfo();
        if (FAILED(pDev->Open(targetDev->deviceId.c_str(), clientInfo.get()))) {
            std::cerr << "[ERROR] Cannot open connection to device: " << wideToUtf8(targetDev->friendlyName) << "\n"
                      << "Please unlock your phone screen and grant USB file transfer permission.\n";
            return nullptr;
        }

        ComPtr<IPortableDeviceContent> pContent;
        if (FAILED(pDev->Content(&pContent)) || !pContent) {
            std::cerr << "[ERROR] Failed to access device content interface.\n";
            return nullptr;
        }

        ComPtr<IPortableDeviceProperties> pProps;
        pContent->Properties(&pProps);
        if (!pProps) {
            std::cerr << "[ERROR] Failed to access device properties interface.\n";
            return nullptr;
        }

        auto pObjKeys = WpdManager::makeObjectKeyCollection();

        // 3. Setup root node and arena
        auto rootArena = std::make_unique<NodeArena>();
        NodeArena& arena = *rootArena;
        FsNode* root = arena.create<FsNode>();

        std::wstring rootDisplayName = L"[wpd:" + std::to_wstring(targetDev->index) + L"] " + targetDev->friendlyName;
        if (!subPath.empty()) {
            rootDisplayName += L"\\" + subPath;
        }

        wchar_t* rBuf = arena.copyWideString(rootDisplayName.c_str(), rootDisplayName.size());
        root->kind = EntryKind::Volume;
        root->name = std::wstring_view(rBuf, rootDisplayName.size());

        if (volMetrics) {
            volMetrics->fileSystemName = "MTP/WPD";
            volMetrics->clusterBytes = 4096;
            int64_t totalCap = 0, freeCap = 0;
            for (const auto& st : targetDev->storages) {
                totalCap += st.totalBytes;
                freeCap += st.freeBytes;
            }
            volMetrics->totalCapacity = totalCap;
            volMetrics->freeBytes = freeCap;
            volMetrics->isVolumeRoot = subPath.empty();
            root->volumeTotalBytes = totalCap;
            root->volumeFreeBytes = freeCap;
        }

        // 4. Resolve starting items
        std::deque<FolderQueueItem> queue;

        if (subPath.empty()) {
            // Whole device scan
            if (targetDev->storages.size() == 1) {
                // If sole storage, start traversal directly from that storage to flatten unnecessary wrapper
                queue.push_back({ targetDev->storages[0].objectId, root, 0 });
            } else if (targetDev->storages.size() > 1) {
                // Multiple storages (e.g. Internal storage + SD Card) -> add each storage as a directory node
                std::vector<FsNode*> storageNodes;
                for (const auto& st : targetDev->storages) {
                    wchar_t* sBuf = arena.copyWideString(st.name.c_str(), st.name.size());
                    FsNode* stNode = arena.create<FsNode>();
                    stNode->kind = EntryKind::Directory;
                    stNode->name = std::wstring_view(sBuf, st.name.size());
                    stNode->logicalBytes = 0;
                    stNode->allocatedBytes = 0;
                    stNode->parent = root;
                    storageNodes.push_back(stNode);
                    telemetry.dirsCount.fetch_add(1, std::memory_order_relaxed);
                    queue.push_back({ st.objectId, stNode, 1 });
                }
                if (!storageNodes.empty()) {
                    FsNode** ptrArray = arena.allocNodePointers(storageNodes.size());
                    std::memcpy(ptrArray, storageNodes.data(), storageNodes.size() * sizeof(FsNode*));
                    root->children.assignFromArena(ptrArray, static_cast<uint32_t>(storageNodes.size()));
                }
            } else {
                // Fallback: no probed storages, try starting from DEVICE object ID
                queue.push_back({ WPD_DEVICE_OBJECT_ID, root, 0 });
            }
        } else {
            // Specific subpath requested
            std::vector<std::wstring> segs;
            std::wstring cur;
            for (wchar_t c : subPath) {
                if (c == L'/' || c == L'\\') {
                    if (!cur.empty()) { segs.push_back(cur); cur.clear(); }
                } else {
                    cur += c;
                }
            }
            if (!cur.empty()) segs.push_back(cur);

            std::wstring currentObj;
            bool found = false;

            // Direct match: does the first segment match one of the device's storage names (e.g. "内部存储")?
            if (!segs.empty()) {
                std::wstring lowSeg0 = wideLower(segs[0]);
                for (const auto& st : targetDev->storages) {
                    if (wideLower(st.name) == lowSeg0 || wideLower(st.objectId) == lowSeg0) {
                        if (segs.size() == 1) {
                            currentObj = st.objectId;
                            found = true;
                            break;
                        } else {
                            // Search remaining segments starting from this storage
                            std::wstring testCurrent = st.objectId;
                            bool branchMatched = true;
                            for (size_t si = 1; si < segs.size(); ++si) {
                                const auto& targetSeg = segs[si];
                                std::wstring lowTarget = wideLower(targetSeg);
                                bool segFound = false;

                                ComPtr<IEnumPortableDeviceObjectIDs> pEnum;
                                if (SUCCEEDED(pContent->EnumObjects(0, testCurrent.c_str(), nullptr, &pEnum)) && pEnum) {
                                    LPWSTR objIds[64];
                                    DWORD fetched = 0;
                                    while (!segFound && SUCCEEDED(pEnum->Next(64, objIds, &fetched)) && fetched > 0) {
                                        for (DWORD k = 0; k < fetched; ++k) {
                                            if (!segFound) {
                                                ComPtr<IPortableDeviceValues> pVals;
                                                HRESULT hrVal = pProps->GetValues(objIds[k], pObjKeys.get(), &pVals);
                                                if (FAILED(hrVal) || !pVals) pProps->GetValues(objIds[k], nullptr, &pVals);
                                                if (pVals) {
                                                    LPWSTR sName = nullptr;
                                                    if (SUCCEEDED(pVals->GetStringValue(WPD_OBJECT_ORIGINAL_FILE_NAME, &sName)) && sName) {
                                                        if (wideLower(sName) == lowTarget) {
                                                            testCurrent = objIds[k];
                                                            segFound = true;
                                                        }
                                                        CoTaskMemFree(sName);
                                                    }
                                                    if (!segFound && SUCCEEDED(pVals->GetStringValue(WPD_OBJECT_NAME, &sName)) && sName) {
                                                        if (wideLower(sName) == lowTarget) {
                                                            testCurrent = objIds[k];
                                                            segFound = true;
                                                        }
                                                        CoTaskMemFree(sName);
                                                    }
                                                }
                                            }
                                            CoTaskMemFree(objIds[k]);
                                        }
                                    }
                                }

                                if (!segFound) {
                                    branchMatched = false;
                                    break;
                                }
                            }

                            if (branchMatched) {
                                currentObj = testCurrent;
                                found = true;
                                break;
                            }
                        }
                    }
                }
            }

            if (!found) {
                // Determine root candidate containers to search from
                std::vector<std::wstring> candidates;
                if (!targetDev->storages.empty()) {
                    for (const auto& st : targetDev->storages) {
                        candidates.push_back(st.objectId);
                    }
                } else {
                    candidates.push_back(WPD_DEVICE_OBJECT_ID);
                }

                for (const auto& cand : candidates) {
                    std::wstring testCurrent = cand;
                    bool branchMatched = true;

                    for (size_t si = 0; si < segs.size(); ++si) {
                        const auto& targetSeg = segs[si];
                        std::wstring lowTarget = wideLower(targetSeg);
                        bool segFound = false;

                        ComPtr<IEnumPortableDeviceObjectIDs> pEnum;
                        if (SUCCEEDED(pContent->EnumObjects(0, testCurrent.c_str(), nullptr, &pEnum)) && pEnum) {
                            LPWSTR objIds[64];
                            DWORD fetched = 0;
                            while (!segFound && SUCCEEDED(pEnum->Next(64, objIds, &fetched)) && fetched > 0) {
                                for (DWORD k = 0; k < fetched; ++k) {
                                    if (!segFound) {
                                        ComPtr<IPortableDeviceValues> pVals;
                                        HRESULT hrVal = pProps->GetValues(objIds[k], pObjKeys.get(), &pVals);
                                        if (FAILED(hrVal) || !pVals) {
                                            pProps->GetValues(objIds[k], nullptr, &pVals);
                                        }
                                        if (pVals) {
                                            LPWSTR sName = nullptr;
                                            if (SUCCEEDED(pVals->GetStringValue(WPD_OBJECT_ORIGINAL_FILE_NAME, &sName)) && sName) {
                                                if (wideLower(sName) == lowTarget) {
                                                    testCurrent = objIds[k];
                                                    segFound = true;
                                                }
                                                CoTaskMemFree(sName);
                                            }
                                            if (!segFound && SUCCEEDED(pVals->GetStringValue(WPD_OBJECT_NAME, &sName)) && sName) {
                                                if (wideLower(sName) == lowTarget) {
                                                    testCurrent = objIds[k];
                                                    segFound = true;
                                                }
                                                CoTaskMemFree(sName);
                                            }
                                        }
                                    }
                                    CoTaskMemFree(objIds[k]);
                                }
                            }
                        }

                        if (!segFound) {
                            branchMatched = false;
                            break;
                        }
                    }

                    if (branchMatched) {
                        currentObj = testCurrent;
                        found = true;
                        break;
                    }
                }
            }

            if (!found) {
                std::cerr << "[ERROR] Subfolder '" << wideToUtf8(subPath) << "' not found on device '" << wideToUtf8(targetDev->friendlyName) << "'.\n";
                return nullptr;
            }

            queue.push_back({ currentObj, root, 0 });
        }

        // 5. Breadth-First-Search queue traversal
        bool isInteractive = (!cfg.quietMode && _isatty(_fileno(stderr)) != 0);
        if (isInteractive) {
            HANDLE hErr = GetStdHandle(STD_ERROR_HANDLE);
            DWORD mode = 0;
            if (GetConsoleMode(hErr, &mode)) {
                SetConsoleMode(hErr, mode | 0x0004 /* ENABLE_VIRTUAL_TERMINAL_PROCESSING */);
            }
        } else if (!cfg.quietMode) {
            std::fprintf(stderr, "[AllocSight] Connecting to portable device '%s' and starting scan...\n",
                wideToUtf8(targetDev->friendlyName).c_str());
            std::fflush(stderr);
        }
        auto lastTickerTime = std::chrono::steady_clock::now();

        while (!queue.empty()) {
            if (g_cancelRequested.load(std::memory_order_relaxed)) {
                telemetry.wasCancelled.store(true, std::memory_order_relaxed);
                break;
            }

            FolderQueueItem item = std::move(queue.front());
            queue.pop_front();

            ComPtr<IEnumPortableDeviceObjectIDs> pEnum;
            if (FAILED(pContent->EnumObjects(0, item.objectId.c_str(), nullptr, &pEnum)) || !pEnum) {
                continue;
            }

            std::vector<FsNode*> childrenNodes;
            LPWSTR objIds[64];
            DWORD fetched = 0;

            // In COM, Next() returns S_FALSE when fetched < 64 (reaching end of folder), so check SUCCEEDED and fetched > 0
            while (SUCCEEDED(pEnum->Next(64, objIds, &fetched)) && fetched > 0) {
                if (g_cancelRequested.load(std::memory_order_relaxed)) {
                    for (DWORD k = 0; k < fetched; ++k) CoTaskMemFree(objIds[k]);
                    break;
                }

                for (DWORD k = 0; k < fetched; ++k) {
                    ComPtr<IPortableDeviceValues> pVals;
                    HRESULT hrVal = pProps->GetValues(objIds[k], pObjKeys.get(), &pVals);
                    if (FAILED(hrVal) || !pVals) {
                        pProps->GetValues(objIds[k], nullptr, &pVals);
                    }
                    if (pVals) {
                        GUID ct{};
                        pVals->GetGuidValue(WPD_OBJECT_CONTENT_TYPE, &ct);
                        bool isContainer = isContainerContentType(ct);

                        std::wstring objName;
                        LPWSTR sName = nullptr;
                        if (SUCCEEDED(pVals->GetStringValue(WPD_OBJECT_ORIGINAL_FILE_NAME, &sName)) && sName && *sName) {
                            objName = sName;
                            CoTaskMemFree(sName);
                            sName = nullptr;
                        } else if (SUCCEEDED(pVals->GetStringValue(WPD_OBJECT_NAME, &sName)) && sName && *sName) {
                            objName = sName;
                            CoTaskMemFree(sName);
                            sName = nullptr;
                        }
                        if (objName.empty()) {
                            objName = L"Item_" + std::wstring(objIds[k]);
                        }

                        ULONGLONG objSize = 0;
                        pVals->GetUnsignedLargeIntegerValue(WPD_OBJECT_SIZE, &objSize);

                        PROPVARIANT pvMod{};
                        PropVariantInit(&pvMod);
                        FILETIME ftMod{};
                        if (SUCCEEDED(pVals->GetValue(WPD_OBJECT_DATE_MODIFIED, &pvMod))) {
                            if (pvMod.vt == VT_DATE) {
                                SYSTEMTIME st{};
                                if (VariantTimeToSystemTime(pvMod.date, &st)) {
                                    SystemTimeToFileTime(&st, &ftMod);
                                }
                            } else if (pvMod.vt == VT_FILETIME) {
                                ftMod = pvMod.filetime;
                            }
                            PropVariantClear(&pvMod);
                        }

                        wchar_t* nameBuf = arena.copyWideString(objName.c_str(), objName.size());
                        FsNode* childNode = arena.create<FsNode>();
                        childNode->kind = isContainer ? EntryKind::Directory : EntryKind::RegularFile;
                        childNode->name = std::wstring_view(nameBuf, objName.size());
                        childNode->logicalBytes = isContainer ? 0 : static_cast<int64_t>(objSize);
                        childNode->allocatedBytes = childNode->logicalBytes;
                        childNode->modifiedAt = ftMod;
                        childNode->parent = item.dirNode;

                        childrenNodes.push_back(childNode);

                        if (isContainer) {
                            telemetry.dirsCount.fetch_add(1, std::memory_order_relaxed);
                            if (cfg.maxScanDepth < 0 || item.depth + 1 < cfg.maxScanDepth) {
                                queue.push_back({ objIds[k], childNode, item.depth + 1 });
                            }
                        } else {
                            telemetry.filesCount.fetch_add(1, std::memory_order_relaxed);
                            telemetry.logicalTotal.fetch_add(childNode->logicalBytes, std::memory_order_relaxed);
                            telemetry.allocatedTotal.fetch_add(childNode->allocatedBytes, std::memory_order_relaxed);
                        }
                    }
                    CoTaskMemFree(objIds[k]);
                }

                if (!cfg.quietMode) {
                    auto now = std::chrono::steady_clock::now();
                    if (isInteractive) {
                        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - lastTickerTime).count() >= 120) {
                            lastTickerTime = now;
                            std::fprintf(stderr, "\r\x1b[2K[Scanning MTP: %llu files, %llu dirs | %s] ",
                                static_cast<unsigned long long>(telemetry.filesCount.load(std::memory_order_relaxed)),
                                static_cast<unsigned long long>(telemetry.dirsCount.load(std::memory_order_relaxed)),
                                humanBytes(telemetry.logicalTotal.load(std::memory_order_relaxed)).c_str());
                            std::fflush(stderr);
                        }
                    } else {
                        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - lastTickerTime).count() >= 3000) {
                            lastTickerTime = now;
                            std::fprintf(stderr, "[AllocSight MTP Progress] %llu files, %llu dirs scanned | %s\n",
                                static_cast<unsigned long long>(telemetry.filesCount.load(std::memory_order_relaxed)),
                                static_cast<unsigned long long>(telemetry.dirsCount.load(std::memory_order_relaxed)),
                                humanBytes(telemetry.logicalTotal.load(std::memory_order_relaxed)).c_str());
                            std::fflush(stderr);
                        }
                    }
                }
            }

            if (!childrenNodes.empty()) {
                FsNode** ptrArray = arena.allocNodePointers(childrenNodes.size());
                std::memcpy(ptrArray, childrenNodes.data(), childrenNodes.size() * sizeof(FsNode*));
                item.dirNode->children.assignFromArena(ptrArray, static_cast<uint32_t>(childrenNodes.size()));
            }
        }

        if (isInteractive) {
            std::fprintf(stderr, "\r\x1b[2K");
            std::fflush(stderr);
        }

        if (telemetry.filesCount.load(std::memory_order_relaxed) == 0 &&
            telemetry.dirsCount.load(std::memory_order_relaxed) == 0 &&
            !g_cancelRequested.load(std::memory_order_relaxed)) {
            std::cerr << "[WARNING] Portable device scanned 0 files and 0 folders.\n"
                      << "If your mobile phone is connected, please check:\n"
                      << "  1. Unlock your phone screen (enter PIN / fingerprint).\n"
                      << "  2. Change USB connection mode from 'Charging only' to 'File Transfer / MTP'.\n"
                      << "  3. Accept any USB authorization prompt on your phone screen.\n";
        }

        root->aggregateBottomUp();
        telemetry.threadsUsed = 1;
        return FsNodePtr(root, FsNodeDeleter{std::move(rootArena)});
    }
};

} // namespace allocsight
