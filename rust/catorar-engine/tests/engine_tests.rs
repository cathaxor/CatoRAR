use catorar_engine::capabilities::all_capabilities;
use catorar_engine::detector::{detect_buffer, detect_file};
use catorar_engine::engine::ArchiveEngine;
use catorar_engine::hasher;
use catorar_engine::logger::{self, LogLevel};
use catorar_engine::platform;
use catorar_engine::preview::{build_preview, PreviewKind};
use catorar_engine::security::{ExtractionGuard, PathValidationStatus, ScopedTempDir};
use catorar_engine::settings::{
    evaluate_password_strength, generate_secure_password, load_settings, protect_secret_dpapi,
    save_settings, unprotect_secret_dpapi, AppSettings, ThemeMode,
};
use catorar_engine::types::{
    ArchiveFormat, CompressionLevel, CompressionMethod, CreateOptions, EncryptionMethod,
    ExtractOptions, OperationControl, OverwritePolicy, SecurityLimits,
};
use std::fs::{self, File};
use std::io::Write;
use std::path::Path;

#[test]
fn detects_magic_signatures_and_disables_rar_creation() {
    assert_eq!(detect_buffer(b"PK\x03\x04xxxx", "a.bin").format, ArchiveFormat::Zip);
    assert!(detect_buffer(b"PK\x03\x04xxxx", "a.bin").detected_by_signature);
    assert_eq!(detect_buffer(b"7z\xBC\xAF\x27\x1Cxxxx", "a.bin").format, ArchiveFormat::SevenZip);
    assert_eq!(detect_buffer(b"Rar!\x1A\x07\x01\x00xxxx", "a.bin").format, ArchiveFormat::Rar5);
    let tzst = detect_buffer(&[0x28, 0xB5, 0x2F, 0xFD, 0, 0], "data.tar.zst");
    assert_eq!(tzst.format, ArchiveFormat::TarZst);
    assert_eq!(tzst.embedded_format, ArchiveFormat::Tar);

    let caps = all_capabilities(true);
    let rar = caps.iter().find(|c| c.format == ArchiveFormat::Rar).unwrap();
    let rar5 = caps.iter().find(|c| c.format == ArchiveFormat::Rar5).unwrap();
    assert!(!rar.can_create);
    assert!(!rar5.can_create);
    assert!(rar.can_open && rar.can_extract);
    assert!(rar5.can_open && rar5.can_extract);
}

#[test]
fn hasher_matches_known_vectors() {
    let h = hasher::hash_buffer(b"123456789");
    assert_eq!(h.crc32_hex, "CBF43926");
    assert_eq!(
        h.sha256_hex,
        "15e2b0d3c33891ebb0f1ef609ec419420c20e320ce94c65fbc8c3312448eb225"
    );
}

#[test]
fn extraction_guard_blocks_zip_slip_ads_devices_and_bombs() {
    let tmp = ScopedTempDir::new("sec_test").unwrap();
    let guard = ExtractionGuard::new(tmp.path(), SecurityLimits::default());

    assert_eq!(guard.validate_entry_path("../escaped.txt", false, true).status, PathValidationStatus::PathTraversal);
    assert_eq!(guard.validate_entry_path("a/b/../../../evil.txt", false, true).status, PathValidationStatus::PathTraversal);
    assert_eq!(guard.validate_entry_path("..\\..\\windows\\system32\\x.dll", false, true).status, PathValidationStatus::PathTraversal);
    assert_eq!(guard.validate_entry_path("/etc/passwd", false, true).status, PathValidationStatus::AbsolutePath);
    assert_eq!(guard.validate_entry_path("C:\\Windows\\evil.dll", false, true).status, PathValidationStatus::AbsolutePath);
    assert_eq!(guard.validate_entry_path("\\\\server\\share\\x.txt", false, true).status, PathValidationStatus::AbsolutePath);
    assert_eq!(guard.validate_entry_path("file.txt:Zone.Identifier", false, true).status, PathValidationStatus::AlternateDataStream);
    assert_eq!(guard.validate_entry_path("sub/CON.txt", false, true).status, PathValidationStatus::ReservedDeviceName);
    assert_eq!(guard.validate_entry_path("NUL", false, true).status, PathValidationStatus::ReservedDeviceName);
    assert_eq!(guard.validate_entry_path("COM1.log", false, true).status, PathValidationStatus::ReservedDeviceName);
    assert_eq!(guard.validate_entry_path("bad|name.txt", false, true).status, PathValidationStatus::InvalidCharacter);
    assert_eq!(guard.validate_entry_path("link.txt", true, true).status, PathValidationStatus::SymlinkRejected);
    assert!(guard.validate_entry_path("docs/বাংলা_নথি.txt", false, true).is_safe());

    let bomb_err = guard.check_resource_budget(1, 50 * 1024 * 1024, 50 * 1024 * 1024, 1024);
    assert_eq!(bomb_err.code, 4034);
}

