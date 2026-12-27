//! Pure Rust Windows COM FFI binding for dynamically loading LGPL-2.1 `7z.dll`.
//! Provides 7Z (AES-256 + encrypted headers, solid, multi-volume `.7z.001`),
//! RAR/RAR5 reading/extraction/testing (creation strictly disabled), ZIPX, WIM,
//! ISO, UDF, CAB, ARJ, LZH, CPIO, RPM, DEB, XAR, DMG, VHD, VHDX, and PE SFX inspection.

use crate::backends::{
    collect_input_items, entry_basename, matches_selection, normalize_archive_path,
    resolve_overwrite_target, set_file_mtime_unix, ArchiveBackend, InputItem, TargetResolution,
};
use crate::capabilities::format_display_name;
use crate::security::ExtractionGuard;
use crate::types::{
    ArchiveEntry, ArchiveFormat, ArchiveInfo, CompressionLevel, CompressionMethod, CreateOptions,
    EncryptionMethod, EngineError, EngineResult, ExtractOptions, OperationControl,
    OverwriteCallback, OverwriteDecision, OverwritePolicy, PasswordCallback, ProgressCallback,
    ProgressSnapshot, TestReport,
};
use std::collections::HashMap;
use std::ffi::c_void;
use std::fs::{self, File};
use std::io::{BufWriter, Read, Seek, SeekFrom, Write};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicU32, Ordering};
use std::time::Instant;

#[cfg(windows)]
mod win_com {
    use super::*;
    use std::os::windows::ffi::{OsStrExt, OsStringExt};
    use windows_sys::core::GUID;
    use windows_sys::Win32::Foundation::{
        SysAllocStringLen, E_ABORT, E_FAIL, E_INVALIDARG, E_NOINTERFACE, FILETIME, HMODULE, S_FALSE,
        S_OK,
    };
    use windows_sys::Win32::System::Com::StructuredStorage::PropVariantClear;
    use windows_sys::Win32::System::LibraryLoader::{
        GetProcAddress, LoadLibraryExW, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR,
        LOAD_LIBRARY_SEARCH_SYSTEM32,
    };
    use windows_sys::Win32::System::Variant::{
        VT_BOOL, VT_BSTR, VT_EMPTY, VT_FILETIME, VT_UI4, VT_UI8,
    };

    pub type HResult = i32;

    // Raw 24-byte x64 PROPVARIANT layout (matches Windows SDK x64 PROPVARIANT)
    #[repr(C)]
    #[derive(Clone, Copy)]
    pub struct RawPropVariant {
        pub vt: u16,
        pub w_reserved1: u16,
        pub w_reserved2: u16,
        pub w_reserved3: u16,
        pub data1: u64,
        pub data2: u64,
    }

    impl Default for RawPropVariant {
        fn default() -> Self {
            Self {
                vt: VT_EMPTY,
                w_reserved1: 0,
                w_reserved2: 0,
                w_reserved3: 0,
                data1: 0,
                data2: 0,
            }
        }
    }

    pub struct PropVarGuard(pub RawPropVariant);
    impl PropVarGuard {
        pub fn new() -> Self {
            Self(RawPropVariant::default())
        }
        pub fn as_bool(&self) -> bool {
            self.0.vt == VT_BOOL && (self.0.data1 as i16) != 0
        }
        pub fn as_u64(&self) -> Option<u64> {
            match self.0.vt {
                VT_UI4 => Some(self.0.data1 as u32 as u64),
                VT_UI8 => Some(self.0.data1),
                2 => Some(self.0.data1 as i16 as u64),  // VT_I2
                3 => Some(self.0.data1 as i32 as u64),  // VT_I4
                18 => Some(self.0.data1 as u16 as u64), // VT_UI2
                20 => Some(self.0.data1),               // VT_I8
                _ => None,
            }
        }
        pub fn as_string(&self) -> Option<String> {
            if self.0.vt == VT_BSTR && self.0.data1 != 0 {
                let ptr = self.0.data1 as *const u16;
                unsafe {
                    let mut len = 0usize;
                    while *ptr.add(len) != 0 {
                        len += 1;
                    }
                    let slice = std::slice::from_raw_parts(ptr, len);
                    Some(String::from_utf16_lossy(slice))
                }
            } else {
                None
            }
        }
        pub fn as_unix_time(&self) -> i64 {
            if self.0.vt == VT_FILETIME {
                let ticks = self.0.data1;
                if ticks >= 116_444_736_000_000_000 {
                    return ((ticks - 116_444_736_000_000_000) / 10_000_000) as i64;
                }
            }
            0
        }
        pub fn as_guid(&self) -> Option<GUID> {
            if self.0.vt == VT_BSTR && self.0.data1 != 0 {
                // 7-Zip returns 16-byte binary GUID inside BSTR
                let ptr = self.0.data1 as *const u8;
                unsafe {
                    let byte_len = *(ptr.sub(4) as *const u32);
                    if byte_len == 16 {
                        return Some(std::ptr::read_unaligned(ptr as *const GUID));
                    }
                }
            }
            None
        }
    }

    impl Drop for PropVarGuard {
        fn drop(&mut self) {
            unsafe {
                let _ = PropVariantClear(&mut self.0 as *mut RawPropVariant as *mut _);
            }
        }
    }

    pub fn make_iid(group: u8, sub: u8) -> GUID {
        GUID {
            data1: 0x2317_0F69,
            data2: 0x40C1,
            data3: 0x278A,
            data4: [0x00, 0x00, 0x00, group, 0x00, sub, 0x00, 0x00],
        }
    }

    pub const IID_IUNKNOWN: GUID = GUID {
        data1: 0x0000_0000,
        data2: 0x0000,
        data3: 0x0000,
        data4: [0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46],
    };
    pub fn iid_in_stream() -> GUID { make_iid(0x03, 0x03) }
    pub fn iid_seq_in_stream() -> GUID { make_iid(0x03, 0x01) }
    pub fn iid_seq_out_stream() -> GUID { make_iid(0x03, 0x02) }
    pub fn iid_out_stream() -> GUID { make_iid(0x03, 0x04) }
    pub fn iid_crypto_pass() -> GUID { make_iid(0x05, 0x10) }
    pub fn iid_crypto_pass2() -> GUID { make_iid(0x05, 0x11) }
    pub fn iid_open_cb() -> GUID { make_iid(0x06, 0x10) }
    pub fn iid_open_vol_cb() -> GUID { make_iid(0x06, 0x30) }
    pub fn iid_extract_cb() -> GUID { make_iid(0x06, 0x20) }
    pub fn iid_in_archive() -> GUID { make_iid(0x06, 0x60) }
    pub fn iid_update_cb() -> GUID { make_iid(0x06, 0x80) }
    pub fn iid_update_cb2() -> GUID { make_iid(0x06, 0x82) }
    pub fn iid_out_archive() -> GUID { make_iid(0x06, 0xA0) }
    pub fn iid_set_props() -> GUID { make_iid(0x06, 0x03) }

    pub fn guid_eq(a: &GUID, b: &GUID) -> bool {
        a.data1 == b.data1 && a.data2 == b.data2 && a.data3 == b.data3 && a.data4 == b.data4
    }

    pub fn alloc_bstr(s: &str) -> *mut u16 {
        let wide: Vec<u16> = s.encode_utf16().collect();
        unsafe { SysAllocStringLen(wide.as_ptr(), wide.len() as u32) as *mut u16 }
    }

    pub fn unix_to_filetime(unix_sec: i64) -> FILETIME {
        if unix_sec <= 0 {
            return FILETIME { dwLowDateTime: 0, dwHighDateTime: 0 };
        }
        let ticks = (unix_sec as u64 + 11_644_473_600u64).saturating_mul(10_000_000u64);
        FILETIME {
            dwLowDateTime: (ticks & 0xFFFF_FFFF) as u32,
            dwHighDateTime: (ticks >> 32) as u32,
        }
    }

    // COM Property IDs
    pub const KPID_PATH: u32 = 3;
    pub const KPID_NAME: u32 = 4;
    pub const KPID_IS_DIR: u32 = 6;
    pub const KPID_SIZE: u32 = 7;
    pub const KPID_PACK_SIZE: u32 = 8;
    pub const KPID_ATTRIB: u32 = 9;
    pub const KPID_MTIME: u32 = 12;
    pub const KPID_SOLID: u32 = 13;
    pub const KPID_ENCRYPTED: u32 = 15;
    pub const KPID_CRC: u32 = 19;
    pub const KPID_IS_ANTI: u32 = 21;
    pub const KPID_METHOD: u32 = 22;
    pub const KPID_COMMENT: u32 = 28;
    pub const KPID_SYMLINK: u32 = 54;
    pub const KPID_IS_ALT_STREAM: u32 = 63;

    pub const KHANDLER_NAME: u32 = 0;
    pub const KHANDLER_CLASS_ID: u32 = 1;

    pub const KASK_EXTRACT: i32 = 0;
    pub const KASK_TEST: i32 = 1;
    pub const KOP_OK: i32 = 0;
    pub const KOP_WRONG_PASSWORD: i32 = 9;

    // 7z.dll exported functions
    pub type FnCreateObject =
        unsafe extern "system" fn(*const GUID, *const GUID, *mut *mut c_void) -> HResult;
    pub type FnGetNumberOfFormats = unsafe extern "system" fn(*mut u32) -> HResult;
    pub type FnGetHandlerProperty2 =
        unsafe extern "system" fn(u32, u32, *mut RawPropVariant) -> HResult;

    // ---- External COM VTables (implemented by 7z.dll) ----
    #[repr(C)]
    pub struct IUnknownVtbl {
        pub query_interface: unsafe extern "system" fn(*mut c_void, *const GUID, *mut *mut c_void) -> HResult,
        pub add_ref: unsafe extern "system" fn(*mut c_void) -> u32,
        pub release: unsafe extern "system" fn(*mut c_void) -> u32,
    }

    #[repr(C)]
    pub struct IInArchiveVtbl {
        pub unk: IUnknownVtbl,
        pub open: unsafe extern "system" fn(*mut c_void, *mut c_void, *const u64, *mut c_void) -> HResult,
        pub close: unsafe extern "system" fn(*mut c_void) -> HResult,
        pub get_number_of_items: unsafe extern "system" fn(*mut c_void, *mut u32) -> HResult,
        pub get_property: unsafe extern "system" fn(*mut c_void, u32, u32, *mut RawPropVariant) -> HResult,
        pub extract: unsafe extern "system" fn(*mut c_void, *const u32, u32, i32, *mut c_void) -> HResult,
        pub get_archive_property: unsafe extern "system" fn(*mut c_void, u32, *mut RawPropVariant) -> HResult,
    }

    #[repr(C)]
    pub struct IOutArchiveVtbl {
        pub unk: IUnknownVtbl,
        pub update_items: unsafe extern "system" fn(*mut c_void, *mut c_void, u32, *mut c_void) -> HResult,
        pub get_file_time_type: unsafe extern "system" fn(*mut c_void, *mut u32) -> HResult,
    }

