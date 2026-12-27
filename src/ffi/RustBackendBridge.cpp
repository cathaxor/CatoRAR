// Thin C++ <-> Rust FFI Facade delegating 100% of CatoRAR's backend
// (ArchiveEngine, FormatDetector, FormatCapabilities, Hasher, ExtractionGuard,
// SafePreviewEngine, SettingsStore) to `rust/catorar-engine` (`catorar_engine.dll`).

#include "ffi/RustEngineFfi.h"

#include "archive/ArchiveEngine.h"
#include "core/FormatCapabilities.h"
#include "core/FormatDetector.h"
#include "core/Hasher.h"
#include "core/Logger.h"
#include "platform/windows/WindowsPlatform.h"
#include "preview/SafePreviewEngine.h"
#include "security/ExtractionGuard.h"
#include "settings/AppSettings.h"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace catorar {

namespace {

std::string pathToUtf8(const std::filesystem::path& p) {
    auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::filesystem::path utf8ToPath(const std::string& s) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

QString toQ(const std::string& s) {
    return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}

std::string fromQ(const QString& q) {
    QByteArray b = q.toUtf8();
    return std::string(b.constData(), static_cast<size_t>(b.size()));
}

// ---- Enum <-> Rust Serde String Converters ----

QString fmtToJson(ArchiveFormat f) {
    switch (f) {
        case ArchiveFormat::Zip: return "Zip";
        case ArchiveFormat::Zipx: return "Zipx";
        case ArchiveFormat::SevenZip: return "SevenZip";
        case ArchiveFormat::Rar: return "Rar";
        case ArchiveFormat::Rar5: return "Rar5";
        case ArchiveFormat::Tar: return "Tar";
        case ArchiveFormat::TarGz: return "TarGz";
        case ArchiveFormat::TarBz2: return "TarBz2";
        case ArchiveFormat::TarXz: return "TarXz";
        case ArchiveFormat::TarZst: return "TarZst";
        case ArchiveFormat::Gzip: return "Gzip";
        case ArchiveFormat::Bzip2: return "Bzip2";
        case ArchiveFormat::Xz: return "Xz";
        case ArchiveFormat::Zstd: return "Zstd";
        case ArchiveFormat::Lz4: return "Lz4";
        case ArchiveFormat::Iso: return "Iso";
        case ArchiveFormat::Cab: return "Cab";
        case ArchiveFormat::Arj: return "Arj";
        case ArchiveFormat::Lzh: return "Lzh";
        case ArchiveFormat::Lha: return "Lha";
        case ArchiveFormat::Cpio: return "Cpio";
        case ArchiveFormat::Rpm: return "Rpm";
        case ArchiveFormat::Deb: return "Deb";
        case ArchiveFormat::Wim: return "Wim";
        case ArchiveFormat::Dmg: return "Dmg";
        case ArchiveFormat::Vhd: return "Vhd";
        case ArchiveFormat::Vhdx: return "Vhdx";
        case ArchiveFormat::Udf: return "Udf";
        case ArchiveFormat::Xar: return "Xar";
        case ArchiveFormat::Apk: return "Apk";
        case ArchiveFormat::Jar: return "Jar";
        case ArchiveFormat::War: return "War";
        case ArchiveFormat::Ear: return "Ear";
        case ArchiveFormat::Sfx: return "Sfx";
        default: return "Unknown";
    }
}

ArchiveFormat fmtFromJson(const QString& s) {
    if (s == "Zip") return ArchiveFormat::Zip;
    if (s == "Zipx") return ArchiveFormat::Zipx;
    if (s == "SevenZip") return ArchiveFormat::SevenZip;
    if (s == "Rar") return ArchiveFormat::Rar;
    if (s == "Rar5") return ArchiveFormat::Rar5;
    if (s == "Tar") return ArchiveFormat::Tar;
    if (s == "TarGz") return ArchiveFormat::TarGz;
    if (s == "TarBz2") return ArchiveFormat::TarBz2;
    if (s == "TarXz") return ArchiveFormat::TarXz;
    if (s == "TarZst") return ArchiveFormat::TarZst;
    if (s == "Gzip") return ArchiveFormat::Gzip;
    if (s == "Bzip2") return ArchiveFormat::Bzip2;
    if (s == "Xz") return ArchiveFormat::Xz;
    if (s == "Zstd") return ArchiveFormat::Zstd;
    if (s == "Lz4") return ArchiveFormat::Lz4;
    if (s == "Iso") return ArchiveFormat::Iso;
    if (s == "Cab") return ArchiveFormat::Cab;
    if (s == "Arj") return ArchiveFormat::Arj;
    if (s == "Lzh") return ArchiveFormat::Lzh;
    if (s == "Lha") return ArchiveFormat::Lha;
    if (s == "Cpio") return ArchiveFormat::Cpio;
    if (s == "Rpm") return ArchiveFormat::Rpm;
    if (s == "Deb") return ArchiveFormat::Deb;
    if (s == "Wim") return ArchiveFormat::Wim;
    if (s == "Dmg") return ArchiveFormat::Dmg;
    if (s == "Vhd") return ArchiveFormat::Vhd;
    if (s == "Vhdx") return ArchiveFormat::Vhdx;
    if (s == "Udf") return ArchiveFormat::Udf;
    if (s == "Xar") return ArchiveFormat::Xar;
    if (s == "Apk") return ArchiveFormat::Apk;
    if (s == "Jar") return ArchiveFormat::Jar;
    if (s == "War") return ArchiveFormat::War;
    if (s == "Ear") return ArchiveFormat::Ear;
    if (s == "Sfx") return ArchiveFormat::Sfx;
    return ArchiveFormat::Unknown;
}

QString levelToJson(CompressionLevel l) {
    switch (l) {
        case CompressionLevel::Store: return "Store";
        case CompressionLevel::Fastest: return "Fastest";
        case CompressionLevel::Fast: return "Fast";
        case CompressionLevel::Maximum: return "Maximum";
        case CompressionLevel::Ultra: return "Ultra";
        default: return "Normal";
    }
}
CompressionLevel levelFromJson(const QString& s) {
    if (s == "Store") return CompressionLevel::Store;
    if (s == "Fastest") return CompressionLevel::Fastest;
    if (s == "Fast") return CompressionLevel::Fast;
    if (s == "Maximum") return CompressionLevel::Maximum;
    if (s == "Ultra") return CompressionLevel::Ultra;
    return CompressionLevel::Normal;
}

QString methodToJson(CompressionMethod m) {
    switch (m) {
        case CompressionMethod::Copy: return "Copy";
        case CompressionMethod::Deflate: return "Deflate";
        case CompressionMethod::Deflate64: return "Deflate64";
        case CompressionMethod::Lzma: return "Lzma";
        case CompressionMethod::Lzma2: return "Lzma2";
        case CompressionMethod::Ppmd: return "Ppmd";
        case CompressionMethod::Bzip2: return "Bzip2";
        case CompressionMethod::Zstd: return "Zstd";
        case CompressionMethod::Lz4: return "Lz4";
        default: return "Default";
    }
}
CompressionMethod methodFromJson(const QString& s) {
    if (s == "Copy") return CompressionMethod::Copy;
    if (s == "Deflate") return CompressionMethod::Deflate;
    if (s == "Deflate64") return CompressionMethod::Deflate64;
    if (s == "Lzma") return CompressionMethod::Lzma;
    if (s == "Lzma2") return CompressionMethod::Lzma2;
    if (s == "Ppmd") return CompressionMethod::Ppmd;
    if (s == "Bzip2") return CompressionMethod::Bzip2;
    if (s == "Zstd") return CompressionMethod::Zstd;
    if (s == "Lz4") return CompressionMethod::Lz4;
    return CompressionMethod::Default;
}

QString encToJson(EncryptionMethod e) {
    switch (e) {
        case EncryptionMethod::Aes256: return "Aes256";
        case EncryptionMethod::ZipCrypto: return "ZipCrypto";
        default: return "None";
    }
}
EncryptionMethod encFromJson(const QString& s) {
    if (s == "Aes256") return EncryptionMethod::Aes256;
    if (s == "ZipCrypto") return EncryptionMethod::ZipCrypto;
    return EncryptionMethod::None;
}

QString owToJson(OverwritePolicy p) {
    switch (p) {
        case OverwritePolicy::OverwriteAll: return "OverwriteAll";
        case OverwritePolicy::SkipExisting: return "SkipExisting";
        case OverwritePolicy::AutoRename: return "AutoRename";
        case OverwritePolicy::ReplaceOlder: return "ReplaceOlder";
        default: return "Ask";
    }
}
OverwritePolicy owFromJson(const QString& s) {
    if (s == "OverwriteAll") return OverwritePolicy::OverwriteAll;
    if (s == "SkipExisting") return OverwritePolicy::SkipExisting;
    if (s == "AutoRename") return OverwritePolicy::AutoRename;
    if (s == "ReplaceOlder") return OverwritePolicy::ReplaceOlder;
    return OverwritePolicy::Ask;
}

PathValidationStatus pathStatusFromJson(const QString& s) {
    if (s == "Safe") return PathValidationStatus::Safe;
    if (s == "EmptyPath") return PathValidationStatus::EmptyPath;
    if (s == "PathTraversal") return PathValidationStatus::PathTraversal;
    if (s == "AbsolutePath") return PathValidationStatus::AbsolutePath;
    if (s == "AlternateDataStream") return PathValidationStatus::AlternateDataStream;
    if (s == "ReservedDeviceName") return PathValidationStatus::ReservedDeviceName;
    if (s == "InvalidCharacter") return PathValidationStatus::InvalidCharacter;
    if (s == "SymlinkRejected") return PathValidationStatus::SymlinkRejected;
    if (s == "EscapesDestination") return PathValidationStatus::EscapesDestination;
    if (s == "ReparsePointInTarget") return PathValidationStatus::ReparsePointInTarget;
    return PathValidationStatus::InvalidCharacter;
}

// ---- JSON Struct Serializers / Deserializers ----

QJsonObject limitsToJson(const SecurityLimits& l) {
    QJsonObject o;
    o["max_total_extracted_bytes"] = static_cast<qint64>(l.maxTotalExtractedBytes);
    o["max_single_file_bytes"] = static_cast<qint64>(l.maxSingleFileBytes);
    o["max_entry_count"] = static_cast<qint64>(l.maxEntryCount);
    o["max_compression_ratio"] = l.maxCompressionRatio;
    o["bomb_check_min_bytes"] = static_cast<qint64>(l.bombCheckMinBytes);
    o["allow_symlinks"] = l.allowSymlinks;
    o["allow_absolute_paths"] = l.allowAbsolutePaths;
    o["allow_alternate_data_streams"] = l.allowAlternateDataStreams;
    o["preserve_mark_of_the_web"] = l.preserveMarkOfTheWeb;
    return o;
}

SecurityLimits limitsFromJson(const QJsonObject& o) {
    SecurityLimits l;
    if (o.contains("max_total_extracted_bytes")) l.maxTotalExtractedBytes = static_cast<uint64_t>(o["max_total_extracted_bytes"].toDouble());
    if (o.contains("max_single_file_bytes")) l.maxSingleFileBytes = static_cast<uint64_t>(o["max_single_file_bytes"].toDouble());
    if (o.contains("max_entry_count")) l.maxEntryCount = static_cast<uint64_t>(o["max_entry_count"].toDouble());
    if (o.contains("max_compression_ratio")) l.maxCompressionRatio = o["max_compression_ratio"].toDouble();
    if (o.contains("bomb_check_min_bytes")) l.bombCheckMinBytes = static_cast<uint64_t>(o["bomb_check_min_bytes"].toDouble());
    if (o.contains("allow_symlinks")) l.allowSymlinks = o["allow_symlinks"].toBool();
    if (o.contains("allow_absolute_paths")) l.allowAbsolutePaths = o["allow_absolute_paths"].toBool();
    if (o.contains("allow_alternate_data_streams")) l.allowAlternateDataStreams = o["allow_alternate_data_streams"].toBool();
    if (o.contains("preserve_mark_of_the_web")) l.preserveMarkOfTheWeb = o["preserve_mark_of_the_web"].toBool();
    return l;
}

QJsonObject createOptsToJson(const CreateOptions& c) {
    QJsonObject o;
    o["output_path"] = toQ(pathToUtf8(c.outputPath));
    o["format"] = fmtToJson(c.format);
    o["level"] = levelToJson(c.level);
    o["method"] = methodToJson(c.method);
    o["dictionary_size_bytes"] = static_cast<qint64>(c.dictionarySizeBytes);
    o["word_size"] = static_cast<qint64>(c.wordSize);
    o["solid_block_size_bytes"] = static_cast<qint64>(c.solidBlockSizeBytes);
    o["thread_count"] = static_cast<qint64>(c.threadCount);
    o["split_volume_bytes"] = static_cast<qint64>(c.splitVolumeBytes);
    o["password"] = toQ(c.password);
    o["encryption"] = encToJson(c.encryption);
    o["encrypt_headers"] = c.encryptHeaders;
    o["delete_source_after_success"] = c.deleteSourceAfterSuccess;
    o["test_after_creation"] = c.testAfterCreation;
    o["preserve_timestamps"] = c.preserveTimestamps;
    o["preserve_permissions"] = c.preservePermissions;
    o["comment"] = toQ(c.comment);
    o["create_sfx"] = c.createSfx;
    o["base_directory"] = toQ(pathToUtf8(c.baseDirectory));
    return o;
}

QJsonObject extractOptsToJson(const ExtractOptions& e) {
    QJsonObject o;
    o["destination_dir"] = toQ(pathToUtf8(e.destinationDir));
    QJsonArray sel;
    for (const auto& s : e.selectedPaths) sel.append(toQ(s));
    o["selected_paths"] = sel;
    o["preserve_directory_structure"] = e.preserveDirectoryStructure;
    o["overwrite_policy"] = owToJson(e.overwritePolicy);
    o["password"] = toQ(e.password);
    o["delete_archive_after_success"] = e.deleteArchiveAfterSuccess;
    o["preserve_timestamps"] = e.preserveTimestamps;
    o["security_limits"] = limitsToJson(e.securityLimits);
    return o;
}

ArchiveEntry entryFromJson(const QJsonObject& o) {
    ArchiveEntry e;
    e.index = static_cast<uint32_t>(o["index"].toDouble());
    e.path = fromQ(o["path"].toString());
    e.name = fromQ(o["name"].toString());
    e.uncompressedSize = static_cast<uint64_t>(o["uncompressed_size"].toDouble());
    e.compressedSize = static_cast<uint64_t>(o["compressed_size"].toDouble());
    e.crc32 = static_cast<uint32_t>(o["crc32"].toDouble());
    e.hasCrc = o["has_crc"].toBool();
    e.isDirectory = o["is_directory"].toBool();
    e.isEncrypted = o["is_encrypted"].toBool();
    e.isSymlink = o["is_symlink"].toBool();
    e.symlinkTarget = fromQ(o["symlink_target"].toString());
    e.modifiedTimeUnix = static_cast<int64_t>(o["modified_time_unix"].toDouble());
    e.attributes = static_cast<uint32_t>(o["attributes"].toDouble());
    e.method = fromQ(o["method"].toString());
    e.comment = fromQ(o["comment"].toString());
    return e;
}

QJsonObject entryToJson(const ArchiveEntry& e) {
    QJsonObject o;
    o["index"] = static_cast<qint64>(e.index);
    o["path"] = toQ(e.path);
    o["name"] = toQ(e.name);
    o["uncompressed_size"] = static_cast<qint64>(e.uncompressedSize);
    o["compressed_size"] = static_cast<qint64>(e.compressedSize);
    o["crc32"] = static_cast<qint64>(e.crc32);
    o["has_crc"] = e.hasCrc;
    o["is_directory"] = e.isDirectory;
    o["is_encrypted"] = e.isEncrypted;
    o["is_symlink"] = e.isSymlink;
    o["symlink_target"] = toQ(e.symlinkTarget);
    o["modified_time_unix"] = static_cast<qint64>(e.modifiedTimeUnix);
    o["attributes"] = static_cast<qint64>(e.attributes);
    o["method"] = toQ(e.method);
    o["comment"] = toQ(e.comment);
    return o;
}

ArchiveInfo infoFromJson(const QJsonObject& o) {
    ArchiveInfo i;
    i.filePath = utf8ToPath(fromQ(o["file_path"].toString()));
    i.format = fmtFromJson(o["format"].toString());
    i.formatName = fromQ(o["format_name"].toString());
    i.backendName = fromQ(o["backend_name"].toString());
    i.physicalSize = static_cast<uint64_t>(o["physical_size"].toDouble());
    i.totalUncompressedSize = static_cast<uint64_t>(o["total_uncompressed_size"].toDouble());
    i.totalCompressedSize = static_cast<uint64_t>(o["total_compressed_size"].toDouble());
    i.fileCount = static_cast<uint64_t>(o["file_count"].toDouble());
    i.directoryCount = static_cast<uint64_t>(o["directory_count"].toDouble());
    i.isSolid = o["is_solid"].toBool();
    i.isMultiVolume = o["is_multi_volume"].toBool();
    i.volumeCount = static_cast<uint32_t>(o["volume_count"].toDouble());
    i.hasEncryptedEntries = o["has_encrypted_entries"].toBool();
    i.hasEncryptedHeaders = o["has_encrypted_headers"].toBool();
    i.methodSummary = fromQ(o["method_summary"].toString());
    i.comment = fromQ(o["comment"].toString());
    for (const auto& v : o["detected_volumes"].toArray()) {
        i.detectedVolumes.push_back(utf8ToPath(fromQ(v.toString())));
    }
    return i;
}

HashResult hashFromJson(const QJsonObject& o) {
    HashResult h;
    h.crc32 = static_cast<uint32_t>(o["crc32"].toDouble());
    h.crc32Hex = fromQ(o["crc32_hex"].toString());
    h.sha256Hex = fromQ(o["sha256_hex"].toString());
    h.bytesProcessed = static_cast<uint64_t>(o["bytes_processed"].toDouble());
    return h;
}

DetectionResult detectionFromJson(const QJsonObject& o) {
    DetectionResult d;
    d.format = fmtFromJson(o["format"].toString());
    d.embeddedFormat = fmtFromJson(o["embedded_format"].toString());
    d.detectedBySignature = o["detected_by_signature"].toBool();
    d.isMultiVolume = o["is_multi_volume"].toBool();
    d.signatureDescription = fromQ(o["signature_description"].toString());
    for (const auto& v : o["volume_siblings"].toArray()) {
        d.volumeSiblings.push_back(utf8ToPath(fromQ(v.toString())));
    }
    return d;
}

Error errorFromJson(const QJsonObject& o) {
    return Error::make(o["code"].toInt(), fromQ(o["message"].toString()), fromQ(o["detail"].toString()));
}

ProgressSnapshot progressFromJson(const QJsonObject& o) {
    ProgressSnapshot p;
    p.currentItem = fromQ(o["current_item"].toString());
    p.currentFileBytesDone = static_cast<uint64_t>(o["current_file_bytes_done"].toDouble());
    p.currentFileBytesTotal = static_cast<uint64_t>(o["current_file_bytes_total"].toDouble());
    p.totalBytesDone = static_cast<uint64_t>(o["total_bytes_done"].toDouble());
    p.totalBytesExpected = static_cast<uint64_t>(o["total_bytes_expected"].toDouble());
    p.filesProcessed = static_cast<uint64_t>(o["files_processed"].toDouble());
    p.totalFiles = static_cast<uint64_t>(o["total_files"].toDouble());
    p.currentSpeedBytesPerSec = o["current_speed_bytes_per_sec"].toDouble();
    p.averageSpeedBytesPerSec = o["average_speed_bytes_per_sec"].toDouble();
    p.elapsedSeconds = o["elapsed_seconds"].toDouble();
    p.estimatedRemainingSeconds = o["estimated_remaining_seconds"].toDouble();
    p.compressionRatio = o["compression_ratio"].toDouble();
    p.activeThreads = static_cast<uint32_t>(o["active_threads"].toDouble());
    p.statusText = fromQ(o["status_text"].toString());
    p.supportsPause = o["supports_pause"].toBool();
    return p;
}

struct CallbackBridge {
    ProgressCallback progressCb;
    PasswordCallback passwordCb;
    OverwriteCallback overwriteCb;

    static void onProgress(const char* json, void* ud) {
        auto* self = static_cast<CallbackBridge*>(ud);
        if (!self || !self->progressCb || !json) return;
        const auto doc = QJsonDocument::fromJson(QByteArray(json));
        if (doc.isObject()) self->progressCb(progressFromJson(doc.object()));
    }

    static char* onPassword(const char* arcName, int retry, void* ud) {
        auto* self = static_cast<CallbackBridge*>(ud);
        if (!self || !self->passwordCb) return nullptr;
        auto res = self->passwordCb(arcName ? std::string(arcName) : std::string(), retry != 0);
        if (!res.has_value()) return nullptr;
        char* copy = static_cast<char*>(std::malloc(res->size() + 1));
        if (!copy) return nullptr;
        std::memcpy(copy, res->data(), res->size());
        copy[res->size()] = '\0';
        return copy;
    }

    static int onOverwrite(const char* target, uint64_t exSz, uint64_t inSz, void* ud) {
        auto* self = static_cast<CallbackBridge*>(ud);
        if (!self || !self->overwriteCb) return static_cast<int>(OverwriteDecision::Skip);
        return static_cast<int>(self->overwriteCb(utf8ToPath(target ? std::string(target) : std::string()), exSz, inSz));
    }

    static void freeHostStr(char* s) { std::free(s); }

    CatoRarFfiCallbacks makeCbs() {
        CatoRarFfiCallbacks c{};
        c.userData = this;
        c.onProgress = progressCb ? &onProgress : nullptr;
        c.onPassword = passwordCb ? &onPassword : nullptr;
        c.onOverwrite = overwriteCb ? &onOverwrite : nullptr;
        c.freeHostString = &freeHostStr;
        return c;
    }
};

struct RpcResponse {
    bool ok = false;
    Error error;
    QJsonValue data;
};

RpcResponse parseEnvelope(char* raw) {
    RpcResponse r;
    if (!raw) {
        r.error = Error::make(9000, "Null response from Rust engine");
        return r;
    }
    const auto doc = QJsonDocument::fromJson(QByteArray(raw));
    catorar_free_string(raw);
    if (!doc.isObject()) {
        r.error = Error::make(9001, "Malformed JSON from Rust engine");
        return r;
    }
    const auto obj = doc.object();
    r.ok = obj["ok"].toBool();
    r.error = errorFromJson(obj["error"].toObject());
    r.data = obj["data"];
    return r;
}

RpcResponse callRust(
    const CatoRarRustEngine* engine,
    const QJsonObject& req,
    OperationControl* control = nullptr,
    ProgressCallback progressCb = nullptr,
    PasswordCallback passwordCb = nullptr,
    OverwriteCallback overwriteCb = nullptr) {
    const QByteArray payload = QJsonDocument(req).toJson(QJsonDocument::Compact);
    CallbackBridge bridge{std::move(progressCb), std::move(passwordCb), std::move(overwriteCb)};
    CatoRarFfiCallbacks cbs = bridge.makeCbs();
    const bool hasCbs = cbs.onProgress || cbs.onPassword || cbs.onOverwrite;
    const CatoRarRustControl* ctrlPtr = control ? static_cast<const CatoRarRustControl*>(control->nativeHandle()) : nullptr;
    return parseEnvelope(catorar_call_json(engine, payload.constData(), ctrlPtr, hasCbs ? &cbs : nullptr));
}

QJsonObject settingsToJson(const AppSettings& s) {
    QJsonObject o;
    o["theme_mode"] = (s.themeMode == ThemeMode::Light) ? "Light" : (s.themeMode == ThemeMode::System ? "System" : "Dark");
    o["accent_color_hex"] = toQ(s.accentColorHex);
    o["use_system_accent_color"] = s.useSystemAccentColor;
    o["enable_mica_backdrop"] = s.enableMicaBackdrop;
    o["font_size_pt"] = s.fontSizePt;
    o["density"] = (s.density == UiDensity::Compact) ? "Compact" : (s.density == UiDensity::Comfortable ? "Comfortable" : "Normal");
    o["toolbar_icon_size"] = s.toolbarIconSize;
    o["show_sidebar"] = s.showSidebar;
    o["show_preview_panel"] = s.showPreviewPanel;
    o["enable_animations"] = s.enableAnimations;
    o["default_view_mode"] =
        (s.defaultViewMode == BrowserViewMode::List) ? "List" :
        (s.defaultViewMode == BrowserViewMode::LargeIcons) ? "LargeIcons" :
        (s.defaultViewMode == BrowserViewMode::SmallIcons) ? "SmallIcons" :
        (s.defaultViewMode == BrowserViewMode::Grid) ? "Grid" : "Details";
    o["language"] = toQ(s.language);
    o["default_format"] = fmtToJson(s.defaultFormat);
    o["default_level"] = levelToJson(s.defaultLevel);
    o["default_method"] = methodToJson(s.defaultMethod);
    o["cpu_thread_limit"] = static_cast<qint64>(s.cpuThreadLimit);
    o["memory_limit_mib"] = static_cast<qint64>(s.memoryLimitMiB);
    QJsonArray profs;
    for (const auto& p : s.profiles) {
        QJsonObject po;
        po["name"] = toQ(p.name);
        po["format"] = fmtToJson(p.format);
        po["level"] = levelToJson(p.level);
        po["method"] = methodToJson(p.method);
        po["dictionary_size_bytes"] = static_cast<qint64>(p.dictionarySizeBytes);
        po["word_size"] = static_cast<qint64>(p.wordSize);
        po["solid_block_size_bytes"] = static_cast<qint64>(p.solidBlockSizeBytes);
        po["thread_count"] = static_cast<qint64>(p.threadCount);
        po["encryption"] = encToJson(p.encryption);
        po["encrypt_headers"] = p.encryptHeaders;
        profs.append(po);
    }
    o["profiles"] = profs;
    o["default_extract_path"] = toQ(s.defaultExtractPath);
    o["default_overwrite_policy"] = owToJson(s.defaultOverwritePolicy);
    o["open_folder_after_extract"] = s.openFolderAfterExtract;
    o["preserve_timestamps"] = s.preserveTimestamps;
    o["custom_temp_dir"] = toQ(s.customTempDir);
    QJsonObject cm;
    cm["enabled"] = s.contextMenu.enabled;
    cm["open_with_catorar"] = s.contextMenu.openWithCatoRAR;
    cm["add_to_archive"] = s.contextMenu.addToArchive;
    cm["add_to_zip"] = s.contextMenu.addToZip;
    cm["add_to_7z"] = s.contextMenu.addTo7z;
    cm["compress_and_email"] = s.contextMenu.compressAndEmail;
    cm["extract_files"] = s.contextMenu.extractFiles;
    cm["extract_here"] = s.contextMenu.extractHere;
    cm["extract_to_folder"] = s.contextMenu.extractToFolder;
    cm["test_archive"] = s.contextMenu.testArchive;
    cm["calculate_checksum"] = s.contextMenu.calculateChecksum;
    o["context_menu"] = cm;
    auto toArr = [](const std::vector<std::string>& v) {
        QJsonArray a;
        for (const auto& x : v) a.append(toQ(x));
        return a;
    };
    o["associated_extensions"] = toArr(s.associatedExtensions);
    o["auto_clean_temp_on_exit"] = s.autoCleanTempOnExit;
    o["enable_logging"] = s.enableLogging;
    o["max_concurrent_ops"] = s.maxConcurrentOps;
    o["security_limits"] = limitsToJson(s.securityLimits);
    o["restore_tabs_on_startup"] = s.restoreTabsOnStartup;
    o["recent_archives"] = toArr(s.recentArchives);
    o["recent_extract_destinations"] = toArr(s.recentExtractDestinations);
    o["favorite_paths"] = toArr(s.favoritePaths);
    return o;
}

AppSettings settingsFromJson(const QJsonObject& o) {
    AppSettings s;
    const QString tm = o["theme_mode"].toString();
    s.themeMode = (tm == "Light") ? ThemeMode::Light : (tm == "System" ? ThemeMode::System : ThemeMode::Dark);
    if (o.contains("accent_color_hex")) s.accentColorHex = fromQ(o["accent_color_hex"].toString());
    s.useSystemAccentColor = o["use_system_accent_color"].toBool(s.useSystemAccentColor);
    s.enableMicaBackdrop = o["enable_mica_backdrop"].toBool(s.enableMicaBackdrop);
    s.fontSizePt = o["font_size_pt"].toInt(s.fontSizePt);
    const QString dn = o["density"].toString();
    s.density = (dn == "Normal") ? UiDensity::Normal : (dn == "Comfortable" ? UiDensity::Comfortable : UiDensity::Compact);
    s.toolbarIconSize = o["toolbar_icon_size"].toInt(s.toolbarIconSize);
    s.showSidebar = o["show_sidebar"].toBool(s.showSidebar);
    s.showPreviewPanel = o["show_preview_panel"].toBool(s.showPreviewPanel);
    s.enableAnimations = o["enable_animations"].toBool(s.enableAnimations);
    const QString vm = o["default_view_mode"].toString();
    s.defaultViewMode =
        (vm == "List") ? BrowserViewMode::List :
        (vm == "LargeIcons") ? BrowserViewMode::LargeIcons :
        (vm == "SmallIcons") ? BrowserViewMode::SmallIcons :
        (vm == "Grid") ? BrowserViewMode::Grid : BrowserViewMode::Details;
    if (o.contains("language")) s.language = fromQ(o["language"].toString());
    if (o.contains("default_format")) s.defaultFormat = fmtFromJson(o["default_format"].toString());
    if (o.contains("default_level")) s.defaultLevel = levelFromJson(o["default_level"].toString());
    if (o.contains("default_method")) s.defaultMethod = methodFromJson(o["default_method"].toString());
    s.cpuThreadLimit = static_cast<uint32_t>(o["cpu_thread_limit"].toDouble());
    s.memoryLimitMiB = static_cast<uint64_t>(o["memory_limit_mib"].toDouble());
    s.profiles.clear();
    for (const auto& pv : o["profiles"].toArray()) {
        const auto po = pv.toObject();
        CompressionProfile p;
        p.name = fromQ(po["name"].toString());
        p.format = fmtFromJson(po["format"].toString());
        p.level = levelFromJson(po["level"].toString());
        p.method = methodFromJson(po["method"].toString());
        p.dictionarySizeBytes = static_cast<uint64_t>(po["dictionary_size_bytes"].toDouble());
        p.wordSize = static_cast<uint32_t>(po["word_size"].toDouble());
        p.solidBlockSizeBytes = static_cast<uint64_t>(po["solid_block_size_bytes"].toDouble());
        p.threadCount = static_cast<uint32_t>(po["thread_count"].toDouble());
        p.encryption = encFromJson(po["encryption"].toString());
        p.encryptHeaders = po["encrypt_headers"].toBool();
        s.profiles.push_back(std::move(p));
    }
    s.defaultExtractPath = fromQ(o["default_extract_path"].toString());
    if (o.contains("default_overwrite_policy")) s.defaultOverwritePolicy = owFromJson(o["default_overwrite_policy"].toString());
    s.openFolderAfterExtract = o["open_folder_after_extract"].toBool(s.openFolderAfterExtract);
    s.preserveTimestamps = o["preserve_timestamps"].toBool(s.preserveTimestamps);
    s.customTempDir = fromQ(o["custom_temp_dir"].toString());
    if (o.contains("context_menu")) {
        const auto cm = o["context_menu"].toObject();
        s.contextMenu.enabled = cm["enabled"].toBool();
        s.contextMenu.openWithCatoRAR = cm["open_with_catorar"].toBool(true);
        s.contextMenu.addToArchive = cm["add_to_archive"].toBool(true);
        s.contextMenu.addToZip = cm["add_to_zip"].toBool(true);
        s.contextMenu.addTo7z = cm["add_to_7z"].toBool(true);
        s.contextMenu.compressAndEmail = cm["compress_and_email"].toBool(false);
        s.contextMenu.extractFiles = cm["extract_files"].toBool(true);
        s.contextMenu.extractHere = cm["extract_here"].toBool(true);
        s.contextMenu.extractToFolder = cm["extract_to_folder"].toBool(true);
        s.contextMenu.testArchive = cm["test_archive"].toBool(true);
        s.contextMenu.calculateChecksum = cm["calculate_checksum"].toBool(true);
    }
    auto fromArr = [](const QJsonArray& a) {
        std::vector<std::string> out;
        for (const auto& v : a) out.push_back(fromQ(v.toString()));
        return out;
    };
    s.associatedExtensions = fromArr(o["associated_extensions"].toArray());
    s.autoCleanTempOnExit = o["auto_clean_temp_on_exit"].toBool(s.autoCleanTempOnExit);
    s.enableLogging = o["enable_logging"].toBool(s.enableLogging);
    s.maxConcurrentOps = o["max_concurrent_ops"].toInt(s.maxConcurrentOps);
    if (o.contains("security_limits")) s.securityLimits = limitsFromJson(o["security_limits"].toObject());
    s.restoreTabsOnStartup = o["restore_tabs_on_startup"].toBool(s.restoreTabsOnStartup);
    s.recentArchives = fromArr(o["recent_archives"].toArray());
    s.recentExtractDestinations = fromArr(o["recent_extract_destinations"].toArray());
    s.favoritePaths = fromArr(o["favorite_paths"].toArray());
    return s;
}

} // namespace

// ============================================================================
// OperationControl (delegates to Rust atomic + Condvar OperationControl)
// ============================================================================
OperationControl::OperationControl() : rustHandle_(catorar_control_new()) {}
OperationControl::~OperationControl() {
    if (rustHandle_) catorar_control_free(static_cast<CatoRarRustControl*>(rustHandle_));
}
void OperationControl::requestCancel() { catorar_control_cancel(static_cast<CatoRarRustControl*>(rustHandle_)); }
bool OperationControl::isCancelled() const { return catorar_control_is_cancelled(static_cast<const CatoRarRustControl*>(rustHandle_)) != 0; }
void OperationControl::pause() { catorar_control_pause(static_cast<CatoRarRustControl*>(rustHandle_)); }
void OperationControl::resume() { catorar_control_resume(static_cast<CatoRarRustControl*>(rustHandle_)); }
bool OperationControl::isPaused() const { return catorar_control_is_paused(static_cast<const CatoRarRustControl*>(rustHandle_)) != 0; }
bool OperationControl::waitIfPaused() { return !isCancelled(); }

// ============================================================================
// FormatCapabilities (delegates to Rust capabilities.rs)
// ============================================================================
const std::vector<FormatCapability>& FormatCapabilities::all(bool sevenZipAvailable) {
    static std::mutex mu;
    static std::vector<FormatCapability> cacheTrue, cacheFalse;
    std::lock_guard<std::mutex> lk(mu);
    auto& target = sevenZipAvailable ? cacheTrue : cacheFalse;
    if (!target.empty()) return target;

    QJsonObject req;
    req["op"] = "capabilities";
    req["seven_zip_available"] = sevenZipAvailable;
    auto resp = callRust(nullptr, req);
    if (resp.ok) {
        for (const auto& v : resp.data.toArray()) {
            const auto o = v.toObject();
            FormatCapability c;
            c.format = fmtFromJson(o["format"].toString());
            c.id = fromQ(o["id"].toString());
            c.displayName = fromQ(o["display_name"].toString());
            for (const auto& e : o["extensions"].toArray()) c.extensions.push_back(fromQ(e.toString()));
            c.canOpen = o["can_open"].toBool();
            c.canExtract = o["can_extract"].toBool();
            c.canCreate = o["can_create"].toBool();
            c.canUpdate = o["can_update"].toBool();
            c.canEncrypt = o["can_encrypt"].toBool();
            c.canEncryptHeaders = o["can_encrypt_headers"].toBool();
            c.canTest = o["can_test"].toBool();
            c.supportsMultiVolumeRead = o["supports_multi_volume_read"].toBool();
            c.supportsMultiVolumeWrite = o["supports_multi_volume_write"].toBool();
            c.supportsSolid = o["supports_solid"].toBool();
            c.supportsComments = o["supports_comments"].toBool();
            for (const auto& m : o["supported_methods"].toArray()) c.supportedMethods.push_back(methodFromJson(m.toString()));
            for (const auto& e : o["supported_encryptions"].toArray()) c.supportedEncryptions.push_back(encFromJson(e.toString()));
            c.preferredBackend = fromQ(o["preferred_backend"].toString());
            c.notes = fromQ(o["notes"].toString());
            target.push_back(std::move(c));
        }
    }
    return target;
}

const FormatCapability* FormatCapabilities::find(ArchiveFormat fmt, bool sevenZipAvailable) {
    for (const auto& c : all(sevenZipAvailable)) {
        if (c.format == fmt) return &c;
    }
    return nullptr;
}

const FormatCapability* FormatCapabilities::findById(const std::string& id, bool sevenZipAvailable) {
    for (const auto& c : all(sevenZipAvailable)) {
        if (c.id == id) return &c;
    }
    return nullptr;
}

std::string FormatCapabilities::formatDisplayName(ArchiveFormat fmt) {
    if (const auto* c = find(fmt, true)) return c->displayName;
    return "Unknown";
}
std::string FormatCapabilities::formatId(ArchiveFormat fmt) {
    if (const auto* c = find(fmt, true)) return c->id;
    return "unknown";
}
std::string FormatCapabilities::methodDisplayName(CompressionMethod m) {
    switch (m) {
        case CompressionMethod::Copy: return "Store (Copy)";
        case CompressionMethod::Deflate: return "Deflate";
        case CompressionMethod::Deflate64: return "Deflate64";
        case CompressionMethod::Lzma: return "LZMA";
        case CompressionMethod::Lzma2: return "LZMA2";
        case CompressionMethod::Ppmd: return "PPMd";
        case CompressionMethod::Bzip2: return "BZip2";
        case CompressionMethod::Zstd: return "Zstandard";
        case CompressionMethod::Lz4: return "LZ4";
        default: return "Default";
    }
}
std::string FormatCapabilities::levelDisplayName(CompressionLevel l) {
    switch (l) {
        case CompressionLevel::Store: return "Store";
        case CompressionLevel::Fastest: return "Fastest";
        case CompressionLevel::Fast: return "Fast";
        case CompressionLevel::Maximum: return "Maximum";
        case CompressionLevel::Ultra: return "Ultra";
        default: return "Normal";
    }
}
std::string FormatCapabilities::encryptionDisplayName(EncryptionMethod e) {
    switch (e) {
        case EncryptionMethod::Aes256: return "AES-256";
        case EncryptionMethod::ZipCrypto: return "ZipCrypto (Legacy)";
        default: return "None";
    }
}

// ============================================================================
// FormatDetector (delegates to Rust detector.rs)
// ============================================================================
DetectionResult FormatDetector::detectFile(const std::filesystem::path& path) {
    QJsonObject req;
    req["op"] = "detect_file";
    req["path"] = toQ(pathToUtf8(path));
    auto resp = callRust(nullptr, req);
    return resp.ok ? detectionFromJson(resp.data.toObject()) : DetectionResult{};
}

DetectionResult FormatDetector::detectBuffer(const uint8_t* data, size_t size, const std::string& filenameHint) {
    auto resp = parseEnvelope(catorar_detect_buffer_json(data, size, filenameHint.c_str()));
    return resp.ok ? detectionFromJson(resp.data.toObject()) : DetectionResult{};
}

ArchiveFormat FormatDetector::inferCreationFormatFromPath(const std::filesystem::path& path) {
    QJsonObject req;
    req["op"] = "infer_creation_format";
    req["path"] = toQ(pathToUtf8(path));
    auto resp = callRust(nullptr, req);
    return resp.ok ? fmtFromJson(resp.data.toString()) : ArchiveFormat::Unknown;
}

bool FormatDetector::isLikelyArchive(const std::filesystem::path& path) {
    QJsonObject req;
    req["op"] = "is_likely_archive";
    req["path"] = toQ(pathToUtf8(path));
    auto resp = callRust(nullptr, req);
    return resp.ok && resp.data.toBool();
}

std::vector<std::filesystem::path> FormatDetector::findVolumeSiblings(const std::filesystem::path& path) {
    QJsonObject req;
    req["op"] = "find_volume_siblings";
    req["path"] = toQ(pathToUtf8(path));
    auto resp = callRust(nullptr, req);
    std::vector<std::filesystem::path> out;
    if (resp.ok) {
        for (const auto& v : resp.data.toArray()) out.push_back(utf8ToPath(fromQ(v.toString())));
    }
    return out;
}

// ============================================================================
// Hasher (delegates to Rust hasher.rs — crc32fast SIMD + sha2)
// ============================================================================
Result<HashResult> Hasher::hashFile(const std::filesystem::path& path, OperationControl* control, ProgressCallback progress) {
    QJsonObject req;
    req["op"] = "hash_file";
    req["path"] = toQ(pathToUtf8(path));
    auto resp = callRust(nullptr, req, control, std::move(progress));
    if (!resp.ok) return Result<HashResult>::failure(resp.error.code, resp.error.message, resp.error.detail);
    return Result<HashResult>::success(hashFromJson(resp.data.toObject()));
}

HashResult Hasher::hashBuffer(const uint8_t* data, size_t size) {
    auto resp = parseEnvelope(catorar_hash_buffer_json(data, size));
    return resp.ok ? hashFromJson(resp.data.toObject()) : HashResult{};
}

uint32_t Hasher::crc32Buffer(const uint8_t* data, size_t size, uint32_t seed) {
    return catorar_crc32_buffer(data, size, seed);
}

std::string Hasher::toHex(uint32_t value) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%08X", value);
    return std::string(buf);
}

