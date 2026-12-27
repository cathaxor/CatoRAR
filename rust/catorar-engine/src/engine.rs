use crate::backends::pure_rust::PureRustBackend;
use crate::backends::sevenzip_com::SevenZipComBackend;
use crate::backends::{normalize_archive_path, ArchiveBackend};
use crate::capabilities::{all_capabilities, FormatCapability};
use crate::detector::{detect_file, infer_creation_format_from_path};
use crate::security::ScopedTempDir;
use crate::types::{
    ArchiveEntry, ArchiveFormat, ArchiveInfo, BackendStatus, BenchmarkResult, CreateOptions,
    DuplicateGroup, EngineError, EngineResult, ExtractOptions, OperationControl,
    OverwriteCallback, OverwritePolicy, PasswordCallback, ProgressCallback, TestReport,
};
use std::collections::BTreeMap;
use std::fs::{self, File};
use std::io::{self, Read, Write};
use std::path::{Path, PathBuf};
use std::time::Instant;

pub struct ArchiveEngine {
    pure_rust: PureRustBackend,
    seven_zip: SevenZipComBackend,
}

impl Default for ArchiveEngine {
    fn default() -> Self {
        Self::new()
    }
}

impl ArchiveEngine {
    pub fn new() -> Self {
        Self {
            pure_rust: PureRustBackend::new(),
            seven_zip: SevenZipComBackend::new(),
        }
    }

    pub fn is_seven_zip_available(&self) -> bool {
        self.seven_zip.is_available()
    }

    pub fn backend_statuses(&self) -> Vec<BackendStatus> {
        vec![
            BackendStatus {
                name: self.pure_rust.name().into(),
                version: self.pure_rust.version(),
                available: true,
                detail: "Pure Rust ZIP, TAR.*, GZ, BZ2, XZ, Zstd (MT), LZ4, CRC32/SHA-256".into(),
            },
            BackendStatus {
                name: self.seven_zip.name().into(),
                version: self.seven_zip.version(),
                available: self.seven_zip.is_available(),
                detail: if self.seven_zip.is_available() {
                    self.seven_zip.loaded_dll_path()
                } else {
                    "7z.dll not found".into()
                },
            },
        ]
    }

    pub fn format_capabilities(&self) -> Vec<FormatCapability> {
        all_capabilities(self.is_seven_zip_available())
    }

    fn select_read_backend(&self, fmt: ArchiveFormat) -> Option<&dyn ArchiveBackend> {
        match fmt {
            ArchiveFormat::Tar
            | ArchiveFormat::TarGz
            | ArchiveFormat::TarBz2
            | ArchiveFormat::TarXz
            | ArchiveFormat::TarZst
            | ArchiveFormat::Gzip
            | ArchiveFormat::Bzip2
            | ArchiveFormat::Xz
            | ArchiveFormat::Zstd
            | ArchiveFormat::Lz4 => Some(&self.pure_rust),
            ArchiveFormat::Zip | ArchiveFormat::Apk | ArchiveFormat::Jar | ArchiveFormat::War | ArchiveFormat::Ear => {
                // Pure Rust ZIP handles UTF-8, AES-256, ZipCrypto, Deflate, BZip2, Zstd safely in memory-safe Rust
                Some(&self.pure_rust)
            }
            _ => {
                if self.seven_zip.is_available() && self.seven_zip.supports_read(fmt) {
                    Some(&self.seven_zip)
                } else if self.pure_rust.supports_read(fmt) {
                    Some(&self.pure_rust)
                } else {
                    None
                }
            }
        }
    }

    fn select_write_backend(&self, opts: &CreateOptions) -> Option<&dyn ArchiveBackend> {
        if matches!(opts.format, ArchiveFormat::Rar | ArchiveFormat::Rar5) {
            return None; // Permanently disabled
        }
        if opts.format == ArchiveFormat::SevenZip || opts.format == ArchiveFormat::Wim {
            return if self.seven_zip.is_available() {
                Some(&self.seven_zip)
            } else {
                None
            };
        }
        if opts.format == ArchiveFormat::Zip && opts.split_volume_bytes > 0 {
            return if self.seven_zip.is_available() {
                Some(&self.seven_zip)
            } else {
                None
            };
        }
        if self.pure_rust.supports_write(opts.format) {
            return Some(&self.pure_rust);
        }
        if self.seven_zip.is_available() && self.seven_zip.supports_write(opts.format) {
            return Some(&self.seven_zip);
        }
        None
    }

