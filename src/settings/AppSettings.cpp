#include "settings/AppSettings.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#include <dpapi.h>
#include <shlobj.h>
#endif

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace catorar {

namespace {

std::string trim(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string joinList(const std::vector<std::string>& items) {
    std::string out;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i > 0) out.push_back('|');
        out += items[i];
    }
    return out;
}

std::vector<std::string> splitList(const std::string& s) {
    std::vector<std::string> out;
    std::stringstream ss(s);
    std::string item;
    while (std::getline(ss, item, '|')) {
        if (!item.empty()) out.push_back(item);
    }
    return out;
}

std::string base64Encode(const uint8_t* data, size_t len) {
    static constexpr char kTbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = static_cast<uint32_t>(data[i]) << 16;
        if (i + 1 < len) v |= static_cast<uint32_t>(data[i + 1]) << 8;
        if (i + 2 < len) v |= static_cast<uint32_t>(data[i + 2]);
        out.push_back(kTbl[(v >> 18) & 0x3F]);
        out.push_back(kTbl[(v >> 12) & 0x3F]);
        out.push_back((i + 1 < len) ? kTbl[(v >> 6) & 0x3F] : '=');
        out.push_back((i + 2 < len) ? kTbl[v & 0x3F] : '=');
    }
    return out;
}

std::vector<uint8_t> base64Decode(const std::string& in) {
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    std::vector<uint8_t> out;
    int buf = 0, bits = -8;
    for (char c : in) {
        if (c == '=') break;
        int d = val(c);
        if (d < 0) continue;
        buf = (buf << 6) | d;
        bits += 6;
        if (bits >= 0) {
            out.push_back(static_cast<uint8_t>((buf >> bits) & 0xFF));
            bits -= 8;
        }
    }
    return out;
}

} // namespace

AppSettings AppSettings::defaults() {
    AppSettings s;
    s.profiles = {
        {"Fast ZIP (Compatible)", ArchiveFormat::Zip, CompressionLevel::Fast, CompressionMethod::Deflate, 0, 0, 0, 0, EncryptionMethod::None, false},
        {"Balanced 7Z (LZMA2)", ArchiveFormat::SevenZip, CompressionLevel::Normal, CompressionMethod::Lzma2, 16ULL * 1024 * 1024, 32, 0, 0, EncryptionMethod::None, false},
        {"Ultra 7Z (Max Ratio)", ArchiveFormat::SevenZip, CompressionLevel::Ultra, CompressionMethod::Lzma2, 64ULL * 1024 * 1024, 64, 0, 0, EncryptionMethod::None, false},
        {"Fast TAR.ZST (Zstandard)", ArchiveFormat::TarZst, CompressionLevel::Normal, CompressionMethod::Zstd, 0, 0, 0, 0, EncryptionMethod::None, false}
    };
    return s;
}

bool SettingsStore::isPortableMode() {
#ifdef _WIN32
    wchar_t buf[MAX_PATH * 4]{};
    if (::GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf))) > 0) {
        std::filesystem::path dir = std::filesystem::path(buf).parent_path();
        std::error_code ec;
        return std::filesystem::exists(dir / L"portable.flag", ec);
    }
#endif
    return false;
}

std::filesystem::path SettingsStore::defaultSettingsPath() {
#ifdef _WIN32
    if (isPortableMode()) {
        wchar_t buf[MAX_PATH * 4]{};
        if (::GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf))) > 0) {
            return std::filesystem::path(buf).parent_path() / L"catorar-settings.ini";
        }
    }
    PWSTR appData = nullptr;
    if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appData)) && appData) {
        std::filesystem::path p = std::filesystem::path(appData) / L"CatHaxor" / L"CatoRAR" / L"settings.ini";
        ::CoTaskMemFree(appData);
        return p;
    }
#endif
    return std::filesystem::current_path() / "catorar-settings.ini";
}

