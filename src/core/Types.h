#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace catorar {

constexpr const char* kAppName = "CatoRAR";
constexpr const char* kAppDeveloper = "CatHaxor";
constexpr const char* kAppWebsite = "https://cathaxor.com";
constexpr const char* kAppVersion = "2.0.0";

enum class ArchiveFormat {
    Unknown = 0,
    Zip,
    Zipx,
    SevenZip,
    Rar,
    Rar5,
    Tar,
    TarGz,
    TarBz2,
    TarXz,
    TarZst,
    Gzip,
    Bzip2,
    Xz,
    Zstd,
    Lz4,
    Iso,
    Cab,
    Arj,
    Lzh,
    Lha,
    Cpio,
    Rpm,
    Deb,
    Wim,
    Dmg,
    Vhd,
    Vhdx,
    Udf,
    Xar,
    Apk,
    Jar,
    War,
    Ear,
    Sfx
};

enum class CompressionLevel {
    Store = 0,
    Fastest = 1,
    Fast = 3,
    Normal = 5,
    Maximum = 7,
    Ultra = 9
};

enum class CompressionMethod {
    Default = 0,
    Copy,
    Deflate,
    Deflate64,
    Lzma,
    Lzma2,
    Ppmd,
    Bzip2,
    Zstd,
    Lz4
};

enum class EncryptionMethod {
    None = 0,
    Aes256,
    ZipCrypto
};

enum class OverwritePolicy {
    Ask = 0,
    OverwriteAll,
    SkipExisting,
    AutoRename,
    ReplaceOlder
};

enum class OverwriteDecision {
    Overwrite,
    OverwriteAll,
    Skip,
    SkipAll,
    AutoRename,
    Cancel
};

struct Error {
    int code = 0;
    std::string message;
    std::string detail;

    bool ok() const { return code == 0; }
    explicit operator bool() const { return code == 0; }

    static Error success() { return {0, {}, {}}; }
    static Error make(int c, std::string msg, std::string det = {}) {
        return {c, std::move(msg), std::move(det)};
    }
};

template <typename T>
struct Result {
    std::optional<T> value;
    Error error;

    bool ok() const { return error.ok() && value.has_value(); }
    explicit operator bool() const { return ok(); }

    static Result<T> success(T val) {
        Result<T> r;
        r.value = std::move(val);
        return r;
    }
    static Result<T> failure(int code, std::string msg, std::string det = {}) {
        Result<T> r;
        r.error = Error::make(code, std::move(msg), std::move(det));
        return r;
    }
};

struct ArchiveEntry {
    uint32_t index = 0;
    std::string path;           // Normalized forward-slash UTF-8 internal path
    std::string name;           // Basename
    uint64_t uncompressedSize = 0;
    uint64_t compressedSize = 0;
    uint32_t crc32 = 0;
    bool hasCrc = false;
    bool isDirectory = false;
    bool isEncrypted = false;
    bool isSymlink = false;
    std::string symlinkTarget;
    int64_t modifiedTimeUnix = 0; // Seconds since Unix epoch
    uint32_t attributes = 0;
    std::string method;
    std::string comment;
};

struct ArchiveInfo {
    std::filesystem::path filePath;
    ArchiveFormat format = ArchiveFormat::Unknown;
    std::string formatName;
    std::string backendName;
    uint64_t physicalSize = 0;
    uint64_t totalUncompressedSize = 0;
    uint64_t totalCompressedSize = 0;
    uint64_t fileCount = 0;
    uint64_t directoryCount = 0;
    bool isSolid = false;
    bool isMultiVolume = false;
    uint32_t volumeCount = 1;
    bool hasEncryptedEntries = false;
    bool hasEncryptedHeaders = false;
    std::string methodSummary;
    std::string comment;
    std::vector<std::filesystem::path> detectedVolumes;
};

