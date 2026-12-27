//! Pure Rust Windows Explorer COM Shell Extension (`CatoRARShellExt.dll`).
//! Implements `IShellExtInit`, `IContextMenu`, and `IClassFactory` natively in Rust
//! with zero C++ dependencies. Supports multi-file & multi-folder selections.

#![cfg(windows)]
#![allow(non_snake_case, non_camel_case_types)]

use std::ffi::c_void;
use std::path::PathBuf;
use std::ptr;
use std::sync::atomic::{AtomicI32, AtomicPtr, AtomicU32, Ordering};
use windows_sys::core::{GUID, HRESULT};
use windows_sys::Win32::Foundation::{
    BOOL, CLASS_E_CLASSNOTAVAILABLE, CLASS_E_NOAGGREGATION, E_FAIL, E_INVALIDARG, E_NOINTERFACE,
    E_NOTIMPL, E_OUTOFMEMORY, E_POINTER, HINSTANCE, S_FALSE, S_OK,
};
use windows_sys::Win32::System::Com::{DVASPECT_CONTENT, FORMATETC, STGMEDIUM, TYMED_HGLOBAL};
use windows_sys::Win32::System::LibraryLoader::{DisableThreadLibraryCalls, GetModuleFileNameW};
use windows_sys::Win32::System::Memory::{GlobalLock, GlobalUnlock};
use windows_sys::Win32::System::Ole::ReleaseStgMedium;
use windows_sys::Win32::System::SystemServices::DLL_PROCESS_ATTACH;
use windows_sys::Win32::UI::Shell::{
    DragQueryFileW, ShellExecuteW, CMF_DEFAULTONLY, CMINVOKECOMMANDINFO, GCS_HELPTEXTW, HDROP,
};
use windows_sys::Win32::UI::WindowsAndMessaging::{
    CreatePopupMenu, InsertMenuItemW, InsertMenuW, HMENU, MENUITEMINFOW, MF_BYPOSITION,
    MF_SEPARATOR, MF_STRING, MIIM_ID, MIIM_STRING, MIIM_SUBMENU, SW_SHOWNORMAL,
};

// Unique CLSID for CatoRAR Shell Extension: {C7A09A21-7C5C-4F10-9B2A-CA70AA202601}
const CLSID_CATORAR_SHELL_EXT: GUID = GUID {
    data1: 0xC7A09A21,
    data2: 0x7C5C,
    data3: 0x4F10,
    data4: [0x9B, 0x2A, 0xCA, 0x70, 0xAA, 0x20, 0x26, 0x01],
};
const IID_IUNKNOWN: GUID = GUID {
    data1: 0x00000000,
    data2: 0x0000,
    data3: 0x0000,
    data4: [0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46],
};
const IID_ICLASSFACTORY: GUID = GUID {
    data1: 0x00000001,
    data2: 0x0000,
    data3: 0x0000,
    data4: [0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46],
};
const IID_ISHELLEXTINIT: GUID = GUID {
    data1: 0x000214E8,
    data2: 0x0000,
    data3: 0x0000,
    data4: [0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46],
};
const IID_ICONTEXTMENU: GUID = GUID {
    data1: 0x000214E4,
    data2: 0x0000,
    data3: 0x0000,
    data4: [0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46],
};

const CF_HDROP_FMT: u16 = 15;

const CMD_OPEN: u32 = 0;
const CMD_ADD_ARCHIVE: u32 = 1;
const CMD_ADD_ZIP: u32 = 2;
const CMD_ADD_7Z: u32 = 3;
const CMD_EXTRACT_FILES: u32 = 4;
const CMD_EXTRACT_HERE: u32 = 5;
const CMD_EXTRACT_FOLDER: u32 = 6;
const CMD_TEST: u32 = 7;
const CMD_CHECKSUM: u32 = 8;
const CMD_COUNT: u32 = 9;

static G_DLL_REFS: AtomicI32 = AtomicI32::new(0);
static G_HINST: AtomicPtr<c_void> = AtomicPtr::new(ptr::null_mut());

fn guid_eq(a: &GUID, b: &GUID) -> bool {
    a.data1 == b.data1 && a.data2 == b.data2 && a.data3 == b.data3 && a.data4 == b.data4
}

fn to_wide(s: &str) -> Vec<u16> {
    let mut v: Vec<u16> = s.encode_utf16().collect();
    v.push(0);
    v
}

