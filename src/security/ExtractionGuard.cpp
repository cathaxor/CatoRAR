#include "security/ExtractionGuard.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <cctype>
#include <cwctype>
#include <fstream>
#include <random>
#include <sstream>
#include <vector>

namespace catorar {

namespace {

std::string toUpperAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return s;
}

bool startsWithCaseInsensitive(const std::wstring& full, const std::wstring& prefix) {
    if (full.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (std::towlower(full[i]) != std::towlower(prefix[i])) return false;
    }
    return true;
}

std::filesystem::path utf8ToPath(const std::string& s) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

} // namespace

ExtractionGuard::ExtractionGuard(std::filesystem::path destinationRoot, SecurityLimits limits)
    : limits_(limits) {
    std::error_code ec;
    auto absRoot = std::filesystem::absolute(destinationRoot, ec);
    if (ec) absRoot = destinationRoot;
    auto weak = std::filesystem::weakly_canonical(absRoot, ec);
    canonicalRoot_ = ec ? absRoot.lexically_normal() : weak.lexically_normal();
}

bool ExtractionGuard::isWindowsReservedDeviceName(const std::string& component) {
    if (component.empty()) return false;
    // Strip trailing dots and spaces, and take stem before first dot
    std::string trimmed = component;
    while (!trimmed.empty() && (trimmed.back() == '.' || trimmed.back() == ' ')) {
        trimmed.pop_back();
    }
    const auto dotPos = trimmed.find('.');
    std::string base = (dotPos == std::string::npos) ? trimmed : trimmed.substr(0, dotPos);
    base = toUpperAscii(base);

    static const char* kReserved[] = {
        "CON", "PRN", "AUX", "NUL",
        "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
        "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"
    };
    for (const char* r : kReserved) {
        if (base == r) return true;
    }
    return false;
}

