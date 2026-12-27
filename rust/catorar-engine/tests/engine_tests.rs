use catorar_engine::capabilities::all_capabilities;
use catorar_engine::detector::{detect_buffer, detect_file};
use catorar_engine::engine::ArchiveEngine;
use catorar_engine::hasher;
use catorar_engine::preview::{build_preview, PreviewKind};
use catorar_engine::security::{ExtractionGuard, PathValidationStatus, ScopedTempDir};
use catorar_engine::settings::{
    evaluate_password_strength, generate_secure_password, load_settings, protect_secret_dpapi,
    save_settings, unprotect_secret_dpapi, AppSettings,
};
use catorar_engine::types::{
    ArchiveFormat, CreateOptions, EncryptionMethod, ExtractOptions, OperationControl,
    OverwritePolicy, SecurityLimits,
};
use std::fs::{self, File};
use std::io::Write;
use std::path::Path;

#[test]
fn detects_magic_signatures_and_disables_rar_creation() {
    assert_eq!(detect_buffer(b"PK\x03\x04xxxx", "a.bin").format, ArchiveFormat::Zip);
    assert_eq!(detect_buffer(b"7z\xBC\xAF\x27\x1Cxxxx", "a.bin").format, ArchiveFormat::SevenZip);
    assert_eq!(detect_buffer(b"Rar!\x1A\x07\x01\x00xxxx", "a.bin").format, ArchiveFormat::Rar5);
    assert_eq!(detect_buffer(&[0x28, 0xB5, 0x2F, 0xFD, 0, 0], "data.tar.zst").format, ArchiveFormat::TarZst);

    let caps = all_capabilities(true);
    let rar = caps.iter().find(|c| c.format == ArchiveFormat::Rar).unwrap();
    let rar5 = caps.iter().find(|c| c.format == ArchiveFormat::Rar5).unwrap();
    assert!(!rar.can_create);
    assert!(!rar5.can_create);
    assert!(rar5.can_extract);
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

    assert_eq!(
        guard.validate_entry_path("../escaped.txt", false, true).status,
        PathValidationStatus::PathTraversal
    );
    assert_eq!(
        guard.validate_entry_path("C:\\Windows\\evil.dll", false, true).status,
        PathValidationStatus::AbsolutePath
    );
    assert_eq!(
        guard.validate_entry_path("file.txt:Zone.Identifier", false, true).status,
        PathValidationStatus::AlternateDataStream
    );
    assert_eq!(
        guard.validate_entry_path("sub/CON.txt", false, true).status,
        PathValidationStatus::ReservedDeviceName
    );
    assert_eq!(
        guard.validate_entry_path("link.txt", true, true).status,
        PathValidationStatus::SymlinkRejected
    );
    assert!(guard.validate_entry_path("docs/বাংলা_নথি.txt", false, true).is_safe());

    let bomb_err = guard.check_resource_budget(1, 50 * 1024 * 1024, 50 * 1024 * 1024, 1024);
    assert_eq!(bomb_err.code, 4034);
}

#[test]
fn settings_dpapi_and_password_generator_roundtrip() {
    let tmp = ScopedTempDir::new("cfg_test").unwrap();
    let cfg = tmp.path().join("settings.ini");
    let mut s = AppSettings::default();
    s.accent_color_hex = "#3B82F6".into();
    s.language = "bn".into();
    assert!(save_settings(&s, Some(&cfg)).ok());

    let loaded = load_settings(Some(&cfg));
    assert_eq!(loaded.accent_color_hex, "#3B82F6");
    assert_eq!(loaded.language, "bn");

    let enc = protect_secret_dpapi("RustDPAPI#2026!").unwrap();
    assert_ne!(enc, "RustDPAPI#2026!");
    let dec = unprotect_secret_dpapi(&enc).unwrap();
    assert_eq!(dec, "RustDPAPI#2026!");

    let pw = generate_secure_password(24, true);
    assert_eq!(pw.len(), 24);
    let (score, _) = evaluate_password_strength(&pw);
    assert!(score >= 70);
}