fn locate_catorar_exe() -> Vec<u16> {
    let hinst = G_HINST.load(Ordering::Acquire) as HINSTANCE;
    let mut buf = vec![0u16; 1024];
    let n = unsafe { GetModuleFileNameW(hinst, buf.as_mut_ptr(), buf.len() as u32) } as usize;
    if n > 0 && n < buf.len() {
        let dll_path = String::from_utf16_lossy(&buf[..n]);
        if let Some(dir) = PathBuf::from(dll_path).parent() {
            let exe = dir.join("CatoRAR.exe");
            if exe.exists() {
                return to_wide(&exe.to_string_lossy());
            }
        }
    }
    to_wide("CatoRAR.exe")
}

// Minimal COM IDataObject vtable (only slot 3: GetData)
#[repr(C)]
struct IDataObjectVtbl {
    query_interface: unsafe extern "system" fn(*mut c_void, *const GUID, *mut *mut c_void) -> HRESULT,
    add_ref: unsafe extern "system" fn(*mut c_void) -> u32,
    release: unsafe extern "system" fn(*mut c_void) -> u32,
    get_data: unsafe extern "system" fn(*mut c_void, *const FORMATETC, *mut STGMEDIUM) -> HRESULT,
}

#[repr(C)]
struct IDataObjectRaw {
    vtbl: *const IDataObjectVtbl,
}

// ============================================================================
// CatoRARContextMenu (implements IShellExtInit + IContextMenu)
// ============================================================================

#[repr(C)]
struct IShellExtInitVtbl {
    query_interface: unsafe extern "system" fn(*mut c_void, *const GUID, *mut *mut c_void) -> HRESULT,
    add_ref: unsafe extern "system" fn(*mut c_void) -> u32,
    release: unsafe extern "system" fn(*mut c_void) -> u32,
    initialize: unsafe extern "system" fn(*mut c_void, *const c_void, *mut c_void, *mut c_void) -> HRESULT,
}

#[repr(C)]
struct IContextMenuVtbl {
    query_interface: unsafe extern "system" fn(*mut c_void, *const GUID, *mut *mut c_void) -> HRESULT,
    add_ref: unsafe extern "system" fn(*mut c_void) -> u32,
    release: unsafe extern "system" fn(*mut c_void) -> u32,
    query_context_menu: unsafe extern "system" fn(*mut c_void, HMENU, u32, u32, u32, u32) -> HRESULT,
    invoke_command: unsafe extern "system" fn(*mut c_void, *const CMINVOKECOMMANDINFO) -> HRESULT,
    get_command_string: unsafe extern "system" fn(*mut c_void, usize, u32, *mut u32, *mut u8, u32) -> HRESULT,
}

#[repr(C)]
struct CatoRARContextMenu {
    vtbl_init: *const IShellExtInitVtbl,
    vtbl_menu: *const IContextMenuVtbl,
    refs: AtomicU32,
    selected_files: Vec<String>,
}

static SHELL_EXT_INIT_VTBL: IShellExtInitVtbl = IShellExtInitVtbl {
    query_interface: ctx_init_qi,
    add_ref: ctx_init_addref,
    release: ctx_init_release,
    initialize: ctx_initialize,
};

static CONTEXT_MENU_VTBL: IContextMenuVtbl = IContextMenuVtbl {
    query_interface: ctx_menu_qi,
    add_ref: ctx_menu_addref,
    release: ctx_menu_release,
    query_context_menu: ctx_query_context_menu,
    invoke_command: ctx_invoke_command,
    get_command_string: ctx_get_command_string,
};

impl CatoRARContextMenu {
    fn new_raw() -> *mut Self {
        G_DLL_REFS.fetch_add(1, Ordering::AcqRel);
        Box::into_raw(Box::new(Self {
            vtbl_init: &SHELL_EXT_INIT_VTBL,
            vtbl_menu: &CONTEXT_MENU_VTBL,
            refs: AtomicU32::new(1),
            selected_files: Vec::new(),
        }))
    }

    unsafe fn from_menu_ptr(p: *mut c_void) -> *mut Self {
        let offset = std::mem::size_of::<*const IShellExtInitVtbl>();
        (p as *mut u8).sub(offset) as *mut Self
    }