    #[repr(C)]
    pub struct ISetPropertiesVtbl {
        pub unk: IUnknownVtbl,
        pub set_properties: unsafe extern "system" fn(*mut c_void, *const *const u16, *const RawPropVariant, u32) -> HResult,
    }

    pub struct ComPtr(*mut c_void);
    impl ComPtr {
        pub fn new(ptr: *mut c_void) -> Self { Self(ptr) }
        pub fn raw(&self) -> *mut c_void { self.0 }
        pub unsafe fn vtbl<T>(&self) -> &T {
            &*(*(self.0 as *const *const T))
        }
        pub fn query_interface(&self, iid: &GUID) -> Option<ComPtr> {
            let mut out: *mut c_void = std::ptr::null_mut();
            let hr = unsafe { (self.vtbl::<IUnknownVtbl>().query_interface)(self.0, iid, &mut out) };
            if hr == S_OK && !out.is_null() {
                Some(ComPtr(out))
            } else {
                None
            }
        }
    }
    impl Drop for ComPtr {
        fn drop(&mut self) {
            if !self.0.is_null() {
                unsafe {
                    (self.vtbl::<IUnknownVtbl>().release)(self.0);
                }
            }
        }
    }

    // ---- Rust-Implemented COM Objects passed into 7z.dll ----

    // 1. FileInStream (implements IInStream)
    #[repr(C)]
    struct IInStreamVtbl {
        unk: IUnknownVtbl,
        read: unsafe extern "system" fn(*mut c_void, *mut c_void, u32, *mut u32) -> HResult,
        seek: unsafe extern "system" fn(*mut c_void, i64, u32, *mut u64) -> HResult,
    }

    #[repr(C)]
    pub struct FileInStream {
        vtbl: &'static IInStreamVtbl,
        refs: AtomicU32,
        file: File,
    }

    impl FileInStream {
        pub fn create(path: &Path) -> std::io::Result<ComPtr> {
            let file = File::open(path)?;
            let boxed = Box::new(Self {
                vtbl: &Self::VTBL,
                refs: AtomicU32::new(1),
                file,
            });
            Ok(ComPtr(Box::into_raw(boxed) as *mut c_void))
        }

        const VTBL: IInStreamVtbl = IInStreamVtbl {
            unk: IUnknownVtbl {
                query_interface: Self::qi,
                add_ref: Self::add_ref,
                release: Self::release,
            },
            read: Self::read,
            seek: Self::seek,
        };

        unsafe extern "system" fn qi(this: *mut c_void, iid: *const GUID, out: *mut *mut c_void) -> HResult {
            if out.is_null() || iid.is_null() { return E_INVALIDARG; }
            let g = &*iid;
            if guid_eq(g, &IID_IUNKNOWN) || guid_eq(g, &iid_seq_in_stream()) || guid_eq(g, &iid_in_stream()) {
                *out = this;
                Self::add_ref(this);
                return S_OK;
            }
            *out = std::ptr::null_mut();
            E_NOINTERFACE
        }
        unsafe extern "system" fn add_ref(this: *mut c_void) -> u32 {
            (*(this as *mut Self)).refs.fetch_add(1, Ordering::Relaxed) + 1
        }
        unsafe extern "system" fn release(this: *mut c_void) -> u32 {
            let prev = (*(this as *mut Self)).refs.fetch_sub(1, Ordering::Release);
            if prev == 1 {
                std::sync::atomic::fence(Ordering::Acquire);
                drop(Box::from_raw(this as *mut Self));
            }
            prev - 1
        }
        unsafe extern "system" fn read(this: *mut c_void, data: *mut c_void, size: u32, processed: *mut u32) -> HResult {
            let me = &mut *(this as *mut Self);
            let slice = std::slice::from_raw_parts_mut(data as *mut u8, size as usize);
            match me.file.read(slice) {
                Ok(n) => {
                    if !processed.is_null() { *processed = n as u32; }
                    S_OK
                }
                Err(_) => E_FAIL,
            }
        }
        unsafe extern "system" fn seek(this: *mut c_void, offset: i64, origin: u32, new_pos: *mut u64) -> HResult {
            let me = &mut *(this as *mut Self);
            let from = match origin {
                0 => SeekFrom::Start(offset.max(0) as u64),
                1 => SeekFrom::Current(offset),
                2 => SeekFrom::End(offset),
                _ => return E_INVALIDARG,
            };
            match me.file.seek(from) {
                Ok(pos) => {
                    if !new_pos.is_null() { *new_pos = pos; }
                    S_OK
                }
                Err(_) => E_FAIL,
            }
        }
    }

    // 2. FileOutStream (implements IOutStream)
    #[repr(C)]
    struct IOutStreamVtbl {
        unk: IUnknownVtbl,
        write: unsafe extern "system" fn(*mut c_void, *const c_void, u32, *mut u32) -> HResult,
        seek: unsafe extern "system" fn(*mut c_void, i64, u32, *mut u64) -> HResult,
        set_size: unsafe extern "system" fn(*mut c_void, u64) -> HResult,
    }

    #[repr(C)]
    pub struct FileOutStream {
        vtbl: &'static IOutStreamVtbl,
        refs: AtomicU32,
        file: File,
    }

    impl FileOutStream {
        pub fn create(path: &Path) -> std::io::Result<ComPtr> {
            if let Some(p) = path.parent() {
                if !p.as_os_str().is_empty() {
                    let _ = fs::create_dir_all(p);
                }
            }
            let file = File::create(path)?;
            let boxed = Box::new(Self {
                vtbl: &Self::VTBL,
                refs: AtomicU32::new(1),
                file,
            });
            Ok(ComPtr(Box::into_raw(boxed) as *mut c_void))
        }

        const VTBL: IOutStreamVtbl = IOutStreamVtbl {
            unk: IUnknownVtbl {
                query_interface: Self::qi,
                add_ref: Self::add_ref,
                release: Self::release,
            },
            write: Self::write,
            seek: Self::seek,
            set_size: Self::set_size,
        };

        unsafe extern "system" fn qi(this: *mut c_void, iid: *const GUID, out: *mut *mut c_void) -> HResult {
            if out.is_null() || iid.is_null() { return E_INVALIDARG; }
            let g = &*iid;
            if guid_eq(g, &IID_IUNKNOWN) || guid_eq(g, &iid_seq_out_stream()) || guid_eq(g, &iid_out_stream()) {
                *out = this;
                Self::add_ref(this);
                return S_OK;
            }
            *out = std::ptr::null_mut();
            E_NOINTERFACE
        }
        unsafe extern "system" fn add_ref(this: *mut c_void) -> u32 {
            (*(this as *mut Self)).refs.fetch_add(1, Ordering::Relaxed) + 1
        }
        unsafe extern "system" fn release(this: *mut c_void) -> u32 {
            let prev = (*(this as *mut Self)).refs.fetch_sub(1, Ordering::Release);
            if prev == 1 {
                std::sync::atomic::fence(Ordering::Acquire);
                drop(Box::from_raw(this as *mut Self));
            }
            prev - 1
        }
        unsafe extern "system" fn write(this: *mut c_void, data: *const c_void, size: u32, processed: *mut u32) -> HResult {
            let me = &mut *(this as *mut Self);
            let slice = std::slice::from_raw_parts(data as *const u8, size as usize);
            match me.file.write_all(slice) {
                Ok(()) => {
                    if !processed.is_null() { *processed = size; }
                    S_OK
                }
                Err(_) => E_FAIL,
            }
        }
        unsafe extern "system" fn seek(this: *mut c_void, offset: i64, origin: u32, new_pos: *mut u64) -> HResult {
            let me = &mut *(this as *mut Self);
            let from = match origin {
                0 => SeekFrom::Start(offset.max(0) as u64),
                1 => SeekFrom::Current(offset),
                2 => SeekFrom::End(offset),
                _ => return E_INVALIDARG,
            };
            match me.file.seek(from) {
                Ok(pos) => {
                    if !new_pos.is_null() { *new_pos = pos; }
                    S_OK
                }
                Err(_) => E_FAIL,
            }
        }
        unsafe extern "system" fn set_size(this: *mut c_void, new_size: u64) -> HResult {
            let me = &mut *(this as *mut Self);
            match me.file.set_len(new_size) {
                Ok(()) => S_OK,
                Err(_) => E_FAIL,
            }
        }
    }

    // 3. GuardedSeqOutStream (writes to disk or memory while enforcing archive-bomb budgets & cancellation)
    #[repr(C)]
    struct ISeqOutStreamVtbl {
        unk: IUnknownVtbl,
        write: unsafe extern "system" fn(*mut c_void, *const c_void, u32, *mut u32) -> HResult,
    }

    pub enum GuardedSink {
        Disk {
            writer: BufWriter<File>,
            path: PathBuf,
            guard: *const ExtractionGuard,
            entry_count: u64,
            entry_written: u64,
            total_written: *mut u64,
            phys_size: u64,
            security_err: *mut EngineError,
        },
        Memory {
            buf: *mut Vec<u8>,
            max_bytes: usize,
        },
    }

    #[repr(C)]
    pub struct GuardedSeqOutStream {
        vtbl: &'static ISeqOutStreamVtbl,
        refs: AtomicU32,
        sink: GuardedSink,
        control: *const OperationControl,
    }

    impl GuardedSeqOutStream {
        pub fn new_disk(
            path: PathBuf,
            guard: *const ExtractionGuard,
            entry_count: u64,
            total_written: *mut u64,
            phys_size: u64,
            security_err: *mut EngineError,
            control: *const OperationControl,
        ) -> std::io::Result<*mut c_void> {
            if let Some(p) = path.parent() {
                if !p.as_os_str().is_empty() {
                    let _ = fs::create_dir_all(p);
                }
            }
            let file = File::create(&path)?;
            let boxed = Box::new(Self {
                vtbl: &Self::VTBL,
                refs: AtomicU32::new(1),
                sink: GuardedSink::Disk {
                    writer: BufWriter::with_capacity(256 * 1024, file),
                    path,
                    guard,
                    entry_count,
                    entry_written: 0,
                    total_written,
                    phys_size,
                    security_err,
                },
                control,
            });
            Ok(Box::into_raw(boxed) as *mut c_void)
        }

        pub fn new_memory(buf: *mut Vec<u8>, max_bytes: usize, control: *const OperationControl) -> *mut c_void {
            let boxed = Box::new(Self {
                vtbl: &Self::VTBL,
                refs: AtomicU32::new(1),
                sink: GuardedSink::Memory { buf, max_bytes },
                control,
            });
            Box::into_raw(boxed) as *mut c_void
        }

        const VTBL: ISeqOutStreamVtbl = ISeqOutStreamVtbl {
            unk: IUnknownVtbl {
                query_interface: Self::qi,
                add_ref: Self::add_ref,
                release: Self::release,
            },
            write: Self::write,
        };

