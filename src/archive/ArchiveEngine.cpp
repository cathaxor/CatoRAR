#include "archive/ArchiveEngine.h"

#include "archive/backends/LibArchiveBackend.h"
#include "archive/backends/SevenZipBackend.h"
#include "core/FormatDetector.h"
#include "security/ExtractionGuard.h"

#include <lzma.h>
#include <zlib.h>
#include <zstd.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <fstream>
#include <map>
#include <random>
#include <thread>

namespace catorar {

namespace {

std::string toLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string normalizePath(std::string s) {
    std::replace(s.begin(), s.end(), '\\', '/');
    while (!s.empty() && s.back() == '/') s.pop_back();
    return s;
}

bool isMultiVolume001(const std::filesystem::path& p) {
    const auto ext = toLowerAscii(p.extension().string());
    return ext == ".001";
}

// Reassemble .001/.002... raw split volumes into a temp file for transparent opening when needed.
Result<std::filesystem::path> concatenateSplitVolumes(const std::vector<std::filesystem::path>& vols,
                                                      const std::filesystem::path& tempDir) {
    if (vols.empty()) return Result<std::filesystem::path>::failure(1200, "No volume files found");
    // Strip .001 suffix so FormatDetector sees original extension (e.g., archive.7z)
    auto outPath = tempDir / vols.front().stem();
    std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
    if (!out) return Result<std::filesystem::path>::failure(1201, "Failed to create volume assembly stream");
    std::vector<char> buf(256 * 1024);
    for (const auto& v : vols) {
        std::ifstream in(v, std::ios::binary);
        if (!in) return Result<std::filesystem::path>::failure(1202, "Missing archive volume", v.string());
        while (in) {
            in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
            const auto got = in.gcount();
            if (got > 0) out.write(buf.data(), got);
        }
    }
    return Result<std::filesystem::path>::success(std::move(outPath));
}

} // namespace

ArchiveEngine::ArchiveEngine()
    : sevenZip_(std::make_unique<SevenZipBackend>()),
      libArchive_(std::make_unique<LibArchiveBackend>()) {}

ArchiveEngine::~ArchiveEngine() = default;

bool ArchiveEngine::isSevenZipAvailable() const {
    return sevenZip_ && sevenZip_->isAvailable();
}

std::vector<BackendStatus> ArchiveEngine::backendStatuses() const {
    std::vector<BackendStatus> out;
    if (sevenZip_) {
        const auto* szPtr = dynamic_cast<const SevenZipBackend*>(sevenZip_.get());
        out.push_back({sevenZip_->name(), sevenZip_->version(), sevenZip_->isAvailable(),
                       szPtr && szPtr->isAvailable() ? szPtr->loadedDllPath().string() : "7z.dll not found"});
    }
    if (libArchive_) {
        out.push_back({libArchive_->name(), libArchive_->version(), libArchive_->isAvailable(), "Bundled static/DLL"});
    }
    out.push_back({"zlib", zlibVersion(), true, "CRC32 & Deflate"});
    out.push_back({"Zstandard", ZSTD_versionString(), true, "Multithreaded Zstd"});
    out.push_back({"liblzma", lzma_version_string(), true, "XZ / LZMA2"});
    return out;
}

const std::vector<FormatCapability>& ArchiveEngine::formatCapabilities() const {
    return FormatCapabilities::all(isSevenZipAvailable());
}

IArchiveBackend* ArchiveEngine::selectReadBackend(ArchiveFormat fmt) const {
    // Prefer libarchive for TAR.* and single-file compressed streams (ZST, LZ4, GZ, BZ2, XZ)
    switch (fmt) {
        case ArchiveFormat::Tar:
        case ArchiveFormat::TarGz:
        case ArchiveFormat::TarBz2:
        case ArchiveFormat::TarXz:
        case ArchiveFormat::TarZst:
        case ArchiveFormat::Gzip:
        case ArchiveFormat::Bzip2:
        case ArchiveFormat::Xz:
        case ArchiveFormat::Zstd:
        case ArchiveFormat::Lz4:
        case ArchiveFormat::Cpio:
            return libArchive_.get();
        default:
            break;
    }
    // Prefer 7-Zip for 7Z, ZIP/ZIPX, RAR/RAR5, WIM, DMG, VHD/VHDX, UDF, CAB, ISO, ARJ, LZH, SFX
    if (sevenZip_ && sevenZip_->isAvailable() && sevenZip_->supportsRead(fmt)) {
        return sevenZip_.get();
    }
    if (libArchive_ && libArchive_->supportsRead(fmt)) {
        return libArchive_.get();
    }
    return nullptr;
}

IArchiveBackend* ArchiveEngine::selectWriteBackend(const CreateOptions& opts) const {
    if (opts.format == ArchiveFormat::Rar || opts.format == ArchiveFormat::Rar5) {
        return nullptr; // Strictly disabled
    }
    if (sevenZip_ && sevenZip_->isAvailable() && sevenZip_->supportsWrite(opts.format)) {
        if (opts.format == ArchiveFormat::SevenZip ||
            opts.format == ArchiveFormat::Wim ||
            opts.splitVolumeBytes > 0 ||
            !opts.password.empty() ||
            opts.method == CompressionMethod::Deflate64 ||
            opts.method == CompressionMethod::Ppmd ||
            opts.method == CompressionMethod::Lzma ||
            opts.method == CompressionMethod::Bzip2) {
            return sevenZip_.get();
        }
    }
    if (libArchive_ && libArchive_->supportsWrite(opts.format)) {
        return libArchive_.get();
    }
    if (sevenZip_ && sevenZip_->isAvailable() && sevenZip_->supportsWrite(opts.format)) {
        return sevenZip_.get();
    }
    return nullptr;
}

Result<std::pair<ArchiveInfo, std::vector<ArchiveEntry>>> ArchiveEngine::openAndList(
    const std::filesystem::path& archivePath,
    const std::string& password,
    PasswordCallback passwordCb,
    OperationControl* control) const {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(archivePath, ec)) {
        return Result<std::pair<ArchiveInfo, std::vector<ArchiveEntry>>>::failure(1000, "Archive file not found", archivePath.string());
    }

