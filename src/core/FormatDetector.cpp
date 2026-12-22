#include "core/FormatDetector.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <fstream>
#include <regex>

namespace catorar {

namespace {

std::string toLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool endsWith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() &&
           s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool matchBytes(const uint8_t* data, size_t size, size_t offset, const std::initializer_list<uint8_t>& sig) {
    if (offset + sig.size() > size) return false;
    size_t i = 0;
    for (uint8_t b : sig) {
        if (data[offset + i] != b) return false;
        ++i;
    }
    return true;
}

ArchiveFormat scanSfxPayload(const std::filesystem::path& path, std::string& desc) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return ArchiveFormat::Unknown;

    // Scan up to first 4 MiB past PE headers for embedded 7z, RAR5, RAR4, or ZIP local header
    constexpr size_t kMaxScan = 4 * 1024 * 1024;
    constexpr size_t kChunk = 65536;
    std::vector<uint8_t> buf(kChunk + 16);
    size_t scanned = 0;
    size_t carry = 0;

    in.seekg(0x200, std::ios::beg); // Skip DOS stub
    while (in && scanned < kMaxScan) {
        in.read(reinterpret_cast<char*>(buf.data() + carry), static_cast<std::streamsize>(kChunk));
        const size_t got = static_cast<size_t>(in.gcount());
        if (got == 0) break;
        const size_t total = carry + got;

        for (size_t i = 0; i + 8 <= total; ++i) {
            if (buf[i] == 0x37 && buf[i+1] == 0x7A && buf[i+2] == 0xBC &&
                buf[i+3] == 0xAF && buf[i+4] == 0x27 && buf[i+5] == 0x1C) {
                desc = "PE SFX containing 7-Zip archive";
                return ArchiveFormat::SevenZip;
            }
            if (buf[i] == 0x52 && buf[i+1] == 0x61 && buf[i+2] == 0x72 && buf[i+3] == 0x21 &&
                buf[i+4] == 0x1A && buf[i+5] == 0x07 && buf[i+6] == 0x01 && buf[i+7] == 0x00) {
                desc = "PE SFX containing RAR5 archive";
                return ArchiveFormat::Rar5;
            }
            if (buf[i] == 0x52 && buf[i+1] == 0x61 && buf[i+2] == 0x72 && buf[i+3] == 0x21 &&
                buf[i+4] == 0x1A && buf[i+5] == 0x07 && buf[i+6] == 0x00) {
                desc = "PE SFX containing RAR4 archive";
                return ArchiveFormat::Rar;
            }
            if (buf[i] == 0x50 && buf[i+1] == 0x4B && buf[i+2] == 0x03 && buf[i+3] == 0x04) {
                desc = "PE SFX containing ZIP archive";
                return ArchiveFormat::Zip;
            }
        }
        scanned += got;
        carry = (total >= 16) ? 16 : total;
        std::memmove(buf.data(), buf.data() + total - carry, carry);
    }
    return ArchiveFormat::Unknown;
}

} // namespace

