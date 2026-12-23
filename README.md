<div align="center">

<img src="assets/branding/catorar-logo.svg" alt="CatoRAR Logo" width="120" height="120" />

# CatoRAR

**Modern, Security-First Native Archive Manager for Windows 10 & Windows 11 (x64)**

[![Release](https://img.shields.io/github/v/release/cathaxor/CatoRAR?style=for-the-badge&color=3B82F6&label=Release)](https://github.com/cathaxor/CatoRAR/releases/latest)
[![Platform](https://img.shields.io/badge/Platform-Windows%2010%20%2F%2011%20x64-0B1120?style=for-the-badge&logo=windows11&logoColor=3B82F6)](#downloads)
[![Stack](https://img.shields.io/badge/Built%20With-C%2B%2B20%20%2B%20Qt%206-152036?style=for-the-badge&logo=qt&logoColor=22C55E)](#architecture)
[![License](https://img.shields.io/badge/License-MIT-22C55E?style=for-the-badge)](LICENSE)
[![Languages](https://img.shields.io/badge/UI-English%20%7C%20%E0%A6%AC%E0%A6%BE%E0%A6%82%E0%A6%B2%E0%A6%BE-3B82F6?style=for-the-badge)](#localization)

*Combining the practical power of classic Windows archive managers with a redesigned Fluent-inspired desktop UI, browser-style tabs, hardened archive extraction, Explorer integration, and a shared CLI.*

[Downloads](#downloads) •
[Screenshots](#screenshots) •
[Features](#highlights) •
[Supported Formats](#supported-formats) •
[CLI Companion](#command-line-interface-catorar-cli) •
[Security](#security--binary-hardening) •
[Benchmarks](#measured-performance) •
[Build from Source](#building-from-source)

</div>

---

## Screenshots

<div align="center">

**Home Dashboard — Sapphire Blue Theme**
<img src="docs/screenshots/home-dashboard-dark.png" alt="CatoRAR Home Dashboard" width="96%" />

<br/><br/>

**Multi-Tab Archive Browser — Native File Icons, Compression Ratios & Safe Preview Panel**
<img src="docs/screenshots/archive-browser-dark.png" alt="CatoRAR Archive Browser" width="96%" />

</div>

---

## Downloads

Get the latest Windows x64 binaries from the [**GitHub Releases**](https://github.com/cathaxor/CatoRAR/releases/latest) page:

| Edition | Download | Size | Description |
|---|---|---:|---|
| **Windows Installer** | [`CatoRAR-Setup-x64.exe`](https://github.com/cathaxor/CatoRAR/releases/download/v1.0.2/CatoRAR-Setup-x64.exe) | 11.4 MB | Guided setup with optional Explorer context menu, non-destructive OpenWith associations, and optional user `PATH` for `catorar-cli.exe` |
| **Portable Edition** | [`CatoRAR-Portable-x64.zip`](https://github.com/cathaxor/CatoRAR/releases/download/v1.0.2/CatoRAR-Portable-x64.zip) | 13.3 MB | Extract and run anywhere — includes `portable.flag` so settings stay local with zero persistent registry writes unless opted in |
| **Checksums** | [`SHA256SUMS.txt`](https://github.com/cathaxor/CatoRAR/releases/download/v1.0.2/SHA256SUMS.txt) | 181 B | Official SHA-256 verification manifest |

<details>
<summary>Verify download integrity (PowerShell)</summary>

```powershell
Get-FileHash .\CatoRAR-Setup-x64.exe -Algorithm SHA256
Get-FileHash .\CatoRAR-Portable-x64.zip -Algorithm SHA256
```

- `CatoRAR-Setup-x64.exe`: `a983767d343d8de08d1f1be04d739119e27b07b078572fa7336cb4c06ea69a4c`
- `CatoRAR-Portable-x64.zip`: `8e6febbecf997f72c1d06d672e655520e6de1aa15a243eae32444274a1ecf58a`

</details>

> [!NOTE]
> Release binaries are currently **unsigned** (no Authenticode code-signing certificate was used), so Windows SmartScreen may show a warning on first run. No ads, no telemetry, no Electron/WebView bloat, and no unnecessary network requests.

---

## Highlights

<table>
<tr>
<td width="50%" valign="top">

### Native Fluent-Inspired Desktop UI
- **Pure C++20 & Qt 6.8.3 Widgets** — instant startup (`~178 ms` to first interactive window), ultra-low idle RAM (`~16.4 MB` private), zero Chromium/Electron overhead.
- **Sapphire Dark & Arctic Light Blue Themes** with customizable accent colors (`#3B82F6` default), Windows 11 Mica backdrop (with graceful Windows 10 fallback), GPU-composited window fade-in, smooth 60 FPS wheel scrolling, sliding panels, HiDPI `PerMonitorV2`, and `longPathAware`.
- **Browser-Style Multi-Tab Workflow** (`Ctrl+T`, `Ctrl+W`, `Ctrl+Shift+T`, middle-click close, tab duplication) supporting multiple archives and local folders side by side.
- **5 File Browser Views** (Details, List, Small Icons, Large Icons, Grid), collapsible sidebar, breadcrumb navigation, live filtering, and native Windows system file icons.

</td>
<td width="50%" valign="top">

### Dual Engine & Full Archive Toolset
- **7-Zip COM Backend** (`7z.dll` 26.06, LGPL-2.1 dynamically loaded) + **libarchive 3.8.9** (`zlib`, `zstd`, `liblzma`, `bzip2`, `lz4`).
- **Magic-Byte Format Detection** — detects real archive formats regardless of file extensions, with capability-gated UI controls.
- **Complete Workflow**: Create, extract, test integrity, convert formats, search inside archives, detect duplicates, modify entries (verified rebuild), calculate CRC32/SHA-256, and benchmark.
- **Safe In-Memory Preview Panel** for plain text, source code, JSON, XML, Markdown, images, hex view, and file hashes — **never auto-executes archive contents**.

</td>
</tr>
<tr>
<td width="50%" valign="top">

### Encryption & Credential Safety
- **7Z AES-256** with optional **encrypted filenames/headers**, **ZIP AES-256**, and legacy ZipCrypto compatibility.
- Cryptographically secure password generator via Windows CNG (`BCryptGenRandom`) and real-time password strength indicator.
- Passwords are never logged or saved in plaintext; opt-in secret storage uses **Windows DPAPI** (`CryptProtectData`) with `SecureZeroMemory` cleanup.

</td>
<td width="50%" valign="top">

### Windows Integration & Shared CLI
- Toggleable **Windows Explorer context menus** (per-user HKCU verbs + native COM `CatoRARShellExt.dll`) and non-destructive OpenWith registration — never hijacks your default apps.
- Full **`catorar-cli.exe`** companion sharing the exact same `catorar_core` archive engine with `--json` output, Unicode paths, masked password prompts, and predictable exit codes.
- **English & বাংলা (Bangla)** UI localization via Qt Linguist `.qm` files.

</td>
</tr>
</table>

---

## Supported Formats

| Capability | Formats |
|---|---|
| **Create & Update** | `ZIP` (UTF-8, AES-256/ZipCrypto), `7Z` (LZMA2/LZMA/PPMd/BZip2/Deflate, Solid, Multi-Volume, AES-256 + Encrypted Headers), `TAR`, `TAR.GZ`, `TAR.BZ2`, `TAR.XZ`, `TAR.ZST` |
| **Single-Stream Create** | `GZ`, `BZ2`, `XZ`, `ZST`, `LZ4`, `WIM` |
| **Open, Browse, Test & Extract** | All formats above **plus** `RAR`, `RAR5` (including multi-volume `.part1.rar`/`.r00`), `ZIPX`, `ISO`, `UDF`, `CAB`, `ARJ`, `LZH`, `LHA`, `CPIO`, `RPM`, `DEB`, `XAR`, `DMG`, `VHD`, `VHDX`, `APK`, `JAR`, `WAR`, `EAR`, and PE SFX inspection |

> [!IMPORTANT]
> **RAR / RAR5 creation is intentionally disabled** because the RAR compression algorithm is proprietary. CatoRAR supports RAR and RAR5 opening, browsing, integrity testing, and extraction via LGPL-2.1 `7z.dll` (subject to the unRAR decompression-only license). See [FEATURE_MATRIX.md](FEATURE_MATRIX.md) and [KNOWN_LIMITATIONS.md](KNOWN_LIMITATIONS.md) for the complete matrix.

---

## Command-Line Interface (`catorar-cli`)

`catorar-cli.exe` shares the same `catorar_core` engine and security guard as the desktop GUI:

```powershell
# Create an AES-256 encrypted 7Z archive with encrypted headers and post-creation verification
catorar-cli add backup.7z .\Documents --encrypt aes256 --encrypt-headers --test-after

# Create a fast multithreaded TAR.ZST archive
catorar-cli add release.tar.zst .\src --level 5

# Extract a RAR/RAR5 or ZIP archive safely (Zip Slip & archive-bomb protected)
catorar-cli extract archive.rar --output C:\Extracted

# List archive entries as structured JSON (ideal for scripting)
catorar-cli list archive.zip --json

# Verify archive integrity, inspect metadata, or convert formats
catorar-cli test archive.7z
catorar-cli info archive.rar
catorar-cli convert old.zip modern.7z --test-after

# Compute CRC32 + SHA-256 checksums or run the built-in compression benchmark
catorar-cli hash .\CatoRAR.exe
catorar-cli benchmark
catorar-cli formats
```

---

## Security & Binary Hardening

Every file extracted by either `SevenZipBackend` or `LibArchiveBackend` passes through [`ExtractionGuard`](src/security/ExtractionGuard.cpp) **before** any output file handle is opened:

- **Path & Filesystem Defenses**: Blocks Zip Slip (`..`), absolute/drive/UNC paths, NTFS Alternate Data Streams (`:`), Windows reserved DOS device names (`CON`, `NUL`, `COM1`–`LPT9`), invalid trailing dots/spaces, and symlink/junction (`FILE_ATTRIBUTE_REPARSE_POINT`) attacks.
- **Archive-Bomb Budgets**: Enforces entry count (`500,000`), single-file (`16 GiB`), total extraction (`32 GiB`), and compression-ratio (`250:1`) ceilings.
- **Mark-of-the-Web & Process Hygiene**: Propagates `:Zone.Identifier` ADS from downloaded archives, hardens DLL search paths (`SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS)`), and uses RAII temporary directory cleanup.
- **Hardened Release Binaries** (verified via REA CLI `inspect-binary-hardening`):

| Binary | ASLR | High-Entropy 64-bit ASLR | DEP / NX | Control Flow Guard (CFG) |
|---|:---:|:---:|:---:|:---:|
| `CatoRAR.exe` | Enabled | Enabled | Enabled | Enabled & Instrumented |
| `catorar-cli.exe` | Enabled | Enabled | Enabled | Enabled & Instrumented |
| `CatoRARShellExt.dll` | Enabled | Enabled | Enabled | Enabled & Instrumented |

See [SECURITY_AUDIT.md](SECURITY_AUDIT.md) for the full verification report.

---

## Measured Performance

Directly measured on Windows x64 via `catorar-cli.exe benchmark` (16 MiB structured dataset, Release `/O2 /guard:cf`):

| Algorithm | Threads | Compress Speed | Decompress Speed | Ratio |
|---|---:|---:|---:|---:|
| **Zstandard** (Level 3) | 16 | **1,002 MB/s** | **5,678 MB/s** | 30.6% |
| **Deflate / zlib** (Level 6) | 1 | **124 MB/s** | **1,067 MB/s** | 31.5% |
| **LZMA2 / XZ** (Level 3) | 16 | **35 MB/s** | **103 MB/s** | 30.5% |

- **Automated QA Suite**: 12/12 GoogleTest unit, security, and integration tests pass in both Debug and Release x64 (including Bangla UTF-8 filenames, Zip Slip exploit blocking, AES-256 encrypted headers, multi-volume 7Z, DPAPI round-trip, and independent 7-Zip 26.06 cross-verification).

---

## Architecture

```mermaid
flowchart LR
    GUI["CatoRAR.exe\n(Qt 6 Fluent GUI)"] --> Engine["ArchiveEngine\n(catorar_core)"]
    CLI["catorar-cli.exe\n(CLI Companion)"] --> Engine
    Shell["CatoRARShellExt.dll\n(Explorer COM Shell)"] --> GUI

    Engine --> Detector["FormatDetector\n& Capabilities"]
    Engine --> Guard["ExtractionGuard\n(Zip Slip / Bomb / MotW)"]
    Engine --> B7Z["SevenZipBackend\n(Dynamic COM 7z.dll)"]
    Engine --> BLA["LibArchiveBackend\n(zlib, zstd, lzma, bz2, lz4)"]
    Engine --> Win["WindowsPlatform\n(CNG, DPAPI, DWM Mica, HKCU)"]
```

<details>
<summary>Project Structure</summary>

```text
CatoRAR/
├── assets/                 # Original SVG/PNG/ICO branding, 29 Fluent icons, EN & BN translations
├── docs/screenshots/       # Verified desktop application screenshots
├── packaging/              # Inno Setup 6 installer script (CatoRAR.iss) & Release staging script
├── research/               # Read-only reference architecture notes (WinRAR & 7-Zip)
├── scripts/                # Asset & icon generator script
├── src/
│   ├── app/                # Entry point, Win32 version resources & HiDPI/longPath manifest
│   ├── archive/            # ArchiveEngine + SevenZipBackend (COM) + LibArchiveBackend
│   ├── cli/                # Shared-engine CLI companion (catorar-cli.exe)
│   ├── core/               # FormatDetector, FormatCapabilities, CNG/zlib Hasher, Logger
│   ├── integration/        # Windows Explorer COM IContextMenu DLL (CatoRARShellExt.dll)
│   ├── operations/         # Background threaded worker with progress & cancellation
│   ├── platform/windows/   # DWM Mica/dark titlebar, PowerExecutionGuard, HKCU shell verbs
│   ├── preview/            # Safe in-memory preview engine (text, code, image, hex, hash)
│   ├── security/           # ExtractionGuard (Zip Slip, ADS, symlinks, archive bombs, MotW)
│   ├── settings/           # Portable/AppData settings, profiles & Windows DPAPI wrapper
│   └── ui/                 # Fluent ThemeManager, MainWindow, Sidebar, Tabs, Models & Dialogs
└── tests/                  # GoogleTest unit, security & integration test suites
```

</details>

---

## Localization

CatoRAR uses Qt Linguist (`.ts` → `.qm`) for full Unicode localization:
- **English (`en`)** — complete UI & dialogs (`assets/translations/catorar_en.ts`)
- **বাংলা / Bangla (`bn`)** — core interface & Bangla Unicode filename support (`assets/translations/catorar_bn.ts`)

---

## Building from Source

Prerequisites: **Windows 10/11 x64**, **Visual Studio 2022/2026 (MSVC C++20 + bundled vcpkg)**, **CMake 3.26+**, **Ninja**, **Qt 6.8.3+ (`msvc2022_64`)**, and **Inno Setup 6** (for installer packaging).

```powershell
# 1. Install C++ dependencies via vcpkg
vcpkg install --triplet x64-windows --x-install-root=".\build\vcpkg_installed"

# 2. Configure & build Release x64 (from x64 Native Tools Command Prompt)
cmake -S . -B build\release -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_PREFIX_PATH=C:/Qt/6.8.3/msvc2022_64 `
  -DCMAKE_TOOLCHAIN_FILE="<vcpkg-root>/scripts/buildsystems/vcpkg.cmake" `
  -DVCPKG_MANIFEST_INSTALL=OFF -DVCPKG_INSTALLED_DIR="$PWD\build\vcpkg_installed"
cmake --build build\release --parallel

# 3. Run automated tests
ctest --test-dir build\release --output-on-failure
```

For full step-by-step instructions (including `windeployqt` deployment and installer generation), see [BUILD_INSTRUCTIONS.md](BUILD_INSTRUCTIONS.md).

---

## Documentation

| Document | Description |
|---|---|
| [FEATURE_MATRIX.md](FEATURE_MATRIX.md) | Complete archive format & feature capability matrix |
| [SECURITY_AUDIT.md](SECURITY_AUDIT.md) | Extraction security controls & binary hardening verification |
| [DEVELOPMENT_PROGRESS.md](DEVELOPMENT_PROGRESS.md) | Phase verification log, benchmarks & artifact checksums |
| [BUILD_INSTRUCTIONS.md](BUILD_INSTRUCTIONS.md) | Detailed Windows x64 build, test & packaging guide |
| [KNOWN_LIMITATIONS.md](KNOWN_LIMITATIONS.md) | Transparent scope boundaries & unsupported features |
| [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) | Open-source dependencies & license attributions |
| [research/winrar/ARCHITECTURE_ANALYSIS.md](research/winrar/ARCHITECTURE_ANALYSIS.md) | Read-only static behavioral reference notes (WinRAR) |
| [research/7zip/ARCHITECTURE_ANALYSIS.md](research/7zip/ARCHITECTURE_ANALYSIS.md) | Read-only static behavioral reference notes (7-Zip) |

---

## License & Author

- **License**: Released under the [MIT License](LICENSE). Third-party open-source library licenses (Qt 6 LGPL-3.0, 7-Zip `7z.dll` LGPL-2.1 with unRAR decompression-only notice, libarchive, zlib, Zstandard, liblzma, bzip2, LZ4) are preserved in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
- **Developer**: **CatHaxor** — [https://cathaxor.com](https://cathaxor.com) • [@cathaxor](https://github.com/cathaxor)