#[test]
fn settings_dpapi_and_password_generator_roundtrip() {
    let tmp = ScopedTempDir::new("cfg_test").unwrap();
    let cfg = tmp.path().join("settings.ini");
    let mut s = AppSettings::default();
    s.theme_mode = ThemeMode::Light;
    s.accent_color_hex = "#22C55E".into();
    s.language = "bn".into();
    s.recent_archives = vec!["C:/Test/a.7z".into(), "C:/Test/b.zip".into()];
    assert!(save_settings(&s, Some(&cfg)).ok());

    let loaded = load_settings(Some(&cfg));
    assert_eq!(loaded.theme_mode, ThemeMode::Light);
    assert_eq!(loaded.accent_color_hex, "#22C55E");
    assert_eq!(loaded.language, "bn");
    assert_eq!(loaded.recent_archives.len(), 2);

    let enc = protect_secret_dpapi("RustDPAPI#2026!").unwrap();
    assert_ne!(enc, "RustDPAPI#2026!");
    let dec = unprotect_secret_dpapi(&enc).unwrap();
    assert_eq!(dec, "RustDPAPI#2026!");

    let pw = generate_secure_password(24, true);
    assert_eq!(pw.len(), 24);
    let (score, _) = evaluate_password_strength(&pw);
    assert!(score >= 60);
}

#[test]
fn zip_create_list_test_extract_and_bangla_unicode_hashes() {
    let tmp = ScopedTempDir::new("zip_int").unwrap();
    let src = tmp.path().join("src");
    fs::create_dir_all(src.join("nested")).unwrap();
    let f1 = src.join("hello.txt");
    let f2 = src.join("nested").join("বাংলা_নথি.txt");
    fs::write(&f1, "Hello CatoRAR Archive Engine!").unwrap();
    fs::write(&f2, "ক্যাটোরার বাংলা ইউনিকোড পরীক্ষা ২০২৬").unwrap();

    let zip_path = tmp.path().join("sample.zip");
    let engine = ArchiveEngine::new();
    let co = CreateOptions {
        output_path: zip_path.to_string_lossy().into_owned(),
        format: ArchiveFormat::Zip,
        test_after_creation: true,
        base_directory: src.to_string_lossy().into_owned(),
        ..Default::default()
    };
    assert!(engine.create(&[f1.clone(), src.join("nested")], &co, None, None).ok());

    let (_, entries) = engine.open_and_list(&zip_path, "", None, None).unwrap();
    assert!(entries.len() >= 2);
    assert!(engine.test(&zip_path, "", None, None, None).unwrap().passed);

    let out_dir = tmp.path().join("out");
    let eo = ExtractOptions {
        destination_dir: out_dir.to_string_lossy().into_owned(),
        overwrite_policy: OverwritePolicy::OverwriteAll,
        ..Default::default()
    };
    assert!(engine.extract(&zip_path, &eo, None, None, None, None).ok());
    assert_eq!(fs::read_to_string(out_dir.join("hello.txt")).unwrap(), "Hello CatoRAR Archive Engine!");
    let ext_bn = out_dir.join("nested").join("বাংলা_নথি.txt");
    assert_eq!(fs::read_to_string(&ext_bn).unwrap(), "ক্যাটোরার বাংলা ইউনিকোড পরীক্ষা ২০২৬");

    let orig_h = hasher::hash_file(&f2, None, None).unwrap();
    let ext_h = hasher::hash_file(&ext_bn, None, None).unwrap();
    assert_eq!(orig_h.sha256_hex, ext_h.sha256_hex);
}

