#pragma once

#include "archive/IArchiveBackend.h"

namespace catorar {

class LibArchiveBackend final : public IArchiveBackend {
public:
    LibArchiveBackend() = default;
    ~LibArchiveBackend() override = default;

    std::string name() const override { return "libarchive"; }
    std::string version() const override;
    bool isAvailable() const override { return true; }

    bool supportsRead(ArchiveFormat fmt) const override;
    bool supportsWrite(ArchiveFormat fmt) const override;
    bool supportsPause() const override { return true; }

    Result<std::pair<ArchiveInfo, std::vector<ArchiveEntry>>> list(
        const std::filesystem::path& archivePath,
        ArchiveFormat formatHint,
        const std::string& password,
        PasswordCallback passwordCb,
        OperationControl* control) override;

    Error extract(
        const std::filesystem::path& archivePath,
        ArchiveFormat formatHint,
        const ExtractOptions& options,
        ProgressCallback progressCb,
        PasswordCallback passwordCb,
        OverwriteCallback overwriteCb,
        OperationControl* control) override;

    Result<std::vector<uint8_t>> extractEntryToMemory(
        const std::filesystem::path& archivePath,
        ArchiveFormat formatHint,
        const std::string& internalPath,
        uint64_t maxBytes,
        const std::string& password,
        PasswordCallback passwordCb,
        OperationControl* control) override;

    Error create(
        const std::vector<std::filesystem::path>& inputs,
        const CreateOptions& options,
        ProgressCallback progressCb,
        OperationControl* control) override;

    Result<TestReport> test(
        const std::filesystem::path& archivePath,
        ArchiveFormat formatHint,
        const std::string& password,
        PasswordCallback passwordCb,
        ProgressCallback progressCb,
        OperationControl* control) override;
};

} // namespace catorar