DetectionResult FormatDetector::detectBuffer(const uint8_t* data, size_t size, const std::string& filenameHint) {
    DetectionResult res;
    const std::string lower = toLowerAscii(filenameHint);

    // 7-Zip: 37 7A BC AF 27 1C
    if (matchBytes(data, size, 0, {0x37, 0x7A, 0xBC, 0xAF, 0x27, 0x1C})) {
        res.format = ArchiveFormat::SevenZip;
        res.detectedBySignature = true;
        res.signatureDescription = "7-Zip signature (37 7A BC AF 27 1C)";
        return res;
    }

    // RAR5: 52 61 72 21 1A 07 01 00
    if (matchBytes(data, size, 0, {0x52, 0x61, 0x72, 0x21, 0x1A, 0x07, 0x01, 0x00})) {
        res.format = ArchiveFormat::Rar5;
        res.detectedBySignature = true;
        res.signatureDescription = "RAR5 signature (Rar!\\x1A\\x07\\x01\\x00)";
        return res;
    }

    // RAR4: 52 61 72 21 1A 07 00
    if (matchBytes(data, size, 0, {0x52, 0x61, 0x72, 0x21, 0x1A, 0x07, 0x00})) {
        res.format = ArchiveFormat::Rar;
        res.detectedBySignature = true;
        res.signatureDescription = "RAR4 signature (Rar!\\x1A\\x07\\x00)";
        return res;
    }

    // ZIP / ZIPX / APK / JAR / WAR / EAR: PK\x03\x04, PK\x05\x06 (empty), PK\x07\x08 (spanned)
    if (matchBytes(data, size, 0, {0x50, 0x4B, 0x03, 0x04}) ||
        matchBytes(data, size, 0, {0x50, 0x4B, 0x05, 0x06}) ||
        matchBytes(data, size, 0, {0x50, 0x4B, 0x07, 0x08})) {
        res.detectedBySignature = true;
        res.signatureDescription = "ZIP PK signature";
        if (endsWith(lower, ".apk")) res.format = ArchiveFormat::Apk;
        else if (endsWith(lower, ".jar")) res.format = ArchiveFormat::Jar;
        else if (endsWith(lower, ".war")) res.format = ArchiveFormat::War;
        else if (endsWith(lower, ".ear")) res.format = ArchiveFormat::Ear;
        else if (endsWith(lower, ".zipx")) res.format = ArchiveFormat::Zipx;
        else res.format = ArchiveFormat::Zip;
        return res;
    }

    // GZIP: 1F 8B
    if (matchBytes(data, size, 0, {0x1F, 0x8B})) {
        res.detectedBySignature = true;
        if (endsWith(lower, ".tar.gz") || endsWith(lower, ".tgz")) {
            res.format = ArchiveFormat::TarGz;
            res.embeddedFormat = ArchiveFormat::Tar;
            res.signatureDescription = "GZIP stream (TAR.GZ)";
        } else {
            res.format = ArchiveFormat::Gzip;
            res.signatureDescription = "GZIP signature (1F 8B)";
        }
        return res;
    }

    // BZIP2: BZh
    if (matchBytes(data, size, 0, {0x42, 0x5A, 0x68})) {
        res.detectedBySignature = true;
        if (endsWith(lower, ".tar.bz2") || endsWith(lower, ".tbz2") || endsWith(lower, ".tbz")) {
            res.format = ArchiveFormat::TarBz2;
            res.embeddedFormat = ArchiveFormat::Tar;
            res.signatureDescription = "BZIP2 stream (TAR.BZ2)";
        } else {
            res.format = ArchiveFormat::Bzip2;
            res.signatureDescription = "BZIP2 signature (BZh)";
        }
        return res;
    }

    // XZ: FD 37 7A 58 5A 00
    if (matchBytes(data, size, 0, {0xFD, 0x37, 0x7A, 0x58, 0x5A, 0x00})) {
        res.detectedBySignature = true;
        if (endsWith(lower, ".tar.xz") || endsWith(lower, ".txz")) {
            res.format = ArchiveFormat::TarXz;
            res.embeddedFormat = ArchiveFormat::Tar;
            res.signatureDescription = "XZ stream (TAR.XZ)";
        } else {
            res.format = ArchiveFormat::Xz;
            res.signatureDescription = "XZ signature (FD 37 7A 58 5A 00)";
        }
        return res;
    }

    // Zstandard: 28 B5 2F FD
    if (matchBytes(data, size, 0, {0x28, 0xB5, 0x2F, 0xFD})) {
        res.detectedBySignature = true;
        if (endsWith(lower, ".tar.zst") || endsWith(lower, ".tzst") || endsWith(lower, ".tar.zstd")) {
            res.format = ArchiveFormat::TarZst;
            res.embeddedFormat = ArchiveFormat::Tar;
            res.signatureDescription = "Zstandard stream (TAR.ZST)";
        } else {
            res.format = ArchiveFormat::Zstd;
            res.signatureDescription = "Zstandard signature (28 B5 2F FD)";
        }
        return res;
    }

    // LZ4 frame: 04 22 4D 18
    if (matchBytes(data, size, 0, {0x04, 0x22, 0x4D, 0x18})) {
        res.format = ArchiveFormat::Lz4;
        res.detectedBySignature = true;
        res.signatureDescription = "LZ4 frame signature (04 22 4D 18)";
        return res;
    }

    // CAB: MSCF
    if (matchBytes(data, size, 0, {'M', 'S', 'C', 'F'})) {
        res.format = ArchiveFormat::Cab;
        res.detectedBySignature = true;
        res.signatureDescription = "Microsoft Cabinet signature (MSCF)";
        return res;
    }

    // WIM: MSWIM\0\0\0 or WLPWM\0\0\0
    if (matchBytes(data, size, 0, {'M', 'S', 'W', 'I', 'M', 0, 0, 0}) ||
        matchBytes(data, size, 0, {'W', 'L', 'P', 'W', 'M', 0, 0, 0})) {
        res.format = ArchiveFormat::Wim;
        res.detectedBySignature = true;
        res.signatureDescription = "Windows Imaging Format (MSWIM)";
        return res;
    }

    // XAR: xar!
    if (matchBytes(data, size, 0, {'x', 'a', 'r', '!'})) {
        res.format = ArchiveFormat::Xar;
        res.detectedBySignature = true;
        res.signatureDescription = "XAR signature (xar!)";
        return res;
    }

    // RPM: ED AB EE DB
    if (matchBytes(data, size, 0, {0xED, 0xAB, 0xEE, 0xDB})) {
        res.format = ArchiveFormat::Rpm;
        res.detectedBySignature = true;
        res.signatureDescription = "RPM package signature (ED AB EE DB)";
        return res;
    }

    // DEB (ar archive): !<arch>\n
    if (matchBytes(data, size, 0, {'!', '<', 'a', 'r', 'c', 'h', '>', '\n'})) {
        res.format = ArchiveFormat::Deb;
        res.detectedBySignature = true;
        res.signatureDescription = "Debian/ar archive signature (!<arch>)";
        return res;
    }

    // ARJ: 60 EA
    if (matchBytes(data, size, 0, {0x60, 0xEA})) {
        res.format = ArchiveFormat::Arj;
        res.detectedBySignature = true;
        res.signatureDescription = "ARJ signature (60 EA)";
        return res;
    }

    // LZH/LHA: -lh or -lz at offset 2
    if (size >= 7 && data[2] == '-' && data[3] == 'l' && (data[4] == 'h' || data[4] == 'z') && data[6] == '-') {
        res.format = endsWith(lower, ".lha") ? ArchiveFormat::Lha : ArchiveFormat::Lzh;
        res.detectedBySignature = true;
        res.signatureDescription = "LHA/LZH header signature (-lh/-lz)";
        return res;
    }

    // CPIO: 070701 / 070702 / 070707 or binary 71 C7 / C7 71
    if (matchBytes(data, size, 0, {'0', '7', '0', '7', '0', '1'}) ||
        matchBytes(data, size, 0, {'0', '7', '0', '7', '0', '2'}) ||
        matchBytes(data, size, 0, {'0', '7', '0', '7', '0', '7'}) ||
        matchBytes(data, size, 0, {0xC7, 0x71}) ||
        matchBytes(data, size, 0, {0x71, 0xC7})) {
        res.format = ArchiveFormat::Cpio;
        res.detectedBySignature = true;
        res.signatureDescription = "CPIO archive signature";
        return res;
    }

    // VHDX: vhdxfile
    if (matchBytes(data, size, 0, {'v', 'h', 'd', 'x', 'f', 'i', 'l', 'e'})) {
        res.format = ArchiveFormat::Vhdx;
        res.detectedBySignature = true;
        res.signatureDescription = "Hyper-V VHDX signature (vhdxfile)";
        return res;
    }

    // TAR: "ustar" at offset 257
    if (matchBytes(data, size, 257, {'u', 's', 't', 'a', 'r'})) {
        res.format = ArchiveFormat::Tar;
        res.detectedBySignature = true;
        res.signatureDescription = "POSIX TAR signature (ustar @ 257)";
        return res;
    }

    // ISO 9660: "CD001" at 0x8001 (32769)
    if (matchBytes(data, size, 0x8001, {'C', 'D', '0', '0', '1'})) {
        res.format = ArchiveFormat::Iso;
        res.detectedBySignature = true;
        res.signatureDescription = "ISO 9660 signature (CD001 @ 0x8001)";
        return res;
    }

    // UDF: "BEA01" / "NSR02" / "NSR03" at 0x8001
    if (matchBytes(data, size, 0x8001, {'B', 'E', 'A', '0', '1'}) ||
        matchBytes(data, size, 0x8001, {'N', 'S', 'R', '0', '2'}) ||
        matchBytes(data, size, 0x8001, {'N', 'S', 'R', '0', '3'})) {
        res.format = ArchiveFormat::Udf;
        res.detectedBySignature = true;
        res.signatureDescription = "UDF optical disc signature";
        return res;
    }

    // Extension fallback (e.g., VHD footer, DMG koly trailer, or split volume .001)
    if (endsWith(lower, ".dmg")) res.format = ArchiveFormat::Dmg;
    else if (endsWith(lower, ".vhd")) res.format = ArchiveFormat::Vhd;
    else if (endsWith(lower, ".vhdx")) res.format = ArchiveFormat::Vhdx;
    else if (endsWith(lower, ".iso")) res.format = ArchiveFormat::Iso;
    else if (endsWith(lower, ".udf")) res.format = ArchiveFormat::Udf;
    else if (endsWith(lower, ".tar")) res.format = ArchiveFormat::Tar;

    return res;
}

