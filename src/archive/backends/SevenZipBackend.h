#pragma once

#include "archive/IArchiveBackend.h"
#include <filesystem>
#include <memory>
#include <string>

namespace catorar {

class SevenZipBackend final : public IArchiveBackend {
public:
    SevenZipBackend();
    ~SevenZipBackend() override;

    SevenZipBackend(const SevenZipBackend&) = delete;
    SevenZipBackend& operator=(const SevenZipBackend&) = delete;

    std::string name() const override { return "7-Zip"; }
    std::string version() const override;
    bool isAvailable() const override;
    std::filesystem::path loadedDllPath() const;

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

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace catorar
