pub mod pure_rust;
pub mod sevenzip_com;

use crate::types::{
    ArchiveEntry, ArchiveFormat, ArchiveInfo, CreateOptions, EngineError, EngineResult,
    ExtractOptions, OperationControl, OverwriteCallback, OverwriteDecision, OverwritePolicy,
    PasswordCallback, ProgressCallback, TestReport,
};
use std::fs;
use std::path::{Path, PathBuf};

pub trait ArchiveBackend: Send + Sync {
    fn name(&self) -> &'static str;
    fn version(&self) -> String;
    fn is_available(&self) -> bool;
    fn supports_read(&self, format: ArchiveFormat) -> bool;
    fn supports_write(&self, format: ArchiveFormat) -> bool;

    fn open_and_list(
        &self,
        archive_path: &Path,
        format: ArchiveFormat,
        password: &str,
        password_cb: Option<PasswordCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineResult<(ArchiveInfo, Vec<ArchiveEntry>)>;

    fn extract(
        &self,
        archive_path: &Path,
        format: ArchiveFormat,
        options: &ExtractOptions,
        progress_cb: Option<ProgressCallback<'_>>,
        password_cb: Option<PasswordCallback<'_>>,
        overwrite_cb: Option<OverwriteCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineError;

    fn extract_entry_to_memory(
        &self,
        archive_path: &Path,
        format: ArchiveFormat,
        internal_path: &str,
        max_bytes: u64,
        password: &str,
        password_cb: Option<PasswordCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineResult<Vec<u8>>;

    fn create(
        &self,
        inputs: &[PathBuf],
        options: &CreateOptions,
        progress_cb: Option<ProgressCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineError;

    fn test(
        &self,
        archive_path: &Path,
        format: ArchiveFormat,
        password: &str,
        password_cb: Option<PasswordCallback<'_>>,
        progress_cb: Option<ProgressCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineResult<TestReport>;
}

pub struct InputItem {
    pub disk_path: PathBuf,
    pub archive_path: String,
    pub is_dir: bool,
    pub size: u64,
    pub mtime_unix: i64,
}

pub fn normalize_archive_path(raw: &str) -> String {
    let mut s = raw.replace('\\', "/");
    while s.starts_with('/') {
        s.remove(0);
    }
    while s.ends_with('/') {
        s.pop();
    }
    s
}

pub fn entry_basename(norm: &str) -> String {
    norm.rsplit('/').next().unwrap_or(norm).to_string()
}

pub fn matches_selection(norm_path: &str, selected: &[String]) -> bool {
    if selected.is_empty() {
        return true;
    }
    for sel in selected {
        let s = normalize_archive_path(sel);
        if norm_path == s {
            return true;
        }
        if norm_path.len() > s.len()
            && norm_path.starts_with(&s)
            && norm_path.as_bytes()[s.len()] == b'/'
        {
            return true;
        }
    }
    false
}

pub fn file_mtime_unix(meta: &fs::Metadata) -> i64 {
    meta.modified()
        .ok()
        .and_then(|t| t.duration_since(std::time::UNIX_EPOCH).ok())
        .map(|d| d.as_secs() as i64)
        .unwrap_or(0)
}

pub fn collect_input_items(inputs: &[PathBuf], base_dir: Option<&Path>) -> EngineResult<Vec<InputItem>> {
    let mut items = Vec::new();
    for input in inputs {
        if !input.exists() {
            return Err(EngineError::make(
                2001,
                "Input path does not exist",
                input.display().to_string(),
            ));
        }
        let root_base = base_dir
            .filter(|b| !b.as_os_str().is_empty())
            .map(PathBuf::from)
            .or_else(|| input.parent().map(PathBuf::from))
            .unwrap_or_else(|| PathBuf::from("."));
        collect_recursive(input, &root_base, &mut items)?;
    }
    Ok(items)
}

fn collect_recursive(path: &Path, base: &Path, out: &mut Vec<InputItem>) -> EngineResult<()> {
    let meta = fs::metadata(path).map_err(|e| {
        EngineError::make(2002, "Failed to read input metadata", format!("{}: {e}", path.display()))
    })?;
    let rel = path
        .strip_prefix(base)
        .unwrap_or_else(|_| Path::new(path.file_name().unwrap_or(path.as_os_str())));
    let arc_path = normalize_archive_path(&rel.to_string_lossy());
    if meta.is_dir() {
        if !arc_path.is_empty() {
            out.push(InputItem {
                disk_path: path.to_path_buf(),
                archive_path: arc_path,
                is_dir: true,
                size: 0,
                mtime_unix: file_mtime_unix(&meta),
            });
        }
        let entries = fs::read_dir(path).map_err(|e| {
            EngineError::make(2003, "Failed to enumerate directory", format!("{}: {e}", path.display()))
        })?;
        for entry in entries {
            let entry = entry.map_err(|e| EngineError::make(2004, "Directory read error", e.to_string()))?;
            collect_recursive(&entry.path(), base, out)?;
        }
    } else {
        out.push(InputItem {
            disk_path: path.to_path_buf(),
            archive_path: arc_path,
            is_dir: false,
            size: meta.len(),
            mtime_unix: file_mtime_unix(&meta),
        });
    }
    Ok(())
}

pub fn make_unique_renamed_path(target: &Path) -> PathBuf {
    let parent = target.parent().unwrap_or_else(|| Path::new("."));
    let stem = target.file_stem().and_then(|s| s.to_str()).unwrap_or("file");
    let ext = target.extension().and_then(|s| s.to_str());
    for i in 1..100_000 {
        let name = match ext {
            Some(e) if !e.is_empty() => format!("{stem} ({i}).{e}"),
            _ => format!("{stem} ({i})"),
        };
        let cand = parent.join(name);
        if !cand.exists() {
            return cand;
        }
    }
    target.to_path_buf()
}

pub enum TargetResolution {
    Write(PathBuf),
    Skip,
    Cancel,
}

pub fn resolve_overwrite_target(
    target: PathBuf,
    incoming_size: u64,
    incoming_mtime: i64,
    policy: &mut OverwritePolicy,
    overwrite_cb: Option<OverwriteCallback<'_>>,
) -> TargetResolution {
    if !target.exists() {
        return TargetResolution::Write(target);
    }
    match *policy {
        OverwritePolicy::OverwriteAll => TargetResolution::Write(target),
        OverwritePolicy::SkipExisting => TargetResolution::Skip,
        OverwritePolicy::AutoRename => TargetResolution::Write(make_unique_renamed_path(&target)),
        OverwritePolicy::ReplaceOlder => {
            let existing_mtime = fs::metadata(&target).map(|m| file_mtime_unix(&m)).unwrap_or(0);
            if incoming_mtime > existing_mtime {
                TargetResolution::Write(target)
            } else {
                TargetResolution::Skip
            }
        }
        OverwritePolicy::Ask => {
            if let Some(cb) = overwrite_cb {
                let existing_size = fs::metadata(&target).map(|m| m.len()).unwrap_or(0);
                match cb(&target.to_string_lossy(), existing_size, incoming_size) {
                    OverwriteDecision::Overwrite => TargetResolution::Write(target),
                    OverwriteDecision::OverwriteAll => {
                        *policy = OverwritePolicy::OverwriteAll;
                        TargetResolution::Write(target)
                    }
                    OverwriteDecision::Skip => TargetResolution::Skip,
                    OverwriteDecision::SkipAll => {
                        *policy = OverwritePolicy::SkipExisting;
                        TargetResolution::Skip
                    }
                    OverwriteDecision::AutoRename => {
                        TargetResolution::Write(make_unique_renamed_path(&target))
                    }
                    OverwriteDecision::Cancel => TargetResolution::Cancel,
                }
            } else {
                TargetResolution::Skip
            }
        }
    }
}

#[cfg(windows)]
pub fn set_file_mtime_unix(path: &Path, mtime_unix: i64) {
    if mtime_unix <= 0 {
        return;
    }
    use std::os::windows::ffi::OsStrExt;
    use windows_sys::Win32::Foundation::{CloseHandle, FILETIME, INVALID_HANDLE_VALUE};
    use windows_sys::Win32::Storage::FileSystem::{
        CreateFileW, SetFileTime, FILE_FLAG_BACKUP_SEMANTICS, FILE_SHARE_DELETE, FILE_SHARE_READ,
        FILE_SHARE_WRITE, FILE_WRITE_ATTRIBUTES, OPEN_EXISTING,
    };
    let val = (mtime_unix as u64 + 11_644_473_600u64).saturating_mul(10_000_000u64);
    let ft = FILETIME {
        dwLowDateTime: (val & 0xFFFF_FFFF) as u32,
        dwHighDateTime: (val >> 32) as u32,
    };
    let wide: Vec<u16> = path.as_os_str().encode_wide().chain(Some(0)).collect();
    unsafe {
        let h = CreateFileW(
            wide.as_ptr(),
            FILE_WRITE_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            std::ptr::null(),
            OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS,
            std::ptr::null_mut(),
        );
        if h != INVALID_HANDLE_VALUE {
            SetFileTime(h, std::ptr::null(), std::ptr::null(), &ft);
            CloseHandle(h);
        }
    }
}

#[cfg(not(windows))]
pub fn set_file_mtime_unix(_path: &Path, _mtime_unix: i64) {}