    auto det = FormatDetector::detectFile(archivePath);
    ScopedTempDir splitTemp;
    std::filesystem::path effectivePath = archivePath;

    if (det.isMultiVolume && isMultiVolume001(archivePath) && det.volumeSiblings.size() > 1) {
        auto td = ExtractionGuard::createSecureTempDir("vol");
        if (td.ok()) {
            splitTemp = ScopedTempDir(*td.value);
            auto joined = concatenateSplitVolumes(det.volumeSiblings, splitTemp.path());
            if (joined.ok()) {
                effectivePath = *joined.value;
                det = FormatDetector::detectFile(effectivePath);
            }
        }
    }

    if (det.format == ArchiveFormat::Unknown) {
        return Result<std::pair<ArchiveInfo, std::vector<ArchiveEntry>>>::failure(1005, "Unrecognized or unsupported archive format", archivePath.string());
    }

    auto* primary = selectReadBackend(det.format);
    if (!primary) {
        return Result<std::pair<ArchiveInfo, std::vector<ArchiveEntry>>>::failure(
            1006, "No available backend supports reading " + FormatCapabilities::formatDisplayName(det.format));
    }

    auto res = primary->list(effectivePath, det.format, password, passwordCb, control);
    if (!res.ok()) {
        // Fallback to alternate backend if available
        IArchiveBackend* alt = (primary == sevenZip_.get()) ? libArchive_.get() : sevenZip_.get();
        if (alt && alt->isAvailable() && alt->supportsRead(det.format)) {
            auto altRes = alt->list(effectivePath, det.format, password, passwordCb, control);
            if (altRes.ok()) res = std::move(altRes);
        }
    }
    if (res.ok()) {
        res.value->first.filePath = archivePath;
        if (splitTemp.valid()) {
            auto origDet = FormatDetector::detectFile(archivePath);
            res.value->first.isMultiVolume = true;
            res.value->first.volumeCount = static_cast<uint32_t>(origDet.volumeSiblings.size());
            res.value->first.detectedVolumes = origDet.volumeSiblings;
        }
    }
    return res;
}

