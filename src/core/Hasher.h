#pragma once

#include "core/Types.h"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

namespace catorar {

class Hasher {
public:
    static Result<HashResult> hashFile(
        const std::filesystem::path& path,
        OperationControl* control = nullptr,
        ProgressCallback progress = nullptr);

    static HashResult hashBuffer(const uint8_t* data, size_t size);
    static uint32_t crc32Buffer(const uint8_t* data, size_t size, uint32_t seed = 0);
    static std::string toHex(uint32_t value);
    static std::string toHex(const uint8_t* bytes, size_t len);
};

} // namespace catorar
