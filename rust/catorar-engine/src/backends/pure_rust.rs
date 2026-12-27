use crate::backends::{
    collect_input_items, entry_basename, matches_selection, normalize_archive_path,
    resolve_overwrite_target, set_file_mtime_unix, ArchiveBackend, TargetResolution,
};
use crate::capabilities::format_display_name;
use crate::security::ExtractionGuard;
use crate::types::{
    ArchiveEntry, ArchiveFormat, ArchiveInfo, CompressionLevel, CompressionMethod, CreateOptions,
    EncryptionMethod, EngineError, EngineResult, ExtractOptions, OperationControl,
    OverwriteCallback, PasswordCallback, ProgressCallback, ProgressSnapshot, TestReport,
};
use std::fs::{self, File};
use std::io::{self, BufReader, BufWriter, Read, Write};
use std::path::{Path, PathBuf};
use std::time::Instant;
use zip::unstable::write::FileOptionsExt;

pub struct PureRustBackend;

impl PureRustBackend {
    pub fn new() -> Self {
        Self
    }

    fn map_zip_method(method: CompressionMethod, level: CompressionLevel) -> zip::CompressionMethod {
        if level == CompressionLevel::Store || method == CompressionMethod::Copy {
            return zip::CompressionMethod::Stored;
        }
        match method {
            CompressionMethod::Bzip2 => zip::CompressionMethod::Bzip2,
            CompressionMethod::Zstd => zip::CompressionMethod::Zstd,
            _ => zip::CompressionMethod::Deflated,
        }
    }

    fn zip_level(level: CompressionLevel, method: zip::CompressionMethod) -> Option<i64> {
        match method {
            zip::CompressionMethod::Stored => None,
            zip::CompressionMethod::Zstd => Some(match level {
                CompressionLevel::Store => 1,
                CompressionLevel::Fastest => 1,
                CompressionLevel::Fast => 3,
                CompressionLevel::Normal => 6,
                CompressionLevel::Maximum => 12,
                CompressionLevel::Ultra => 19,
            }),
            _ => Some(match level {
                CompressionLevel::Store => 0,
                CompressionLevel::Fastest => 1,
                CompressionLevel::Fast => 3,
                CompressionLevel::Normal => 6,
                CompressionLevel::Maximum => 8,
                CompressionLevel::Ultra => 9,
            }),
        }
    }

    fn open_stream_reader(path: &Path, fmt: ArchiveFormat) -> EngineResult<Box<dyn Read>> {
        let f = File::open(path).map_err(|e| {
            EngineError::make(2101, "Failed to open archive file", format!("{}: {e}", path.display()))
        })?;
        let br = BufReader::with_capacity(256 * 1024, f);
        let reader: Box<dyn Read> = match fmt {
            ArchiveFormat::Tar => Box::new(br),
            ArchiveFormat::TarGz | ArchiveFormat::Gzip => Box::new(flate2::read::MultiGzDecoder::new(br)),
            ArchiveFormat::TarBz2 | ArchiveFormat::Bzip2 => Box::new(bzip2::read::MultiBzDecoder::new(br)),
            ArchiveFormat::TarXz | ArchiveFormat::Xz => Box::new(xz2::read::XzDecoder::new_multi_decoder(br)),
            ArchiveFormat::TarZst | ArchiveFormat::Zstd => Box::new(
                zstd::stream::read::Decoder::new(br)
                    .map_err(|e| EngineError::make(2102, "Failed to initialize Zstandard decoder", e.to_string()))?,
            ),
            ArchiveFormat::Lz4 => Box::new(lz4_flex::frame::FrameDecoder::new(br)),
            _ => {
                return Err(EngineError::make(
                    2103,
                    "Unsupported stream format for PureRustBackend",
                    format!("{fmt:?}"),
                ))
            }
        };
        Ok(reader)
    }

    fn single_stream_inner_name(archive_path: &Path) -> String {
        let stem = archive_path
            .file_stem()
            .and_then(|s| s.to_str())
            .unwrap_or("payload");
        if stem.is_empty() {
            "payload".into()
        } else {
            stem.to_string()
        }
    }

    fn is_zip_family(fmt: ArchiveFormat) -> bool {
        matches!(
            fmt,
            ArchiveFormat::Zip
                | ArchiveFormat::Zipx
                | ArchiveFormat::Apk
                | ArchiveFormat::Jar
                | ArchiveFormat::War
                | ArchiveFormat::Ear
        )
    }

    fn is_tar_family(fmt: ArchiveFormat) -> bool {
        matches!(
            fmt,
            ArchiveFormat::Tar
                | ArchiveFormat::TarGz
                | ArchiveFormat::TarBz2
                | ArchiveFormat::TarXz
                | ArchiveFormat::TarZst
        )
    }

    fn is_single_stream(fmt: ArchiveFormat) -> bool {
        matches!(
            fmt,
            ArchiveFormat::Gzip
                | ArchiveFormat::Bzip2
                | ArchiveFormat::Xz
                | ArchiveFormat::Zstd
                | ArchiveFormat::Lz4
        )
    }

    fn zip_list(&self, path: &Path, fmt: ArchiveFormat) -> EngineResult<(ArchiveInfo, Vec<ArchiveEntry>)> {
        let f = File::open(path).map_err(|e| EngineError::make(2110, "Failed to open ZIP", e.to_string()))?;
        let phys_size = f.metadata().map(|m| m.len()).unwrap_or(0);
        let mut archive = zip::ZipArchive::new(BufReader::new(f))
            .map_err(|e| EngineError::make(2111, "Invalid or corrupted ZIP archive", e.to_string()))?;

        let mut entries = Vec::with_capacity(archive.len());
        let mut info = ArchiveInfo {
            file_path: path.to_string_lossy().into_owned(),
            format: fmt,
            format_name: format_display_name(fmt).into(),
            backend_name: self.name().into(),
            physical_size: phys_size,
            volume_count: 1,
            comment: String::from_utf8_lossy(archive.comment()).into_owned(),
            detected_volumes: vec![path.to_string_lossy().into_owned()],
            ..Default::default()
        };

        for i in 0..archive.len() {
            let zf = archive
                .by_index_raw(i)
                .map_err(|e| EngineError::make(2112, "Failed reading ZIP directory entry", e.to_string()))?;
            let norm = normalize_archive_path(zf.name());
            if norm.is_empty() {
                continue;
            }
            let is_dir = zf.is_dir() || zf.name().ends_with('/');
            let is_symlink = zf.unix_mode().map(|m| (m & 0o170000) == 0o120000).unwrap_or(false);
            let mtime = zf
                .last_modified()
                .and_then(|dt| dos_datetime_to_unix(dt))
                .unwrap_or(0);
            let entry = ArchiveEntry {
                index: i as u32,
                name: entry_basename(&norm),
                path: norm,
                uncompressed_size: zf.size(),
                compressed_size: zf.compressed_size(),
                crc32: zf.crc32(),
                has_crc: !is_dir,
                is_directory: is_dir,
                is_encrypted: zf.encrypted(),
                is_symlink,
                symlink_target: String::new(),
                modified_time_unix: mtime,
                attributes: zf.unix_mode().unwrap_or(0),
                method: format!("{:?}", zf.compression()),
                comment: zf.comment().to_string(),
            };
            if entry.is_directory {
                info.directory_count += 1;
            } else {
                info.file_count += 1;
                info.total_uncompressed_size += entry.uncompressed_size;
                info.total_compressed_size += entry.compressed_size;
            }
            if entry.is_encrypted {
                info.has_encrypted_entries = true;
            }
            if info.method_summary.is_empty() && !entry.method.is_empty() {
                info.method_summary = entry.method.clone();
            }
            entries.push(entry);
        }

        Ok((info, entries))
    }