DetectionResult FormatDetector::detectFile(const std::filesystem::path& path) {
    DetectionResult res;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) return res;

    std::ifstream in(path, std::ios::binary);
    if (!in) return res;

    // Read up to 36 KiB so we cover TAR (offset 257) and ISO/UDF (offset 0x8001)
    std::vector<uint8_t> header(36864, 0);
    in.read(reinterpret_cast<char*>(header.data()), static_cast<std::streamsize>(header.size()));
    const size_t got = static_cast<size_t>(in.gcount());

    const std::string fname = path.filename().u8string().empty()
                                  ? path.filename().string()
                                  : std::string(reinterpret_cast<const char*>(path.filename().u8string().c_str()));

    res = detectBuffer(header.data(), got, fname);

    // Check trailers for DMG ("koly" at EOF-512) and VHD ("conectix" at EOF-512)
    if (!res.detectedBySignature) {
        const auto fileSize = std::filesystem::file_size(path, ec);
        if (!ec && fileSize >= 512) {
            std::array<uint8_t, 512> tail{};
            in.clear();
            in.seekg(static_cast<std::streamoff>(fileSize - 512), std::ios::beg);
            in.read(reinterpret_cast<char*>(tail.data()), 512);
            if (in.gcount() == 512) {
                if (matchBytes(tail.data(), 512, 0, {'k', 'o', 'l', 'y'})) {
                    res.format = ArchiveFormat::Dmg;
                    res.detectedBySignature = true;
                    res.signatureDescription = "Apple UDIF DMG trailer (koly @ EOF-512)";
                } else if (matchBytes(tail.data(), 512, 0, {'c', 'o', 'n', 'e', 'c', 't', 'i', 'x'})) {
                    res.format = ArchiveFormat::Vhd;
                    res.detectedBySignature = true;
                    res.signatureDescription = "VHD footer signature (conectix @ EOF-512)";
                }
            }
        }
    }

    // Check PE SFX ("MZ")
    if (!res.detectedBySignature && got >= 2 && header[0] == 'M' && header[1] == 'Z') {
        std::string sfxDesc;
        const ArchiveFormat inner = scanSfxPayload(path, sfxDesc);
        if (inner != ArchiveFormat::Unknown) {
            res.format = ArchiveFormat::Sfx;
            res.embeddedFormat = inner;
            res.detectedBySignature = true;
            res.signatureDescription = sfxDesc;
        }
    }

    // Detect multi-volume siblings
    res.volumeSiblings = findVolumeSiblings(path);
    res.isMultiVolume = res.volumeSiblings.size() > 1;
    return res;
}

