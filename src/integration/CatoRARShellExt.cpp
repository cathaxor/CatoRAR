// CatoRARShellExt.cpp — Native Windows COM IContextMenu / IShellExtInit Shell Extension
// Copyright (c) 2026 CatHaxor (https://cathaxor.com) — MIT License
// Supports multi-file & multi-folder Windows Explorer selections cleanly without admin elevation.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include <strsafe.h>

#include <atomic>
#include <filesystem>
#include <string>
#include <vector>

namespace {

// Unique CLSID for CatoRAR Shell Extension: {C7A09A21-7C5C-4F10-9B2A-CA70AA202601}
static const CLSID CLSID_CatoRARShellExt = {
    0xC7A09A21, 0x7C5C, 0x4F10, {0x9B, 0x2A, 0xCA, 0x70, 0xAA, 0x20, 0x26, 0x01}
};

std::atomic<LONG> g_dllRefCount{0};
HINSTANCE g_hInst = nullptr;

enum MenuCmdId : UINT {
    CMD_OPEN = 0,
    CMD_ADD_ARCHIVE,
    CMD_ADD_ZIP,
    CMD_ADD_7Z,
    CMD_EXTRACT_FILES,
    CMD_EXTRACT_HERE,
    CMD_EXTRACT_FOLDER,
    CMD_TEST,
    CMD_CHECKSUM,
    CMD_COUNT
};

std::wstring locateCatoRarExe() {
    wchar_t buf[MAX_PATH * 4]{};
    if (::GetModuleFileNameW(g_hInst, buf, static_cast<DWORD>(std::size(buf))) > 0) {
        std::filesystem::path exe = std::filesystem::path(buf).parent_path() / L"CatoRAR.exe";
        if (std::filesystem::exists(exe)) return exe.wstring();
    }
    return L"CatoRAR.exe";
}

class CatoRARContextMenu final : public IShellExtInit, public IContextMenu {
public:
    CatoRARContextMenu() { ++g_dllRefCount; }
    ~CatoRARContextMenu() { --g_dllRefCount; }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IShellExtInit) {
            *ppv = static_cast<IShellExtInit*>(this);
        } else if (riid == IID_IContextMenu) {
            *ppv = static_cast<IContextMenu*>(this);
        } else {
            *ppv = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_;
        if (r == 0) delete this;
        return r;
    }

