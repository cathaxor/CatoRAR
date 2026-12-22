#pragma once

#include "core/Types.h"
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace catorar {

class IArchiveBackend {
public:
    virtual ~IArchiveBackend() = default;

    virtual std::string name() const = 0;
    virtual std::string version() const = 0;
    virtual bool isAvailable() const = 0;

    virtual bool supportsRead(ArchiveFormat fmt) const = 0;
    virtual bool supportsWrite(ArchiveFormat fmt) const = 0;
    virtual bool supportsPause() const = 0;

    virtual Result<std::pair<ArchiveInfo, std::vector<ArchiveEntry>>> list(
        const std::filesystem::path& archivePath,
        ArchiveFormat formatHint,
        const std::string& password,
        PasswordCallback passwordCb,
        OperationControl* control) = 0;

    virtual Error extract(
        const std::filesystem::path& archivePath,
        ArchiveFormat formatHint,
        const ExtractOptions& options,
        ProgressCallback progressCb,
        PasswordCallback passwordCb,
        OverwriteCallback overwriteCb,
        OperationControl* control) = 0;

    virtual Result<std::vector<uint8_t>> extractEntryToMemory(
        const std::filesystem::path& archivePath,
        ArchiveFormat formatHint,
        const std::string& internalPath,
        uint64_t maxBytes,
        const std::string& password,
        PasswordCallback passwordCb,
        OperationControl* control) = 0;

    virtual Error create(
        const std::vector<std::filesystem::path>& inputs,
        const CreateOptions& options,
        ProgressCallback progressCb,
        OperationControl* control) = 0;

    virtual Result<TestReport> test(
        const std::filesystem::path& archivePath,
        ArchiveFormat formatHint,
        const std::string& password,
        PasswordCallback passwordCb,
        ProgressCallback progressCb,
        OperationControl* control) = 0;
};

} // namespace catorar
