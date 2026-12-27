use crate::settings::ExplorerMenuToggles;
use crate::types::EngineError;
use std::path::Path;

#[cfg(windows)]
use std::os::windows::ffi::OsStrExt;

#[cfg(windows)]
fn to_wide(s: &str) -> Vec<u16> {
    let mut v: Vec<u16> = s.encode_utf16().collect();
    v.push(0);
    v
}

#[cfg(windows)]
fn path_to_wide(p: &Path) -> Vec<u16> {
    let mut v: Vec<u16> = p.as_os_str().encode_wide().collect();
    v.push(0);
    v
}

#[cfg(windows)]
#[repr(C)]
struct OsVersionInfoW {
    dw_os_version_info_size: u32,
    dw_major_version: u32,
    dw_minor_version: u32,
    dw_build_number: u32,
    dw_platform_id: u32,
    sz_csd_version: [u16; 128],
}

#[cfg(windows)]
fn query_rtl_version() -> Option<(u32, u32, u32)> {
    use windows_sys::Win32::System::LibraryLoader::{GetModuleHandleW, GetProcAddress};
    let ntdll = unsafe { GetModuleHandleW(to_wide("ntdll.dll").as_ptr()) };
    if ntdll.is_null() {
        return None;
    }
    let proc = unsafe { GetProcAddress(ntdll, b"RtlGetVersion\0".as_ptr()) }?;
    let rtl_get_version: unsafe extern "system" fn(*mut OsVersionInfoW) -> i32 =
        unsafe { std::mem::transmute(proc) };
    let mut info: OsVersionInfoW = unsafe { std::mem::zeroed() };
    info.dw_os_version_info_size = std::mem::size_of::<OsVersionInfoW>() as u32;
    if unsafe { rtl_get_version(&mut info) } == 0 {
        Some((info.dw_major_version, info.dw_minor_version, info.dw_build_number))
    } else {
        None
    }
}

pub fn is_windows_11_or_greater() -> bool {
    #[cfg(windows)]
    {
        if let Some((maj, _, build)) = query_rtl_version() {
            return maj > 10 || (maj == 10 && build >= 22000);
        }
    }
    false
}

pub fn os_version_summary() -> String {
    #[cfg(windows)]
    {
        if let Some((maj, min, build)) = query_rtl_version() {
            let name = if build >= 22000 { "Windows 11" } else { "Windows 10" };
            return format!("{name} (Build {maj}.{min}.{build})");
        }
    }
    "Windows x64".into()
}

pub fn allows_client_animations() -> bool {
    #[cfg(windows)]
    {
        use windows_sys::Win32::UI::WindowsAndMessaging::{
            SystemParametersInfoW, SPI_GETCLIENTAREAANIMATION,
        };
        let mut enabled: i32 = 1;
        let ok = unsafe {
            SystemParametersInfoW(
                SPI_GETCLIENTAREAANIMATION,
                0,
                (&mut enabled as *mut i32).cast(),
                0,
            )
        };
        return ok == 0 || enabled != 0;
    }
    #[cfg(not(windows))]
    {
        true
    }
}

pub fn apply_window_backdrop(hwnd_val: usize, dark_mode: bool, enable_mica: bool) {
    #[cfg(windows)]
    {
        use windows_sys::Win32::Graphics::Dwm::DwmSetWindowAttribute;
        if hwnd_val == 0 {
            return;
        }
        let hwnd = hwnd_val as windows_sys::Win32::Foundation::HWND;
        const DWMWA_USE_IMMERSIVE_DARK_MODE: u32 = 20;
        const DWMWA_SYSTEMBACKDROP_TYPE: u32 = 38;
        const DWMSBT_NONE: u32 = 1;
        const DWMSBT_MAINWINDOW: u32 = 2;

        let dark: i32 = if dark_mode { 1 } else { 0 };
        unsafe {
            let _ = DwmSetWindowAttribute(
                hwnd,
                DWMWA_USE_IMMERSIVE_DARK_MODE,
                (&dark as *const i32).cast(),
                std::mem::size_of::<i32>() as u32,
            );
            if is_windows_11_or_greater() {
                let backdrop: u32 = if enable_mica {
                    DWMSBT_MAINWINDOW
                } else {
                    DWMSBT_NONE
                };
                let _ = DwmSetWindowAttribute(
                    hwnd,
                    DWMWA_SYSTEMBACKDROP_TYPE,
                    (&backdrop as *const u32).cast(),
                    std::mem::size_of::<u32>() as u32,
                );
            }
        }
    }
    #[cfg(not(windows))]
    {
        let _ = (hwnd_val, dark_mode, enable_mica);
    }
}

