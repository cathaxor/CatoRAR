# WinRAR 7.23 x64 — Static Reverse Engineering & Behavioral Architecture Study

> **Scope & Legal Notice**: Read-only static behavioral and structural analysis performed using REA CLI `7.1.0`, Ghidra `12.2`, and Rizin `0.9.1` on the provided/installed WinRAR 7.23 binaries solely to inform CatoRAR's independent, clean-room architecture. No licensing, trial, or activation logic was modified or bypassed; no proprietary code or binaries are copied or redistributed; RAR/RAR5 archive creation is intentionally omitted from CatoRAR.

## 1. Analyzed Targets & Provenance

| Artifact | Path | Size (Bytes) | SHA-256 | Role |
|---|---|---|---|---|
| `winrar-x64-723.exe` | Workspace root (`E:\catorar\winrar-x64-723.exe`, unmodified) | `3,849,112` | `F435B24D4C2C5342C4F7C0143EF358F0F425B7B8A0972DD34D9DCF94789E9C4D` | Self-extracting RAR5 installer (PE image + 3,326,336-byte RAR5 overlay + 21,016-byte Authenticode table) |
| `WinRAR.exe` | `C:\Program Files\WinRAR\WinRAR.exe` (read-only) | `3,364,888` | `AB727AEC2418A942A1ADF5295EFB9C676EEBA39D16F7C2443E3F873FE2DFCA14` | Primary x64 Windows GUI archive manager |
| `RarExt.dll` | `C:\Program Files\WinRAR\RarExt.dll` (read-only) | `685,584` | Observed via REA `ev_3894bd18197c590d...` | Windows Explorer COM shell extension |

All raw REA JSON evidence artifacts are retained in `research/winrar/evidence/`.

---

## 2. PE Headers, Sections & Hardening Posture

**Observed Evidence**: `winrar_hardening.json`, `winrar_load_config.json`, `winrar_certificates.json`, `winrar_sfx_overlay.json`, `winrar_ghidra_overview.json` (`ev_8c1002bdaabedfa5...`), `rz-bin -I/-S`.

- **Format & Architecture**: PE32+ (`AMD64`, 64-bit, little-endian), `ImageBase = 0x140000000`, Windows GUI subsystem (`OS/Subsystem Version 6.1`).
- **Compiler / Linker**: MSVC Linker `14.44`, compiled `2026-06-27 11:32:26 UTC` (PDB path recorded: `d:\Projects\WinRAR\build\winrar64\Release\WinRAR.pdb`).
- **Section Layout (10 Ghidra segments / 8 PE sections)**:
  - `.text` (`0x140001000`, `2,052,096` bytes, `R-X`): application code
  - `.rdata` (`0x1401f6000`, `344,064` bytes, `R--`): read-only tables, IAT, load config, strings
  - `.data` (`0x14024a000`, `360,448` bytes virtual / `45,568` raw, `RW-`): mutable globals
  - `.pdata` (`0x1402a2000`, `53,248` bytes, `R--`): `4,413` x64 unwind function ranges (`winrar_unwind_ranges.json`, `ev_38c1a8f921458998...`)
  - `.didat` (`0x1402af000`, `4,096` bytes, `RW-`): dedicated delay-load IAT section (`IMAGE_GUARD_DELAYLOAD_IAT_IN_ITS_OWN_SECTION`)
  - `.fptable` (`0x1402b0000`, `4,096` bytes, `RW-`)
  - `.rsrc` (`0x1402b1000`, `843,776` bytes, `R--`): `379` embedded resources
  - `.reloc` (`0x14037f000`, `8,192` bytes, `R--`, discardable)
- **Ghidra 12.2 Function & String Inventory**: `5,779` discovered procedures and `5,802` strings (`ev_8c1002bdaabedfa5...`; discovery coverage is provider-inventory bounded, not exhaustive).
- **Binary Hardening**:
  - `DYNAMIC_BASE` (ASLR): **Enabled**
  - `HIGH_ENTROPY_VA` (64-bit ASLR): **Enabled**
  - `NX_COMPAT` (DEP): **Enabled**
  - `GUARD_CF` + `IMAGE_GUARD_CF_INSTRUMENTED` + `CF_LONGJUMP_TABLE_PRESENT` + `CF_EXPORT_SUPPRESSION_INFO_PRESENT`: **Enabled**
  - Authenticode PKCS#7 present (`win.rar GmbH`, DigiCert Trusted G4 Code Signing RSA4096 SHA384; table presence observed, cryptographic chain not re-verified by REA).
  - **Takeaway for CatoRAR**: Compile Release binaries with `/DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /guard:cf /GS` and `/DELAYLOAD` where appropriate.

---

## 3. Embedded Resources & UI Architecture

**Observed Evidence**: `winrar_resources_complete.json` (`ev_a6c21077e0d500e5...`), `winrar_imports_complete.json`.

- **Resource Inventory (379 entries)**:
  - `111` custom `PNG` resources (toolbar/theme bitmaps rendered via `gdiplus.dll` + `AlphaBlend`)
  - `83` `RT_DIALOG` (type `5`) templates (`CreateDialogIndirectParamW` / `DialogBoxIndirectParamW`)
  - `120` `RT_STRING` (type `6`) string tables (localization via `rarlng.dll` / string tables)
  - `46` `RT_ICON` (type `3`) + `6` `RT_GROUP_ICON` (type `14`)
  - `6` `RT_ACCELERATOR` (type `9`) keyboard shortcut tables
  - `2` `RT_MENU` (type `4`), `2` `RT_CURSOR` (type `1`), `1` `RT_VERSION` (`16`), `1` `RT_MANIFEST` (`24`).