bool ExtractionGuard::isReparsePoint(const std::filesystem::path& p) {
#ifdef _WIN32
    const DWORD attrs = ::GetFileAttributesW(p.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) return false;
    return (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
    std::error_code ec;
    return std::filesystem::is_symlink(p, ec);
#endif
}

PathValidationResult ExtractionGuard::validateEntryPath(
    const std::string& rawEntryPath,
    bool isSymlink,
    bool preserveDirectoryStructure) const {
    PathValidationResult res;

    if (isSymlink && !limits_.allowSymlinks) {
        res.status = PathValidationStatus::SymlinkRejected;
        res.reason = "Symbolic link / reparse-point entry rejected by security policy";
        return res;
    }

    if (rawEntryPath.empty()) {
        res.status = PathValidationStatus::EmptyPath;
        res.reason = "Archive entry has an empty path";
        return res;
    }

    // Reject NUL bytes immediately
    if (rawEntryPath.find('\0') != std::string::npos) {
        res.status = PathValidationStatus::InvalidCharacter;
        res.reason = "Archive entry contains embedded NUL byte";
        return res;
    }

    // Reject leading slashes, UNC paths, extended-length \\?\ or \\.\ device prefixes
    if (rawEntryPath[0] == '/' || rawEntryPath[0] == '\\') {
        res.status = PathValidationStatus::AbsolutePath;
        res.reason = "Absolute or UNC archive entry path rejected";
        return res;
    }

    // Reject drive letters like C:foo or C:\foo
    if (rawEntryPath.size() >= 2 && std::isalpha(static_cast<unsigned char>(rawEntryPath[0])) && rawEntryPath[1] == ':') {
        res.status = PathValidationStatus::AbsolutePath;
        res.reason = "Drive-prefixed archive entry path rejected";
        return res;
    }

    // Split on both '/' and '\\'
    std::vector<std::string> parts;
    std::string cur;
    for (char ch : rawEntryPath) {
        if (ch == '/' || ch == '\\') {
            if (!cur.empty()) {
                parts.push_back(cur);
                cur.clear();
            }
        } else {
            cur.push_back(ch);
        }
    }
    if (!cur.empty()) parts.push_back(cur);

    if (parts.empty()) {
        res.status = PathValidationStatus::EmptyPath;
        res.reason = "Archive entry resolves to an empty path";
        return res;
    }

    std::vector<std::string> safeParts;
    for (const auto& part : parts) {
        if (part == ".") continue;
        if (part == "..") {
            res.status = PathValidationStatus::PathTraversal;
            res.reason = "Parent directory traversal ('..') rejected (Zip Slip protection)";
            return res;
        }
        // Check NTFS Alternate Data Stream ':'
        if (part.find(':') != std::string::npos) {
            res.status = PathValidationStatus::AlternateDataStream;
            res.reason = "NTFS Alternate Data Stream (':') in entry path rejected";
            return res;
        }
        // Check invalid Windows filename characters & ASCII control chars
        for (unsigned char c : part) {
            if (c < 0x20 || c == '<' || c == '>' || c == '"' || c == '|' || c == '?' || c == '*') {
                res.status = PathValidationStatus::InvalidCharacter;
                res.reason = "Invalid Windows filename character in archive entry";
                return res;
            }
        }
        // Reject trailing space or dot on Windows components (can cause aliasing / bypasses)
        if (part.back() == ' ' || part.back() == '.') {
            res.status = PathValidationStatus::InvalidCharacter;
            res.reason = "Trailing dot or space in Windows path component rejected";
            return res;
        }
        if (isWindowsReservedDeviceName(part)) {
            res.status = PathValidationStatus::ReservedDeviceName;
            res.reason = "Windows reserved device name rejected: " + part;
            return res;
        }
        safeParts.push_back(part);
    }

    if (safeParts.empty()) {
        res.status = PathValidationStatus::EmptyPath;
        res.reason = "Archive entry contains no valid path components";
        return res;
    }

    if (!preserveDirectoryStructure) {
        safeParts = {safeParts.back()};
    }

    std::filesystem::path target = canonicalRoot_;
    std::string normRel;
    for (size_t i = 0; i < safeParts.size(); ++i) {
        if (i > 0) normRel.push_back('/');
        normRel += safeParts[i];
        target /= utf8ToPath(safeParts[i]);

        // Ensure no intermediate component inside destination is an existing symlink/junction
        if (isReparsePoint(target)) {
            res.status = PathValidationStatus::ReparsePointInTarget;
            res.reason = "Destination path traverses an existing symbolic link or NTFS junction";
            return res;
        }
    }

    const auto normTarget = target.lexically_normal();
    std::wstring rootW = canonicalRoot_.wstring();
    std::wstring targetW = normTarget.wstring();
    if (!rootW.empty() && rootW.back() != L'\\' && rootW.back() != L'/') {
        rootW.push_back(L'\\');
    }

    if (!startsWithCaseInsensitive(targetW, rootW) && targetW != canonicalRoot_.wstring()) {
        res.status = PathValidationStatus::EscapesDestination;
        res.reason = "Resolved extraction target escapes destination directory";
        return res;
    }

    res.status = PathValidationStatus::Safe;
    res.resolvedTargetPath = normTarget;
    res.normalizedRelativePath = std::move(normRel);
    return res;
}

Error ExtractionGuard::checkResourceBudget(
    uint64_t entryCountSoFar,
    uint64_t entryBytesSoFar,
    uint64_t totalBytesSoFar,
    uint64_t archivePhysicalSize) const {
    if (entryCountSoFar > limits_.maxEntryCount) {
        return Error::make(4031, "Archive entry count exceeds safety limit",
                           "Limit: " + std::to_string(limits_.maxEntryCount));
    }
    if (entryBytesSoFar > limits_.maxSingleFileBytes) {
        return Error::make(4032, "Single extracted file size exceeds safety limit",
                           "Limit bytes: " + std::to_string(limits_.maxSingleFileBytes));
    }
    if (totalBytesSoFar > limits_.maxTotalExtractedBytes) {
        return Error::make(4033, "Total extracted data exceeds safety limit",
                           "Limit bytes: " + std::to_string(limits_.maxTotalExtractedBytes));
    }
    if (archivePhysicalSize > 0 && totalBytesSoFar >= limits_.bombCheckMinBytes) {
        const double ratio = static_cast<double>(totalBytesSoFar) / static_cast<double>(archivePhysicalSize);
        if (ratio > limits_.maxCompressionRatio) {
            return Error::make(4034, "Potential archive bomb detected (decompression ratio exceeded limit)",
                               "Ratio: " + std::to_string(static_cast<int>(ratio)) + ":1");
        }
    }
    return Error::success();
}

std::optional<std::string> ExtractionGuard::readMarkOfTheWeb(const std::filesystem::path& filePath) {
#ifdef _WIN32
    std::wstring adsPath = filePath.wstring() + L":Zone.Identifier";
    HANDLE h = ::CreateFileW(adsPath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return std::nullopt;
    std::string content;
    char buf[4096];
    DWORD readBytes = 0;
    while (::ReadFile(h, buf, sizeof(buf), &readBytes, nullptr) && readBytes > 0) {
        content.append(buf, readBytes);
        if (content.size() > 65536) break;
    }
    ::CloseHandle(h);
    return content.empty() ? std::nullopt : std::optional<std::string>(std::move(content));
#else
    (void)filePath;
    return std::nullopt;
#endif
}

void ExtractionGuard::propagateMarkOfTheWeb(
    const std::filesystem::path& sourceArchive,
    const std::filesystem::path& extractedFile) {
#ifdef _WIN32
    const auto zone = readMarkOfTheWeb(sourceArchive);
    if (!zone.has_value()) return;
    std::wstring adsPath = extractedFile.wstring() + L":Zone.Identifier";
    HANDLE h = ::CreateFileW(adsPath.c_str(), GENERIC_WRITE, 0, nullptr,
                             CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    ::WriteFile(h, zone->data(), static_cast<DWORD>(zone->size()), &written, nullptr);
    ::CloseHandle(h);
#else
    (void)sourceArchive;
    (void)extractedFile;
#endif
}

void ExtractionGuard::hardenProcessDllSearchOrder() {
#ifdef _WIN32
    ::SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    ::SetDllDirectoryW(L"");
#endif
}

Result<std::filesystem::path> ExtractionGuard::createSecureTempDir(const std::string& prefix) {
    std::error_code ec;
    auto base = std::filesystem::temp_directory_path(ec) / "CatoRAR";
    if (ec) {
        return Result<std::filesystem::path>::failure(5001, "Failed to resolve OS temp directory");
    }
    std::filesystem::create_directories(base, ec);
    if (ec) {
        return Result<std::filesystem::path>::failure(5002, "Failed to create CatoRAR temp root", ec.message());
    }

    std::random_device rd;
    std::mt19937_64 gen(rd());
    std::uniform_int_distribution<uint64_t> dist;
    for (int i = 0; i < 16; ++i) {
        std::ostringstream oss;
        oss << prefix << "_" << std::hex << dist(gen);
        auto candidate = base / oss.str();
        if (!std::filesystem::exists(candidate, ec)) {
            if (std::filesystem::create_directory(candidate, ec) && !ec) {
                return Result<std::filesystem::path>::success(std::move(candidate));
            }
        }
    }
    return Result<std::filesystem::path>::failure(5003, "Failed to create unique temp directory");
}

void ExtractionGuard::removeTempDir(const std::filesystem::path& dir) {
    if (dir.empty()) return;
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

} // namespace catorar
