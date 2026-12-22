#pragma once

#include "archive/IArchiveBackend.h"
#include "core/FormatCapabilities.h"
#include "core/Types.h"

#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace catorar {

struct DuplicateGroup {
    uint64_t fileSize = 0;
    uint32_t crc32 = 0;
    std::vector<ArchiveEntry> entries;
};

struct BackendStatus {
    std::string name;
    std::string version;
    bool available = false;
    std::string detail;
};

class ArchiveEngine {
public:
    ArchiveEngine();
    ~ArchiveEngine();

    bool isSevenZipAvailable() const;
    std::vector<BackendStatus> backendStatuses() const;
    const std::vector<FormatCapability>& formatCapabilities() const;

    Result<std::pair<ArchiveInfo, std::vector<ArchiveEntry>>> openAndList(
        const std::filesystem::path& archivePath,
        const std::string& password = {},
        PasswordCallback passwordCb = nullptr,
        OperationControl* control = nullptr) const;

    Error extract(
        const std::filesystem::path& archivePath,
        const ExtractOptions& options,
        ProgressCallback progressCb = nullptr,
        PasswordCallback passwordCb = nullptr,
        OverwriteCallback overwriteCb = nullptr,
        OperationControl* control = nullptr) const;

    Result<std::vector<uint8_t>> extractEntryToMemory(
        const std::filesystem::path& archivePath,
        const std::string& internalPath,
        uint64_t maxBytes = 8 * 1024 * 1024,
        const std::string& password = {},
        PasswordCallback passwordCb = nullptr,
        OperationControl* control = nullptr) const;

    Error create(
        const std::vector<std::filesystem::path>& inputs,
        const CreateOptions& options,
        ProgressCallback progressCb = nullptr,
        OperationControl* control = nullptr) const;

    Result<TestReport> test(
        const std::filesystem::path& archivePath,
        const std::string& password = {},
        PasswordCallback passwordCb = nullptr,
        ProgressCallback progressCb = nullptr,
        OperationControl* control = nullptr) const;

    // Archive modification operations (verified temp rebuild for safety across all writable formats)
    Error addFilesToArchive(
        const std::filesystem::path& archivePath,
        const std::vector<std::filesystem::path>& filesToAdd,
        const std::string& targetSubfolder = {},
        const std::string& password = {},
        ProgressCallback progressCb = nullptr,
        OperationControl* control = nullptr) const;

    Error deleteEntriesFromArchive(
        const std::filesystem::path& archivePath,
        const std::vector<std::string>& pathsToDelete,
        const std::string& password = {},
        ProgressCallback progressCb = nullptr,
        OperationControl* control = nullptr) const;

    Error renameEntryInArchive(
        const std::filesystem::path& archivePath,
        const std::string& oldInternalPath,
        const std::string& newInternalPath,
        const std::string& password = {},
        ProgressCallback progressCb = nullptr,
        OperationControl* control = nullptr) const;

    Error convertArchive(
        const std::filesystem::path& sourceArchive,
        const CreateOptions& targetOptions,
        const std::string& sourcePassword = {},
        ProgressCallback progressCb = nullptr,
        PasswordCallback passwordCb = nullptr,
        OperationControl* control = nullptr) const;

    // Utilities
    static std::vector<ArchiveEntry> searchEntries(
        const std::vector<ArchiveEntry>& entries,
        const std::string& query,
        bool caseSensitive = false);

    static std::vector<DuplicateGroup> findDuplicates(const std::vector<ArchiveEntry>& entries);

    static Result<std::vector<BenchmarkResult>> runBenchmark(
        uint32_t threads = 0,
        uint64_t dataSizeBytes = 16ULL * 1024 * 1024,
        ProgressCallback progressCb = nullptr,
        OperationControl* control = nullptr);

private:
    IArchiveBackend* selectReadBackend(ArchiveFormat fmt) const;
    IArchiveBackend* selectWriteBackend(const CreateOptions& opts) const;

    std::unique_ptr<IArchiveBackend> sevenZip_;
    std::unique_ptr<IArchiveBackend> libArchive_;
};

} // namespace catorar