std::string Hasher::toHex(const uint8_t* bytes, size_t len) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out.push_back(kHex[bytes[i] >> 4]);
        out.push_back(kHex[bytes[i] & 0x0F]);
    }
    return out;
}

// ============================================================================
// ExtractionGuard (delegates to Rust security.rs)
// ============================================================================
ExtractionGuard::ExtractionGuard(std::filesystem::path destinationRoot, SecurityLimits limits)
    : canonicalRoot_(std::move(destinationRoot)), limits_(std::move(limits)) {}

PathValidationResult ExtractionGuard::validateEntryPath(const std::string& rawEntryPath,
                                                        bool isSymlink,
                                                        bool preserveDirectoryStructure) const {
    QJsonObject req;
    req["op"] = "validate_entry_path";
    req["destination_root"] = toQ(pathToUtf8(canonicalRoot_));
    req["limits"] = limitsToJson(limits_);
    req["raw_entry_path"] = toQ(rawEntryPath);
    req["is_symlink"] = isSymlink;
    req["preserve_directory_structure"] = preserveDirectoryStructure;
    auto resp = callRust(nullptr, req);
    PathValidationResult r;
    if (resp.ok) {
        const auto o = resp.data.toObject();
        r.status = pathStatusFromJson(o["status"].toString());
        r.resolvedTargetPath = utf8ToPath(fromQ(o["resolved_target_path"].toString()));
        r.normalizedRelativePath = fromQ(o["normalized_relative_path"].toString());
        r.reason = fromQ(o["reason"].toString());
    } else {
        r.status = PathValidationStatus::InvalidCharacter;
        r.reason = resp.error.message;
    }
    return r;
}

