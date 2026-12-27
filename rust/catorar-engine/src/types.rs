use serde::{Deserialize, Serialize};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Condvar, Mutex};

pub const APP_NAME: &str = "CatoRAR";
pub const APP_DEVELOPER: &str = "CatHaxor";
pub const APP_WEBSITE: &str = "https://cathaxor.com";
pub const APP_VERSION: &str = "2.1.0";

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash, Serialize, Deserialize)]
#[repr(i32)]
pub enum ArchiveFormat {
    Unknown = 0,
    Zip = 1,
    Zipx = 2,
    SevenZip = 3,
    Rar = 4,
    Rar5 = 5,
    Tar = 6,
    TarGz = 7,
    TarBz2 = 8,
    TarXz = 9,
    TarZst = 10,
    Gzip = 11,
    Bzip2 = 12,
    Xz = 13,
    Zstd = 14,
    Lz4 = 15,
    Iso = 16,
    Cab = 17,
    Arj = 18,
    Lzh = 19,
    Lha = 20,
    Cpio = 21,
    Rpm = 22,
    Deb = 23,
    Wim = 24,
    Dmg = 25,
    Vhd = 26,
    Vhdx = 27,
    Udf = 28,
    Xar = 29,
    Apk = 30,
    Jar = 31,
    War = 32,
    Ear = 33,
    Sfx = 34,
}