pub fn is_system_dark_theme() -> bool {
    #[cfg(windows)]
    {
        use windows_sys::Win32::Foundation::ERROR_SUCCESS;
        use windows_sys::Win32::System::Registry::{
            RegGetValueW, HKEY_CURRENT_USER, RRF_RT_REG_DWORD,
        };
        let mut val: u32 = 1;
        let mut sz: u32 = std::mem::size_of::<u32>() as u32;
        let sub = to_wide("Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize");
        let name = to_wide("AppsUseLightTheme");
        let rc = unsafe {
            RegGetValueW(
                HKEY_CURRENT_USER,
                sub.as_ptr(),
                name.as_ptr(),
                RRF_RT_REG_DWORD,
                std::ptr::null_mut(),
                (&mut val as *mut u32).cast(),
                &mut sz,
            )
        };
        if rc == ERROR_SUCCESS {
            return val == 0;
        }
    }
    true
}

pub fn system_accent_color_hex() -> String {
    #[cfg(windows)]
    {
        use windows_sys::Win32::Graphics::Dwm::DwmGetColorizationColor;
        let mut color: u32 = 0;
        let mut opaque: i32 = 0;
        if unsafe { DwmGetColorizationColor(&mut color, &mut opaque) } >= 0 {
            let r = (color >> 16) & 0xFF;
            let g = (color >> 8) & 0xFF;
            let b = color & 0xFF;
            return format!("#{r:02X}{g:02X}{b:02X}");
        }
    }
    "#7C5CFC".into()
}

pub fn open_with_default_app(path: &Path) -> bool {
    #[cfg(windows)]
    {
        use windows_sys::Win32::UI::Shell::ShellExecuteW;
        use windows_sys::Win32::UI::WindowsAndMessaging::SW_SHOWNORMAL;
        let verb = to_wide("open");
        let file = path_to_wide(path);
        let r = unsafe {
            ShellExecuteW(
                std::ptr::null_mut(),
                verb.as_ptr(),
                file.as_ptr(),
                std::ptr::null(),
                std::ptr::null(),
                SW_SHOWNORMAL,
            )
        } as isize;
        return r > 32;
    }
    #[cfg(not(windows))]
    {
        let _ = path;
        false
    }
}

pub fn reveal_in_explorer(path: &Path) -> bool {
    #[cfg(windows)]
    {
        use windows_sys::Win32::UI::Shell::ShellExecuteW;
        use windows_sys::Win32::UI::WindowsAndMessaging::SW_SHOWNORMAL;
        let verb = to_wide("open");
        let exe = to_wide("explorer.exe");
        let arg = to_wide(&format!("/select,\"{}\"", path.display()));
        let r = unsafe {
            ShellExecuteW(
                std::ptr::null_mut(),
                verb.as_ptr(),
                exe.as_ptr(),
                arg.as_ptr(),
                std::ptr::null(),
                SW_SHOWNORMAL,
            )
        } as isize;
        return r > 32;
    }
    #[cfg(not(windows))]
    {
        let _ = path;
        false
    }
}

#[cfg(windows)]
fn write_reg_string(sub_key: &str, name: &str, value: &str) -> bool {
    use windows_sys::Win32::Foundation::ERROR_SUCCESS;
    use windows_sys::Win32::System::Registry::{
        RegCloseKey, RegCreateKeyExW, RegSetValueExW, HKEY, HKEY_CURRENT_USER, KEY_WRITE, REG_SZ,
    };
    let mut hkey: HKEY = std::ptr::null_mut();
    let sub_w = to_wide(sub_key);
    let rc = unsafe {
        RegCreateKeyExW(
            HKEY_CURRENT_USER,
            sub_w.as_ptr(),
            0,
            std::ptr::null(),
            0,
            KEY_WRITE,
            std::ptr::null(),
            &mut hkey,
            std::ptr::null_mut(),
        )
    };
    if rc != ERROR_SUCCESS {
        return false;
    }
    let name_w = if name.is_empty() { None } else { Some(to_wide(name)) };
    let val_w = to_wide(value);
    let rc2 = unsafe {
        RegSetValueExW(
            hkey,
            name_w.as_ref().map_or(std::ptr::null(), |v| v.as_ptr()),
            0,
            REG_SZ,
            val_w.as_ptr().cast(),
            (val_w.len() * std::mem::size_of::<u16>()) as u32,
        )
    };
    unsafe { RegCloseKey(hkey) };
    rc2 == ERROR_SUCCESS
}