Error ExtractionGuard::checkResourceBudget(uint64_t entryCountSoFar,
                                           uint64_t entryBytesSoFar,
                                           uint64_t totalBytesSoFar,
                                           uint64_t archivePhysicalSize) const {
    QJsonObject req;
    req["op"] = "check_resource_budget";
    req["destination_root"] = toQ(pathToUtf8(canonicalRoot_));
    req["limits"] = limitsToJson(limits_);
    req["entry_count"] = static_cast<qint64>(entryCountSoFar);
    req["entry_bytes"] = static_cast<qint64>(entryBytesSoFar);
    req["total_bytes"] = static_cast<qint64>(totalBytesSoFar);
    req["archive_physical_size"] = static_cast<qint64>(archivePhysicalSize);
    auto resp = callRust(nullptr, req);
    return resp.ok ? Error::success() : resp.error;
}

bool ExtractionGuard::isWindowsReservedDeviceName(const std::string& component) {
    QJsonObject req;
    req["op"] = "is_reserved_device_name";
    req["component"] = toQ(component);
    auto resp = callRust(nullptr, req);
    return resp.ok && resp.data.toBool();
}

bool ExtractionGuard::isReparsePoint(const std::filesystem::path& p) {
    QJsonObject req;
    req["op"] = "is_reparse_point";
    req["path"] = toQ(pathToUtf8(p));
    auto resp = callRust(nullptr, req);
    return resp.ok && resp.data.toBool();
}