struct SecurityLimits {
    uint64_t maxTotalExtractedBytes = 32ULL * 1024 * 1024 * 1024; // 32 GiB default safety ceiling
    uint64_t maxSingleFileBytes = 16ULL * 1024 * 1024 * 1024;     // 16 GiB single file ceiling
    uint64_t maxEntryCount = 500000;
    double maxCompressionRatio = 250.0;                           // Zip-bomb guard (only for > 16 MiB output)
    uint64_t bombCheckMinBytes = 16ULL * 1024 * 1024;
    bool allowSymlinks = false;                                   // Disabled by default for security
    bool allowAbsolutePaths = false;                              // Always rejected
    bool allowAlternateDataStreams = false;                       // Always rejected
    bool preserveMarkOfTheWeb = true;
};

struct CreateOptions {
    std::filesystem::path outputPath;
    ArchiveFormat format = ArchiveFormat::Zip;
    CompressionLevel level = CompressionLevel::Normal;
    CompressionMethod method = CompressionMethod::Default;
    uint64_t dictionarySizeBytes = 0;   // 0 = backend default
    uint32_t wordSize = 0;              // 0 = backend default
    uint64_t solidBlockSizeBytes = 0;   // 0 = default, UINT64_MAX = full solid, 1 = non-solid
    uint32_t threadCount = 0;           // 0 = auto (hardware_concurrency)
    uint64_t splitVolumeBytes = 0;      // 0 = single volume
    std::string password;
    EncryptionMethod encryption = EncryptionMethod::None;
    bool encryptHeaders = false;
    bool deleteSourceAfterSuccess = false;
    bool testAfterCreation = false;
    bool preserveTimestamps = true;
    bool preservePermissions = true;
    std::string comment;
    bool createSfx = false;
    std::filesystem::path baseDirectory; // Optional common root for relative archive paths
};

struct ExtractOptions {
    std::filesystem::path destinationDir;
    std::vector<std::string> selectedPaths; // Empty = extract all
    bool preserveDirectoryStructure = true;
    OverwritePolicy overwritePolicy = OverwritePolicy::Ask;
    std::string password;
    bool deleteArchiveAfterSuccess = false;
    bool preserveTimestamps = true;
    SecurityLimits securityLimits;
};

struct ProgressSnapshot {
    std::string currentItem;
    uint64_t currentFileBytesDone = 0;
    uint64_t currentFileBytesTotal = 0;
    uint64_t totalBytesDone = 0;
    uint64_t totalBytesExpected = 0;
    uint64_t filesProcessed = 0;
    uint64_t totalFiles = 0;
    double currentSpeedBytesPerSec = 0.0;
    double averageSpeedBytesPerSec = 0.0;
    double elapsedSeconds = 0.0;
    double estimatedRemainingSeconds = -1.0;
    double compressionRatio = 0.0;
    uint32_t activeThreads = 1;
    std::string statusText;
    bool supportsPause = false;
};

struct TestReport {
    bool passed = false;
    uint64_t entriesTested = 0;
    uint64_t entriesFailed = 0;
    uint64_t bytesVerified = 0;
    std::vector<std::string> errors;
    std::string backendName;
};

struct HashResult {
    uint32_t crc32 = 0;
    std::string crc32Hex;
    std::string sha256Hex;
    uint64_t bytesProcessed = 0;
};

struct BenchmarkResult {
    std::string methodName;
    uint32_t threadsUsed = 1;
    uint64_t dataSizeBytes = 0;
    double compressMBPerSec = 0.0;
    double decompressMBPerSec = 0.0;
    double compressionRatioPercent = 0.0;
    double compressSeconds = 0.0;
    double decompressSeconds = 0.0;
};

class OperationControl {
public:
    OperationControl();
    ~OperationControl();
    OperationControl(const OperationControl&) = delete;
    OperationControl& operator=(const OperationControl&) = delete;

    void requestCancel();
    bool isCancelled() const;
    void pause();
    void resume();
    bool isPaused() const;
    bool waitIfPaused();

    void* nativeHandle() const { return rustHandle_; }

private:
    void* rustHandle_ = nullptr;
};

using ProgressCallback = std::function<void(const ProgressSnapshot&)>;
using PasswordCallback = std::function<std::optional<std::string>(const std::string& archiveName, bool retry)>;
using OverwriteCallback = std::function<OverwriteDecision(const std::filesystem::path& targetPath, uint64_t existingSize, uint64_t incomingSize)>;

} // namespace catorar