        unsafe extern "system" fn qi(this: *mut c_void, iid: *const GUID, out: *mut *mut c_void) -> HResult {
            if out.is_null() || iid.is_null() { return E_INVALIDARG; }
            let g = &*iid;
            if guid_eq(g, &IID_IUNKNOWN) || guid_eq(g, &iid_seq_out_stream()) {
                *out = this;
                Self::add_ref(this);
                return S_OK;
            }
            *out = std::ptr::null_mut();
            E_NOINTERFACE
        }
        unsafe extern "system" fn add_ref(this: *mut c_void) -> u32 {
            (*(this as *mut Self)).refs.fetch_add(1, Ordering::Relaxed) + 1
        }
        unsafe extern "system" fn release(this: *mut c_void) -> u32 {
            let prev = (*(this as *mut Self)).refs.fetch_sub(1, Ordering::Release);
            if prev == 1 {
                std::sync::atomic::fence(Ordering::Acquire);
                let mut me = Box::from_raw(this as *mut Self);
                if let GuardedSink::Disk { writer, .. } = &mut me.sink {
                    let _ = writer.flush();
                }
                drop(me);
            }
            prev - 1
        }
        unsafe extern "system" fn write(this: *mut c_void, data: *const c_void, size: u32, processed: *mut u32) -> HResult {
            let me = &mut *(this as *mut Self);
            if !me.control.is_null() && !(*me.control).wait_if_paused() {
                return E_ABORT;
            }
            let slice = std::slice::from_raw_parts(data as *const u8, size as usize);
            match &mut me.sink {
                GuardedSink::Disk {
                    writer,
                    path,
                    guard,
                    entry_count,
                    entry_written,
                    total_written,
                    phys_size,
                    security_err,
                } => {
                    *entry_written += size as u64;
                    **total_written += size as u64;
                    let b_err = (*(*guard)).check_resource_budget(
                        *entry_count,
                        *entry_written,
                        **total_written,
                        *phys_size,
                    );
                    if !b_err.ok() {
                        **security_err = b_err;
                        let _ = writer.flush();
                        let _ = fs::remove_file(path.as_path());
                        return E_ABORT;
                    }
                    if writer.write_all(slice).is_err() {
                        return E_FAIL;
                    }
                    if !processed.is_null() { *processed = size; }
                    S_OK
                }
                GuardedSink::Memory { buf, max_bytes } => {
                    let v = &mut **buf;
                    let rem = max_bytes.saturating_sub(v.len());
                    let take = rem.min(slice.len());
                    v.extend_from_slice(&slice[..take]);
                    if !processed.is_null() { *processed = size; }
                    S_OK
                }
            }
        }
    }

    // 4. OpenCallback (implements IArchiveOpenCallback + IArchiveOpenVolumeCallback + ICryptoGetTextPassword)
    #[repr(C)]
    struct IOpenCbVtbl {
        unk: IUnknownVtbl,
        set_total: unsafe extern "system" fn(*mut c_void, *const u64, *const u64) -> HResult,
        set_completed: unsafe extern "system" fn(*mut c_void, *const u64, *const u64) -> HResult,
    }
    #[repr(C)]
    struct IOpenVolCbVtbl {
        unk: IUnknownVtbl,
        get_property: unsafe extern "system" fn(*mut c_void, u32, *mut RawPropVariant) -> HResult,
        get_stream: unsafe extern "system" fn(*mut c_void, *const u16, *mut *mut c_void) -> HResult,
    }
    #[repr(C)]
    struct ICryptoPassVtbl {
        unk: IUnknownVtbl,
        get_password: unsafe extern "system" fn(*mut c_void, *mut *mut u16) -> HResult,
    }