void ExtractionGuard::propagateMarkOfTheWeb(const std::filesystem::path& sourceArchive,
                                            const std::filesystem::path& extractedFile) {
    QJsonObject req;
    req["op"] = "propagate_motw";
    req["source"] = toQ(pathToUtf8(sourceArchive));
    req["extracted"] = toQ(pathToUtf8(extractedFile));
    callRust(nullptr, req);
}

std::optional<std::string> ExtractionGuard::readMarkOfTheWeb(const std::filesystem::path& filePath) {
    QJsonObject req;
    req["op"] = "read_motw";
    req["path"] = toQ(pathToUtf8(filePath));
    auto resp = callRust(nullptr, req);
    if (resp.ok && resp.data.isString()) return fromQ(resp.data.toString());
    return std::nullopt;
}

void ExtractionGuard::hardenProcessDllSearchOrder() {
    catorar_harden_dll_search_order();
}

Result<std::filesystem::path> ExtractionGuard::createSecureTempDir(const std::string& prefix) {
    QJsonObject req;
    req["op"] = "create_temp_dir";
    req["prefix"] = toQ(prefix);
    auto resp = callRust(nullptr, req);
    if (!resp.ok) return Result<std::filesystem::path>::failure(resp.error.code, resp.error.message, resp.error.detail);
    return Result<std::filesystem::path>::success(utf8ToPath(fromQ(resp.data.toString())));
}