Error ArchiveEngine::extract(
    const std::filesystem::path& archivePath,
    const ExtractOptions& options,
    ProgressCallback progressCb,
    PasswordCallback passwordCb,
    OverwriteCallback overwriteCb,
    OperationControl* control) const {
    auto det = FormatDetector::detectFile(archivePath);
    ScopedTempDir splitTemp;
    std::filesystem::path effectivePath = archivePath;

    if (det.isMultiVolume && isMultiVolume001(archivePath) && det.volumeSiblings.size() > 1) {
        auto td = ExtractionGuard::createSecureTempDir("vol");
        if (!td.ok()) return td.error;
        splitTemp = ScopedTempDir(*td.value);
        auto joined = concatenateSplitVolumes(det.volumeSiblings, splitTemp.path());
        if (!joined.ok()) return joined.error;
        effectivePath = *joined.value;
        det = FormatDetector::detectFile(effectivePath);
    }

    if (det.format == ArchiveFormat::Unknown) {
        return Error::make(2000, "Unrecognized archive format", archivePath.string());
    }

    auto* primary = selectReadBackend(det.format);
    if (!primary) {
        return Error::make(2000, "No available backend supports extracting " + FormatCapabilities::formatDisplayName(det.format));
    }

    auto err = primary->extract(effectivePath, det.format, options, progressCb, passwordCb, overwriteCb, control);
    if (!err.ok() && err.code != 2099 && (err.code < 4030 || err.code > 4039)) {
        IArchiveBackend* alt = (primary == sevenZip_.get()) ? libArchive_.get() : sevenZip_.get();
        if (alt && alt->isAvailable() && alt->supportsRead(det.format)) {
            auto altErr = alt->extract(effectivePath, det.format, options, progressCb, passwordCb, overwriteCb, control);
            if (altErr.ok()) err = altErr;
        }
    }

    if (err.ok() && options.deleteArchiveAfterSuccess) {
        std::error_code ec;
        std::filesystem::remove(archivePath, ec);
    }
    return err;
}

Result<std::vector<uint8_t>> ArchiveEngine::extractEntryToMemory(
    const std::filesystem::path& archivePath,
    const std::string& internalPath,
    uint64_t maxBytes,
    const std::string& password,
    PasswordCallback passwordCb,
    OperationControl* control) const {
    auto det = FormatDetector::detectFile(archivePath);
    if (det.format == ArchiveFormat::Unknown) {
        return Result<std::vector<uint8_t>>::failure(2100, "Unrecognized archive format");
    }
    auto* primary = selectReadBackend(det.format);
    if (!primary) return Result<std::vector<uint8_t>>::failure(2100, "No backend for format");

    auto res = primary->extractEntryToMemory(archivePath, det.format, internalPath, maxBytes, password, passwordCb, control);
    if (!res.ok()) {
        IArchiveBackend* alt = (primary == sevenZip_.get()) ? libArchive_.get() : sevenZip_.get();
        if (alt && alt->isAvailable() && alt->supportsRead(det.format)) {
            auto altRes = alt->extractEntryToMemory(archivePath, det.format, internalPath, maxBytes, password, passwordCb, control);
            if (altRes.ok()) return altRes;
        }
    }
    return res;
}

Error ArchiveEngine::create(
    const std::vector<std::filesystem::path>& inputs,
    const CreateOptions& options,
    ProgressCallback progressCb,
    OperationControl* control) const {
    if (options.format == ArchiveFormat::Rar || options.format == ArchiveFormat::Rar5) {
        return Error::make(3000, "RAR/RAR5 creation is disabled because the RAR compression algorithm is proprietary.");
    }
    auto* backend = selectWriteBackend(options);
    if (!backend) {
        return Error::make(3001, "Format creation is not supported for " + FormatCapabilities::formatDisplayName(options.format));
    }

    auto err = backend->create(inputs, options, progressCb, control);
    if (!err.ok()) return err;

    if (options.testAfterCreation) {
        const auto testTarget = (options.splitVolumeBytes > 0)
                                    ? std::filesystem::path(options.outputPath.wstring() + L".001")
                                    : options.outputPath;
        auto testRes = test(testTarget, options.password, nullptr, progressCb, control);
        if (!testRes.ok() || !testRes.value->passed) {
            return Error::make(3020, "Post-creation archive integrity test failed",
                               testRes.ok() && !testRes.value->errors.empty() ? testRes.value->errors.front() : testRes.error.message);
        }
    }

    if (options.deleteSourceAfterSuccess) {
        std::error_code ec;
        for (const auto& p : inputs) {
            std::filesystem::remove_all(p, ec);
        }
    }
    return Error::success();
}

