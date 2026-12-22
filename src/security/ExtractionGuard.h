#pragma once

#include "core/Types.h"
#include <cstdint>
#include <filesystem>
#include <string>

namespace catorar {

enum class PathValidationStatus {
    Safe = 0,
    EmptyPath,
    PathTraversal,
    AbsolutePath,
    AlternateDataStream,
    ReservedDeviceName,
    InvalidCharacter,
    SymlinkRejected,
    EscapesDestination,
    ReparsePointInTarget
};

struct PathValidationResult {
    PathValidationStatus status = PathValidationStatus::Safe;
    std::filesystem::path resolvedTargetPath;
    std::string normalizedRelativePath;
    std::string reason;

    bool isSafe() const { return status == PathValidationStatus::Safe; }
};

class ExtractionGuard {
public:
    explicit ExtractionGuard(std::filesystem::path destinationRoot, SecurityLimits limits = {});

    // Validate an archive entry's path and symlink flag before writing anything to disk.
    PathValidationResult validateEntryPath(const std::string& rawEntryPath,
                                           bool isSymlink,
                                           bool preserveDirectoryStructure) const;

    // Validate entry count and declared/actual byte budgets & compression ratio (zip-bomb defense).
    Error checkResourceBudget(uint64_t entryCountSoFar,
                              uint64_t entryBytesSoFar,
                              uint64_t totalBytesSoFar,
                              uint64_t archivePhysicalSize) const;

    // Static standalone check for Windows reserved device names (CON, NUL, COM1, etc.).
    static bool isWindowsReservedDeviceName(const std::string& component);

    // Check whether an existing filesystem path contains a Windows reparse point / junction / symlink.
    static bool isReparsePoint(const std::filesystem::path& p);

    // Propagate Mark-of-the-Web (Zone.Identifier ADS) from archive to extracted file if present.
    static void propagateMarkOfTheWeb(const std::filesystem::path& sourceArchive,
                                      const std::filesystem::path& extractedFile);

    // Read Zone.Identifier text from a file if present.
    static std::optional<std::string> readMarkOfTheWeb(const std::filesystem::path& filePath);

    // Harden process DLL search path against DLL hijacking on startup.
    static void hardenProcessDllSearchOrder();

    // Create a unique private temp directory under %TEMP%\CatoRAR\...
    static Result<std::filesystem::path> createSecureTempDir(const std::string& prefix = "work");

    // Best-effort recursive removal of a temporary directory.
    static void removeTempDir(const std::filesystem::path& dir);

    const std::filesystem::path& destinationRoot() const { return canonicalRoot_; }
    const SecurityLimits& limits() const { return limits_; }

private:
    std::filesystem::path canonicalRoot_;
    SecurityLimits limits_;
};

// RAII wrapper for temporary working directories.
class ScopedTempDir {
public:
    explicit ScopedTempDir(std::filesystem::path p = {}) : path_(std::move(p)) {}
    ~ScopedTempDir() {
        if (!path_.empty()) ExtractionGuard::removeTempDir(path_);
    }
    ScopedTempDir(const ScopedTempDir&) = delete;
    ScopedTempDir& operator=(const ScopedTempDir&) = delete;
    ScopedTempDir(ScopedTempDir&& other) noexcept : path_(std::move(other.path_)) { other.path_.clear(); }
    ScopedTempDir& operator=(ScopedTempDir&& other) noexcept {
        if (this != &other) {
            if (!path_.empty()) ExtractionGuard::removeTempDir(path_);
            path_ = std::move(other.path_);
            other.path_.clear();
        }
        return *this;
    }
    const std::filesystem::path& path() const { return path_; }
    bool valid() const { return !path_.empty(); }

private:
    std::filesystem::path path_;
};

} // namespace catorar
