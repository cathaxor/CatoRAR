use crate::types::{EngineError, EngineResult, SecurityLimits};
use serde::{Deserialize, Serialize};
use std::fs;
use std::path::{Component, Path, PathBuf};

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[repr(i32)]
pub enum PathValidationStatus {
    Safe = 0,
    EmptyPath = 1,
    PathTraversal = 2,
    AbsolutePath = 3,
    AlternateDataStream = 4,
    ReservedDeviceName = 5,
    InvalidCharacter = 6,
    SymlinkRejected = 7,
    EscapesDestination = 8,
    ReparsePointInTarget = 9,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct PathValidationResult {
    pub status: PathValidationStatus,
    pub resolved_target_path: String,
    pub normalized_relative_path: String,
    pub reason: String,
}

impl PathValidationResult {
    pub fn is_safe(&self) -> bool {
        self.status == PathValidationStatus::Safe
    }

    fn fail(status: PathValidationStatus, reason: impl Into<String>) -> Self {
        Self {
            status,
            resolved_target_path: String::new(),
            normalized_relative_path: String::new(),
            reason: reason.into(),
        }
    }
}

pub struct ExtractionGuard {
    canonical_root: PathBuf,
    limits: SecurityLimits,
}

impl ExtractionGuard {
    pub fn new(destination_root: &Path, limits: SecurityLimits) -> Self {
        let abs = if destination_root.is_absolute() {
            destination_root.to_path_buf()
        } else {
            std::env::current_dir()
                .map(|cwd| cwd.join(destination_root))
                .unwrap_or_else(|_| destination_root.to_path_buf())
        };
        let canonical = normalize_lexical(&abs);
        Self {
            canonical_root: canonical,
            limits,
        }
    }

    pub fn destination_root(&self) -> &Path {
        &self.canonical_root
    }

    pub fn limits(&self) -> &SecurityLimits {
        &self.limits
    }

    pub fn is_windows_reserved_device_name(component: &str) -> bool {
        let trimmed = component.trim_end_matches(|c| c == '.' || c == ' ');
        if trimmed.is_empty() {
            return false;
        }
        let stem = trimmed.split('.').next().unwrap_or("");
        let up = stem.to_ascii_uppercase();
        matches!(
            up.as_str(),
            "CON"
                | "PRN"
                | "AUX"
                | "NUL"
                | "CONIN$"
                | "CONOUT$"
                | "COM1"
                | "COM2"
                | "COM3"
                | "COM4"
                | "COM5"
                | "COM6"
                | "COM7"
                | "COM8"
                | "COM9"
                | "LPT1"
                | "LPT2"
                | "LPT3"
                | "LPT4"
                | "LPT5"
                | "LPT6"
                | "LPT7"
                | "LPT8"
                | "LPT9"
        )
    }

    #[cfg(windows)]
    pub fn is_reparse_point(path: &Path) -> bool {
        use std::os::windows::ffi::OsStrExt;
        use windows_sys::Win32::Storage::FileSystem::{
            GetFileAttributesW, FILE_ATTRIBUTE_REPARSE_POINT, INVALID_FILE_ATTRIBUTES,
        };
        let wide: Vec<u16> = path.as_os_str().encode_wide().chain(Some(0)).collect();
        let attrs = unsafe { GetFileAttributesW(wide.as_ptr()) };
        attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0
    }

    #[cfg(not(windows))]
    pub fn is_reparse_point(path: &Path) -> bool {
        fs::symlink_metadata(path)
            .map(|m| m.file_type().is_symlink())
            .unwrap_or(false)
    }

