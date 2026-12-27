#pragma once

#include "core/Types.h"
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace catorar {

enum class ThemeMode {
    Dark = 0,
    Light,
    System
};

enum class UiDensity {
    Compact = 0,
    Normal,
    Comfortable
};

enum class BrowserViewMode {
    Details = 0,
    List,
    LargeIcons,
    SmallIcons,
    Grid
};

struct CompressionProfile {
    std::string name;
    ArchiveFormat format = ArchiveFormat::SevenZip;
    CompressionLevel level = CompressionLevel::Normal;
    CompressionMethod method = CompressionMethod::Lzma2;
    uint64_t dictionarySizeBytes = 16ULL * 1024 * 1024;
    uint32_t wordSize = 32;
    uint64_t solidBlockSizeBytes = 0;
    uint32_t threadCount = 0;
    EncryptionMethod encryption = EncryptionMethod::None;
    bool encryptHeaders = false;
};

struct ExplorerMenuToggles {
    bool enabled = false;
    bool openWithCatoRAR = true;
    bool addToArchive = true;
    bool addToZip = true;
    bool addTo7z = true;
    bool compressAndEmail = false;
    bool extractFiles = true;
    bool extractHere = true;
    bool extractToFolder = true;
    bool testArchive = true;
    bool calculateChecksum = true;
};

struct AppSettings {
    // Appearance
    ThemeMode themeMode = ThemeMode::Dark;
    std::string accentColorHex = "#7C5CFC";
    bool useSystemAccentColor = false;
    bool enableMicaBackdrop = true;
    int fontSizePt = 9;
    UiDensity density = UiDensity::Compact;
    int toolbarIconSize = 16;
    bool showSidebar = true;
    bool showPreviewPanel = false;
    bool enableAnimations = true;
    BrowserViewMode defaultViewMode = BrowserViewMode::Details;
    std::string language = "en"; // "en" or "bn"

    // Compression
    ArchiveFormat defaultFormat = ArchiveFormat::SevenZip;
    CompressionLevel defaultLevel = CompressionLevel::Normal;
    CompressionMethod defaultMethod = CompressionMethod::Lzma2;
    uint32_t cpuThreadLimit = 0; // 0 = auto
    uint64_t memoryLimitMiB = 0; // 0 = auto
    std::vector<CompressionProfile> profiles;

    // Extraction
    std::string defaultExtractPath;
    OverwritePolicy defaultOverwritePolicy = OverwritePolicy::Ask;
    bool openFolderAfterExtract = true;
    bool preserveTimestamps = true;
    std::string customTempDir;

    // Integration
    ExplorerMenuToggles contextMenu;
    std::vector<std::string> associatedExtensions;

    // Advanced & Security
    bool autoCleanTempOnExit = true;
    bool enableLogging = false;
    int maxConcurrentOps = 2;
    SecurityLimits securityLimits;
    bool restoreTabsOnStartup = false;

    // History & Favorites
    std::vector<std::string> recentArchives;
    std::vector<std::string> recentExtractDestinations;
    std::vector<std::string> favoritePaths;

    static AppSettings defaults();
};

class SettingsStore {
public:
    static bool isPortableMode();
    static std::filesystem::path defaultSettingsPath();
    static AppSettings load(const std::filesystem::path& path = {});
    static Error save(const AppSettings& settings, const std::filesystem::path& path = {});

    // DPAPI encrypted password protection (never writes plaintext secrets to disk)
    static Result<std::string> protectSecretDpapi(const std::string& plaintext);
    static Result<std::string> unprotectSecretDpapi(const std::string& base64Cipher);

    // Cryptographically strong random password generator (Windows BCryptGenRandom)
    static std::string generateSecurePassword(size_t length = 20, bool includeSymbols = true);

    // Returns 0..100 strength score and descriptive label
    static std::pair<int, std::string> evaluatePasswordStrength(const std::string& password);
};

} // namespace catorar