AppSettings SettingsStore::load(const std::filesystem::path& path) {
    AppSettings s = AppSettings::defaults();
    const auto file = path.empty() ? defaultSettingsPath() : path;
    std::ifstream in(file);
    if (!in) return s;

    std::unordered_map<std::string, std::string> kv;
    std::string line;
    while (std::getline(in, line)) {
        auto t = trim(line);
        if (t.empty() || t[0] == '#' || t[0] == ';') continue;
        auto eq = t.find('=');
        if (eq == std::string::npos) continue;
        kv[trim(t.substr(0, eq))] = trim(t.substr(eq + 1));
    }

    auto getInt = [&](const char* k, int def) {
        auto it = kv.find(k);
        if (it == kv.end()) return def;
        try { return std::stoi(it->second); } catch (...) { return def; }
    };
    auto getU64 = [&](const char* k, uint64_t def) {
        auto it = kv.find(k);
        if (it == kv.end()) return def;
        try { return std::stoull(it->second); } catch (...) { return def; }
    };
    auto getBool = [&](const char* k, bool def) {
        auto it = kv.find(k);
        if (it == kv.end()) return def;
        return it->second == "1" || it->second == "true";
    };
    auto getStr = [&](const char* k, const std::string& def) {
        auto it = kv.find(k);
        return it == kv.end() ? def : it->second;
    };

    s.themeMode = static_cast<ThemeMode>(std::clamp(getInt("themeMode", 0), 0, 2));
    s.accentColorHex = getStr("accentColorHex", "#7C5CFC");
    s.useSystemAccentColor = getBool("useSystemAccentColor", false);
    s.enableMicaBackdrop = getBool("enableMicaBackdrop", true);
    s.fontSizePt = std::clamp(getInt("fontSizePt", 10), 8, 18);
    s.density = static_cast<UiDensity>(std::clamp(getInt("density", 1), 0, 2));
    s.toolbarIconSize = std::clamp(getInt("toolbarIconSize", 20), 16, 32);
    s.showSidebar = getBool("showSidebar", true);
    s.showPreviewPanel = getBool("showPreviewPanel", true);
    s.enableAnimations = getBool("enableAnimations", true);
    s.defaultViewMode = static_cast<BrowserViewMode>(std::clamp(getInt("defaultViewMode", 0), 0, 4));
    s.language = getStr("language", "en");

    s.defaultFormat = static_cast<ArchiveFormat>(getInt("defaultFormat", static_cast<int>(ArchiveFormat::SevenZip)));
    s.defaultLevel = static_cast<CompressionLevel>(getInt("defaultLevel", static_cast<int>(CompressionLevel::Normal)));
    s.defaultMethod = static_cast<CompressionMethod>(getInt("defaultMethod", static_cast<int>(CompressionMethod::Lzma2)));
    s.cpuThreadLimit = static_cast<uint32_t>(std::max(0, getInt("cpuThreadLimit", 0)));
    s.memoryLimitMiB = getU64("memoryLimitMiB", 0);

    s.defaultExtractPath = getStr("defaultExtractPath", "");
    s.defaultOverwritePolicy = static_cast<OverwritePolicy>(std::clamp(getInt("defaultOverwritePolicy", 0), 0, 4));
    s.openFolderAfterExtract = getBool("openFolderAfterExtract", true);
    s.preserveTimestamps = getBool("preserveTimestamps", true);
    s.customTempDir = getStr("customTempDir", "");

    s.contextMenu.enabled = getBool("ctx.enabled", false);
    s.contextMenu.openWithCatoRAR = getBool("ctx.openWithCatoRAR", true);
    s.contextMenu.addToArchive = getBool("ctx.addToArchive", true);
    s.contextMenu.addToZip = getBool("ctx.addToZip", true);
    s.contextMenu.addTo7z = getBool("ctx.addTo7z", true);
    s.contextMenu.compressAndEmail = getBool("ctx.compressAndEmail", false);
    s.contextMenu.extractFiles = getBool("ctx.extractFiles", true);
    s.contextMenu.extractHere = getBool("ctx.extractHere", true);
    s.contextMenu.extractToFolder = getBool("ctx.extractToFolder", true);
    s.contextMenu.testArchive = getBool("ctx.testArchive", true);
    s.contextMenu.calculateChecksum = getBool("ctx.calculateChecksum", true);
    s.associatedExtensions = splitList(getStr("associatedExtensions", ""));

    s.autoCleanTempOnExit = getBool("autoCleanTempOnExit", true);
    s.enableLogging = getBool("enableLogging", false);
    s.maxConcurrentOps = std::clamp(getInt("maxConcurrentOps", 2), 1, 8);
    s.securityLimits.maxTotalExtractedBytes = getU64("sec.maxTotalExtractedBytes", s.securityLimits.maxTotalExtractedBytes);
    s.securityLimits.maxCompressionRatio = static_cast<double>(getInt("sec.maxCompressionRatio", 250));
    s.securityLimits.allowSymlinks = getBool("sec.allowSymlinks", false);
    s.securityLimits.preserveMarkOfTheWeb = getBool("sec.preserveMarkOfTheWeb", true);
    s.restoreTabsOnStartup = getBool("restoreTabsOnStartup", false);

    s.recentArchives = splitList(getStr("recentArchives", ""));
    s.recentExtractDestinations = splitList(getStr("recentExtractDestinations", ""));
    s.favoritePaths = splitList(getStr("favoritePaths", ""));
    return s;
}