Result<TestReport> ArchiveEngine::test(
    const std::filesystem::path& archivePath,
    const std::string& password,
    PasswordCallback passwordCb,
    ProgressCallback progressCb,
    OperationControl* control) const {
    auto det = FormatDetector::detectFile(archivePath);
    ScopedTempDir splitTemp;
    std::filesystem::path effectivePath = archivePath;

    if (det.isMultiVolume && isMultiVolume001(archivePath) && det.volumeSiblings.size() > 1) {
        auto td = ExtractionGuard::createSecureTempDir("voltest");
        if (!td.ok()) return Result<TestReport>::failure(td.error.code, td.error.message);
        splitTemp = ScopedTempDir(*td.value);
        auto joined = concatenateSplitVolumes(det.volumeSiblings, splitTemp.path());
        if (!joined.ok()) return Result<TestReport>::failure(joined.error.code, joined.error.message);
        effectivePath = *joined.value;
        det = FormatDetector::detectFile(effectivePath);
    }

    if (det.format == ArchiveFormat::Unknown) {
        return Result<TestReport>::failure(2200, "Unrecognized archive format");
    }
    auto* primary = selectReadBackend(det.format);
    if (!primary) return Result<TestReport>::failure(2200, "No backend for format");

    auto res = primary->test(effectivePath, det.format, password, passwordCb, progressCb, control);
    if (!res.ok()) {
        IArchiveBackend* alt = (primary == sevenZip_.get()) ? libArchive_.get() : sevenZip_.get();
        if (alt && alt->isAvailable() && alt->supportsRead(det.format)) {
            auto altRes = alt->test(effectivePath, det.format, password, passwordCb, progressCb, control);
            if (altRes.ok()) return altRes;
        }
    }
    return res;
}

Error ArchiveEngine::addFilesToArchive(
    const std::filesystem::path& archivePath,
    const std::vector<std::filesystem::path>& filesToAdd,
    const std::string& targetSubfolder,
    const std::string& password,
    ProgressCallback progressCb,
    OperationControl* control) const {
    const auto det = FormatDetector::detectFile(archivePath);
    const auto* cap = FormatCapabilities::find(det.format, isSevenZipAvailable());
    if (!cap || !cap->canUpdate) {
        return Error::make(3200, "Modifying this archive format is not supported", cap ? cap->displayName : "");
    }

    auto td = ExtractionGuard::createSecureTempDir("add");
    if (!td.ok()) return td.error;
    ScopedTempDir scoped(*td.value);
    const auto stageDir = scoped.path() / "content";
    std::error_code ec;
    std::filesystem::create_directories(stageDir, ec);

    // Extract existing entries into staging dir
    ExtractOptions ex;
    ex.destinationDir = stageDir;
    ex.overwritePolicy = OverwritePolicy::OverwriteAll;
    ex.password = password;
    ex.securityLimits.preserveMarkOfTheWeb = false;
    auto exErr = extract(archivePath, ex, progressCb, nullptr, nullptr, control);
    if (!exErr.ok()) return exErr;

    // Copy new files into staging dir
    std::filesystem::path destBase = stageDir;
    if (!targetSubfolder.empty()) {
        ExtractionGuard g(stageDir);
        auto chk = g.validateEntryPath(targetSubfolder, false, true);
        if (!chk.isSafe()) return Error::make(4030, "Invalid target subfolder", chk.reason);
        destBase = chk.resolvedTargetPath;
        std::filesystem::create_directories(destBase, ec);
    }

    for (const auto& f : filesToAdd) {
        if (!std::filesystem::exists(f, ec)) continue;
        const auto dst = destBase / f.filename();
        std::filesystem::copy(f, dst, std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) return Error::make(3201, "Failed to stage file for archive update", ec.message());
    }

    // Rebuild into temporary archive, verify, then atomically replace
    std::vector<std::filesystem::path> topInputs;
    for (const auto& de : std::filesystem::directory_iterator(stageDir, ec)) {
        topInputs.push_back(de.path());
    }

    const auto rebuiltPath = scoped.path() / archivePath.filename();
    CreateOptions co;
    co.outputPath = rebuiltPath;
    co.format = det.format;
    co.baseDirectory = stageDir;
    co.password = password;
    co.encryption = password.empty() ? EncryptionMethod::None : EncryptionMethod::Aes256;
    co.testAfterCreation = true;

    auto crErr = create(topInputs, co, progressCb, control);
    if (!crErr.ok()) return crErr;

    std::filesystem::copy_file(rebuiltPath, archivePath, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) return Error::make(3202, "Failed to replace archive after verified rebuild", ec.message());
    return Error::success();
}