#[test]
fn sevenzip_encrypted_headers_and_multivolume_split_roundtrip() {
    let engine = ArchiveEngine::new();
    if !engine.is_seven_zip_available() {
        return;
    }
    let tmp = ScopedTempDir::new("7z_int").unwrap();
    let src = tmp.path().join("src");
    fs::create_dir_all(&src).unwrap();
    let f1 = src.join("secret.bin");
    let payload: Vec<u8> = (0..(128 * 1024)).map(|i| ((i * 31) & 0x7F) as u8).collect();
    fs::write(&f1, &payload).unwrap();

    // 1. Encrypted 7Z with encrypted headers
    let enc_arc = tmp.path().join("encrypted.7z");
    let co = CreateOptions {
        output_path: enc_arc.to_string_lossy().into_owned(),
        format: ArchiveFormat::SevenZip,
        method: CompressionMethod::Lzma2,
        encryption: EncryptionMethod::Aes256,
        encrypt_headers: true,
        password: "CatoPass#2026".into(),
        base_directory: src.to_string_lossy().into_owned(),
        ..Default::default()
    };
    assert!(engine.create(&[f1.clone()], &co, None, None).ok());

    let bad = engine.test(&enc_arc, "WrongPass", None, None, None);
    assert!(bad.is_err() || !bad.unwrap().passed);

    let good = engine.test(&enc_arc, "CatoPass#2026", None, None, None).unwrap();
    assert!(good.passed);

    let out_enc = tmp.path().join("out_enc");
    let eo = ExtractOptions {
        destination_dir: out_enc.to_string_lossy().into_owned(),
        password: "CatoPass#2026".into(),
        overwrite_policy: OverwritePolicy::OverwriteAll,
        ..Default::default()
    };
    assert!(engine.extract(&enc_arc, &eo, None, None, None, None).ok());
    assert_eq!(fs::read(out_enc.join("secret.bin")).unwrap(), payload);

    // 2. Multi-volume 7Z (.7z.001, .7z.002, ...)
    let split_arc = tmp.path().join("split.7z");
    let sco = CreateOptions {
        output_path: split_arc.to_string_lossy().into_owned(),
        format: ArchiveFormat::SevenZip,
        level: CompressionLevel::Store,
        split_volume_bytes: 40 * 1024,
        base_directory: src.to_string_lossy().into_owned(),
        ..Default::default()
    };
    assert!(engine.create(&[f1], &sco, None, None).ok());
    let vol1 = tmp.path().join("split.7z.001");
    let vol2 = tmp.path().join("split.7z.002");
    assert!(vol1.exists());
    assert!(vol2.exists());

    let out_split = tmp.path().join("out_split");
    let seo = ExtractOptions {
        destination_dir: out_split.to_string_lossy().into_owned(),
        overwrite_policy: OverwritePolicy::OverwriteAll,
        ..Default::default()
    };
    assert!(engine.extract(&vol1, &seo, None, None, None, None).ok());
    assert_eq!(fs::read(out_split.join("secret.bin")).unwrap(), payload);
}