Error SettingsStore::save(const AppSettings& s, const std::filesystem::path& path) {
    const auto file = path.empty() ? defaultSettingsPath() : path;
    std::error_code ec;
    if (file.has_parent_path()) {
        std::filesystem::create_directories(file.parent_path(), ec);
        if (ec) return Error::make(6001, "Failed to create settings directory", ec.message());
    }
    std::ofstream out(file, std::ios::trunc);
    if (!out) return Error::make(6002, "Failed to write settings file", file.string());

    out << "# CatoRAR Settings (CatHaxor)\n"
        << "themeMode=" << static_cast<int>(s.themeMode) << "\n"
        << "accentColorHex=" << s.accentColorHex << "\n"
        << "useSystemAccentColor=" << (s.useSystemAccentColor ? 1 : 0) << "\n"
        << "enableMicaBackdrop=" << (s.enableMicaBackdrop ? 1 : 0) << "\n"
        << "fontSizePt=" << s.fontSizePt << "\n"
        << "density=" << static_cast<int>(s.density) << "\n"
        << "toolbarIconSize=" << s.toolbarIconSize << "\n"
        << "showSidebar=" << (s.showSidebar ? 1 : 0) << "\n"
        << "showPreviewPanel=" << (s.showPreviewPanel ? 1 : 0) << "\n"
        << "enableAnimations=" << (s.enableAnimations ? 1 : 0) << "\n"
        << "defaultViewMode=" << static_cast<int>(s.defaultViewMode) << "\n"
        << "language=" << s.language << "\n"
        << "defaultFormat=" << static_cast<int>(s.defaultFormat) << "\n"
        << "defaultLevel=" << static_cast<int>(s.defaultLevel) << "\n"
        << "defaultMethod=" << static_cast<int>(s.defaultMethod) << "\n"
        << "cpuThreadLimit=" << s.cpuThreadLimit << "\n"
        << "memoryLimitMiB=" << s.memoryLimitMiB << "\n"
        << "defaultExtractPath=" << s.defaultExtractPath << "\n"
        << "defaultOverwritePolicy=" << static_cast<int>(s.defaultOverwritePolicy) << "\n"
        << "openFolderAfterExtract=" << (s.openFolderAfterExtract ? 1 : 0) << "\n"
        << "preserveTimestamps=" << (s.preserveTimestamps ? 1 : 0) << "\n"
        << "customTempDir=" << s.customTempDir << "\n"
        << "ctx.enabled=" << (s.contextMenu.enabled ? 1 : 0) << "\n"
        << "ctx.openWithCatoRAR=" << (s.contextMenu.openWithCatoRAR ? 1 : 0) << "\n"
        << "ctx.addToArchive=" << (s.contextMenu.addToArchive ? 1 : 0) << "\n"
        << "ctx.addToZip=" << (s.contextMenu.addToZip ? 1 : 0) << "\n"
        << "ctx.addTo7z=" << (s.contextMenu.addTo7z ? 1 : 0) << "\n"
        << "ctx.compressAndEmail=" << (s.contextMenu.compressAndEmail ? 1 : 0) << "\n"
        << "ctx.extractFiles=" << (s.contextMenu.extractFiles ? 1 : 0) << "\n"
        << "ctx.extractHere=" << (s.contextMenu.extractHere ? 1 : 0) << "\n"
        << "ctx.extractToFolder=" << (s.contextMenu.extractToFolder ? 1 : 0) << "\n"
        << "ctx.testArchive=" << (s.contextMenu.testArchive ? 1 : 0) << "\n"
        << "ctx.calculateChecksum=" << (s.contextMenu.calculateChecksum ? 1 : 0) << "\n"
        << "associatedExtensions=" << joinList(s.associatedExtensions) << "\n"
        << "autoCleanTempOnExit=" << (s.autoCleanTempOnExit ? 1 : 0) << "\n"
        << "enableLogging=" << (s.enableLogging ? 1 : 0) << "\n"
        << "maxConcurrentOps=" << s.maxConcurrentOps << "\n"
        << "sec.maxTotalExtractedBytes=" << s.securityLimits.maxTotalExtractedBytes << "\n"
        << "sec.maxCompressionRatio=" << static_cast<int>(s.securityLimits.maxCompressionRatio) << "\n"
        << "sec.allowSymlinks=" << (s.securityLimits.allowSymlinks ? 1 : 0) << "\n"
        << "sec.preserveMarkOfTheWeb=" << (s.securityLimits.preserveMarkOfTheWeb ? 1 : 0) << "\n"
        << "restoreTabsOnStartup=" << (s.restoreTabsOnStartup ? 1 : 0) << "\n"
        << "recentArchives=" << joinList(s.recentArchives) << "\n"
        << "recentExtractDestinations=" << joinList(s.recentExtractDestinations) << "\n"
        << "favoritePaths=" << joinList(s.favoritePaths) << "\n";
    return Error::success();
}