    pub fn validate_entry_path(
        &self,
        raw_entry_path: &str,
        is_symlink: bool,
        preserve_directory_structure: bool,
    ) -> PathValidationResult {
        if is_symlink && !self.limits.allow_symlinks {
            return PathValidationResult::fail(
                PathValidationStatus::SymlinkRejected,
                "Symbolic link / junction entries are blocked by extraction security policy",
            );
        }

        if raw_entry_path.is_empty() {
            return PathValidationResult::fail(
                PathValidationStatus::EmptyPath,
                "Archive entry path is empty",
            );
        }

        if raw_entry_path.as_bytes().contains(&0) {
            return PathValidationResult::fail(
                PathValidationStatus::InvalidCharacter,
                "Archive entry path contains embedded NUL byte",
            );
        }

        if raw_entry_path.starts_with('/')
            || raw_entry_path.starts_with('\\')
            || raw_entry_path.starts_with("\\\\")
            || raw_entry_path.starts_with("//")
        {
            return PathValidationResult::fail(
                PathValidationStatus::AbsolutePath,
                "Absolute or UNC path rejected",
            );
        }

        let bytes = raw_entry_path.as_bytes();
        if bytes.len() >= 2 && bytes[0].is_ascii_alphabetic() && bytes[1] == b':' {
            return PathValidationResult::fail(
                PathValidationStatus::AbsolutePath,
                "Drive-prefixed absolute path rejected",
            );
        }

        if raw_entry_path.contains(':') {
            return PathValidationResult::fail(
                PathValidationStatus::AlternateDataStream,
                "NTFS Alternate Data Stream (':') path rejected",
            );
        }

        let mut parts: Vec<String> = Vec::new();
        for seg in raw_entry_path.split(|c| c == '/' || c == '\\') {
            if seg.is_empty() || seg == "." {
                continue;
            }
            if seg == ".." {
                return PathValidationResult::fail(
                    PathValidationStatus::PathTraversal,
                    "Path traversal ('..') blocked (Zip Slip protection)",
                );
            }
            for ch in seg.chars() {
                if (ch as u32) < 0x20 || matches!(ch, '<' | '>' | '"' | '|' | '?' | '*') {
                    return PathValidationResult::fail(
                        PathValidationStatus::InvalidCharacter,
                        format!("Invalid Windows filename character in segment '{seg}'"),
                    );
                }
            }
            if seg.ends_with('.') || seg.ends_with(' ') {
                return PathValidationResult::fail(
                    PathValidationStatus::InvalidCharacter,
                    format!("Trailing dot or space rejected in segment '{seg}'"),
                );
            }
            if Self::is_windows_reserved_device_name(seg) {
                return PathValidationResult::fail(
                    PathValidationStatus::ReservedDeviceName,
                    format!("Windows reserved device name '{seg}' rejected"),
                );
            }
            parts.push(seg.to_string());
        }

        if parts.is_empty() {
            return PathValidationResult::fail(
                PathValidationStatus::EmptyPath,
                "Normalized archive entry path is empty",
            );
        }

        if !preserve_directory_structure {
            if let Some(last) = parts.pop() {
                parts.clear();
                parts.push(last);
            }
        }

        let normalized_rel = parts.join("/");
        let mut target = self.canonical_root.clone();
        for part in &parts {
            target.push(part);
            if target.exists() && Self::is_reparse_point(&target) {
                return PathValidationResult::fail(
                    PathValidationStatus::ReparsePointInTarget,
                    format!("Existing reparse point / junction detected at '{}'", target.display()),
                );
            }
        }

        let norm_target = normalize_lexical(&target);
        if !is_path_within_root(&self.canonical_root, &norm_target) {
            return PathValidationResult::fail(
                PathValidationStatus::EscapesDestination,
                "Resolved target path escapes extraction destination root",
            );
        }

        PathValidationResult {
            status: PathValidationStatus::Safe,
            resolved_target_path: norm_target.to_string_lossy().into_owned(),
            normalized_relative_path: normalized_rel,
            reason: String::new(),
        }
    }

    pub fn check_resource_budget(
        &self,
        entry_count_so_far: u64,
        entry_bytes_so_far: u64,
        total_bytes_so_far: u64,
        archive_physical_size: u64,
    ) -> EngineError {
        if entry_count_so_far > self.limits.max_entry_count {
            return EngineError::make(
                4031,
                "Archive entry count exceeded security limit",
                format!("Limit: {}", self.limits.max_entry_count),
            );
        }
        if entry_bytes_so_far > self.limits.max_single_file_bytes {
            return EngineError::make(
                4032,
                "Single extracted file exceeded security limit",
                format!("Limit: {} bytes", self.limits.max_single_file_bytes),
            );
        }
        if total_bytes_so_far > self.limits.max_total_extracted_bytes {
            return EngineError::make(
                4033,
                "Total extracted bytes exceeded security limit",
                format!("Limit: {} bytes", self.limits.max_total_extracted_bytes),
            );
        }
        if total_bytes_so_far >= self.limits.bomb_check_min_bytes && archive_physical_size > 0 {
            let ratio = total_bytes_so_far as f64 / archive_physical_size as f64;
            if ratio > self.limits.max_compression_ratio {
                return EngineError::make(
                    4034,
                    "Potential archive bomb blocked (excessive decompression ratio)",
                    format!(
                        "Observed ratio {:.1}:1 exceeds {:.1}:1 limit",
                        ratio, self.limits.max_compression_ratio
                    ),
                );
            }
        }
        EngineError::success()
    }