    fn zip_extract(
        &self,
        path: &Path,
        options: &ExtractOptions,
        progress_cb: Option<ProgressCallback<'_>>,
        password_cb: Option<PasswordCallback<'_>>,
        overwrite_cb: Option<OverwriteCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineError {
        let f = match File::open(path) {
            Ok(f) => f,
            Err(e) => return EngineError::make(2120, "Failed to open ZIP for extraction", e.to_string()),
        };
        let phys_size = f.metadata().map(|m| m.len()).unwrap_or(0);
        let mut archive = match zip::ZipArchive::new(BufReader::new(f)) {
            Ok(a) => a,
            Err(e) => return EngineError::make(2121, "Failed to parse ZIP archive", e.to_string()),
        };

        let guard = ExtractionGuard::new(Path::new(&options.destination_dir), options.security_limits.clone());
        if let Err(e) = fs::create_dir_all(guard.destination_root()) {
            return EngineError::make(2122, "Failed to create destination directory", e.to_string());
        }

        let mut active_password = options.password.clone();
        let mut policy = options.overwrite_policy;
        let total_entries = archive.len() as u64;
        let mut total_expected = 0u64;
        for i in 0..archive.len() {
            if let Ok(zf) = archive.by_index_raw(i) {
                total_expected = total_expected.saturating_add(zf.size());
            }
        }

        let started = Instant::now();
        let mut total_written = 0u64;
        let mut files_done = 0u64;
        let mut buf = vec![0u8; 256 * 1024];

        for i in 0..archive.len() {
            if let Some(ctrl) = control {
                if !ctrl.wait_if_paused() {
                    return EngineError::make(4999, "Extraction cancelled by user", "");
                }
            }

            let (raw_name, is_dir, is_symlink, expected_size, mtime_unix, is_encrypted) = {
                match archive.by_index_raw(i) {
                    Ok(zf) => {
                        let raw = zf.name().to_string();
                        let dir = zf.is_dir() || raw.ends_with('/');
                        let sym = zf.unix_mode().map(|m| (m & 0o170000) == 0o120000).unwrap_or(false);
                        let mt = zf.last_modified().and_then(dos_datetime_to_unix).unwrap_or(0);
                        (raw, dir, sym, zf.size(), mt, zf.encrypted())
                    }
                    Err(e) => return EngineError::make(2123, "Corrupted ZIP entry header", e.to_string()),
                }
            };

            let norm_for_sel = normalize_archive_path(&raw_name);
            if !options.selected_paths.is_empty() && !matches_selection(&norm_for_sel, &options.selected_paths) {
                continue;
            }

            let check = guard.validate_entry_path(&raw_name, is_symlink, options.preserve_directory_structure);
            if !check.is_safe() {
                return EngineError::make(4030, check.reason, raw_name);
            }
            let target_path = PathBuf::from(&check.resolved_target_path);

            if is_dir {
                if let Err(e) = fs::create_dir_all(&target_path) {
                    return EngineError::make(2124, "Failed creating directory", e.to_string());
                }
                continue;
            }

            let final_target = match resolve_overwrite_target(
                target_path,
                expected_size,
                mtime_unix,
                &mut policy,
                overwrite_cb,
            ) {
                TargetResolution::Write(p) => p,
                TargetResolution::Skip => continue,
                TargetResolution::Cancel => return EngineError::make(4999, "Extraction cancelled by user", ""),
            };

            if let Some(parent) = final_target.parent() {
                if let Err(e) = fs::create_dir_all(parent) {
                    return EngineError::make(2125, "Failed creating parent directory", e.to_string());
                }
            }

            // Open entry (supporting password prompt/retry for encrypted ZIPs)
            let mut zf = loop {
                if !is_encrypted {
                    match archive.by_index(i) {
                        Ok(f) => break f,
                        Err(e) => return EngineError::make(2126, "Failed reading ZIP entry", e.to_string()),
                    }
                }
                if active_password.is_empty() {
                    if let Some(cb) = password_cb {
                        if let Some(p) = cb(&path.to_string_lossy(), false) {
                            active_password = p;
                        } else {
                            return EngineError::make(4010, "Password required for encrypted archive", "");
                        }
                    } else {
                        return EngineError::make(4010, "Password required for encrypted archive", "");
                    }
                }
                match archive.by_index_decrypt(i, active_password.as_bytes()) {
                    Ok(f) => break f,
                    Err(zip::result::ZipError::InvalidPassword) => {
                        if let Some(cb) = password_cb {
                            if let Some(p) = cb(&path.to_string_lossy(), true) {
                                active_password = p;
                                continue;
                            }
                        }
                        return EngineError::make(4011, "Incorrect archive password", "");
                    }
                    Err(e) => return EngineError::make(2126, "Failed decrypting ZIP entry", e.to_string()),
                }
            };

            let out_file = match File::create(&final_target) {
                Ok(f) => f,
                Err(e) => return EngineError::make(2127, "Failed creating output file", e.to_string()),
            };
            let mut writer = BufWriter::with_capacity(256 * 1024, out_file);
            let mut entry_written = 0u64;

            loop {
                if let Some(ctrl) = control {
                    if !ctrl.wait_if_paused() {
                        drop(writer);
                        let _ = fs::remove_file(&final_target);
                        return EngineError::make(4999, "Extraction cancelled by user", "");
                    }
                }
                let n = match zf.read(&mut buf) {
                    Ok(0) => break,
                    Ok(n) => n,
                    Err(e) => {
                        drop(writer);
                        let _ = fs::remove_file(&final_target);
                        return EngineError::make(2128, "Corrupted ZIP data stream or CRC mismatch", e.to_string());
                    }
                };
                entry_written += n as u64;
                total_written += n as u64;
                let budget_err = guard.check_resource_budget(files_done + 1, entry_written, total_written, phys_size);
                if !budget_err.ok() {
                    drop(writer);
                    let _ = fs::remove_file(&final_target);
                    return budget_err;
                }
                if let Err(e) = writer.write_all(&buf[..n]) {
                    drop(writer);
                    let _ = fs::remove_file(&final_target);
                    return EngineError::make(2129, "Disk write error during extraction", e.to_string());
                }
            }

            if let Err(e) = writer.flush() {
                return EngineError::make(2129, "Flush error during extraction", e.to_string());
            }
            drop(writer);

            if options.preserve_timestamps && mtime_unix > 0 {
                set_file_mtime_unix(&final_target, mtime_unix);
            }
            if options.security_limits.preserve_mark_of_the_web {
                ExtractionGuard::propagate_mark_of_the_web(path, &final_target);
            }

            files_done += 1;
            if let Some(cb) = progress_cb {
                emit_progress(
                    cb,
                    &check.normalized_relative_path,
                    entry_written,
                    expected_size,
                    total_written,
                    total_expected,
                    files_done,
                    total_entries,
                    started,
                    1,
                    "Extracting ZIP (Rust)...",
                );
            }
        }

        EngineError::success()
    }

    fn zip_create(
        &self,
        inputs: &[PathBuf],
        options: &CreateOptions,
        progress_cb: Option<ProgressCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineError {
        let base = if options.base_directory.is_empty() {
            None
        } else {
            Some(Path::new(&options.base_directory))
        };
        let items = match collect_input_items(inputs, base) {
            Ok(i) => i,
            Err(e) => return e,
        };
        let out_path = Path::new(&options.output_path);
        if let Some(p) = out_path.parent() {
            if !p.as_os_str().is_empty() {
                let _ = fs::create_dir_all(p);
            }
        }

        let file = match File::create(out_path) {
            Ok(f) => f,
            Err(e) => return EngineError::make(2140, "Failed to create output ZIP file", e.to_string()),
        };
        let mut zw = zip::ZipWriter::new(BufWriter::with_capacity(256 * 1024, file));
        if !options.comment.is_empty() {
            zw.set_comment(options.comment.clone());
        }

        let zip_method = Self::map_zip_method(options.method, options.level);
        let zip_lvl = Self::zip_level(options.level, zip_method);
        let total_files = items.iter().filter(|i| !i.is_dir).count() as u64;
        let total_expected: u64 = items.iter().map(|i| i.size).sum();
        let started = Instant::now();
        let mut total_done = 0u64;
        let mut files_done = 0u64;
        let mut buf = vec![0u8; 256 * 1024];

        for item in &items {
            if let Some(ctrl) = control {
                if !ctrl.wait_if_paused() {
                    return EngineError::make(4999, "Compression cancelled by user", "");
                }
            }

            let mut file_opts = zip::write::SimpleFileOptions::default()
                .compression_method(zip_method)
                .large_file(item.size >= 0xFFFF_FFFF);
            if let Some(lvl) = zip_lvl {
                file_opts = file_opts.compression_level(Some(lvl));
            }
            if !options.password.is_empty() && options.encryption != EncryptionMethod::None {
                file_opts = match options.encryption {
                    EncryptionMethod::Aes256 => {
                        file_opts.with_aes_encryption(zip::AesMode::Aes256, &options.password)
                    }
                    EncryptionMethod::ZipCrypto => {
                        file_opts.with_deprecated_encryption(options.password.as_bytes())
                    }
                    EncryptionMethod::None => file_opts,
                };
            }

            if item.is_dir {
                let dir_name = if item.archive_path.ends_with('/') {
                    item.archive_path.clone()
                } else {
                    format!("{}/", item.archive_path)
                };
                if let Err(e) = zw.add_directory(dir_name, file_opts) {
                    return EngineError::make(2141, "Failed adding directory to ZIP", e.to_string());
                }
                continue;
            }

            if let Err(e) = zw.start_file(&item.archive_path, file_opts) {
                return EngineError::make(2142, "Failed starting ZIP entry", e.to_string());
            }
            let mut src = match File::open(&item.disk_path) {
                Ok(f) => f,
                Err(e) => return EngineError::make(2143, "Failed reading source file", e.to_string()),
            };
            let mut entry_done = 0u64;
            loop {
                if let Some(ctrl) = control {
                    if !ctrl.wait_if_paused() {
                        return EngineError::make(4999, "Compression cancelled by user", "");
                    }
                }
                let n = match src.read(&mut buf) {
                    Ok(0) => break,
                    Ok(n) => n,
                    Err(e) => return EngineError::make(2144, "Read error while compressing", e.to_string()),
                };
                if let Err(e) = zw.write_all(&buf[..n]) {
                    return EngineError::make(2145, "Write error while compressing ZIP", e.to_string());
                }
                entry_done += n as u64;
                total_done += n as u64;
            }
            files_done += 1;
            if let Some(cb) = progress_cb {
                emit_progress(
                    cb,
                    &item.archive_path,
                    entry_done,
                    item.size,
                    total_done,
                    total_expected,
                    files_done,
                    total_files,
                    started,
                    1,
                    "Compressing ZIP (Rust)...",
                );
            }
        }

        if let Err(e) = zw.finish() {
            return EngineError::make(2146, "Failed finalizing ZIP archive", e.to_string());
        }
        EngineError::success()
    }

    fn tar_list(&self, path: &Path, fmt: ArchiveFormat) -> EngineResult<(ArchiveInfo, Vec<ArchiveEntry>)> {
        let phys_size = fs::metadata(path).map(|m| m.len()).unwrap_or(0);
        let reader = Self::open_stream_reader(path, fmt)?;
        let mut tar_arc = tar::Archive::new(reader);

        let mut info = ArchiveInfo {
            file_path: path.to_string_lossy().into_owned(),
            format: fmt,
            format_name: format_display_name(fmt).into(),
            backend_name: self.name().into(),
            physical_size: phys_size,
            volume_count: 1,
            is_solid: fmt != ArchiveFormat::Tar,
            method_summary: format_display_name(fmt).into(),
            detected_volumes: vec![path.to_string_lossy().into_owned()],
            ..Default::default()
        };

        let mut entries = Vec::new();
        let iter = tar_arc
            .entries()
            .map_err(|e| EngineError::make(2201, "Failed reading TAR entries", e.to_string()))?;

        for (idx, item) in iter.enumerate() {
            let entry = item.map_err(|e| EngineError::make(2202, "Corrupted TAR header", e.to_string()))?;
            let raw_path = entry
                .path()
                .map_err(|e| EngineError::make(2203, "Invalid TAR path", e.to_string()))?
                .to_string_lossy()
                .into_owned();
            let norm = normalize_archive_path(&raw_path);
            if norm.is_empty() {
                continue;
            }
            let etype = entry.header().entry_type();
            let is_dir = etype.is_dir();
            let is_symlink = etype.is_symlink() || etype.is_hard_link();
            let size = entry.header().size().unwrap_or(0);
            let mtime = entry.header().mtime().unwrap_or(0) as i64;
            let ae = ArchiveEntry {
                index: idx as u32,
                name: entry_basename(&norm),
                path: norm,
                uncompressed_size: size,
                compressed_size: 0,
                crc32: 0,
                has_crc: false,
                is_directory: is_dir,
                is_encrypted: false,
                is_symlink,
                symlink_target: entry
                    .link_name()
                    .ok()
                    .flatten()
                    .map(|l| l.to_string_lossy().into_owned())
                    .unwrap_or_default(),
                modified_time_unix: mtime,
                attributes: entry.header().mode().unwrap_or(0),
                method: info.method_summary.clone(),
                comment: String::new(),
            };
            if ae.is_directory {
                info.directory_count += 1;
            } else {
                info.file_count += 1;
                info.total_uncompressed_size += ae.uncompressed_size;
            }
            entries.push(ae);
        }
        info.total_compressed_size = phys_size;
        Ok((info, entries))
    }

    fn tar_extract(
        &self,
        path: &Path,
        fmt: ArchiveFormat,
        options: &ExtractOptions,
        progress_cb: Option<ProgressCallback<'_>>,
        overwrite_cb: Option<OverwriteCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineError {
        let phys_size = fs::metadata(path).map(|m| m.len()).unwrap_or(0);
        let reader = match Self::open_stream_reader(path, fmt) {
            Ok(r) => r,
            Err(e) => return e,
        };
        let mut tar_arc = tar::Archive::new(reader);
        let guard = ExtractionGuard::new(Path::new(&options.destination_dir), options.security_limits.clone());
        if let Err(e) = fs::create_dir_all(guard.destination_root()) {
            return EngineError::make(2210, "Failed creating destination directory", e.to_string());
        }

        let iter = match tar_arc.entries() {
            Ok(it) => it,
            Err(e) => return EngineError::make(2211, "Failed reading TAR archive", e.to_string()),
        };

        let mut policy = options.overwrite_policy;
        let started = Instant::now();
        let mut total_written = 0u64;
        let mut files_done = 0u64;
        let mut buf = vec![0u8; 256 * 1024];

        for item in iter {
            if let Some(ctrl) = control {
                if !ctrl.wait_if_paused() {
                    return EngineError::make(4999, "Extraction cancelled by user", "");
                }
            }
            let mut entry = match item {
                Ok(e) => e,
                Err(e) => return EngineError::make(2212, "Corrupted TAR entry", e.to_string()),
            };
            let raw_path = match entry.path() {
                Ok(p) => p.to_string_lossy().into_owned(),
                Err(e) => return EngineError::make(2213, "Invalid TAR path", e.to_string()),
            };
            let norm_for_sel = normalize_archive_path(&raw_path);
            if !options.selected_paths.is_empty() && !matches_selection(&norm_for_sel, &options.selected_paths) {
                continue;
            }
            let etype = entry.header().entry_type();
            let is_dir = etype.is_dir();
            let is_symlink = etype.is_symlink() || etype.is_hard_link();
            let size = entry.header().size().unwrap_or(0);
            let mtime = entry.header().mtime().unwrap_or(0) as i64;

            let check = guard.validate_entry_path(&raw_path, is_symlink, options.preserve_directory_structure);
            if !check.is_safe() {
                return EngineError::make(4030, check.reason, raw_path);
            }
            let target_path = PathBuf::from(&check.resolved_target_path);

            if is_dir {
                let _ = fs::create_dir_all(&target_path);
                continue;
            }
            let final_target = match resolve_overwrite_target(target_path, size, mtime, &mut policy, overwrite_cb) {
                TargetResolution::Write(p) => p,
                TargetResolution::Skip => continue,
                TargetResolution::Cancel => return EngineError::make(4999, "Extraction cancelled by user", ""),
            };
            if let Some(parent) = final_target.parent() {
                let _ = fs::create_dir_all(parent);
            }

            let out_file = match File::create(&final_target) {
                Ok(f) => f,
                Err(e) => return EngineError::make(2214, "Failed creating output file", e.to_string()),
            };
            let mut writer = BufWriter::with_capacity(256 * 1024, out_file);
            let mut entry_written = 0u64;
            loop {
                if let Some(ctrl) = control {
                    if !ctrl.wait_if_paused() {
                        drop(writer);
                        let _ = fs::remove_file(&final_target);
                        return EngineError::make(4999, "Extraction cancelled by user", "");
                    }
                }
                let n = match entry.read(&mut buf) {
                    Ok(0) => break,
                    Ok(n) => n,
                    Err(e) => {
                        drop(writer);
                        let _ = fs::remove_file(&final_target);
                        return EngineError::make(2215, "TAR stream read error", e.to_string());
                    }
                };
                entry_written += n as u64;
                total_written += n as u64;
                let budget_err = guard.check_resource_budget(files_done + 1, entry_written, total_written, phys_size);
                if !budget_err.ok() {
                    drop(writer);
                    let _ = fs::remove_file(&final_target);
                    return budget_err;
                }
                if let Err(e) = writer.write_all(&buf[..n]) {
                    drop(writer);
                    let _ = fs::remove_file(&final_target);
                    return EngineError::make(2216, "Disk write error", e.to_string());
                }
            }
            let _ = writer.flush();
            drop(writer);

            if options.preserve_timestamps && mtime > 0 {
                set_file_mtime_unix(&final_target, mtime);
            }
            if options.security_limits.preserve_mark_of_the_web {
                ExtractionGuard::propagate_mark_of_the_web(path, &final_target);
            }
            files_done += 1;
            if let Some(cb) = progress_cb {
                emit_progress(
                    cb,
                    &check.normalized_relative_path,
                    entry_written,
                    size,
                    total_written,
                    total_written,
                    files_done,
                    files_done,
                    started,
                    1,
                    "Extracting TAR (Rust)...",
                );
            }
        }
        EngineError::success()
    }

    fn tar_create(
        &self,
        inputs: &[PathBuf],
        options: &CreateOptions,
        progress_cb: Option<ProgressCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineError {
        let base = if options.base_directory.is_empty() {
            None
        } else {
            Some(Path::new(&options.base_directory))
        };
        let items = match collect_input_items(inputs, base) {
            Ok(i) => i,
            Err(e) => return e,
        };
        let out_path = Path::new(&options.output_path);
        if let Some(p) = out_path.parent() {
            if !p.as_os_str().is_empty() {
                let _ = fs::create_dir_all(p);
            }
        }
        let file = match File::create(out_path) {
            Ok(f) => f,
            Err(e) => return EngineError::make(2220, "Failed creating output TAR file", e.to_string()),
        };
        let bw = BufWriter::with_capacity(256 * 1024, file);

        let write_tar = |writer: Box<dyn Write>| -> EngineError {
            let mut builder = tar::Builder::new(writer);
            let total_files = items.iter().filter(|i| !i.is_dir).count() as u64;
            let total_expected: u64 = items.iter().map(|i| i.size).sum();
            let started = Instant::now();
            let mut total_done = 0u64;
            let mut files_done = 0u64;

            for item in &items {
                if let Some(ctrl) = control {
                    if !ctrl.wait_if_paused() {
                        return EngineError::make(4999, "Compression cancelled by user", "");
                    }
                }
                if item.is_dir {
                    if let Err(e) = builder.append_dir(&item.archive_path, &item.disk_path) {
                        return EngineError::make(2221, "Failed adding directory to TAR", e.to_string());
                    }
                    continue;
                }
                if let Err(e) = builder.append_path_with_name(&item.disk_path, &item.archive_path) {
                    return EngineError::make(2222, "Failed adding file to TAR", e.to_string());
                }
                total_done += item.size;
                files_done += 1;
                if let Some(cb) = progress_cb {
                    emit_progress(
                        cb,
                        &item.archive_path,
                        item.size,
                        item.size,
                        total_done,
                        total_expected,
                        files_done,
                        total_files,
                        started,
                        options.thread_count.max(1),
                        "Compressing TAR (Rust)...",
                    );
                }
            }
            let mut inner = match builder.into_inner() {
                Ok(w) => w,
                Err(e) => return EngineError::make(2223, "Failed finalizing TAR stream", e.to_string()),
            };
            if let Err(e) = inner.flush() {
                return EngineError::make(2224, "Failed flushing TAR stream", e.to_string());
            }
            EngineError::success()
        };

        let threads = if options.thread_count > 0 {
            options.thread_count
        } else {
            std::thread::available_parallelism()
                .map(|n| n.get() as u32)
                .unwrap_or(4)
        };

        match options.format {
            ArchiveFormat::Tar => write_tar(Box::new(bw)),
            ArchiveFormat::TarGz => {
                let lvl = flate2::Compression::new(options.level as u32);
                let enc = flate2::write::GzEncoder::new(bw, lvl);
                let mut builder = tar::Builder::new(enc);
                let err = append_tar_items(&mut builder, &items, progress_cb, control, 1);
                if !err.ok() {
                    return err;
                }
                match builder.into_inner().and_then(|e| e.finish()) {
                    Ok(_) => EngineError::success(),
                    Err(e) => EngineError::make(2225, "Failed finishing TAR.GZ", e.to_string()),
                }
            }
            ArchiveFormat::TarBz2 => {
                let lvl = match options.level {
                    CompressionLevel::Store | CompressionLevel::Fastest => bzip2::Compression::fast(),
                    CompressionLevel::Maximum | CompressionLevel::Ultra => bzip2::Compression::best(),
                    _ => bzip2::Compression::default(),
                };
                let enc = bzip2::write::BzEncoder::new(bw, lvl);
                let mut builder = tar::Builder::new(enc);
                let err = append_tar_items(&mut builder, &items, progress_cb, control, 1);
                if !err.ok() {
                    return err;
                }
                match builder.into_inner().and_then(|e| e.finish()) {
                    Ok(_) => EngineError::success(),
                    Err(e) => EngineError::make(2226, "Failed finishing TAR.BZ2", e.to_string()),
                }
            }
            ArchiveFormat::TarXz => {
                let preset = (options.level as u32).clamp(0, 9);
                let enc = xz2::write::XzEncoder::new(bw, preset);
                let mut builder = tar::Builder::new(enc);
                let err = append_tar_items(&mut builder, &items, progress_cb, control, 1);
                if !err.ok() {
                    return err;
                }
                match builder.into_inner().and_then(|e| e.finish()) {
                    Ok(_) => EngineError::success(),
                    Err(e) => EngineError::make(2227, "Failed finishing TAR.XZ", e.to_string()),
                }
            }
            ArchiveFormat::TarZst => {
                let zlvl = match options.level {
                    CompressionLevel::Store | CompressionLevel::Fastest => 1,
                    CompressionLevel::Fast => 3,
                    CompressionLevel::Normal => 5,
                    CompressionLevel::Maximum => 11,
                    CompressionLevel::Ultra => 17,
                };
                let mut enc = match zstd::stream::write::Encoder::new(bw, zlvl) {
                    Ok(e) => e,
                    Err(e) => return EngineError::make(2228, "Failed initializing Zstd encoder", e.to_string()),
                };
                let _ = enc.multithread(threads);
                let mut builder = tar::Builder::new(enc);
                let err = append_tar_items(&mut builder, &items, progress_cb, control, threads);
                if !err.ok() {
                    return err;
                }
                match builder.into_inner().and_then(|e| e.finish()) {
                    Ok(_) => EngineError::success(),
                    Err(e) => EngineError::make(2229, "Failed finishing TAR.ZST", e.to_string()),
                }
            }
            _ => EngineError::make(2230, "Unsupported TAR format", format!("{:?}", options.format)),
        }
    }

    fn single_stream_create(
        &self,
        inputs: &[PathBuf],
        options: &CreateOptions,
        control: Option<&OperationControl>,
    ) -> EngineError {
        let src_path = match inputs.iter().find(|p| p.is_file()) {
            Some(p) => p,
            None => {
                return EngineError::make(
                    2240,
                    "Single-stream format requires a single input file",
                    format!("{:?}", options.format),
                )
            }
        };
        if let Some(ctrl) = control {
            if !ctrl.wait_if_paused() {
                return EngineError::make(4999, "Compression cancelled by user", "");
            }
        }
        let mut src = match File::open(src_path) {
            Ok(f) => BufReader::with_capacity(256 * 1024, f),
            Err(e) => return EngineError::make(2241, "Failed opening source file", e.to_string()),
        };
        let out_path = Path::new(&options.output_path);
        if let Some(p) = out_path.parent() {
            if !p.as_os_str().is_empty() {
                let _ = fs::create_dir_all(p);
            }
        }
        let dst = match File::create(out_path) {
            Ok(f) => BufWriter::with_capacity(256 * 1024, f),
            Err(e) => return EngineError::make(2242, "Failed creating output stream", e.to_string()),
        };

        let res: io::Result<()> = match options.format {
            ArchiveFormat::Gzip => {
                let mut enc = flate2::write::GzEncoder::new(dst, flate2::Compression::new(options.level as u32));
                io::copy(&mut src, &mut enc).and_then(|_| enc.finish().map(|_| ()))
            }
            ArchiveFormat::Bzip2 => {
                let mut enc = bzip2::write::BzEncoder::new(dst, bzip2::Compression::default());
                io::copy(&mut src, &mut enc).and_then(|_| enc.finish().map(|_| ()))
            }
            ArchiveFormat::Xz => {
                let mut enc = xz2::write::XzEncoder::new(dst, (options.level as u32).clamp(0, 9));
                io::copy(&mut src, &mut enc).and_then(|_| enc.finish().map(|_| ()))
            }
            ArchiveFormat::Zstd => {
                let mut enc = match zstd::stream::write::Encoder::new(dst, 3) {
                    Ok(e) => e,
                    Err(e) => return EngineError::make(2243, "Failed Zstd init", e.to_string()),
                };
                let threads = if options.thread_count > 0 {
                    options.thread_count
                } else {
                    std::thread::available_parallelism().map(|n| n.get() as u32).unwrap_or(4)
                };
                let _ = enc.multithread(threads);
                io::copy(&mut src, &mut enc).and_then(|_| enc.finish().map(|_| ()))
            }
            ArchiveFormat::Lz4 => {
                let mut enc = lz4_flex::frame::FrameEncoder::new(dst);
                io::copy(&mut src, &mut enc)
                    .and_then(|_| enc.finish().map(|_| ()).map_err(io::Error::other))
            }
            _ => return EngineError::make(2244, "Unsupported single-stream format", ""),
        };

        match res {
            Ok(_) => EngineError::success(),
            Err(e) => EngineError::make(2245, "Compression stream error", e.to_string()),
        }
    }
}

fn append_tar_items<W: Write>(
    builder: &mut tar::Builder<W>,
    items: &[crate::backends::InputItem],
    progress_cb: Option<ProgressCallback<'_>>,
    control: Option<&OperationControl>,
    threads: u32,
) -> EngineError {
    let total_files = items.iter().filter(|i| !i.is_dir).count() as u64;
    let total_expected: u64 = items.iter().map(|i| i.size).sum();
    let started = Instant::now();
    let mut total_done = 0u64;
    let mut files_done = 0u64;

    for item in items {
        if let Some(ctrl) = control {
            if !ctrl.wait_if_paused() {
                return EngineError::make(4999, "Compression cancelled by user", "");
            }
        }
        if item.is_dir {
            if let Err(e) = builder.append_dir(&item.archive_path, &item.disk_path) {
                return EngineError::make(2221, "Failed adding directory to TAR", e.to_string());
            }
            continue;
        }
        if let Err(e) = builder.append_path_with_name(&item.disk_path, &item.archive_path) {
            return EngineError::make(2222, "Failed adding file to TAR", e.to_string());
        }
        total_done += item.size;
        files_done += 1;
        if let Some(cb) = progress_cb {
            emit_progress(
                cb,
                &item.archive_path,
                item.size,
                item.size,
                total_done,
                total_expected,
                files_done,
                total_files,
                started,
                threads,
                "Compressing TAR (Rust)...",
            );
        }
    }
    EngineError::success()
}

fn emit_progress(
    cb: ProgressCallback<'_>,
    item: &str,
    entry_done: u64,
    entry_total: u64,
    total_done: u64,
    total_expected: u64,
    files_done: u64,
    total_files: u64,
    started: Instant,
    threads: u32,
    status: &str,
) {
    let elapsed = started.elapsed().as_secs_f64();
    let speed = if elapsed > 0.001 {
        total_done as f64 / elapsed
    } else {
        0.0
    };
    let eta = if speed > 1.0 && total_expected > total_done {
        (total_expected - total_done) as f64 / speed
    } else {
        0.0
    };
    cb(&ProgressSnapshot {
        current_item: item.to_string(),
        current_file_bytes_done: entry_done,
        current_file_bytes_total: entry_total,
        total_bytes_done: total_done,
        total_bytes_expected: total_expected,
        files_processed: files_done,
        total_files,
        current_speed_bytes_per_sec: speed,
        average_speed_bytes_per_sec: speed,
        elapsed_seconds: elapsed,
        estimated_remaining_seconds: eta,
        compression_ratio: 0.0,
        active_threads: threads,
        status_text: status.to_string(),
        supports_pause: true,
    });
}

fn dos_datetime_to_unix(dt: zip::DateTime) -> Option<i64> {
    let year = dt.year() as i64;
    let month = dt.month() as i64;
    let day = dt.day() as i64;
    if !(1970..=2107).contains(&year) || !(1..=12).contains(&month) || !(1..=31).contains(&day) {
        return None;
    }
    // Howard Hinnant civil-from-days inverse
    let y = if month <= 2 { year - 1 } else { year };
    let era = if y >= 0 { y } else { y - 399 } / 400;
    let yoe = y - era * 400;
    let m_adj = if month > 2 { month - 3 } else { month + 9 };
    let doy = (153 * m_adj + 2) / 5 + day - 1;
    let doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    let days = era * 146097 + doe - 719468;
    Some(days * 86400 + (dt.hour() as i64) * 3600 + (dt.minute() as i64) * 60 + (dt.second() as i64))
}

impl ArchiveBackend for PureRustBackend {
    fn name(&self) -> &'static str {
        "Rust Native Engine"
    }

    fn version(&self) -> String {
        format!("catorar-engine {}", crate::types::APP_VERSION)
    }

    fn is_available(&self) -> bool {
        true
    }

    fn supports_read(&self, format: ArchiveFormat) -> bool {
        Self::is_zip_family(format) || Self::is_tar_family(format) || Self::is_single_stream(format)
    }

    fn supports_write(&self, format: ArchiveFormat) -> bool {
        matches!(
            format,
            ArchiveFormat::Zip
                | ArchiveFormat::Tar
                | ArchiveFormat::TarGz
                | ArchiveFormat::TarBz2
                | ArchiveFormat::TarXz
                | ArchiveFormat::TarZst
                | ArchiveFormat::Gzip
                | ArchiveFormat::Bzip2
                | ArchiveFormat::Xz
                | ArchiveFormat::Zstd
                | ArchiveFormat::Lz4
        )
    }

    fn open_and_list(
        &self,
        archive_path: &Path,
        format: ArchiveFormat,
        _password: &str,
        _password_cb: Option<PasswordCallback<'_>>,
        _control: Option<&OperationControl>,
    ) -> EngineResult<(ArchiveInfo, Vec<ArchiveEntry>)> {
        if Self::is_zip_family(format) {
            return self.zip_list(archive_path, format);
        }
        if Self::is_tar_family(format) {
            return self.tar_list(archive_path, format);
        }
        if Self::is_single_stream(format) {
            let phys_size = fs::metadata(archive_path).map(|m| m.len()).unwrap_or(0);
            let inner = Self::single_stream_inner_name(archive_path);
            let info = ArchiveInfo {
                file_path: archive_path.to_string_lossy().into_owned(),
                format,
                format_name: format_display_name(format).into(),
                backend_name: self.name().into(),
                physical_size: phys_size,
                total_compressed_size: phys_size,
                file_count: 1,
                volume_count: 1,
                method_summary: format_display_name(format).into(),
                detected_volumes: vec![archive_path.to_string_lossy().into_owned()],
                ..Default::default()
            };
            let entry = ArchiveEntry {
                index: 0,
                name: inner.clone(),
                path: inner,
                compressed_size: phys_size,
                method: info.method_summary.clone(),
                ..Default::default()
            };
            return Ok((info, vec![entry]));
        }
        Err(EngineError::make(2100, "Unsupported format in Rust Native backend", format!("{format:?}")))
    }

    fn extract(
        &self,
        archive_path: &Path,
        format: ArchiveFormat,
        options: &ExtractOptions,
        progress_cb: Option<ProgressCallback<'_>>,
        password_cb: Option<PasswordCallback<'_>>,
        overwrite_cb: Option<OverwriteCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineError {
        if Self::is_zip_family(format) {
            return self.zip_extract(archive_path, options, progress_cb, password_cb, overwrite_cb, control);
        }
        if Self::is_tar_family(format) {
            return self.tar_extract(archive_path, format, options, progress_cb, overwrite_cb, control);
        }
        if Self::is_single_stream(format) {
            let phys_size = fs::metadata(archive_path).map(|m| m.len()).unwrap_or(0);
            let mut reader = match Self::open_stream_reader(archive_path, format) {
                Ok(r) => r,
                Err(e) => return e,
            };
            let guard = ExtractionGuard::new(Path::new(&options.destination_dir), options.security_limits.clone());
            let _ = fs::create_dir_all(guard.destination_root());
            let inner = Self::single_stream_inner_name(archive_path);
            let chk = guard.validate_entry_path(&inner, false, false);
            if !chk.is_safe() {
                return EngineError::make(4030, chk.reason, inner);
            }
            let mut policy = options.overwrite_policy;
            let final_target = match resolve_overwrite_target(
                PathBuf::from(&chk.resolved_target_path),
                0,
                0,
                &mut policy,
                overwrite_cb,
            ) {
                TargetResolution::Write(p) => p,
                TargetResolution::Skip => return EngineError::success(),
                TargetResolution::Cancel => return EngineError::make(4999, "Extraction cancelled", ""),
            };
            let out_f = match File::create(&final_target) {
                Ok(f) => f,
                Err(e) => return EngineError::make(2250, "Failed creating output file", e.to_string()),
            };
            let mut writer = BufWriter::with_capacity(256 * 1024, out_f);
            let mut buf = vec![0u8; 256 * 1024];
            let mut written = 0u64;
            loop {
                if let Some(ctrl) = control {
                    if !ctrl.wait_if_paused() {
                        drop(writer);
                        let _ = fs::remove_file(&final_target);
                        return EngineError::make(4999, "Extraction cancelled", "");
                    }
                }
                let n = match reader.read(&mut buf) {
                    Ok(0) => break,
                    Ok(n) => n,
                    Err(e) => {
                        drop(writer);
                        let _ = fs::remove_file(&final_target);
                        return EngineError::make(2251, "Stream decompression error", e.to_string());
                    }
                };
                written += n as u64;
                let b_err = guard.check_resource_budget(1, written, written, phys_size);
                if !b_err.ok() {
                    drop(writer);
                    let _ = fs::remove_file(&final_target);
                    return b_err;
                }
                if let Err(e) = writer.write_all(&buf[..n]) {
                    return EngineError::make(2252, "Disk write error", e.to_string());
                }
            }
            let _ = writer.flush();
            if options.security_limits.preserve_mark_of_the_web {
                ExtractionGuard::propagate_mark_of_the_web(archive_path, &final_target);
            }
            return EngineError::success();
        }
        EngineError::make(2100, "Unsupported format in Rust Native backend", format!("{format:?}"))
    }

    fn extract_entry_to_memory(
        &self,
        archive_path: &Path,
        format: ArchiveFormat,
        internal_path: &str,
        max_bytes: u64,
        password: &str,
        _password_cb: Option<PasswordCallback<'_>>,
        _control: Option<&OperationControl>,
    ) -> EngineResult<Vec<u8>> {
        let want = normalize_archive_path(internal_path);
        if Self::is_zip_family(format) {
            let f = File::open(archive_path).map_err(|e| EngineError::make(2160, "Open ZIP failed", e.to_string()))?;
            let mut archive = zip::ZipArchive::new(BufReader::new(f))
                .map_err(|e| EngineError::make(2161, "Parse ZIP failed", e.to_string()))?;
            for i in 0..archive.len() {
                let matches = archive
                    .by_index_raw(i)
                    .map(|z| normalize_archive_path(z.name()) == want)
                    .unwrap_or(false);
                if !matches {
                    continue;
                }
                let zf = if !password.is_empty() {
                    archive
                        .by_index_decrypt(i, password.as_bytes())
                        .map_err(|e| EngineError::make(2162, "ZIP decrypt failed", e.to_string()))?
                } else {
                    archive
                        .by_index(i)
                        .map_err(|e| EngineError::make(2162, "ZIP entry read failed", e.to_string()))?
                };
                let mut out = Vec::new();
                let mut limited = zf.take(max_bytes);
                limited
                    .read_to_end(&mut out)
                    .map_err(|e| EngineError::make(2163, "ZIP memory extract failed", e.to_string()))?;
                return Ok(out);
            }
            return Err(EngineError::make(2164, "Archive entry not found", internal_path));
        }

        if Self::is_tar_family(format) {
            let reader = Self::open_stream_reader(archive_path, format)?;
            let mut tar_arc = tar::Archive::new(reader);
            for item in tar_arc
                .entries()
                .map_err(|e| EngineError::make(2260, "TAR read error", e.to_string()))?
            {
                let entry = item.map_err(|e| EngineError::make(2261, "TAR entry error", e.to_string()))?;
                let p = entry
                    .path()
                    .map(|p| normalize_archive_path(&p.to_string_lossy()))
                    .unwrap_or_default();
                if p == want {
                    let mut out = Vec::new();
                    entry
                        .take(max_bytes)
                        .read_to_end(&mut out)
                        .map_err(|e| EngineError::make(2262, "TAR memory extract error", e.to_string()))?;
                    return Ok(out);
                }
            }
            return Err(EngineError::make(2263, "Archive entry not found", internal_path));
        }

        if Self::is_single_stream(format) {
            let reader = Self::open_stream_reader(archive_path, format)?;
            let mut out = Vec::new();
            reader
                .take(max_bytes)
                .read_to_end(&mut out)
                .map_err(|e| EngineError::make(2264, "Stream preview error", e.to_string()))?;
            return Ok(out);
        }

        Err(EngineError::make(2100, "Unsupported format for memory extraction", format!("{format:?}")))
    }

    fn create(
        &self,
        inputs: &[PathBuf],
        options: &CreateOptions,
        progress_cb: Option<ProgressCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineError {
        if options.format == ArchiveFormat::Zip {
            return self.zip_create(inputs, options, progress_cb, control);
        }
        if Self::is_tar_family(options.format) {
            return self.tar_create(inputs, options, progress_cb, control);
        }
        if Self::is_single_stream(options.format) {
            return self.single_stream_create(inputs, options, control);
        }
        EngineError::make(2100, "Unsupported creation format in Rust Native backend", format!("{:?}", options.format))
    }

    fn test(
        &self,
        archive_path: &Path,
        format: ArchiveFormat,
        password: &str,
        _password_cb: Option<PasswordCallback<'_>>,
        _progress_cb: Option<ProgressCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineResult<TestReport> {
        let mut report = TestReport {
            backend_name: self.name().into(),
            ..Default::default()
        };

        if Self::is_zip_family(format) {
            let f = File::open(archive_path).map_err(|e| EngineError::make(2170, "Open ZIP failed", e.to_string()))?;
            let mut archive = zip::ZipArchive::new(BufReader::new(f))
                .map_err(|e| EngineError::make(2171, "Corrupted ZIP archive", e.to_string()))?;
            let mut sink = [0u8; 64 * 1024];
            for i in 0..archive.len() {
                if let Some(ctrl) = control {
                    if !ctrl.wait_if_paused() {
                        return Err(EngineError::make(4999, "Test cancelled", ""));
                    }
                }
                let encrypted = archive.by_index_raw(i).map(|z| z.encrypted()).unwrap_or(false);
                let zf_res = if encrypted {
                    archive.by_index_decrypt(i, password.as_bytes())
                } else {
                    archive.by_index(i)
                };
                match zf_res {
                    Ok(mut zf) => {
                        report.entries_tested += 1;
                        loop {
                            match zf.read(&mut sink) {
                                Ok(0) => break,
                                Ok(n) => report.bytes_verified += n as u64,
                                Err(e) => {
                                    report.entries_failed += 1;
                                    report.errors.push(format!("{}: {e}", zf.name()));
                                    break;
                                }
                            }
                        }
                    }
                    Err(e) => {
                        report.entries_tested += 1;
                        report.entries_failed += 1;
                        report.errors.push(format!("Entry #{i}: {e}"));
                    }
                }
            }
            report.passed = report.entries_failed == 0;
            return Ok(report);
        }

        if Self::is_tar_family(format) {
            let reader = Self::open_stream_reader(archive_path, format)?;
            let mut tar_arc = tar::Archive::new(reader);
            let mut sink = [0u8; 64 * 1024];
            for item in tar_arc
                .entries()
                .map_err(|e| EngineError::make(2270, "Corrupted TAR archive", e.to_string()))?
            {
                if let Some(ctrl) = control {
                    if !ctrl.wait_if_paused() {
                        return Err(EngineError::make(4999, "Test cancelled", ""));
                    }
                }
                match item {
                    Ok(mut e) => {
                        report.entries_tested += 1;
                        loop {
                            match e.read(&mut sink) {
                                Ok(0) => break,
                                Ok(n) => report.bytes_verified += n as u64,
                                Err(err) => {
                                    report.entries_failed += 1;
                                    report.errors.push(err.to_string());
                                    break;
                                }
                            }
                        }
                    }
                    Err(err) => {
                        report.entries_failed += 1;
                        report.errors.push(err.to_string());
                    }
                }
            }
            report.passed = report.entries_failed == 0;
            return Ok(report);
        }

        if Self::is_single_stream(format) {
            let mut reader = Self::open_stream_reader(archive_path, format)?;
            let mut sink = [0u8; 64 * 1024];
            report.entries_tested = 1;
            loop {
                match reader.read(&mut sink) {
                    Ok(0) => break,
                    Ok(n) => report.bytes_verified += n as u64,
                    Err(e) => {
                        report.entries_failed = 1;
                        report.errors.push(e.to_string());
                        break;
                    }
                }
            }
            report.passed = report.entries_failed == 0;
            return Ok(report);
        }

        Err(EngineError::make(2100, "Unsupported format for testing", format!("{format:?}")))
    }
}
