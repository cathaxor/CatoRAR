#include <gtest/gtest.h>
#include "archive/ArchiveEngine.h"
#include "core/Hasher.h"
#include "security/ExtractionGuard.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>

using namespace catorar;

namespace {

void writeFileBytes(const std::filesystem::path& p, const std::string& content) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

std::string readFileBytes(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::filesystem::path utf8Path(const std::string& s) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

} // namespace

TEST(ArchiveIntegrationTest, ZipCreateListTestExtractAndUnicodeBangla) {
    auto tmp = ExtractionGuard::createSecureTempDir("zip_int");
    ASSERT_TRUE(tmp.ok());
    ScopedTempDir scoped(*tmp.value);

    const auto srcDir = scoped.path() / "src";
    const auto f1 = srcDir / "hello.txt";
    const auto f2 = srcDir / "nested" / utf8Path("বাংলা_নথি.txt");
    writeFileBytes(f1, "Hello CatoRAR Archive Engine!");
    writeFileBytes(f2, "ক্যাটোরার বাংলা ইউনিকোড পরীক্ষা ২০২৬");

    const auto arcPath = scoped.path() / "sample.zip";
    ArchiveEngine engine;

    CreateOptions co;
    co.outputPath = arcPath;
    co.format = ArchiveFormat::Zip;
    co.baseDirectory = srcDir;
    co.testAfterCreation = true;
    ASSERT_TRUE(engine.create({f1, srcDir / "nested"}, co).ok());

    auto listed = engine.openAndList(arcPath);
    ASSERT_TRUE(listed.ok());
    EXPECT_GE(listed.value->second.size(), 2u);

    auto tested = engine.test(arcPath);
    ASSERT_TRUE(tested.ok());
    EXPECT_TRUE(tested.value->passed);

    const auto outDir = scoped.path() / "out";
    ExtractOptions eo;
    eo.destinationDir = outDir;
    eo.overwritePolicy = OverwritePolicy::OverwriteAll;
    ASSERT_TRUE(engine.extract(arcPath, eo).ok());

    EXPECT_EQ(readFileBytes(outDir / "hello.txt"), "Hello CatoRAR Archive Engine!");
    EXPECT_EQ(readFileBytes(outDir / "nested" / utf8Path("বাংলা_নথি.txt")), "ক্যাটোরার বাংলা ইউনিকোড পরীক্ষা ২০২৬");

    auto origHash = Hasher::hashFile(f2);
    auto extHash = Hasher::hashFile(outDir / "nested" / utf8Path("বাংলা_নথি.txt"));
    ASSERT_TRUE(origHash.ok() && extHash.ok());
    EXPECT_EQ(origHash.value->sha256Hex, extHash.value->sha256Hex);
}

TEST(ArchiveIntegrationTest, SevenZipEncryptedAndMultiVolume) {
    ArchiveEngine engine;
    ASSERT_TRUE(engine.isSevenZipAvailable());

    auto tmp = ExtractionGuard::createSecureTempDir("7z_int");
    ASSERT_TRUE(tmp.ok());
    ScopedTempDir scoped(*tmp.value);

    const auto srcDir = scoped.path() / "src";
    const auto f1 = srcDir / "secret.bin";
    std::string payload(128 * 1024, 'A');
    for (size_t i = 0; i < payload.size(); ++i) payload[i] = static_cast<char>((i * 31) & 0x7F);
    writeFileBytes(f1, payload);

    // 1. Encrypted 7Z with encrypted headers
    const auto encArc = scoped.path() / "encrypted.7z";
    CreateOptions co;
    co.outputPath = encArc;
    co.format = ArchiveFormat::SevenZip;
    co.method = CompressionMethod::Lzma2;
    co.encryption = EncryptionMethod::Aes256;
    co.encryptHeaders = true;
    co.password = "CatoPass#2026";
    co.baseDirectory = srcDir;
    ASSERT_TRUE(engine.create({f1}, co).ok());

    // Wrong password must fail
    auto badTest = engine.test(encArc, "WrongPass");
    EXPECT_TRUE(!badTest.ok() || !badTest.value->passed);

    // Correct password succeeds
    auto goodTest = engine.test(encArc, "CatoPass#2026");
    ASSERT_TRUE(goodTest.ok());
    EXPECT_TRUE(goodTest.value->passed);

    const auto outEnc = scoped.path() / "out_enc";
    ExtractOptions eo;
    eo.destinationDir = outEnc;
    eo.password = "CatoPass#2026";
    eo.overwritePolicy = OverwritePolicy::OverwriteAll;
    ASSERT_TRUE(engine.extract(encArc, eo).ok());
    EXPECT_EQ(readFileBytes(outEnc / "secret.bin"), payload);

    // 2. Multi-volume 7Z (.7z.001, .7z.002, ...)
    const auto splitArc = scoped.path() / "split.7z";
    CreateOptions sco;
    sco.outputPath = splitArc;
    sco.format = ArchiveFormat::SevenZip;
    sco.level = CompressionLevel::Store;
    sco.splitVolumeBytes = 40 * 1024;
    sco.baseDirectory = srcDir;
    ASSERT_TRUE(engine.create({f1}, sco).ok());
    const auto vol1 = scoped.path() / "split.7z.001";
    const auto vol2 = scoped.path() / "split.7z.002";
    EXPECT_TRUE(std::filesystem::exists(vol1));
    EXPECT_TRUE(std::filesystem::exists(vol2));

    const auto outSplit = scoped.path() / "out_split";
    ExtractOptions seo;
    seo.destinationDir = outSplit;
    seo.overwritePolicy = OverwritePolicy::OverwriteAll;
    ASSERT_TRUE(engine.extract(vol1, seo).ok());
    EXPECT_EQ(readFileBytes(outSplit / "secret.bin"), payload);
}

TEST(ArchiveIntegrationTest, TarZstAndRarCreationRefusedAndOverwritePolicies) {
    auto tmp = ExtractionGuard::createSecureTempDir("tarzst_int");
    ASSERT_TRUE(tmp.ok());
    ScopedTempDir scoped(*tmp.value);

    const auto srcDir = scoped.path() / "src";
    const auto f1 = srcDir / "doc.txt";
    writeFileBytes(f1, "Version 2 content");

    ArchiveEngine engine;

    // RAR5 creation MUST be refused
    CreateOptions rarCo;
    rarCo.outputPath = scoped.path() / "nope.rar";
    rarCo.format = ArchiveFormat::Rar5;
    EXPECT_FALSE(engine.create({f1}, rarCo).ok());

    // TAR.ZST roundtrip
    const auto tzst = scoped.path() / "pack.tar.zst";
    CreateOptions zco;
    zco.outputPath = tzst;
    zco.format = ArchiveFormat::TarZst;
    zco.baseDirectory = srcDir;
    ASSERT_TRUE(engine.create({f1}, zco).ok());

    const auto outDir = scoped.path() / "out";
    writeFileBytes(outDir / "doc.txt", "Original existing content");

    // SkipExisting preserves original
    ExtractOptions skipEo;
    skipEo.destinationDir = outDir;
    skipEo.overwritePolicy = OverwritePolicy::SkipExisting;
    ASSERT_TRUE(engine.extract(tzst, skipEo).ok());
    EXPECT_EQ(readFileBytes(outDir / "doc.txt"), "Original existing content");

    // AutoRename writes doc (1).txt
    ExtractOptions renEo;
    renEo.destinationDir = outDir;
    renEo.overwritePolicy = OverwritePolicy::AutoRename;
    ASSERT_TRUE(engine.extract(tzst, renEo).ok());
    EXPECT_EQ(readFileBytes(outDir / "doc (1).txt"), "Version 2 content");
}

TEST(ArchiveIntegrationTest, MaliciousZipSlipArchiveIsBlockedOnExtract) {
    auto tmp = ExtractionGuard::createSecureTempDir("zipslip_int");
    ASSERT_TRUE(tmp.ok());
    ScopedTempDir scoped(*tmp.value);

    // Craft a real malicious ZIP containing "../escaped.txt" (zero external C libs)
    const auto evilZip = scoped.path() / "evil.zip";
    {
        const std::string name = "../escaped.txt";
        const std::string payload = "should never escape";
        const uint32_t crc = Hasher::crc32Buffer(reinterpret_cast<const uint8_t*>(payload.data()), payload.size());
        std::vector<uint8_t> z;
        auto pu16 = [&](uint16_t v) { z.push_back(v & 0xFF); z.push_back((v >> 8) & 0xFF); };
        auto pu32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) z.push_back((v >> (i * 8)) & 0xFF); };
        auto pstr = [&](const std::string& s) { z.insert(z.end(), s.begin(), s.end()); };
        pu32(0x04034B50); pu16(20); pu16(0); pu16(0); pu16(0); pu16(0);
        pu32(crc); pu32(static_cast<uint32_t>(payload.size())); pu32(static_cast<uint32_t>(payload.size()));
        pu16(static_cast<uint16_t>(name.size())); pu16(0);
        pstr(name); pstr(payload);
        const uint32_t cdOff = static_cast<uint32_t>(z.size());
        pu32(0x02014B50); pu16(20); pu16(20); pu16(0); pu16(0); pu16(0); pu16(0);
        pu32(crc); pu32(static_cast<uint32_t>(payload.size())); pu32(static_cast<uint32_t>(payload.size()));
        pu16(static_cast<uint16_t>(name.size())); pu16(0); pu16(0); pu16(0); pu16(0); pu32(0); pu32(0);
        pstr(name);
        const uint32_t cdSize = static_cast<uint32_t>(z.size()) - cdOff;
        pu32(0x06054B50); pu16(0); pu16(0); pu16(1); pu16(1); pu32(cdSize); pu32(cdOff); pu16(0);
        std::ofstream out(evilZip, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(z.data()), static_cast<std::streamsize>(z.size()));
    }

    const auto targetDir = scoped.path() / "safe_dest";
    ArchiveEngine engine;
    ExtractOptions eo;
    eo.destinationDir = targetDir;
    eo.overwritePolicy = OverwritePolicy::OverwriteAll;
    auto err = engine.extract(evilZip, eo);
    EXPECT_FALSE(err.ok());
    EXPECT_EQ(err.code, 4030);
    EXPECT_FALSE(std::filesystem::exists(scoped.path() / "escaped.txt"));
}