Error ArchiveEngine::deleteEntriesFromArchive(
    const std::filesystem::path& archivePath,
    const std::vector<std::string>& pathsToDelete,
    const std::string& password,
    ProgressCallback progressCb,
    OperationControl* control) const {
    const auto det = FormatDetector::detectFile(archivePath);
    const auto* cap = FormatCapabilities::find(det.format, isSevenZipAvailable());
    if (!cap || !cap->canUpdate) {
        return Error::make(3200, "Deleting entries is not supported for this archive format");
    }

    auto td = ExtractionGuard::createSecureTempDir("del");
    if (!td.ok()) return td.error;
    ScopedTempDir scoped(*td.value);
    const auto stageDir = scoped.path() / "content";
    std::error_code ec;
    std::filesystem::create_directories(stageDir, ec);

    ExtractOptions ex;
    ex.destinationDir = stageDir;
    ex.overwritePolicy = OverwritePolicy::OverwriteAll;
    ex.password = password;
    ex.securityLimits.preserveMarkOfTheWeb = false;
    auto exErr = extract(archivePath, ex, progressCb, nullptr, nullptr, control);
    if (!exErr.ok()) return exErr;

    ExtractionGuard g(stageDir);
    for (const auto& delPath : pathsToDelete) {
        auto chk = g.validateEntryPath(delPath, false, true);
        if (chk.isSafe()) {
            std::filesystem::remove_all(chk.resolvedTargetPath, ec);
        }
    }

    std::vector<std::filesystem::path> topInputs;
    for (const auto& de : std::filesystem::directory_iterator(stageDir, ec)) {
        topInputs.push_back(de.path());
    }

    const auto rebuiltPath = scoped.path() / archivePath.filename();
    CreateOptions co;
    co.outputPath = rebuiltPath;
    co.format = det.format;
    co.baseDirectory = stageDir;
    co.password = password;
    co.encryption = password.empty() ? EncryptionMethod::None : EncryptionMethod::Aes256;
    co.testAfterCreation = true;

    auto crErr = create(topInputs, co, progressCb, control);
    if (!crErr.ok()) return crErr;

    std::filesystem::copy_file(rebuiltPath, archivePath, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) return Error::make(3203, "Failed to save updated archive", ec.message());
    return Error::success();
}

