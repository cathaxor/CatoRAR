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

## Verified Release Artifact Checksums (`v2.0.0` — Full Rust Backend)

| Artifact | Size (Bytes) | SHA-256 |
|---|---:|---|
| `dist\stage-x64\CatoRAR.exe` | `844,288` | `BFD05A504C7EBD2B3C6B66EB44863E37CAE778777291A11AE6212B87BE40A457` |
| `dist\stage-x64\catorar_engine.dll` | `2,237,440` | `D422F837B40FD2931F1BF76869492DB93FB8D784B48F68A472129FDDE1F2E4B6` |
| `dist\stage-x64\catorar-cli.exe` | `1,840,640` | `334C0BE91FE1FA7A639CD4286726A1223C8D2A5DFEA01DBDE9224892967DB863` |
| `dist\stage-x64\CatoRARShellExt.dll` | `47,104` | `2AB265A1EDF35F9297429E68F46A948A026F0824A27733B697DE3EBE909886C2` |
| `dist\CatoRAR-Setup-x64.exe` | `11,604,792` | `2DDA335F8FA7A0400FA11C57FB333B41B657B214A7E3B06252D6EF397A638022` |
| `dist\CatoRAR-Portable-x64.zip` | `13,921,604` | `FEBFE3DD2B9E6BEE6106DCDDE73E3CB802F7C9CAF73277936C4F88A679BD468A` |


## Release v2.1.0 — Minimal UI Redesign, Neon Cat Emblem & Zero-C++ Backend/Platform/Shell
- Replaced all remaining non-GUI C++ code with Rust:
  - `rust/catorar-shell-ext/` → pure Rust `CatoRARShellExt.dll` (`IShellExtInit`, `IContextMenu`, `IClassFactory`)
  - `rust/catorar-engine/src/platform.rs` & `logger.rs` → pure Rust Windows DWM/registry/shell integration and logger
  - Ported all 10 unit/security/platform/logger/integration tests into `rust/catorar-engine/tests/engine_tests.rs` and removed `vcpkg.json` & GoogleTest
- Integrated cropped anti-aliased Neon Cat Archive Icon across multi-res PNGs (`16..512`), `catorar.ico`, Qt resources, and Inno Setup.
- Redesigned UI into an ultra-minimal Obsidian Midnight (`#0B0D13`) & Minimal Light (`#F8F9FC`) desktop experience with flush sidebar, borderless file browser, contextual path bar, and Zen Home Dashboard.
- Verified `10/10` Rust tests via `ctest`, live GUI `--smoke-test`, 7-Zip 26.06 cross-verification, REA hardening, and final `v2.1.0` packages:
  - `CatoRAR-Setup-x64.exe` (`12,127,485 B`, SHA-256 `9631A928FA0914A466C1C914F0EFBEFF15780E02D455F5F2FC4C8FE79DB1CB9E`)
  - `CatoRAR-Portable-x64.zip` (`14,346,297 B`, SHA-256 `25D570EFAEFA3256493C58C7BDD444A55374D8DF7E5E65826DBE2162C11DB0AF`)