- **UI & Theme Architecture**:
  - Built directly on Win32 Common Controls (`COMCTL32.dll`, `USER32.dll`, `GDI32.dll`, `gdiplus.dll`, `UxTheme.dll`, `dwmapi.dll`).
  - Uses `DwmSetWindowAttribute` for Windows 10/11 dark title bar styling and `SetWindowTheme` for themed ListView/TreeView/StatusBar controls.
  - Disables RTTI (`/GR-`) on internal application classes; only standard CRT/STL/WIL exception types emit `.?AV*` RTTI records.
  - **Design Contrast for CatoRAR**: Rather than legacy Win32 `DialogBoxIndirectParamW` templates, CatoRAR uses **Qt 6 Widgets** with a custom Fluent-inspired design system, SVG vector icons, Windows `DwmSetWindowAttribute` (`DWMWA_USE_IMMERSIVE_DARK_MODE` + optional `DWMWA_SYSTEMBACKDROP_TYPE` Mica on Windows 11 with graceful Windows 10 fallback), browser-style tabs, and Model/View virtualization.

---

## 4. Windows API & Subsystem Behavioral Analysis

**Observed Evidence**: `winrar_imports_complete.json` (14 direct DLLs + 1 delay-loaded DLL `ADVAPI32.dll`).

| Subsystem | Observed Imported APIs | Behavioral Significance & CatoRAR Architectural Takeaway |
|---|---|---|
| **File Browser & Shell Navigation** | `SHGetFileInfoW`, `SHGetStockIconInfo`, `SHGetFolderPathW`, `SHGetDesktopFolder`, `StrCmpLogicalW`, `SHAutoComplete`, `AssocQueryStringW`, `SHAddToRecentDocs`, `SHChangeNotify` | Natural Explorer-order sorting (`StrCmpLogicalW`), native system file icons (`SHGetFileInfoW`), breadcrumb/address autocomplete, and Explorer change notifications (`SHChangeNotify`) after archive creation/extraction. |
| **Live Directory Refresh** | `FindFirstChangeNotificationW`, `FindCloseChangeNotification`, `GetDiskFreeSpaceW`, `GetCompressedFileSizeW` | Monitors active directory for external changes and checks free disk space before extracting large archives. |
| **Drag-and-Drop & Clipboard** | `RegisterDragDrop`, `DoDragDrop`, `RevokeDragDrop`, `OleSetClipboard`, `DragAcceptFiles`, `DragQueryFileW`, `DragFinish` | Full bidirectional OLE drag-and-drop (files from Explorer into archives, and archive entries dragged out to Explorer via temporary extraction). |
| **Concurrency, Progress & Power** | `CreateMutexExW`, `CreateSemaphoreExW`, `CreateEventW`, `CreateNamedPipeW`/`ConnectNamedPipe`, `SetThreadExecutionState`, `SetSuspendState` | Worker synchronization, single-instance/queue IPC via named pipes, preventing OS sleep during long operations (`SetThreadExecutionState`), and optional post-operation power actions. |
| **Security & NTFS Metadata** | Delay-loaded `ADVAPI32.dll`: `CryptGenRandom`, `GetFileSecurityW`/`SetFileSecurityW`, `AdjustTokenPrivileges`, `LsaOpenPolicy` | On-demand privilege elevation / security descriptor handling without pulling `ADVAPI32` eagerly at startup; cryptographic randomness for encryption salts/IVs. |
| **SFX Overlay Packaging** | `winrar_sfx_overlay.json`: PE ends at `0x7A800` (`501,760` bytes), followed immediately by a `3,326,336`-byte RAR5 archive | Self-extracting archives append a standard archive stream directly after the PE section payload, allowing archive readers to scan for magic signatures past the PE header. |

---

## 5. Windows Explorer Integration (`RarExt.dll` & `RarExtPackage.msix`)

**Observed Evidence**: `rarext_exports.json` (`ev_3894bd18197c590d...`), `rarext_imports.json` (`ev_1714a9ad4486f430...`), and installer inventory.

- `RarExt.dll` is a lightweight COM in-process server exporting only `DllCanUnloadNow` and `DllGetClassObject`.
- Imports `SHELL32.dll` (`DragQueryFileW`, `SHGetPathFromIDListW`, `ShellExecuteExW`), `COMCTL32.dll` (`CreatePropertySheetPageW`), `ole32.dll` (`CoCreateFreeThreadedMarshaler`, `ReleaseStgMedium`), and `ADVAPI32.dll` (registry configuration lookup).
- For Windows 11's modern context menu, WinRAR pairs `RarExt.dll` with a sparse MSIX package (`RarExtPackage.msix` + `Resources.pri` + unplated PNG assets) exposing `IExplorerCommand`.
- **CatoRAR Implementation Plan**: Implement clean, toggleable Windows 10/11 Explorer context menu registration via HKCU `Software\Classes` verb menus (`Open with CatoRAR`, `Add to archive...`, `Add to ZIP`, `Add to 7Z`, `Extract files...`, `Extract here`, `Extract to folder`, `Test archive`, `Calculate checksum`) plus a dedicated C++ COM shell extension / `IExplorerCommand` DLL (`CatoRARShellExt.dll`) and optional per-user file association registration (never forcibly hijacking user defaults).

---

## 6. Ghidra Pseudocode & Entry Observations

See `research/winrar/evidence/winrar_entry_decompile.json` (generated via `rea decompile WinRAR.exe entry --provider ghidra --json`) for the observed MSVC CRT startup trampoline (`__security_init_cookie` followed by `__scrt_common_main_seh`), confirming standard MSVC x64 CRT startup and `/GS` stack-cookie initialization prior to `wWinMain`. Note: decompiled output is static analysis inference, not original source code.