    HRESULT STDMETHODCALLTYPE Initialize(PCIDLIST_ABSOLUTE, IDataObject* pDataObj, HKEY) override {
        selectedFiles_.clear();
        if (!pDataObj) return E_INVALIDARG;

        FORMATETC fe = {CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        STGMEDIUM stm{};
        if (FAILED(pDataObj->GetData(&fe, &stm))) return E_FAIL;

        HDROP hDrop = static_cast<HDROP>(::GlobalLock(stm.hGlobal));
        if (hDrop) {
            const UINT count = ::DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
            for (UINT i = 0; i < count; ++i) {
                const UINT len = ::DragQueryFileW(hDrop, i, nullptr, 0);
                if (len > 0) {
                    std::wstring path(len, L'\0');
                    ::DragQueryFileW(hDrop, i, path.data(), len + 1);
                    selectedFiles_.push_back(std::move(path));
                }
            }
            ::GlobalUnlock(stm.hGlobal);
        }
        ::ReleaseStgMedium(&stm);
        return selectedFiles_.empty() ? E_FAIL : S_OK;
    }

    HRESULT STDMETHODCALLTYPE QueryContextMenu(HMENU hMenu, UINT indexMenu, UINT idCmdFirst, UINT, UINT uFlags) override {
        if (uFlags & CMF_DEFAULTONLY) return MAKE_HRESULT(SEVERITY_SUCCESS, 0, 0);

        HMENU sub = ::CreatePopupMenu();
        if (!sub) return E_OUTOFMEMORY;

        ::InsertMenuW(sub, 0, MF_BYPOSITION | MF_STRING, idCmdFirst + CMD_OPEN, L"Open with CatoRAR");
        ::InsertMenuW(sub, 1, MF_BYPOSITION | MF_STRING, idCmdFirst + CMD_ADD_ARCHIVE, L"Add to archive...");
        ::InsertMenuW(sub, 2, MF_BYPOSITION | MF_STRING, idCmdFirst + CMD_ADD_ZIP, L"Add to ZIP");
        ::InsertMenuW(sub, 3, MF_BYPOSITION | MF_STRING, idCmdFirst + CMD_ADD_7Z, L"Add to 7Z");
        ::InsertMenuW(sub, 4, MF_BYPOSITION | MF_SEPARATOR, 0, nullptr);
        ::InsertMenuW(sub, 5, MF_BYPOSITION | MF_STRING, idCmdFirst + CMD_EXTRACT_FILES, L"Extract files...");
        ::InsertMenuW(sub, 6, MF_BYPOSITION | MF_STRING, idCmdFirst + CMD_EXTRACT_HERE, L"Extract here");
        ::InsertMenuW(sub, 7, MF_BYPOSITION | MF_STRING, idCmdFirst + CMD_EXTRACT_FOLDER, L"Extract to folder");
        ::InsertMenuW(sub, 8, MF_BYPOSITION | MF_SEPARATOR, 0, nullptr);
        ::InsertMenuW(sub, 9, MF_BYPOSITION | MF_STRING, idCmdFirst + CMD_TEST, L"Test archive");
        ::InsertMenuW(sub, 10, MF_BYPOSITION | MF_STRING, idCmdFirst + CMD_CHECKSUM, L"Calculate checksum (CRC32 / SHA-256)");

        MENUITEMINFOW mii{};
        mii.cbSize = sizeof(mii);
        mii.fMask = MIIM_SUBMENU | MIIM_STRING | MIIM_ID;
        mii.wID = idCmdFirst + CMD_COUNT;
        mii.hSubMenu = sub;
        mii.dwTypeData = const_cast<LPWSTR>(L"CatoRAR");
        ::InsertMenuItemW(hMenu, indexMenu, TRUE, &mii);

        return MAKE_HRESULT(SEVERITY_SUCCESS, 0, CMD_COUNT + 1);
    }

    HRESULT STDMETHODCALLTYPE InvokeCommand(CMINVOKECOMMANDINFO* pici) override {
        if (!pici || HIWORD(pici->lpVerb) != 0) return E_INVALIDARG;
        const UINT id = LOWORD(pici->lpVerb);
        if (id >= CMD_COUNT || selectedFiles_.empty()) return E_INVALIDARG;

        std::wstring args;
        switch (id) {
            case CMD_OPEN: break;
            case CMD_ADD_ARCHIVE: args = L"--add "; break;
            case CMD_ADD_ZIP: args = L"--quick-zip "; break;
            case CMD_ADD_7Z: args = L"--quick-7z "; break;
            case CMD_EXTRACT_FILES: args = L"--extract "; break;
            case CMD_EXTRACT_HERE: args = L"--extract-here "; break;
            case CMD_EXTRACT_FOLDER: args = L"--extract-folder "; break;
            case CMD_TEST: args = L"--test "; break;
            case CMD_CHECKSUM: args = L"--hash "; break;
            default: return E_INVALIDARG;
        }
        for (const auto& f : selectedFiles_) {
            args += L"\"" + f + L"\" ";
        }

        const std::wstring exe = locateCatoRarExe();
        ::ShellExecuteW(pici->hwnd, L"open", exe.c_str(), args.c_str(), nullptr, SW_SHOWNORMAL);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetCommandString(UINT_PTR idCmd, UINT uFlags, UINT*, CHAR* pszName, UINT cchMax) override {
        if (idCmd >= CMD_COUNT || !pszName || cchMax == 0) return E_INVALIDARG;
        if (uFlags == GCS_HELPTEXTW) {
            ::StringCchCopyW(reinterpret_cast<PWSTR>(pszName), cchMax, L"CatoRAR Archive Manager action");
            return S_OK;
        }
        return E_NOTIMPL;
    }

private:
    std::atomic<ULONG> ref_{1};
    std::vector<std::wstring> selectedFiles_;
};

class ClassFactory final : public IClassFactory {
public:
    ClassFactory() { ++g_dllRefCount; }
    ~ClassFactory() { --g_dllRefCount; }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IClassFactory) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* pOuter, REFIID riid, void** ppv) override {
        if (pOuter) return CLASS_E_NOAGGREGATION;
        auto* obj = new CatoRARContextMenu();
        const HRESULT hr = obj->QueryInterface(riid, ppv);
        obj->Release();
        return hr;
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL fLock) override {
        if (fLock) ++g_dllRefCount;
        else --g_dllRefCount;
        return S_OK;
    }

private:
    std::atomic<ULONG> ref_{1};
};

} // namespace

BOOL WINAPI DllMain(HINSTANCE hInst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_hInst = hInst;
        ::DisableThreadLibraryCalls(hInst);
    }
    return TRUE;
}

STDAPI DllCanUnloadNow() {
    return g_dllRefCount.load() == 0 ? S_OK : S_FALSE;
}

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID* ppv) {
    if (rclsid != CLSID_CatoRARShellExt) return CLASS_E_CLASSNOTAVAILABLE;
    auto* factory = new ClassFactory();
    const HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}
