#include "archive/ArchiveEngine.h"
#include "core/FormatCapabilities.h"
#include "core/FormatDetector.h"
#include "core/Hasher.h"
#include "core/Types.h"
#include "security/ExtractionGuard.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#endif

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace catorar;

namespace {

std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    return out;
}

std::string wideToUtf8(const std::wstring& ws) {
    if (ws.empty()) return {};
#ifdef _WIN32
    int len = ::WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), out.data(), len, nullptr, nullptr);
    return out;
#else
    return {};
#endif
}

std::filesystem::path utf8ToPath(const std::string& s) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

std::string pathToUtf8(const std::filesystem::path& p) {
    auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::optional<std::string> promptPasswordMasked(const std::string& archiveName, bool retry) {
    std::cerr << (retry ? "Incorrect password. Retry password for " : "Enter password for ")
              << archiveName << ": " << std::flush;
#ifdef _WIN32
    HANDLE hIn = ::GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    bool restored = false;
    if (::GetConsoleMode(hIn, &mode)) {
        ::SetConsoleMode(hIn, mode & ~ENABLE_ECHO_INPUT);
        restored = true;
    }
    std::string pass;
    std::getline(std::cin, pass);
    if (restored) ::SetConsoleMode(hIn, mode);
    std::cerr << "\n";
    if (pass.empty()) return std::nullopt;
    return pass;
#else
    std::string pass;
    std::getline(std::cin, pass);
    return pass.empty() ? std::nullopt : std::optional<std::string>(pass);
#endif
}

void printHelp() {
    std::cout
        << "CatoRAR CLI " << kAppVersion << " (" << kAppDeveloper << " - " << kAppWebsite << ")\n"
        << "Usage:\n"
        << "  catorar-cli <command> [options] [arguments]\n\n"
        << "Commands:\n"
        << "  add <archive> <files...>       Create archive (ZIP, 7Z, TAR, TAR.GZ/BZ2/XZ/ZST, GZ/BZ2/XZ/ZST/LZ4)\n"
        << "  extract <archive>              Extract archive safely with Zip Slip & bomb protection\n"
        << "  list <archive>                 List archive entries\n"
        << "  test <archive>                 Verify archive integrity & CRCs\n"
        << "  info <archive>                 Show detailed archive metadata & format detection\n"
        << "  hash <file>                    Calculate CRC32 and SHA-256 hashes\n"
        << "  convert <src> <dst>            Convert an archive to another writable format\n"
        << "  benchmark                      Run multithreaded compression/decompression benchmark\n"
        << "  formats                        Display supported format capability matrix\n\n"
        << "Common Options:\n"
        << "  -o, --output <dir>             Output directory for extract\n"
        << "  -p, --password <pass>          Archive password (or --ask-password for masked prompt)\n"
        << "  --ask-password                 Prompt securely for password without console echo\n"
        << "  -l, --level <0-9>              Compression level (0=Store,1=Fastest,3=Fast,5=Normal,7=Max,9=Ultra)\n"
        << "  -m, --method <name>            Method: copy,deflate,deflate64,lzma,lzma2,ppmd,bzip2,zstd,lz4\n"
        << "  --encrypt <aes256|zipcrypto>   Encryption algorithm for created archive\n"
        << "  --encrypt-headers              Encrypt 7Z filenames/headers\n"
        << "  -v, --volume <bytes>           Split output into multi-volume parts\n"
        << "  -t, --threads <n>              CPU thread count\n"
        << "  --overwrite <all|skip|rename|older>  Overwrite policy for extract\n"
        << "  --flat                         Extract without preserving directory structure\n"
        << "  --test-after                   Verify archive integrity immediately after creation\n"
        << "  --json                         Emit structured JSON output\n"
        << "  -h, --help                     Show this help\n"
        << "  --version                      Show version and backend information\n\n"
        << "Exit codes: 0=OK, 1=Usage, 2=Open/IO Error, 3=Archive/Integrity Error, 4=Security Blocked, 5=Cancelled\n";
}

int exitCodeFromError(const Error& err) {
    if (err.ok()) return 0;
    if (err.code >= 4030 && err.code <= 4039) return 4;
    if (err.code == 2099 || err.code == 3099 || err.code == 2299 || err.code == 4099) return 5;
    if (err.code == 1000 || err.code == 2001 || err.code == 2004 || err.code == 3004) return 2;
    return 3;
}

CompressionLevel parseLevel(const std::string& s) {
    if (s == "0" || s == "store") return CompressionLevel::Store;
    if (s == "1" || s == "fastest") return CompressionLevel::Fastest;
    if (s == "3" || s == "fast") return CompressionLevel::Fast;
    if (s == "7" || s == "max" || s == "maximum") return CompressionLevel::Maximum;
    if (s == "9" || s == "ultra") return CompressionLevel::Ultra;
    return CompressionLevel::Normal;
}

CompressionMethod parseMethod(const std::string& s) {
    if (s == "copy" || s == "store") return CompressionMethod::Copy;
    if (s == "deflate") return CompressionMethod::Deflate;
    if (s == "deflate64") return CompressionMethod::Deflate64;
    if (s == "lzma") return CompressionMethod::Lzma;
    if (s == "lzma2") return CompressionMethod::Lzma2;
    if (s == "ppmd") return CompressionMethod::Ppmd;
    if (s == "bzip2") return CompressionMethod::Bzip2;
    if (s == "zstd") return CompressionMethod::Zstd;
    if (s == "lz4") return CompressionMethod::Lz4;
    return CompressionMethod::Default;
}

} // namespace