#[cfg(windows)]
fn delete_reg_tree(sub_key: &str) {
    use windows_sys::Win32::System::Registry::{RegDeleteTreeW, HKEY_CURRENT_USER};
    let sub_w = to_wide(sub_key);
    unsafe {
        let _ = RegDeleteTreeW(HKEY_CURRENT_USER, sub_w.as_ptr());
    }
}

#[cfg(windows)]
fn add_shell_verb(parent_key: &str, verb_key: &str, label: &str, icon_exe: &str, command: &str) {
    let base = format!("{parent_key}\\shell\\{verb_key}");
    write_reg_string(&base, "MUIVerb", label);
    write_reg_string(&base, "Icon", &format!("\"{icon_exe}\",0"));
    write_reg_string(&format!("{base}\\command"), "", command);
}

#[cfg(windows)]
fn notify_assoc_changed() {
    use windows_sys::Win32::UI::Shell::{SHChangeNotify, SHCNE_ASSOCCHANGED, SHCNF_IDLIST};
    unsafe {
        SHChangeNotify(SHCNE_ASSOCCHANGED as i32, SHCNF_IDLIST, std::ptr::null(), std::ptr::null());
    }
}

pub fn apply_explorer_context_menu(toggles: &ExplorerMenuToggles, gui_exe_path: &Path) -> EngineError {
    #[cfg(windows)]
    {
        remove_explorer_context_menu();
        if !toggles.enabled {
            return EngineError::success();
        }
        let exe = gui_exe_path.to_string_lossy();
        let roots = [
            "Software\\Classes\\*\\shell\\CatoRAR",
            "Software\\Classes\\Directory\\shell\\CatoRAR",
        ];
        for root in roots {
            write_reg_string(root, "MUIVerb", "CatoRAR");
            write_reg_string(root, "Icon", &format!("\"{exe}\",0"));
            write_reg_string(root, "SubCommands", "");

            if toggles.open_with_catorar {
                add_shell_verb(root, "01_Open", "Open with CatoRAR", &exe, &format!("\"{exe}\" \"%1\""));
            }
            if toggles.add_to_archive {
                add_shell_verb(root, "02_AddArchive", "Add to archive...", &exe, &format!("\"{exe}\" --add \"%1\""));
            }
            if toggles.add_to_zip {
                add_shell_verb(root, "03_AddZip", "Add to ZIP", &exe, &format!("\"{exe}\" --quick-zip \"%1\""));
            }
            if toggles.add_to_7z {
                add_shell_verb(root, "04_Add7z", "Add to 7Z", &exe, &format!("\"{exe}\" --quick-7z \"%1\""));
            }
            if toggles.extract_files {
                add_shell_verb(root, "05_ExtractFiles", "Extract files...", &exe, &format!("\"{exe}\" --extract \"%1\""));
            }
            if toggles.extract_here {
                add_shell_verb(root, "06_ExtractHere", "Extract here", &exe, &format!("\"{exe}\" --extract-here \"%1\""));
            }
            if toggles.extract_to_folder {
                add_shell_verb(root, "07_ExtractFolder", "Extract to folder", &exe, &format!("\"{exe}\" --extract-folder \"%1\""));
            }
            if toggles.test_archive {
                add_shell_verb(root, "08_Test", "Test archive", &exe, &format!("\"{exe}\" --test \"%1\""));
            }
            if toggles.calculate_checksum {
                add_shell_verb(root, "09_Checksum", "Calculate checksum (CRC32 / SHA-256)", &exe, &format!("\"{exe}\" --hash \"%1\""));
            }
        }
        notify_assoc_changed();
    }
    #[cfg(not(windows))]
    {
        let _ = (toggles, gui_exe_path);
    }
    EngineError::success()
}

