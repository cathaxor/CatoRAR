#include "core/Hasher.h"

#include <zlib.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#endif

#include <algorithm>
#include <array>
#include <cstdio>
#include <fstream>
#include <vector>

namespace catorar {

namespace {

class Sha256Cng {
public:
    Sha256Cng() {
#ifdef _WIN32
        if (BCRYPT_SUCCESS(::BCryptOpenAlgorithmProvider(&alg_, BCRYPT_SHA256_ALGORITHM, nullptr, 0))) {
            DWORD objLen = 0, cbData = 0;
            if (BCRYPT_SUCCESS(::BCryptGetProperty(alg_, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objLen), sizeof(objLen), &cbData, 0))) {
                hashObj_.resize(objLen);
                if (BCRYPT_SUCCESS(::BCryptCreateHash(alg_, &hash_, hashObj_.data(), static_cast<ULONG>(hashObj_.size()), nullptr, 0, 0))) {
                    ok_ = true;
                }
            }
        }
#endif
    }

    ~Sha256Cng() {
#ifdef _WIN32
        if (hash_) ::BCryptDestroyHash(hash_);
        if (alg_) ::BCryptCloseAlgorithmProvider(alg_, 0);
#endif
    }

    bool valid() const { return ok_; }

    bool update(const uint8_t* data, size_t len) {
#ifdef _WIN32
        if (!ok_) return false;
        size_t off = 0;
        while (off < len) {
            const ULONG chunk = static_cast<ULONG>(std::min<size_t>(len - off, 0x40000000ULL));
            if (!BCRYPT_SUCCESS(::BCryptHashData(hash_, const_cast<PUCHAR>(data + off), chunk, 0))) {
                return false;
            }
            off += chunk;
        }
        return true;
#else
        (void)data; (void)len;
        return false;
#endif
    }

    bool finalize(std::array<uint8_t, 32>& out) {
#ifdef _WIN32
        if (!ok_) return false;
        return BCRYPT_SUCCESS(::BCryptFinishHash(hash_, out.data(), static_cast<ULONG>(out.size()), 0));
#else
        (void)out;
        return false;
#endif
    }

private:
#ifdef _WIN32
    BCRYPT_ALG_HANDLE alg_ = nullptr;
    BCRYPT_HASH_HANDLE hash_ = nullptr;
    std::vector<uint8_t> hashObj_;
#endif
    bool ok_ = false;
};

} // namespace

uint32_t Hasher::crc32Buffer(const uint8_t* data, size_t size, uint32_t seed) {
    uLong crc = seed;
    size_t offset = 0;
    while (offset < size) {
        const uInt chunk = static_cast<uInt>(std::min<size_t>(size - offset, 0x40000000ULL));
        crc = ::crc32(crc, data + offset, chunk);
        offset += chunk;
    }
    return static_cast<uint32_t>(crc);
}

std::string Hasher::toHex(uint32_t value) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%08X", value);
    return std::string(buf);
}

std::string Hasher::toHex(const uint8_t* bytes, size_t len) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out.push_back(kHex[(bytes[i] >> 4) & 0xF]);
        out.push_back(kHex[bytes[i] & 0xF]);
    }
    return out;
}

HashResult Hasher::hashBuffer(const uint8_t* data, size_t size) {
    HashResult res;
    res.bytesProcessed = size;
    res.crc32 = crc32Buffer(data, size);
    res.crc32Hex = toHex(res.crc32);

    Sha256Cng sha;
    std::array<uint8_t, 32> digest{};
    if (sha.valid() && sha.update(data, size) && sha.finalize(digest)) {
        res.sha256Hex = toHex(digest.data(), digest.size());
    }
    return res;
}

Result<HashResult> Hasher::hashFile(
    const std::filesystem::path& path,
    OperationControl* control,
    ProgressCallback progress) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        return Result<HashResult>::failure(1, "File does not exist or is not a regular file", path.string());
    }
    const uint64_t totalBytes = std::filesystem::file_size(path, ec);

    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return Result<HashResult>::failure(2, "Failed to open file for hashing", path.string());
    }

    Sha256Cng sha;
    if (!sha.valid()) {
        return Result<HashResult>::failure(3, "Failed to initialize Windows CNG SHA-256 provider");
    }

    constexpr size_t kBufSize = 256 * 1024;
    std::vector<uint8_t> buf(kBufSize);
    uint32_t crc = 0;
    uint64_t done = 0;
    const auto t0 = std::chrono::steady_clock::now();

    while (in) {
        if (control && !control->waitIfPaused()) {
            return Result<HashResult>::failure(4, "Hashing cancelled");
        }
        in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
        const auto got = static_cast<size_t>(in.gcount());
        if (got == 0) break;

        crc = crc32Buffer(buf.data(), got, crc);
        if (!sha.update(buf.data(), got)) {
            return Result<HashResult>::failure(5, "SHA-256 update failed");
        }
        done += got;

        if (progress) {
            ProgressSnapshot snap;
            snap.currentItem = path.filename().string();
            snap.currentFileBytesDone = done;
            snap.currentFileBytesTotal = totalBytes;
            snap.totalBytesDone = done;
            snap.totalBytesExpected = totalBytes;
            snap.filesProcessed = 0;
            snap.totalFiles = 1;
            const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            snap.elapsedSeconds = elapsed;
            snap.averageSpeedBytesPerSec = elapsed > 0.001 ? static_cast<double>(done) / elapsed : 0.0;
            snap.currentSpeedBytesPerSec = snap.averageSpeedBytesPerSec;
            snap.statusText = "Calculating CRC32 & SHA-256...";
            snap.supportsPause = true;
            progress(snap);
        }
    }

    std::array<uint8_t, 32> digest{};
    if (!sha.finalize(digest)) {
        return Result<HashResult>::failure(6, "SHA-256 finalization failed");
    }

    HashResult out;
    out.crc32 = crc;
    out.crc32Hex = toHex(crc);
    out.sha256Hex = toHex(digest.data(), digest.size());
    out.bytesProcessed = done;
    return Result<HashResult>::success(std::move(out));
}

} // namespace catorar