Error ArchiveEngine::renameEntryInArchive(
    const std::filesystem::path& archivePath,
    const std::string& oldInternalPath,
    const std::string& newInternalPath,
    const std::string& password,
    ProgressCallback progressCb,
    OperationControl* control) const {
    const auto det = FormatDetector::detectFile(archivePath);
    const auto* cap = FormatCapabilities::find(det.format, isSevenZipAvailable());
    if (!cap || !cap->canUpdate) {
        return Error::make(3200, "Renaming entries is not supported for this archive format");
    }

    auto td = ExtractionGuard::createSecureTempDir("ren");
    if (!td.ok()) return td.error;
    ScopedTempDir scoped(*td.value);
    const auto stageDir = scoped.path() / "content";
    std::error_code ec;
    std::filesystem::create_directories(stageDir, ec);

    ExtractOptions ex;
    ex.destinationDir = stageDir;
    ex.overwritePolicy = OverwritePolicy::OverwriteAll;
    ex.password = password;
    ex.securityLimits.preserveMarkOfTheWeb = false;
    auto exErr = extract(archivePath, ex, progressCb, nullptr, nullptr, control);
    if (!exErr.ok()) return exErr;

    ExtractionGuard g(stageDir);
    auto oldChk = g.validateEntryPath(oldInternalPath, false, true);
    auto newChk = g.validateEntryPath(newInternalPath, false, true);
    if (!oldChk.isSafe() || !newChk.isSafe()) {
        return Error::make(4030, "Invalid rename path");
    }
    if (newChk.resolvedTargetPath.has_parent_path()) {
        std::filesystem::create_directories(newChk.resolvedTargetPath.parent_path(), ec);
    }
    std::filesystem::rename(oldChk.resolvedTargetPath, newChk.resolvedTargetPath, ec);
    if (ec) return Error::make(3204, "Failed to rename entry during rebuild", ec.message());

    std::vector<std::filesystem::path> topInputs;
    for (const auto& de : std::filesystem::directory_iterator(stageDir, ec)) {
        topInputs.push_back(de.path());
    }

    const auto rebuiltPath = scoped.path() / archivePath.filename();
    CreateOptions co;
    co.outputPath = rebuiltPath;
    co.format = det.format;
    co.baseDirectory = stageDir;
    co.password = password;
    co.encryption = password.empty() ? EncryptionMethod::None : EncryptionMethod::Aes256;
    co.testAfterCreation = true;

    auto crErr = create(topInputs, co, progressCb, control);
    if (!crErr.ok()) return crErr;

    std::filesystem::copy_file(rebuiltPath, archivePath, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) return Error::make(3205, "Failed to save renamed archive", ec.message());
    return Error::success();
}

Error ArchiveEngine::convertArchive(
    const std::filesystem::path& sourceArchive,
    const CreateOptions& targetOptions,
    const std::string& sourcePassword,
    ProgressCallback progressCb,
    PasswordCallback passwordCb,
    OperationControl* control) const {
    auto td = ExtractionGuard::createSecureTempDir("conv");
    if (!td.ok()) return td.error;
    ScopedTempDir scoped(*td.value);
    const auto stageDir = scoped.path() / "extracted";
    std::error_code ec;
    std::filesystem::create_directories(stageDir, ec);

    ExtractOptions ex;
    ex.destinationDir = stageDir;
    ex.overwritePolicy = OverwritePolicy::OverwriteAll;
    ex.password = sourcePassword;
    ex.securityLimits.preserveMarkOfTheWeb = false;

    auto exErr = extract(sourceArchive, ex, progressCb, passwordCb, nullptr, control);
    if (!exErr.ok()) return exErr;

    std::vector<std::filesystem::path> topInputs;
    for (const auto& de : std::filesystem::directory_iterator(stageDir, ec)) {
        topInputs.push_back(de.path());
    }

    CreateOptions co = targetOptions;
    co.baseDirectory = stageDir;
    return create(topInputs, co, progressCb, control);
}

std::vector<ArchiveEntry> ArchiveEngine::searchEntries(
    const std::vector<ArchiveEntry>& entries,
    const std::string& query,
    bool caseSensitive) {
    if (query.empty()) return entries;
    const std::string needle = caseSensitive ? query : toLowerAscii(query);
    std::vector<ArchiveEntry> matches;
    for (const auto& e : entries) {
        const std::string hay = caseSensitive ? e.path : toLowerAscii(e.path);
        if (hay.find(needle) != std::string::npos) {
            matches.push_back(e);
        }
    }
    return matches;
}

