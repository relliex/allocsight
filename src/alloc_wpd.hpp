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
#include <unordered_set>
#include <unordered_map>
#include <mutex>
#include <atomic>
#include <iostream>
#include <iomanip>
#include <fstream>
#include <sstream>
#include <chrono>
#include <algorithm>

namespace allocsight {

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
        if (this != std::addressof(o)) {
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

struct WpdObjectMeta {
    std::wstring objectId;
    std::wstring name;
    std::wstring altName;
    int64_t size = 0;
    FILETIME modifiedAt{};
    bool isContainer = false;
};

// Detect fatal WPD/USB transport errors (phone screen locked, USB hung/disconnected, transfer timeout)
inline bool isFatalWpdTransportError(HRESULT hr) noexcept {
    const uint32_t u = static_cast<uint32_t>(hr);
    return u == 0x802A0006UL || // E_WPD_DEVICE_IS_HUNG
           u == 0x802A0002UL || // E_WPD_DEVICE_NOT_OPEN
           u == 0x8007048FUL || // HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED)
           u == 0x8007001FUL || // HRESULT_FROM_WIN32(ERROR_GEN_FAILURE)
           u == 0x80070015UL || // HRESULT_FROM_WIN32(ERROR_NOT_READY)
           u == 0x80070079UL || // HRESULT_FROM_WIN32(ERROR_SEM_TIMEOUT)
           u == 0x80070490UL;   // HRESULT_FROM_WIN32(ERROR_NOT_FOUND) on device handle
}

// Thread-safe COM callback for IPortableDevicePropertiesBulk::QueueGetValuesByObjectList
class WpdBulkCallback final : public IPortableDevicePropertiesBulkCallback {
public:
    explicit WpdBulkCallback(bool nameOnlyMode = false)
        : nameOnlyMode_(nameOnlyMode),
          doneEvent_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}

    virtual ~WpdBulkCallback() {
        if (doneEvent_) CloseHandle(doneEvent_);
    }

    static bool isContainerContentType(const GUID& ct) noexcept {
        return IsEqualGUID(ct, WPD_CONTENT_TYPE_FOLDER) ||
               IsEqualGUID(ct, WPD_CONTENT_TYPE_FUNCTIONAL_OBJECT) ||
               IsEqualGUID(ct, WPD_CONTENT_TYPE_IMAGE_ALBUM) ||
               IsEqualGUID(ct, WPD_CONTENT_TYPE_VIDEO_ALBUM) ||
               IsEqualGUID(ct, WPD_CONTENT_TYPE_AUDIO_ALBUM) ||
               IsEqualGUID(ct, WPD_CONTENT_TYPE_MIXED_CONTENT_ALBUM);
    }

    static bool extractObjectMeta(IPortableDeviceValues* pVals, const wchar_t* fallbackId, bool nameOnly, WpdObjectMeta& out) {
        if (!pVals) return false;

        LPWSTR sId = nullptr;
        if (SUCCEEDED(pVals->GetStringValue(WPD_OBJECT_ID, &sId)) && sId && *sId) {
            out.objectId = sId;
            CoTaskMemFree(sId);
        } else if (fallbackId && *fallbackId) {
            out.objectId = fallbackId;
        } else {
            return false;
        }

        LPWSTR sOrig = nullptr;
        if (SUCCEEDED(pVals->GetStringValue(WPD_OBJECT_ORIGINAL_FILE_NAME, &sOrig)) && sOrig && *sOrig) {
            out.name = sOrig;
            CoTaskMemFree(sOrig);
        }
        LPWSTR sDisp = nullptr;
        if (SUCCEEDED(pVals->GetStringValue(WPD_OBJECT_NAME, &sDisp)) && sDisp && *sDisp) {
            if (out.name.empty()) {
                out.name = sDisp;
            } else {
                out.altName = sDisp;
            }
            CoTaskMemFree(sDisp);
        }
        if (out.name.empty()) {
            out.name = L"Item_" + out.objectId;
        }

        if (!nameOnly) {
            GUID ct{};
            if (SUCCEEDED(pVals->GetGuidValue(WPD_OBJECT_CONTENT_TYPE, &ct))) {
                out.isContainer = isContainerContentType(ct);
            }
            ULONGLONG objSize = 0;
            if (!out.isContainer && SUCCEEDED(pVals->GetUnsignedLargeIntegerValue(WPD_OBJECT_SIZE, &objSize))) {
                out.size = static_cast<int64_t>(objSize);
            }
            PROPVARIANT pvMod{};
            PropVariantInit(&pvMod);
            if (SUCCEEDED(pVals->GetValue(WPD_OBJECT_DATE_MODIFIED, &pvMod))) {
                if (pvMod.vt == VT_DATE) {
                    SYSTEMTIME st{};
                    if (VariantTimeToSystemTime(pvMod.date, &st)) {
                        SystemTimeToFileTime(&st, &out.modifiedAt);
                    }
                } else if (pvMod.vt == VT_FILETIME) {
                    out.modifiedAt = pvMod.filetime;
                }
                PropVariantClear(&pvMod);
            }
        }
        return true;
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IPortableDevicePropertiesBulkCallback) {
            *ppv = static_cast<IPortableDevicePropertiesBulkCallback*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return refCount_.fetch_add(1, std::memory_order_relaxed) + 1;
    }

    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = refCount_.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (r == 0) delete this;
        return r;
    }

