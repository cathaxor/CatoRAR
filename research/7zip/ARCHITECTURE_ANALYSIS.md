# 7-Zip 26.06 x64 — Reference Architecture & Engine Study

> **Scope & Legal Notice**: Read-only static inspection of installed open-source 7-Zip 26.06 x64 binaries (`C:\Program Files\7-Zip\`) using REA CLI `7.1.0` and Rizin `0.9.1`. 7-Zip is licensed under LGPL-2.1 (with the RARlabs unRAR restriction on the unRAR codec inside `7z.dll`).

## 1. Analyzed Binaries & Evidence

| Binary | Size (Bytes) | Role | REA Evidence |
|---|---|---|---|
| `7zFM.exe` | `1,001,472` | 7-Zip File Manager (Win32 dual-pane GUI) | `7zfm_hardening.json`, `7zfm_imports_complete.json`, `7zfm_resources_complete.json` |
| `7z.exe` | `574,464` | Command-line interface sharing `7z.dll` | `7zexe_hardening.json` |
| `7zG.exe` | `722,432` | GUI progress/dialog worker invoked by shell extension | `7zg_hardening.json` |
| `7z.dll` | `1,897,984` | Modular COM-style format & codec engine | `7zdll_exports.json` (`ev_76f5086636b15818...`) |

## 2. Modular Engine Separation (`7z.dll` COM ABI)

`7z.dll` cleanly decouples all UI (`7zFM.exe`, `7zG.exe`) and CLI (`7z.exe`) frontends from archive format handlers and compression codecs via 15 exported C functions:

- `CreateObject(const GUID *clsID, const GUID *iid, void **outObject)` — instantiates `IInArchive` / `IOutArchive` format handlers
- `GetNumberOfFormats(UINT32 *numFormats)` & `GetHandlerProperty2(UInt32 index, PROPID propID, PROPVARIANT *value)` — runtime format & signature capability discovery (extensions, magic signatures, update/keep-name flags)
- `GetNumberOfMethods` / `GetMethodProperty` / `CreateDecoder` / `CreateEncoder` — codec enumeration (LZMA2, LZMA, PPMd, BZip2, Deflate, Deflate64, AES-256, etc.)
- `GetHashers` — built-in CRC32, CRC64, SHA-1, SHA-256, BLAKE2sp hashers
- `SetLargePageMode` — optional large-page allocation optimization for huge dictionaries

## 3. UI & Process Design Observations (`7zFM.exe`)

- Minimal dependencies: `KERNEL32` (106), `USER32` (88), `msvcrt` (34), `ADVAPI32` (21), `SHELL32` (11), `ole32` (11), `COMCTL32` (10), `OLEAUT32` (7), `comdlg32` (3), `GDI32` (1), plus delay-loaded `MPR.dll` (6 `WNet*` network share browsing APIs).
- Only `88` embedded resources (`20` dialogs, `43` string tables, `15` bitmaps, `4` icons).
- Separates heavy compression/extraction off the UI thread with explicit `IProgress` / `IArchiveExtractCallback` / `IArchiveUpdateCallback` progress & password callbacks, allowing responsive cancellation and accurate byte-level progress.

## 4. Architectural Lessons Applied to CatoRAR

1. **Shared Engine Core**: Both `CatoRAR.exe` (Qt 6 GUI) and `catorar-cli.exe` share one C++20 engine library (`catorar_core`).
2. **Dual Backend Strategy**:
   - **`LibArchiveBackend`** (`libarchive` + `zlib`, `zstd`, `liblzma`, `bzip2`, `lz4`, `openssl`): native cross-format streaming engine for ZIP, TAR, TAR.GZ, TAR.BZ2, TAR.XZ, TAR.ZST, GZ, BZ2, XZ, ZST, LZ4, ISO, CAB, CPIO, RPM, DEB, XAR, LHA, RAR/RAR5.
   - **`SevenZipBackend`** (safe `LOAD_LIBRARY_SEARCH_APPLICATION_DIR` COM binding to LGPL `7z.dll` when deployed alongside `CatoRAR.exe` / installed): full native 7Z creation/updating (LZMA2/LZMA/PPMd/BZip2/Deflate, solid blocks, dictionary/word size, multithreading, AES-256 + encrypted headers, multi-volume `.7z.001`), ZIP AES-256/Deflate64, RAR/RAR5 password & multi-volume extraction, WIM, DMG, VHD, VHDX, UDF, ARJ, LZH, APK/JAR/WAR/EAR, and SFX.
3. **Security Hardening**: Unlike 7-Zip's default build (which omits Control Flow Guard), CatoRAR compiles with `/guard:cf`, `/DYNAMICBASE`, `/HIGHENTROPYVA`, `/NXCOMPAT`, strict path-traversal / symlink / NTFS ADS / zip-bomb validation before every extracted write, and safe DLL search paths (`SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS)`).