std::vector<DuplicateGroup> ArchiveEngine::findDuplicates(const std::vector<ArchiveEntry>& entries) {
    std::map<std::pair<uint64_t, uint32_t>, std::vector<ArchiveEntry>> buckets;
    for (const auto& e : entries) {
        if (e.isDirectory || e.uncompressedSize == 0 || !e.hasCrc) continue;
        buckets[{e.uncompressedSize, e.crc32}].push_back(e);
    }
    std::vector<DuplicateGroup> groups;
    for (auto& [key, list] : buckets) {
        if (list.size() > 1) {
            groups.push_back({key.first, key.second, std::move(list)});
        }
    }
    return groups;
}

Result<std::vector<BenchmarkResult>> ArchiveEngine::runBenchmark(
    uint32_t threads,
    uint64_t dataSizeBytes,
    ProgressCallback progressCb,
    OperationControl* control) {
    const uint32_t hw = std::max(1u, std::thread::hardware_concurrency());
    const uint32_t useThreads = threads > 0 ? threads : hw;
    const size_t sz = static_cast<size_t>(std::clamp<uint64_t>(dataSizeBytes, 1024 * 1024, 64ULL * 1024 * 1024));

    // Synthesize realistic mixed text + structured binary payload (deterministic seed)
    std::vector<uint8_t> src(sz);
    std::mt19937 rng(0xCA70AA2);
    const char* sampleWords = "CatoRAR Archive Engine Performance Benchmark Structured Data Compression Test 2026 ";
    const size_t wordLen = std::strlen(sampleWords);
    for (size_t i = 0; i < sz; ++i) {
        if ((i % 256) < 180) {
            src[i] = static_cast<uint8_t>(sampleWords[(i + (i / 256)) % wordLen]);
        } else {
            src[i] = static_cast<uint8_t>(rng() & 0xFF);
        }
    }

    std::vector<BenchmarkResult> results;
    auto reportStep = [&](const std::string& label, uint64_t step, uint64_t total) {
        if (!progressCb) return;
        ProgressSnapshot snap;
        snap.currentItem = label;
        snap.filesProcessed = step;
        snap.totalFiles = total;
        snap.totalBytesDone = step * sz;
        snap.totalBytesExpected = total * sz;
        snap.activeThreads = useThreads;
        snap.statusText = "Benchmarking " + label + "...";
        progressCb(snap);
    };

    // 1. Zstandard (multithreaded)
    if (control && control->isCancelled()) return Result<std::vector<BenchmarkResult>>::failure(4099, "Cancelled");
    reportStep("Zstandard (Level 3)", 0, 3);
    {
        std::vector<uint8_t> comp(ZSTD_compressBound(sz));
        std::vector<uint8_t> decomp(sz);
        ZSTD_CCtx* cctx = ZSTD_createCCtx();
        ZSTD_CCtx_setParameter(cctx, ZSTD_c_compressionLevel, 3);
        ZSTD_CCtx_setParameter(cctx, ZSTD_c_nbWorkers, static_cast<int>(useThreads));

        auto t0 = std::chrono::steady_clock::now();
        size_t cSize = ZSTD_compress2(cctx, comp.data(), comp.size(), src.data(), sz);
        auto t1 = std::chrono::steady_clock::now();
        ZSTD_freeCCtx(cctx);

        size_t dSize = ZSTD_decompress(decomp.data(), decomp.size(), comp.data(), cSize);
        auto t2 = std::chrono::steady_clock::now();

        if (!ZSTD_isError(cSize) && !ZSTD_isError(dSize) && dSize == sz) {
            const double cSec = std::max(1e-6, std::chrono::duration<double>(t1 - t0).count());
            const double dSec = std::max(1e-6, std::chrono::duration<double>(t2 - t1).count());
            const double mb = static_cast<double>(sz) / (1024.0 * 1024.0);
            results.push_back({"Zstandard (Level 3)", useThreads, sz, mb / cSec, mb / dSec,
                               100.0 * static_cast<double>(cSize) / static_cast<double>(sz), cSec, dSec});
        }
    }

    // 2. Deflate / zlib (Level 6)
    if (control && control->isCancelled()) return Result<std::vector<BenchmarkResult>>::failure(4099, "Cancelled");
    reportStep("Deflate / zlib (Level 6)", 1, 3);
    {
        uLongf cBound = compressBound(static_cast<uLong>(sz));
        std::vector<uint8_t> comp(cBound);
        std::vector<uint8_t> decomp(sz);

        auto t0 = std::chrono::steady_clock::now();
        int crc = compress2(comp.data(), &cBound, src.data(), static_cast<uLong>(sz), 6);
        auto t1 = std::chrono::steady_clock::now();
        uLongf dLen = static_cast<uLongf>(sz);
        int drc = uncompress(decomp.data(), &dLen, comp.data(), cBound);
        auto t2 = std::chrono::steady_clock::now();

        if (crc == Z_OK && drc == Z_OK && dLen == sz) {
            const double cSec = std::max(1e-6, std::chrono::duration<double>(t1 - t0).count());
            const double dSec = std::max(1e-6, std::chrono::duration<double>(t2 - t1).count());
            const double mb = static_cast<double>(sz) / (1024.0 * 1024.0);
            results.push_back({"Deflate / zlib (Level 6)", 1, sz, mb / cSec, mb / dSec,
                               100.0 * static_cast<double>(cBound) / static_cast<double>(sz), cSec, dSec});
        }
    }

    // 3. LZMA2 / XZ (multithreaded)
    if (control && control->isCancelled()) return Result<std::vector<BenchmarkResult>>::failure(4099, "Cancelled");
    reportStep("LZMA2 / XZ (Level 3)", 2, 3);
    {
        lzma_mt mt{};
        mt.flags = 0;
        mt.threads = useThreads;
        mt.block_size = 0;
        mt.timeout = 0;
        mt.preset = 3;
        mt.filters = nullptr;
        mt.check = LZMA_CHECK_CRC64;

        std::vector<uint8_t> comp(sz + sz / 8 + 4096);
        std::vector<uint8_t> decomp(sz);
        size_t cPos = 0;

        auto t0 = std::chrono::steady_clock::now();
        lzma_stream strm = LZMA_STREAM_INIT;
        lzma_ret ret = lzma_stream_encoder_mt(&strm, &mt);
        if (ret == LZMA_OK) {
            strm.next_in = src.data();
            strm.avail_in = sz;
            strm.next_out = comp.data();
            strm.avail_out = comp.size();
            ret = lzma_code(&strm, LZMA_FINISH);
            cPos = strm.total_out;
            lzma_end(&strm);
        }
        auto t1 = std::chrono::steady_clock::now();

        size_t dPos = 0;
        lzma_ret dret = LZMA_DATA_ERROR;
        if (ret == LZMA_STREAM_END) {
            lzma_stream dstrm = LZMA_STREAM_INIT;
            dret = lzma_stream_decoder(&dstrm, UINT64_MAX, 0);
            if (dret == LZMA_OK) {
                dstrm.next_in = comp.data();
                dstrm.avail_in = cPos;
                dstrm.next_out = decomp.data();
                dstrm.avail_out = decomp.size();
                dret = lzma_code(&dstrm, LZMA_FINISH);
                dPos = dstrm.total_out;
                lzma_end(&dstrm);
            }
        }
        auto t2 = std::chrono::steady_clock::now();

        if (ret == LZMA_STREAM_END && dret == LZMA_STREAM_END && dPos == sz) {
            const double cSec = std::max(1e-6, std::chrono::duration<double>(t1 - t0).count());
            const double dSec = std::max(1e-6, std::chrono::duration<double>(t2 - t1).count());
            const double mb = static_cast<double>(sz) / (1024.0 * 1024.0);
            results.push_back({"LZMA2 / XZ (Level 3)", useThreads, sz, mb / cSec, mb / dSec,
                               100.0 * static_cast<double>(cPos) / static_cast<double>(sz), cSec, dSec});
        }
    }

    reportStep("Complete", 3, 3);
    return Result<std::vector<BenchmarkResult>>::success(std::move(results));
}

} // namespace catorar