    #[repr(C)]
    pub struct OpenCallback<'a> {
        vtbl_open: &'static IOpenCbVtbl,
        vtbl_vol: &'static IOpenVolCbVtbl,
        vtbl_pass: &'static ICryptoPassVtbl,
        refs: AtomicU32,
        archive_path: PathBuf,
        password: String,
        password_asked: bool,
        password_cb: Option<PasswordCallback<'a>>,
    }

    impl<'a> OpenCallback<'a> {
        const VOL_OFFSET: usize = std::mem::size_of::<usize>();
        const PASS_OFFSET: usize = std::mem::size_of::<usize>() * 2;

        pub fn new(archive_path: PathBuf, password: String, password_cb: Option<PasswordCallback<'a>>) -> Box<Self> {
            Box::new(Self {
                vtbl_open: &Self::VTBL_OPEN,
                vtbl_vol: &Self::VTBL_VOL,
                vtbl_pass: &Self::VTBL_PASS,
                refs: AtomicU32::new(1),
                archive_path,
                password,
                password_asked: false,
                password_cb,
            })
        }

        const VTBL_OPEN: IOpenCbVtbl = IOpenCbVtbl {
            unk: IUnknownVtbl { query_interface: Self::qi_0, add_ref: Self::add_0, release: Self::rel_0 },
            set_total: Self::set_total,
            set_completed: Self::set_completed,
        };
        const VTBL_VOL: IOpenVolCbVtbl = IOpenVolCbVtbl {
            unk: IUnknownVtbl { query_interface: Self::qi_vol, add_ref: Self::add_vol, release: Self::rel_vol },
            get_property: Self::vol_get_prop,
            get_stream: Self::vol_get_stream,
        };
        const VTBL_PASS: ICryptoPassVtbl = ICryptoPassVtbl {
            unk: IUnknownVtbl { query_interface: Self::qi_pass, add_ref: Self::add_pass, release: Self::rel_pass },
            get_password: Self::get_password,
        };

        unsafe fn from_off(ptr: *mut c_void, off: usize) -> *mut Self {
            (ptr as *mut u8).sub(off) as *mut Self
        }
        unsafe extern "system" fn qi_0(this: *mut c_void, iid: *const GUID, out: *mut *mut c_void) -> HResult {
            Self::qi_impl(this as *mut Self, iid, out)
        }
        unsafe extern "system" fn qi_vol(this: *mut c_void, iid: *const GUID, out: *mut *mut c_void) -> HResult {
            Self::qi_impl(Self::from_off(this, Self::VOL_OFFSET), iid, out)
        }
        unsafe extern "system" fn qi_pass(this: *mut c_void, iid: *const GUID, out: *mut *mut c_void) -> HResult {
            Self::qi_impl(Self::from_off(this, Self::PASS_OFFSET), iid, out)
        }
        unsafe fn qi_impl(me: *mut Self, iid: *const GUID, out: *mut *mut c_void) -> HResult {
            if out.is_null() || iid.is_null() { return E_INVALIDARG; }
            let g = &*iid;
            if guid_eq(g, &IID_IUNKNOWN) || guid_eq(g, &iid_open_cb()) {
                *out = me as *mut c_void;
                (*me).refs.fetch_add(1, Ordering::Relaxed);
                return S_OK;
            }
            if guid_eq(g, &iid_open_vol_cb()) {
                *out = (me as *mut u8).add(Self::VOL_OFFSET) as *mut c_void;
                (*me).refs.fetch_add(1, Ordering::Relaxed);
                return S_OK;
            }
            if guid_eq(g, &iid_crypto_pass()) {
                *out = (me as *mut u8).add(Self::PASS_OFFSET) as *mut c_void;
                (*me).refs.fetch_add(1, Ordering::Relaxed);
                return S_OK;
            }
            *out = std::ptr::null_mut();
            E_NOINTERFACE
        }
        unsafe extern "system" fn add_0(this: *mut c_void) -> u32 { (*(this as *mut Self)).refs.fetch_add(1, Ordering::Relaxed) + 1 }
        unsafe extern "system" fn add_vol(this: *mut c_void) -> u32 { (*Self::from_off(this, Self::VOL_OFFSET)).refs.fetch_add(1, Ordering::Relaxed) + 1 }
        unsafe extern "system" fn add_pass(this: *mut c_void) -> u32 { (*Self::from_off(this, Self::PASS_OFFSET)).refs.fetch_add(1, Ordering::Relaxed) + 1 }
        unsafe extern "system" fn rel_0(this: *mut c_void) -> u32 { (*(this as *mut Self)).refs.fetch_sub(1, Ordering::Release) - 1 }
        unsafe extern "system" fn rel_vol(this: *mut c_void) -> u32 { (*Self::from_off(this, Self::VOL_OFFSET)).refs.fetch_sub(1, Ordering::Release) - 1 }
        unsafe extern "system" fn rel_pass(this: *mut c_void) -> u32 { (*Self::from_off(this, Self::PASS_OFFSET)).refs.fetch_sub(1, Ordering::Release) - 1 }

        unsafe extern "system" fn set_total(_: *mut c_void, _: *const u64, _: *const u64) -> HResult { S_OK }
        unsafe extern "system" fn set_completed(_: *mut c_void, _: *const u64, _: *const u64) -> HResult { S_OK }

        unsafe extern "system" fn vol_get_prop(this: *mut c_void, prop_id: u32, val: *mut RawPropVariant) -> HResult {
            let me = &*Self::from_off(this, Self::VOL_OFFSET);
            *val = RawPropVariant::default();
            if prop_id == KPID_NAME {
                let name = me.archive_path.file_name().and_then(|s| s.to_str()).unwrap_or("");
                (*val).vt = VT_BSTR;
                (*val).data1 = alloc_bstr(name) as u64;
                return S_OK;
            }
            if prop_id == KPID_SIZE {
                let sz = fs::metadata(&me.archive_path).map(|m| m.len()).unwrap_or(0);
                (*val).vt = VT_UI8;
                (*val).data1 = sz;
                return S_OK;
            }
            S_OK
        }
        unsafe extern "system" fn vol_get_stream(this: *mut c_void, name: *const u16, out_stream: *mut *mut c_void) -> HResult {
            let me = &*Self::from_off(this, Self::VOL_OFFSET);
            if name.is_null() || out_stream.is_null() { return E_INVALIDARG; }
            let mut len = 0usize;
            while *name.add(len) != 0 { len += 1; }
            let fname = std::ffi::OsString::from_wide(std::slice::from_raw_parts(name, len));
            let sibling = me.archive_path.parent().unwrap_or_else(|| Path::new(".")).join(fname);
            match FileInStream::create(&sibling) {
                Ok(ptr) => {
                    let raw = ptr.raw();
                    std::mem::forget(ptr); // caller owns ref
                    *out_stream = raw;
                    S_OK
                }
                Err(_) => S_FALSE,
            }
        }
        unsafe extern "system" fn get_password(this: *mut c_void, out_pass: *mut *mut u16) -> HResult {
            let me = &mut *Self::from_off(this, Self::PASS_OFFSET);
            me.password_asked = true;
            if me.password.is_empty() {
                if let Some(cb) = me.password_cb {
                    if let Some(p) = cb(&me.archive_path.to_string_lossy(), false) {
                        me.password = p;
                    } else {
                        return E_ABORT;
                    }
                }
            }
            *out_pass = alloc_bstr(&me.password);
            S_OK
        }
    }

    // 5. ExtractCallback (IArchiveExtractCallback + ICryptoGetTextPassword)
    #[repr(C)]
    struct IExtractCbVtbl {
        unk: IUnknownVtbl,
        set_total: unsafe extern "system" fn(*mut c_void, u64) -> HResult,
        set_completed: unsafe extern "system" fn(*mut c_void, *const u64) -> HResult,
        get_stream: unsafe extern "system" fn(*mut c_void, u32, *mut *mut c_void, i32) -> HResult,
        prepare_op: unsafe extern "system" fn(*mut c_void, i32) -> HResult,
        set_op_result: unsafe extern "system" fn(*mut c_void, i32) -> HResult,
    }

    pub enum ExtractMode {
        Disk {
            guard: ExtractionGuard,
            preserve_dirs: bool,
            preserve_timestamps: bool,
            preserve_motw: bool,
            policy: OverwritePolicy,
            overwrite_cb: Option<*const dyn Fn(&str, u64, u64) -> OverwriteDecision>,
        },
        Test {
            report: TestReport,
        },
        Memory {
            buf: Vec<u8>,
            max_bytes: usize,
        },
    }

    #[repr(C)]
    pub struct ExtractCallback<'a> {
        vtbl_ext: &'static IExtractCbVtbl,
        vtbl_pass: &'static ICryptoPassVtbl,
        refs: AtomicU32,
        archive: *mut c_void,
        archive_path: PathBuf,
        phys_size: u64,
        password: String,
        password_cb: Option<PasswordCallback<'a>>,
        progress_cb: Option<ProgressCallback<'a>>,
        control: Option<&'a OperationControl>,
        pub mode: ExtractMode,
        total_expected: u64,
        total_written: u64,
        entries_done: u64,
        started: Instant,
        current_target: Option<(PathBuf, i64)>,
        current_item_name: String,
        pub security_err: EngineError,
        pub wrong_password: bool,
        pub op_failed: bool,
    }

    impl<'a> ExtractCallback<'a> {
        const PASS_OFFSET: usize = std::mem::size_of::<usize>();

        pub fn new(
            archive: *mut c_void,
            archive_path: PathBuf,
            phys_size: u64,
            password: String,
            password_cb: Option<PasswordCallback<'a>>,
            progress_cb: Option<ProgressCallback<'a>>,
            control: Option<&'a OperationControl>,
            mode: ExtractMode,
        ) -> Box<Self> {
            Box::new(Self {
                vtbl_ext: &Self::VTBL_EXT,
                vtbl_pass: &Self::VTBL_PASS,
                refs: AtomicU32::new(1),
                archive,
                archive_path,
                phys_size,
                password,
                password_cb,
                progress_cb,
                control,
                mode,
                total_expected: 0,
                total_written: 0,
                entries_done: 0,
                started: Instant::now(),
                current_target: None,
                current_item_name: String::new(),
                security_err: EngineError::success(),
                wrong_password: false,
                op_failed: false,
            })
        }

        const VTBL_EXT: IExtractCbVtbl = IExtractCbVtbl {
            unk: IUnknownVtbl { query_interface: Self::qi_0, add_ref: Self::add_0, release: Self::rel_0 },
            set_total: Self::set_total,
            set_completed: Self::set_completed,
            get_stream: Self::get_stream,
            prepare_op: Self::prepare_op,
            set_op_result: Self::set_op_result,
        };
        const VTBL_PASS: ICryptoPassVtbl = ICryptoPassVtbl {
            unk: IUnknownVtbl { query_interface: Self::qi_pass, add_ref: Self::add_pass, release: Self::rel_pass },
            get_password: Self::get_password,
        };

        unsafe fn from_pass(ptr: *mut c_void) -> *mut Self {
            (ptr as *mut u8).sub(Self::PASS_OFFSET) as *mut Self
        }
        unsafe extern "system" fn qi_0(this: *mut c_void, iid: *const GUID, out: *mut *mut c_void) -> HResult {
            Self::qi_impl(this as *mut Self, iid, out)
        }
        unsafe extern "system" fn qi_pass(this: *mut c_void, iid: *const GUID, out: *mut *mut c_void) -> HResult {
            Self::qi_impl(Self::from_pass(this), iid, out)
        }
        unsafe fn qi_impl(me: *mut Self, iid: *const GUID, out: *mut *mut c_void) -> HResult {
            if out.is_null() || iid.is_null() { return E_INVALIDARG; }
            let g = &*iid;
            if guid_eq(g, &IID_IUNKNOWN) || guid_eq(g, &iid_extract_cb()) {
                *out = me as *mut c_void;
                (*me).refs.fetch_add(1, Ordering::Relaxed);
                return S_OK;
            }
            if guid_eq(g, &iid_crypto_pass()) {
                *out = (me as *mut u8).add(Self::PASS_OFFSET) as *mut c_void;
                (*me).refs.fetch_add(1, Ordering::Relaxed);
                return S_OK;
            }
            *out = std::ptr::null_mut();
            E_NOINTERFACE
        }
        unsafe extern "system" fn add_0(this: *mut c_void) -> u32 { (*(this as *mut Self)).refs.fetch_add(1, Ordering::Relaxed) + 1 }
        unsafe extern "system" fn add_pass(this: *mut c_void) -> u32 { (*Self::from_pass(this)).refs.fetch_add(1, Ordering::Relaxed) + 1 }
        unsafe extern "system" fn rel_0(this: *mut c_void) -> u32 { (*(this as *mut Self)).refs.fetch_sub(1, Ordering::Release) - 1 }
        unsafe extern "system" fn rel_pass(this: *mut c_void) -> u32 { (*Self::from_pass(this)).refs.fetch_sub(1, Ordering::Release) - 1 }

        unsafe extern "system" fn set_total(this: *mut c_void, total: u64) -> HResult {
            (*(this as *mut Self)).total_expected = total;
            S_OK
        }
        unsafe extern "system" fn set_completed(this: *mut c_void, complete: *const u64) -> HResult {
            let me = &mut *(this as *mut Self);
            if let Some(ctrl) = me.control {
                if !ctrl.wait_if_paused() { return E_ABORT; }
            }
            let done = if complete.is_null() { me.total_written } else { *complete };
            if let Some(cb) = me.progress_cb {
                let elapsed = me.started.elapsed().as_secs_f64();
                let speed = if elapsed > 0.001 { done as f64 / elapsed } else { 0.0 };
                let eta = if speed > 1.0 && me.total_expected > done {
                    (me.total_expected - done) as f64 / speed
                } else { 0.0 };
                cb(&ProgressSnapshot {
                    current_item: me.current_item_name.clone(),
                    current_file_bytes_done: done,
                    current_file_bytes_total: me.total_expected,
                    total_bytes_done: done,
                    total_bytes_expected: me.total_expected,
                    files_processed: me.entries_done,
                    total_files: me.entries_done,
                    current_speed_bytes_per_sec: speed,
                    average_speed_bytes_per_sec: speed,
                    elapsed_seconds: elapsed,
                    estimated_remaining_seconds: eta,
                    compression_ratio: 0.0,
                    active_threads: 1,
                    status_text: "Processing archive via Rust/7z COM...".into(),
                    supports_pause: true,
                });
            }
            S_OK
        }
        unsafe extern "system" fn get_stream(this: *mut c_void, index: u32, out_stream: *mut *mut c_void, ask_mode: i32) -> HResult {
            let me = &mut *(this as *mut Self);
            *out_stream = std::ptr::null_mut();
            me.current_target = None;
            if let Some(ctrl) = me.control {
                if !ctrl.wait_if_paused() { return E_ABORT; }
            }

            let vtbl = &*(*(me.archive as *const *const IInArchiveVtbl));
            let mut pv_path = PropVarGuard::new();
            let _ = (vtbl.get_property)(me.archive, index, KPID_PATH, &mut pv_path.0);
            let raw_path = pv_path.as_string().unwrap_or_else(|| format!("item_{index}"));
            me.current_item_name = raw_path.clone();

            let mut pv_dir = PropVarGuard::new();
            let _ = (vtbl.get_property)(me.archive, index, KPID_IS_DIR, &mut pv_dir.0);
            let is_dir = pv_dir.as_bool();

            let mut pv_sym = PropVarGuard::new();
            let _ = (vtbl.get_property)(me.archive, index, KPID_SYMLINK, &mut pv_sym.0);
            let is_symlink = pv_sym.as_string().map(|s| !s.is_empty()).unwrap_or(false);

            let mut pv_alt = PropVarGuard::new();
            let _ = (vtbl.get_property)(me.archive, index, KPID_IS_ALT_STREAM, &mut pv_alt.0);
            let is_alt = pv_alt.as_bool();

            let mut pv_size = PropVarGuard::new();
            let _ = (vtbl.get_property)(me.archive, index, KPID_SIZE, &mut pv_size.0);
            let entry_size = pv_size.as_u64().unwrap_or(0);

            let mut pv_mtime = PropVarGuard::new();
            let _ = (vtbl.get_property)(me.archive, index, KPID_MTIME, &mut pv_mtime.0);
            let mtime_unix = pv_mtime.as_unix_time();

            let ctrl_ptr = me.control.map(|c| c as *const OperationControl).unwrap_or(std::ptr::null());

            match &mut me.mode {
                ExtractMode::Test { report } => {
                    if ask_mode == KASK_TEST {
                        report.entries_tested += 1;
                        report.bytes_verified = report.bytes_verified.saturating_add(entry_size);
                    }
                    S_OK
                }
                ExtractMode::Memory { buf, max_bytes } => {
                    if ask_mode != KASK_EXTRACT || is_dir {
                        return S_OK;
                    }
                    *out_stream = GuardedSeqOutStream::new_memory(buf as *mut Vec<u8>, *max_bytes, ctrl_ptr);
                    S_OK
                }
                ExtractMode::Disk {
                    guard,
                    preserve_dirs,
                    policy,
                    overwrite_cb,
                    ..
                } => {
                    if ask_mode != KASK_EXTRACT {
                        return S_OK;
                    }
                    if is_alt {
                        me.security_err = EngineError::make(4030, "NTFS alternate data stream entry blocked", raw_path);
                        return E_ABORT;
                    }
                    let check = guard.validate_entry_path(&raw_path, is_symlink, *preserve_dirs);
                    if !check.is_safe() {
                        me.security_err = EngineError::make(4030, check.reason, raw_path);
                        return E_ABORT;
                    }
                    let target = PathBuf::from(&check.resolved_target_path);
                    if is_dir {
                        let _ = fs::create_dir_all(&target);
                        return S_OK;
                    }
                    let ow_ref = overwrite_cb.map(|p| &*p);
                    let final_target = match resolve_overwrite_target(target, entry_size, mtime_unix, policy, ow_ref) {
                        TargetResolution::Write(p) => p,
                        TargetResolution::Skip => return S_OK,
                        TargetResolution::Cancel => return E_ABORT,
                    };
                    me.entries_done += 1;
                    let guard_ptr: *const ExtractionGuard = guard;
                    let total_ptr: *mut u64 = &mut me.total_written;
                    let err_ptr: *mut EngineError = &mut me.security_err;
                    match GuardedSeqOutStream::new_disk(
                        final_target.clone(),
                        guard_ptr,
                        me.entries_done,
                        total_ptr,
                        me.phys_size,
                        err_ptr,
                        ctrl_ptr,
                    ) {
                        Ok(stream_ptr) => {
                            me.current_target = Some((final_target, mtime_unix));
                            *out_stream = stream_ptr;
                            S_OK
                        }
                        Err(e) => {
                            me.security_err = EngineError::make(2320, "Failed creating extracted output file", e.to_string());
                            E_FAIL
                        }
                    }
                }
            }
        }
        unsafe extern "system" fn prepare_op(_: *mut c_void, _: i32) -> HResult { S_OK }
        unsafe extern "system" fn set_op_result(this: *mut c_void, op_res: i32) -> HResult {
            let me = &mut *(this as *mut Self);
            if op_res == KOP_WRONG_PASSWORD {
                me.wrong_password = true;
            }
            if op_res != KOP_OK {
                me.op_failed = true;
                if let ExtractMode::Test { report } = &mut me.mode {
                    report.entries_failed += 1;
                    report.errors.push(format!("{}: error code {op_res}", me.current_item_name));
                }
            } else if let (ExtractMode::Disk { preserve_timestamps, preserve_motw, .. }, Some((path, mtime))) =
                (&me.mode, me.current_target.take())
            {
                if *preserve_timestamps && mtime > 0 {
                    set_file_mtime_unix(&path, mtime);
                }
                if *preserve_motw {
                    ExtractionGuard::propagate_mark_of_the_web(&me.archive_path, &path);
                }
            }
            S_OK
        }
        unsafe extern "system" fn get_password(this: *mut c_void, out_pass: *mut *mut u16) -> HResult {
            let me = &mut *Self::from_pass(this);
            if me.password.is_empty() {
                if let Some(cb) = me.password_cb {
                    if let Some(p) = cb(&me.archive_path.to_string_lossy(), false) {
                        me.password = p;
                    } else {
                        return E_ABORT;
                    }
                }
            }
            *out_pass = alloc_bstr(&me.password);
            S_OK
        }
    }

    // 6. UpdateCallback (IArchiveUpdateCallback2 + ICryptoGetTextPassword2)
    #[repr(C)]
    struct IUpdateCb2Vtbl {
        unk: IUnknownVtbl,
        set_total: unsafe extern "system" fn(*mut c_void, u64) -> HResult,
        set_completed: unsafe extern "system" fn(*mut c_void, *const u64) -> HResult,
        get_update_item_info: unsafe extern "system" fn(*mut c_void, u32, *mut i32, *mut i32, *mut u32) -> HResult,
        get_property: unsafe extern "system" fn(*mut c_void, u32, u32, *mut RawPropVariant) -> HResult,
        get_stream: unsafe extern "system" fn(*mut c_void, u32, *mut *mut c_void) -> HResult,
        set_op_result: unsafe extern "system" fn(*mut c_void, i32) -> HResult,
        get_volume_size: unsafe extern "system" fn(*mut c_void, u32, *mut u64) -> HResult,
        get_volume_stream: unsafe extern "system" fn(*mut c_void, u32, *mut *mut c_void) -> HResult,
    }
    #[repr(C)]
    struct ICryptoPass2Vtbl {
        unk: IUnknownVtbl,
        get_password2: unsafe extern "system" fn(*mut c_void, *mut i32, *mut *mut u16) -> HResult,
    }

    #[repr(C)]
    pub struct UpdateCallback<'a> {
        vtbl_upd: &'static IUpdateCb2Vtbl,
        vtbl_pass2: &'static ICryptoPass2Vtbl,
        refs: AtomicU32,
        items: &'a [InputItem],
        output_path: PathBuf,
        split_volume_bytes: u64,
        password: String,
        progress_cb: Option<ProgressCallback<'a>>,
        control: Option<&'a OperationControl>,
        total_expected: u64,
        started: Instant,
    }

    impl<'a> UpdateCallback<'a> {
        const PASS2_OFFSET: usize = std::mem::size_of::<usize>();

        pub fn new(
            items: &'a [InputItem],
            output_path: PathBuf,
            split_volume_bytes: u64,
            password: String,
            progress_cb: Option<ProgressCallback<'a>>,
            control: Option<&'a OperationControl>,
        ) -> Box<Self> {
            Box::new(Self {
                vtbl_upd: &Self::VTBL_UPD,
                vtbl_pass2: &Self::VTBL_PASS2,
                refs: AtomicU32::new(1),
                items,
                output_path,
                split_volume_bytes,
                password,
                progress_cb,
                control,
                total_expected: items.iter().map(|i| i.size).sum(),
                started: Instant::now(),
            })
        }

        const VTBL_UPD: IUpdateCb2Vtbl = IUpdateCb2Vtbl {
            unk: IUnknownVtbl { query_interface: Self::qi_0, add_ref: Self::add_0, release: Self::rel_0 },
            set_total: Self::set_total,
            set_completed: Self::set_completed,
            get_update_item_info: Self::get_update_item_info,
            get_property: Self::get_property,
            get_stream: Self::get_stream,
            set_op_result: Self::set_op_result,
            get_volume_size: Self::get_volume_size,
            get_volume_stream: Self::get_volume_stream,
        };
        const VTBL_PASS2: ICryptoPass2Vtbl = ICryptoPass2Vtbl {
            unk: IUnknownVtbl { query_interface: Self::qi_p2, add_ref: Self::add_p2, release: Self::rel_p2 },
            get_password2: Self::get_password2,
        };

        unsafe fn from_p2(ptr: *mut c_void) -> *mut Self {
            (ptr as *mut u8).sub(Self::PASS2_OFFSET) as *mut Self
        }
        unsafe extern "system" fn qi_0(this: *mut c_void, iid: *const GUID, out: *mut *mut c_void) -> HResult {
            Self::qi_impl(this as *mut Self, iid, out)
        }
        unsafe extern "system" fn qi_p2(this: *mut c_void, iid: *const GUID, out: *mut *mut c_void) -> HResult {
            Self::qi_impl(Self::from_p2(this), iid, out)
        }
        unsafe fn qi_impl(me: *mut Self, iid: *const GUID, out: *mut *mut c_void) -> HResult {
            if out.is_null() || iid.is_null() { return E_INVALIDARG; }
            let g = &*iid;
            if guid_eq(g, &IID_IUNKNOWN) || guid_eq(g, &iid_update_cb()) || guid_eq(g, &iid_update_cb2()) {
                *out = me as *mut c_void;
                (*me).refs.fetch_add(1, Ordering::Relaxed);
                return S_OK;
            }
            if guid_eq(g, &iid_crypto_pass2()) {
                *out = (me as *mut u8).add(Self::PASS2_OFFSET) as *mut c_void;
                (*me).refs.fetch_add(1, Ordering::Relaxed);
                return S_OK;
            }
            *out = std::ptr::null_mut();
            E_NOINTERFACE
        }
        unsafe extern "system" fn add_0(this: *mut c_void) -> u32 { (*(this as *mut Self)).refs.fetch_add(1, Ordering::Relaxed) + 1 }
        unsafe extern "system" fn add_p2(this: *mut c_void) -> u32 { (*Self::from_p2(this)).refs.fetch_add(1, Ordering::Relaxed) + 1 }
        unsafe extern "system" fn rel_0(this: *mut c_void) -> u32 { (*(this as *mut Self)).refs.fetch_sub(1, Ordering::Release) - 1 }
        unsafe extern "system" fn rel_p2(this: *mut c_void) -> u32 { (*Self::from_p2(this)).refs.fetch_sub(1, Ordering::Release) - 1 }

        unsafe extern "system" fn set_total(this: *mut c_void, total: u64) -> HResult {
            (*(this as *mut Self)).total_expected = total;
            S_OK
        }
        unsafe extern "system" fn set_completed(this: *mut c_void, complete: *const u64) -> HResult {
            let me = &*(this as *mut Self);
            if let Some(ctrl) = me.control {
                if !ctrl.wait_if_paused() { return E_ABORT; }
            }
            if let Some(cb) = me.progress_cb {
                let done = if complete.is_null() { 0 } else { *complete };
                let elapsed = me.started.elapsed().as_secs_f64();
                let speed = if elapsed > 0.001 { done as f64 / elapsed } else { 0.0 };
                let eta = if speed > 1.0 && me.total_expected > done {
                    (me.total_expected - done) as f64 / speed
                } else { 0.0 };
                cb(&ProgressSnapshot {
                    current_item: me.output_path.file_name().and_then(|s| s.to_str()).unwrap_or("").into(),
                    current_file_bytes_done: done,
                    current_file_bytes_total: me.total_expected,
                    total_bytes_done: done,
                    total_bytes_expected: me.total_expected,
                    files_processed: me.items.len() as u64,
                    total_files: me.items.len() as u64,
                    current_speed_bytes_per_sec: speed,
                    average_speed_bytes_per_sec: speed,
                    elapsed_seconds: elapsed,
                    estimated_remaining_seconds: eta,
                    compression_ratio: 0.0,
                    active_threads: 1,
                    status_text: "Compressing via Rust/7z COM...".into(),
                    supports_pause: true,
                });
            }
            S_OK
        }
        unsafe extern "system" fn get_update_item_info(
            _: *mut c_void,
            _: u32,
            new_data: *mut i32,
            new_props: *mut i32,
            idx_in_arc: *mut u32,
        ) -> HResult {
            if !new_data.is_null() { *new_data = 1; }
            if !new_props.is_null() { *new_props = 1; }
            if !idx_in_arc.is_null() { *idx_in_arc = u32::MAX; }
            S_OK
        }
        unsafe extern "system" fn get_property(this: *mut c_void, index: u32, prop_id: u32, val: *mut RawPropVariant) -> HResult {
            let me = &*(this as *mut Self);
            *val = RawPropVariant::default();
            let item = match me.items.get(index as usize) {
                Some(i) => i,
                None => return E_INVALIDARG,
            };
            match prop_id {
                KPID_IS_ANTI => {
                    (*val).vt = VT_BOOL;
                    (*val).data1 = 0;
                }
                KPID_PATH => {
                    (*val).vt = VT_BSTR;
                    (*val).data1 = alloc_bstr(&item.archive_path) as u64;
                }
                KPID_IS_DIR => {
                    (*val).vt = VT_BOOL;
                    (*val).data1 = if item.is_dir { 0xFFFF } else { 0 };
                }
                KPID_SIZE => {
                    (*val).vt = VT_UI8;
                    (*val).data1 = item.size;
                }
                KPID_ATTRIB => {
                    (*val).vt = VT_UI4;
                    (*val).data1 = if item.is_dir { 0x10 } else { 0x20 };
                }
                KPID_MTIME => {
                    let ft = unix_to_filetime(item.mtime_unix);
                    (*val).vt = VT_FILETIME;
                    (*val).data1 = (ft.dwLowDateTime as u64) | ((ft.dwHighDateTime as u64) << 32);
                }
                _ => {}
            }
            S_OK
        }
        unsafe extern "system" fn get_stream(this: *mut c_void, index: u32, out_stream: *mut *mut c_void) -> HResult {
            let me = &*(this as *mut Self);
            *out_stream = std::ptr::null_mut();
            let item = match me.items.get(index as usize) {
                Some(i) => i,
                None => return E_INVALIDARG,
            };
            if item.is_dir {
                return S_OK;
            }
            match FileInStream::create(&item.disk_path) {
                Ok(ptr) => {
                    let raw = ptr.raw();
                    std::mem::forget(ptr);
                    *out_stream = raw;
                    S_OK
                }
                Err(_) => E_FAIL,
            }
        }
        unsafe extern "system" fn set_op_result(_: *mut c_void, _: i32) -> HResult { S_OK }
        unsafe extern "system" fn get_volume_size(this: *mut c_void, _: u32, size: *mut u64) -> HResult {
            let me = &*(this as *mut Self);
            if me.split_volume_bytes == 0 {
                return S_FALSE;
            }
            *size = me.split_volume_bytes;
            S_OK
        }
        unsafe extern "system" fn get_volume_stream(this: *mut c_void, index: u32, out_stream: *mut *mut c_void) -> HResult {
            let me = &*(this as *mut Self);
            let vol_path = PathBuf::from(format!("{}.{:03}", me.output_path.display(), index + 1));
            match FileOutStream::create(&vol_path) {
                Ok(ptr) => {
                    let raw = ptr.raw();
                    std::mem::forget(ptr);
                    *out_stream = raw;
                    S_OK
                }
                Err(_) => E_FAIL,
            }
        }
        unsafe extern "system" fn get_password2(this: *mut c_void, defined: *mut i32, out_pass: *mut *mut u16) -> HResult {
            let me = &*Self::from_p2(this);
            if me.password.is_empty() {
                *defined = 0;
                *out_pass = std::ptr::null_mut();
            } else {
                *defined = 1;
                *out_pass = alloc_bstr(&me.password);
            }
            S_OK
        }
    }

    // ---- SevenZipComBackend State ----
    pub struct Loaded7z {
        _hmod: HMODULE,
        pub dll_path: PathBuf,
        pub create_object: FnCreateObject,
        pub formats_by_name: HashMap<String, GUID>,
    }

    unsafe impl Send for Loaded7z {}
    unsafe impl Sync for Loaded7z {}

    impl Loaded7z {
        pub fn try_load() -> Option<Self> {
            let mut candidates: Vec<PathBuf> = Vec::new();
            if let Ok(exe) = std::env::current_exe() {
                if let Some(dir) = exe.parent() {
                    candidates.push(dir.join("7z.dll"));
                }
            }
            candidates.push(PathBuf::from(r"C:\Program Files\7-Zip\7z.dll"));
            candidates.push(PathBuf::from(r"C:\Program Files (x86)\7-Zip\7z.dll"));

            for cand in candidates {
                if !cand.is_file() {
                    continue;
                }
                let wide: Vec<u16> = cand.as_os_str().encode_wide().chain(Some(0)).collect();
                let hmod = unsafe {
                    LoadLibraryExW(
                        wide.as_ptr(),
                        std::ptr::null_mut(),
                        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32,
                    )
                };
                if hmod.is_null() {
                    continue;
                }
                unsafe {
                    let fn_create = GetProcAddress(hmod, b"CreateObject\0".as_ptr());
                    let fn_num = GetProcAddress(hmod, b"GetNumberOfFormats\0".as_ptr());
                    let fn_prop = GetProcAddress(hmod, b"GetHandlerProperty2\0".as_ptr());
                    if let (Some(fc), Some(fnm), Some(fp)) = (fn_create, fn_num, fn_prop) {
                        let create_object: FnCreateObject = std::mem::transmute(fc);
                        let get_num: FnGetNumberOfFormats = std::mem::transmute(fnm);
                        let get_prop: FnGetHandlerProperty2 = std::mem::transmute(fp);
                        let mut count = 0u32;
                        let mut formats_by_name = HashMap::new();
                        if get_num(&mut count) == S_OK {
                            for i in 0..count {
                                let mut pv_name = PropVarGuard::new();
                                let mut pv_clsid = PropVarGuard::new();
                                let _ = get_prop(i, KHANDLER_NAME, &mut pv_name.0);
                                let _ = get_prop(i, KHANDLER_CLASS_ID, &mut pv_clsid.0);
                                if let (Some(n), Some(g)) = (pv_name.as_string(), pv_clsid.as_guid()) {
                                    formats_by_name.insert(n.to_ascii_lowercase(), g);
                                }
                            }
                        }
                        return Some(Self {
                            _hmod: hmod,
                            dll_path: cand,
                            create_object,
                            formats_by_name,
                        });
                    }
                }
            }
            None
        }

        pub fn handler_guid(&self, fmt: ArchiveFormat) -> Option<GUID> {
            let key = match fmt {
                ArchiveFormat::SevenZip => "7z",
                ArchiveFormat::Zip | ArchiveFormat::Zipx | ArchiveFormat::Apk | ArchiveFormat::Jar | ArchiveFormat::War | ArchiveFormat::Ear => "zip",
                ArchiveFormat::Rar => "rar",
                ArchiveFormat::Rar5 => "rar5",
                ArchiveFormat::Tar => "tar",
                ArchiveFormat::Gzip | ArchiveFormat::TarGz => "gzip",
                ArchiveFormat::Bzip2 | ArchiveFormat::TarBz2 => "bzip2",
                ArchiveFormat::Xz | ArchiveFormat::TarXz => "xz",
                ArchiveFormat::Iso => "iso",
                ArchiveFormat::Udf => "udf",
                ArchiveFormat::Cab => "cab",
                ArchiveFormat::Arj => "arj",
                ArchiveFormat::Lzh | ArchiveFormat::Lha => "lzh",
                ArchiveFormat::Cpio => "cpio",
                ArchiveFormat::Rpm => "rpm",
                ArchiveFormat::Deb => "ar",
                ArchiveFormat::Wim => "wim",
                ArchiveFormat::Dmg => "dmg",
                ArchiveFormat::Vhd => "vhd",
                ArchiveFormat::Vhdx => "vhdx",
                ArchiveFormat::Xar => "xar",
                ArchiveFormat::Sfx => "rar5",
                _ => return None,
            };
            self.formats_by_name.get(key).copied()
        }

        pub fn open_in_archive<'a>(
            &self,
            path: &Path,
            fmt: ArchiveFormat,
            password: &str,
            password_cb: Option<PasswordCallback<'a>>,
        ) -> EngineResult<(ComPtr, ArchiveFormat)> {
            let mut try_fmts = vec![fmt];
            if fmt == ArchiveFormat::Sfx {
                try_fmts = vec![ArchiveFormat::Rar5, ArchiveFormat::SevenZip, ArchiveFormat::Zip, ArchiveFormat::Rar];
            } else if fmt == ArchiveFormat::Rar5 {
                try_fmts.push(ArchiveFormat::Rar);
            } else if fmt == ArchiveFormat::Rar {
                try_fmts.push(ArchiveFormat::Rar5);
            }

            let mut last_hr = E_FAIL;
            for cand_fmt in try_fmts {
                let clsid = match self.handler_guid(cand_fmt) {
                    Some(g) => g,
                    None => continue,
                };
                let mut raw_arc: *mut c_void = std::ptr::null_mut();
                let hr = unsafe { (self.create_object)(&clsid, &iid_in_archive(), &mut raw_arc) };
                if hr != S_OK || raw_arc.is_null() {
                    last_hr = hr;
                    continue;
                }
                let arc = ComPtr::new(raw_arc);
                let stream = FileInStream::create(path)
                    .map_err(|e| EngineError::make(2301, "Failed opening archive file", e.to_string()))?;
                let mut open_cb = OpenCallback::new(path.to_path_buf(), password.to_string(), password_cb);
                let max_check: u64 = 4 * 1024 * 1024;
                let open_hr = unsafe {
                    (arc.vtbl::<IInArchiveVtbl>().open)(
                        arc.raw(),
                        stream.raw(),
                        &max_check,
                        (&mut *open_cb as *mut OpenCallback<'a>) as *mut c_void,
                    )
                };
                if open_hr == S_OK {
                    return Ok((arc, cand_fmt));
                }
                last_hr = open_hr;
                if open_cb.password_asked && open_hr != S_OK {
                    return Err(EngineError::make(4011, "Incorrect password or encrypted headers", format!("HRESULT=0x{open_hr:08X}")));
                }
            }
            Err(EngineError::make(
                2302,
                "Failed to open archive with 7-Zip COM backend",
                format!("HRESULT=0x{last_hr:08X}"),
            ))
        }
    }

    pub fn set_out_properties(out_arc: &ComPtr, options: &CreateOptions) {
        let props_iface = match out_arc.query_interface(&iid_set_props()) {
            Some(p) => p,
            None => return,
        };
        let mut names_wide: Vec<Vec<u16>> = Vec::new();
        let mut vals: Vec<RawPropVariant> = Vec::new();

        fn push_u32(names: &mut Vec<Vec<u16>>, vals: &mut Vec<RawPropVariant>, k: &str, v: u32) {
            names.push(k.encode_utf16().chain(Some(0)).collect());
            let mut pv = RawPropVariant::default();
            pv.vt = VT_UI4;
            pv.data1 = v as u64;
            vals.push(pv);
        }
        fn push_str(names: &mut Vec<Vec<u16>>, vals: &mut Vec<RawPropVariant>, k: &str, v: &str) {
            names.push(k.encode_utf16().chain(Some(0)).collect());
            let mut pv = RawPropVariant::default();
            pv.vt = VT_BSTR;
            pv.data1 = alloc_bstr(v) as u64;
            vals.push(pv);
        }
        fn push_bool(names: &mut Vec<Vec<u16>>, vals: &mut Vec<RawPropVariant>, k: &str, v: bool) {
            names.push(k.encode_utf16().chain(Some(0)).collect());
            let mut pv = RawPropVariant::default();
            pv.vt = VT_BOOL;
            pv.data1 = if v { 0xFFFF } else { 0 };
            vals.push(pv);
        }

        push_u32(&mut names_wide, &mut vals, "x", options.level as u32);
        if options.thread_count > 0 {
            push_u32(&mut names_wide, &mut vals, "mt", options.thread_count);
        }
        if options.format == ArchiveFormat::SevenZip {
            let m = if options.level == CompressionLevel::Store || options.method == CompressionMethod::Copy {
                "Copy"
            } else {
                match options.method {
                    CompressionMethod::Lzma => "LZMA",
                    CompressionMethod::Ppmd => "PPMd",
                    CompressionMethod::Bzip2 => "BZip2",
                    CompressionMethod::Deflate => "Deflate",
                    _ => "LZMA2",
                }
            };
            push_str(&mut names_wide, &mut vals, "0", m);
            if options.encrypt_headers && !options.password.is_empty() {
                push_bool(&mut names_wide, &mut vals, "he", true);
            }
            if options.solid_block_size_bytes == 1 {
                push_bool(&mut names_wide, &mut vals, "s", false);
            } else if options.solid_block_size_bytes > 1 && options.solid_block_size_bytes < u64::MAX {
                push_str(&mut names_wide, &mut vals, "s", &format!("{}b", options.solid_block_size_bytes));
            }
        } else if options.format == ArchiveFormat::Zip {
            if !options.password.is_empty() {
                if options.encryption == EncryptionMethod::Aes256 {
                    push_str(&mut names_wide, &mut vals, "em", "AES256");
                } else if options.encryption == EncryptionMethod::ZipCrypto {
                    push_str(&mut names_wide, &mut vals, "em", "ZipCrypto");
                }
            }
            push_bool(&mut names_wide, &mut vals, "cu", true); // UTF-8 header charset
        }

        let name_ptrs: Vec<*const u16> = names_wide.iter().map(|w| w.as_ptr()).collect();
        unsafe {
            let _ = (props_iface.vtbl::<ISetPropertiesVtbl>().set_properties)(
                props_iface.raw(),
                name_ptrs.as_ptr(),
                vals.as_ptr(),
                vals.len() as u32,
            );
            for mut v in vals {
                let _ = PropVariantClear(&mut v as *mut RawPropVariant as *mut _);
            }
        }
    }
}

