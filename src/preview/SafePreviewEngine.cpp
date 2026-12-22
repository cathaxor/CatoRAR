#include "preview/SafePreviewEngine.h"
#include "core/Hasher.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <sstream>

namespace catorar {

namespace {

std::string lowerExtension(const std::string& filename) {
    auto dot = filename.find_last_of('.');
    if (dot == std::string::npos) return {};
    std::string ext = filename.substr(dot);
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

bool looksLikeText(const std::vector<uint8_t>& bytes) {
    if (bytes.empty()) return true;
    const size_t checkLen = std::min<size_t>(bytes.size(), 8192);
    size_t suspicious = 0;
    for (size_t i = 0; i < checkLen; ++i) {
        const uint8_t b = bytes[i];
        if (b == 0) return false;
        if (b < 0x09 || (b > 0x0D && b < 0x20)) suspicious++;
    }
    return suspicious * 20 < checkLen;
}

bool looksLikeImage(const std::string& ext, const std::vector<uint8_t>& bytes) {
    if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" ||
        ext == ".gif" || ext == ".webp" || ext == ".ico" || ext == ".svg") {
        return true;
    }
    if (bytes.size() >= 8 && bytes[0] == 0x89 && bytes[1] == 0x50 && bytes[2] == 0x4E && bytes[3] == 0x47) return true;
    if (bytes.size() >= 3 && bytes[0] == 0xFF && bytes[1] == 0xD8 && bytes[2] == 0xFF) return true;
    return false;
}

} // namespace

std::string SafePreviewEngine::formatHexDump(const uint8_t* data, size_t size, size_t maxBytes) {
    const size_t n = std::min(size, maxBytes);
    std::ostringstream oss;
    char line[128];
    for (size_t off = 0; off < n; off += 16) {
        int pos = std::snprintf(line, sizeof(line), "%08zX  ", off);
        for (size_t i = 0; i < 16; ++i) {
            if (off + i < n) {
                pos += std::snprintf(line + pos, sizeof(line) - pos, "%02X ", data[off + i]);
            } else {
                pos += std::snprintf(line + pos, sizeof(line) - pos, "   ");
            }
            if (i == 7) pos += std::snprintf(line + pos, sizeof(line) - pos, " ");
        }
        pos += std::snprintf(line + pos, sizeof(line) - pos, " |");
        for (size_t i = 0; i < 16 && off + i < n; ++i) {
            const uint8_t c = data[off + i];
            line[pos++] = (c >= 0x20 && c < 0x7F) ? static_cast<char>(c) : '.';
        }
        line[pos++] = '|';
        line[pos++] = '\n';
        line[pos] = '\0';
        oss << line;
    }
    if (size > maxBytes) {
        oss << "... (" << (size - maxBytes) << " additional bytes omitted from hex preview)\n";
    }
    return oss.str();
}

PreviewPayload SafePreviewEngine::buildPreview(const std::string& filename,
                                               const std::vector<uint8_t>& bytes,
                                               uint64_t originalSize) {
    PreviewPayload p;
    p.filename = filename;
    p.totalSize = originalSize > 0 ? originalSize : bytes.size();
    p.truncated = (originalSize > bytes.size());
    p.hashes = Hasher::hashBuffer(bytes.data(), bytes.size());
    p.hexDump = formatHexDump(bytes.data(), bytes.size());

    const std::string ext = lowerExtension(filename);
    if (looksLikeImage(ext, bytes)) {
        p.kind = PreviewKind::Image;
        p.mimeHint = "image/" + (ext.size() > 1 ? ext.substr(1) : "unknown");
        p.rawImageBytes = bytes;
        return p;
    }

    if (looksLikeText(bytes)) {
        const size_t textCap = std::min<size_t>(bytes.size(), 512 * 1024);
        p.textContent.assign(reinterpret_cast<const char*>(bytes.data()), textCap);
        if (ext == ".json") {
            p.kind = PreviewKind::Json;
            p.mimeHint = "application/json";
        } else if (ext == ".xml" || ext == ".svg" || ext == ".html" || ext == ".htm" || ext == ".ui" || ext == ".csproj") {
            p.kind = PreviewKind::Xml;
            p.mimeHint = "application/xml";
        } else if (ext == ".md" || ext == ".markdown") {
            p.kind = PreviewKind::Markdown;
            p.mimeHint = "text/markdown";
        } else if (ext == ".c" || ext == ".cc" || ext == ".cpp" || ext == ".h" || ext == ".hpp" ||
                   ext == ".py" || ext == ".rs" || ext == ".js" || ext == ".ts" || ext == ".java" ||
                   ext == ".cs" || ext == ".go" || ext == ".cmake" || ext == ".ps1" || ext == ".sh" ||
                   ext == ".css" || ext == ".qss" || ext == ".sql" || ext == ".yaml" || ext == ".yml" ||
                   ext == ".toml" || ext == ".ini") {
            p.kind = PreviewKind::SourceCode;
            p.mimeHint = "text/x-source";
        } else {
            p.kind = PreviewKind::PlainText;
            p.mimeHint = "text/plain";
        }
        return p;
    }

    p.kind = PreviewKind::BinaryHex;
    p.mimeHint = "application/octet-stream";
    return p;
}

} // namespace catorar
