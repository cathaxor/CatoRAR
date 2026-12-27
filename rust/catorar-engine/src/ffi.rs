//! C ABI Foreign Function Interface exposing the 100% Rust CatoRAR backend
//! (`catorar_engine.dll`) to the native Qt 6 C++ GUI shell and GoogleTest suite.

use crate::capabilities::all_capabilities;
use crate::detector::{detect_buffer, detect_file, find_volume_siblings, infer_creation_format_from_path, is_likely_archive};
use crate::engine::ArchiveEngine;
use crate::hasher;
use crate::logger::{self, LogLevel};
use crate::platform;
use crate::preview;
use crate::security::ExtractionGuard;
use crate::settings::{self, AppSettings, ExplorerMenuToggles};
use crate::types::{
    ArchiveEntry, CreateOptions, EngineError, ExtractOptions, OperationControl, OverwriteDecision,
    SecurityLimits,
};
use base64::Engine as _;
use serde::{Deserialize, Serialize};
use std::ffi::{c_char, c_void, CStr, CString};
use std::path::{Path, PathBuf};

pub type CProgressCb = Option<extern "C" fn(*const c_char, *mut c_void)>;
pub type CPasswordCb = Option<extern "C" fn(*const c_char, i32, *mut c_void) -> *mut c_char>;
pub type COverwriteCb = Option<extern "C" fn(*const c_char, u64, u64, *mut c_void) -> i32>;
pub type CFreeStrCb = Option<extern "C" fn(*mut c_char)>;

#[repr(C)]
pub struct FfiCallbacks {
    pub user_data: *mut c_void,
    pub on_progress: CProgressCb,
    pub on_password: CPasswordCb,
    pub on_overwrite: COverwriteCb,
    pub free_host_string: CFreeStrCb,
}

#[derive(Serialize)]
struct FfiEnvelope<T: Serialize> {
    ok: bool,
    error: EngineError,
    #[serde(skip_serializing_if = "Option::is_none")]
    data: Option<T>,
}