    unsafe fn qi_impl(&mut self, riid: *const GUID, ppv: *mut *mut c_void) -> HRESULT {
        if ppv.is_null() {
            return E_POINTER;
        }
        if riid.is_null() {
            *ppv = ptr::null_mut();
            return E_NOINTERFACE;
        }
        let id = &*riid;
        if guid_eq(id, &IID_IUNKNOWN) || guid_eq(id, &IID_ISHELLEXTINIT) {
            *ppv = (&mut self.vtbl_init as *mut *const IShellExtInitVtbl).cast();
        } else if guid_eq(id, &IID_ICONTEXTMENU) {
            *ppv = (&mut self.vtbl_menu as *mut *const IContextMenuVtbl).cast();
        } else {
            *ppv = ptr::null_mut();
            return E_NOINTERFACE;
        }
        self.refs.fetch_add(1, Ordering::Relaxed);
        S_OK
    }

    unsafe fn release_impl(this: *mut Self) -> u32 {
        let prev = (*this).refs.fetch_sub(1, Ordering::AcqRel);
        let rem = prev - 1;
        if rem == 0 {
            drop(Box::from_raw(this));
            G_DLL_REFS.fetch_sub(1, Ordering::AcqRel);
        }
        rem
    }
}

unsafe extern "system" fn ctx_init_qi(this: *mut c_void, riid: *const GUID, ppv: *mut *mut c_void) -> HRESULT {
    (*(this as *mut CatoRARContextMenu)).qi_impl(riid, ppv)
}
unsafe extern "system" fn ctx_init_addref(this: *mut c_void) -> u32 {
    (*(this as *mut CatoRARContextMenu)).refs.fetch_add(1, Ordering::Relaxed) + 1
}
unsafe extern "system" fn ctx_init_release(this: *mut c_void) -> u32 {
    CatoRARContextMenu::release_impl(this as *mut CatoRARContextMenu)
}

unsafe extern "system" fn ctx_menu_qi(this: *mut c_void, riid: *const GUID, ppv: *mut *mut c_void) -> HRESULT {
    (*CatoRARContextMenu::from_menu_ptr(this)).qi_impl(riid, ppv)
}
unsafe extern "system" fn ctx_menu_addref(this: *mut c_void) -> u32 {
    (*CatoRARContextMenu::from_menu_ptr(this)).refs.fetch_add(1, Ordering::Relaxed) + 1
}
unsafe extern "system" fn ctx_menu_release(this: *mut c_void) -> u32 {
    CatoRARContextMenu::release_impl(CatoRARContextMenu::from_menu_ptr(this))
}

unsafe extern "system" fn ctx_initialize(
    this: *mut c_void,
    _pidl: *const c_void,
    data_obj: *mut c_void,
    _hkey: *mut c_void,
) -> HRESULT {
    let me = &mut *(this as *mut CatoRARContextMenu);
    me.selected_files.clear();
    if data_obj.is_null() {
        return E_INVALIDARG;
    }

    let fe = FORMATETC {
        cfFormat: CF_HDROP_FMT,
        ptd: ptr::null_mut(),
        dwAspect: DVASPECT_CONTENT,
        lindex: -1,
        tymed: TYMED_HGLOBAL as u32,
    };
    let mut stm: STGMEDIUM = std::mem::zeroed();
    let dobj = data_obj as *mut IDataObjectRaw;
    let hr = ((*(*dobj).vtbl).get_data)(data_obj, &fe, &mut stm);
    if hr < 0 {
        return E_FAIL;
    }

    let hglobal = stm.u.hGlobal;
    let hdrop = GlobalLock(hglobal) as HDROP;
    if !hdrop.is_null() {
        let count = DragQueryFileW(hdrop, 0xFFFF_FFFF, ptr::null_mut(), 0);
        for i in 0..count {
            let len = DragQueryFileW(hdrop, i, ptr::null_mut(), 0) as usize;
            if len > 0 {
                let mut buf = vec![0u16; len + 1];
                DragQueryFileW(hdrop, i, buf.as_mut_ptr(), (len + 1) as u32);
                me.selected_files.push(String::from_utf16_lossy(&buf[..len]));
            }
        }
        GlobalUnlock(hglobal);
    }
    ReleaseStgMedium(&mut stm);
    if me.selected_files.is_empty() { E_FAIL } else { S_OK }
}

