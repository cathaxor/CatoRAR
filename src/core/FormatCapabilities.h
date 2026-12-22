#pragma once

#include "core/Types.h"
#include <string>
#include <vector>

namespace catorar {

struct FormatCapability {
    ArchiveFormat format = ArchiveFormat::Unknown;
    std::string id;
    std::string displayName;
    std::vector<std::string> extensions;
    bool canOpen = false;
    bool canExtract = false;
    bool canCreate = false;
    bool canUpdate = false;
    bool canEncrypt = false;
    bool canEncryptHeaders = false;
    bool canTest = false;
    bool supportsMultiVolumeRead = false;
    bool supportsMultiVolumeWrite = false;
    bool supportsSolid = false;
    bool supportsComments = false;
    std::vector<CompressionMethod> supportedMethods;
    std::vector<EncryptionMethod> supportedEncryptions;
    std::string preferredBackend; // "7-Zip", "libarchive", or "7-Zip / libarchive"
    std::string notes;
};

class FormatCapabilities {
public:
    static const std::vector<FormatCapability>& all(bool sevenZipAvailable = true);
    static const FormatCapability* find(ArchiveFormat fmt, bool sevenZipAvailable = true);
    static const FormatCapability* findById(const std::string& id, bool sevenZipAvailable = true);
    static std::string formatDisplayName(ArchiveFormat fmt);
    static std::string formatId(ArchiveFormat fmt);
    static std::string methodDisplayName(CompressionMethod m);
    static std::string levelDisplayName(CompressionLevel l);
    static std::string encryptionDisplayName(EncryptionMethod e);
};

} // namespace catorar
