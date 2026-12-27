use std::fs::{self, OpenOptions};
use std::io::Write;
use std::path::{Path, PathBuf};
use std::sync::{Mutex, OnceLock};

#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord)]
#[repr(i32)]
pub enum LogLevel {
    Debug = 0,
    Info = 1,
    Warning = 2,
    Error = 3,
}

impl LogLevel {
    pub fn from_i32(v: i32) -> Self {
        match v {
            0 => Self::Debug,
            2 => Self::Warning,
            3 => Self::Error,
            _ => Self::Info,
        }
    }

    fn as_str(self) -> &'static str {
        match self {
            Self::Debug => "DEBUG",
            Self::Info => "INFO",
            Self::Warning => "WARN",
            Self::Error => "ERROR",
        }
    }
}

struct LoggerState {
    enabled: bool,
    min_level: LogLevel,
    log_path: PathBuf,
}

fn state() -> &'static Mutex<LoggerState> {
    static STATE: OnceLock<Mutex<LoggerState>> = OnceLock::new();
    STATE.get_or_init(|| {
        Mutex::new(LoggerState {
            enabled: false,
            min_level: LogLevel::Info,
            log_path: PathBuf::new(),
        })
    })
}

pub fn set_enabled(enabled: bool) {
    if let Ok(mut s) = state().lock() {
        s.enabled = enabled;
    }
}

pub fn set_min_level(level: LogLevel) {
    if let Ok(mut s) = state().lock() {
        s.min_level = level;
    }
}

pub fn set_log_file(path: &Path) {
    if let Ok(mut s) = state().lock() {
        s.log_path = path.to_path_buf();
    }
}

pub fn log(level: LogLevel, category: &str, message: &str) {
    let Ok(s) = state().lock() else {
        return;
    };
    if !s.enabled || level < s.min_level || s.log_path.as_os_str().is_empty() {
        return;
    }
    if let Some(parent) = s.log_path.parent() {
        if !parent.as_os_str().is_empty() {
            let _ = fs::create_dir_all(parent);
        }
    }
    if let Ok(mut out) = OpenOptions::new().create(true).append(true).open(&s.log_path) {
        let ts = format_local_timestamp();
        let _ = writeln!(out, "{ts} [{}] [{category}] {message}", level.as_str());
    }
}

#[cfg(windows)]
fn format_local_timestamp() -> String {
    use windows_sys::Win32::Foundation::SYSTEMTIME;
    use windows_sys::Win32::System::SystemInformation::GetLocalTime;
    let mut st: SYSTEMTIME = unsafe { std::mem::zeroed() };
    unsafe { GetLocalTime(&mut st) };
    format!(
        "{:04}-{:02}-{:02} {:02}:{:02}:{:02}",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond
    )
}

#[cfg(not(windows))]
fn format_local_timestamp() -> String {
    let secs = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map(|d| d.as_secs())
        .unwrap_or(0);
    format!("{secs}")
}
