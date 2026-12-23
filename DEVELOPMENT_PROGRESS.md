# CatoRAR — Development Progress & Verification Log

All results below are directly observed and verified on Windows 10 x64 (`10.0.19045.0`, `AMD64`) using MSVC `19.52.37032.0` (Visual Studio Community 2026), CMake `4.4.4`, Ninja `1.13.2`, Qt `6.8.3` (`msvc2022_64`), and Inno Setup `6.7.3`.

## Phase Summary

| Phase | Status | Verified Deliverables |
|---|---|---|
| **Phase 1 — Environment, Reference RE & Architecture** | Complete | Audited workspace (`winrar-x64-723.exe` unmodified, installed `WinRAR.exe` & `7-Zip 26.06`). Produced REA CLI + Ghidra 12.2 + Rizin read-only analysis in `research/winrar/` and `research/7zip/`. Installed Qt 6.8.3, Inno Setup 6.7.3, and `vcpkg` libraries (`libarchive 3.8.9`, `zlib 1.4`, `zstd 1.6.0`, `liblzma 5.8.5`, `bzip2 1.0.8`, `lz4 1.11.1`, `gtest 1.18.0`). |
| **Phase 2 — Archive Engine & Security** | Complete | Implemented `catorar_core`: `FormatDetector`, `FormatCapabilities`, `Hasher` (zlib CRC32 + Windows CNG SHA-256), `ExtractionGuard`, `LibArchiveBackend`, `SevenZipBackend` (safe COM `7z.dll` loader), and unified `ArchiveEngine`. |
| **Phase 3 — Modern Qt 6 Fluent GUI** | Complete | Built `ThemeManager` (Dark/Light/System + custom accent + Mica fallback), `MainWindow`, `NavigationSidebar`, `HomeDashboardWidget`, `BrowserTabWidget` (5 view modes, Archive + Local Folder modes), `ArchiveListModel`, `PreviewPanel`, `CreateArchiveDialog`, `ExtractDialog`, `ProgressDialog`, and `SettingsDialog`. |
| **Phase 4 — Advanced Archive Features** | Complete | Implemented password protection (AES-256, ZipCrypto, 7Z header encryption, DPAPI helper, CSPRNG generator), multi-volume 7Z create/extract, verified-rebuild add/delete/rename, integrity testing, duplicate finder, archive search, safe preview, hash verification, conversion, and real benchmarking. |
| **Phase 5 — Windows Integration & Localization** | Complete | Implemented per-user HKCU Explorer context menu toggles, non-intrusive OpenWith/RegisteredApplications file associations, native COM shell extension (`CatoRARShellExt.dll`), DWM dark titlebar/Mica, `SetThreadExecutionState` power guard, and English + Bangla (`catorar_en.qm`, `catorar_bn.qm`) translations. |
| **Phase 6 — Performance, Security & QA** | Complete | 12/12 GoogleTest unit, security, and integration tests pass in both **Debug** (`0.37s`) and **Release** (`0.57s`). Live `CatoRAR.exe --smoke-test` exits `0`. Independent 7-Zip 26.06 verified CatoRAR-generated ZIP (with Bangla Unicode filenames) and AES-256 header-encrypted 7Z archives (`Everything is Ok`). |
| **Phase 7 — Production Release Packaging** | Complete | Deployed Qt 6 + codec DLLs + `7z.dll` + translations; built `dist/CatoRAR-Setup-x64.exe` and `dist/CatoRAR-Portable-x64.zip`. |

## Measured Release x64 Performance

Measured via `dist\stage-x64\catorar-cli.exe benchmark` (16 MiB deterministic structured dataset):

| Algorithm | Threads | Compress | Decompress | Ratio |
|---|---:|---:|---:|---:|
| Zstandard (Level 3) | 16 | **1,002 MB/s** | **5,678 MB/s** | 30.6% |
| Deflate / zlib (Level 6) | 1 | **124 MB/s** | **1,067 MB/s** | 31.5% |
| LZMA2 / XZ (Level 3) | 16 | **35 MB/s** | **103 MB/s** | 30.5% |

- **GUI startup & memory (`v1.0.1`, compact LTCG Release)**: `178 ms` to first interactive window, `16.4 MB` private memory (`46 MB` working set); `CatoRAR.exe --smoke-test` exits `0`.

## Verified Release Artifact Checksums (`v1.0.2`)

| Artifact | Size (Bytes) | SHA-256 |
|---|---:|---|
| `dist\stage-x64\CatoRAR.exe` | `1,138,176` | `CDBA4288382B2368AA18472362C7B2F17C1450EC2F0275B1D5B711E81C1C6F74` |
| `dist\stage-x64\catorar-cli.exe` | `460,800` | `0FBC14003F18E160FFEBC78209836F45D2E61E7DE0D3F8526150B7EC133394F6` |
| `dist\stage-x64\CatoRARShellExt.dll` | `47,104` | `D900BE3956277530F0BB8DF1269A9EB446591AB46DAAED23756789E4298E85BE` |
| `dist\CatoRAR-Setup-x64.exe` | `11,436,463` | `A983767D343D8DE08D1F1BE04D739119E27B07B078572FA7336CB4C06EA69A4C` |
| `dist\CatoRAR-Portable-x64.zip` | `13,312,424` | `8E6FEBBECF997F72C1D06D672E655520E6DE1AA15A243EAE32444274A1ECF58A` |