ArchiveFormat FormatDetector::inferCreationFormatFromPath(const std::filesystem::path& path) {
    const std::string lower = toLowerAscii(path.filename().string());
    if (endsWith(lower, ".tar.gz") || endsWith(lower, ".tgz")) return ArchiveFormat::TarGz;
    if (endsWith(lower, ".tar.bz2") || endsWith(lower, ".tbz2") || endsWith(lower, ".tbz")) return ArchiveFormat::TarBz2;
    if (endsWith(lower, ".tar.xz") || endsWith(lower, ".txz")) return ArchiveFormat::TarXz;
    if (endsWith(lower, ".tar.zst") || endsWith(lower, ".tzst") || endsWith(lower, ".tar.zstd")) return ArchiveFormat::TarZst;
    if (endsWith(lower, ".zip")) return ArchiveFormat::Zip;
    if (endsWith(lower, ".7z")) return ArchiveFormat::SevenZip;
    if (endsWith(lower, ".tar")) return ArchiveFormat::Tar;
    if (endsWith(lower, ".gz")) return ArchiveFormat::Gzip;
    if (endsWith(lower, ".bz2")) return ArchiveFormat::Bzip2;
    if (endsWith(lower, ".xz")) return ArchiveFormat::Xz;
    if (endsWith(lower, ".zst") || endsWith(lower, ".zstd")) return ArchiveFormat::Zstd;
    if (endsWith(lower, ".lz4")) return ArchiveFormat::Lz4;
    if (endsWith(lower, ".wim")) return ArchiveFormat::Wim;
    if (endsWith(lower, ".rar")) return ArchiveFormat::Rar5;
    return ArchiveFormat::Unknown;
}

