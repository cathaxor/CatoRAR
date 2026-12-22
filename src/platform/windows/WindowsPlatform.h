#pragma once

#include "core/Types.h"
#include "settings/AppSettings.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace catorar {

class WindowsPlatform {
public:
    // Apply dark/light title bar & optional Windows 11 Mica backdrop (safe no-op fallback on Win10).
    static void applyWindowBackdrop(void* hwnd, bool darkMode, bool enableMica);

    // Query Windows dark/light preference & system accent color (#RRGGBB).
    static bool isSystemDarkTheme();
    static bool allowsClientAnimations();
    static std::string systemAccentColorHex();
    static bool isWindows11OrGreater();
    static std::string osVersionSummary();

    // Open file explicitly with Windows default shell handler or select in Explorer.
    static bool openWithDefaultApp(const std::filesystem::path& path);
    static bool revealInExplorer(const std::filesystem::path& path);

    // Per-user HKCU Explorer context menu registration (no admin required, never forces default apps).
    static Error applyExplorerContextMenu(const ExplorerMenuToggles& toggles, const std::filesystem::path& guiExePath);
    static Error removeExplorerContextMenu();

    // Optional per-user HKCU ProgID & OpenWith registration (does not hijack UserChoice).
    static Error registerUserFileAssociations(const std::vector<std::string>& extensions, const std::filesystem::path& guiExePath);
    static Error unregisterUserFileAssociations();
};

// RAII guard preventing Windows sleep while compressing/extracting.
class PowerExecutionGuard {
public:
    PowerExecutionGuard();
    ~PowerExecutionGuard();
    PowerExecutionGuard(const PowerExecutionGuard&) = delete;
    PowerExecutionGuard& operator=(const PowerExecutionGuard&) = delete;
};

} // namespace catorar