void ExtractionGuard::removeTempDir(const std::filesystem::path& dir) {
    QJsonObject req;
    req["op"] = "remove_temp_dir";
    req["path"] = toQ(pathToUtf8(dir));
    callRust(nullptr, req);
}

// ============================================================================
// SafePreviewEngine (delegates to Rust preview.rs)
// ============================================================================
PreviewPayload SafePreviewEngine::buildPreview(const std::string& filename,
                                               const std::vector<uint8_t>& bytes,
                                               uint64_t originalSize) {
    auto resp = parseEnvelope(catorar_build_preview_json(filename.c_str(), bytes.data(), bytes.size(), originalSize));
    PreviewPayload p;
    if (!resp.ok) return p;
    const auto o = resp.data.toObject();
    const QString k = o["kind"].toString();
    p.kind = (k == "PlainText") ? PreviewKind::PlainText :
             (k == "SourceCode") ? PreviewKind::SourceCode :
             (k == "Json") ? PreviewKind::Json :
             (k == "Xml") ? PreviewKind::Xml :
             (k == "Markdown") ? PreviewKind::Markdown :
             (k == "Image") ? PreviewKind::Image :
             (k == "BinaryHex") ? PreviewKind::BinaryHex : PreviewKind::Empty;
    p.filename = fromQ(o["filename"].toString());
    p.mimeHint = fromQ(o["mime_hint"].toString());
    p.totalSize = static_cast<uint64_t>(o["total_size"].toDouble());
    p.truncated = o["truncated"].toBool();
    p.textContent = fromQ(o["text_content"].toString());
    p.hexDump = fromQ(o["hex_dump"].toString());
    if (p.kind == PreviewKind::Image) p.rawImageBytes = bytes;
    p.hashes = hashFromJson(o["hashes"].toObject());
    return p;
}