Result<std::string> SettingsStore::protectSecretDpapi(const std::string& plaintext) {
#ifdef _WIN32
    DATA_BLOB inBlob{};
    inBlob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(plaintext.data()));
    inBlob.cbData = static_cast<DWORD>(plaintext.size());
    DATA_BLOB outBlob{};
    if (!::CryptProtectData(&inBlob, L"CatoRAR", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &outBlob)) {
        return Result<std::string>::failure(6101, "Windows DPAPI CryptProtectData failed");
    }
    std::string encoded = base64Encode(outBlob.pbData, outBlob.cbData);
    ::LocalFree(outBlob.pbData);
    return Result<std::string>::success(std::move(encoded));
#else
    (void)plaintext;
    return Result<std::string>::failure(6100, "DPAPI is only available on Windows");
#endif
}

Result<std::string> SettingsStore::unprotectSecretDpapi(const std::string& base64Cipher) {
#ifdef _WIN32
    auto bytes = base64Decode(base64Cipher);
    if (bytes.empty()) return Result<std::string>::failure(6102, "Empty DPAPI payload");
    DATA_BLOB inBlob{};
    inBlob.pbData = bytes.data();
    inBlob.cbData = static_cast<DWORD>(bytes.size());
    DATA_BLOB outBlob{};
    if (!::CryptUnprotectData(&inBlob, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &outBlob)) {
        return Result<std::string>::failure(6103, "Windows DPAPI CryptUnprotectData failed");
    }
    std::string plain(reinterpret_cast<const char*>(outBlob.pbData), outBlob.cbData);
    ::SecureZeroMemory(outBlob.pbData, outBlob.cbData);
    ::LocalFree(outBlob.pbData);
    return Result<std::string>::success(std::move(plain));
#else
    (void)base64Cipher;
    return Result<std::string>::failure(6100, "DPAPI is only available on Windows");
#endif
}

std::string SettingsStore::generateSecurePassword(size_t length, bool includeSymbols) {
    const std::string base = "ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789";
    const std::string syms = "!@#$%^&*()-_=+[]{}";
    const std::string alphabet = includeSymbols ? (base + syms) : base;
    length = std::clamp<size_t>(length, 8, 128);

    std::vector<uint8_t> rnd(length * 2);
#ifdef _WIN32
    ::BCryptGenRandom(nullptr, rnd.data(), static_cast<ULONG>(rnd.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
#endif
    std::string out;
    out.reserve(length);
    for (size_t i = 0; i < length; ++i) {
        const uint16_t v = static_cast<uint16_t>(rnd[i * 2]) | (static_cast<uint16_t>(rnd[i * 2 + 1]) << 8);
        out.push_back(alphabet[v % alphabet.size()]);
    }
    return out;
}

std::pair<int, std::string> SettingsStore::evaluatePasswordStrength(const std::string& password) {
    if (password.empty()) return {0, "None"};
    bool hasLower = false, hasUpper = false, hasDigit = false, hasSym = false;
    for (unsigned char c : password) {
        if (std::islower(c)) hasLower = true;
        else if (std::isupper(c)) hasUpper = true;
        else if (std::isdigit(c)) hasDigit = true;
        else hasSym = true;
    }
    int score = 0;
    score += std::min<int>(40, static_cast<int>(password.size()) * 3);
    if (hasLower) score += 15;
    if (hasUpper) score += 15;
    if (hasDigit) score += 15;
    if (hasSym) score += 15;
    score = std::clamp(score, 0, 100);
    if (score < 35) return {score, "Weak"};
    if (score < 60) return {score, "Fair"};
    if (score < 85) return {score, "Strong"};
    return {score, "Very Strong"};
}

} // namespace catorar