fn to_c_json<T: Serialize>(res: Result<T, EngineError>) -> *mut c_char {
    let env = match res {
        Ok(data) => FfiEnvelope {
            ok: true,
            error: EngineError::success(),
            data: Some(data),
        },
        Err(error) => FfiEnvelope {
            ok: false,
            error,
            data: None,
        },
    };
    let s = serde_json::to_string(&env).unwrap_or_else(|_| r#"{"ok":false,"error":{"code":9999,"message":"JSON serialization failed","detail":""}}"#.into());
    CString::new(s).map(CString::into_raw).unwrap_or(std::ptr::null_mut())
}

fn c_str_to_str<'a>(ptr: *const c_char) -> &'a str {
    if ptr.is_null() {
        ""
    } else {
        unsafe { CStr::from_ptr(ptr) }.to_str().unwrap_or("")
    }
}

#[no_mangle]
pub extern "C" fn catorar_free_string(ptr: *mut c_char) {
    if !ptr.is_null() {
        unsafe {
            drop(CString::from_raw(ptr));
        }
    }
}

#[no_mangle]
pub extern "C" fn catorar_engine_new() -> *mut ArchiveEngine {
    Box::into_raw(Box::new(ArchiveEngine::new()))
}

#[no_mangle]
pub extern "C" fn catorar_engine_free(engine: *mut ArchiveEngine) {
    if !engine.is_null() {
        unsafe {
            drop(Box::from_raw(engine));
        }
    }
}

#[no_mangle]
pub extern "C" fn catorar_control_new() -> *mut OperationControl {
    Box::into_raw(Box::new(OperationControl::new()))
}

#[no_mangle]
pub extern "C" fn catorar_control_free(ctrl: *mut OperationControl) {
    if !ctrl.is_null() {
        unsafe {
            drop(Box::from_raw(ctrl));
        }
    }
}

#[no_mangle]
pub extern "C" fn catorar_control_cancel(ctrl: *mut OperationControl) {
    if !ctrl.is_null() {
        unsafe { (*ctrl).request_cancel() };
    }
}

#[no_mangle]
pub extern "C" fn catorar_control_pause(ctrl: *mut OperationControl) {
    if !ctrl.is_null() {
        unsafe { (*ctrl).pause() };
    }
}

#[no_mangle]
pub extern "C" fn catorar_control_resume(ctrl: *mut OperationControl) {
    if !ctrl.is_null() {
        unsafe { (*ctrl).resume() };
    }
}

#[no_mangle]
pub extern "C" fn catorar_control_is_cancelled(ctrl: *const OperationControl) -> i32 {
    if ctrl.is_null() {
        0
    } else if unsafe { (*ctrl).is_cancelled() } {
        1
    } else {
        0
    }
}

#[no_mangle]
pub extern "C" fn catorar_control_is_paused(ctrl: *const OperationControl) -> i32 {
    if ctrl.is_null() {
        0
    } else if unsafe { (*ctrl).is_paused() } {
        1
    } else {
        0
    }
}

#[no_mangle]
pub extern "C" fn catorar_harden_dll_search_order() {
    ExtractionGuard::harden_process_dll_search_order();
}

#[no_mangle]
pub extern "C" fn catorar_platform_apply_window_backdrop(hwnd: usize, dark_mode: i32, enable_mica: i32) {
    platform::apply_window_backdrop(hwnd, dark_mode != 0, enable_mica != 0);
}

#[no_mangle]
pub extern "C" fn catorar_platform_is_system_dark_theme() -> i32 {
    if platform::is_system_dark_theme() { 1 } else { 0 }
}

#[no_mangle]
pub extern "C" fn catorar_platform_allows_client_animations() -> i32 {
    if platform::allows_client_animations() { 1 } else { 0 }
}

#[no_mangle]
pub extern "C" fn catorar_platform_is_windows11() -> i32 {
    if platform::is_windows_11_or_greater() { 1 } else { 0 }
}

#[no_mangle]
pub extern "C" fn catorar_platform_set_power_execution_active(active: i32) {
    platform::set_power_execution_active(active != 0);
}

#[no_mangle]
pub extern "C" fn catorar_logger_set_enabled(enabled: i32) {
    logger::set_enabled(enabled != 0);
}

#[no_mangle]
pub extern "C" fn catorar_logger_set_min_level(level: i32) {
    logger::set_min_level(LogLevel::from_i32(level));
}

#[no_mangle]
pub extern "C" fn catorar_logger_set_file(path: *const c_char) {
    logger::set_log_file(Path::new(c_str_to_str(path)));
}

#[no_mangle]
pub extern "C" fn catorar_logger_log(level: i32, category: *const c_char, message: *const c_char) {
    logger::log(LogLevel::from_i32(level), c_str_to_str(category), c_str_to_str(message));
}

#[no_mangle]
pub extern "C" fn catorar_crc32_buffer(data: *const u8, len: usize, seed: u32) -> u32 {
    if data.is_null() || len == 0 {
        return seed;
    }
    let slice = unsafe { std::slice::from_raw_parts(data, len) };
    hasher::crc32_buffer(slice, seed)
}

#[no_mangle]
pub extern "C" fn catorar_hash_buffer_json(data: *const u8, len: usize) -> *mut c_char {
    let slice = if data.is_null() || len == 0 {
        &[][..]
    } else {
        unsafe { std::slice::from_raw_parts(data, len) }
    };
    to_c_json(Ok(hasher::hash_buffer(slice)))
}

#[no_mangle]
pub extern "C" fn catorar_detect_buffer_json(data: *const u8, len: usize, hint: *const c_char) -> *mut c_char {
    let slice = if data.is_null() || len == 0 {
        &[][..]
    } else {
        unsafe { std::slice::from_raw_parts(data, len) }
    };
    to_c_json(Ok(detect_buffer(slice, c_str_to_str(hint))))
}

#[no_mangle]
pub extern "C" fn catorar_build_preview_json(
    filename: *const c_char,
    data: *const u8,
    len: usize,
    original_size: u64,
) -> *mut c_char {
    let slice = if data.is_null() || len == 0 {
        &[][..]
    } else {
        unsafe { std::slice::from_raw_parts(data, len) }
    };
    to_c_json(Ok(preview::build_preview(c_str_to_str(filename), slice, original_size)))
}

#[no_mangle]
pub extern "C" fn catorar_format_hex_dump(data: *const u8, len: usize, max_bytes: usize) -> *mut c_char {
    let slice = if data.is_null() || len == 0 {
        &[][..]
    } else {
        unsafe { std::slice::from_raw_parts(data, len) }
    };
    let s = preview::format_hex_dump(slice, max_bytes);
    CString::new(s).map(CString::into_raw).unwrap_or(std::ptr::null_mut())
}

#[derive(Deserialize)]
#[serde(tag = "op")]
enum RpcRequest {
    #[serde(rename = "is_seven_zip_available")]
    IsSevenZipAvailable,
    #[serde(rename = "backend_statuses")]
    BackendStatuses,
    #[serde(rename = "capabilities")]
    Capabilities { seven_zip_available: bool },
    #[serde(rename = "detect_file")]
    DetectFile { path: String },
    #[serde(rename = "infer_creation_format")]
    InferCreationFormat { path: String },
    #[serde(rename = "is_likely_archive")]
    IsLikelyArchive { path: String },
    #[serde(rename = "find_volume_siblings")]
    FindVolumeSiblings { path: String },
    #[serde(rename = "hash_file")]
    HashFile { path: String },
    #[serde(rename = "validate_entry_path")]
    ValidateEntryPath {
        destination_root: String,
        limits: SecurityLimits,
        raw_entry_path: String,
        is_symlink: bool,
        preserve_directory_structure: bool,
    },
    #[serde(rename = "check_resource_budget")]
    CheckResourceBudget {
        destination_root: String,
        limits: SecurityLimits,
        entry_count: u64,
        entry_bytes: u64,
        total_bytes: u64,
        archive_physical_size: u64,
    },
    #[serde(rename = "is_reserved_device_name")]
    IsReservedDeviceName { component: String },
    #[serde(rename = "is_reparse_point")]
    IsReparsePoint { path: String },
    #[serde(rename = "read_motw")]
    ReadMotw { path: String },
    #[serde(rename = "propagate_motw")]
    PropagateMotw { source: String, extracted: String },
    #[serde(rename = "create_temp_dir")]
    CreateTempDir { prefix: String },
    #[serde(rename = "remove_temp_dir")]
    RemoveTempDir { path: String },
    #[serde(rename = "open_and_list")]
    OpenAndList { path: String, password: String },
    #[serde(rename = "extract")]
    Extract { path: String, options: ExtractOptions },
    #[serde(rename = "extract_entry_to_memory")]
    ExtractEntryToMemory {
        path: String,
        internal_path: String,
        max_bytes: u64,
        password: String,
    },
    #[serde(rename = "create")]
    Create {
        inputs: Vec<String>,
        options: CreateOptions,
    },
    #[serde(rename = "test")]
    Test { path: String, password: String },
    #[serde(rename = "add_files")]
    AddFiles {
        archive_path: String,
        files_to_add: Vec<String>,
        target_subfolder: String,
        password: String,
    },
    #[serde(rename = "delete_entries")]
    DeleteEntries {
        archive_path: String,
        paths_to_delete: Vec<String>,
        password: String,
    },
    #[serde(rename = "rename_entry")]
    RenameEntry {
        archive_path: String,
        old_path: String,
        new_path: String,
        password: String,
    },
    #[serde(rename = "convert_archive")]
    ConvertArchive {
        source_archive: String,
        target_options: CreateOptions,
        source_password: String,
    },
    #[serde(rename = "search_entries")]
    SearchEntries {
        entries: Vec<ArchiveEntry>,
        query: String,
        case_sensitive: bool,
    },
    #[serde(rename = "find_duplicates")]
    FindDuplicates { entries: Vec<ArchiveEntry> },
    #[serde(rename = "benchmark")]
    Benchmark { threads: u32, data_size_bytes: u64 },
    #[serde(rename = "settings_is_portable")]
    SettingsIsPortable,
    #[serde(rename = "settings_default_path")]
    SettingsDefaultPath,
    #[serde(rename = "settings_load")]
    SettingsLoad { path: String },
    #[serde(rename = "settings_save")]
    SettingsSave { settings: AppSettings, path: String },
    #[serde(rename = "dpapi_protect")]
    DpapiProtect { plaintext: String },
    #[serde(rename = "dpapi_unprotect")]
    DpapiUnprotect { cipher: String },
    #[serde(rename = "generate_password")]
    GeneratePassword { length: usize, include_symbols: bool },
    #[serde(rename = "evaluate_password")]
    EvaluatePassword { password: String },
    #[serde(rename = "platform_os_summary")]
    PlatformOsSummary,
    #[serde(rename = "platform_accent_hex")]
    PlatformAccentHex,
    #[serde(rename = "platform_open_default_app")]
    PlatformOpenDefaultApp { path: String },
    #[serde(rename = "platform_reveal_in_explorer")]
    PlatformRevealInExplorer { path: String },
    #[serde(rename = "platform_apply_context_menu")]
    PlatformApplyContextMenu {
        toggles: ExplorerMenuToggles,
        gui_exe_path: String,
    },
    #[serde(rename = "platform_remove_context_menu")]
    PlatformRemoveContextMenu,
    #[serde(rename = "platform_register_associations")]
    PlatformRegisterAssociations {
        extensions: Vec<String>,
        gui_exe_path: String,
    },
    #[serde(rename = "platform_unregister_associations")]
    PlatformUnregisterAssociations,
}

#[no_mangle]
pub extern "C" fn catorar_call_json(
    engine: *const ArchiveEngine,
    request_json: *const c_char,
    control: *const OperationControl,
    callbacks: *const FfiCallbacks,
) -> *mut c_char {
    let req_str = c_str_to_str(request_json);
    let req: RpcRequest = match serde_json::from_str(req_str) {
        Ok(r) => r,
        Err(e) => {
            return to_c_json::<serde_json::Value>(Err(EngineError::make(
                9001,
                "Invalid Rust FFI JSON request",
                e.to_string(),
            )))
        }
    };

    let ctrl_ref = if control.is_null() {
        None
    } else {
        Some(unsafe { &*control })
    };

    let cb_struct = if callbacks.is_null() {
        None
    } else {
        Some(unsafe { &*callbacks })
    };

    let progress_fn = |snap: &crate::types::ProgressSnapshot| {
        if let Some(cbs) = cb_struct {
            if let Some(f) = cbs.on_progress {
                if let Ok(json) = serde_json::to_string(snap) {
                    if let Ok(cs) = CString::new(json) {
                        f(cs.as_ptr(), cbs.user_data);
                    }
                }
            }
        }
    };
    let pass_fn = |arc_name: &str, retry: bool| -> Option<String> {
        let cbs = cb_struct?;
        let f = cbs.on_password?;
        let cs = CString::new(arc_name).ok()?;
        let out_ptr = f(cs.as_ptr(), if retry { 1 } else { 0 }, cbs.user_data);
        if out_ptr.is_null() {
            return None;
        }
        let s = unsafe { CStr::from_ptr(out_ptr) }.to_str().ok().map(|v| v.to_string());
        if let Some(free_fn) = cbs.free_host_string {
            free_fn(out_ptr);
        }
        s
    };
    let overwrite_fn = |target: &str, existing_sz: u64, incoming_sz: u64| -> OverwriteDecision {
        if let Some(cbs) = cb_struct {
            if let Some(f) = cbs.on_overwrite {
                if let Ok(cs) = CString::new(target) {
                    return match f(cs.as_ptr(), existing_sz, incoming_sz, cbs.user_data) {
                        0 => OverwriteDecision::Overwrite,
                        1 => OverwriteDecision::OverwriteAll,
                        2 => OverwriteDecision::Skip,
                        3 => OverwriteDecision::SkipAll,
                        4 => OverwriteDecision::AutoRename,
                        _ => OverwriteDecision::Cancel,
                    };
                }
            }
        }
        OverwriteDecision::Skip
    };

    let has_prog = cb_struct.and_then(|c| c.on_progress).is_some();
    let has_pass = cb_struct.and_then(|c| c.on_password).is_some();
    let has_ow = cb_struct.and_then(|c| c.on_overwrite).is_some();

    let prog_opt: Option<&dyn Fn(&crate::types::ProgressSnapshot)> = if has_prog { Some(&progress_fn) } else { None };
    let pass_opt: Option<&dyn Fn(&str, bool) -> Option<String>> = if has_pass { Some(&pass_fn) } else { None };
    let ow_opt: Option<&dyn Fn(&str, u64, u64) -> OverwriteDecision> = if has_ow { Some(&overwrite_fn) } else { None };

    let eng = || -> Result<&ArchiveEngine, EngineError> {
        if engine.is_null() {
            Err(EngineError::make(9002, "Null ArchiveEngine handle", ""))
        } else {
            Ok(unsafe { &*engine })
        }
    };

    match req {
        RpcRequest::IsSevenZipAvailable => to_c_json(eng().map(|e| e.is_seven_zip_available())),
        RpcRequest::BackendStatuses => to_c_json(eng().map(|e| e.backend_statuses())),
        RpcRequest::Capabilities { seven_zip_available } => to_c_json(Ok(all_capabilities(seven_zip_available))),
        RpcRequest::DetectFile { path } => to_c_json(Ok(detect_file(Path::new(&path)))),
        RpcRequest::InferCreationFormat { path } => to_c_json(Ok(infer_creation_format_from_path(Path::new(&path)))),
        RpcRequest::IsLikelyArchive { path } => to_c_json(Ok(is_likely_archive(Path::new(&path)))),
        RpcRequest::FindVolumeSiblings { path } => to_c_json(Ok(
            find_volume_siblings(Path::new(&path))
                .into_iter()
                .map(|p| p.to_string_lossy().into_owned())
                .collect::<Vec<_>>(),
        )),
        RpcRequest::HashFile { path } => to_c_json(hasher::hash_file(Path::new(&path), ctrl_ref, prog_opt)),
        RpcRequest::ValidateEntryPath {
            destination_root,
            limits,
            raw_entry_path,
            is_symlink,
            preserve_directory_structure,
        } => {
            let g = ExtractionGuard::new(Path::new(&destination_root), limits);
            to_c_json(Ok(g.validate_entry_path(&raw_entry_path, is_symlink, preserve_directory_structure)))
        }
        RpcRequest::CheckResourceBudget {
            destination_root,
            limits,
            entry_count,
            entry_bytes,
            total_bytes,
            archive_physical_size,
        } => {
            let g = ExtractionGuard::new(Path::new(&destination_root), limits);
            let e = g.check_resource_budget(entry_count, entry_bytes, total_bytes, archive_physical_size);
            if e.ok() {
                to_c_json(Ok(true))
            } else {
                to_c_json::<bool>(Err(e))
            }
        }
        RpcRequest::IsReservedDeviceName { component } => {
            to_c_json(Ok(ExtractionGuard::is_windows_reserved_device_name(&component)))
        }
        RpcRequest::IsReparsePoint { path } => to_c_json(Ok(ExtractionGuard::is_reparse_point(Path::new(&path)))),
        RpcRequest::ReadMotw { path } => to_c_json(Ok(ExtractionGuard::read_mark_of_the_web(Path::new(&path)))),
        RpcRequest::PropagateMotw { source, extracted } => {
            ExtractionGuard::propagate_mark_of_the_web(Path::new(&source), Path::new(&extracted));
            to_c_json(Ok(true))
        }
        RpcRequest::CreateTempDir { prefix } => to_c_json(
            ExtractionGuard::create_secure_temp_dir(&prefix).map(|p| p.to_string_lossy().into_owned()),
        ),
        RpcRequest::RemoveTempDir { path } => {
            ExtractionGuard::remove_temp_dir(Path::new(&path));
            to_c_json(Ok(true))
        }
        RpcRequest::OpenAndList { path, password } => to_c_json(eng().and_then(|e| {
            let (info, entries) = e.open_and_list(Path::new(&path), &password, pass_opt, ctrl_ref)?;
            Ok(serde_json::json!({ "info": info, "entries": entries }))
        })),
        RpcRequest::Extract { path, options } => to_c_json(eng().and_then(|e| {
            let err = e.extract(Path::new(&path), &options, prog_opt, pass_opt, ow_opt, ctrl_ref);
            if err.ok() { Ok(true) } else { Err(err) }
        })),
        RpcRequest::ExtractEntryToMemory {
            path,
            internal_path,
            max_bytes,
            password,
        } => to_c_json(eng().and_then(|e| {
            let bytes = e.extract_entry_to_memory(
                Path::new(&path),
                &internal_path,
                max_bytes,
                &password,
                pass_opt,
                ctrl_ref,
            )?;
            Ok(base64::engine::general_purpose::STANDARD.encode(bytes))
        })),
        RpcRequest::Create { inputs, options } => to_c_json(eng().and_then(|e| {
            let paths: Vec<PathBuf> = inputs.into_iter().map(PathBuf::from).collect();
            let err = e.create(&paths, &options, prog_opt, ctrl_ref);
            if err.ok() { Ok(true) } else { Err(err) }
        })),
        RpcRequest::Test { path, password } => {
            to_c_json(eng().and_then(|e| e.test(Path::new(&path), &password, pass_opt, prog_opt, ctrl_ref)))
        }
        RpcRequest::AddFiles {
            archive_path,
            files_to_add,
            target_subfolder,
            password,
        } => to_c_json(eng().and_then(|e| {
            let paths: Vec<PathBuf> = files_to_add.into_iter().map(PathBuf::from).collect();
            let err = e.add_files_to_archive(Path::new(&archive_path), &paths, &target_subfolder, &password, prog_opt, ctrl_ref);
            if err.ok() { Ok(true) } else { Err(err) }
        })),
        RpcRequest::DeleteEntries {
            archive_path,
            paths_to_delete,
            password,
        } => to_c_json(eng().and_then(|e| {
            let err = e.delete_entries_from_archive(Path::new(&archive_path), &paths_to_delete, &password, prog_opt, ctrl_ref);
            if err.ok() { Ok(true) } else { Err(err) }
        })),
        RpcRequest::RenameEntry {
            archive_path,
            old_path,
            new_path,
            password,
        } => to_c_json(eng().and_then(|e| {
            let err = e.rename_entry_in_archive(Path::new(&archive_path), &old_path, &new_path, &password, prog_opt, ctrl_ref);
            if err.ok() { Ok(true) } else { Err(err) }
        })),
        RpcRequest::ConvertArchive {
            source_archive,
            target_options,
            source_password,
        } => to_c_json(eng().and_then(|e| {
            let err = e.convert_archive(Path::new(&source_archive), &target_options, &source_password, prog_opt, pass_opt, ctrl_ref);
            if err.ok() { Ok(true) } else { Err(err) }
        })),
        RpcRequest::SearchEntries {
            entries,
            query,
            case_sensitive,
        } => to_c_json(Ok(ArchiveEngine::search_entries(&entries, &query, case_sensitive))),
        RpcRequest::FindDuplicates { entries } => to_c_json(Ok(ArchiveEngine::find_duplicates(&entries))),
        RpcRequest::Benchmark {
            threads,
            data_size_bytes,
        } => to_c_json(ArchiveEngine::run_benchmark(threads, data_size_bytes, prog_opt, ctrl_ref)),
        RpcRequest::SettingsIsPortable => to_c_json(Ok(settings::is_portable_mode())),
        RpcRequest::SettingsDefaultPath => {
            to_c_json(Ok(settings::default_settings_path().to_string_lossy().into_owned()))
        }
        RpcRequest::SettingsLoad { path } => {
            let p = if path.is_empty() { None } else { Some(Path::new(&path)) };
            to_c_json(Ok(settings::load_settings(p)))
        }
        RpcRequest::SettingsSave { settings, path } => {
            let p = if path.is_empty() { None } else { Some(Path::new(&path)) };
            let err = settings::save_settings(&settings, p);
            if err.ok() { to_c_json(Ok(true)) } else { to_c_json::<bool>(Err(err)) }
        }
        RpcRequest::DpapiProtect { plaintext } => to_c_json(settings::protect_secret_dpapi(&plaintext)),
        RpcRequest::DpapiUnprotect { cipher } => to_c_json(settings::unprotect_secret_dpapi(&cipher)),
        RpcRequest::GeneratePassword {
            length,
            include_symbols,
        } => to_c_json(Ok(settings::generate_secure_password(length, include_symbols))),
        RpcRequest::EvaluatePassword { password } => {
            let (score, label) = settings::evaluate_password_strength(&password);
            to_c_json(Ok(serde_json::json!({ "score": score, "label": label })))
        }
        RpcRequest::PlatformOsSummary => to_c_json(Ok(platform::os_version_summary())),
        RpcRequest::PlatformAccentHex => to_c_json(Ok(platform::system_accent_color_hex())),
        RpcRequest::PlatformOpenDefaultApp { path } => {
            to_c_json(Ok(platform::open_with_default_app(Path::new(&path))))
        }
        RpcRequest::PlatformRevealInExplorer { path } => {
            to_c_json(Ok(platform::reveal_in_explorer(Path::new(&path))))
        }
        RpcRequest::PlatformApplyContextMenu {
            toggles,
            gui_exe_path,
        } => {
            let err = platform::apply_explorer_context_menu(&toggles, Path::new(&gui_exe_path));
            if err.ok() { to_c_json(Ok(true)) } else { to_c_json::<bool>(Err(err)) }
        }
        RpcRequest::PlatformRemoveContextMenu => {
            let err = platform::remove_explorer_context_menu();
            if err.ok() { to_c_json(Ok(true)) } else { to_c_json::<bool>(Err(err)) }
        }
        RpcRequest::PlatformRegisterAssociations {
            extensions,
            gui_exe_path,
        } => {
            let err = platform::register_user_file_associations(&extensions, Path::new(&gui_exe_path));
            if err.ok() { to_c_json(Ok(true)) } else { to_c_json::<bool>(Err(err)) }
        }
        RpcRequest::PlatformUnregisterAssociations => {
            let err = platform::unregister_user_file_associations();
            if err.ok() { to_c_json(Ok(true)) } else { to_c_json::<bool>(Err(err)) }
        }
    }
}
