#pragma once

#include "core/Types.h"
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace catorar {

struct DetectionResult {
    ArchiveFormat format = ArchiveFormat::Unknown;
    ArchiveFormat embeddedFormat = ArchiveFormat::Unknown; // For SFX or TAR.*
    bool detectedBySignature = false;
    bool isMultiVolume = false;
    std::string signatureDescription;
    std::vector<std::filesystem::path> volumeSiblings;
};

class FormatDetector {
public:
    // Inspect file magic bytes (and PE overlay for SFX) plus compound extension hints.
    static DetectionResult detectFile(const std::filesystem::path& path);

    // Inspect an in-memory header buffer (at least 512 bytes recommended).
    static DetectionResult detectBuffer(const uint8_t* data, size_t size, const std::string& filenameHint = {});

    // Infer target archive format for archive creation from output filename.
    static ArchiveFormat inferCreationFormatFromPath(const std::filesystem::path& path);

    // Quick check whether a file is likely a supported archive.
    static bool isLikelyArchive(const std::filesystem::path& path);

    // Find sibling multi-volume parts (.001/.002, .part01.rar/.part02.rar, .z01/.zip, .r00/.rar).
    static std::vector<std::filesystem::path> findVolumeSiblings(const std::filesystem::path& path);
};

} // namespace catorar