bool FormatDetector::isLikelyArchive(const std::filesystem::path& path) {
    const auto res = detectFile(path);
    return res.format != ArchiveFormat::Unknown;
}

std::vector<std::filesystem::path> FormatDetector::findVolumeSiblings(const std::filesystem::path& path) {
    std::vector<std::filesystem::path> vols;
    std::error_code ec;
    const auto parent = path.parent_path();
    if (parent.empty() || !std::filesystem::exists(parent, ec)) {
        vols.push_back(path);
        return vols;
    }

    const std::string fname = path.filename().string();
    const std::string lower = toLowerAscii(fname);

    // Pattern 1: foo.7z.001 / foo.zip.001 / foo.001
    static const std::regex numericVol(R"(^(.+\.)(\d{3})$)", std::regex::icase);
    // Pattern 2: foo.part01.rar / foo.part1.rar
    static const std::regex partRarVol(R"(^(.+\.part)(\d+)(\.rar)$)", std::regex::icase);
    // Pattern 3: foo.z01 + foo.zip
    static const std::regex zipSplitVol(R"(^(.+)(\.z\d{2}|\.zip)$)", std::regex::icase);

    std::smatch m;
    if (std::regex_match(lower, m, numericVol)) {
        const std::string prefix = m[1].str();
        for (const auto& entry : std::filesystem::directory_iterator(parent, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            const std::string cand = toLowerAscii(entry.path().filename().string());
            std::smatch cm;
            if (std::regex_match(cand, cm, numericVol) && cm[1].str() == prefix) {
                vols.push_back(entry.path());
            }
        }
    } else if (std::regex_match(lower, m, partRarVol)) {
        const std::string prefix = m[1].str();
        for (const auto& entry : std::filesystem::directory_iterator(parent, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            const std::string cand = toLowerAscii(entry.path().filename().string());
            std::smatch cm;
            if (std::regex_match(cand, cm, partRarVol) && cm[1].str() == prefix) {
                vols.push_back(entry.path());
            }
        }
    } else if (std::regex_match(lower, m, zipSplitVol)) {
        const std::string stem = m[1].str();
        bool hasZPart = false;
        std::vector<std::filesystem::path> cands;
        for (const auto& entry : std::filesystem::directory_iterator(parent, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            const std::string cand = toLowerAscii(entry.path().filename().string());
            std::smatch cm;
            if (std::regex_match(cand, cm, zipSplitVol) && cm[1].str() == stem) {
                if (cm[2].str() != ".zip") hasZPart = true;
                cands.push_back(entry.path());
            }
        }
        if (hasZPart) vols = std::move(cands);
    }

    if (vols.empty()) {
        vols.push_back(path);
    } else {
        std::sort(vols.begin(), vols.end());
    }
    return vols;
}

} // namespace catorar