    HRESULT STDMETHODCALLTYPE OnStart(REFGUID /*pContext*/) override {
        touchProgress();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnProgress(REFGUID /*pContext*/, IPortableDeviceValuesCollection* pResults) override {
        touchProgress();
        if (!pResults) return S_OK;
        DWORD count = 0;
        if (FAILED(pResults->GetCount(&count)) || count == 0) return S_OK;

        std::vector<WpdObjectMeta> localBatch;
        localBatch.reserve(count);
        for (DWORD i = 0; i < count; ++i) {
            ComPtr<IPortableDeviceValues> pVals;
            if (SUCCEEDED(pResults->GetAt(i, &pVals)) && pVals) {
                WpdObjectMeta meta{};
                if (extractObjectMeta(pVals.get(), nullptr, nameOnlyMode_, meta)) {
                    localBatch.push_back(std::move(meta));
                }
            }
        }
        if (!localBatch.empty()) {
            std::lock_guard<std::mutex> lk(mtx_);
            results_.insert(results_.end(),
                            std::make_move_iterator(localBatch.begin()),
                            std::make_move_iterator(localBatch.end()));
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnEnd(REFGUID /*pContext*/, HRESULT hrStatus) override {
        endStatus_.store(hrStatus, std::memory_order_release);
        if (doneEvent_) SetEvent(doneEvent_);
        return S_OK;
    }

    bool waitUntilDone(IPortableDevicePropertiesBulk* pBulk, REFGUID ctx, DWORD stallTimeoutMs = 30000) {
        if (!doneEvent_) return false;
        touchProgress();
        while (true) {
            DWORD wr = WaitForSingleObject(doneEvent_, 80);
            if (wr == WAIT_OBJECT_0) {
                return SUCCEEDED(endStatus_.load(std::memory_order_acquire));
            }
            if (g_cancelRequested.load(std::memory_order_relaxed)) {
                if (pBulk) pBulk->Cancel(ctx);
                WaitForSingleObject(doneEvent_, 1000);
                return false;
            }
            int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
            if (nowMs - lastProgressMs_.load(std::memory_order_relaxed) > static_cast<int64_t>(stallTimeoutMs)) {
                timedOut_.store(true, std::memory_order_release);
                if (pBulk) pBulk->Cancel(ctx);
                WaitForSingleObject(doneEvent_, 1000);
                return false;
            }
        }
    }

    HRESULT endStatus() const noexcept { return endStatus_.load(std::memory_order_acquire); }
    bool timedOut() const noexcept { return timedOut_.load(std::memory_order_acquire); }

    std::vector<WpdObjectMeta> takeResults() {
        std::lock_guard<std::mutex> lk(mtx_);
        return std::move(results_);
    }

private:
    void touchProgress() noexcept {
        int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        lastProgressMs_.store(nowMs, std::memory_order_relaxed);
    }

    std::atomic<ULONG> refCount_{1};
    bool nameOnlyMode_ = false;
    HANDLE doneEvent_ = nullptr;
    std::atomic<HRESULT> endStatus_{E_FAIL};
    std::atomic<bool> timedOut_{false};
    std::atomic<int64_t> lastProgressMs_{0};
    std::mutex mtx_;
    std::vector<WpdObjectMeta> results_;
};

class WpdManager {
public:
    static ComPtr<IPortableDeviceValues> makeClientInfo() {
        ComPtr<IPortableDeviceValues> pClientInfo;
        if (SUCCEEDED(CoCreateInstance(CLSID_PortableDeviceValues, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pClientInfo)))) {
            pClientInfo->SetStringValue(WPD_CLIENT_NAME, L"AllocSight");
            pClientInfo->SetUnsignedIntegerValue(WPD_CLIENT_MAJOR_VERSION, 1);
            pClientInfo->SetUnsignedIntegerValue(WPD_CLIENT_MINOR_VERSION, 2);
            pClientInfo->SetUnsignedIntegerValue(WPD_CLIENT_REVISION, 1);
            // Open read-only to prevent write-lock contention with Windows Explorer / active MTP transfers
            pClientInfo->SetUnsignedIntegerValue(WPD_CLIENT_DESIRED_ACCESS, GENERIC_READ);
            pClientInfo->SetUnsignedIntegerValue(WPD_CLIENT_SECURITY_QUALITY_OF_SERVICE, SECURITY_IMPERSONATION);
        }
        return pClientInfo;
    }

    static ComPtr<IPortableDeviceKeyCollection> makeStorageKeyCollection() {
        ComPtr<IPortableDeviceKeyCollection> pKeys;
        if (SUCCEEDED(CoCreateInstance(CLSID_PortableDeviceKeyCollection, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pKeys)))) {
            pKeys->Add(WPD_OBJECT_ID);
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

    static ComPtr<IPortableDeviceKeyCollection> makeObjectKeyCollection(bool includeModifiedDate = true) {
        ComPtr<IPortableDeviceKeyCollection> pKeys;
        if (SUCCEEDED(CoCreateInstance(CLSID_PortableDeviceKeyCollection, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pKeys)))) {
            pKeys->Add(WPD_OBJECT_ID);
            pKeys->Add(WPD_OBJECT_ORIGINAL_FILE_NAME);
            pKeys->Add(WPD_OBJECT_NAME);
            pKeys->Add(WPD_OBJECT_CONTENT_TYPE);
            pKeys->Add(WPD_OBJECT_SIZE);
            if (includeModifiedDate) {
                pKeys->Add(WPD_OBJECT_DATE_MODIFIED);
            }
        }
        return pKeys;
    }

    static ComPtr<IPortableDeviceKeyCollection> makeMinimalFallbackKeyCollection() {
        ComPtr<IPortableDeviceKeyCollection> pKeys;
        if (SUCCEEDED(CoCreateInstance(CLSID_PortableDeviceKeyCollection, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pKeys)))) {
            pKeys->Add(WPD_OBJECT_NAME);
            pKeys->Add(WPD_OBJECT_CONTENT_TYPE);
            pKeys->Add(WPD_OBJECT_SIZE);
        }
        return pKeys;
    }

    static ComPtr<IPortableDeviceKeyCollection> makeNameOnlyKeyCollection() {
        ComPtr<IPortableDeviceKeyCollection> pKeys;
        if (SUCCEEDED(CoCreateInstance(CLSID_PortableDeviceKeyCollection, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pKeys)))) {
            pKeys->Add(WPD_OBJECT_ID);
            pKeys->Add(WPD_OBJECT_ORIGINAL_FILE_NAME);
            pKeys->Add(WPD_OBJECT_NAME);
        }
        return pKeys;
    }