TEST(ArchiveIntegrationTest, CorruptedArchiveDetectedAndRarSfxReadable) {
    auto tmp = ExtractionGuard::createSecureTempDir("corrupt_int");
    ASSERT_TRUE(tmp.ok());
    ScopedTempDir scoped(*tmp.value);

    const auto badZip = scoped.path() / "corrupt.zip";
    writeFileBytes(badZip, "PK\x03\x04THIS_IS_CORRUPTED_GARBAGE_DATA");
    ArchiveEngine engine;
    auto testRes = engine.test(badZip);
    EXPECT_TRUE(!testRes.ok() || !testRes.value->passed);

    // If optional local RAR5 SFX reference exists (via CATORAR_TEST_RAR_SFX), verify read-only listing without executing
    if (const char* envSfx = std::getenv("CATORAR_TEST_RAR_SFX"); envSfx && *envSfx) {
        const std::filesystem::path refSfx(envSfx);
        if (std::filesystem::exists(refSfx) && engine.isSevenZipAvailable()) {
            auto listed = engine.openAndList(refSfx);
            ASSERT_TRUE(listed.ok());
            EXPECT_GT(listed.value->second.size(), 10u);
        }
    }
}

TEST(ArchiveIntegrationTest, EmptyArchiveModifyConvertCancelAndPreview) {
    auto tmp = ExtractionGuard::createSecureTempDir("adv_int");
    ASSERT_TRUE(tmp.ok());
    ScopedTempDir scoped(*tmp.value);

    ArchiveEngine engine;

    // 1. Empty ZIP archive
    const auto emptyZip = scoped.path() / "empty.zip";
    CreateOptions emptyCo;
    emptyCo.outputPath = emptyZip;
    emptyCo.format = ArchiveFormat::Zip;
    ASSERT_TRUE(engine.create({}, emptyCo).ok());
    auto emptyList = engine.openAndList(emptyZip);
    ASSERT_TRUE(emptyList.ok());
    EXPECT_EQ(emptyList.value->second.size(), 0u);

    // 2. Archive modification: add -> rename -> delete
    const auto fA = scoped.path() / "a.txt";
    const auto fB = scoped.path() / "b.txt";
    writeFileBytes(fA, "Alpha Content");
    writeFileBytes(fB, "Beta Content");
    ASSERT_TRUE(engine.addFilesToArchive(emptyZip, {fA, fB}).ok());
    ASSERT_TRUE(engine.renameEntryInArchive(emptyZip, "a.txt", "renamed_a.txt").ok());
    ASSERT_TRUE(engine.deleteEntriesFromArchive(emptyZip, {"b.txt"}).ok());

    auto afterMod = engine.openAndList(emptyZip);
    ASSERT_TRUE(afterMod.ok());
    ASSERT_EQ(afterMod.value->second.size(), 1u);
    EXPECT_EQ(afterMod.value->second[0].path, "renamed_a.txt");

    // 3. In-memory safe preview
    auto previewBytes = engine.extractEntryToMemory(emptyZip, "renamed_a.txt", 4096);
    ASSERT_TRUE(previewBytes.ok());
    EXPECT_EQ(std::string(previewBytes.value->begin(), previewBytes.value->end()), "Alpha Content");

    // 4. Archive conversion ZIP -> 7Z
    const auto conv7z = scoped.path() / "converted.7z";
    CreateOptions convCo;
    convCo.outputPath = conv7z;
    convCo.format = ArchiveFormat::SevenZip;
    convCo.testAfterCreation = true;
    ASSERT_TRUE(engine.convertArchive(emptyZip, convCo).ok());
    auto convList = engine.openAndList(conv7z);
    ASSERT_TRUE(convList.ok());
    ASSERT_EQ(convList.value->second.size(), 1u);

    // 5. Cancellation honored immediately
    OperationControl ctrl;
    ctrl.requestCancel();
    ExtractOptions cancelEo;
    cancelEo.destinationDir = scoped.path() / "cancel_out";
    auto cancelErr = engine.extract(conv7z, cancelEo, nullptr, nullptr, nullptr, &ctrl);
    EXPECT_FALSE(cancelErr.ok());
}