int main(int argc, char** argv) {
    ExtractionGuard::hardenProcessDllSearchOrder();
#ifdef _WIN32
    ::SetConsoleOutputCP(CP_UTF8);
    ::SetConsoleCP(CP_UTF8);
    int wargc = 0;
    LPWSTR* wargv = ::CommandLineToArgvW(::GetCommandLineW(), &wargc);
    std::vector<std::string> args;
    if (wargv && wargc > 0) {
        for (int i = 1; i < wargc; ++i) args.push_back(wideToUtf8(wargv[i]));
        ::LocalFree(wargv);
    } else {
        for (int i = 1; i < argc; ++i) args.emplace_back(argv[i]);
    }
#else
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) args.emplace_back(argv[i]);
#endif

    if (args.empty() || args[0] == "-h" || args[0] == "--help" || args[0] == "help") {
        printHelp();
        return 0;
    }

    ArchiveEngine engine;

    if (args[0] == "--version" || args[0] == "version") {
        bool json = std::find(args.begin(), args.end(), "--json") != args.end();
        auto statuses = engine.backendStatuses();
        if (json) {
            std::cout << "{\"app\":\"" << kAppName << "\",\"version\":\"" << kAppVersion
                      << "\",\"developer\":\"" << kAppDeveloper << "\",\"backends\":[";
            for (size_t i = 0; i < statuses.size(); ++i) {
                if (i > 0) std::cout << ",";
                std::cout << "{\"name\":\"" << jsonEscape(statuses[i].name)
                          << "\",\"version\":\"" << jsonEscape(statuses[i].version)
                          << "\",\"available\":" << (statuses[i].available ? "true" : "false") << "}";
            }
            std::cout << "]}\n";
        } else {
            std::cout << kAppName << " CLI " << kAppVersion << " by " << kAppDeveloper << "\n";
            for (const auto& b : statuses) {
                std::cout << "  - " << b.name << ": " << (b.available ? b.version : "unavailable") << "\n";
            }
        }
        return 0;
    }

    const std::string cmd = args[0];
    bool jsonOut = false;
    bool askPass = false;
    bool encryptHeaders = false;
    bool flatExtract = false;
    bool testAfter = false;
    std::string outputDir;
    std::string password;
    std::string levelStr = "5";
    std::string methodStr;
    std::string encryptStr;
    std::string overwriteStr = "all";
    uint64_t splitVolBytes = 0;
    uint32_t threads = 0;
    std::vector<std::string> pos;

    for (size_t i = 1; i < args.size(); ++i) {
        const auto& a = args[i];
        if (a == "--json") jsonOut = true;
        else if (a == "--ask-password") askPass = true;
        else if (a == "--encrypt-headers") encryptHeaders = true;
        else if (a == "--flat") flatExtract = true;
        else if (a == "--test-after") testAfter = true;
        else if ((a == "-o" || a == "--output") && i + 1 < args.size()) outputDir = args[++i];
        else if ((a == "-p" || a == "--password") && i + 1 < args.size()) password = args[++i];
        else if ((a == "-l" || a == "--level") && i + 1 < args.size()) levelStr = args[++i];
        else if ((a == "-m" || a == "--method") && i + 1 < args.size()) methodStr = args[++i];
        else if (a == "--encrypt" && i + 1 < args.size()) encryptStr = args[++i];
        else if (a == "--overwrite" && i + 1 < args.size()) overwriteStr = args[++i];
        else if ((a == "-v" || a == "--volume") && i + 1 < args.size()) splitVolBytes = std::stoull(args[++i]);
        else if ((a == "-t" || a == "--threads") && i + 1 < args.size()) threads = static_cast<uint32_t>(std::stoul(args[++i]));
        else pos.push_back(a);
    }

    if (askPass && password.empty()) {
        auto p = promptPasswordMasked(pos.empty() ? "archive" : pos[0], false);
        if (p.has_value()) password = *p;
    }

    PasswordCallback passCb = askPass ? PasswordCallback(promptPasswordMasked) : nullptr;

    if (cmd == "formats") {
        const auto& caps = engine.formatCapabilities();
        if (jsonOut) {
            std::cout << "[";
            for (size_t i = 0; i < caps.size(); ++i) {
                const auto& c = caps[i];
                if (i > 0) std::cout << ",";
                std::cout << "{\"id\":\"" << c.id << "\",\"name\":\"" << jsonEscape(c.displayName)
                          << "\",\"open\":" << (c.canOpen ? "true" : "false")
                          << ",\"extract\":" << (c.canExtract ? "true" : "false")
                          << ",\"create\":" << (c.canCreate ? "true" : "false")
                          << ",\"update\":" << (c.canUpdate ? "true" : "false")
                          << ",\"encrypt\":" << (c.canEncrypt ? "true" : "false")
                          << ",\"test\":" << (c.canTest ? "true" : "false")
                          << ",\"backend\":\"" << jsonEscape(c.preferredBackend) << "\"}";
            }
            std::cout << "]\n";
        } else {
            std::cout << std::left << std::setw(10) << "Format" << std::setw(28) << "Description"
                      << std::setw(7) << "Open" << std::setw(9) << "Extract"
                      << std::setw(8) << "Create" << std::setw(9) << "Encrypt" << "Backend\n";
            std::cout << std::string(86, '-') << "\n";
            for (const auto& c : caps) {
                std::cout << std::left << std::setw(10) << c.id << std::setw(28) << c.displayName
                          << std::setw(7) << (c.canOpen ? "Yes" : "No")
                          << std::setw(9) << (c.canExtract ? "Yes" : "No")
                          << std::setw(8) << (c.canCreate ? "Yes" : "No")
                          << std::setw(9) << (c.canEncrypt ? "Yes" : "No")
                          << c.preferredBackend << "\n";
            }
        }
        return 0;
    }

    if (cmd == "list") {
        if (pos.empty()) {
            std::cerr << "Error: list requires <archive>\n";
            return 1;
        }
        auto res = engine.openAndList(utf8ToPath(pos[0]), password, passCb);
        if (!res.ok()) {
            if (jsonOut) {
                std::cout << "{\"ok\":false,\"error\":\"" << jsonEscape(res.error.message)
                          << "\",\"detail\":\"" << jsonEscape(res.error.detail) << "\"}\n";
            } else {
                std::cerr << "Error: " << res.error.message << (res.error.detail.empty() ? "" : (" (" + res.error.detail + ")")) << "\n";
            }
            return exitCodeFromError(res.error);
        }
        const auto& [info, entries] = *res.value;
        if (jsonOut) {
            std::cout << "{\"ok\":true,\"format\":\"" << jsonEscape(info.formatName)
                      << "\",\"backend\":\"" << jsonEscape(info.backendName)
                      << "\",\"file_count\":" << info.fileCount
                      << ",\"directory_count\":" << info.directoryCount
                      << ",\"entries\":[";
            for (size_t i = 0; i < entries.size(); ++i) {
                const auto& e = entries[i];
                if (i > 0) std::cout << ",";
                std::cout << "{\"path\":\"" << jsonEscape(e.path)
                          << "\",\"size\":" << e.uncompressedSize
                          << ",\"packed\":" << e.compressedSize
                          << ",\"is_dir\":" << (e.isDirectory ? "true" : "false")
                          << ",\"encrypted\":" << (e.isEncrypted ? "true" : "false")
                          << ",\"crc32\":\"" << (e.hasCrc ? Hasher::toHex(e.crc32) : "") << "\"}";
            }
            std::cout << "]}\n";
        } else {
            std::cout << "Archive: " << pathToUtf8(info.filePath) << " [" << info.formatName << " via " << info.backendName << "]\n";
            std::cout << std::right << std::setw(12) << "Size" << std::setw(12) << "Packed"
                      << "  " << std::left << std::setw(10) << "CRC32" << "Path\n";
            std::cout << std::string(70, '-') << "\n";
            for (const auto& e : entries) {
                std::cout << std::right << std::setw(12) << e.uncompressedSize
                          << std::setw(12) << e.compressedSize << "  "
                          << std::left << std::setw(10) << (e.hasCrc ? Hasher::toHex(e.crc32) : "-")
                          << e.path << (e.isDirectory ? "/" : "") << (e.isEncrypted ? " [ENC]" : "") << "\n";
            }
            std::cout << "\nFiles: " << info.fileCount << ", Directories: " << info.directoryCount
                      << ", Total: " << info.totalUncompressedSize << " bytes\n";
        }
        return 0;
    }

    if (cmd == "info") {
        if (pos.empty()) {
            std::cerr << "Error: info requires <archive>\n";
            return 1;
        }
        const auto p = utf8ToPath(pos[0]);
        const auto det = FormatDetector::detectFile(p);
        auto res = engine.openAndList(p, password, passCb);
        if (!res.ok()) {
            if (jsonOut) {
                std::cout << "{\"ok\":false,\"error\":\"" << jsonEscape(res.error.message) << "\"}\n";
            } else {
                std::cerr << "Error: " << res.error.message << "\n";
            }
            return exitCodeFromError(res.error);
        }
        const auto& info = res.value->first;
        const double ratio = info.totalUncompressedSize > 0
                                 ? (100.0 * static_cast<double>(info.physicalSize) / static_cast<double>(info.totalUncompressedSize))
                                 : 0.0;
        if (jsonOut) {
            std::cout << "{\"ok\":true,\"path\":\"" << jsonEscape(pathToUtf8(info.filePath))
                      << "\",\"format\":\"" << jsonEscape(info.formatName)
                      << "\",\"signature\":\"" << jsonEscape(det.signatureDescription)
                      << "\",\"backend\":\"" << jsonEscape(info.backendName)
                      << "\",\"physical_size\":" << info.physicalSize
                      << ",\"uncompressed_size\":" << info.totalUncompressedSize
                      << ",\"files\":" << info.fileCount
                      << ",\"directories\":" << info.directoryCount
                      << ",\"solid\":" << (info.isSolid ? "true" : "false")
                      << ",\"multivolume\":" << (info.isMultiVolume ? "true" : "false")
                      << ",\"volumes\":" << info.volumeCount
                      << ",\"encrypted\":" << (info.hasEncryptedEntries || info.hasEncryptedHeaders ? "true" : "false")
                      << ",\"ratio_percent\":" << std::fixed << std::setprecision(2) << ratio << "}\n";
        } else {
            std::cout << "Path:         " << pathToUtf8(info.filePath) << "\n"
                      << "Format:       " << info.formatName << " (" << det.signatureDescription << ")\n"
                      << "Backend:      " << info.backendName << "\n"
                      << "Physical:     " << info.physicalSize << " bytes\n"
                      << "Uncompressed: " << info.totalUncompressedSize << " bytes\n"
                      << "Ratio:        " << std::fixed << std::setprecision(1) << ratio << "%\n"
                      << "Entries:      " << info.fileCount << " files, " << info.directoryCount << " folders\n"
                      << "Solid:        " << (info.isSolid ? "Yes" : "No") << "\n"
                      << "Multi-volume: " << (info.isMultiVolume ? ("Yes (" + std::to_string(info.volumeCount) + " volumes)") : "No") << "\n"
                      << "Encrypted:    " << ((info.hasEncryptedEntries || info.hasEncryptedHeaders) ? "Yes" : "No") << "\n";
        }
        return 0;
    }

    if (cmd == "add") {
        if (pos.size() < 2) {
            std::cerr << "Error: add requires <archive> <files...>\n";
            return 1;
        }
        CreateOptions opts;
        opts.outputPath = utf8ToPath(pos[0]);
        opts.format = FormatDetector::inferCreationFormatFromPath(opts.outputPath);
        if (opts.format == ArchiveFormat::Unknown) opts.format = ArchiveFormat::Zip;
        opts.level = parseLevel(levelStr);
        opts.method = parseMethod(methodStr);
        opts.threadCount = threads;
        opts.splitVolumeBytes = splitVolBytes;
        opts.password = password;
        opts.encryptHeaders = encryptHeaders;
        opts.testAfterCreation = testAfter;
        if (!password.empty()) {
            opts.encryption = (encryptStr == "zipcrypto") ? EncryptionMethod::ZipCrypto : EncryptionMethod::Aes256;
        }

        std::vector<std::filesystem::path> inputs;
        for (size_t i = 1; i < pos.size(); ++i) inputs.push_back(utf8ToPath(pos[i]));

        auto err = engine.create(inputs, opts);
        if (jsonOut) {
            std::cout << "{\"ok\":" << (err.ok() ? "true" : "false")
                      << ",\"output\":\"" << jsonEscape(pathToUtf8(opts.outputPath))
                      << "\",\"error\":\"" << jsonEscape(err.message) << "\"}\n";
        } else if (err.ok()) {
            std::cout << "Created archive: " << pathToUtf8(opts.outputPath) << "\n";
        } else {
            std::cerr << "Error: " << err.message << (err.detail.empty() ? "" : (" (" + err.detail + ")")) << "\n";
        }
        return exitCodeFromError(err);
    }

    if (cmd == "extract") {
        if (pos.empty()) {
            std::cerr << "Error: extract requires <archive>\n";
            return 1;
        }
        ExtractOptions opts;
        opts.destinationDir = outputDir.empty() ? std::filesystem::current_path() : utf8ToPath(outputDir);
        opts.preserveDirectoryStructure = !flatExtract;
        opts.password = password;
        if (overwriteStr == "skip") opts.overwritePolicy = OverwritePolicy::SkipExisting;
        else if (overwriteStr == "rename") opts.overwritePolicy = OverwritePolicy::AutoRename;
        else if (overwriteStr == "older") opts.overwritePolicy = OverwritePolicy::ReplaceOlder;
        else opts.overwritePolicy = OverwritePolicy::OverwriteAll;

        auto err = engine.extract(utf8ToPath(pos[0]), opts, nullptr, passCb);
        if (jsonOut) {
            std::cout << "{\"ok\":" << (err.ok() ? "true" : "false")
                      << ",\"destination\":\"" << jsonEscape(pathToUtf8(opts.destinationDir))
                      << "\",\"error\":\"" << jsonEscape(err.message)
                      << "\",\"detail\":\"" << jsonEscape(err.detail) << "\"}\n";
        } else if (err.ok()) {
            std::cout << "Extracted to: " << pathToUtf8(opts.destinationDir) << "\n";
        } else {
            std::cerr << "Error: " << err.message << (err.detail.empty() ? "" : (" (" + err.detail + ")")) << "\n";
        }
        return exitCodeFromError(err);
    }

    if (cmd == "test") {
        if (pos.empty()) {
            std::cerr << "Error: test requires <archive>\n";
            return 1;
        }
        auto res = engine.test(utf8ToPath(pos[0]), password, passCb);
        if (!res.ok()) {
            if (jsonOut) {
                std::cout << "{\"ok\":false,\"passed\":false,\"error\":\"" << jsonEscape(res.error.message) << "\"}\n";
            } else {
                std::cerr << "Error: " << res.error.message << "\n";
            }
            return exitCodeFromError(res.error);
        }
        const auto& rep = *res.value;
        if (jsonOut) {
            std::cout << "{\"ok\":" << (rep.passed ? "true" : "false")
                      << ",\"passed\":" << (rep.passed ? "true" : "false")
                      << ",\"entries_tested\":" << rep.entriesTested
                      << ",\"entries_failed\":" << rep.entriesFailed
                      << ",\"bytes_verified\":" << rep.bytesVerified
                      << ",\"backend\":\"" << jsonEscape(rep.backendName) << "\"}\n";
        } else {
            std::cout << (rep.passed ? "PASSED" : "FAILED")
                      << " (" << rep.entriesTested << " entries, " << rep.bytesVerified << " bytes via " << rep.backendName << ")\n";
            for (const auto& e : rep.errors) std::cerr << "  - " << e << "\n";
        }
        return rep.passed ? 0 : 3;
    }

    if (cmd == "hash") {
        if (pos.empty()) {
            std::cerr << "Error: hash requires <file>\n";
            return 1;
        }
        auto res = Hasher::hashFile(utf8ToPath(pos[0]));
        if (!res.ok()) {
            if (jsonOut) {
                std::cout << "{\"ok\":false,\"error\":\"" << jsonEscape(res.error.message) << "\"}\n";
            } else {
                std::cerr << "Error: " << res.error.message << "\n";
            }
            return 2;
        }
        const auto& h = *res.value;
        if (jsonOut) {
            std::cout << "{\"ok\":true,\"bytes\":" << h.bytesProcessed
                      << ",\"crc32\":\"" << h.crc32Hex
                      << "\",\"sha256\":\"" << h.sha256Hex << "\"}\n";
        } else {
            std::cout << "File:   " << pos[0] << " (" << h.bytesProcessed << " bytes)\n"
                      << "CRC32:  " << h.crc32Hex << "\n"
                      << "SHA256: " << h.sha256Hex << "\n";
        }
        return 0;
    }

    if (cmd == "convert") {
        if (pos.size() < 2) {
            std::cerr << "Error: convert requires <source_archive> <target_archive>\n";
            return 1;
        }
        CreateOptions opts;
        opts.outputPath = utf8ToPath(pos[1]);
        opts.format = FormatDetector::inferCreationFormatFromPath(opts.outputPath);
        opts.level = parseLevel(levelStr);
        opts.method = parseMethod(methodStr);
        opts.threadCount = threads;
        auto err = engine.convertArchive(utf8ToPath(pos[0]), opts, password, nullptr, passCb);
        if (jsonOut) {
            std::cout << "{\"ok\":" << (err.ok() ? "true" : "false")
                      << ",\"error\":\"" << jsonEscape(err.message) << "\"}\n";
        } else if (err.ok()) {
            std::cout << "Converted " << pos[0] << " -> " << pos[1] << "\n";
        } else {
            std::cerr << "Error: " << err.message << "\n";
        }
        return exitCodeFromError(err);
    }

    if (cmd == "benchmark") {
        auto res = ArchiveEngine::runBenchmark(threads, 16ULL * 1024 * 1024);
        if (!res.ok()) return 3;
        if (jsonOut) {
            std::cout << "{\"ok\":true,\"results\":[";
            for (size_t i = 0; i < res.value->size(); ++i) {
                const auto& r = (*res.value)[i];
                if (i > 0) std::cout << ",";
                std::cout << "{\"method\":\"" << jsonEscape(r.methodName)
                          << "\",\"threads\":" << r.threadsUsed
                          << ",\"data_bytes\":" << r.dataSizeBytes
                          << ",\"compress_mb_s\":" << std::fixed << std::setprecision(2) << r.compressMBPerSec
                          << ",\"decompress_mb_s\":" << r.decompressMBPerSec
                          << ",\"ratio_percent\":" << r.compressionRatioPercent << "}";
            }
            std::cout << "]}\n";
        } else {
            std::cout << std::left << std::setw(28) << "Method" << std::setw(9) << "Threads"
                      << std::setw(15) << "Compress" << std::setw(15) << "Decompress" << "Ratio\n";
            std::cout << std::string(76, '-') << "\n";
            for (const auto& r : *res.value) {
                std::cout << std::left << std::setw(28) << r.methodName
                          << std::setw(9) << r.threadsUsed
                          << std::fixed << std::setprecision(1)
                          << std::setw(15) << (std::to_string(static_cast<int>(r.compressMBPerSec)) + " MB/s")
                          << std::setw(15) << (std::to_string(static_cast<int>(r.decompressMBPerSec)) + " MB/s")
                          << r.compressionRatioPercent << "%\n";
            }
        }
        return 0;
    }

    std::cerr << "Unknown command: " << cmd << "\nRun 'catorar-cli --help' for usage.\n";
    return 1;
}