#[test]
fn tarzst_rar_refusal_and_overwrite_policies() {
    let tmp = ScopedTempDir::new("tarzst_int").unwrap();
    let src = tmp.path().join("src");
    fs::create_dir_all(&src).unwrap();
    let f1 = src.join("doc.txt");
    fs::write(&f1, "Version 2 content").unwrap();

    let engine = ArchiveEngine::new();

    // RAR5 creation strictly refused
    let rar_co = CreateOptions {
        output_path: tmp.path().join("nope.rar").to_string_lossy().into_owned(),
        format: ArchiveFormat::Rar5,
        ..Default::default()
    };
    assert_eq!(engine.create(&[f1.clone()], &rar_co, None, None).code, 4003);

    // TAR.ZST round-trip
    let tzst = tmp.path().join("pack.tar.zst");
    let zco = CreateOptions {
        output_path: tzst.to_string_lossy().into_owned(),
        format: ArchiveFormat::TarZst,
        base_directory: src.to_string_lossy().into_owned(),
        ..Default::default()
    };
    assert!(engine.create(&[f1], &zco, None, None).ok());
    assert_eq!(detect_file(&tzst).format, ArchiveFormat::TarZst);

    let out_dir = tmp.path().join("out");
    fs::create_dir_all(&out_dir).unwrap();
    fs::write(out_dir.join("doc.txt"), "Original existing content").unwrap();

    // SkipExisting preserves original
    let skip_eo = ExtractOptions {
        destination_dir: out_dir.to_string_lossy().into_owned(),
        overwrite_policy: OverwritePolicy::SkipExisting,
        ..Default::default()
    };
    assert!(engine.extract(&tzst, &skip_eo, None, None, None, None).ok());
    assert_eq!(fs::read_to_string(out_dir.join("doc.txt")).unwrap(), "Original existing content");

    // AutoRename writes doc (1).txt
    let ren_eo = ExtractOptions {
        destination_dir: out_dir.to_string_lossy().into_owned(),
        overwrite_policy: OverwritePolicy::AutoRename,
        ..Default::default()
    };
    assert!(engine.extract(&tzst, &ren_eo, None, None, None, None).ok());
    assert_eq!(fs::read_to_string(out_dir.join("doc (1).txt")).unwrap(), "Version 2 content");
}

#[test]
fn malicious_zip_slip_blocked_and_corrupted_archive_detected() {
    let tmp = ScopedTempDir::new("zipslip_int").unwrap();
    let evil_zip = tmp.path().join("evil.zip");
    {
        let f = File::create(&evil_zip).unwrap();
        let mut zw = zip::ZipWriter::new(f);
        zw.start_file("../escaped.txt", zip::write::SimpleFileOptions::default()).unwrap();
        zw.write_all(b"should never escape").unwrap();
        zw.finish().unwrap();
    }

    let engine = ArchiveEngine::new();
    let eo = ExtractOptions {
        destination_dir: tmp.path().join("safe_dest").to_string_lossy().into_owned(),
        overwrite_policy: OverwritePolicy::OverwriteAll,
        ..Default::default()
    };
    let err = engine.extract(&evil_zip, &eo, None, None, None, None);
    assert_eq!(err.code, 4030);
    assert!(!tmp.path().join("escaped.txt").exists());

    // Corrupted archive
    let bad_zip = tmp.path().join("corrupt.zip");
    fs::write(&bad_zip, b"PK\x03\x04THIS_IS_CORRUPTED_GARBAGE_DATA").unwrap();
    let tr = engine.test(&bad_zip, "", None, None, None);
    assert!(tr.is_err() || !tr.unwrap().passed);

    // Optional RAR5 SFX reference read-only check
    if let Ok(sfx) = std::env::var("CATORAR_TEST_RAR_SFX") {
        if Path::new(&sfx).exists() && engine.is_seven_zip_available() {
            let (_, sfx_entries) = engine.open_and_list(Path::new(&sfx), "", None, None).unwrap();
            assert!(sfx_entries.len() > 10);
        }
    }
}

