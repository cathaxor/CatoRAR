# CatoRAR — Advanced Windows Archive Manager

**Developer:** CatHaxor ([https://cathaxor.com](https://cathaxor.com))  
**Platform:** Native Windows 10 & Windows 11 (x64)  
**License:** MIT License (see [LICENSE](LICENSE) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md))

CatoRAR is a native C++20 / Qt 6 Widgets archive manager for Windows x64 combining practical multi-format archive management with a modern Fluent-inspired interface, browser-style tabs, safe previewing, security-first extraction, Windows Explorer integration, and a shared CLI companion (`catorar-cli.exe`).

## Highlights

- **Dual Native Archive Engine (`catorar_core`)**:
  - **7-Zip COM Backend (`7z.dll` 26.06, LGPL-2.1 dynamically loaded)**: 7Z (LZMA2, LZMA, PPMd, BZip2, Deflate, solid blocks, dictionary/word size, multithreading, AES-256 + encrypted headers, multi-volume `.7z.001`), ZIP (AES-256, ZipCrypto, Deflate/Deflate64/LZMA/BZip2), RAR & RAR5 extraction/testing, WIM, DMG, VHD, VHDX, UDF, ARJ, LZH, CAB, ISO, and SFX inspection.
  - **libarchive 3.8.9 Backend** (`zlib 1.4`, `zstd 1.6.0`, `liblzma 5.8.5`, `bzip2 1.0.8`, `lz4 1.11.1`): streaming TAR, TAR.GZ, TAR.BZ2, TAR.XZ, TAR.ZST, GZ, BZ2, XZ, ZST, LZ4, CPIO, RPM, DEB, XAR, and fallback format coverage.
  - **RAR/RAR5 creation is intentionally disabled** (proprietary compression algorithm).
- **Modern Windows 11 Fluent-Inspired UI**:
  - Dark (`#101218` / `#151821` / `#1C202A` / `#242936` / `#7C5CFC`) and Light themes, custom & Windows system accent colors, Windows 11 Mica backdrop with graceful Windows 10 fallback, HiDPI SVG vector icons, collapsible sidebar, browser-style tabs, 5 view modes, Home Dashboard, and safe internal Preview Panel (text, code, JSON, XML, Markdown, images, hex, CRC32/SHA-256).
- **Security-First Extraction**:
  - Protects against Zip Slip (`..`), absolute/UNC/drive paths, NTFS Alternate Data Streams (`:`), Windows reserved device names (`CON`, `NUL`, `COM1`..`LPT9`), symlinks/junctions, and archive bombs; preserves Mark-of-the-Web (`Zone.Identifier`); hardens DLL search paths; compiles with `/DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /guard:cf /GS`.
- **Localization**: English (`en`) and Bangla (`bn`) via Qt Linguist `.ts`/`.qm` translations.
- **CLI Companion (`catorar-cli.exe`)**: `add`, `extract`, `list`, `test`, `info`, `hash`, `convert`, `benchmark`, `formats` with `--json` and predictable exit codes.

## Quick Start

- **Installer**: Run `dist\CatoRAR-Setup-x64.exe`
- **Portable**: Extract `dist\CatoRAR-Portable-x64.zip` anywhere (contains `portable.flag` — settings stay beside `CatoRAR.exe` with no persistent registry writes unless explicitly enabled).
- **CLI Examples**:
  ```powershell
  catorar-cli add archive.7z file.txt --encrypt aes256 --encrypt-headers -p "MyPass" --test-after
  catorar-cli extract archive.rar --output C:\Extracted
  catorar-cli list archive.zip --json
  catorar-cli test archive.7z
  catorar-cli hash file.exe
  catorar-cli benchmark
  ```

## Documentation

- [DEVELOPMENT_PROGRESS.md](DEVELOPMENT_PROGRESS.md) — Verified phase completion log & measurements
- [FEATURE_MATRIX.md](FEATURE_MATRIX.md) — Format & feature capability matrix
- [SECURITY_AUDIT.md](SECURITY_AUDIT.md) — Extraction protections & binary hardening verification
- [BUILD_INSTRUCTIONS.md](BUILD_INSTRUCTIONS.md) — Building from source (Debug & Release x64)
- [KNOWN_LIMITATIONS.md](KNOWN_LIMITATIONS.md) — Honest boundaries & unsupported capabilities
- [research/winrar/ARCHITECTURE_ANALYSIS.md](research/winrar/ARCHITECTURE_ANALYSIS.md) & [research/7zip/ARCHITECTURE_ANALYSIS.md](research/7zip/ARCHITECTURE_ANALYSIS.md) — Reference binary static research