std::string SafePreviewEngine::formatHexDump(const uint8_t* data, size_t size, size_t maxBytes) {
    char* raw = catorar_format_hex_dump(data, size, maxBytes);
    if (!raw) return {};
    std::string s(raw);
    catorar_free_string(raw);
    return s;
}

// ============================================================================
// SettingsStore (delegates to Rust settings.rs)
// ============================================================================
AppSettings AppSettings::defaults() {
    QJsonObject req;
    req["op"] = "settings_load";
    req["path"] = "__nonexistent_defaults_trigger__";
    auto resp = callRust(nullptr, req);
    return resp.ok ? settingsFromJson(resp.data.toObject()) : AppSettings{};
}

bool SettingsStore::isPortableMode() {
    QJsonObject req;
    req["op"] = "settings_is_portable";
    auto resp = callRust(nullptr, req);
    return resp.ok && resp.data.toBool();
}

std::filesystem::path SettingsStore::defaultSettingsPath() {
    QJsonObject req;
    req["op"] = "settings_default_path";
    auto resp = callRust(nullptr, req);
    return resp.ok ? utf8ToPath(fromQ(resp.data.toString())) : std::filesystem::path("settings.ini");
}

AppSettings SettingsStore::load(const std::filesystem::path& path) {
    QJsonObject req;
    req["op"] = "settings_load";
    req["path"] = toQ(pathToUtf8(path));
    auto resp = callRust(nullptr, req);
    return resp.ok ? settingsFromJson(resp.data.toObject()) : AppSettings::defaults();
}

Error SettingsStore::save(const AppSettings& settings, const std::filesystem::path& path) {
    QJsonObject req;
    req["op"] = "settings_save";
    req["settings"] = settingsToJson(settings);
    req["path"] = toQ(pathToUtf8(path));
    auto resp = callRust(nullptr, req);
    return resp.ok ? Error::success() : resp.error;
}

Result<std::string> SettingsStore::protectSecretDpapi(const std::string& plaintext) {
    QJsonObject req;
    req["op"] = "dpapi_protect";
    req["plaintext"] = toQ(plaintext);
    auto resp = callRust(nullptr, req);
    if (!resp.ok) return Result<std::string>::failure(resp.error.code, resp.error.message, resp.error.detail);
    return Result<std::string>::success(fromQ(resp.data.toString()));
}

Result<std::string> SettingsStore::unprotectSecretDpapi(const std::string& base64Cipher) {
    QJsonObject req;
    req["op"] = "dpapi_unprotect";
    req["cipher"] = toQ(base64Cipher);
    auto resp = callRust(nullptr, req);
    if (!resp.ok) return Result<std::string>::failure(resp.error.code, resp.error.message, resp.error.detail);
    return Result<std::string>::success(fromQ(resp.data.toString()));
}

std::string SettingsStore::generateSecurePassword(size_t length, bool includeSymbols) {
    QJsonObject req;
    req["op"] = "generate_password";
    req["length"] = static_cast<qint64>(length);
    req["include_symbols"] = includeSymbols;
    auto resp = callRust(nullptr, req);
    return resp.ok ? fromQ(resp.data.toString()) : std::string();
}

std::pair<int, std::string> SettingsStore::evaluatePasswordStrength(const std::string& password) {
    QJsonObject req;
    req["op"] = "evaluate_password";
    req["password"] = toQ(password);
    auto resp = callRust(nullptr, req);
    if (!resp.ok) return {0, "None"};
    const auto o = resp.data.toObject();
    return {o["score"].toInt(), fromQ(o["label"].toString())};
}