pub fn remove_explorer_context_menu() -> EngineError {
    #[cfg(windows)]
    {
        delete_reg_tree("Software\\Classes\\*\\shell\\CatoRAR");
        delete_reg_tree("Software\\Classes\\Directory\\shell\\CatoRAR");
        notify_assoc_changed();
    }
    EngineError::success()
}

pub fn register_user_file_associations(extensions: &[String], gui_exe_path: &Path) -> EngineError {
    #[cfg(windows)]
    {
        let exe = gui_exe_path.to_string_lossy();
        let prog_id = "CatoRAR.Archive";
        write_reg_string(&format!("Software\\Classes\\{prog_id}"), "", "CatoRAR Archive");
        write_reg_string(&format!("Software\\Classes\\{prog_id}\\DefaultIcon"), "", &format!("\"{exe}\",0"));
        write_reg_string(&format!("Software\\Classes\\{prog_id}\\shell\\open\\command"), "", &format!("\"{exe}\" \"%1\""));

        for ext_raw in extensions {
            if ext_raw.is_empty() {
                continue;
            }
            let ext = if ext_raw.starts_with('.') {
                ext_raw.clone()
            } else {
                format!(".{ext_raw}")
            };
            write_reg_string(&format!("Software\\Classes\\{ext}\\OpenWithProgids"), prog_id, "");
        }

        write_reg_string("Software\\CatHaxor\\CatoRAR\\Capabilities", "ApplicationName", "CatoRAR");
        write_reg_string("Software\\CatHaxor\\CatoRAR\\Capabilities", "ApplicationDescription", "CatoRAR — Advanced Windows Archive Manager");
        for ext_raw in extensions {
            if ext_raw.is_empty() {
                continue;
            }
            let ext = if ext_raw.starts_with('.') {
                ext_raw.clone()
            } else {
                format!(".{ext_raw}")
            };
            write_reg_string("Software\\CatHaxor\\CatoRAR\\Capabilities\\FileAssociations", &ext, prog_id);
        }
        write_reg_string("Software\\RegisteredApplications", "CatoRAR", "Software\\CatHaxor\\CatoRAR\\Capabilities");
        notify_assoc_changed();
    }
    #[cfg(not(windows))]
    {
        let _ = (extensions, gui_exe_path);
    }
    EngineError::success()
}

pub fn unregister_user_file_associations() -> EngineError {
    #[cfg(windows)]
    {
        use windows_sys::Win32::Foundation::ERROR_SUCCESS;
        use windows_sys::Win32::System::Registry::{
            RegCloseKey, RegDeleteValueW, RegOpenKeyExW, HKEY, HKEY_CURRENT_USER, KEY_WRITE,
        };
        delete_reg_tree("Software\\Classes\\CatoRAR.Archive");
        delete_reg_tree("Software\\CatHaxor\\CatoRAR\\Capabilities");
        let mut hkey: HKEY = std::ptr::null_mut();
        let sub = to_wide("Software\\RegisteredApplications");
        if unsafe { RegOpenKeyExW(HKEY_CURRENT_USER, sub.as_ptr(), 0, KEY_WRITE, &mut hkey) } == ERROR_SUCCESS {
            let name = to_wide("CatoRAR");
            unsafe {
                let _ = RegDeleteValueW(hkey, name.as_ptr());
                RegCloseKey(hkey);
            }
        }
        notify_assoc_changed();
    }
    EngineError::success()
}

pub fn set_power_execution_active(active: bool) {
    #[cfg(windows)]
    {
        use windows_sys::Win32::System::Power::{
            SetThreadExecutionState, ES_CONTINUOUS, ES_SYSTEM_REQUIRED,
        };
        let flags = if active {
            ES_CONTINUOUS | ES_SYSTEM_REQUIRED
        } else {
            ES_CONTINUOUS
        };
        unsafe {
            SetThreadExecutionState(flags);
        }
    }
    #[cfg(not(windows))]
    {
        let _ = active;
    }
}
