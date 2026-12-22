#include <gtest/gtest.h>
#include "core/FormatCapabilities.h"
#include "core/FormatDetector.h"
#include "core/Hasher.h"
#include "security/ExtractionGuard.h"
#include "settings/AppSettings.h"

#include <filesystem>
#include <fstream>

using namespace catorar;

TEST(FormatDetectorTest, DetectsMagicSignatures) {
    const uint8_t zipSig[] = {0x50, 0x4B, 0x03, 0x04, 0x14, 0x00};
    auto rZip = FormatDetector::detectBuffer(zipSig, sizeof(zipSig), "file.unknown");
    EXPECT_EQ(rZip.format, ArchiveFormat::Zip);
    EXPECT_TRUE(rZip.detectedBySignature);

    const uint8_t szSig[] = {0x37, 0x7A, 0xBC, 0xAF, 0x27, 0x1C, 0x00, 0x04};
    auto r7z = FormatDetector::detectBuffer(szSig, sizeof(szSig), "noext");
    EXPECT_EQ(r7z.format, ArchiveFormat::SevenZip);
    EXPECT_TRUE(r7z.detectedBySignature);

    const uint8_t rar5Sig[] = {0x52, 0x61, 0x72, 0x21, 0x1A, 0x07, 0x01, 0x00};
    auto rRar5 = FormatDetector::detectBuffer(rar5Sig, sizeof(rar5Sig), "renamed.bin");
    EXPECT_EQ(rRar5.format, ArchiveFormat::Rar5);
    EXPECT_TRUE(rRar5.detectedBySignature);

    const uint8_t zstSig[] = {0x28, 0xB5, 0x2F, 0xFD, 0x00, 0x00};
    auto rTarZst = FormatDetector::detectBuffer(zstSig, sizeof(zstSig), "backup.tar.zst");
    EXPECT_EQ(rTarZst.format, ArchiveFormat::TarZst);
    EXPECT_EQ(rTarZst.embeddedFormat, ArchiveFormat::Tar);
}

TEST(CapabilitiesTest, RarCreationStrictlyDisabled) {
    const auto* rar = FormatCapabilities::find(ArchiveFormat::Rar, true);
    const auto* rar5 = FormatCapabilities::find(ArchiveFormat::Rar5, true);
    ASSERT_NE(rar, nullptr);
    ASSERT_NE(rar5, nullptr);
    EXPECT_TRUE(rar->canOpen);
    EXPECT_TRUE(rar->canExtract);
    EXPECT_FALSE(rar->canCreate);
    EXPECT_FALSE(rar5->canCreate);
}

TEST(HasherTest, KnownVectorsMatch) {
    const std::string data = "123456789";
    auto h = Hasher::hashBuffer(reinterpret_cast<const uint8_t*>(data.data()), data.size());
    EXPECT_EQ(h.crc32Hex, "CBF43926");
    EXPECT_EQ(h.sha256Hex, "15e2b0d3c33891ebb0f1ef609ec419420c20e320ce94c65fbc8c3312448eb225");
}

TEST(SecurityGuardTest, BlocksZipSlipAndTraversal) {
    auto tmp = ExtractionGuard::createSecureTempDir("sec_test");
    ASSERT_TRUE(tmp.ok());
    ScopedTempDir scoped(*tmp.value);
    ExtractionGuard guard(scoped.path());

    EXPECT_EQ(guard.validateEntryPath("../evil.txt", false, true).status, PathValidationStatus::PathTraversal);
    EXPECT_EQ(guard.validateEntryPath("a/b/../../../evil.txt", false, true).status, PathValidationStatus::PathTraversal);
    EXPECT_EQ(guard.validateEntryPath("..\\..\\windows\\system32\\x.dll", false, true).status, PathValidationStatus::PathTraversal);
    EXPECT_EQ(guard.validateEntryPath("/etc/passwd", false, true).status, PathValidationStatus::AbsolutePath);
    EXPECT_EQ(guard.validateEntryPath("C:\\Windows\\evil.exe", false, true).status, PathValidationStatus::AbsolutePath);
    EXPECT_EQ(guard.validateEntryPath("\\\\server\\share\\x.txt", false, true).status, PathValidationStatus::AbsolutePath);
    EXPECT_EQ(guard.validateEntryPath("normal.txt:hidden_stream", false, true).status, PathValidationStatus::AlternateDataStream);
    EXPECT_EQ(guard.validateEntryPath("folder/CON.txt", false, true).status, PathValidationStatus::ReservedDeviceName);
    EXPECT_EQ(guard.validateEntryPath("NUL", false, true).status, PathValidationStatus::ReservedDeviceName);
    EXPECT_EQ(guard.validateEntryPath("COM1.log", false, true).status, PathValidationStatus::ReservedDeviceName);
    EXPECT_EQ(guard.validateEntryPath("bad|name.txt", false, true).status, PathValidationStatus::InvalidCharacter);
    EXPECT_EQ(guard.validateEntryPath("link.txt", true, true).status, PathValidationStatus::SymlinkRejected);

    auto good = guard.validateEntryPath("nested/বাংলা_ফাইল.txt", false, true);
    EXPECT_TRUE(good.isSafe());
}

TEST(SecurityGuardTest, DetectsArchiveBombBudget) {
    auto tmp = ExtractionGuard::createSecureTempDir("bomb_test");
    ASSERT_TRUE(tmp.ok());
    ScopedTempDir scoped(*tmp.value);
    SecurityLimits lim;
    lim.maxCompressionRatio = 100.0;
    lim.bombCheckMinBytes = 1024 * 1024;
    ExtractionGuard guard(scoped.path(), lim);

    // 10 KB archive expanding to 50 MB -> ratio 5000:1 -> blocked!
    auto err = guard.checkResourceBudget(1, 50ULL * 1024 * 1024, 50ULL * 1024 * 1024, 10240);
    EXPECT_FALSE(err.ok());
    EXPECT_EQ(err.code, 4034);
}

TEST(SettingsTest, PersistenceAndDpapiRoundtrip) {
    auto tmp = ExtractionGuard::createSecureTempDir("settings_test");
    ASSERT_TRUE(tmp.ok());
    ScopedTempDir scoped(*tmp.value);
    const auto cfg = scoped.path() / "settings.ini";

    AppSettings s = AppSettings::defaults();
    s.themeMode = ThemeMode::Light;
    s.accentColorHex = "#22C55E";
    s.language = "bn";
    s.recentArchives = {"C:/Test/a.7z", "C:/Test/b.zip"};
    ASSERT_TRUE(SettingsStore::save(s, cfg).ok());

    auto loaded = SettingsStore::load(cfg);
    EXPECT_EQ(loaded.themeMode, ThemeMode::Light);
    EXPECT_EQ(loaded.accentColorHex, "#22C55E");
    EXPECT_EQ(loaded.language, "bn");
    ASSERT_EQ(loaded.recentArchives.size(), 2u);

    auto enc = SettingsStore::protectSecretDpapi("SuperSecret!2026");
    ASSERT_TRUE(enc.ok());
    EXPECT_NE(*enc.value, "SuperSecret!2026");
    auto dec = SettingsStore::unprotectSecretDpapi(*enc.value);
    ASSERT_TRUE(dec.ok());
    EXPECT_EQ(*dec.value, "SuperSecret!2026");

    auto pw = SettingsStore::generateSecurePassword(24, true);
    EXPECT_EQ(pw.size(), 24u);
    auto [score, label] = SettingsStore::evaluatePasswordStrength(pw);
    EXPECT_GE(score, 60);
}
