use crate::security::random_bytes;
use crate::types::{
    ArchiveFormat, CompressionLevel, CompressionMethod, EncryptionMethod, EngineError,
    EngineResult, OverwritePolicy, SecurityLimits,
};
use base64::Engine as _;
use serde::{Deserialize, Serialize};
use std::collections::HashMap;
use std::fs;
use std::path::{Path, PathBuf};

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[repr(i32)]
pub enum ThemeMode {
    Dark = 0,
    Light = 1,
    System = 2,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[repr(i32)]
pub enum UiDensity {
    Compact = 0,
    Normal = 1,
    Comfortable = 2,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[repr(i32)]
pub enum BrowserViewMode {
    Details = 0,
    List = 1,
    LargeIcons = 2,
    SmallIcons = 3,
    Grid = 4,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct CompressionProfile {
    pub name: String,
    pub format: ArchiveFormat,
    pub level: CompressionLevel,
    pub method: CompressionMethod,
    pub dictionary_size_bytes: u64,
    pub word_size: u32,
    pub solid_block_size_bytes: u64,
    pub thread_count: u32,
    pub encryption: EncryptionMethod,
    pub encrypt_headers: bool,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ExplorerMenuToggles {
    pub enabled: bool,
    pub open_with_catorar: bool,
    pub add_to_archive: bool,
    pub add_to_zip: bool,
    pub add_to_7z: bool,
    pub compress_and_email: bool,
    pub extract_files: bool,
    pub extract_here: bool,
    pub extract_to_folder: bool,
    pub test_archive: bool,
    pub calculate_checksum: bool,
}

impl Default for ExplorerMenuToggles {
    fn default() -> Self {
        Self {
            enabled: false,
            open_with_catorar: true,
            add_to_archive: true,
            add_to_zip: true,
            add_to_7z: true,
            compress_and_email: false,
            extract_files: true,
            extract_here: true,
            extract_to_folder: true,
            test_archive: true,
            calculate_checksum: true,
        }
    }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct AppSettings {
    pub theme_mode: ThemeMode,
    pub accent_color_hex: String,
    pub use_system_accent_color: bool,
    pub enable_mica_backdrop: bool,
    pub font_size_pt: i32,
    pub density: UiDensity,
    pub toolbar_icon_size: i32,
    pub show_sidebar: bool,
    pub show_preview_panel: bool,
    pub enable_animations: bool,
    pub default_view_mode: BrowserViewMode,
    pub language: String,

    pub default_format: ArchiveFormat,
    pub default_level: CompressionLevel,
    pub default_method: CompressionMethod,
    pub cpu_thread_limit: u32,
    pub memory_limit_mib: u64,
    pub profiles: Vec<CompressionProfile>,

    pub default_extract_path: String,
    pub default_overwrite_policy: OverwritePolicy,
    pub open_folder_after_extract: bool,
    pub preserve_timestamps: bool,
    pub custom_temp_dir: String,

    pub context_menu: ExplorerMenuToggles,
    pub associated_extensions: Vec<String>,

    pub auto_clean_temp_on_exit: bool,
    pub enable_logging: bool,
    pub max_concurrent_ops: i32,
    pub security_limits: SecurityLimits,
    pub restore_tabs_on_startup: bool,

    pub recent_archives: Vec<String>,
    pub recent_extract_destinations: Vec<String>,
    pub favorite_paths: Vec<String>,
}

impl Default for AppSettings {
    fn default() -> Self {
        Self {
            theme_mode: ThemeMode::Dark,
            accent_color_hex: "#7C5CFC".into(),
            use_system_accent_color: false,
            enable_mica_backdrop: true,
            font_size_pt: 9,
            density: UiDensity::Compact,
            toolbar_icon_size: 16,
            show_sidebar: true,
            show_preview_panel: false,
            enable_animations: true,
            default_view_mode: BrowserViewMode::Details,
            language: "en".into(),
            default_format: ArchiveFormat::SevenZip,
            default_level: CompressionLevel::Normal,
            default_method: CompressionMethod::Lzma2,
            cpu_thread_limit: 0,
            memory_limit_mib: 0,
            profiles: vec![
                CompressionProfile {
                    name: "Fast ZIP (Compatible)".into(),
                    format: ArchiveFormat::Zip,
                    level: CompressionLevel::Fast,
                    method: CompressionMethod::Deflate,
                    dictionary_size_bytes: 0,
                    word_size: 0,
                    solid_block_size_bytes: 0,
                    thread_count: 0,
                    encryption: EncryptionMethod::None,
                    encrypt_headers: false,
                },
                CompressionProfile {
                    name: "Balanced 7Z (LZMA2)".into(),
                    format: ArchiveFormat::SevenZip,
                    level: CompressionLevel::Normal,
                    method: CompressionMethod::Lzma2,
                    dictionary_size_bytes: 16 * 1024 * 1024,
                    word_size: 32,
                    solid_block_size_bytes: 0,
                    thread_count: 0,
                    encryption: EncryptionMethod::None,
                    encrypt_headers: false,
                },
                CompressionProfile {
                    name: "Ultra 7Z (Max Ratio)".into(),
                    format: ArchiveFormat::SevenZip,
                    level: CompressionLevel::Ultra,
                    method: CompressionMethod::Lzma2,
                    dictionary_size_bytes: 64 * 1024 * 1024,
                    word_size: 64,
                    solid_block_size_bytes: 0,
                    thread_count: 0,
                    encryption: EncryptionMethod::None,
                    encrypt_headers: false,
                },
                CompressionProfile {
                    name: "Fast TAR.ZST (Zstandard)".into(),
                    format: ArchiveFormat::TarZst,
                    level: CompressionLevel::Normal,
                    method: CompressionMethod::Zstd,
                    dictionary_size_bytes: 0,
                    word_size: 0,
                    solid_block_size_bytes: 0,
                    thread_count: 0,
                    encryption: EncryptionMethod::None,
                    encrypt_headers: false,
                },
            ],
            default_extract_path: String::new(),
            default_overwrite_policy: OverwritePolicy::Ask,
            open_folder_after_extract: true,
            preserve_timestamps: true,
            custom_temp_dir: String::new(),
            context_menu: ExplorerMenuToggles::default(),
            associated_extensions: Vec::new(),
            auto_clean_temp_on_exit: true,
            enable_logging: false,
            max_concurrent_ops: 2,
            security_limits: SecurityLimits::default(),
            restore_tabs_on_startup: false,
            recent_archives: Vec::new(),
            recent_extract_destinations: Vec::new(),
            favorite_paths: Vec::new(),
        }
    }
}

pub fn is_portable_mode() -> bool {
    if let Ok(exe) = std::env::current_exe() {
        if let Some(dir) = exe.parent() {
            return dir.join("portable.flag").exists() || dir.join("catorar.portable").exists();
        }
    }
    false
}

pub fn default_settings_path() -> PathBuf {
    if is_portable_mode() {
        if let Ok(exe) = std::env::current_exe() {
            if let Some(dir) = exe.parent() {
                return dir.join("settings.ini");
            }
        }
    }
    if let Ok(appdata) = std::env::var("APPDATA") {
        return PathBuf::from(appdata).join("CatoRAR").join("settings.ini");
    }
    PathBuf::from("settings.ini")
}

pub fn load_settings(path: Option<&Path>) -> AppSettings {
    let target = path
        .filter(|p| !p.as_os_str().is_empty())
        .map(PathBuf::from)
        .unwrap_or_else(default_settings_path);
    let content = match fs::read_to_string(&target) {
        Ok(c) => c,
        Err(_) => return AppSettings::default(),
    };

    // Support JSON or legacy INI key=value format seamlessly
    if content.trim_start().starts_with('{') {
        if let Ok(parsed) = serde_json::from_str::<AppSettings>(&content) {
            return parsed;
        }
    }

    let mut kv: HashMap<String, String> = HashMap::new();
    for line in content.lines() {
        let t = line.trim();
        if t.is_empty() || t.starts_with('#') || t.starts_with(';') || t.starts_with('[') {
            continue;
        }
        if let Some((k, v)) = t.split_once('=') {
            kv.insert(k.trim().to_string(), v.trim().to_string());
        }
    }

    let get_str = |k: &str, def: &str| kv.get(k).cloned().unwrap_or_else(|| def.to_string());
    let get_bool = |k: &str, def: bool| {
        kv.get(k)
            .map(|v| matches!(v.as_str(), "1" | "true" | "TRUE" | "yes"))
            .unwrap_or(def)
    };
    let get_i32 = |k: &str, def: i32| kv.get(k).and_then(|v| v.parse().ok()).unwrap_or(def);
    let get_u64 = |k: &str, def: u64| kv.get(k).and_then(|v| v.parse().ok()).unwrap_or(def);
    let get_list = |k: &str| {
        kv.get(k)
            .map(|v| {
                v.split('|')
                    .filter(|s| !s.is_empty())
                    .map(|s| s.to_string())
                    .collect::<Vec<_>>()
            })
            .unwrap_or_default()
    };

    let mut s = AppSettings::default();
    s.theme_mode = match get_i32("themeMode", 0) {
        1 => ThemeMode::Light,
        2 => ThemeMode::System,
        _ => ThemeMode::Dark,
    };
    s.accent_color_hex = get_str("accentColorHex", "#7C5CFC");
    s.use_system_accent_color = get_bool("useSystemAccentColor", false);
    s.enable_mica_backdrop = get_bool("enableMicaBackdrop", true);
    s.font_size_pt = get_i32("fontSizePt", 9).clamp(8, 16);
    s.density = match get_i32("density", 0) {
        1 => UiDensity::Normal,
        2 => UiDensity::Comfortable,
        _ => UiDensity::Compact,
    };
    s.toolbar_icon_size = get_i32("toolbarIconSize", 16).clamp(14, 32);
    s.show_sidebar = get_bool("showSidebar", true);
    s.show_preview_panel = get_bool("showPreviewPanel", false);
    s.enable_animations = get_bool("enableAnimations", true);
    s.default_view_mode = match get_i32("defaultViewMode", 0) {
        1 => BrowserViewMode::List,
        2 => BrowserViewMode::LargeIcons,
        3 => BrowserViewMode::SmallIcons,
        4 => BrowserViewMode::Grid,
        _ => BrowserViewMode::Details,
    };
    s.language = get_str("language", "en");
    s.cpu_thread_limit = get_i32("cpuThreadLimit", 0).max(0) as u32;
    s.memory_limit_mib = get_u64("memoryLimitMiB", 0);
    s.default_extract_path = get_str("defaultExtractPath", "");
    s.default_overwrite_policy = match get_i32("defaultOverwritePolicy", 0) {
        1 => OverwritePolicy::OverwriteAll,
        2 => OverwritePolicy::SkipExisting,
        3 => OverwritePolicy::AutoRename,
        4 => OverwritePolicy::ReplaceOlder,
        _ => OverwritePolicy::Ask,
    };
    s.open_folder_after_extract = get_bool("openFolderAfterExtract", true);
    s.preserve_timestamps = get_bool("preserveTimestamps", true);
    s.custom_temp_dir = get_str("customTempDir", "");
    s.auto_clean_temp_on_exit = get_bool("autoCleanTempOnExit", true);
    s.enable_logging = get_bool("enableLogging", false);
    s.max_concurrent_ops = get_i32("maxConcurrentOps", 2).clamp(1, 8);
    s.restore_tabs_on_startup = get_bool("restoreTabsOnStartup", false);
    s.recent_archives = get_list("recentArchives");
    s.recent_extract_destinations = get_list("recentExtractDestinations");
    s.favorite_paths = get_list("favoritePaths");
    s.associated_extensions = get_list("associatedExtensions");
    s
}

pub fn save_settings(settings: &AppSettings, path: Option<&Path>) -> EngineError {
    let target = path
        .filter(|p| !p.as_os_str().is_empty())
        .map(PathBuf::from)
        .unwrap_or_else(default_settings_path);
    if let Some(parent) = target.parent() {
        if !parent.as_os_str().is_empty() {
            let _ = fs::create_dir_all(parent);
        }
    }
    match serde_json::to_string_pretty(settings) {
        Ok(json) => match fs::write(&target, json) {
            Ok(_) => EngineError::success(),
            Err(e) => EngineError::make(5001, "Failed to save settings file", e.to_string()),
        },
        Err(e) => EngineError::make(5002, "Failed to serialize settings", e.to_string()),
    }
}

#[cfg(windows)]
pub fn protect_secret_dpapi(plaintext: &str) -> EngineResult<String> {
    use windows_sys::Win32::Security::Cryptography::{
        CryptProtectData, CRYPTPROTECT_UI_FORBIDDEN, CRYPT_INTEGER_BLOB,
    };
    use windows_sys::Win32::Foundation::LocalFree;

    let mut input = plaintext.as_bytes().to_vec();
    let in_blob = CRYPT_INTEGER_BLOB {
        cbData: input.len() as u32,
        pbData: input.as_mut_ptr(),
    };
    let mut out_blob = CRYPT_INTEGER_BLOB {
        cbData: 0,
        pbData: std::ptr::null_mut(),
    };

    let ok = unsafe {
        CryptProtectData(
            &in_blob,
            std::ptr::null(),
            std::ptr::null(),
            std::ptr::null_mut(),
            std::ptr::null(),
            CRYPTPROTECT_UI_FORBIDDEN,
            &mut out_blob,
        )
    };
    for b in &mut input {
        unsafe { std::ptr::write_volatile(b, 0) };
    }
    if ok == 0 || out_blob.pbData.is_null() {
        return Err(EngineError::make(5101, "Windows DPAPI CryptProtectData failed", ""));
    }
    let slice = unsafe { std::slice::from_raw_parts(out_blob.pbData, out_blob.cbData as usize) };
    let encoded = base64::engine::general_purpose::STANDARD.encode(slice);
    unsafe { LocalFree(out_blob.pbData as _) };
    Ok(encoded)
}

#[cfg(not(windows))]
pub fn protect_secret_dpapi(_plaintext: &str) -> EngineResult<String> {
    Err(EngineError::make(5100, "DPAPI is only available on Windows", ""))
}

#[cfg(windows)]
pub fn unprotect_secret_dpapi(base64_cipher: &str) -> EngineResult<String> {
    use windows_sys::Win32::Security::Cryptography::{
        CryptUnprotectData, CRYPTPROTECT_UI_FORBIDDEN, CRYPT_INTEGER_BLOB,
    };
    use windows_sys::Win32::Foundation::LocalFree;

    let mut cipher = base64::engine::general_purpose::STANDARD
        .decode(base64_cipher)
        .map_err(|e| EngineError::make(5102, "Invalid Base64 DPAPI blob", e.to_string()))?;
    let in_blob = CRYPT_INTEGER_BLOB {
        cbData: cipher.len() as u32,
        pbData: cipher.as_mut_ptr(),
    };
    let mut out_blob = CRYPT_INTEGER_BLOB {
        cbData: 0,
        pbData: std::ptr::null_mut(),
    };
    let ok = unsafe {
        CryptUnprotectData(
            &in_blob,
            std::ptr::null_mut(),
            std::ptr::null(),
            std::ptr::null_mut(),
            std::ptr::null(),
            CRYPTPROTECT_UI_FORBIDDEN,
            &mut out_blob,
        )
    };
    if ok == 0 || out_blob.pbData.is_null() {
        return Err(EngineError::make(5103, "Windows DPAPI CryptUnprotectData failed", ""));
    }
    let slice = unsafe { std::slice::from_raw_parts_mut(out_blob.pbData, out_blob.cbData as usize) };
    let plain = String::from_utf8_lossy(slice).into_owned();
    for b in slice.iter_mut() {
        unsafe { std::ptr::write_volatile(b, 0) };
    }
    unsafe { LocalFree(out_blob.pbData as _) };
    Ok(plain)
}

#[cfg(not(windows))]
pub fn unprotect_secret_dpapi(_base64_cipher: &str) -> EngineResult<String> {
    Err(EngineError::make(5100, "DPAPI is only available on Windows", ""))
}

pub fn generate_secure_password(length: usize, include_symbols: bool) -> String {
    let len = length.clamp(8, 128);
    let alphabet: &[u8] = if include_symbols {
        b"ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789!@#$%^&*()-_=+[]{}?"
    } else {
        b"ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789"
    };
    let mut rnd = vec![0u8; len];
    random_bytes(&mut rnd);
    rnd.into_iter()
        .map(|b| alphabet[(b as usize) % alphabet.len()] as char)
        .collect()
}

pub fn evaluate_password_strength(password: &str) -> (i32, String) {
    if password.is_empty() {
        return (0, "None".into());
    }
    let mut score = (password.len().min(20) as i32) * 3;
    let has_lower = password.bytes().any(|b| b.is_ascii_lowercase());
    let has_upper = password.bytes().any(|b| b.is_ascii_uppercase());
    let has_digit = password.bytes().any(|b| b.is_ascii_digit());
    let has_sym = password.bytes().any(|b| !b.is_ascii_alphanumeric());
    if has_lower {
        score += 10;
    }
    if has_upper {
        score += 10;
    }
    if has_digit {
        score += 10;
    }
    if has_sym {
        score += 10;
    }
    score = score.clamp(0, 100);
    let label = match score {
        0..=34 => "Weak",
        35..=59 => "Fair",
        60..=79 => "Good",
        _ => "Strong",
    };
    (score, label.into())
}