impl Default for ArchiveFormat {
    fn default() -> Self {
        Self::Unknown
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[repr(i32)]
pub enum CompressionLevel {
    Store = 0,
    Fastest = 1,
    Fast = 3,
    Normal = 5,
    Maximum = 7,
    Ultra = 9,
}

impl Default for CompressionLevel {
    fn default() -> Self {
        Self::Normal
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[repr(i32)]
pub enum CompressionMethod {
    Default = 0,
    Copy = 1,
    Deflate = 2,
    Deflate64 = 3,
    Lzma = 4,
    Lzma2 = 5,
    Ppmd = 6,
    Bzip2 = 7,
    Zstd = 8,
    Lz4 = 9,
}

impl Default for CompressionMethod {
    fn default() -> Self {
        Self::Default
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[repr(i32)]
pub enum EncryptionMethod {
    None = 0,
    Aes256 = 1,
    ZipCrypto = 2,
}

impl Default for EncryptionMethod {
    fn default() -> Self {
        Self::None
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[repr(i32)]
pub enum OverwritePolicy {
    Ask = 0,
    OverwriteAll = 1,
    SkipExisting = 2,
    AutoRename = 3,
    ReplaceOlder = 4,
}

impl Default for OverwritePolicy {
    fn default() -> Self {
        Self::Ask
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[repr(i32)]
pub enum OverwriteDecision {
    Overwrite = 0,
    OverwriteAll = 1,
    Skip = 2,
    SkipAll = 3,
    AutoRename = 4,
    Cancel = 5,
}

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct EngineError {
    pub code: i32,
    pub message: String,
    pub detail: String,
}

impl EngineError {
    pub fn ok(&self) -> bool {
        self.code == 0
    }
    pub fn success() -> Self {
        Self::default()
    }
    pub fn make(code: i32, message: impl Into<String>, detail: impl Into<String>) -> Self {
        Self {
            code,
            message: message.into(),
            detail: detail.into(),
        }
    }
}

pub type EngineResult<T> = Result<T, EngineError>;

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct ArchiveEntry {
    pub index: u32,
    pub path: String,
    pub name: String,
    pub uncompressed_size: u64,
    pub compressed_size: u64,
    pub crc32: u32,
    pub has_crc: bool,
    pub is_directory: bool,
    pub is_encrypted: bool,
    pub is_symlink: bool,
    pub symlink_target: String,
    pub modified_time_unix: i64,
    pub attributes: u32,
    pub method: String,
    pub comment: String,
}

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct ArchiveInfo {
    pub file_path: String,
    pub format: ArchiveFormat,
    pub format_name: String,
    pub backend_name: String,
    pub physical_size: u64,
    pub total_uncompressed_size: u64,
    pub total_compressed_size: u64,
    pub file_count: u64,
    pub directory_count: u64,
    pub is_solid: bool,
    pub is_multi_volume: bool,
    pub volume_count: u32,
    pub has_encrypted_entries: bool,
    pub has_encrypted_headers: bool,
    pub method_summary: String,
    pub comment: String,
    pub detected_volumes: Vec<String>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct SecurityLimits {
    pub max_total_extracted_bytes: u64,
    pub max_single_file_bytes: u64,
    pub max_entry_count: u64,
    pub max_compression_ratio: f64,
    pub bomb_check_min_bytes: u64,
    pub allow_symlinks: bool,
    pub allow_absolute_paths: bool,
    pub allow_alternate_data_streams: bool,
    pub preserve_mark_of_the_web: bool,
}

impl Default for SecurityLimits {
    fn default() -> Self {
        Self {
            max_total_extracted_bytes: 32u64 * 1024 * 1024 * 1024,
            max_single_file_bytes: 16u64 * 1024 * 1024 * 1024,
            max_entry_count: 500_000,
            max_compression_ratio: 250.0,
            bomb_check_min_bytes: 16u64 * 1024 * 1024,
            allow_symlinks: false,
            allow_absolute_paths: false,
            allow_alternate_data_streams: false,
            preserve_mark_of_the_web: true,
        }
    }
}

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct CreateOptions {
    pub output_path: String,
    pub format: ArchiveFormat,
    pub level: CompressionLevel,
    pub method: CompressionMethod,
    pub dictionary_size_bytes: u64,
    pub word_size: u32,
    pub solid_block_size_bytes: u64,
    pub thread_count: u32,
    pub split_volume_bytes: u64,
    pub password: String,
    pub encryption: EncryptionMethod,
    pub encrypt_headers: bool,
    pub delete_source_after_success: bool,
    pub test_after_creation: bool,
    pub preserve_timestamps: bool,
    pub preserve_permissions: bool,
    pub comment: String,
    pub create_sfx: bool,
    pub base_directory: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ExtractOptions {
    pub destination_dir: String,
    pub selected_paths: Vec<String>,
    pub preserve_directory_structure: bool,
    pub overwrite_policy: OverwritePolicy,
    pub password: String,
    pub delete_archive_after_success: bool,
    pub preserve_timestamps: bool,
    pub security_limits: SecurityLimits,
}

impl Default for ExtractOptions {
    fn default() -> Self {
        Self {
            destination_dir: String::new(),
            selected_paths: Vec::new(),
            preserve_directory_structure: true,
            overwrite_policy: OverwritePolicy::Ask,
            password: String::new(),
            delete_archive_after_success: false,
            preserve_timestamps: true,
            security_limits: SecurityLimits::default(),
        }
    }
}

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct ProgressSnapshot {
    pub current_item: String,
    pub current_file_bytes_done: u64,
    pub current_file_bytes_total: u64,
    pub total_bytes_done: u64,
    pub total_bytes_expected: u64,
    pub files_processed: u64,
    pub total_files: u64,
    pub current_speed_bytes_per_sec: f64,
    pub average_speed_bytes_per_sec: f64,
    pub elapsed_seconds: f64,
    pub estimated_remaining_seconds: f64,
    pub compression_ratio: f64,
    pub active_threads: u32,
    pub status_text: String,
    pub supports_pause: bool,
}

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct TestReport {
    pub passed: bool,
    pub entries_tested: u64,
    pub entries_failed: u64,
    pub bytes_verified: u64,
    pub errors: Vec<String>,
    pub backend_name: String,
}

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct HashResult {
    pub crc32: u32,
    pub crc32_hex: String,
    pub sha256_hex: String,
    pub bytes_processed: u64,
}

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct BenchmarkResult {
    pub method_name: String,
    pub threads_used: u32,
    pub data_size_bytes: u64,
    pub compress_mb_per_sec: f64,
    pub decompress_mb_per_sec: f64,
    pub compression_ratio_percent: f64,
    pub compress_seconds: f64,
    pub decompress_seconds: f64,
}

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct DuplicateGroup {
    pub file_size: u64,
    pub crc32: u32,
    pub entries: Vec<ArchiveEntry>,
}

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct BackendStatus {
    pub name: String,
    pub version: String,
    pub available: bool,
    pub detail: String,
}

pub struct OperationControl {
    cancelled: AtomicBool,
    pause_state: Mutex<bool>,
    cv: Condvar,
}

impl Default for OperationControl {
    fn default() -> Self {
        Self::new()
    }
}

impl OperationControl {
    pub fn new() -> Self {
        Self {
            cancelled: AtomicBool::new(false),
            pause_state: Mutex::new(false),
            cv: Condvar::new(),
        }
    }

    pub fn request_cancel(&self) {
        self.cancelled.store(true, Ordering::Release);
        self.resume();
    }

    pub fn is_cancelled(&self) -> bool {
        self.cancelled.load(Ordering::Acquire)
    }

    pub fn pause(&self) {
        if let Ok(mut g) = self.pause_state.lock() {
            *g = true;
        }
    }

    pub fn resume(&self) {
        if let Ok(mut g) = self.pause_state.lock() {
            *g = false;
        }
        self.cv.notify_all();
    }

    pub fn is_paused(&self) -> bool {
        self.pause_state.lock().map(|g| *g).unwrap_or(false)
    }

    pub fn wait_if_paused(&self) -> bool {
        if let Ok(mut g) = self.pause_state.lock() {
            while *g && !self.is_cancelled() {
                match self.cv.wait(g) {
                    Ok(ng) => g = ng,
                    Err(_) => break,
                }
            }
        }
        !self.is_cancelled()
    }
}

pub type ProgressCallback<'a> = &'a dyn Fn(&ProgressSnapshot);
pub type PasswordCallback<'a> = &'a dyn Fn(&str, bool) -> Option<String>;
pub type OverwriteCallback<'a> = &'a dyn Fn(&str, u64, u64) -> OverwriteDecision;