pub struct SevenZipComBackend {
    #[cfg(windows)]
    loaded: Option<win_com::Loaded7z>,
}

impl SevenZipComBackend {
    pub fn new() -> Self {
        Self {
            #[cfg(windows)]
            loaded: win_com::Loaded7z::try_load(),
        }
    }

    pub fn loaded_dll_path(&self) -> String {
        #[cfg(windows)]
        if let Some(l) = &self.loaded {
            return l.dll_path.to_string_lossy().into_owned();
        }
        String::new()
    }
}

impl ArchiveBackend for SevenZipComBackend {
    fn name(&self) -> &'static str {
        "7-Zip COM (Rust FFI)"
    }

    fn version(&self) -> String {
        if self.is_available() {
            "7z.dll (LGPL-2.1 via Rust COM)".into()
        } else {
            "Unavailable".into()
        }
    }

    fn is_available(&self) -> bool {
        #[cfg(windows)]
        {
            self.loaded.is_some()
        }
        #[cfg(not(windows))]
        {
            false
        }
    }

    fn supports_read(&self, format: ArchiveFormat) -> bool {
        #[cfg(windows)]
        {
            self.loaded
                .as_ref()
                .map(|l| l.handler_guid(format).is_some())
                .unwrap_or(false)
        }
        #[cfg(not(windows))]
        {
            let _ = format;
            false
        }
    }

    fn supports_write(&self, format: ArchiveFormat) -> bool {
        if !self.is_available() {
            return false;
        }
        // RAR / RAR5 creation is PERMANENTLY disabled!
        matches!(format, ArchiveFormat::SevenZip | ArchiveFormat::Zip | ArchiveFormat::Wim)
    }

    fn open_and_list(
        &self,
        archive_path: &Path,
        format: ArchiveFormat,
        password: &str,
        password_cb: Option<PasswordCallback<'_>>,
        _control: Option<&OperationControl>,
    ) -> EngineResult<(ArchiveInfo, Vec<ArchiveEntry>)> {
        #[cfg(windows)]
        {
            use win_com::*;
            let loaded = self.loaded.as_ref().ok_or_else(|| {
                EngineError::make(2300, "7z.dll backend is not available", "")
            })?;
            let (arc, resolved_fmt) = loaded.open_in_archive(archive_path, format, password, password_cb)?;
            let vtbl = unsafe { arc.vtbl::<IInArchiveVtbl>() };
            let mut count = 0u32;
            unsafe { (vtbl.get_number_of_items)(arc.raw(), &mut count) };

            let phys_size = fs::metadata(archive_path).map(|m| m.len()).unwrap_or(0);
            let mut pv_solid = PropVarGuard::new();
            let mut pv_comment = PropVarGuard::new();
            unsafe {
                let _ = (vtbl.get_archive_property)(arc.raw(), KPID_SOLID, &mut pv_solid.0);
                let _ = (vtbl.get_archive_property)(arc.raw(), KPID_COMMENT, &mut pv_comment.0);
            }

            let mut info = ArchiveInfo {
                file_path: archive_path.to_string_lossy().into_owned(),
                format: if format == ArchiveFormat::Sfx { ArchiveFormat::Sfx } else { resolved_fmt },
                format_name: format_display_name(if format == ArchiveFormat::Sfx { ArchiveFormat::Sfx } else { resolved_fmt }).into(),
                backend_name: self.name().into(),
                physical_size: phys_size,
                is_solid: pv_solid.as_bool(),
                comment: pv_comment.as_string().unwrap_or_default(),
                volume_count: 1,
                detected_volumes: vec![archive_path.to_string_lossy().into_owned()],
                ..Default::default()
            };

            let mut entries = Vec::with_capacity(count as usize);
            for i in 0..count {
                let mut pv_path = PropVarGuard::new();
                let mut pv_dir = PropVarGuard::new();
                let mut pv_size = PropVarGuard::new();
                let mut pv_pack = PropVarGuard::new();
                let mut pv_crc = PropVarGuard::new();
                let mut pv_enc = PropVarGuard::new();
                let mut pv_mtime = PropVarGuard::new();
                let mut pv_attrib = PropVarGuard::new();
                let mut pv_method = PropVarGuard::new();
                let mut pv_sym = PropVarGuard::new();
                unsafe {
                    let _ = (vtbl.get_property)(arc.raw(), i, KPID_PATH, &mut pv_path.0);
                    let _ = (vtbl.get_property)(arc.raw(), i, KPID_IS_DIR, &mut pv_dir.0);
                    let _ = (vtbl.get_property)(arc.raw(), i, KPID_SIZE, &mut pv_size.0);
                    let _ = (vtbl.get_property)(arc.raw(), i, KPID_PACK_SIZE, &mut pv_pack.0);
                    let _ = (vtbl.get_property)(arc.raw(), i, KPID_CRC, &mut pv_crc.0);
                    let _ = (vtbl.get_property)(arc.raw(), i, KPID_ENCRYPTED, &mut pv_enc.0);
                    let _ = (vtbl.get_property)(arc.raw(), i, KPID_MTIME, &mut pv_mtime.0);
                    let _ = (vtbl.get_property)(arc.raw(), i, KPID_ATTRIB, &mut pv_attrib.0);
                    let _ = (vtbl.get_property)(arc.raw(), i, KPID_METHOD, &mut pv_method.0);
                    let _ = (vtbl.get_property)(arc.raw(), i, KPID_SYMLINK, &mut pv_sym.0);
                }
                let raw_p = pv_path.as_string().unwrap_or_else(|| format!("item_{i}"));
                let norm = normalize_archive_path(&raw_p);
                if norm.is_empty() {
                    continue;
                }
                let is_dir = pv_dir.as_bool();
                let crc_opt = pv_crc.as_u64();
                let sym_target = pv_sym.as_string().unwrap_or_default();
                let entry = ArchiveEntry {
                    index: i,
                    name: entry_basename(&norm),
                    path: norm,
                    uncompressed_size: pv_size.as_u64().unwrap_or(0),
                    compressed_size: pv_pack.as_u64().unwrap_or(0),
                    crc32: crc_opt.unwrap_or(0) as u32,
                    has_crc: crc_opt.is_some() && !is_dir,
                    is_directory: is_dir,
                    is_encrypted: pv_enc.as_bool(),
                    is_symlink: !sym_target.is_empty(),
                    symlink_target: sym_target,
                    modified_time_unix: pv_mtime.as_unix_time(),
                    attributes: pv_attrib.as_u64().unwrap_or(0) as u32,
                    method: pv_method.as_string().unwrap_or_default(),
                    comment: String::new(),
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

            unsafe { let _ = (vtbl.close)(arc.raw()); }
            Ok((info, entries))
        }
        #[cfg(not(windows))]
        {
            let _ = (archive_path, format, password, password_cb);
            Err(EngineError::make(2300, "7-Zip COM backend requires Windows", ""))
        }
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
        #[cfg(windows)]
        {
            use win_com::*;
            let loaded = match self.loaded.as_ref() {
                Some(l) => l,
                None => return EngineError::make(2300, "7z.dll backend is not available", ""),
            };
            let (arc, _) = match loaded.open_in_archive(archive_path, format, &options.password, password_cb) {
                Ok(v) => v,
                Err(e) => return e,
            };
            let vtbl = unsafe { arc.vtbl::<IInArchiveVtbl>() };
            let mut indices: Vec<u32> = Vec::new();
            if !options.selected_paths.is_empty() {
                let mut count = 0u32;
                unsafe { (vtbl.get_number_of_items)(arc.raw(), &mut count) };
                for i in 0..count {
                    let mut pv = PropVarGuard::new();
                    unsafe { let _ = (vtbl.get_property)(arc.raw(), i, KPID_PATH, &mut pv.0); }
                    let p = normalize_archive_path(&pv.as_string().unwrap_or_default());
                    if matches_selection(&p, &options.selected_paths) {
                        indices.push(i);
                    }
                }
            }

            let guard = ExtractionGuard::new(Path::new(&options.destination_dir), options.security_limits.clone());
            let _ = fs::create_dir_all(guard.destination_root());
            let phys_size = fs::metadata(archive_path).map(|m| m.len()).unwrap_or(0);
            let ow_ptr = overwrite_cb.map(|cb| unsafe {
                std::mem::transmute::<OverwriteCallback<'_>, *const dyn Fn(&str, u64, u64) -> OverwriteDecision>(cb)
            });

            let mut cb = ExtractCallback::new(
                arc.raw(),
                archive_path.to_path_buf(),
                phys_size,
                options.password.clone(),
                password_cb,
                progress_cb,
                control,
                ExtractMode::Disk {
                    guard,
                    preserve_dirs: options.preserve_directory_structure,
                    preserve_timestamps: options.preserve_timestamps,
                    preserve_motw: options.security_limits.preserve_mark_of_the_web,
                    policy: options.overwrite_policy,
                    overwrite_cb: ow_ptr,
                },
            );

            let hr = unsafe {
                if indices.is_empty() {
                    (vtbl.extract)(arc.raw(), std::ptr::null(), u32::MAX, 0, (&mut *cb as *mut ExtractCallback<'_>) as *mut c_void)
                } else {
                    (vtbl.extract)(arc.raw(), indices.as_ptr(), indices.len() as u32, 0, (&mut *cb as *mut ExtractCallback<'_>) as *mut c_void)
                }
            };
            unsafe { let _ = (vtbl.close)(arc.raw()); }

            if !cb.security_err.ok() {
                return cb.security_err.clone();
            }
            if let Some(ctrl) = control {
                if ctrl.is_cancelled() {
                    return EngineError::make(4999, "Extraction cancelled by user", "");
                }
            }
            if cb.wrong_password {
                return EngineError::make(4011, "Incorrect archive password", "");
            }
            if hr != 0 || cb.op_failed {
                return EngineError::make(2310, "7-Zip COM extraction failed", format!("HRESULT=0x{hr:08X}"));
            }
            EngineError::success()
        }
        #[cfg(not(windows))]
        {
            let _ = (archive_path, format, options, progress_cb, password_cb, overwrite_cb, control);
            EngineError::make(2300, "7-Zip COM backend requires Windows", "")
        }
    }

    fn extract_entry_to_memory(
        &self,
        archive_path: &Path,
        format: ArchiveFormat,
        internal_path: &str,
        max_bytes: u64,
        password: &str,
        password_cb: Option<PasswordCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineResult<Vec<u8>> {
        #[cfg(windows)]
        {
            use win_com::*;
            let loaded = self.loaded.as_ref().ok_or_else(|| EngineError::make(2300, "7z.dll unavailable", ""))?;
            let (arc, _) = loaded.open_in_archive(archive_path, format, password, password_cb)?;
            let vtbl = unsafe { arc.vtbl::<IInArchiveVtbl>() };
            let want = normalize_archive_path(internal_path);
            let mut count = 0u32;
            unsafe { (vtbl.get_number_of_items)(arc.raw(), &mut count) };
            let mut found = None;
            for i in 0..count {
                let mut pv = PropVarGuard::new();
                unsafe { let _ = (vtbl.get_property)(arc.raw(), i, KPID_PATH, &mut pv.0); }
                if normalize_archive_path(&pv.as_string().unwrap_or_default()) == want {
                    found = Some(i);
                    break;
                }
            }
            let idx = match found {
                Some(i) => i,
                None => {
                    unsafe { let _ = (vtbl.close)(arc.raw()); }
                    return Err(EngineError::make(2315, "Entry not found in archive", internal_path));
                }
            };
            let mut cb = ExtractCallback::new(
                arc.raw(),
                archive_path.to_path_buf(),
                0,
                password.to_string(),
                password_cb,
                None,
                control,
                ExtractMode::Memory {
                    buf: Vec::new(),
                    max_bytes: max_bytes as usize,
                },
            );
            let hr = unsafe {
                (vtbl.extract)(arc.raw(), &idx, 1, 0, (&mut *cb as *mut ExtractCallback<'_>) as *mut c_void)
            };
            unsafe { let _ = (vtbl.close)(arc.raw()); }
            if hr != 0 || cb.op_failed {
                return Err(EngineError::make(2316, "Memory extraction failed", format!("HRESULT=0x{hr:08X}")));
            }
            if let ExtractMode::Memory { buf, .. } = cb.mode {
                Ok(buf)
            } else {
                Ok(Vec::new())
            }
        }
        #[cfg(not(windows))]
        {
            let _ = (archive_path, format, internal_path, max_bytes, password, password_cb, control);
            Err(EngineError::make(2300, "7-Zip COM backend requires Windows", ""))
        }
    }

    fn create(
        &self,
        inputs: &[PathBuf],
        options: &CreateOptions,
        progress_cb: Option<ProgressCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineError {
        if matches!(options.format, ArchiveFormat::Rar | ArchiveFormat::Rar5) {
            return EngineError::make(4003, "RAR/RAR5 creation is permanently disabled", "Proprietary format");
        }
        #[cfg(windows)]
        {
            use win_com::*;
            let loaded = match self.loaded.as_ref() {
                Some(l) => l,
                None => return EngineError::make(2300, "7z.dll backend is not available", ""),
            };
            let clsid = match loaded.handler_guid(options.format) {
                Some(g) => g,
                None => return EngineError::make(2330, "Format not supported for creation in 7z.dll", format!("{:?}", options.format)),
            };
            let base = if options.base_directory.is_empty() { None } else { Some(Path::new(&options.base_directory)) };
            let items = match collect_input_items(inputs, base) {
                Ok(i) => i,
                Err(e) => return e,
            };

            let mut raw_out: *mut c_void = std::ptr::null_mut();
            let hr = unsafe { (loaded.create_object)(&clsid, &iid_out_archive(), &mut raw_out) };
            if hr != 0 || raw_out.is_null() {
                return EngineError::make(2331, "Failed instantiating 7-Zip IOutArchive", format!("HRESULT=0x{hr:08X}"));
            }
            let out_arc = ComPtr::new(raw_out);
            set_out_properties(&out_arc, options);

            let out_path = PathBuf::from(&options.output_path);
            let split_temp = if options.split_volume_bytes > 0 {
                match crate::security::ScopedTempDir::new("split_create") {
                    Ok(t) => Some(t),
                    Err(e) => return e,
                }
            } else {
                None
            };
            let target_write_path = if let Some(ref td) = split_temp {
                td.path().join(out_path.file_name().unwrap_or_else(|| std::ffi::OsStr::new("archive.7z")))
            } else {
                out_path.clone()
            };

            let mut upd_cb = UpdateCallback::new(
                &items,
                target_write_path.clone(),
                0,
                options.password.clone(),
                progress_cb,
                control,
            );

            let out_stream = match FileOutStream::create(&target_write_path) {
                Ok(s) => s,
                Err(e) => return EngineError::make(2332, "Failed creating output archive file", e.to_string()),
            };

            let upd_hr = unsafe {
                (out_arc.vtbl::<IOutArchiveVtbl>().update_items)(
                    out_arc.raw(),
                    out_stream.raw(),
                    items.len() as u32,
                    (&mut *upd_cb as *mut UpdateCallback<'_>) as *mut c_void,
                )
            };
            drop(out_stream);

            if let Some(ctrl) = control {
                if ctrl.is_cancelled() {
                    let _ = fs::remove_file(&target_write_path);
                    return EngineError::make(4999, "Compression cancelled by user", "");
                }
            }
            if upd_hr != 0 {
                return EngineError::make(2333, "7-Zip COM archive creation failed", format!("HRESULT=0x{upd_hr:08X}"));
            }

            // If split_volume_bytes > 0, split the finalized archive cleanly into .001, .002, ...
            if options.split_volume_bytes > 0 {
                if let Some(parent) = out_path.parent() {
                    if !parent.as_os_str().is_empty() {
                        let _ = fs::create_dir_all(parent);
                    }
                }
                let mut src = match File::open(&target_write_path) {
                    Ok(f) => f,
                    Err(e) => return EngineError::make(2334, "Failed reopening archive for volume split", e.to_string()),
                };
                let mut vol_idx = 1u32;
                let mut buf = vec![0u8; 256 * 1024];
                loop {
                    let mut rem = options.split_volume_bytes;
                    let mut vol_file: Option<BufWriter<File>> = None;
                    while rem > 0 {
                        let want = (rem as usize).min(buf.len());
                        let n = match src.read(&mut buf[..want]) {
                            Ok(0) => break,
                            Ok(n) => n,
                            Err(e) => return EngineError::make(2335, "Read error splitting volumes", e.to_string()),
                        };
                        if vol_file.is_none() {
                            let vp = PathBuf::from(format!("{}.{:03}", out_path.display(), vol_idx));
                            let f = match File::create(&vp) {
                                Ok(f) => f,
                                Err(e) => return EngineError::make(2336, "Failed creating split volume", e.to_string()),
                            };
                            vol_file = Some(BufWriter::with_capacity(256 * 1024, f));
                        }
                        if let Some(ref mut w) = vol_file {
                            if let Err(e) = w.write_all(&buf[..n]) {
                                return EngineError::make(2337, "Write error splitting volumes", e.to_string());
                            }
                        }
                        rem -= n as u64;
                    }
                    if let Some(mut w) = vol_file {
                        let _ = w.flush();
                        vol_idx += 1;
                    } else {
                        break;
                    }
                }
            }
            EngineError::success()
        }
        #[cfg(not(windows))]
        {
            let _ = (inputs, options, progress_cb, control);
            EngineError::make(2300, "7-Zip COM backend requires Windows", "")
        }
    }

    fn test(
        &self,
        archive_path: &Path,
        format: ArchiveFormat,
        password: &str,
        password_cb: Option<PasswordCallback<'_>>,
        progress_cb: Option<ProgressCallback<'_>>,
        control: Option<&OperationControl>,
    ) -> EngineResult<TestReport> {
        #[cfg(windows)]
        {
            use win_com::*;
            let loaded = self.loaded.as_ref().ok_or_else(|| EngineError::make(2300, "7z.dll unavailable", ""))?;
            let (arc, _) = loaded.open_in_archive(archive_path, format, password, password_cb)?;
            let vtbl = unsafe { arc.vtbl::<IInArchiveVtbl>() };
            let mut cb = ExtractCallback::new(
                arc.raw(),
                archive_path.to_path_buf(),
                0,
                password.to_string(),
                password_cb,
                progress_cb,
                control,
                ExtractMode::Test {
                    report: TestReport {
                        backend_name: self.name().into(),
                        ..Default::default()
                    },
                },
            );
            let hr = unsafe {
                (vtbl.extract)(arc.raw(), std::ptr::null(), u32::MAX, 1, (&mut *cb as *mut ExtractCallback<'_>) as *mut c_void)
            };
            unsafe { let _ = (vtbl.close)(arc.raw()); }
            if let ExtractMode::Test { mut report } = cb.mode {
                report.passed = hr == 0 && !cb.op_failed && !cb.wrong_password && report.entries_failed == 0;
                if cb.wrong_password {
                    report.errors.push("Incorrect password".into());
                } else if hr != 0 && report.errors.is_empty() {
                    report.errors.push(format!("7-Zip test failed (HRESULT=0x{hr:08X})"));
                }
                Ok(report)
            } else {
                Err(EngineError::make(2340, "Unexpected test state", ""))
            }
        }
        #[cfg(not(windows))]
        {
            let _ = (archive_path, format, password, password_cb, progress_cb, control);
            Err(EngineError::make(2300, "7-Zip COM backend requires Windows", ""))
        }
    }
}