unsafe extern "system" fn ctx_query_context_menu(
    _this: *mut c_void,
    hmenu: HMENU,
    index_menu: u32,
    id_cmd_first: u32,
    _id_cmd_last: u32,
    u_flags: u32,
) -> HRESULT {
    if (u_flags & CMF_DEFAULTONLY) != 0 {
        return 0;
    }
    let sub = CreatePopupMenu();
    if sub.is_null() {
        return E_OUTOFMEMORY;
    }

    let items: &[(u32, Option<(u32, &str)>)] = &[
        (0, Some((CMD_OPEN, "Open with CatoRAR"))),
        (1, Some((CMD_ADD_ARCHIVE, "Add to archive..."))),
        (2, Some((CMD_ADD_ZIP, "Add to ZIP"))),
        (3, Some((CMD_ADD_7Z, "Add to 7Z"))),
        (4, None),
        (5, Some((CMD_EXTRACT_FILES, "Extract files..."))),
        (6, Some((CMD_EXTRACT_HERE, "Extract here"))),
        (7, Some((CMD_EXTRACT_FOLDER, "Extract to folder"))),
        (8, None),
        (9, Some((CMD_TEST, "Test archive"))),
        (10, Some((CMD_CHECKSUM, "Calculate checksum (CRC32 / SHA-256)"))),
    ];

    for (pos, entry) in items {
        match entry {
            Some((cmd, label)) => {
                let w = to_wide(label);
                InsertMenuW(sub, *pos, MF_BYPOSITION | MF_STRING, (id_cmd_first + *cmd) as usize, w.as_ptr());
            }
            None => {
                InsertMenuW(sub, *pos, MF_BYPOSITION | MF_SEPARATOR, 0, ptr::null());
            }
        }
    }

    let mut title = to_wide("CatoRAR");
    let mii = MENUITEMINFOW {
        cbSize: std::mem::size_of::<MENUITEMINFOW>() as u32,
        fMask: MIIM_SUBMENU | MIIM_STRING | MIIM_ID,
        fType: 0,
        fState: 0,
        wID: id_cmd_first + CMD_COUNT,
        hSubMenu: sub,
        hbmpChecked: ptr::null_mut(),
        hbmpUnchecked: ptr::null_mut(),
        dwItemData: 0,
        dwTypeData: title.as_mut_ptr(),
        cch: 0,
        hbmpItem: ptr::null_mut(),
    };
    InsertMenuItemW(hmenu, index_menu, 1, &mii);

    // MAKE_HRESULT(SEVERITY_SUCCESS, 0, CMD_COUNT + 1)
    (CMD_COUNT + 1) as HRESULT
}

unsafe extern "system" fn ctx_invoke_command(this: *mut c_void, pici: *const CMINVOKECOMMANDINFO) -> HRESULT {
    if pici.is_null() {
        return E_INVALIDARG;
    }
    let verb_val = (*pici).lpVerb as usize;
    if (verb_val >> 16) != 0 {
        return E_INVALIDARG;
    }
    let id = (verb_val & 0xFFFF) as u32;
    let me = &*CatoRARContextMenu::from_menu_ptr(this);
    if id >= CMD_COUNT || me.selected_files.is_empty() {
        return E_INVALIDARG;
    }

    let prefix = match id {
        CMD_OPEN => "",
        CMD_ADD_ARCHIVE => "--add ",
        CMD_ADD_ZIP => "--quick-zip ",
        CMD_ADD_7Z => "--quick-7z ",
        CMD_EXTRACT_FILES => "--extract ",
        CMD_EXTRACT_HERE => "--extract-here ",
        CMD_EXTRACT_FOLDER => "--extract-folder ",
        CMD_TEST => "--test ",
        CMD_CHECKSUM => "--hash ",
        _ => return E_INVALIDARG,
    };

    let mut args = String::from(prefix);
    for f in &me.selected_files {
        args.push('"');
        args.push_str(f);
        args.push_str("\" ");
    }

    let verb = to_wide("open");
    let exe = locate_catorar_exe();
    let args_w = to_wide(&args);
    ShellExecuteW((*pici).hwnd, verb.as_ptr(), exe.as_ptr(), args_w.as_ptr(), ptr::null(), SW_SHOWNORMAL);
    S_OK
}

unsafe extern "system" fn ctx_get_command_string(
    _this: *mut c_void,
    id_cmd: usize,
    u_flags: u32,
    _reserved: *mut u32,
    psz_name: *mut u8,
    cch_max: u32,
) -> HRESULT {
    if id_cmd >= CMD_COUNT as usize || psz_name.is_null() || cch_max == 0 {
        return E_INVALIDARG;
    }
    if u_flags == GCS_HELPTEXTW {
        let help = to_wide("CatoRAR Archive Manager action");
        let dst = psz_name as *mut u16;
        let n = help.len().min(cch_max as usize);
        ptr::copy_nonoverlapping(help.as_ptr(), dst, n);
        if n > 0 {
            *dst.add(n - 1) = 0;
        }
        return S_OK;
    }
    E_NOTIMPL
}

