#include "archive/backends/LibArchiveBackend.h"

#include "core/FormatCapabilities.h"
#include "core/FormatDetector.h"
#include "core/Hasher.h"
#include "security/ExtractionGuard.h"

#include <archive.h>
#include <archive_entry.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <memory>
#include <set>
#include <thread>
#include <unordered_set>

namespace catorar {

namespace {

struct ArchiveReadDeleter {
    void operator()(archive* a) const {
        if (a) archive_read_free(a);
    }
};
struct ArchiveWriteDeleter {
    void operator()(archive* a) const {
        if (a) archive_write_free(a);
    }
};
struct ArchiveEntryDeleter {
    void operator()(archive_entry* e) const {
        if (e) archive_entry_free(e);
    }
};

using UniqueArchiveRead = std::unique_ptr<archive, ArchiveReadDeleter>;
using UniqueArchiveWrite = std::unique_ptr<archive, ArchiveWriteDeleter>;
using UniqueArchiveEntry = std::unique_ptr<archive_entry, ArchiveEntryDeleter>;

bool isSingleFileRawFormat(ArchiveFormat fmt) {
    return fmt == ArchiveFormat::Gzip || fmt == ArchiveFormat::Bzip2 ||
           fmt == ArchiveFormat::Xz || fmt == ArchiveFormat::Zstd ||
           fmt == ArchiveFormat::Lz4;
}

std::string wideToUtf8(const wchar_t* ws) {
    if (!ws || !*ws) return {};
#ifdef _WIN32
    int len = ::WideCharToMultiByte(CP_UTF8, 0, ws, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, ws, -1, out.data(), len, nullptr, nullptr);
    return out;
#else
    return {};
#endif
}

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
#ifdef _WIN32
    int len = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    return out;
#else
    return {};
#endif
}

std::string pathToUtf8(const std::filesystem::path& p) {
    auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::string normalizeEntryPath(const std::string& raw, const std::filesystem::path& archivePath, bool isRaw) {
    std::string s = raw;
    std::replace(s.begin(), s.end(), '\\', '/');
    while (!s.empty() && s.back() == '/') s.pop_back();
    if (isRaw && (s.empty() || s == "data")) {
        auto stem = archivePath.stem();
        s = pathToUtf8(stem);
        if (s.empty()) s = "data";
    }
    return s;
}

std::string entryBasename(const std::string& normPath) {
    auto pos = normPath.find_last_of('/');
    return (pos == std::string::npos) ? normPath : normPath.substr(pos + 1);
}

std::string readEntryUtf8Path(archive_entry* entry) {
    if (const wchar_t* wp = archive_entry_pathname_w(entry)) {
        auto s = wideToUtf8(wp);
        if (!s.empty()) return s;
    }
    if (const char* u8 = archive_entry_pathname_utf8(entry)) {
        if (*u8) return std::string(u8);
    }
    if (const char* p = archive_entry_pathname(entry)) {
        return std::string(p);
    }
    return {};
}

UniqueArchiveRead openReader(const std::filesystem::path& archivePath,
                             ArchiveFormat fmt,
                             const std::string& password,
                             std::string& errOut) {
    UniqueArchiveRead a(archive_read_new());
    if (!a) {
        errOut = "Failed to allocate libarchive reader";
        return nullptr;
    }
    archive_read_support_filter_all(a.get());
    archive_read_support_format_all(a.get());
    if (isSingleFileRawFormat(fmt)) {
        archive_read_support_format_raw(a.get());
    }
    if (!password.empty()) {
        archive_read_add_passphrase(a.get(), password.c_str());
    }

    const int rc = archive_read_open_filename_w(a.get(), archivePath.c_str(), 65536);
    if (rc != ARCHIVE_OK) {
        const char* msg = archive_error_string(a.get());
        errOut = msg ? msg : "Failed to open archive file";
        return nullptr;
    }
    return a;
}

bool matchesSelection(const std::string& normPath, const std::vector<std::string>& selected) {
    if (selected.empty()) return true;
    for (const auto& sel : selected) {
        std::string s = sel;
        std::replace(s.begin(), s.end(), '\\', '/');
        while (!s.empty() && s.back() == '/') s.pop_back();
        if (normPath == s) return true;
        if (normPath.size() > s.size() &&
            normPath.compare(0, s.size(), s) == 0 &&
            normPath[s.size()] == '/') {
            return true;
        }
    }
    return false;
}

std::filesystem::path makeUniqueRenamedPath(const std::filesystem::path& target) {
    const auto parent = target.parent_path();
    const auto stem = target.stem().wstring();
    const auto ext = target.extension().wstring();
    std::error_code ec;
    for (int i = 1; i < 100000; ++i) {
        std::filesystem::path cand = parent / (stem + L" (" + std::to_wstring(i) + L")" + ext);
        if (!std::filesystem::exists(cand, ec)) return cand;
    }
    return target;
}

void setFileModifiedTime(const std::filesystem::path& filePath, int64_t unixSeconds) {
#ifdef _WIN32
    if (unixSeconds <= 0) return;
    HANDLE h = ::CreateFileW(filePath.c_str(), FILE_WRITE_ATTRIBUTES,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    // Windows FILETIME epoch: 1601-01-01; Unix epoch offset: 11644473600 seconds
    const uint64_t ftVal = (static_cast<uint64_t>(unixSeconds) + 11644473600ULL) * 10000000ULL;
    FILETIME ft{};
    ft.dwLowDateTime = static_cast<DWORD>(ftVal & 0xFFFFFFFFULL);
    ft.dwHighDateTime = static_cast<DWORD>(ftVal >> 32);
    ::SetFileTime(h, nullptr, nullptr, &ft);
    ::CloseHandle(h);
#else
    (void)filePath;
    (void)unixSeconds;
#endif
}

struct InputFileItem {
    std::filesystem::path diskPath;
    std::string archivePath;
    bool isDirectory = false;
    uint64_t size = 0;
};

void collectInputFiles(const std::vector<std::filesystem::path>& inputs,
                       const std::filesystem::path& baseDir,
                       std::vector<InputFileItem>& out) {
    std::error_code ec;
    for (const auto& inp : inputs) {
        if (!std::filesystem::exists(inp, ec)) continue;
        const auto rootBase = !baseDir.empty() ? baseDir : inp.parent_path();

        auto relName = [&](const std::filesystem::path& p) -> std::string {
            std::error_code rec;
            auto rel = std::filesystem::relative(p, rootBase, rec);
            std::string s = rec || rel.empty() ? pathToUtf8(p.filename()) : pathToUtf8(rel);
            std::replace(s.begin(), s.end(), '\\', '/');
            while (!s.empty() && s.front() == '/') s.erase(s.begin());
            return s;
        };

        if (std::filesystem::is_regular_file(inp, ec)) {
            out.push_back({inp, relName(inp), false, std::filesystem::file_size(inp, ec)});
        } else if (std::filesystem::is_directory(inp, ec)) {
            out.push_back({inp, relName(inp), true, 0});
            for (const auto& de : std::filesystem::recursive_directory_iterator(
                     inp, std::filesystem::directory_options::skip_permission_denied, ec)) {
                if (de.is_symlink(ec)) continue; // Never follow symlinks silently
                if (de.is_directory(ec)) {
                    out.push_back({de.path(), relName(de.path()), true, 0});
                } else if (de.is_regular_file(ec)) {
                    out.push_back({de.path(), relName(de.path()), false, de.file_size(ec)});
                }
            }
        }
    }
}

int mapCompressionLevel(CompressionLevel level) {
    switch (level) {
        case CompressionLevel::Store: return 0;
        case CompressionLevel::Fastest: return 1;
        case CompressionLevel::Fast: return 3;
        case CompressionLevel::Normal: return 6;
        case CompressionLevel::Maximum: return 8;
        case CompressionLevel::Ultra: return 9;
    }
    return 6;
}

} // namespace

std::string LibArchiveBackend::version() const {
    const char* v = archive_version_details();
    return v ? std::string(v) : std::string(archive_version_string());
}

bool LibArchiveBackend::supportsRead(ArchiveFormat fmt) const {
    switch (fmt) {
        case ArchiveFormat::Zip:
        case ArchiveFormat::Zipx:
        case ArchiveFormat::SevenZip:
        case ArchiveFormat::Rar:
        case ArchiveFormat::Rar5:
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
        case ArchiveFormat::Iso:
        case ArchiveFormat::Cab:
        case ArchiveFormat::Lzh:
        case ArchiveFormat::Lha:
        case ArchiveFormat::Cpio:
        case ArchiveFormat::Rpm:
        case ArchiveFormat::Deb:
        case ArchiveFormat::Xar:
        case ArchiveFormat::Apk:
        case ArchiveFormat::Jar:
        case ArchiveFormat::War:
        case ArchiveFormat::Ear:
            return true;
        default:
            return false;
    }
}

bool LibArchiveBackend::supportsWrite(ArchiveFormat fmt) const {
    switch (fmt) {
        case ArchiveFormat::Zip:
        case ArchiveFormat::SevenZip:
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
            return true;
        default:
            return false;
    }
}

Result<std::pair<ArchiveInfo, std::vector<ArchiveEntry>>> LibArchiveBackend::list(
    const std::filesystem::path& archivePath,
    ArchiveFormat formatHint,
    const std::string& password,
    PasswordCallback passwordCb,
    OperationControl* control) {
    std::string curPass = password;
    const bool isRaw = isSingleFileRawFormat(formatHint);

    for (int attempt = 0; attempt < 3; ++attempt) {
        std::string openErr;
        auto reader = openReader(archivePath, formatHint, curPass, openErr);
        if (!reader) {
            return Result<std::pair<ArchiveInfo, std::vector<ArchiveEntry>>>::failure(1001, "Failed to open archive", openErr);
        }

        ArchiveInfo info;
        info.filePath = archivePath;
        info.format = formatHint;
        info.formatName = FormatCapabilities::formatDisplayName(formatHint);
        info.backendName = name();
        std::error_code ec;
        info.physicalSize = std::filesystem::file_size(archivePath, ec);
        auto det = FormatDetector::detectFile(archivePath);
        info.isMultiVolume = det.isMultiVolume;
        info.detectedVolumes = det.volumeSiblings;
        info.volumeCount = static_cast<uint32_t>(std::max<size_t>(1, det.volumeSiblings.size()));

        std::vector<ArchiveEntry> entries;
        archive_entry* ae = nullptr;
        uint32_t idx = 0;
        bool needsPassword = false;
        int rc = ARCHIVE_OK;

        while ((rc = archive_read_next_header(reader.get(), &ae)) == ARCHIVE_OK) {
            if (control && !control->waitIfPaused()) {
                return Result<std::pair<ArchiveInfo, std::vector<ArchiveEntry>>>::failure(1002, "Operation cancelled");
            }
            ArchiveEntry e;
            e.index = idx++;
            e.path = normalizeEntryPath(readEntryUtf8Path(ae), archivePath, isRaw);
            e.name = entryBasename(e.path);
            const auto ftype = archive_entry_filetype(ae);
            e.isDirectory = (ftype == AE_IFDIR);
            e.isSymlink = (ftype == AE_IFLNK);
            if (e.isSymlink) {
                if (const char* st = archive_entry_symlink_utf8(ae)) e.symlinkTarget = st;
                else if (const char* st2 = archive_entry_symlink(ae)) e.symlinkTarget = st2;
            }
            e.uncompressedSize = archive_entry_size_is_set(ae) && archive_entry_size(ae) >= 0
                                     ? static_cast<uint64_t>(archive_entry_size(ae))
                                     : 0;
            e.isEncrypted = (archive_entry_is_data_encrypted(ae) > 0 || archive_entry_is_metadata_encrypted(ae) > 0);
            if (e.isEncrypted) info.hasEncryptedEntries = true;
            if (archive_entry_mtime_is_set(ae)) {
                e.modifiedTimeUnix = static_cast<int64_t>(archive_entry_mtime(ae));
            }
            e.attributes = static_cast<uint32_t>(archive_entry_perm(ae));
            if (const char* fn = archive_format_name(reader.get())) {
                if (info.methodSummary.empty()) info.methodSummary = fn;
            }

            if (e.isDirectory) {
                info.directoryCount++;
            } else {
                info.fileCount++;
                info.totalUncompressedSize += e.uncompressedSize;
            }
            entries.push_back(std::move(e));
            archive_read_data_skip(reader.get());
        }

        if (rc != ARCHIVE_EOF) {
            const char* errStr = archive_error_string(reader.get());
            const std::string msg = errStr ? errStr : "Error reading archive headers";
            if ((msg.find("passphrase") != std::string::npos || msg.find("password") != std::string::npos) &&
                passwordCb && attempt < 2) {
                needsPassword = true;
            } else {
                return Result<std::pair<ArchiveInfo, std::vector<ArchiveEntry>>>::failure(1003, "Failed to read archive", msg);
            }
        }

        if (needsPassword) {
            info.hasEncryptedHeaders = true;
            auto nextPass = passwordCb(pathToUtf8(archivePath.filename()), attempt > 0);
            if (!nextPass.has_value()) {
                return Result<std::pair<ArchiveInfo, std::vector<ArchiveEntry>>>::failure(1004, "Password required");
            }
            curPass = *nextPass;
            continue;
        }

        info.totalCompressedSize = info.physicalSize;
        return Result<std::pair<ArchiveInfo, std::vector<ArchiveEntry>>>::success(
            std::make_pair(std::move(info), std::move(entries)));
    }
    return Result<std::pair<ArchiveInfo, std::vector<ArchiveEntry>>>::failure(1004, "Incorrect password");
}

Error LibArchiveBackend::extract(
    const std::filesystem::path& archivePath,
    ArchiveFormat formatHint,
    const ExtractOptions& options,
    ProgressCallback progressCb,
    PasswordCallback passwordCb,
    OverwriteCallback overwriteCb,
    OperationControl* control) {
    std::error_code ec;
    std::filesystem::create_directories(options.destinationDir, ec);
    if (ec) {
        return Error::make(2001, "Failed to create destination directory", ec.message());
    }

    const uint64_t physSize = std::filesystem::file_size(archivePath, ec);
    const bool isRaw = isSingleFileRawFormat(formatHint);

    // Pre-pass for totals (fast header scan)
    uint64_t expectedTotalBytes = 0;
    uint64_t expectedTotalFiles = 0;
    auto listRes = list(archivePath, formatHint, options.password, nullptr, control);
    if (listRes.ok()) {
        for (const auto& e : listRes.value->second) {
            if (!e.isDirectory && matchesSelection(e.path, options.selectedPaths)) {
                expectedTotalFiles++;
                expectedTotalBytes += e.uncompressedSize;
            }
        }
    }

    ExtractionGuard guard(options.destinationDir, options.securityLimits);
    std::string curPass = options.password;
    OverwritePolicy effectivePolicy = options.overwritePolicy;

    for (int passAttempt = 0; passAttempt < 3; ++passAttempt) {
        std::string openErr;
        auto reader = openReader(archivePath, formatHint, curPass, openErr);
        if (!reader) {
            return Error::make(2002, "Failed to open archive for extraction", openErr);
        }

        const auto t0 = std::chrono::steady_clock::now();
        uint64_t totalDone = 0;
        uint64_t filesDone = 0;
        uint64_t entryCount = 0;
        bool retryPassword = false;
        archive_entry* ae = nullptr;
        int rc = ARCHIVE_OK;

        while ((rc = archive_read_next_header(reader.get(), &ae)) == ARCHIVE_OK) {
            if (control && !control->waitIfPaused()) {
                return Error::make(2099, "Extraction cancelled by user");
            }

            const std::string rawPath = readEntryUtf8Path(ae);
            const std::string normPath = normalizeEntryPath(rawPath, archivePath, isRaw);
            if (!matchesSelection(normPath, options.selectedPaths)) {
                archive_read_data_skip(reader.get());
                continue;
            }

            ++entryCount;
            const auto ftype = archive_entry_filetype(ae);
            const bool isDir = (ftype == AE_IFDIR);
            const bool isSymlink = (ftype == AE_IFLNK);

            const auto check = guard.validateEntryPath(
                isRaw ? normPath : rawPath, isSymlink, options.preserveDirectoryStructure);
            if (!check.isSafe()) {
                return Error::make(4030, "Security violation blocked during extraction",
                                   check.reason + " [" + rawPath + "]");
            }

            const auto budgetErr = guard.checkResourceBudget(entryCount, 0, totalDone, physSize);
            if (!budgetErr.ok()) return budgetErr;

            std::filesystem::path outPath = check.resolvedTargetPath;
            if (isDir) {
                if (options.preserveDirectoryStructure) {
                    std::filesystem::create_directories(outPath, ec);
                }
                continue;
            }

            if (outPath.has_parent_path()) {
                std::filesystem::create_directories(outPath.parent_path(), ec);
                if (ec) {
                    return Error::make(2003, "Failed to create output subfolder", ec.message());
                }
            }

            // Overwrite policy enforcement
            const uint64_t incomingSize = archive_entry_size_is_set(ae) && archive_entry_size(ae) >= 0
                                              ? static_cast<uint64_t>(archive_entry_size(ae))
                                              : 0;
            if (std::filesystem::exists(outPath, ec)) {
                if (ExtractionGuard::isReparsePoint(outPath)) {
                    return Error::make(4035, "Refusing to overwrite existing symlink/junction", pathToUtf8(outPath));
                }
                const uint64_t existingSize = std::filesystem::file_size(outPath, ec);
                bool skipFile = false;

                if (effectivePolicy == OverwritePolicy::SkipExisting) {
                    skipFile = true;
                } else if (effectivePolicy == OverwritePolicy::AutoRename) {
                    outPath = makeUniqueRenamedPath(outPath);
                } else if (effectivePolicy == OverwritePolicy::ReplaceOlder) {
                    auto ftime = std::filesystem::last_write_time(outPath, ec);
                    if (!ec && archive_entry_mtime_is_set(ae)) {
                        const auto sctp = std::chrono::clock_cast<std::chrono::system_clock>(ftime);
                        const auto existingSec = std::chrono::duration_cast<std::chrono::seconds>(sctp.time_since_epoch()).count();
                        if (existingSec >= static_cast<int64_t>(archive_entry_mtime(ae))) {
                            skipFile = true;
                        }
                    }
                } else if (effectivePolicy == OverwritePolicy::Ask && overwriteCb) {
                    const auto dec = overwriteCb(outPath, existingSize, incomingSize);
                    if (dec == OverwriteDecision::Cancel) {
                        return Error::make(2099, "Extraction cancelled by user");
                    } else if (dec == OverwriteDecision::Skip) {
                        skipFile = true;
                    } else if (dec == OverwriteDecision::SkipAll) {
                        effectivePolicy = OverwritePolicy::SkipExisting;
                        skipFile = true;
                    } else if (dec == OverwriteDecision::OverwriteAll) {
                        effectivePolicy = OverwritePolicy::OverwriteAll;
                    } else if (dec == OverwriteDecision::AutoRename) {
                        outPath = makeUniqueRenamedPath(outPath);
                    }
                }

                if (skipFile) {
                    archive_read_data_skip(reader.get());
                    filesDone++;
                    continue;
                }
            }

            std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
            if (!out) {
                return Error::make(2004, "Failed to open destination file for writing", pathToUtf8(outPath));
            }

            const void* block = nullptr;
            size_t blockSize = 0;
            la_int64_t offset = 0;
            uint64_t entryDone = 0;
            int drc = ARCHIVE_OK;

            while ((drc = archive_read_data_block(reader.get(), &block, &blockSize, &offset)) == ARCHIVE_OK) {
                if (control && !control->waitIfPaused()) {
                    out.close();
                    std::filesystem::remove(outPath, ec);
                    return Error::make(2099, "Extraction cancelled by user");
                }
                if (blockSize > 0) {
                    entryDone += blockSize;
                    totalDone += blockSize;
                    const auto bErr = guard.checkResourceBudget(entryCount, entryDone, totalDone, physSize);
                    if (!bErr.ok()) {
                        out.close();
                        std::filesystem::remove(outPath, ec);
                        return bErr;
                    }
                    out.write(static_cast<const char*>(block), static_cast<std::streamsize>(blockSize));
                    if (!out) {
                        return Error::make(2005, "Disk write error during extraction", pathToUtf8(outPath));
                    }
                }
                if (progressCb) {
                    ProgressSnapshot snap;
                    snap.currentItem = normPath;
                    snap.currentFileBytesDone = entryDone;
                    snap.currentFileBytesTotal = std::max(incomingSize, entryDone);
                    snap.totalBytesDone = totalDone;
                    snap.totalBytesExpected = std::max(expectedTotalBytes, totalDone);
                    snap.filesProcessed = filesDone;
                    snap.totalFiles = std::max(expectedTotalFiles, filesDone + 1);
                    const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
                    snap.elapsedSeconds = elapsed;
                    snap.averageSpeedBytesPerSec = elapsed > 0.001 ? static_cast<double>(totalDone) / elapsed : 0.0;
                    snap.currentSpeedBytesPerSec = snap.averageSpeedBytesPerSec;
                    if (snap.averageSpeedBytesPerSec > 1.0 && snap.totalBytesExpected > totalDone) {
                        snap.estimatedRemainingSeconds = static_cast<double>(snap.totalBytesExpected - totalDone) / snap.averageSpeedBytesPerSec;
                    }
                    snap.statusText = "Extracting " + normPath;
                    snap.supportsPause = true;
                    progressCb(snap);
                }
            }
            out.close();

            if (drc != ARCHIVE_EOF) {
                std::filesystem::remove(outPath, ec);
                const char* es = archive_error_string(reader.get());
                const std::string msg = es ? es : "Corrupted stream or wrong password";
                if ((msg.find("passphrase") != std::string::npos || msg.find("password") != std::string::npos ||
                     msg.find("Incorrect") != std::string::npos || msg.find("decrypt") != std::string::npos) &&
                    passwordCb && passAttempt < 2) {
                    retryPassword = true;
                    break;
                }
                return Error::make(2006, "Decompression error", msg);
            }

            if (options.preserveTimestamps && archive_entry_mtime_is_set(ae)) {
                setFileModifiedTime(outPath, static_cast<int64_t>(archive_entry_mtime(ae)));
            }
            if (options.securityLimits.preserveMarkOfTheWeb) {
                ExtractionGuard::propagateMarkOfTheWeb(archivePath, outPath);
            }
            filesDone++;
        }

        if (retryPassword) {
            auto nextPass = passwordCb(pathToUtf8(archivePath.filename()), passAttempt > 0);
            if (!nextPass.has_value()) return Error::make(2007, "Password required");
            curPass = *nextPass;
            continue;
        }

        if (rc != ARCHIVE_EOF) {
            const char* es = archive_error_string(reader.get());
            return Error::make(2008, "Archive read terminated unexpectedly", es ? es : "");
        }

        if (progressCb) {
            ProgressSnapshot doneSnap;
            doneSnap.totalBytesDone = totalDone;
            doneSnap.totalBytesExpected = std::max(expectedTotalBytes, totalDone);
            doneSnap.filesProcessed = filesDone;
            doneSnap.totalFiles = std::max(expectedTotalFiles, filesDone);
            doneSnap.elapsedSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            doneSnap.statusText = "Extraction complete";
            doneSnap.supportsPause = true;
            progressCb(doneSnap);
        }
        return Error::success();
    }

    return Error::make(2007, "Incorrect password");
}

Result<std::vector<uint8_t>> LibArchiveBackend::extractEntryToMemory(
    const std::filesystem::path& archivePath,
    ArchiveFormat formatHint,
    const std::string& internalPath,
    uint64_t maxBytes,
    const std::string& password,
    PasswordCallback passwordCb,
    OperationControl* control) {
    const bool isRaw = isSingleFileRawFormat(formatHint);
    std::string target = internalPath;
    std::replace(target.begin(), target.end(), '\\', '/');
    while (!target.empty() && target.back() == '/') target.pop_back();

    std::string curPass = password;
    for (int attempt = 0; attempt < 2; ++attempt) {
        std::string openErr;
        auto reader = openReader(archivePath, formatHint, curPass, openErr);
        if (!reader) {
            return Result<std::vector<uint8_t>>::failure(2101, "Failed to open archive", openErr);
        }
        archive_entry* ae = nullptr;
        int rc = ARCHIVE_OK;
        while ((rc = archive_read_next_header(reader.get(), &ae)) == ARCHIVE_OK) {
            if (control && !control->waitIfPaused()) {
                return Result<std::vector<uint8_t>>::failure(2199, "Preview cancelled");
            }
            const std::string norm = normalizeEntryPath(readEntryUtf8Path(ae), archivePath, isRaw);
            if (norm != target) {
                archive_read_data_skip(reader.get());
                continue;
            }
            std::vector<uint8_t> data;
            const void* block = nullptr;
            size_t blockSize = 0;
            la_int64_t offset = 0;
            int drc = ARCHIVE_OK;
            while ((drc = archive_read_data_block(reader.get(), &block, &blockSize, &offset)) == ARCHIVE_OK) {
                const size_t remaining = (data.size() < maxBytes) ? static_cast<size_t>(maxBytes - data.size()) : 0;
                if (remaining == 0) break;
                const size_t take = std::min(blockSize, remaining);
                const auto* bytes = static_cast<const uint8_t*>(block);
                data.insert(data.end(), bytes, bytes + take);
                if (data.size() >= maxBytes) break;
            }
            if (drc != ARCHIVE_OK && drc != ARCHIVE_EOF) {
                const char* es = archive_error_string(reader.get());
                if (passwordCb && attempt == 0) {
                    auto np = passwordCb(pathToUtf8(archivePath.filename()), false);
                    if (np.has_value()) {
                        curPass = *np;
                        break;
                    }
                }
                return Result<std::vector<uint8_t>>::failure(2102, "Failed to read entry for preview", es ? es : "");
            }
            return Result<std::vector<uint8_t>>::success(std::move(data));
        }
        if (rc == ARCHIVE_EOF) {
            return Result<std::vector<uint8_t>>::failure(2103, "Entry not found in archive", internalPath);
        }
    }
    return Result<std::vector<uint8_t>>::failure(2104, "Failed to preview entry");
}

Error LibArchiveBackend::create(
    const std::vector<std::filesystem::path>& inputs,
    const CreateOptions& options,
    ProgressCallback progressCb,
    OperationControl* control) {
    if (options.format == ArchiveFormat::Rar || options.format == ArchiveFormat::Rar5) {
        return Error::make(3000, "RAR/RAR5 creation is disabled (proprietary compression algorithm)");
    }

    std::vector<InputFileItem> items;
    collectInputFiles(inputs, options.baseDirectory, items);

    const bool isRaw = isSingleFileRawFormat(options.format);
    if (isRaw) {
        size_t fileCount = 0;
        for (const auto& it : items) {
            if (!it.isDirectory) fileCount++;
        }
        if (fileCount != 1) {
            return Error::make(3001, "Single-file compression formats (GZ/BZ2/XZ/ZST/LZ4) require exactly one input file");
        }
    }

    std::error_code ec;
    if (options.outputPath.has_parent_path()) {
        std::filesystem::create_directories(options.outputPath.parent_path(), ec);
    }

    UniqueArchiveWrite writer(archive_write_new());
    if (!writer) return Error::make(3002, "Failed to allocate libarchive writer");

    const int lvl = mapCompressionLevel(options.level);
    const std::string lvlStr = std::to_string(lvl);
    const uint32_t threads = options.threadCount > 0 ? options.threadCount : std::max(1u, std::thread::hardware_concurrency());

    auto configureFormat = [&]() -> int {
        switch (options.format) {
            case ArchiveFormat::Zip:
                if (archive_write_set_format_zip(writer.get()) != ARCHIVE_OK) return ARCHIVE_FATAL;
                archive_write_set_format_option(writer.get(), "zip", "hdrcharset", "UTF-8");
                if (options.level == CompressionLevel::Store || options.method == CompressionMethod::Copy) {
                    archive_write_set_format_option(writer.get(), "zip", "compression", "store");
                } else {
                    archive_write_set_format_option(writer.get(), "zip", "compression", "deflate");
                    archive_write_set_format_option(writer.get(), "zip", "compression-level", lvlStr.c_str());
                }
                if (!options.password.empty() && options.encryption != EncryptionMethod::None) {
                    archive_write_set_passphrase(writer.get(), options.password.c_str());
                    if (options.encryption == EncryptionMethod::Aes256) {
                        archive_write_set_format_option(writer.get(), "zip", "encryption", "aes256");
                    } else {
                        archive_write_set_format_option(writer.get(), "zip", "encryption", "zipcrypt");
                    }
                }
                return ARCHIVE_OK;
            case ArchiveFormat::SevenZip:
                if (archive_write_set_format_7zip(writer.get()) != ARCHIVE_OK) return ARCHIVE_FATAL;
                if (options.level == CompressionLevel::Store || options.method == CompressionMethod::Copy) {
                    archive_write_set_format_option(writer.get(), "7zip", "compression", "store");
                } else if (options.method == CompressionMethod::Bzip2) {
                    archive_write_set_format_option(writer.get(), "7zip", "compression", "bzip2");
                } else if (options.method == CompressionMethod::Deflate) {
                    archive_write_set_format_option(writer.get(), "7zip", "compression", "deflate");
                } else if (options.method == CompressionMethod::Lzma) {
                    archive_write_set_format_option(writer.get(), "7zip", "compression", "lzma1");
                } else {
                    archive_write_set_format_option(writer.get(), "7zip", "compression", "lzma2");
                }
                archive_write_set_format_option(writer.get(), "7zip", "compression-level", lvlStr.c_str());
                return ARCHIVE_OK;
            case ArchiveFormat::Tar:
                return archive_write_set_format_pax_restricted(writer.get());
            case ArchiveFormat::TarGz:
                archive_write_set_format_pax_restricted(writer.get());
                archive_write_add_filter_gzip(writer.get());
                archive_write_set_filter_option(writer.get(), "gzip", "compression-level", lvlStr.c_str());
                return ARCHIVE_OK;
            case ArchiveFormat::TarBz2:
                archive_write_set_format_pax_restricted(writer.get());
                archive_write_add_filter_bzip2(writer.get());
                archive_write_set_filter_option(writer.get(), "bzip2", "compression-level", lvlStr.c_str());
                return ARCHIVE_OK;
            case ArchiveFormat::TarXz:
                archive_write_set_format_pax_restricted(writer.get());
                archive_write_add_filter_xz(writer.get());
                archive_write_set_filter_option(writer.get(), "xz", "compression-level", lvlStr.c_str());
                archive_write_set_filter_option(writer.get(), "xz", "threads", std::to_string(threads).c_str());
                return ARCHIVE_OK;
            case ArchiveFormat::TarZst:
                archive_write_set_format_pax_restricted(writer.get());
                archive_write_add_filter_zstd(writer.get());
                archive_write_set_filter_option(writer.get(), "zstd", "compression-level", std::to_string(std::max(1, lvl * 2)).c_str());
                archive_write_set_filter_option(writer.get(), "zstd", "threads", std::to_string(threads).c_str());
                return ARCHIVE_OK;
            case ArchiveFormat::Gzip:
                archive_write_set_format_raw(writer.get());
                archive_write_add_filter_gzip(writer.get());
                archive_write_set_filter_option(writer.get(), "gzip", "compression-level", lvlStr.c_str());
                return ARCHIVE_OK;
            case ArchiveFormat::Bzip2:
                archive_write_set_format_raw(writer.get());
                archive_write_add_filter_bzip2(writer.get());
                archive_write_set_filter_option(writer.get(), "bzip2", "compression-level", lvlStr.c_str());
                return ARCHIVE_OK;
            case ArchiveFormat::Xz:
                archive_write_set_format_raw(writer.get());
                archive_write_add_filter_xz(writer.get());
                archive_write_set_filter_option(writer.get(), "xz", "compression-level", lvlStr.c_str());
                archive_write_set_filter_option(writer.get(), "xz", "threads", std::to_string(threads).c_str());
                return ARCHIVE_OK;
            case ArchiveFormat::Zstd:
                archive_write_set_format_raw(writer.get());
                archive_write_add_filter_zstd(writer.get());
                archive_write_set_filter_option(writer.get(), "zstd", "compression-level", std::to_string(std::max(1, lvl * 2)).c_str());
                archive_write_set_filter_option(writer.get(), "zstd", "threads", std::to_string(threads).c_str());
                return ARCHIVE_OK;
            case ArchiveFormat::Lz4:
                archive_write_set_format_raw(writer.get());
                archive_write_add_filter_lz4(writer.get());
                archive_write_set_filter_option(writer.get(), "lz4", "compression-level", lvlStr.c_str());
                return ARCHIVE_OK;
            default:
                return ARCHIVE_FATAL;
        }
    };

    if (configureFormat() != ARCHIVE_OK) {
        const char* es = archive_error_string(writer.get());
        return Error::make(3003, "Unsupported or misconfigured archive format", es ? es : "");
    }

    if (archive_write_open_filename_w(writer.get(), options.outputPath.c_str()) != ARCHIVE_OK) {
        const char* es = archive_error_string(writer.get());
        return Error::make(3004, "Failed to create output archive file", es ? es : "");
    }

    uint64_t totalBytes = 0;
    uint64_t totalFiles = 0;
    for (const auto& it : items) {
        if (!it.isDirectory) {
            totalFiles++;
            totalBytes += it.size;
        }
    }

    const auto t0 = std::chrono::steady_clock::now();
    uint64_t doneBytes = 0;
    uint64_t doneFiles = 0;
    std::vector<char> buf(256 * 1024);

    for (const auto& it : items) {
        if (control && !control->waitIfPaused()) {
            writer.reset();
            std::filesystem::remove(options.outputPath, ec);
            return Error::make(3099, "Compression cancelled by user");
        }
        if (isRaw && it.isDirectory) continue;

        UniqueArchiveEntry ae(archive_entry_new());
        const std::wstring wPath = utf8ToWide(it.archivePath);
        archive_entry_copy_pathname_w(ae.get(), wPath.c_str());
        archive_entry_update_pathname_utf8(ae.get(), it.archivePath.c_str());
        archive_entry_set_filetype(ae.get(), it.isDirectory ? AE_IFDIR : AE_IFREG);
        archive_entry_set_perm(ae.get(), it.isDirectory ? 0755 : 0644);
        archive_entry_set_size(ae.get(), static_cast<la_int64_t>(it.size));

        if (options.preserveTimestamps) {
            auto ftime = std::filesystem::last_write_time(it.diskPath, ec);
            if (!ec) {
                const auto sctp = std::chrono::clock_cast<std::chrono::system_clock>(ftime);
                const auto sec = std::chrono::duration_cast<std::chrono::seconds>(sctp.time_since_epoch()).count();
                archive_entry_set_mtime(ae.get(), static_cast<time_t>(sec), 0);
            }
        }

        if (archive_write_header(writer.get(), ae.get()) != ARCHIVE_OK) {
            const char* es = archive_error_string(writer.get());
            writer.reset();
            std::filesystem::remove(options.outputPath, ec);
            return Error::make(3005, "Failed writing archive entry header", es ? es : "");
        }

        if (!it.isDirectory) {
            std::ifstream in(it.diskPath, std::ios::binary);
            if (!in) {
                writer.reset();
                std::filesystem::remove(options.outputPath, ec);
                return Error::make(3006, "Failed to read source file", pathToUtf8(it.diskPath));
            }
            uint64_t fileDone = 0;
            while (in) {
                if (control && !control->waitIfPaused()) {
                    writer.reset();
                    std::filesystem::remove(options.outputPath, ec);
                    return Error::make(3099, "Compression cancelled by user");
                }
                in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
                const auto got = static_cast<size_t>(in.gcount());
                if (got == 0) break;
                const auto written = archive_write_data(writer.get(), buf.data(), got);
                if (written < 0) {
                    const char* es = archive_error_string(writer.get());
                    writer.reset();
                    std::filesystem::remove(options.outputPath, ec);
                    return Error::make(3007, "Compression write error", es ? es : "");
                }
                fileDone += got;
                doneBytes += got;
                if (progressCb) {
                    ProgressSnapshot snap;
                    snap.currentItem = it.archivePath;
                    snap.currentFileBytesDone = fileDone;
                    snap.currentFileBytesTotal = it.size;
                    snap.totalBytesDone = doneBytes;
                    snap.totalBytesExpected = totalBytes;
                    snap.filesProcessed = doneFiles;
                    snap.totalFiles = totalFiles;
                    snap.activeThreads = threads;
                    const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
                    snap.elapsedSeconds = elapsed;
                    snap.averageSpeedBytesPerSec = elapsed > 0.001 ? static_cast<double>(doneBytes) / elapsed : 0.0;
                    snap.currentSpeedBytesPerSec = snap.averageSpeedBytesPerSec;
                    if (snap.averageSpeedBytesPerSec > 1.0 && totalBytes > doneBytes) {
                        snap.estimatedRemainingSeconds = static_cast<double>(totalBytes - doneBytes) / snap.averageSpeedBytesPerSec;
                    }
                    snap.statusText = "Compressing " + it.archivePath;
                    snap.supportsPause = true;
                    progressCb(snap);
                }
            }
            doneFiles++;
        }
    }

    if (archive_write_close(writer.get()) != ARCHIVE_OK) {
        const char* es = archive_error_string(writer.get());
        return Error::make(3008, "Failed finalizing archive", es ? es : "");
    }

    if (progressCb) {
        ProgressSnapshot doneSnap;
        doneSnap.totalBytesDone = doneBytes;
        doneSnap.totalBytesExpected = totalBytes;
        doneSnap.filesProcessed = doneFiles;
        doneSnap.totalFiles = totalFiles;
        doneSnap.activeThreads = threads;
        doneSnap.elapsedSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        const auto outSz = std::filesystem::file_size(options.outputPath, ec);
        if (!ec && totalBytes > 0) {
            doneSnap.compressionRatio = 100.0 * static_cast<double>(outSz) / static_cast<double>(totalBytes);
        }
        doneSnap.statusText = "Archive created successfully";
        doneSnap.supportsPause = true;
        progressCb(doneSnap);
    }
    return Error::success();
}

Result<TestReport> LibArchiveBackend::test(
    const std::filesystem::path& archivePath,
    ArchiveFormat formatHint,
    const std::string& password,
    PasswordCallback passwordCb,
    ProgressCallback progressCb,
    OperationControl* control) {
    const bool isRaw = isSingleFileRawFormat(formatHint);
    std::string curPass = password;

    for (int attempt = 0; attempt < 3; ++attempt) {
        std::string openErr;
        auto reader = openReader(archivePath, formatHint, curPass, openErr);
        if (!reader) {
            return Result<TestReport>::failure(2201, "Failed to open archive for testing", openErr);
        }

        TestReport report;
        report.backendName = name();
        report.passed = true;

        archive_entry* ae = nullptr;
        int rc = ARCHIVE_OK;
        const auto t0 = std::chrono::steady_clock::now();
        bool retryPassword = false;

        while ((rc = archive_read_next_header(reader.get(), &ae)) == ARCHIVE_OK) {
            if (control && !control->waitIfPaused()) {
                return Result<TestReport>::failure(2299, "Integrity test cancelled");
            }
            const std::string norm = normalizeEntryPath(readEntryUtf8Path(ae), archivePath, isRaw);
            report.entriesTested++;

            if (archive_entry_filetype(ae) != AE_IFDIR) {
                const void* block = nullptr;
                size_t blockSize = 0;
                la_int64_t offset = 0;
                int drc = ARCHIVE_OK;
                while ((drc = archive_read_data_block(reader.get(), &block, &blockSize, &offset)) == ARCHIVE_OK) {
                    if (control && !control->waitIfPaused()) {
                        return Result<TestReport>::failure(2299, "Integrity test cancelled");
                    }
                    report.bytesVerified += blockSize;
                }
                if (drc != ARCHIVE_EOF) {
                    const char* es = archive_error_string(reader.get());
                    const std::string msg = es ? es : "Data verification failed";
                    if ((msg.find("passphrase") != std::string::npos || msg.find("password") != std::string::npos ||
                         msg.find("Incorrect") != std::string::npos || msg.find("decrypt") != std::string::npos) &&
                        passwordCb && attempt < 2) {
                        retryPassword = true;
                        break;
                    }
                    report.passed = false;
                    report.entriesFailed++;
                    report.errors.push_back(norm + ": " + msg);
                }
            }

            if (progressCb) {
                ProgressSnapshot snap;
                snap.currentItem = norm;
                snap.filesProcessed = report.entriesTested;
                snap.totalBytesDone = report.bytesVerified;
                snap.elapsedSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
                snap.statusText = "Testing " + norm;
                snap.supportsPause = true;
                progressCb(snap);
            }
        }

        if (retryPassword) {
            auto np = passwordCb(pathToUtf8(archivePath.filename()), attempt > 0);
            if (!np.has_value()) return Result<TestReport>::failure(2202, "Password required");
            curPass = *np;
            continue;
        }

        if (rc != ARCHIVE_EOF) {
            const char* es = archive_error_string(reader.get());
            report.passed = false;
            report.entriesFailed++;
            report.errors.push_back(std::string("Archive header/trailer error: ") + (es ? es : "corrupt stream"));
        }

        return Result<TestReport>::success(std::move(report));
    }
    return Result<TestReport>::failure(2202, "Incorrect password");
}

} // namespace catorar