    static std::vector<WpdStorageInfo> probeDeviceStorages(IPortableDeviceContent* pContent,
                                                           IPortableDeviceProperties* pProps,
                                                           IPortableDeviceKeyCollection* pStorageKeys) {
        std::vector<WpdStorageInfo> storages;
        if (!pContent || !pProps) return storages;

        ComPtr<IEnumPortableDeviceObjectIDs> pEnum;
        if (FAILED(pContent->EnumObjects(0, WPD_DEVICE_OBJECT_ID, nullptr, &pEnum)) || !pEnum) {
            return storages;
        }

        LPWSTR objIds[32];
        DWORD fetched = 0;
        while (SUCCEEDED(pEnum->Next(32, objIds, &fetched)) && fetched > 0) {
            for (DWORD j = 0; j < fetched; ++j) {
                ComPtr<IPortableDeviceValues> pVals;
                HRESULT hrVal = pProps->GetValues(objIds[j], pStorageKeys, &pVals);
                if (isFatalWpdTransportError(hrVal)) {
                    CoTaskMemFree(objIds[j]);
                    for (DWORD k = j + 1; k < fetched; ++k) CoTaskMemFree(objIds[k]);
                    return storages;
                }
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
                        } else if (SUCCEEDED(pVals->GetStringValue(WPD_STORAGE_DESCRIPTION, &sName)) && sName && *sName) {
                            strName = sName;
                            CoTaskMemFree(sName);
                        } else if (SUCCEEDED(pVals->GetStringValue(WPD_OBJECT_ORIGINAL_FILE_NAME, &sName)) && sName && *sName) {
                            strName = sName;
                            CoTaskMemFree(sName);
                        }
                        if (strName.empty()) {
                            strName = L"Storage " + std::to_wstring(storages.size() + 1);
                        }

                        WpdStorageInfo si;
                        si.objectId = objIds[j];
                        si.name = std::move(strName);
                        si.totalBytes = static_cast<int64_t>(cap);
                        si.freeBytes  = static_cast<int64_t>(freeSpace);
                        storages.push_back(std::move(si));
                    }
                }
                CoTaskMemFree(objIds[j]);
            }
        }
        return storages;
    }

    static std::vector<WpdDeviceInfo> enumerateDevices(bool probeStorages = true) {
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

        ComPtr<IPortableDeviceValues> clientInfo;
        ComPtr<IPortableDeviceKeyCollection> pStorageKeys;
        if (probeStorages) {
            clientInfo = makeClientInfo();
            pStorageKeys = makeStorageKeyCollection();
        }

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

            if (probeStorages) {
                ComPtr<IPortableDevice> pDev;
                if (SUCCEEDED(CoCreateInstance(CLSID_PortableDeviceFTM, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pDev))) && pDev) {
                    if (SUCCEEDED(pDev->Open(devIDs[i], clientInfo.get()))) {
                        ComPtr<IPortableDeviceContent> pContent;
                        if (SUCCEEDED(pDev->Content(&pContent)) && pContent) {
                            ComPtr<IPortableDeviceProperties> pProps;
                            pContent->Properties(&pProps);
                            info.storages = probeDeviceStorages(pContent.get(), pProps.get(), pStorageKeys.get());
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
        // Fast metadata-only pass first (avoids opening MTP sessions on non-matching paths)
        auto devs = enumerateDevices(/*probeStorages=*/false);
        if (devs.empty()) return false;
        std::wstring lowSeg = wideLower(seg);
        for (const auto& d : devs) {
            std::wstring lowName = wideLower(d.friendlyName);
            if (lowName == lowSeg || lowName.find(lowSeg) != std::wstring::npos) {
                return true;
            }
        }
        // Only probe storage names if friendly names didn't match
        auto devsWithStorages = enumerateDevices(/*probeStorages=*/true);
        for (const auto& d : devsWithStorages) {
            for (const auto& st : d.storages) {
                if (wideLower(st.name) == lowSeg) return true;
            }
        }
        return false;
    }

    static void renderWpdDrivesText(std::ostream& out, const std::vector<WpdDeviceInfo>* preEnumerated = nullptr) {
        std::vector<WpdDeviceInfo> owned;
        const auto& devices = preEnumerated ? *preEnumerated : (owned = enumerateDevices(true));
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
        out << "* To scan in No-ADB (MTP) mode, run: allocsight tree \"mtp:0\" --unlocaldisk  (or \"wpd:0\")\n";
    }

    static void renderWpdDrivesJson(std::ostream& out, const std::vector<WpdDeviceInfo>* preEnumerated = nullptr) {
        std::vector<WpdDeviceInfo> owned;
        const auto& devices = preEnumerated ? *preEnumerated : (owned = enumerateDevices(true));
        out << "  \"portableDevices\": [\n";
        for (size_t di = 0; di < devices.size(); ++di) {
            const auto& dev = devices[di];
            out << "    {\n";
            out << "      \"id\": \"wpd:" << dev.index << "\",\n";
            out << "      \"alias\": \"mtp:" << dev.index << "\",\n";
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
inline bool isWpdTarget(std::wstring_view p, bool allowDeviceProbe = true) {
    while (!p.empty() && (p.front() == L' ' || p.front() == L'"' || p.front() == L'\'')) {
        p.remove_prefix(1);
    }
    while (!p.empty() && (p.back() == L' ' || p.back() == L'"' || p.back() == L'\'')) {
        p.remove_suffix(1);
    }
    if (p.empty()) return false;

    // 1. Explicit wpd: or mtp: prefix (No-ADB mobile entry)
    if (p.size() >= 4) {
        bool isWpdPfx = (p[0] == L'w' || p[0] == L'W') &&
                        (p[1] == L'p' || p[1] == L'P') &&
                        (p[2] == L'd' || p[2] == L'D') &&
                        (p[3] == L':');
        bool isMtpPfx = (p[0] == L'm' || p[0] == L'M') &&
                        (p[1] == L't' || p[1] == L'T') &&
                        (p[2] == L'p' || p[2] == L'P') &&
                        (p[3] == L':');
        if (isWpdPfx || isMtpPfx) {
            return true;
        }
    }
    if (wideEqualsIgnoreCaseAscii(p, L"wpd") || wideEqualsIgnoreCaseAscii(p, L"mtp")) {
        return true;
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

    // 3. Local drive paths (e.g. C:\), UNC paths (\\server\share), or ADB paths are NOT WPD targets
    if (p.size() >= 2 && p[1] == L':') {
        return false;
    }
    if (p.rfind(L"\\\\", 0) == 0) {
        return false;
    }
    if (p.size() >= 4 && (p[0] == L'a' || p[0] == L'A') &&
        (p[1] == L'd' || p[1] == L'D') && (p[2] == L'b' || p[2] == L'B') && p[3] == L':') {
        return false;
    }

    if (!allowDeviceProbe) {
        return false;
    }

    // Avoid COM/PnP WPD probe when target already exists as a local relative path (e.g. "src")
    std::wstring probeLocal(p);
    if (GetFileAttributesW(probeLocal.c_str()) != INVALID_FILE_ATTRIBUTES) {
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
        uint32_t dirSlotIdx = 0;
        int depth = 0;
    };

    struct DirSlot {
        FsNode* node = nullptr;
        std::vector<FsNode*> dirs;
        std::vector<FsNode*> files;
    };

    struct PendingChild {
        std::wstring objectId;
        uint32_t parentSlotIdx = 0;
        int depth = 0;
    };

    // Fetch properties for a batch of object IDs using IPortableDevicePropertiesBulk (5x-15x faster over USB MTP),
    // automatically falling back to minimal per-object GetValues only for missing items or unsupported drivers.
    static std::vector<WpdObjectMeta> fetchBatchProperties(
        const LPWSTR* objIds,
        DWORD count,
        IPortableDeviceProperties* pProps,
        IPortableDevicePropertiesBulk* pBulk,
        bool& bulkSupported,
        IPortableDeviceKeyCollection* pKeys,
        IPortableDeviceKeyCollection* pMinFallbackKeys,
        bool nameOnly,
        HRESULT* outFatalHr = nullptr)
    {
        std::vector<WpdObjectMeta> out;
        if (outFatalHr) *outFatalHr = S_OK;
        if (count == 0 || !pProps) return out;
        out.reserve(count);

        std::unordered_set<std::wstring> receivedIds;
        if (bulkSupported && pBulk && count >= 2) {
            ComPtr<IPortableDevicePropVariantCollection> pIdList;
            if (SUCCEEDED(CoCreateInstance(CLSID_PortableDevicePropVariantCollection, nullptr,
                                           CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pIdList))) && pIdList) {
                bool addOk = true;
                for (DWORD i = 0; i < count; ++i) {
                    PROPVARIANT pv{};
                    PropVariantInit(&pv);
                    pv.vt = VT_LPWSTR;
                    pv.pwszVal = objIds[i]; // Read-only view: Add() copies the string
                    if (FAILED(pIdList->Add(&pv))) {
                        addOk = false;
                        break;
                    }
                }
                if (addOk) {
                    ComPtr<WpdBulkCallback> cb(new WpdBulkCallback(nameOnly));
                    GUID ctx{};
                    HRESULT hrQ = pBulk->QueueGetValuesByObjectList(pIdList.get(), pKeys, cb.get(), &ctx);
                    if (SUCCEEDED(hrQ)) {
                        HRESULT hrStart = pBulk->Start(ctx);
                        if (SUCCEEDED(hrStart)) {
                            bool ok = cb->waitUntilDone(pBulk, ctx, 30000);
                            auto batch = cb->takeResults();
                            if (ok && !batch.empty()) {
                                if (batch.size() < count) {
                                    receivedIds.reserve(batch.size() * 2);
                                    for (const auto& m : batch) receivedIds.insert(m.objectId);
                                }
                                out = std::move(batch);
                                if (out.size() >= count || g_cancelRequested.load(std::memory_order_relaxed)) {
                                    return out;
                                }
                            } else if (!g_cancelRequested.load(std::memory_order_relaxed)) {
                                HRESULT hrEnd = cb->endStatus();
                                if (cb->timedOut() || isFatalWpdTransportError(hrEnd)) {
                                    if (outFatalHr) {
                                        *outFatalHr = cb->timedOut() ? HRESULT_FROM_WIN32(ERROR_SEM_TIMEOUT) : hrEnd;
                                    }
                                    return batch;
                                }
                                if (batch.empty()) {
                                    // Device/driver didn't deliver bulk callbacks: disable bulk for remaining batches
                                    bulkSupported = false;
                                }
                            }
                        } else {
                            if (isFatalWpdTransportError(hrStart)) {
                                if (outFatalHr) *outFatalHr = hrStart;
                                return out;
                            }
                            bulkSupported = false;
                        }
                    } else {
                        if (isFatalWpdTransportError(hrQ)) {
                            if (outFatalHr) *outFatalHr = hrQ;
                            return out;
                        }
                        bulkSupported = false;
                    }
                }
            }
        }

        // Per-object fallback (only for items missing from bulk results, or if bulk is unsupported / single item)
        for (DWORD i = 0; i < count; ++i) {
            if (g_cancelRequested.load(std::memory_order_relaxed)) break;
            if (!receivedIds.empty() && receivedIds.count(objIds[i]) > 0) continue;

            ComPtr<IPortableDeviceValues> pVals;
            HRESULT hrVal = pProps->GetValues(objIds[i], pKeys, &pVals);
            if (isFatalWpdTransportError(hrVal)) {
                if (outFatalHr) *outFatalHr = hrVal;
                break;
            }
            if ((FAILED(hrVal) || !pVals) && pMinFallbackKeys) {
                // Lightweight 3-key fallback instead of pulling all 40+ EXIF/thumbnail properties via nullptr
                hrVal = pProps->GetValues(objIds[i], pMinFallbackKeys, &pVals);
                if (isFatalWpdTransportError(hrVal)) {
                    if (outFatalHr) *outFatalHr = hrVal;
                    break;
                }
            }
            if (FAILED(hrVal) || !pVals) {
                hrVal = pProps->GetValues(objIds[i], nullptr, &pVals);
                if (isFatalWpdTransportError(hrVal)) {
                    if (outFatalHr) *outFatalHr = hrVal;
                    break;
                }
            }
            if (pVals) {
                WpdObjectMeta meta{};
                if (WpdBulkCallback::extractObjectMeta(pVals.get(), objIds[i], nameOnly, meta)) {
                    out.push_back(std::move(meta));
                }
            }
        }
        return out;
    }

    // Fast subpath segment lookup using name-only keys + bulk fetch
    static bool findChildObjectByName(
        IPortableDeviceContent* pContent,
        IPortableDeviceProperties* pProps,
        IPortableDevicePropertiesBulk* pBulk,
        bool& bulkSupported,
        IPortableDeviceKeyCollection* pNameKeys,
        const std::wstring& parentObjId,
        const std::wstring& lowTarget,
        std::wstring& outFoundId)
    {
        ComPtr<IEnumPortableDeviceObjectIDs> pEnum;
        if (FAILED(pContent->EnumObjects(0, parentObjId.c_str(), nullptr, &pEnum)) || !pEnum) {
            return false;
        }
        constexpr DWORD kBatch = 128;
        LPWSTR objIds[kBatch];
        DWORD fetched = 0;
        bool matched = false;
        while (!matched && SUCCEEDED(pEnum->Next(kBatch, objIds, &fetched)) && fetched > 0) {
            auto metas = fetchBatchProperties(objIds, fetched, pProps, pBulk, bulkSupported, pNameKeys, nullptr, /*nameOnly=*/true);
            for (const auto& m : metas) {
                if (wideLower(m.name) == lowTarget || (!m.altName.empty() && wideLower(m.altName) == lowTarget)) {
                    outFoundId = m.objectId;
                    matched = true;
                    break;
                }
            }
            for (DWORD k = 0; k < fetched; ++k) CoTaskMemFree(objIds[k]);
        }
        return matched;
    }

public:
    // Short-term (180s) local MTP snapshot cache keyed by (deviceId, subPath, maxScanDepth),
    // automatically invalidated whenever storage capacity or free space changes by > 4 MB.
    static std::wstring getMtpSnapshotPath(const std::wstring& deviceId, const std::wstring& subPath, int maxScanDepth) {
        wchar_t tmpDir[MAX_PATH]{};
        DWORD len = GetTempPathW(MAX_PATH, tmpDir);
        if (len == 0 || len >= MAX_PATH) return L"";
        std::string key = wideToUtf8(wideLower(deviceId)) + "|" +
                          wideToUtf8(wideLower(subPath)) + "|" +
                          std::to_string(maxScanDepth);
        uint64_t h = FlatStringMap<int>::fnv1a(key);
        wchar_t hexBuf[32];
        std::swprintf(hexBuf, 32, L"%016llx", static_cast<unsigned long long>(h));
        return std::wstring(tmpDir) + L"allocsight_mtp_" + hexBuf + L".snap";
    }

    static int64_t getMtpSnapshotAgeSeconds(const std::wstring& path) {
        if (path.empty()) return -1;
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) return -1;
        if (fad.nFileSizeHigh == 0 && fad.nFileSizeLow == 0) return -1;
        uint64_t nowT = fileTimeToTicks(nowFileTime());
        uint64_t modT = fileTimeToTicks(fad.ftLastWriteTime);
        if (nowT < modT) return 0;
        return static_cast<int64_t>((nowT - modT) / 10000000ULL);
    }

    static std::string sanitizeSnapField(std::string s) {
        for (char& c : s) {
            if (c == '\r' || c == '\n') c = ' ';
        }
        return s;
    }

    static bool saveMtpSnapshot(
        const std::wstring& snapPath,
        const std::wstring& deviceId,
        const std::wstring& subPath,
        int maxScanDepth,
        bool hasModifiedTime,
        int64_t totalCapacity,
        int64_t freeBytes,
        const FsNode* root)
    {
        if (snapPath.empty() || !root) return false;
        std::wstring tmpPath = snapPath + L".tmp." + std::to_wstring(GetCurrentProcessId());
        std::ofstream out(tmpPath.c_str(), std::ios::binary | std::ios::trunc);
        if (!out) return false;

        out << "ALLOCSIGHT_MTP_SNAP_V1\n"
            << "deviceId=" << sanitizeSnapField(wideToUtf8(deviceId)) << "\n"
            << "subPath=" << sanitizeSnapField(wideToUtf8(wideLower(subPath))) << "\n"
            << "maxScanDepth=" << maxScanDepth << "\n"
            << "hasModifiedTime=" << (hasModifiedTime ? 1 : 0) << "\n"
            << "totalCapacity=" << totalCapacity << "\n"
            << "freeBytes=" << freeBytes << "\n"
            << "---\n";

        auto writeSubtree = [&](auto& self, const FsNode* dir, const std::string& prefix) -> void {
            for (const auto& c : dir->children) {
                std::string cname = sanitizeSnapField(wideToUtf8(c->name));
                if (cname.empty()) continue;
                std::string rel = prefix.empty() ? cname : (prefix + "/" + cname);
                if (c->isDirectory()) {
                    out << "D|" << rel << "\n";
                    self(self, c, rel);
                } else if (c->isFile()) {
                    out << "F|" << c->logicalBytes << "|" << fileTimeToTicks(c->modifiedAt) << "|" << rel << "\n";
                }
            }
        };
        writeSubtree(writeSubtree, root, "");
        out.flush();
        bool ok = static_cast<bool>(out);
        out.close();
        if (!ok) {
            DeleteFileW(tmpPath.c_str());
            return false;
        }
        if (!MoveFileExW(tmpPath.c_str(), snapPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            DeleteFileW(tmpPath.c_str());
            return false;
        }
        return true;
    }

    static bool tryLoadMtpSnapshot(
        const std::wstring& snapPath,
        const std::wstring& deviceId,
        const std::wstring& subPath,
        int maxScanDepth,
        bool requireModifiedTime,
        int64_t liveTotalCapacity,
        int64_t liveFreeBytes,
        int64_t maxTtlSec,
        FsNode* root,
        NodeArena& arena,
        ScanTelemetry& telemetry,
        int64_t& outAgeSec)
    {
        outAgeSec = -1;
        if (snapPath.empty() || !root) return false;
        int64_t ageSec = getMtpSnapshotAgeSeconds(snapPath);
        if (ageSec < 0 || ageSec > maxTtlSec) return false;

        std::ifstream in(snapPath.c_str(), std::ios::binary);
        if (!in) return false;

        std::string line;
        if (!std::getline(in, line)) return false;
        while (!line.empty() && line.back() == '\r') line.pop_back();
        if (line != "ALLOCSIGHT_MTP_SNAP_V1") return false;

        std::string hdrDevId, hdrSubPath;
        int64_t hdrDepth = -999, hdrHasMtime = 0, hdrTotalCap = -1, hdrFreeBytes = -1;
        bool sawDelim = false;
        while (std::getline(in, line)) {
            while (!line.empty() && line.back() == '\r') line.pop_back();
            if (line == "---") { sawDelim = true; break; }
            size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string_view k(line.data(), eq);
            std::string_view v(line.data() + eq + 1, line.size() - eq - 1);
            if (k == "deviceId") hdrDevId.assign(v.data(), v.size());
            else if (k == "subPath") hdrSubPath.assign(v.data(), v.size());
            else if (k == "maxScanDepth") parseInt64Safe(v, hdrDepth);
            else if (k == "hasModifiedTime") parseInt64Safe(v, hdrHasMtime);
            else if (k == "totalCapacity") parseInt64Safe(v, hdrTotalCap);
            else if (k == "freeBytes") parseInt64Safe(v, hdrFreeBytes);
        }
        if (!sawDelim) return false;
        if (hdrDevId != sanitizeSnapField(wideToUtf8(deviceId))) return false;
        if (hdrSubPath != sanitizeSnapField(wideToUtf8(wideLower(subPath)))) return false;
        if (hdrDepth != maxScanDepth) return false;
        if (requireModifiedTime && hdrHasMtime == 0) return false;

        if (liveTotalCapacity > 0 && hdrTotalCap > 0) {
            if (liveTotalCapacity != hdrTotalCap) return false;
            if (liveFreeBytes >= 0 && hdrFreeBytes >= 0) {
                int64_t delta = (liveFreeBytes >= hdrFreeBytes)
                    ? (liveFreeBytes - hdrFreeBytes) : (hdrFreeBytes - liveFreeBytes);
                if (delta > 4LL * 1024 * 1024) return false;
            }
        }

        std::unordered_map<std::string, FsNode*> dirMap;
        dirMap.reserve(512);
        dirMap.emplace("", root);
        uint64_t nDirs = 0, nFiles = 0;
        int64_t totalBytes = 0;

        auto getOrCreateDir = [&](std::string_view relDir) -> FsNode* {
            if (relDir.empty()) return root;
            std::string key(relDir);
            auto it = dirMap.find(key);
            if (it != dirMap.end()) return it->second;
            FsNode* cur = root;
            std::string curKey;
            curKey.reserve(relDir.size());
            size_t pos = 0;
            while (pos < relDir.size()) {
                size_t sl = relDir.find('/', pos);
                std::string_view seg = (sl == std::string_view::npos) ? relDir.substr(pos) : relDir.substr(pos, sl - pos);
                if (!seg.empty()) {
                    if (!curKey.empty()) curKey.push_back('/');
                    curKey.append(seg.data(), seg.size());
                    auto dit = dirMap.find(curKey);
                    if (dit != dirMap.end()) {
                        cur = dit->second;
                    } else {
                        std::wstring segW = utf8ToWide(seg);
                        wchar_t* pName = arena.copyWideString(segW.c_str(), segW.size());
                        FsNode* d = arena.create<FsNode>();
                        d->kind = EntryKind::Directory;
                        d->name = std::wstring_view(pName, segW.size());
                        cur->appendChild(d, arena);
                        dirMap.emplace(curKey, d);
                        cur = d;
                        ++nDirs;
                    }
                }
                if (sl == std::string_view::npos) break;
                pos = sl + 1;
            }
            return cur;
        };

        while (std::getline(in, line)) {
            while (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.size() < 3 || line[1] != '|') continue;
            if (line[0] == 'D') {
                getOrCreateDir(std::string_view(line).substr(2));
            } else if (line[0] == 'F') {
                std::string_view sv(line);
                size_t p1 = sv.find('|', 2);
                if (p1 == std::string_view::npos) continue;
                size_t p2 = sv.find('|', p1 + 1);
                if (p2 == std::string_view::npos) continue;
                int64_t fsz = 0, ticksSigned = 0;
                if (!parseInt64Safe(sv.substr(2, p1 - 2), fsz) || fsz < 0) continue;
                parseInt64Safe(sv.substr(p1 + 1, p2 - p1 - 1), ticksSigned);
                std::string_view rel = sv.substr(p2 + 1);
                if (rel.empty()) continue;
                size_t lastSl = rel.rfind('/');
                std::string_view dirPart = (lastSl == std::string_view::npos) ? std::string_view{} : rel.substr(0, lastSl);
                std::string_view filePart = (lastSl == std::string_view::npos) ? rel : rel.substr(lastSl + 1);
                if (filePart.empty()) continue;

                FsNode* parentDir = getOrCreateDir(dirPart);
                std::wstring fileW = utf8ToWide(filePart);
                wchar_t* pName = arena.copyWideString(fileW.c_str(), fileW.size());
                FsNode* fNode = arena.create<FsNode>();
                fNode->kind = EntryKind::RegularFile;
                fNode->name = std::wstring_view(pName, fileW.size());
                fNode->logicalBytes = fsz;
                fNode->allocatedBytes = fsz;
                if (ticksSigned > 0) {
                    uint64_t ticks = static_cast<uint64_t>(ticksSigned);
                    fNode->modifiedAt.dwLowDateTime  = static_cast<DWORD>(ticks & 0xFFFFFFFFULL);
                    fNode->modifiedAt.dwHighDateTime = static_cast<DWORD>(ticks >> 32);
                }
                parentDir->appendChild(fNode, arena);
                ++nFiles;
                totalBytes += fsz;
            }
        }

        if (nFiles == 0 && nDirs == 0) return false;
        root->aggregateBottomUp();
        telemetry.dirsCount.store(nDirs, std::memory_order_relaxed);
        telemetry.filesCount.store(nFiles, std::memory_order_relaxed);
        telemetry.logicalTotal.store(totalBytes, std::memory_order_relaxed);
        telemetry.allocatedTotal.store(totalBytes, std::memory_order_relaxed);
        telemetry.fromSnapshotCache = true;
        telemetry.snapshotCacheAgeSec = ageSec;
        telemetry.threadsUsed = 1;
        outAgeSec = ageSec;
        return true;
    }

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
        bool useMtpLabel = false;
        if (rest.size() >= 4 && wideStartsWithIgnoreCaseAscii(rest, L"mtp:")) {
            useMtpLabel = true;
            rest = rest.substr(4);
        } else if (rest.size() >= 4 && wideStartsWithIgnoreCaseAscii(rest, L"wpd:")) {
            rest = rest.substr(4);
        } else if (wideEqualsIgnoreCaseAscii(rest, L"mtp")) {
            useMtpLabel = true;
            rest.clear();
        } else if (wideEqualsIgnoreCaseAscii(rest, L"wpd")) {
            rest.clear();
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

        // Fast metadata-only enumeration first: avoids opening every attached device twice!
        auto devices = WpdManager::enumerateDevices(/*probeStorages=*/false);
        if (devices.empty()) {
            if (!cfg.quietMode) {
                std::cerr << "[ERROR] No portable (WPD/MTP) devices found.\n"
                          << "Please connect your mobile device via USB and ensure it is in 'File Transfer / MTP' mode.\n";
            }
            return nullptr;
        }

        WpdDeviceInfo* targetDev = nullptr;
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
            for (auto& d : devices) {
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
            targetDev = &devices[0];
            subPath = rest;
        }

        if (!targetDev) {
            if (!cfg.quietMode) {
                std::cerr << "[ERROR] Portable device '" << wideToUtf8(firstSeg) << "' not found.\n";
                std::cerr << "Connected portable devices:\n";
                for (const auto& d : devices) {
                    std::cerr << "  [" << d.index << "] " << wideToUtf8(d.friendlyName) << "\n";
                }
                std::cerr << "Example: allocsight tree \"wpd:0\" --unlocaldisk\n";
            }
            return nullptr;
        }

        // 2. Open the single target device ONCE (reusing connection for storage probing + scanning)
        ComPtr<IPortableDevice> pDev;
        if (FAILED(CoCreateInstance(CLSID_PortableDeviceFTM, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pDev))) || !pDev) {
            if (!cfg.quietMode) std::cerr << "[ERROR] Failed to initialize PortableDevice COM object.\n";
            return nullptr;
        }

        auto clientInfo = WpdManager::makeClientInfo();
        if (FAILED(pDev->Open(targetDev->deviceId.c_str(), clientInfo.get()))) {
            if (!cfg.quietMode) {
                std::cerr << "[ERROR] Cannot open connection to device: " << wideToUtf8(targetDev->friendlyName) << "\n"
                          << "Please unlock your phone screen and grant USB file transfer permission.\n";
            }
            return nullptr;
        }

        ComPtr<IPortableDeviceContent> pContent;
        if (FAILED(pDev->Content(&pContent)) || !pContent) {
            if (!cfg.quietMode) std::cerr << "[ERROR] Failed to access device content interface.\n";
            return nullptr;
        }

        ComPtr<IPortableDeviceProperties> pProps;
        pContent->Properties(&pProps);
        if (!pProps) {
            if (!cfg.quietMode) std::cerr << "[ERROR] Failed to access device properties interface.\n";
            return nullptr;
        }

        // Query bulk property interface (available on Windows Vista+ WpdMtp driver for 5x-15x faster MTP scanning)
        ComPtr<IPortableDevicePropertiesBulk> pBulk;
        bool bulkSupported = SUCCEEDED(pProps->QueryInterface(IID_PPV_ARGS(&pBulk))) && static_cast<bool>(pBulk);

        auto pStorageKeys     = WpdManager::makeStorageKeyCollection();
        auto pObjKeys         = WpdManager::makeObjectKeyCollection(cfg.needModifiedTime);
        auto pMinFallbackKeys = WpdManager::makeMinimalFallbackKeyCollection();
        auto pNameKeys        = WpdManager::makeNameOnlyKeyCollection();

        targetDev->storages = WpdManager::probeDeviceStorages(pContent.get(), pProps.get(), pStorageKeys.get());

        // 3. Setup root node and arena
        auto rootArena = std::make_unique<NodeArena>();
        NodeArena& arena = *rootArena;
        FsNode* root = arena.create<FsNode>();

        std::wstring rootDisplayName = (useMtpLabel ? L"[mtp:" : L"[wpd:") + std::to_wstring(targetDev->index) + L"] " + targetDev->friendlyName;
        if (!subPath.empty()) {
            rootDisplayName += L"\\" + subPath;
        }

        wchar_t* rBuf = arena.copyWideString(rootDisplayName.c_str(), rootDisplayName.size());
        root->kind = subPath.empty() ? EntryKind::Volume : EntryKind::Directory;
        root->name = std::wstring_view(rBuf, rootDisplayName.size());

        int64_t liveTotalCap = 0, liveFreeCap = 0;
        for (const auto& st : targetDev->storages) {
            liveTotalCap += st.totalBytes;
            liveFreeCap  += st.freeBytes;
        }
        root->volumeTotalBytes = liveTotalCap;
        root->volumeFreeBytes  = liveFreeCap;

        if (volMetrics) {
            volMetrics->fileSystemName = "MTP/WPD";
            volMetrics->clusterBytes = 4096;
            volMetrics->totalCapacity = liveTotalCap;
            volMetrics->freeBytes = liveFreeCap;
            volMetrics->isVolumeRoot = subPath.empty();
        }

        // 3B. Short-term (180s) local MTP snapshot cache check (avoids slow USB re-scans across consecutive tree/analyze/report commands)
        constexpr int64_t kMtpSnapshotTtlSec = 180;
        std::wstring mtpSnapPath = getMtpSnapshotPath(targetDev->deviceId, subPath, cfg.maxScanDepth);
        if (!cfg.noCache) {
            int64_t snapAge = -1;
            if (tryLoadMtpSnapshot(mtpSnapPath, targetDev->deviceId, subPath, cfg.maxScanDepth,
                                   cfg.needModifiedTime, liveTotalCap, liveFreeCap,
                                   kMtpSnapshotTtlSec, root, arena, telemetry, snapAge)) {
                if (!cfg.quietMode) {
                    std::cerr << "[AllocSight MTP] Reused cached snapshot (" << snapAge
                              << "s old, TTL=" << kMtpSnapshotTtlSec
                              << "s; pass --no-cache to force live USB rescan).\n";
                }
                return FsNodePtr(root, FsNodeDeleter{std::move(rootArena)});
            }
        }

        // 4. Resolve starting container(s) and initialize directory slot table for cross-folder bulk coalescing
        std::vector<DirSlot> dirSlots;
        dirSlots.reserve(256);
        dirSlots.push_back(DirSlot{ root, {}, {} });

        std::deque<FolderQueueItem> queue;

        if (subPath.empty()) {
            if (targetDev->storages.size() == 1) {
                queue.push_back({ targetDev->storages[0].objectId, 0u, 0 });
            } else if (targetDev->storages.size() > 1) {
                for (const auto& st : targetDev->storages) {
                    wchar_t* sBuf = arena.copyWideString(st.name.c_str(), st.name.size());
                    FsNode* stNode = arena.create<FsNode>();
                    stNode->kind = EntryKind::Directory;
                    stNode->name = std::wstring_view(sBuf, st.name.size());
                    stNode->parent = root;
                    dirSlots[0].dirs.push_back(stNode);
                    uint32_t stSlotIdx = static_cast<uint32_t>(dirSlots.size());
                    dirSlots.push_back(DirSlot{ stNode, {}, {} });
                    telemetry.dirsCount.fetch_add(1, std::memory_order_relaxed);
                    queue.push_back({ st.objectId, stSlotIdx, 1 });
                }
            } else {
                queue.push_back({ WPD_DEVICE_OBJECT_ID, 0u, 0 });
            }
        } else {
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

            auto resolvePathFrom = [&](const std::wstring& startObj, size_t startSegIdx, std::wstring& outObj) -> bool {
                std::wstring current = startObj;
                for (size_t si = startSegIdx; si < segs.size(); ++si) {
                    std::wstring nextObj;
                    if (!findChildObjectByName(pContent.get(), pProps.get(), pBulk.get(), bulkSupported,
                                               pNameKeys.get(), current, wideLower(segs[si]), nextObj)) {
                        return false;
                    }
                    current = std::move(nextObj);
                }
                outObj = std::move(current);
                return true;
            };

            std::wstring currentObj;
            bool found = false;

            // Check if first segment matches a storage name (e.g. "Internal Storage\DCIM")
            if (!segs.empty()) {
                std::wstring lowSeg0 = wideLower(segs[0]);
                for (const auto& st : targetDev->storages) {
                    if (wideLower(st.name) == lowSeg0 || wideLower(st.objectId) == lowSeg0) {
                        if (resolvePathFrom(st.objectId, 1, currentObj)) {
                            found = true;
                            break;
                        }
                    }
                }
            }
            // Otherwise try resolving directly inside each storage root
            if (!found) {
                std::vector<std::wstring> roots;
                if (!targetDev->storages.empty()) {
                    for (const auto& st : targetDev->storages) roots.push_back(st.objectId);
                } else {
                    roots.push_back(WPD_DEVICE_OBJECT_ID);
                }
                for (const auto& cand : roots) {
                    if (resolvePathFrom(cand, 0, currentObj)) {
                        found = true;
                        break;
                    }
                }
            }

            if (!found) {
                if (!cfg.quietMode) {
                    std::cerr << "[ERROR] Subfolder '" << wideToUtf8(subPath) << "' not found on device '"
                              << wideToUtf8(targetDev->friendlyName) << "'.\n";
                }
                return nullptr;
            }
            queue.push_back({ currentObj, 0u, 0 });
        }

        // 5. Cross-folder coalesced BFS traversal with bulk property fetching & hang fail-fast
        bool isInteractive = (!cfg.quietMode && _isatty(_fileno(stderr)) != 0);
        if (isInteractive) {
            HANDLE hErr = GetStdHandle(STD_ERROR_HANDLE);
            DWORD mode = 0;
            if (GetConsoleMode(hErr, &mode)) {
                SetConsoleMode(hErr, mode | 0x0004);
            }
        } else if (!cfg.quietMode) {
            std::fprintf(stderr, "[AllocSight] Connecting to portable device '%s' (%s bulk MTP%s) and starting scan...\n",
                wideToUtf8(targetDev->friendlyName).c_str(),
                bulkSupported ? "enabled" : "fallback",
                cfg.needModifiedTime ? "" : ", fast-5key");
            std::fflush(stderr);
        }

        auto lastTickerTime = std::chrono::steady_clock::now();
        constexpr DWORD kEnumBatchSize = 256;
        constexpr size_t kBulkCoalesceTarget = 512;
        std::vector<LPWSTR> rawObjIds(kEnumBatchSize, nullptr);
        std::vector<PendingChild> pending;
        pending.reserve(kBulkCoalesceTarget + kEnumBatchSize);
        std::vector<LPWSTR> batchPtrs;
        batchPtrs.reserve(kBulkCoalesceTarget + kEnumBatchSize);

        HRESULT fatalTransportHr = S_OK;
        int consecutiveFatalErrors = 0;
        uint64_t skippedHungDirs = 0;

        // Lightweight liveness check to distinguish a single hung/restricted folder from a dead/locked USB session
        auto probeDeviceAlive = [&]() -> bool {
            ComPtr<IPortableDeviceValues> pvDev;
            HRESULT hrProbe = pProps->GetValues(WPD_DEVICE_OBJECT_ID, pNameKeys.get(), &pvDev);
            return SUCCEEDED(hrProbe) || !isFatalWpdTransportError(hrProbe);
        };

        auto flushPendingBatch = [&]() {
            if (pending.empty()) return;

            batchPtrs.clear();
            batchPtrs.reserve(pending.size());
            uint32_t firstParent = pending[0].parentSlotIdx;
            int firstDepth = pending[0].depth;
            bool singleParent = true;
            for (const auto& p : pending) {
                batchPtrs.push_back(const_cast<LPWSTR>(p.objectId.c_str()));
                if (p.parentSlotIdx != firstParent || p.depth != firstDepth) {
                    singleParent = false;
                }
            }

            std::unordered_map<std::wstring_view, size_t> idToPendingIdx;
            if (!singleParent) {
                idToPendingIdx.reserve(pending.size() * 2);
                for (size_t i = 0; i < pending.size(); ++i) {
                    idToPendingIdx.emplace(std::wstring_view(pending[i].objectId), i);
                }
            }

            HRESULT batchFatalHr = S_OK;
            auto metas = fetchBatchProperties(
                batchPtrs.data(),
                static_cast<DWORD>(batchPtrs.size()),
                pProps.get(), pBulk.get(), bulkSupported,
                pObjKeys.get(), pMinFallbackKeys.get(),
                /*nameOnly=*/false, &batchFatalHr);

            uint64_t bFiles = 0, bDirs = 0;
            int64_t bBytes = 0;
            for (const auto& m : metas) {
                uint32_t parentIdx = firstParent;
                int itemDepth = firstDepth;
                if (!singleParent) {
                    auto it = idToPendingIdx.find(std::wstring_view(m.objectId));
                    if (it == idToPendingIdx.end()) continue;
                    parentIdx = pending[it->second].parentSlotIdx;
                    itemDepth = pending[it->second].depth;
                }

                wchar_t* nameBuf = arena.copyWideString(m.name.c_str(), m.name.size());
                FsNode* childNode = arena.create<FsNode>();
                childNode->kind = m.isContainer ? EntryKind::Directory : EntryKind::RegularFile;
                childNode->name = std::wstring_view(nameBuf, m.name.size());
                childNode->logicalBytes = m.isContainer ? 0 : m.size;
                childNode->allocatedBytes = childNode->logicalBytes;
                childNode->modifiedAt = m.modifiedAt;
                childNode->parent = dirSlots[parentIdx].node;

                if (m.isContainer) {
                    dirSlots[parentIdx].dirs.push_back(childNode);
                    ++bDirs;
                    if (cfg.maxScanDepth < 0 || itemDepth < cfg.maxScanDepth) {
                        uint32_t newSlotIdx = static_cast<uint32_t>(dirSlots.size());
                        dirSlots.push_back(DirSlot{ childNode, {}, {} });
                        queue.push_back({ m.objectId, newSlotIdx, itemDepth + 1 });
                    }
                } else {
                    dirSlots[parentIdx].files.push_back(childNode);
                    ++bFiles;
                    bBytes += childNode->logicalBytes;
                }
            }

            pending.clear();

            if (bDirs)  telemetry.dirsCount.fetch_add(bDirs, std::memory_order_relaxed);
            if (bFiles) telemetry.filesCount.fetch_add(bFiles, std::memory_order_relaxed);
            if (bBytes) {
                telemetry.logicalTotal.fetch_add(bBytes, std::memory_order_relaxed);
                telemetry.allocatedTotal.fetch_add(bBytes, std::memory_order_relaxed);
            }

            if (FAILED(batchFatalHr)) {
                ++consecutiveFatalErrors;
                if (consecutiveFatalErrors >= 2 || !probeDeviceAlive()) {
                    fatalTransportHr = batchFatalHr;
                } else {
                    ++skippedHungDirs;
                }
            } else {
                consecutiveFatalErrors = 0;
            }

            if (!cfg.quietMode) {
                auto now = std::chrono::steady_clock::now();
                auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastTickerTime).count();
                if (isInteractive && elapsedMs >= 120) {
                    lastTickerTime = now;
                    std::fprintf(stderr, "\r\x1b[2K[Scanning MTP%s: %llu files, %llu dirs | %s] ",
                        bulkSupported ? " Bulk" : "",
                        static_cast<unsigned long long>(telemetry.filesCount.load(std::memory_order_relaxed)),
                        static_cast<unsigned long long>(telemetry.dirsCount.load(std::memory_order_relaxed)),
                        humanBytes(telemetry.logicalTotal.load(std::memory_order_relaxed)).c_str());
                    std::fflush(stderr);
                } else if (!isInteractive && elapsedMs >= 3000) {
                    lastTickerTime = now;
                    std::fprintf(stderr, "[AllocSight MTP Progress] %llu files, %llu dirs scanned | %s\n",
                        static_cast<unsigned long long>(telemetry.filesCount.load(std::memory_order_relaxed)),
                        static_cast<unsigned long long>(telemetry.dirsCount.load(std::memory_order_relaxed)),
                        humanBytes(telemetry.logicalTotal.load(std::memory_order_relaxed)).c_str());
                    std::fflush(stderr);
                }
            }
        };

        while ((!queue.empty() || !pending.empty()) && SUCCEEDED(fatalTransportHr)) {
            if (g_cancelRequested.load(std::memory_order_relaxed)) {
                telemetry.wasCancelled.store(true, std::memory_order_relaxed);
                break;
            }

            if (queue.empty()) {
                flushPendingBatch();
                continue;
            }

            FolderQueueItem item = std::move(queue.front());
            queue.pop_front();

            ComPtr<IEnumPortableDeviceObjectIDs> pEnum;
            HRESULT hrEnum = pContent->EnumObjects(0, item.objectId.c_str(), nullptr, &pEnum);
            if (FAILED(hrEnum) || !pEnum) {
                telemetry.accessErrors.fetch_add(1, std::memory_order_relaxed);
                if (item.dirSlotIdx < dirSlots.size() && dirSlots[item.dirSlotIdx].node &&
                    telemetry.inaccessibleRecorded.load(std::memory_order_relaxed) < ScanTelemetry::kMaxInaccessibleEntries) {
                    telemetry.recordInaccessiblePath(dirSlots[item.dirSlotIdx].node->fullPath());
                }
                if (isFatalWpdTransportError(hrEnum)) {
                    ++consecutiveFatalErrors;
                    if (item.depth == 0 || consecutiveFatalErrors >= 2 || !probeDeviceAlive()) {
                        fatalTransportHr = hrEnum;
                        break;
                    }
                    // Single unresponsive/restricted folder: skip it and continue scanning the rest of the phone!
                    ++skippedHungDirs;
                    if (!cfg.quietMode) {
                        std::string dirLabel = (item.dirSlotIdx < dirSlots.size() && dirSlots[item.dirSlotIdx].node)
                            ? wideToUtf8(dirSlots[item.dirSlotIdx].node->name) : wideToUtf8(item.objectId);
                        std::fprintf(stderr,
                            "\n[AllocSight] Skipped unresponsive MTP folder '%s' (0x%08lX) — device still online, continuing full scan...\n",
                            dirLabel.c_str(), static_cast<unsigned long>(hrEnum));
                        std::fflush(stderr);
                    }
                }
                continue;
            }
            consecutiveFatalErrors = 0;

            DWORD fetched = 0;
            while (SUCCEEDED(fatalTransportHr)) {
                HRESULT hrNext = pEnum->Next(kEnumBatchSize, rawObjIds.data(), &fetched);
                if (FAILED(hrNext)) {
                    telemetry.accessErrors.fetch_add(1, std::memory_order_relaxed);
                    if (isFatalWpdTransportError(hrNext)) {
                        ++consecutiveFatalErrors;
                        if (consecutiveFatalErrors >= 2 || !probeDeviceAlive()) {
                            fatalTransportHr = hrNext;
                        } else {
                            ++skippedHungDirs;
                        }
                    }
                    break;
                }
                if (fetched == 0) break;

                if (g_cancelRequested.load(std::memory_order_relaxed)) {
                    for (DWORD k = 0; k < fetched; ++k) CoTaskMemFree(rawObjIds[k]);
                    telemetry.wasCancelled.store(true, std::memory_order_relaxed);
                    break;
                }

                for (DWORD k = 0; k < fetched; ++k) {
                    if (rawObjIds[k]) {
                        pending.push_back(PendingChild{ std::wstring(rawObjIds[k]), item.dirSlotIdx, item.depth });
                        CoTaskMemFree(rawObjIds[k]);
                        rawObjIds[k] = nullptr;
                    }
                }

                if (pending.size() >= kBulkCoalesceTarget) {
                    flushPendingBatch();
                }
            }

            if (queue.empty() && !pending.empty() && SUCCEEDED(fatalTransportHr) &&
                !g_cancelRequested.load(std::memory_order_relaxed)) {
                flushPendingBatch();
            }
        }

        // Finalize contiguous [dirs..., files...] pointer slices for every directory slot
        for (auto& slot : dirSlots) {
            size_t totalCh = slot.dirs.size() + slot.files.size();
            if (totalCh == 0 || !slot.node) continue;
            FsNode** ptrArray = arena.allocNodePointers(totalCh);
            if (!slot.dirs.empty()) {
                std::memcpy(ptrArray, slot.dirs.data(), slot.dirs.size() * sizeof(FsNode*));
            }
            if (!slot.files.empty()) {
                std::memcpy(ptrArray + slot.dirs.size(), slot.files.data(), slot.files.size() * sizeof(FsNode*));
            }
            slot.node->children.assignFromArena(ptrArray, static_cast<uint32_t>(totalCh));
        }

        if (isInteractive) {
            std::fprintf(stderr, "\r\x1b[2K");
            std::fflush(stderr);
        }

        if (FAILED(fatalTransportHr)) {
            telemetry.wasCancelled.store(true, std::memory_order_relaxed);
            if (!cfg.quietMode) {
                std::fprintf(stderr,
                    "[WARNING] USB MTP session stopped responding (HRESULT 0x%08lX — phone screen locked, USB stalled, or cable disconnected).\n"
                    "          Returning partial scan results collected so far. Keep phone unlocked or switch to ADB mode ('adb:0') for deep full-phone scans.\n",
                    static_cast<unsigned long>(fatalTransportHr));
                std::fflush(stderr);
            }
        } else if (skippedHungDirs > 0 && !cfg.quietMode) {
            std::fprintf(stderr,
                "[AllocSight] Note: Skipped %llu unresponsive/restricted MTP folder(s) while completing the rest of the scan.\n",
                static_cast<unsigned long long>(skippedHungDirs));
            std::fflush(stderr);
        }

        if (telemetry.filesCount.load(std::memory_order_relaxed) == 0 &&
            telemetry.dirsCount.load(std::memory_order_relaxed) == 0 &&
            !g_cancelRequested.load(std::memory_order_relaxed) &&
            SUCCEEDED(fatalTransportHr) &&
            !cfg.quietMode) {
            std::cerr << "[WARNING] Portable device scanned 0 files and 0 folders.\n"
                      << "If your mobile phone is connected, please check:\n"
                      << "  1. Unlock your phone screen (enter PIN / fingerprint).\n"
                      << "  2. Change USB connection mode from 'Charging only' to 'File Transfer / MTP'.\n"
                      << "  3. Accept any USB authorization prompt on your phone screen.\n";
        }

        root->aggregateBottomUp();
        telemetry.threadsUsed = 1;

        // Persist fresh MTP snapshot cache for 180s reuse if scan completed cleanly without USB disconnect/cancel
        if (SUCCEEDED(fatalTransportHr) &&
            !telemetry.wasCancelled.load(std::memory_order_relaxed) &&
            (telemetry.filesCount.load(std::memory_order_relaxed) > 0 ||
             telemetry.dirsCount.load(std::memory_order_relaxed) > 0)) {
            saveMtpSnapshot(mtpSnapPath, targetDev->deviceId, subPath, cfg.maxScanDepth,
                            cfg.needModifiedTime, liveTotalCap, liveFreeCap, root);
        }

        return FsNodePtr(root, FsNodeDeleter{std::move(rootArena)});
    }
};

} // namespace allocsight