#[test]
fn empty_archive_modify_convert_cancel_preview_search_and_duplicates() {
    let tmp = ScopedTempDir::new("adv_int").unwrap();
    let engine = ArchiveEngine::new();

    // 1. Empty ZIP
    let empty_zip = tmp.path().join("empty.zip");
    let empty_co = CreateOptions {
        output_path: empty_zip.to_string_lossy().into_owned(),
        format: ArchiveFormat::Zip,
        ..Default::default()
    };
    assert!(engine.create(&[], &empty_co, None, None).ok());
    let (_, empty_entries) = engine.open_and_list(&empty_zip, "", None, None).unwrap();
    assert!(empty_entries.is_empty());

    // 2. Add -> Search -> Duplicates -> Rename -> Delete
    let f_a = tmp.path().join("a.txt");
    let f_b = tmp.path().join("b.txt");
    let f_dup = tmp.path().join("a_copy.txt");
    fs::write(&f_a, "Alpha Content").unwrap();
    fs::write(&f_b, "Beta Content").unwrap();
    fs::write(&f_dup, "Alpha Content").unwrap();
    assert!(engine.add_files_to_archive(&empty_zip, &[f_a, f_b, f_dup], "", "", None, None).ok());

    let (_, added) = engine.open_and_list(&empty_zip, "", None, None).unwrap();
    assert_eq!(added.len(), 3);
    assert_eq!(ArchiveEngine::search_entries(&added, "alpha", false).len(), 0);
    assert_eq!(ArchiveEngine::search_entries(&added, "a_copy", false).len(), 1);
    assert_eq!(ArchiveEngine::find_duplicates(&added).len(), 1);

    assert!(engine.rename_entry_in_archive(&empty_zip, "a.txt", "renamed_a.txt", "", None, None).ok());
    assert!(engine.delete_entries_from_archive(&empty_zip, &["b.txt".into(), "a_copy.txt".into()], "", None, None).ok());
    let (_, after_mod) = engine.open_and_list(&empty_zip, "", None, None).unwrap();
    assert_eq!(after_mod.len(), 1);
    assert_eq!(after_mod[0].path, "renamed_a.txt");

    // 3. In-memory safe preview
    let bytes = engine.extract_entry_to_memory(&empty_zip, "renamed_a.txt", 4096, "", None, None).unwrap();
    let pv = build_preview("renamed_a.txt", &bytes, bytes.len() as u64);
    assert_eq!(pv.kind, PreviewKind::PlainText);
    assert_eq!(pv.text_content, "Alpha Content");

    // 4. Convert ZIP -> 7Z
    let target_arc = tmp.path().join(if engine.is_seven_zip_available() { "converted.7z" } else { "converted.tar.zst" });
    let conv_co = CreateOptions {
        output_path: target_arc.to_string_lossy().into_owned(),
        format: if engine.is_seven_zip_available() { ArchiveFormat::SevenZip } else { ArchiveFormat::TarZst },
        test_after_creation: true,
        ..Default::default()
    };
    assert!(engine.convert_archive(&empty_zip, &conv_co, "", None, None, None).ok());
    let (_, conv_list) = engine.open_and_list(&target_arc, "", None, None).unwrap();
    assert_eq!(conv_list.len(), 1);

    // 5. Cancellation honored immediately
    let ctrl = OperationControl::new();
    ctrl.request_cancel();
    let cancel_eo = ExtractOptions {
        destination_dir: tmp.path().join("cancel_out").to_string_lossy().into_owned(),
        ..Default::default()
    };
    assert!(!engine.extract(&target_arc, &cancel_eo, None, None, None, Some(&ctrl)).ok());
}

#[test]
fn rust_platform_and_logger_work() {
    assert!(!platform::os_version_summary().is_empty());
    let accent = platform::system_accent_color_hex();
    assert!(accent.starts_with('#') && accent.len() == 7);

    let tmp = ScopedTempDir::new("log_test").unwrap();
    let log_file = tmp.path().join("test.log");
    logger::set_log_file(&log_file);
    logger::set_min_level(LogLevel::Info);
    logger::set_enabled(true);
    logger::log(LogLevel::Debug, "test", "filtered out");
    logger::log(LogLevel::Info, "test", "rust logger active");
    logger::set_enabled(false);

    let content = fs::read_to_string(&log_file).unwrap();
    assert!(content.contains("rust logger active"));
    assert!(!content.contains("filtered out"));
}
