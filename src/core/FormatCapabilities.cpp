#include "core/FormatCapabilities.h"
#include <algorithm>
#include <cctype>

namespace catorar {

namespace {

std::vector<FormatCapability> buildMatrix(bool has7z) {
    using F = ArchiveFormat;
    using M = CompressionMethod;
    using E = EncryptionMethod;

    std::vector<FormatCapability> list = {
        {F::Zip, "zip", "ZIP Archive", {".zip"},
         true, true, true, true,
         true, false, true, has7z, has7z, false, true,
         has7z ? std::vector<M>{M::Deflate, M::Deflate64, M::Lzma, M::Bzip2, M::Copy}
               : std::vector<M>{M::Deflate, M::Copy},
         has7z ? std::vector<E>{E::None, E::Aes256, E::ZipCrypto}
               : std::vector<E>{E::None, E::ZipCrypto},
         has7z ? "7-Zip / libarchive" : "libarchive",
         "Full read/write/update; AES-256 encryption via 7-Zip backend."},

        {F::Zipx, "zipx", "ZIPX Extended ZIP", {".zipx"},
         true, true, false, false,
         false, false, true, has7z, false, false, true,
         {M::Deflate, M::Lzma, M::Bzip2, M::Ppmd, M::Zstd},
         {E::None, E::Aes256, E::ZipCrypto},
         has7z ? "7-Zip / libarchive" : "libarchive",
         "Read, extract, and integrity test supported."},

        {F::SevenZip, "7z", "7-Zip Archive", {".7z"},
         true, true, true, has7z,
         has7z, has7z, true, has7z, has7z, has7z, false,
         has7z ? std::vector<M>{M::Lzma2, M::Lzma, M::Ppmd, M::Bzip2, M::Deflate, M::Copy}
               : std::vector<M>{M::Lzma2, M::Lzma, M::Bzip2, M::Deflate, M::Copy},
         has7z ? std::vector<E>{E::None, E::Aes256}
               : std::vector<E>{E::None},
         has7z ? "7-Zip / libarchive" : "libarchive",
         has7z ? "Full 7Z creation, solid blocks, AES-256 + header encryption, and multi-volume."
               : "Basic 7Z read/write via libarchive; install 7z.dll for encryption and multi-volume."},

        {F::Rar, "rar", "RAR Archive (v4)", {".rar"},
         true, true, false, false,
         false, false, true, true, false, true, true,
         {}, {E::None},
         has7z ? "7-Zip / libarchive" : "libarchive",
         "Extraction and testing only. RAR creation is disabled (proprietary algorithm)."},

        {F::Rar5, "rar5", "RAR5 Archive", {".rar"},
         true, true, false, false,
         false, false, true, true, false, true, true,
         {}, {E::None},
         has7z ? "7-Zip / libarchive" : "libarchive",
         "Extraction and testing only. RAR5 creation is disabled (proprietary algorithm)."},

        {F::Tar, "tar", "TAR Tape Archive", {".tar"},
         true, true, true, true,
         false, false, true, false, false, false, false,
         {M::Copy}, {E::None},
         "libarchive", "POSIX pax/ustar archive creation, extraction, and verified rebuild updates."},

        {F::TarGz, "tar.gz", "TAR + GZIP", {".tar.gz", ".tgz"},
         true, true, true, true,
         false, false, true, false, false, true, false,
         {M::Deflate}, {E::None},
         "libarchive", "Streaming GZIP-compressed TAR archive."},

        {F::TarBz2, "tar.bz2", "TAR + BZIP2", {".tar.bz2", ".tbz2", ".tbz"},
         true, true, true, true,
         false, false, true, false, false, true, false,
         {M::Bzip2}, {E::None},
         "libarchive", "Streaming BZIP2-compressed TAR archive."},

        {F::TarXz, "tar.xz", "TAR + XZ (LZMA2)", {".tar.xz", ".txz"},
         true, true, true, true,
         false, false, true, false, false, true, false,
         {M::Lzma2}, {E::None},
         "libarchive", "Streaming XZ/LZMA2-compressed TAR archive."},

        {F::TarZst, "tar.zst", "TAR + Zstandard", {".tar.zst", ".tzst"},
         true, true, true, true,
         false, false, true, false, false, true, false,
         {M::Zstd}, {E::None},
         "libarchive", "High-speed multithreaded Zstandard-compressed TAR archive."},

        {F::Gzip, "gz", "GZIP Compressed File", {".gz"},
         true, true, true, false,
         false, false, true, false, false, false, false,
         {M::Deflate}, {E::None},
         "libarchive", "Single-file GZIP compression and decompression."},

        {F::Bzip2, "bz2", "BZIP2 Compressed File", {".bz2"},
         true, true, true, false,
         false, false, true, false, false, false, false,
         {M::Bzip2}, {E::None},
         "libarchive", "Single-file BZIP2 compression and decompression."},

        {F::Xz, "xz", "XZ Compressed File", {".xz"},
         true, true, true, false,
         false, false, true, false, false, false, false,
         {M::Lzma2}, {E::None},
         "libarchive", "Single-file XZ (LZMA2) compression and decompression."},

        {F::Zstd, "zst", "Zstandard Compressed File", {".zst", ".zstd"},
         true, true, true, false,
         false, false, true, false, false, false, false,
         {M::Zstd}, {E::None},
         "libarchive", "Single-file Zstandard compression and decompression."},

        {F::Lz4, "lz4", "LZ4 Compressed File", {".lz4"},
         true, true, true, false,
         false, false, true, false, false, false, false,
         {M::Lz4}, {E::None},
         "libarchive", "Single-file ultra-fast LZ4 frame compression and decompression."},

        {F::Iso, "iso", "ISO 9660 Disc Image", {".iso"},
         true, true, false, false,
         false, false, true, false, false, false, false,
         {}, {E::None},
         has7z ? "7-Zip / libarchive" : "libarchive", "Read-only disc image browsing and extraction."},

        {F::Cab, "cab", "Microsoft Cabinet", {".cab"},
         true, true, false, false,
         false, false, true, has7z, false, false, false,
         {}, {E::None},
         has7z ? "7-Zip / libarchive" : "libarchive", "Read and extract Windows Cabinet archives."},

        {F::Arj, "arj", "ARJ Archive", {".arj"},
         has7z, has7z, false, false,
         false, false, has7z, has7z, false, false, false,
         {}, {E::None},
         "7-Zip", has7z ? "Read and extract via 7-Zip backend." : "Requires 7z.dll."},

        {F::Lzh, "lzh", "LZH Archive", {".lzh"},
         true, true, false, false,
         false, false, true, false, false, false, false,
         {}, {E::None},
         has7z ? "7-Zip / libarchive" : "libarchive", "Read and extract LZH archives."},

        {F::Lha, "lha", "LHA Archive", {".lha"},
         true, true, false, false,
         false, false, true, false, false, false, false,
         {}, {E::None},
         has7z ? "7-Zip / libarchive" : "libarchive", "Read and extract LHA archives."},

        {F::Cpio, "cpio", "CPIO Archive", {".cpio"},
         true, true, false, false,
         false, false, true, false, false, false, false,
         {}, {E::None},
         "libarchive", "Read and extract CPIO archives."},

        {F::Rpm, "rpm", "RPM Package", {".rpm"},
         true, true, false, false,
         false, false, true, false, false, false, false,
         {}, {E::None},
         has7z ? "7-Zip / libarchive" : "libarchive", "Read and extract Linux RPM packages."},

        {F::Deb, "deb", "Debian Package", {".deb"},
         true, true, false, false,
         false, false, true, false, false, false, false,
         {}, {E::None},
         has7z ? "7-Zip / libarchive" : "libarchive", "Read and extract Debian .deb packages."},

        {F::Wim, "wim", "Windows Imaging Format", {".wim", ".esd", ".swm"},
         has7z, has7z, has7z, false,
         false, false, has7z, has7z, false, false, false,
         {}, {E::None},
         "7-Zip", has7z ? "Read, extract, and create WIM via 7-Zip backend." : "Requires 7z.dll."},

        {F::Dmg, "dmg", "Apple Disk Image", {".dmg"},
         has7z, has7z, false, false,
         false, false, has7z, false, false, false, false,
         {}, {E::None},
         "7-Zip", has7z ? "Read and extract unencrypted DMG images via 7-Zip backend." : "Requires 7z.dll."},

        {F::Vhd, "vhd", "Virtual Hard Disk (VHD)", {".vhd"},
         has7z, has7z, false, false,
         false, false, has7z, false, false, false, false,
         {}, {E::None},
         "7-Zip", has7z ? "Read and extract VHD disk images via 7-Zip backend." : "Requires 7z.dll."},

        {F::Vhdx, "vhdx", "Hyper-V Virtual Disk (VHDX)", {".vhdx"},
         has7z, has7z, false, false,
         false, false, has7z, false, false, false, false,
         {}, {E::None},
         "7-Zip", has7z ? "Read and extract VHDX disk images via 7-Zip backend." : "Requires 7z.dll."},

        {F::Udf, "udf", "UDF Optical Disc Image", {".udf"},
         has7z, has7z, false, false,
         false, false, has7z, false, false, false, false,
         {}, {E::None},
         "7-Zip", has7z ? "Read and extract UDF images via 7-Zip backend." : "Requires 7z.dll."},

        {F::Xar, "xar", "XAR Archive", {".xar", ".pkg"},
         true, true, false, false,
         false, false, true, false, false, false, false,
         {}, {E::None},
         has7z ? "7-Zip / libarchive" : "libarchive", "Read and extract XAR / macOS pkg containers."},

        {F::Apk, "apk", "Android Package (APK)", {".apk"},
         true, true, false, false,
         false, false, true, false, false, false, false,
         {}, {E::None},
         has7z ? "7-Zip / libarchive" : "libarchive", "ZIP-based Android package inspection and extraction."},

        {F::Jar, "jar", "Java Archive (JAR)", {".jar"},
         true, true, false, false,
         false, false, true, false, false, false, false,
         {}, {E::None},
         has7z ? "7-Zip / libarchive" : "libarchive", "ZIP-based Java archive inspection and extraction."},

        {F::War, "war", "Web Application Archive (WAR)", {".war"},
         true, true, false, false,
         false, false, true, false, false, false, false,
         {}, {E::None},
         has7z ? "7-Zip / libarchive" : "libarchive", "ZIP-based Java WAR inspection and extraction."},

        {F::Ear, "ear", "Enterprise Archive (EAR)", {".ear"},
         true, true, false, false,
         false, false, true, false, false, false, false,
         {}, {E::None},
         has7z ? "7-Zip / libarchive" : "libarchive", "ZIP-based Java EAR inspection and extraction."},

        {F::Sfx, "sfx", "Self-Extracting Archive (SFX)", {".exe"},
         has7z, has7z, false, false,
         false, false, has7z, false, false, false, false,
         {}, {E::None},
         "7-Zip", has7z ? "Inspect and extract embedded 7Z/ZIP/RAR5 payloads from PE SFX archives without executing." : "Requires 7z.dll."}
    };
    return list;
}

} // namespace

const std::vector<FormatCapability>& FormatCapabilities::all(bool sevenZipAvailable) {
    static const auto with7z = buildMatrix(true);
    static const auto without7z = buildMatrix(false);
    return sevenZipAvailable ? with7z : without7z;
}

const FormatCapability* FormatCapabilities::find(ArchiveFormat fmt, bool sevenZipAvailable) {
    const auto& items = all(sevenZipAvailable);
    for (const auto& c : items) {
        if (c.format == fmt) return &c;
    }
    return nullptr;
}

const FormatCapability* FormatCapabilities::findById(const std::string& id, bool sevenZipAvailable) {
    std::string lower = id;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const auto& items = all(sevenZipAvailable);
    for (const auto& c : items) {
        if (c.id == lower) return &c;
        for (const auto& ext : c.extensions) {
            if (ext == lower || ext == "." + lower) return &c;
        }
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
        case CompressionMethod::Default: return "Default";
        case CompressionMethod::Copy: return "Store (Copy)";
        case CompressionMethod::Deflate: return "Deflate";
        case CompressionMethod::Deflate64: return "Deflate64";
        case CompressionMethod::Lzma: return "LZMA";
        case CompressionMethod::Lzma2: return "LZMA2";
        case CompressionMethod::Ppmd: return "PPMd";
        case CompressionMethod::Bzip2: return "BZip2";
        case CompressionMethod::Zstd: return "Zstandard";
        case CompressionMethod::Lz4: return "LZ4";
    }
    return "Default";
}

std::string FormatCapabilities::levelDisplayName(CompressionLevel l) {
    switch (l) {
        case CompressionLevel::Store: return "Store";
        case CompressionLevel::Fastest: return "Fastest";
        case CompressionLevel::Fast: return "Fast";
        case CompressionLevel::Normal: return "Normal";
        case CompressionLevel::Maximum: return "Maximum";
        case CompressionLevel::Ultra: return "Ultra";
    }
    return "Normal";
}

std::string FormatCapabilities::encryptionDisplayName(EncryptionMethod e) {
    switch (e) {
        case EncryptionMethod::None: return "None";
        case EncryptionMethod::Aes256: return "AES-256";
        case EncryptionMethod::ZipCrypto: return "ZipCrypto (Legacy)";
    }
    return "None";
}

} // namespace catorar