    fn prepare_multi_volume_if_needed(
        &self,
        archive_path: &Path,
    ) -> EngineResult<(PathBuf, Option<ScopedTempDir>, crate::detector::DetectionResult)> {
        let det = detect_file(archive_path);
        let low_ext = archive_path
            .extension()
            .and_then(|s| s.to_str())
            .unwrap_or("")
            .to_ascii_lowercase();
        if low_ext == "001" && det.volume_siblings.len() > 1 {
            let tmp = ScopedTempDir::new("vol_join")?;
            let stem = archive_path
                .file_stem()
                .and_then(|s| s.to_str())
                .unwrap_or("archive.7z");
            let joined = tmp.path().join(stem);
            let mut out = File::create(&joined)
                .map_err(|e| EngineError::make(1201, "Failed assembling split volumes", e.to_string()))?;
            for vol in &det.volume_siblings {
                let mut f = File::open(vol)
                    .map_err(|e| EngineError::make(1202, "Missing archive volume", format!("{vol}: {e}")))?;
                io::copy(&mut f, &mut out)
                    .map_err(|e| EngineError::make(1203, "Error reading archive volume", e.to_string()))?;
            }
            out.flush()
                .map_err(|e| EngineError::make(1204, "Flush error on split volumes", e.to_string()))?;
            let det2 = detect_file(&joined);
            return Ok((joined, Some(tmp), det2));
        }
        Ok((archive_path.to_path_buf(), None, det))
    }