// ============================================================================
// ArchiveEngine (delegates 100% to Rust engine.rs)
// ============================================================================
ArchiveEngine::ArchiveEngine() : rustEngine_(catorar_engine_new()) {}
ArchiveEngine::~ArchiveEngine() {
    if (rustEngine_) catorar_engine_free(static_cast<CatoRarRustEngine*>(rustEngine_));
}

bool ArchiveEngine::isSevenZipAvailable() const {
    QJsonObject req;
    req["op"] = "is_seven_zip_available";
    auto resp = callRust(static_cast<const CatoRarRustEngine*>(rustEngine_), req);
    return resp.ok && resp.data.toBool();
}

std::vector<BackendStatus> ArchiveEngine::backendStatuses() const {
    QJsonObject req;
    req["op"] = "backend_statuses";
    auto resp = callRust(static_cast<const CatoRarRustEngine*>(rustEngine_), req);
    std::vector<BackendStatus> out;
    if (resp.ok) {
        for (const auto& v : resp.data.toArray()) {
            const auto o = v.toObject();
            out.push_back({fromQ(o["name"].toString()), fromQ(o["version"].toString()),
                           o["available"].toBool(), fromQ(o["detail"].toString())});
        }
    }
    return out;
}

const std::vector<FormatCapability>& ArchiveEngine::formatCapabilities() const {
    return FormatCapabilities::all(isSevenZipAvailable());
}

Result<std::pair<ArchiveInfo, std::vector<ArchiveEntry>>> ArchiveEngine::openAndList(
    const std::filesystem::path& archivePath,
    const std::string& password,
    PasswordCallback passwordCb,
    OperationControl* control) const {
    QJsonObject req;
    req["op"] = "open_and_list";
    req["path"] = toQ(pathToUtf8(archivePath));
    req["password"] = toQ(password);
    auto resp = callRust(static_cast<const CatoRarRustEngine*>(rustEngine_), req, control, nullptr, std::move(passwordCb));
    if (!resp.ok) return Result<std::pair<ArchiveInfo, std::vector<ArchiveEntry>>>::failure(resp.error.code, resp.error.message, resp.error.detail);
    const auto o = resp.data.toObject();
    ArchiveInfo info = infoFromJson(o["info"].toObject());
    std::vector<ArchiveEntry> entries;
    for (const auto& v : o["entries"].toArray()) entries.push_back(entryFromJson(v.toObject()));
    return Result<std::pair<ArchiveInfo, std::vector<ArchiveEntry>>>::success({std::move(info), std::move(entries)});
}

Error ArchiveEngine::extract(const std::filesystem::path& archivePath,
                             const ExtractOptions& options,
                             ProgressCallback progressCb,
                             PasswordCallback passwordCb,
                             OverwriteCallback overwriteCb,
                             OperationControl* control) const {
    QJsonObject req;
    req["op"] = "extract";
    req["path"] = toQ(pathToUtf8(archivePath));
    req["options"] = extractOptsToJson(options);
    auto resp = callRust(static_cast<const CatoRarRustEngine*>(rustEngine_), req, control,
                         std::move(progressCb), std::move(passwordCb), std::move(overwriteCb));
    return resp.ok ? Error::success() : resp.error;
}

Result<std::vector<uint8_t>> ArchiveEngine::extractEntryToMemory(const std::filesystem::path& archivePath,
                                                                 const std::string& internalPath,
                                                                 uint64_t maxBytes,
                                                                 const std::string& password,
                                                                 PasswordCallback passwordCb,
                                                                 OperationControl* control) const {
    QJsonObject req;
    req["op"] = "extract_entry_to_memory";
    req["path"] = toQ(pathToUtf8(archivePath));
    req["internal_path"] = toQ(internalPath);
    req["max_bytes"] = static_cast<qint64>(maxBytes);
    req["password"] = toQ(password);
    auto resp = callRust(static_cast<const CatoRarRustEngine*>(rustEngine_), req, control, nullptr, std::move(passwordCb));
    if (!resp.ok) return Result<std::vector<uint8_t>>::failure(resp.error.code, resp.error.message, resp.error.detail);
    const QByteArray decoded = QByteArray::fromBase64(resp.data.toString().toUtf8());
    return Result<std::vector<uint8_t>>::success(std::vector<uint8_t>(decoded.begin(), decoded.end()));
}

Error ArchiveEngine::create(const std::vector<std::filesystem::path>& inputs,
                            const CreateOptions& options,
                            ProgressCallback progressCb,
                            OperationControl* control) const {
    QJsonObject req;
    req["op"] = "create";
    QJsonArray arr;
    for (const auto& p : inputs) arr.append(toQ(pathToUtf8(p)));
    req["inputs"] = arr;
    req["options"] = createOptsToJson(options);
    auto resp = callRust(static_cast<const CatoRarRustEngine*>(rustEngine_), req, control, std::move(progressCb));
    return resp.ok ? Error::success() : resp.error;
}

Result<TestReport> ArchiveEngine::test(const std::filesystem::path& archivePath,
                                       const std::string& password,
                                       PasswordCallback passwordCb,
                                       ProgressCallback progressCb,
                                       OperationControl* control) const {
    QJsonObject req;
    req["op"] = "test";
    req["path"] = toQ(pathToUtf8(archivePath));
    req["password"] = toQ(password);
    auto resp = callRust(static_cast<const CatoRarRustEngine*>(rustEngine_), req, control, std::move(progressCb), std::move(passwordCb));
    if (!resp.ok) return Result<TestReport>::failure(resp.error.code, resp.error.message, resp.error.detail);
    const auto o = resp.data.toObject();
    TestReport r;
    r.passed = o["passed"].toBool();
    r.entriesTested = static_cast<uint64_t>(o["entries_tested"].toDouble());
    r.entriesFailed = static_cast<uint64_t>(o["entries_failed"].toDouble());
    r.bytesVerified = static_cast<uint64_t>(o["bytes_verified"].toDouble());
    r.backendName = fromQ(o["backend_name"].toString());
    for (const auto& e : o["errors"].toArray()) r.errors.push_back(fromQ(e.toString()));
    return Result<TestReport>::success(std::move(r));
}

Error ArchiveEngine::addFilesToArchive(const std::filesystem::path& archivePath,
                                       const std::vector<std::filesystem::path>& filesToAdd,
                                       const std::string& targetSubfolder,
                                       const std::string& password,
                                       ProgressCallback progressCb,
                                       OperationControl* control) const {
    QJsonObject req;
    req["op"] = "add_files";
    req["archive_path"] = toQ(pathToUtf8(archivePath));
    QJsonArray arr;
    for (const auto& p : filesToAdd) arr.append(toQ(pathToUtf8(p)));
    req["files_to_add"] = arr;
    req["target_subfolder"] = toQ(targetSubfolder);
    req["password"] = toQ(password);
    auto resp = callRust(static_cast<const CatoRarRustEngine*>(rustEngine_), req, control, std::move(progressCb));
    return resp.ok ? Error::success() : resp.error;
}

Error ArchiveEngine::deleteEntriesFromArchive(const std::filesystem::path& archivePath,
                                              const std::vector<std::string>& pathsToDelete,
                                              const std::string& password,
                                              ProgressCallback progressCb,
                                              OperationControl* control) const {
    QJsonObject req;
    req["op"] = "delete_entries";
    req["archive_path"] = toQ(pathToUtf8(archivePath));
    QJsonArray arr;
    for (const auto& p : pathsToDelete) arr.append(toQ(p));
    req["paths_to_delete"] = arr;
    req["password"] = toQ(password);
    auto resp = callRust(static_cast<const CatoRarRustEngine*>(rustEngine_), req, control, std::move(progressCb));
    return resp.ok ? Error::success() : resp.error;
}

Error ArchiveEngine::renameEntryInArchive(const std::filesystem::path& archivePath,
                                          const std::string& oldInternalPath,
                                          const std::string& newInternalPath,
                                          const std::string& password,
                                          ProgressCallback progressCb,
                                          OperationControl* control) const {
    QJsonObject req;
    req["op"] = "rename_entry";
    req["archive_path"] = toQ(pathToUtf8(archivePath));
    req["old_path"] = toQ(oldInternalPath);
    req["new_path"] = toQ(newInternalPath);
    req["password"] = toQ(password);
    auto resp = callRust(static_cast<const CatoRarRustEngine*>(rustEngine_), req, control, std::move(progressCb));
    return resp.ok ? Error::success() : resp.error;
}