// ============================================================================
// ClassFactory (implements IClassFactory)
// ============================================================================

#[repr(C)]
struct IClassFactoryVtbl {
    query_interface: unsafe extern "system" fn(*mut c_void, *const GUID, *mut *mut c_void) -> HRESULT,
    add_ref: unsafe extern "system" fn(*mut c_void) -> u32,
    release: unsafe extern "system" fn(*mut c_void) -> u32,
    create_instance: unsafe extern "system" fn(*mut c_void, *mut c_void, *const GUID, *mut *mut c_void) -> HRESULT,
    lock_server: unsafe extern "system" fn(*mut c_void, BOOL) -> HRESULT,
}

#[repr(C)]
struct ClassFactory {
    vtbl: *const IClassFactoryVtbl,
    refs: AtomicU32,
}

static CLASS_FACTORY_VTBL: IClassFactoryVtbl = IClassFactoryVtbl {
    query_interface: cf_qi,
    add_ref: cf_addref,
    release: cf_release,
    create_instance: cf_create_instance,
    lock_server: cf_lock_server,
};

impl ClassFactory {
    fn new_raw() -> *mut Self {
        G_DLL_REFS.fetch_add(1, Ordering::AcqRel);
        Box::into_raw(Box::new(Self {
            vtbl: &CLASS_FACTORY_VTBL,
            refs: AtomicU32::new(1),
        }))
    }
}

unsafe extern "system" fn cf_qi(this: *mut c_void, riid: *const GUID, ppv: *mut *mut c_void) -> HRESULT {
    if ppv.is_null() {
        return E_POINTER;
    }
    if !riid.is_null() && (guid_eq(&*riid, &IID_IUNKNOWN) || guid_eq(&*riid, &IID_ICLASSFACTORY)) {
        *ppv = this;
        cf_addref(this);
        return S_OK;
    }
    *ppv = ptr::null_mut();
    E_NOINTERFACE
}

unsafe extern "system" fn cf_addref(this: *mut c_void) -> u32 {
    (*(this as *mut ClassFactory)).refs.fetch_add(1, Ordering::Relaxed) + 1
}

unsafe extern "system" fn cf_release(this: *mut c_void) -> u32 {
    let me = this as *mut ClassFactory;
    let rem = (*me).refs.fetch_sub(1, Ordering::AcqRel) - 1;
    if rem == 0 {
        drop(Box::from_raw(me));
        G_DLL_REFS.fetch_sub(1, Ordering::AcqRel);
    }
    rem
}

unsafe extern "system" fn cf_create_instance(
    _this: *mut c_void,
    outer: *mut c_void,
    riid: *const GUID,
    ppv: *mut *mut c_void,
) -> HRESULT {
    if !outer.is_null() {
        return CLASS_E_NOAGGREGATION;
    }
    let obj = CatoRARContextMenu::new_raw();
    let hr = (*obj).qi_impl(riid, ppv);
    CatoRARContextMenu::release_impl(obj);
    hr
}

unsafe extern "system" fn cf_lock_server(_this: *mut c_void, flock: BOOL) -> HRESULT {
    if flock != 0 {
        G_DLL_REFS.fetch_add(1, Ordering::AcqRel);
    } else {
        G_DLL_REFS.fetch_sub(1, Ordering::AcqRel);
    }
    S_OK
}

// ============================================================================
// Standard Win32 COM DLL Entry Points
// ============================================================================

#[no_mangle]
pub extern "system" fn DllMain(hinst: HINSTANCE, reason: u32, _reserved: *mut c_void) -> BOOL {
    if reason == DLL_PROCESS_ATTACH {
        G_HINST.store(hinst as *mut c_void, Ordering::Release);
        unsafe { DisableThreadLibraryCalls(hinst) };
    }
    1
}

#[no_mangle]
pub extern "system" fn DllCanUnloadNow() -> HRESULT {
    if G_DLL_REFS.load(Ordering::Acquire) == 0 { S_OK } else { S_FALSE }
}

#[no_mangle]
pub unsafe extern "system" fn DllGetClassObject(
    rclsid: *const GUID,
    riid: *const GUID,
    ppv: *mut *mut c_void,
) -> HRESULT {
    if rclsid.is_null() || !guid_eq(&*rclsid, &CLSID_CATORAR_SHELL_EXT) {
        return CLASS_E_CLASSNOTAVAILABLE;
    }
    let factory = ClassFactory::new_raw();
    let hr = cf_qi(factory.cast(), riid, ppv);
    cf_release(factory.cast());
    hr
}