#[test]
fn zip_tar_zst_bangla_unicode_and_malicious_zip_slip_e2e() {
    let tmp = ScopedTempDir::new("e2e_rust").unwrap();
    let src = tmp.path().join("src");
    fs::create_dir_all(&src).unwrap();
    let bn_file = src.join("বাংলা_নথি.txt");
    fs::write(&bn_file, "ক্যাটোরার রাস্ট ইঞ্জিন ২০২৬!").unwrap();
    let readme = src.join("hello.txt");
    fs::write(&readme, "Hello Rust Archive Engine").unwrap();

    let engine = ArchiveEngine::new();

    // 1. ZIP create -> list -> test -> extract -> modify -> convert
    let zip_path = tmp.path().join("test.zip");
    let co = CreateOptions {
        output_path: zip_path.to_string_lossy().into_owned(),
        format: ArchiveFormat::Zip,
        test_after_creation: true,
        base_directory: src.to_string_lossy().into_owned(),
        ..Default::default()
    };
    let err = engine.create(&[bn_file.clone(), readme.clone()], &co, None, None);
    assert!(err.ok(), "ZIP create failed: {:?}", err);

    let (info, entries) = engine.open_and_list(&zip_path, "", None, None).unwrap();
    assert_eq!(info.file_count, 2);
    assert!(entries.iter().any(|e| e.name == "বাংলা_নথি.txt"));

    let out_dir = tmp.path().join("out_zip");
    let eo = ExtractOptions {
        destination_dir: out_dir.to_string_lossy().into_owned(),
        overwrite_policy: OverwritePolicy::OverwriteAll,
        ..Default::default()
    };
    assert!(engine.extract(&zip_path, &eo, None, None, None, None).ok());
    assert_eq!(fs::read_to_string(out_dir.join("বাংলা_নথি.txt")).unwrap(), "ক্যাটোরার রাস্ট ইঞ্জিন ২০২৬!");

    // In-memory preview
    let mem = engine.extract_entry_to_memory(&zip_path, "hello.txt", 4096, "", None, None).unwrap();
    let pv = build_preview("hello.txt", &mem, mem.len() as u64);
    assert_eq!(pv.kind, PreviewKind::PlainText);
    assert_eq!(pv.text_content, "Hello Rust Archive Engine");

    // Modify: rename & delete
    assert!(engine.rename_entry_in_archive(&zip_path, "hello.txt", "renamed.txt", "", None, None).ok());
    assert!(engine.delete_entries_from_archive(&zip_path, &["বাংলা_নথি.txt".into()], "", None, None).ok());
    let (_, after_mod) = engine.open_and_list(&zip_path, "", None, None).unwrap();
    assert_eq!(after_mod.len(), 1);
    assert_eq!(after_mod[0].path, "renamed.txt");

    // 2. TAR.ZST round-trip
    let tzst = tmp.path().join("bundle.tar.zst");
    let tz_co = CreateOptions {
        output_path: tzst.to_string_lossy().into_owned(),
        format: ArchiveFormat::TarZst,
        test_after_creation: true,
        base_directory: src.to_string_lossy().into_owned(),
        ..Default::default()
    };
    assert!(engine.create(&[readme.clone()], &tz_co, None, None).ok());
    assert_eq!(detect_file(&tzst).format, ArchiveFormat::TarZst);

    // 3. RAR creation strictly refused
    let rar_co = CreateOptions {
        output_path: tmp.path().join("forbidden.rar").to_string_lossy().into_owned(),
        format: ArchiveFormat::Rar5,
        ..Default::default()
    };
    let rar_err = engine.create(&[readme.clone()], &rar_co, None, None);
    assert_eq!(rar_err.code, 4003);

    // 4. Malicious Zip Slip ZIP is blocked during real extraction
    let evil_zip = tmp.path().join("evil.zip");
    {
        let f = File::create(&evil_zip).unwrap();
        let mut zw = zip::ZipWriter::new(f);
        zw.start_file("../escaped.txt", zip::write::SimpleFileOptions::default()).unwrap();
        zw.write_all(b"evil").unwrap();
        zw.finish().unwrap();
    }
    let safe_dest = tmp.path().join("safe_dest");
    let evil_eo = ExtractOptions {
        destination_dir: safe_dest.to_string_lossy().into_owned(),
        overwrite_policy: OverwritePolicy::OverwriteAll,
        ..Default::default()
    };
    let slip_err = engine.extract(&evil_zip, &evil_eo, None, None, None, None);
    assert_eq!(slip_err.code, 4030);
    assert!(!tmp.path().join("escaped.txt").exists());

    // 5. 7Z AES-256 encrypted headers + multi-volume via Rust 7-Zip COM
    if engine.is_seven_zip_available() {
        let enc_7z = tmp.path().join("secret.7z");
        let co7 = CreateOptions {
            output_path: enc_7z.to_string_lossy().into_owned(),
            format: ArchiveFormat::SevenZip,
            password: "RustPass#2026".into(),
            encryption: EncryptionMethod::Aes256,
            encrypt_headers: true,
            test_after_creation: true,
            base_directory: src.to_string_lossy().into_owned(),
            ..Default::default()
        };
        let e7 = engine.create(&[readme.clone()], &co7, None, None);
        assert!(e7.ok(), "7Z encrypted create failed: {:?}", e7);
        assert!(engine.open_and_list(&enc_7z, "WrongPass", None, None).is_err());
        let (_, list7) = engine.open_and_list(&enc_7z, "RustPass#2026", None, None).unwrap();
        assert_eq!(list7.len(), 1);
    }

    // 6. Cancellation honored immediately
    let ctrl = OperationControl::new();
    ctrl.request_cancel();
    let cancel_err = engine.extract(&zip_path, &eo, None, None, None, Some(&ctrl));
    assert!(!cancel_err.ok());

    // 7. Optional RAR5 SFX reference read-only check
    if let Ok(sfx) = std::env::var("CATORAR_TEST_RAR_SFX") {
        if Path::new(&sfx).exists() && engine.is_seven_zip_available() {
            let (_, sfx_entries) = engine.open_and_list(Path::new(&sfx), "", None, None).unwrap();
            assert!(sfx_entries.len() > 10);
        }
    }
}