Error ArchiveEngine::convertArchive(const std::filesystem::path& sourceArchive,
                                    const CreateOptions& targetOptions,
                                    const std::string& sourcePassword,
                                    ProgressCallback progressCb,
                                    PasswordCallback passwordCb,
                                    OperationControl* control) const {
    QJsonObject req;
    req["op"] = "convert_archive";
    req["source_archive"] = toQ(pathToUtf8(sourceArchive));
    req["target_options"] = createOptsToJson(targetOptions);
    req["source_password"] = toQ(sourcePassword);
    auto resp = callRust(static_cast<const CatoRarRustEngine*>(rustEngine_), req, control,
                         std::move(progressCb), std::move(passwordCb));
    return resp.ok ? Error::success() : resp.error;
}

std::vector<ArchiveEntry> ArchiveEngine::searchEntries(const std::vector<ArchiveEntry>& entries,
                                                       const std::string& query,
                                                       bool caseSensitive) {
    QJsonObject req;
    req["op"] = "search_entries";
    QJsonArray arr;
    for (const auto& e : entries) arr.append(entryToJson(e));
    req["entries"] = arr;
    req["query"] = toQ(query);
    req["case_sensitive"] = caseSensitive;
    auto resp = callRust(nullptr, req);
    std::vector<ArchiveEntry> out;
    if (resp.ok) {
        for (const auto& v : resp.data.toArray()) out.push_back(entryFromJson(v.toObject()));
    }
    return out;
}

std::vector<DuplicateGroup> ArchiveEngine::findDuplicates(const std::vector<ArchiveEntry>& entries) {
    QJsonObject req;
    req["op"] = "find_duplicates";
    QJsonArray arr;
    for (const auto& e : entries) arr.append(entryToJson(e));
    req["entries"] = arr;
    auto resp = callRust(nullptr, req);
    std::vector<DuplicateGroup> out;
    if (resp.ok) {
        for (const auto& v : resp.data.toArray()) {
            const auto o = v.toObject();
            DuplicateGroup g;
            g.fileSize = static_cast<uint64_t>(o["file_size"].toDouble());
            g.crc32 = static_cast<uint32_t>(o["crc32"].toDouble());
            for (const auto& ev : o["entries"].toArray()) g.entries.push_back(entryFromJson(ev.toObject()));
            out.push_back(std::move(g));
        }
    }
    return out;
}

Result<std::vector<BenchmarkResult>> ArchiveEngine::runBenchmark(uint32_t threads,
                                                                 uint64_t dataSizeBytes,
                                                                 ProgressCallback progressCb,
                                                                 OperationControl* control) {
    QJsonObject req;
    req["op"] = "benchmark";
    req["threads"] = static_cast<qint64>(threads);
    req["data_size_bytes"] = static_cast<qint64>(dataSizeBytes);
    auto resp = callRust(nullptr, req, control, std::move(progressCb));
    if (!resp.ok) return Result<std::vector<BenchmarkResult>>::failure(resp.error.code, resp.error.message, resp.error.detail);
    std::vector<BenchmarkResult> out;
    for (const auto& v : resp.data.toArray()) {
        const auto o = v.toObject();
        BenchmarkResult b;
        b.methodName = fromQ(o["method_name"].toString());
        b.threadsUsed = static_cast<uint32_t>(o["threads_used"].toDouble());
        b.dataSizeBytes = static_cast<uint64_t>(o["data_size_bytes"].toDouble());
        b.compressMBPerSec = o["compress_mb_per_sec"].toDouble();
        b.decompressMBPerSec = o["decompress_mb_per_sec"].toDouble();
        b.compressionRatioPercent = o["compression_ratio_percent"].toDouble();
        b.compressSeconds = o["compress_seconds"].toDouble();
        b.decompressSeconds = o["decompress_seconds"].toDouble();
        out.push_back(std::move(b));
    }
    return Result<std::vector<BenchmarkResult>>::success(std::move(out));
}

// ============================================================================
// Logger -> 100% Rust (`catorar_engine::logger`)
// ============================================================================

Logger& Logger::instance() {
    static Logger inst;
    return inst;
}

void Logger::setEnabled(bool enabled) {
    catorar_logger_set_enabled(enabled ? 1 : 0);
}

void Logger::setMinLevel(LogLevel level) {
    catorar_logger_set_min_level(static_cast<int>(level));
}

void Logger::setLogFile(const std::filesystem::path& path) {
    const std::string utf8 = pathToUtf8(path);
    catorar_logger_set_file(utf8.c_str());
}

void Logger::log(LogLevel level, const std::string& category, const std::string& message) {
    catorar_logger_log(static_cast<int>(level), category.c_str(), message.c_str());
}

// ============================================================================
// WindowsPlatform & PowerExecutionGuard -> 100% Rust (`catorar_engine::platform`)
// ============================================================================

void WindowsPlatform::applyWindowBackdrop(void* hwnd, bool darkMode, bool enableMica) {
    catorar_platform_apply_window_backdrop(reinterpret_cast<uintptr_t>(hwnd), darkMode ? 1 : 0, enableMica ? 1 : 0);
}

bool WindowsPlatform::isSystemDarkTheme() {
    return catorar_platform_is_system_dark_theme() != 0;
}

bool WindowsPlatform::allowsClientAnimations() {
    return catorar_platform_allows_client_animations() != 0;
}

bool WindowsPlatform::isWindows11OrGreater() {
    return catorar_platform_is_windows11() != 0;
}

std::string WindowsPlatform::osVersionSummary() {
    QJsonObject req;
    req["op"] = "platform_os_summary";
    auto resp = callRust(nullptr, req);
    return resp.ok ? fromQ(resp.data.toString()) : "Windows x64";
}

std::string WindowsPlatform::systemAccentColorHex() {
    QJsonObject req;
    req["op"] = "platform_accent_hex";
    auto resp = callRust(nullptr, req);
    return resp.ok ? fromQ(resp.data.toString()) : "#7C5CFC";
}

bool WindowsPlatform::openWithDefaultApp(const std::filesystem::path& path) {
    QJsonObject req;
    req["op"] = "platform_open_default_app";
    req["path"] = toQ(pathToUtf8(path));
    auto resp = callRust(nullptr, req);
    return resp.ok && resp.data.toBool();
}

bool WindowsPlatform::revealInExplorer(const std::filesystem::path& path) {
    QJsonObject req;
    req["op"] = "platform_reveal_in_explorer";
    req["path"] = toQ(pathToUtf8(path));
    auto resp = callRust(nullptr, req);
    return resp.ok && resp.data.toBool();
}

Error WindowsPlatform::applyExplorerContextMenu(const ExplorerMenuToggles& toggles, const std::filesystem::path& guiExePath) {
    QJsonObject cm;
    cm["enabled"] = toggles.enabled;
    cm["open_with_catorar"] = toggles.openWithCatoRAR;
    cm["add_to_archive"] = toggles.addToArchive;
    cm["add_to_zip"] = toggles.addToZip;
    cm["add_to_7z"] = toggles.addTo7z;
    cm["compress_and_email"] = toggles.compressAndEmail;
    cm["extract_files"] = toggles.extractFiles;
    cm["extract_here"] = toggles.extractHere;
    cm["extract_to_folder"] = toggles.extractToFolder;
    cm["test_archive"] = toggles.testArchive;
    cm["calculate_checksum"] = toggles.calculateChecksum;

    QJsonObject req;
    req["op"] = "platform_apply_context_menu";
    req["toggles"] = cm;
    req["gui_exe_path"] = toQ(pathToUtf8(guiExePath));
    auto resp = callRust(nullptr, req);
    return resp.ok ? Error::success() : resp.error;
}

Error WindowsPlatform::removeExplorerContextMenu() {
    QJsonObject req;
    req["op"] = "platform_remove_context_menu";
    auto resp = callRust(nullptr, req);
    return resp.ok ? Error::success() : resp.error;
}

Error WindowsPlatform::registerUserFileAssociations(const std::vector<std::string>& extensions, const std::filesystem::path& guiExePath) {
    QJsonArray arr;
    for (const auto& e : extensions) arr.append(toQ(e));
    QJsonObject req;
    req["op"] = "platform_register_associations";
    req["extensions"] = arr;
    req["gui_exe_path"] = toQ(pathToUtf8(guiExePath));
    auto resp = callRust(nullptr, req);
    return resp.ok ? Error::success() : resp.error;
}

Error WindowsPlatform::unregisterUserFileAssociations() {
    QJsonObject req;
    req["op"] = "platform_unregister_associations";
    auto resp = callRust(nullptr, req);
    return resp.ok ? Error::success() : resp.error;
}

PowerExecutionGuard::PowerExecutionGuard() {
    catorar_platform_set_power_execution_active(1);
}

PowerExecutionGuard::~PowerExecutionGuard() {
    catorar_platform_set_power_execution_active(0);
}

} // namespace catorar
