#include "platform/windows/WindowsPlatform.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#endif

#include <cstdio>
#include <sstream>

namespace catorar {

bool WindowsPlatform::allowsClientAnimations() {
#ifdef _WIN32
    BOOL enabled = TRUE;
    return !::SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0) || enabled;
#else
    return true;
#endif
}

namespace {

#ifdef _WIN32
constexpr DWORD kDwmwaUseImmersiveDarkMode = 20;
constexpr DWORD kDwmwaSystemBackdropType = 38;
constexpr DWORD kDwmSbtNone = 1;
constexpr DWORD kDwmSbtMainWindow = 2; // Mica

bool writeRegString(HKEY root, const std::wstring& subKey, const std::wstring& name, const std::wstring& value) {
    HKEY hKey = nullptr;
    if (::RegCreateKeyExW(root, subKey.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    const LONG rc = ::RegSetValueExW(
        hKey, name.empty() ? nullptr : name.c_str(), 0, REG_SZ,
        reinterpret_cast<const BYTE*>(value.c_str()),
        static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    ::RegCloseKey(hKey);
    return rc == ERROR_SUCCESS;
}

void deleteRegTree(HKEY root, const std::wstring& subKey) {
    ::RegDeleteTreeW(root, subKey.c_str());
}

void addShellVerb(const std::wstring& parentKey, const std::wstring& verbKey,
                  const std::wstring& label, const std::wstring& iconExe,
                  const std::wstring& command) {
    const std::wstring base = parentKey + L"\\shell\\" + verbKey;
    writeRegString(HKEY_CURRENT_USER, base, L"MUIVerb", label);
    writeRegString(HKEY_CURRENT_USER, base, L"Icon", L"\"" + iconExe + L"\",0");
    writeRegString(HKEY_CURRENT_USER, base + L"\\command", L"", command);
}
#endif

} // namespace

bool WindowsPlatform::isWindows11OrGreater() {
#ifdef _WIN32
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
    if (ntdll) {
        auto fn = reinterpret_cast<RtlGetVersionFn>(::GetProcAddress(ntdll, "RtlGetVersion"));
        if (fn) {
            OSVERSIONINFOW info{};
            info.dwOSVersionInfoSize = sizeof(info);
            if (fn(&info) == 0) {
                return info.dwMajorVersion > 10 || (info.dwMajorVersion == 10 && info.dwBuildNumber >= 22000);
            }
        }
    }
#endif
    return false;
}

std::string WindowsPlatform::osVersionSummary() {
#ifdef _WIN32
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
    if (ntdll) {
        auto fn = reinterpret_cast<RtlGetVersionFn>(::GetProcAddress(ntdll, "RtlGetVersion"));
        if (fn) {
            OSVERSIONINFOW info{};
            info.dwOSVersionInfoSize = sizeof(info);
            if (fn(&info) == 0) {
                std::ostringstream oss;
                oss << (info.dwBuildNumber >= 22000 ? "Windows 11" : "Windows 10")
                    << " (Build " << info.dwMajorVersion << "." << info.dwMinorVersion << "." << info.dwBuildNumber << ")";
                return oss.str();
            }
        }
    }
#endif
    return "Windows x64";
}

void WindowsPlatform::applyWindowBackdrop(void* hwndPtr, bool darkMode, bool enableMica) {
#ifdef _WIN32
    if (!hwndPtr) return;
    HWND hwnd = static_cast<HWND>(hwndPtr);
    const BOOL dark = darkMode ? TRUE : FALSE;
    ::DwmSetWindowAttribute(hwnd, kDwmwaUseImmersiveDarkMode, &dark, sizeof(dark));

    if (isWindows11OrGreater()) {
        const DWORD backdrop = enableMica ? kDwmSbtMainWindow : kDwmSbtNone;
        ::DwmSetWindowAttribute(hwnd, kDwmwaSystemBackdropType, &backdrop, sizeof(backdrop));
    }
#else
    (void)hwndPtr; (void)darkMode; (void)enableMica;
#endif
}

bool WindowsPlatform::isSystemDarkTheme() {
#ifdef _WIN32
    DWORD val = 1;
    DWORD sz = sizeof(val);
    if (::RegGetValueW(HKEY_CURRENT_USER,
                       L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                       L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &val, &sz) == ERROR_SUCCESS) {
        return val == 0;
    }
#endif
    return true;
}

std::string WindowsPlatform::systemAccentColorHex() {
#ifdef _WIN32
    DWORD color = 0;
    BOOL opaque = FALSE;
    if (SUCCEEDED(::DwmGetColorizationColor(&color, &opaque))) {
        const unsigned r = (color >> 16) & 0xFF;
        const unsigned g = (color >> 8) & 0xFF;
        const unsigned b = color & 0xFF;
        char buf[16];
        std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", r, g, b);
        return std::string(buf);
    }
#endif
    return "#3B82F6";
}

bool WindowsPlatform::openWithDefaultApp(const std::filesystem::path& path) {
#ifdef _WIN32
    auto r = reinterpret_cast<intptr_t>(::ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    return r > 32;
#else
    (void)path;
    return false;
#endif
}

bool WindowsPlatform::revealInExplorer(const std::filesystem::path& path) {
#ifdef _WIN32
    std::wstring arg = L"/select,\"" + path.wstring() + L"\"";
    auto r = reinterpret_cast<intptr_t>(::ShellExecuteW(nullptr, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL));
    return r > 32;
#else
    (void)path;
    return false;
#endif
}

Error WindowsPlatform::applyExplorerContextMenu(const ExplorerMenuToggles& toggles, const std::filesystem::path& guiExePath) {
#ifdef _WIN32
    removeExplorerContextMenu();
    if (!toggles.enabled) return Error::success();

    const std::wstring exe = guiExePath.wstring();
    const std::wstring roots[] = {
        L"Software\\Classes\\*\\shell\\CatoRAR",
        L"Software\\Classes\\Directory\\shell\\CatoRAR"
    };

    for (const auto& root : roots) {
        writeRegString(HKEY_CURRENT_USER, root, L"MUIVerb", L"CatoRAR");
        writeRegString(HKEY_CURRENT_USER, root, L"Icon", L"\"" + exe + L"\",0");
        writeRegString(HKEY_CURRENT_USER, root, L"SubCommands", L"");

        if (toggles.openWithCatoRAR) {
            addShellVerb(root, L"01_Open", L"Open with CatoRAR", exe, L"\"" + exe + L"\" \"%1\"");
        }
        if (toggles.addToArchive) {
            addShellVerb(root, L"02_AddArchive", L"Add to archive...", exe, L"\"" + exe + L"\" --add \"%1\"");
        }
        if (toggles.addToZip) {
            addShellVerb(root, L"03_AddZip", L"Add to ZIP", exe, L"\"" + exe + L"\" --quick-zip \"%1\"");
        }
        if (toggles.addTo7z) {
            addShellVerb(root, L"04_Add7z", L"Add to 7Z", exe, L"\"" + exe + L"\" --quick-7z \"%1\"");
        }
        if (toggles.extractFiles) {
            addShellVerb(root, L"05_ExtractFiles", L"Extract files...", exe, L"\"" + exe + L"\" --extract \"%1\"");
        }
        if (toggles.extractHere) {
            addShellVerb(root, L"06_ExtractHere", L"Extract here", exe, L"\"" + exe + L"\" --extract-here \"%1\"");
        }
        if (toggles.extractToFolder) {
            addShellVerb(root, L"07_ExtractFolder", L"Extract to folder", exe, L"\"" + exe + L"\" --extract-folder \"%1\"");
        }
        if (toggles.testArchive) {
            addShellVerb(root, L"08_Test", L"Test archive", exe, L"\"" + exe + L"\" --test \"%1\"");
        }
        if (toggles.calculateChecksum) {
            addShellVerb(root, L"09_Checksum", L"Calculate checksum (CRC32 / SHA-256)", exe, L"\"" + exe + L"\" --hash \"%1\"");
        }
    }

    ::SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return Error::success();
#else
    (void)toggles; (void)guiExePath;
    return Error::success();
#endif
}

Error WindowsPlatform::removeExplorerContextMenu() {
#ifdef _WIN32
    deleteRegTree(HKEY_CURRENT_USER, L"Software\\Classes\\*\\shell\\CatoRAR");
    deleteRegTree(HKEY_CURRENT_USER, L"Software\\Classes\\Directory\\shell\\CatoRAR");
    ::SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
#endif
    return Error::success();
}

Error WindowsPlatform::registerUserFileAssociations(const std::vector<std::string>& extensions, const std::filesystem::path& guiExePath) {
#ifdef _WIN32
    const std::wstring exe = guiExePath.wstring();
    const std::wstring progId = L"CatoRAR.Archive";

    writeRegString(HKEY_CURRENT_USER, L"Software\\Classes\\" + progId, L"", L"CatoRAR Archive");
    writeRegString(HKEY_CURRENT_USER, L"Software\\Classes\\" + progId + L"\\DefaultIcon", L"", L"\"" + exe + L"\",0");
    writeRegString(HKEY_CURRENT_USER, L"Software\\Classes\\" + progId + L"\\shell\\open\\command", L"", L"\"" + exe + L"\" \"%1\"");

    // Register as an OpenWithProgids option without forcibly overwriting UserChoice
    for (const auto& extUtf8 : extensions) {
        std::wstring ext(extUtf8.begin(), extUtf8.end());
        if (ext.empty()) continue;
        if (ext[0] != L'.') ext = L"." + ext;
        writeRegString(HKEY_CURRENT_USER, L"Software\\Classes\\" + ext + L"\\OpenWithProgids", progId, L"");
    }

    // Register under RegisteredApplications so Windows Default Apps UI shows CatoRAR cleanly
    writeRegString(HKEY_CURRENT_USER, L"Software\\CatHaxor\\CatoRAR\\Capabilities", L"ApplicationName", L"CatoRAR");
    writeRegString(HKEY_CURRENT_USER, L"Software\\CatHaxor\\CatoRAR\\Capabilities", L"ApplicationDescription", L"CatoRAR — Advanced Windows Archive Manager");
    for (const auto& extUtf8 : extensions) {
        std::wstring ext(extUtf8.begin(), extUtf8.end());
        if (ext.empty()) continue;
        if (ext[0] != L'.') ext = L"." + ext;
        writeRegString(HKEY_CURRENT_USER, L"Software\\CatHaxor\\CatoRAR\\Capabilities\\FileAssociations", ext, progId);
    }
    writeRegString(HKEY_CURRENT_USER, L"Software\\RegisteredApplications", L"CatoRAR", L"Software\\CatHaxor\\CatoRAR\\Capabilities");
    ::SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
#else
    (void)extensions; (void)guiExePath;
#endif
    return Error::success();
}

Error WindowsPlatform::unregisterUserFileAssociations() {
#ifdef _WIN32
    deleteRegTree(HKEY_CURRENT_USER, L"Software\\Classes\\CatoRAR.Archive");
    deleteRegTree(HKEY_CURRENT_USER, L"Software\\CatHaxor\\CatoRAR\\Capabilities");
    HKEY hKey = nullptr;
    if (::RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\RegisteredApplications", 0, KEY_WRITE, &hKey) == ERROR_SUCCESS) {
        ::RegDeleteValueW(hKey, L"CatoRAR");
        ::RegCloseKey(hKey);
    }
    ::SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
#endif
    return Error::success();
}

PowerExecutionGuard::PowerExecutionGuard() {
#ifdef _WIN32
    ::SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);
#endif
}

PowerExecutionGuard::~PowerExecutionGuard() {
#ifdef _WIN32
    ::SetThreadExecutionState(ES_CONTINUOUS);
#endif
}

} // namespace catorar