    pub fn read_mark_of_the_web(file_path: &Path) -> Option<String> {
        let mut ads = file_path.as_os_str().to_os_string();
        ads.push(":Zone.Identifier");
        let content = fs::read_to_string(PathBuf::from(ads)).ok()?;
        if content.is_empty() {
            None
        } else {
            Some(content)
        }
    }

    pub fn propagate_mark_of_the_web(source_archive: &Path, extracted_file: &Path) {
        if let Some(motw) = Self::read_mark_of_the_web(source_archive) {
            let mut ads = extracted_file.as_os_str().to_os_string();
            ads.push(":Zone.Identifier");
            let _ = fs::write(PathBuf::from(ads), motw.as_bytes());
        }
    }

    #[cfg(windows)]
    pub fn harden_process_dll_search_order() {
        use windows_sys::Win32::System::LibraryLoader::{
            SetDefaultDllDirectories, SetDllDirectoryW, LOAD_LIBRARY_SEARCH_DEFAULT_DIRS,
        };
        unsafe {
            let _ = SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
            let empty: [u16; 1] = [0];
            let _ = SetDllDirectoryW(empty.as_ptr());
        }
    }

    #[cfg(not(windows))]
    pub fn harden_process_dll_search_order() {}

    pub fn create_secure_temp_dir(prefix: &str) -> EngineResult<PathBuf> {
        let base = std::env::temp_dir().join("CatoRAR");
        fs::create_dir_all(&base).map_err(|e| {
            EngineError::make(4040, "Failed to create CatoRAR temp base directory", e.to_string())
        })?;
        let pid = std::process::id();
        for _ in 0..64 {
            let rand_val = random_u64();
            let cand = base.join(format!("{prefix}_{pid}_{rand_val:016x}"));
            if !cand.exists() && fs::create_dir(&cand).is_ok() {
                return Ok(cand);
            }
        }
        Err(EngineError::make(
            4041,
            "Failed to allocate unique temporary directory",
            base.display().to_string(),
        ))
    }

    pub fn remove_temp_dir(dir: &Path) {
        if dir.as_os_str().is_empty() {
            return;
        }
        let _ = fs::remove_dir_all(dir);
    }
}

pub struct ScopedTempDir {
    path: PathBuf,
}

impl ScopedTempDir {
    pub fn new(prefix: &str) -> EngineResult<Self> {
        Ok(Self {
            path: ExtractionGuard::create_secure_temp_dir(prefix)?,
        })
    }

    pub fn path(&self) -> &Path {
        &self.path
    }
}

impl Drop for ScopedTempDir {
    fn drop(&mut self) {
        ExtractionGuard::remove_temp_dir(&self.path);
    }
}

fn normalize_lexical(path: &Path) -> PathBuf {
    let mut out = PathBuf::new();
    for comp in path.components() {
        match comp {
            Component::CurDir => {}
            Component::ParentDir => {
                out.pop();
            }
            other => out.push(other.as_os_str()),
        }
    }
    out
}

fn is_path_within_root(root: &Path, candidate: &Path) -> bool {
    let r = root.to_string_lossy().to_ascii_lowercase().replace('/', "\\");
    let c = candidate.to_string_lossy().to_ascii_lowercase().replace('/', "\\");
    let r_trimmed = r.trim_end_matches('\\');
    if c == r_trimmed {
        return true;
    }
    let prefix = format!("{r_trimmed}\\");
    c.starts_with(&prefix)
}

#[cfg(windows)]
pub(crate) fn random_bytes(buf: &mut [u8]) {
    use windows_sys::Win32::Security::Cryptography::{
        BCryptGenRandom, BCRYPT_USE_SYSTEM_PREFERRED_RNG,
    };
    let status = unsafe {
        BCryptGenRandom(
            std::ptr::null_mut(),
            buf.as_mut_ptr(),
            buf.len() as u32,
            BCRYPT_USE_SYSTEM_PREFERRED_RNG,
        )
    };
    if status != 0 {
        fallback_random_bytes(buf);
    }
}

#[cfg(not(windows))]
pub(crate) fn random_bytes(buf: &mut [u8]) {
    fallback_random_bytes(buf);
}

fn fallback_random_bytes(buf: &mut [u8]) {
    let mut seed = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map(|d| d.as_nanos() as u64)
        .unwrap_or(0x9E37_79B9_7F4A_7C15)
        ^ ((std::process::id() as u64) << 32);
    for b in buf.iter_mut() {
        seed ^= seed << 13;
        seed ^= seed >> 7;
        seed ^= seed << 17;
        *b = (seed & 0xFF) as u8;
    }
}

fn random_u64() -> u64 {
    let mut b = [0u8; 8];
    random_bytes(&mut b);
    u64::from_le_bytes(b)
}