    pub fn open_and_list(
        &self,
        archive_path: &Path,
        password: &str,
        password_cb: Option<PasswordCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineResult<(ArchiveInfo, Vec<ArchiveEntry>)> {
        let orig_det = detect_file(archive_path);
        let (effective_path, _tmp_guard, det) = self.prepare_multi_volume_if_needed(archive_path)?;
        if det.format == ArchiveFormat::Unknown {
            return Err(EngineError::make(
                3001,
                "Unrecognized or unsupported archive format",
                archive_path.display().to_string(),
            ));
        }
        let backend = self.select_read_backend(det.format).ok_or_else(|| {
            EngineError::make(3002, "No available backend supports reading this format", format!("{:?}", det.format))
        })?;

        let mut res = backend.open_and_list(&effective_path, det.format, password, password_cb, control);
        // Fallback to 7-Zip COM if PureRust ZIP fails on exotic compression methods (e.g. Deflate64 / LZMA in ZIP)
        if res.is_err()
            && matches!(det.format, ArchiveFormat::Zip | ArchiveFormat::Zipx)
            && self.seven_zip.is_available()
        {
            res = self
                .seven_zip
                .open_and_list(&effective_path, det.format, password, password_cb, control);
        }

        res.map(|(mut info, entries)| {
            info.file_path = archive_path.to_string_lossy().into_owned();
            info.is_multi_volume = orig_det.is_multi_volume;
            info.volume_count = orig_det.volume_siblings.len().max(1) as u32;
            info.detected_volumes = orig_det.volume_siblings;
            (info, entries)
        })
    }

    pub fn extract(
        &self,
        archive_path: &Path,
        options: &ExtractOptions,
        progress_cb: Option<ProgressCallback<'_>>,
        password_cb: Option<PasswordCallback<'_>>,
        overwrite_cb: Option<OverwriteCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineError {
        if let Some(ctrl) = control {
            if ctrl.is_cancelled() {
                return EngineError::make(4999, "Extraction cancelled by user", "");
            }
        }
        let (effective_path, _tmp_guard, det) = match self.prepare_multi_volume_if_needed(archive_path) {
            Ok(v) => v,
            Err(e) => return e,
        };
        if det.format == ArchiveFormat::Unknown {
            return EngineError::make(3001, "Unrecognized archive format", archive_path.display().to_string());
        }
        let backend = match self.select_read_backend(det.format) {
            Some(b) => b,
            None => return EngineError::make(3002, "No available backend for extraction", format!("{:?}", det.format)),
        };

        let mut err = backend.extract(
            &effective_path,
            det.format,
            options,
            progress_cb,
            password_cb,
            overwrite_cb,
            control,
        );
        // Only fall back on non-security, non-password, non-cancel errors for exotic ZIP methods
        if !err.ok()
            && err.code != 4030
            && err.code != 4031
            && err.code != 4032
            && err.code != 4033
            && err.code != 4034
            && err.code != 4010
            && err.code != 4011
            && err.code != 4999
            && matches!(det.format, ArchiveFormat::Zip | ArchiveFormat::Zipx)
            && self.seven_zip.is_available()
        {
            err = self.seven_zip.extract(
                &effective_path,
                det.format,
                options,
                progress_cb,
                password_cb,
                overwrite_cb,
                control,
            );
        }

        if err.ok() && options.delete_archive_after_success {
            let _ = fs::remove_file(archive_path);
        }
        err
    }

    pub fn extract_entry_to_memory(
        &self,
        archive_path: &Path,
        internal_path: &str,
        max_bytes: u64,
        password: &str,
        password_cb: Option<PasswordCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineResult<Vec<u8>> {
        let (effective_path, _tmp_guard, det) = self.prepare_multi_volume_if_needed(archive_path)?;
        let backend = self.select_read_backend(det.format).ok_or_else(|| {
            EngineError::make(3002, "No backend available for preview extraction", format!("{:?}", det.format))
        })?;
        let mut res = backend.extract_entry_to_memory(
            &effective_path,
            det.format,
            internal_path,
            max_bytes,
            password,
            password_cb,
            control,
        );
        if res.is_err()
            && matches!(det.format, ArchiveFormat::Zip | ArchiveFormat::Zipx)
            && self.seven_zip.is_available()
        {
            res = self.seven_zip.extract_entry_to_memory(
                &effective_path,
                det.format,
                internal_path,
                max_bytes,
                password,
                password_cb,
                control,
            );
        }
        res
    }

    pub fn create(
        &self,
        inputs: &[PathBuf],
        options: &CreateOptions,
        progress_cb: Option<ProgressCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineError {
        if let Some(ctrl) = control {
            if ctrl.is_cancelled() {
                return EngineError::make(4999, "Compression cancelled by user", "");
            }
        }
        let mut opts = options.clone();
        if opts.format == ArchiveFormat::Unknown {
            opts.format = infer_creation_format_from_path(Path::new(&opts.output_path));
        }
        if matches!(opts.format, ArchiveFormat::Rar | ArchiveFormat::Rar5) {
            return EngineError::make(
                4003,
                "RAR/RAR5 creation is disabled",
                "RAR compression is proprietary; use 7Z, ZIP, or TAR.ZST instead.",
            );
        }
        let backend = match self.select_write_backend(&opts) {
            Some(b) => b,
            None => {
                return EngineError::make(
                    3003,
                    "Selected archive format is not supported for creation",
                    format!("{:?}", opts.format),
                )
            }
        };

        let err = backend.create(inputs, &opts, progress_cb, control);
        if !err.ok() {
            return err;
        }

        if opts.test_after_creation {
            let verify_path = if opts.split_volume_bytes > 0 {
                PathBuf::from(format!("{}.001", opts.output_path))
            } else {
                PathBuf::from(&opts.output_path)
            };
            match self.test(&verify_path, &opts.password, None, None, control) {
                Ok(rep) if rep.passed => {}
                Ok(rep) => {
                    return EngineError::make(
                        3010,
                        "Post-creation archive verification failed",
                        rep.errors.join("; "),
                    );
                }
                Err(e) => return e,
            }
        }

        if opts.delete_source_after_success {
            for inp in inputs {
                if inp.is_dir() {
                    let _ = fs::remove_dir_all(inp);
                } else {
                    let _ = fs::remove_file(inp);
                }
            }
        }
        EngineError::success()
    }

    pub fn test(
        &self,
        archive_path: &Path,
        password: &str,
        password_cb: Option<PasswordCallback<'_>>,
        progress_cb: Option<ProgressCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineResult<TestReport> {
        let (effective_path, _tmp_guard, det) = self.prepare_multi_volume_if_needed(archive_path)?;
        if det.format == ArchiveFormat::Unknown {
            return Err(EngineError::make(3001, "Unrecognized archive format", archive_path.display().to_string()));
        }
        let backend = self.select_read_backend(det.format).ok_or_else(|| {
            EngineError::make(3002, "No backend supports testing this format", format!("{:?}", det.format))
        })?;
        backend.test(&effective_path, det.format, password, password_cb, progress_cb, control)
    }

    fn rebuild_archive_with_transform<F>(
        &self,
        archive_path: &Path,
        password: &str,
        progress_cb: Option<ProgressCallback<'_>>,
        control: Option<&OperationControl>,
        mut transform: F,
    ) -> EngineError
    where
        F: FnMut(&Path) -> EngineError,
    {
        let det = detect_file(archive_path);
        if matches!(det.format, ArchiveFormat::Rar | ArchiveFormat::Rar5 | ArchiveFormat::Unknown) {
            return EngineError::make(4003, "This archive format is read-only and cannot be modified", format!("{:?}", det.format));
        }
        let tmp = match ScopedTempDir::new("modify") {
            Ok(t) => t,
            Err(e) => return e,
        };
        let stage = tmp.path().join("stage");
        let _ = fs::create_dir_all(&stage);

        let ex = ExtractOptions {
            destination_dir: stage.to_string_lossy().into_owned(),
            overwrite_policy: OverwritePolicy::OverwriteAll,
            password: password.to_string(),
            ..Default::default()
        };
        let ex_err = self.extract(archive_path, &ex, None, None, None, control);
        if !ex_err.ok() {
            return ex_err;
        }

        let t_err = transform(&stage);
        if !t_err.ok() {
            return t_err;
        }

        let mut inputs = Vec::new();
        if let Ok(rd) = fs::read_dir(&stage) {
            for ent in rd.flatten() {
                inputs.push(ent.path());
            }
        }

        let rebuilt = tmp.path().join(
            archive_path
                .file_name()
                .and_then(|s| s.to_str())
                .unwrap_or("rebuilt.zip"),
        );
        let co = CreateOptions {
            output_path: rebuilt.to_string_lossy().into_owned(),
            format: det.format,
            password: password.to_string(),
            encryption: if password.is_empty() {
                crate::types::EncryptionMethod::None
            } else {
                crate::types::EncryptionMethod::Aes256
            },
            test_after_creation: true,
            base_directory: stage.to_string_lossy().into_owned(),
            ..Default::default()
        };
        let c_err = self.create(&inputs, &co, progress_cb, control);
        if !c_err.ok() {
            return c_err;
        }

        if let Err(e) = fs::copy(&rebuilt, archive_path) {
            return EngineError::make(3020, "Failed replacing original archive after verified rebuild", e.to_string());
        }
        EngineError::success()
    }

    pub fn add_files_to_archive(
        &self,
        archive_path: &Path,
        files_to_add: &[PathBuf],
        target_subfolder: &str,
        password: &str,
        progress_cb: Option<ProgressCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineError {
        self.rebuild_archive_with_transform(archive_path, password, progress_cb, control, |stage| {
            let dest_base = if target_subfolder.is_empty() {
                stage.to_path_buf()
            } else {
                stage.join(normalize_archive_path(target_subfolder))
            };
            let _ = fs::create_dir_all(&dest_base);
            for src in files_to_add {
                let name = match src.file_name() {
                    Some(n) => n,
                    None => continue,
                };
                if let Err(e) = copy_recursive(src, &dest_base.join(name)) {
                    return EngineError::make(3021, "Failed staging file to add", e.to_string());
                }
            }
            EngineError::success()
        })
    }

    pub fn delete_entries_from_archive(
        &self,
        archive_path: &Path,
        paths_to_delete: &[String],
        password: &str,
        progress_cb: Option<ProgressCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineError {
        self.rebuild_archive_with_transform(archive_path, password, progress_cb, control, |stage| {
            for rel in paths_to_delete {
                let norm = normalize_archive_path(rel);
                if norm.is_empty() {
                    continue;
                }
                let p = stage.join(&norm);
                if p.is_dir() {
                    let _ = fs::remove_dir_all(&p);
                } else if p.exists() {
                    let _ = fs::remove_file(&p);
                }
            }
            EngineError::success()
        })
    }

    pub fn rename_entry_in_archive(
        &self,
        archive_path: &Path,
        old_path: &str,
        new_path: &str,
        password: &str,
        progress_cb: Option<ProgressCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineError {
        self.rebuild_archive_with_transform(archive_path, password, progress_cb, control, |stage| {
            let from = stage.join(normalize_archive_path(old_path));
            let to = stage.join(normalize_archive_path(new_path));
            if !from.exists() {
                return EngineError::make(3022, "Entry to rename was not found", old_path);
            }
            if let Some(p) = to.parent() {
                let _ = fs::create_dir_all(p);
            }
            if let Err(e) = fs::rename(&from, &to) {
                return EngineError::make(3023, "Failed renaming entry", e.to_string());
            }
            EngineError::success()
        })
    }

    pub fn convert_archive(
        &self,
        source_archive: &Path,
        target_options: &CreateOptions,
        source_password: &str,
        progress_cb: Option<ProgressCallback<'_>>,
        password_cb: Option<PasswordCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineError {
        let tmp = match ScopedTempDir::new("convert") {
            Ok(t) => t,
            Err(e) => return e,
        };
        let stage = tmp.path().join("stage");
        let _ = fs::create_dir_all(&stage);

        let ex = ExtractOptions {
            destination_dir: stage.to_string_lossy().into_owned(),
            overwrite_policy: OverwritePolicy::OverwriteAll,
            password: source_password.to_string(),
            ..Default::default()
        };
        let ex_err = self.extract(source_archive, &ex, None, password_cb, None, control);
        if !ex_err.ok() {
            return ex_err;
        }
        let mut inputs = Vec::new();
        if let Ok(rd) = fs::read_dir(&stage) {
            for ent in rd.flatten() {
                inputs.push(ent.path());
            }
        }
        let mut opts = target_options.clone();
        opts.base_directory = stage.to_string_lossy().into_owned();
        self.create(&inputs, &opts, progress_cb, control)
    }

    pub fn search_entries(entries: &[ArchiveEntry], query: &str, case_sensitive: bool) -> Vec<ArchiveEntry> {
        if query.is_empty() {
            return entries.to_vec();
        }
        let q_low = query.to_ascii_lowercase();
        entries
            .iter()
            .filter(|e| {
                if case_sensitive {
                    e.path.contains(query) || e.name.contains(query)
                } else {
                    e.path.to_ascii_lowercase().contains(&q_low)
                        || e.name.to_ascii_lowercase().contains(&q_low)
                }
            })
            .cloned()
            .collect()
    }

    pub fn find_duplicates(entries: &[ArchiveEntry]) -> Vec<DuplicateGroup> {
        let mut groups: BTreeMap<(u64, u32), Vec<ArchiveEntry>> = BTreeMap::new();
        for e in entries {
            if e.is_directory || e.uncompressed_size == 0 || !e.has_crc {
                continue;
            }
            groups
                .entry((e.uncompressed_size, e.crc32))
                .or_default()
                .push(e.clone());
        }
        groups
            .into_iter()
            .filter(|(_, v)| v.len() > 1)
            .map(|((file_size, crc32), entries)| DuplicateGroup {
                file_size,
                crc32,
                entries,
            })
            .collect()
    }

    pub fn run_benchmark(
        threads: u32,
        data_size_bytes: u64,
        _progress_cb: Option<ProgressCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineResult<Vec<BenchmarkResult>> {
        let hw = if threads > 0 {
            threads
        } else {
            std::thread::available_parallelism()
                .map(|n| n.get() as u32)
                .unwrap_or(4)
        };
        let sz = data_size_bytes.clamp(1024 * 1024, 64 * 1024 * 1024) as usize;
        // Deterministic compressible structured dataset
        let mut sample = vec![0u8; sz];
        let pattern = b"CatoRAR Rust Compression Benchmark 2026 - High-Speed Native Archive Engine! ";
        for (i, b) in sample.iter_mut().enumerate() {
            let p = pattern[i % pattern.len()];
            *b = p.wrapping_add(((i / 4096) & 0x1F) as u8);
        }
        let mb = sz as f64 / (1024.0 * 1024.0);
        let mut results = Vec::new();

        // 1. Zstandard (Multithreaded)
        if control.map(|c| c.is_cancelled()).unwrap_or(false) {
            return Err(EngineError::make(4999, "Benchmark cancelled", ""));
        }
        {
            let t0 = Instant::now();
            let mut compressed = Vec::with_capacity(sz / 2);
            {
                let mut enc = zstd::stream::write::Encoder::new(&mut compressed, 3)
                    .map_err(|e| EngineError::make(3101, "Zstd benchmark error", e.to_string()))?;
                let _ = enc.multithread(hw);
                enc.write_all(&sample)
                    .map_err(|e| EngineError::make(3101, "Zstd compress error", e.to_string()))?;
                enc.finish()
                    .map_err(|e| EngineError::make(3101, "Zstd finish error", e.to_string()))?;
            }
            let c_sec = t0.elapsed().as_secs_f64().max(0.0001);

            let t1 = Instant::now();
            let mut decompressed = Vec::with_capacity(sz);
            let mut dec = zstd::stream::read::Decoder::new(&compressed[..])
                .map_err(|e| EngineError::make(3102, "Zstd decode init error", e.to_string()))?;
            dec.read_to_end(&mut decompressed)
                .map_err(|e| EngineError::make(3102, "Zstd decode error", e.to_string()))?;
            let d_sec = t1.elapsed().as_secs_f64().max(0.0001);

            results.push(BenchmarkResult {
                method_name: "Zstandard (Rust, Level 3)".into(),
                threads_used: hw,
                data_size_bytes: sz as u64,
                compress_mb_per_sec: mb / c_sec,
                decompress_mb_per_sec: mb / d_sec,
                compression_ratio_percent: (compressed.len() as f64 * 100.0) / (sz as f64),
                compress_seconds: c_sec,
                decompress_seconds: d_sec,
            });
        }

        // 2. LZ4 (Pure Rust lz4_flex)
        if control.map(|c| c.is_cancelled()).unwrap_or(false) {
            return Err(EngineError::make(4999, "Benchmark cancelled", ""));
        }
        {
            let t0 = Instant::now();
            let mut compressed = Vec::with_capacity(sz / 2);
            {
                let mut enc = lz4_flex::frame::FrameEncoder::new(&mut compressed);
                enc.write_all(&sample)
                    .map_err(|e| EngineError::make(3103, "LZ4 compress error", e.to_string()))?;
                enc.finish()
                    .map_err(|e| EngineError::make(3103, "LZ4 finish error", e.to_string()))?;
            }
            let c_sec = t0.elapsed().as_secs_f64().max(0.0001);

            let t1 = Instant::now();
            let mut decompressed = Vec::with_capacity(sz);
            let mut dec = lz4_flex::frame::FrameDecoder::new(&compressed[..]);
            dec.read_to_end(&mut decompressed)
                .map_err(|e| EngineError::make(3104, "LZ4 decode error", e.to_string()))?;
            let d_sec = t1.elapsed().as_secs_f64().max(0.0001);

            results.push(BenchmarkResult {
                method_name: "LZ4 Frame (Pure Rust)".into(),
                threads_used: 1,
                data_size_bytes: sz as u64,
                compress_mb_per_sec: mb / c_sec,
                decompress_mb_per_sec: mb / d_sec,
                compression_ratio_percent: (compressed.len() as f64 * 100.0) / (sz as f64),
                compress_seconds: c_sec,
                decompress_seconds: d_sec,
            });
        }

        // 3. Deflate / flate2 (Pure Rust miniz_oxide)
        if control.map(|c| c.is_cancelled()).unwrap_or(false) {
            return Err(EngineError::make(4999, "Benchmark cancelled", ""));
        }
        {
            let t0 = Instant::now();
            let mut compressed = Vec::with_capacity(sz / 2);
            {
                let mut enc = flate2::write::DeflateEncoder::new(&mut compressed, flate2::Compression::default());
                enc.write_all(&sample)
                    .map_err(|e| EngineError::make(3105, "Deflate compress error", e.to_string()))?;
                enc.finish()
                    .map_err(|e| EngineError::make(3105, "Deflate finish error", e.to_string()))?;
            }
            let c_sec = t0.elapsed().as_secs_f64().max(0.0001);

            let t1 = Instant::now();
            let mut decompressed = Vec::with_capacity(sz);
            let mut dec = flate2::read::DeflateDecoder::new(&compressed[..]);
            dec.read_to_end(&mut decompressed)
                .map_err(|e| EngineError::make(3106, "Deflate decode error", e.to_string()))?;
            let d_sec = t1.elapsed().as_secs_f64().max(0.0001);

            results.push(BenchmarkResult {
                method_name: "Deflate / flate2 (Pure Rust)".into(),
                threads_used: 1,
                data_size_bytes: sz as u64,
                compress_mb_per_sec: mb / c_sec,
                decompress_mb_per_sec: mb / d_sec,
                compression_ratio_percent: (compressed.len() as f64 * 100.0) / (sz as f64),
                compress_seconds: c_sec,
                decompress_seconds: d_sec,
            });
        }

        // 4. LZMA2 / XZ
        if control.map(|c| c.is_cancelled()).unwrap_or(false) {
            return Err(EngineError::make(4999, "Benchmark cancelled", ""));
        }
        {
            let t0 = Instant::now();
            let mut compressed = Vec::with_capacity(sz / 2);
            {
                let mut enc = xz2::write::XzEncoder::new(&mut compressed, 3);
                enc.write_all(&sample)
                    .map_err(|e| EngineError::make(3107, "XZ compress error", e.to_string()))?;
                enc.finish()
                    .map_err(|e| EngineError::make(3107, "XZ finish error", e.to_string()))?;
            }
            let c_sec = t0.elapsed().as_secs_f64().max(0.0001);

            let t1 = Instant::now();
            let mut decompressed = Vec::with_capacity(sz);
            let mut dec = xz2::read::XzDecoder::new(&compressed[..]);
            dec.read_to_end(&mut decompressed)
                .map_err(|e| EngineError::make(3108, "XZ decode error", e.to_string()))?;
            let d_sec = t1.elapsed().as_secs_f64().max(0.0001);

            results.push(BenchmarkResult {
                method_name: "LZMA2 / XZ (Level 3)".into(),
                threads_used: 1,
                data_size_bytes: sz as u64,
                compress_mb_per_sec: mb / c_sec,
                decompress_mb_per_sec: mb / d_sec,
                compression_ratio_percent: (compressed.len() as f64 * 100.0) / (sz as f64),
                compress_seconds: c_sec,
                decompress_seconds: d_sec,
            });
        }

        Ok(results)
    }
}

fn copy_recursive(src: &Path, dst: &Path) -> io::Result<()> {
    if src.is_dir() {
        fs::create_dir_all(dst)?;
        for entry in fs::read_dir(src)? {
            let entry = entry?;
            copy_recursive(&entry.path(), &dst.join(entry.file_name()))?;
        }
    } else {
        if let Some(p) = dst.parent() {
            fs::create_dir_all(p)?;
        }
        fs::copy(src, dst)?;
    }
    Ok(())
}
