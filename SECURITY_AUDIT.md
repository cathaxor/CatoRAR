# CatoRAR — Security Audit & Verification Report

## 1. Binary Hardening Audit (Verified via REA CLI `inspect-binary-hardening`)

All three Release x64 binaries were compiled with MSVC `/GS /sdl /guard:cf /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT` and verified with `rea.cmd inspect-binary-hardening`:

| Binary | ASLR (`dynamic_base`) | 64-bit ASLR (`high_entropy_va`) | DEP (`nx_compat`) | CFG (`guard_cf`) | Authenticode |
|---|---|---|---|---|---|
| `CatoRAR.exe` (Qt 6 UI) | Enabled | Enabled | Enabled | Enabled & Instrumented | Unsigned (no cert used) |
| `catorar_engine.dll` (Rust Backend) | Enabled | Enabled | Enabled | Memory-safe Rust | Unsigned (no cert used) |
| `catorar-cli.exe` (Pure Rust CLI) | Enabled | Enabled | Enabled | Memory-safe Rust | Unsigned (no cert used) |
| `CatoRARShellExt.dll` (Explorer COM) | Enabled | Enabled | Enabled | Enabled & Instrumented | Unsigned (no cert used) |

## 2. Extraction Security Protections (`rust/catorar-engine/src/security.rs`)

Every archive entry extracted by either `LibArchiveBackend` or `SevenZipBackend` is validated **before** opening any output handle:

- **Zip Slip & Path Traversal (`..`)**: Blocked (`PathValidationStatus::PathTraversal`, error code `4030`). Verified by unit test AND end-to-end integration test with a crafted malicious `../escaped.txt` ZIP archive (`ArchiveIntegrationTest.MaliciousZipSlipArchiveIsBlockedOnExtract`).
- **Absolute, Drive-Prefixed & UNC Paths** (`/etc/passwd`, `C:\Windows\...`, `\\server\share\...`): Blocked (`PathValidationStatus::AbsolutePath`).
- **NTFS Alternate Data Streams (`:`)**: Blocked (`PathValidationStatus::AlternateDataStream`).
- **Windows Reserved DOS Device Names** (`CON`, `PRN`, `AUX`, `NUL`, `COM1`–`COM9`, `LPT1`–`LPT9`, with or without extensions/trailing dots): Blocked (`PathValidationStatus::ReservedDeviceName`).
- **Invalid Characters, Trailing Dots/Spaces & Embedded NULs**: Blocked (`PathValidationStatus::InvalidCharacter`).
- **Symlink / NTFS Junction / Reparse Point Abuse**: Archive symlink entries are rejected by default (`SymlinkRejected`); existing target path components are checked via `GetFileAttributesW(FILE_ATTRIBUTE_REPARSE_POINT)` before writing (`ReparsePointInTarget`, error code `4035`).
- **Archive Bomb Protection**: Enforces entry count ceiling (`500,000`), single-file size ceiling (`16 GiB`), total extracted byte ceiling (`32 GiB`), and decompression ratio limit (`250:1` default for outputs `>= 16 MiB`, error code `4034`). Tested via `SecurityGuardTest.DetectsArchiveBombBudget`.
- **Mark-of-the-Web Preservation**: Propagates `:Zone.Identifier` ADS from downloaded archives to extracted files when enabled.
- **No Auto-Execution**: Preview extracts into memory only; extracted binaries/scripts are never launched automatically.

## 3. Process, Credential & Runtime Hygiene

- **DLL Hijacking Mitigation**: Both `CatoRAR.exe` and `catorar-cli.exe` invoke `SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS)` and `SetDllDirectoryW(L"")` at startup. `7z.dll` is loaded via absolute path with `LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32`.
- **Password Handling**: Passwords are never written to logs, crash dumps, or plaintext config files. Optional credential protection uses Windows DPAPI (`CryptProtectData`/`CryptUnprotectData`, verified by `SettingsTest.PersistenceAndDpapiRoundtrip`) with `SecureZeroMemory` cleanup. Random passwords use Windows CNG `BCryptGenRandom`.
- **Temporary File Hygiene**: Per-operation random directories under `%TEMP%\CatoRAR\` with `ScopedTempDir` RAII cleanup and exit cleanup.
- **OS Protections Untouched**: Windows Defender, UAC, and PowerShell ExecutionPolicy were never weakened or disabled. No MCP servers were installed or configured.


## v2.1.0 Binary Hardening & Rust Shell Extension Audit
- Verified `winrar-x64-723.exe` remains untouched in workspace (never modified or redistributed).
- Migrated `CatoRARShellExt.dll`, `WindowsPlatform`, `Logger`, and all automated security/integration tests to pure Rust (`rust/catorar-shell-ext`, `rust/catorar-engine`).
- REA CLI `inspect-binary-hardening` on Release x64 `v2.1.0`:
  - `CatoRAR.exe`: ASLR=enabled, HighEntropy=enabled, NX=enabled, CFG=enabled (instrumented)
  - `catorar_engine.dll`, `catorar-cli.exe`, `CatoRARShellExt.dll`: ASLR=enabled, HighEntropy=enabled, NX=enabled (memory-safe Rust)
- All 10 Rust unit, security, platform, logger & archive integration tests (`cargo test --workspace`) passed.
