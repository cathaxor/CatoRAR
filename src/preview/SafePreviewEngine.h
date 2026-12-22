#pragma once

#include "core/Types.h"
#include <cstdint>
#include <string>
#include <vector>

namespace catorar {

enum class PreviewKind {
    Empty = 0,
    PlainText,
    SourceCode,
    Json,
    Xml,
    Markdown,
    Image,
    BinaryHex
};

struct PreviewPayload {
    PreviewKind kind = PreviewKind::Empty;
    std::string filename;
    std::string mimeHint;
    uint64_t totalSize = 0;
    bool truncated = false;
    std::string textContent;
    std::string hexDump;
    std::vector<uint8_t> rawImageBytes;
    HashResult hashes;
};

class SafePreviewEngine {
public:
    static constexpr uint64_t kDefaultMaxPreviewBytes = 2ULL * 1024 * 1024; // 2 MiB safe cap
    static PreviewPayload buildPreview(const std::string& filename,
                                       const std::vector<uint8_t>& bytes,
                                       uint64_t originalSize = 0);
    static std::string formatHexDump(const uint8_t* data, size_t size, size_t maxBytes = 4096);
};

} // namespace catorar
