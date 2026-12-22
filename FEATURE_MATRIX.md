# CatoRAR — Format & Feature Capability Matrix

Generated from `FormatCapabilities::all(true)` and verified against `catorar-cli.exe formats`.

## Archive Format Capabilities

| Format | Extensions | Open | Extract | Create | Update | Encrypt | Test | Multi-Vol Read | Multi-Vol Write | Backend |
|---|---|:-:|:-:|:-:|:-:|:-:|:-:|:-:|:-:|---|
| **ZIP** | `.zip` | Yes | Yes | Yes | Yes | AES-256 / ZipCrypto | Yes | Yes | Yes | 7-Zip / libarchive |
| **ZIPX** | `.zipx` | Yes | Yes | No | No | Read | Yes | Yes | No | 7-Zip / libarchive |
| **7Z** | `.7z` | Yes | Yes | Yes | Yes | AES-256 + Headers | Yes | Yes | Yes | 7-Zip / libarchive |
| **RAR (v4)** | `.rar` | Yes | Yes | **No** | No | Read | Yes | Yes | No | 7-Zip / libarchive |
| **RAR5** | `.rar` | Yes | Yes | **No** | No | Read | Yes | Yes | No | 7-Zip / libarchive |
| **TAR** | `.tar` | Yes | Yes | Yes | Yes | No | Yes | No | No | libarchive |
| **TAR.GZ** | `.tar.gz`, `.tgz` | Yes | Yes | Yes | Yes | No | Yes | No | No | libarchive |
| **TAR.BZ2** | `.tar.bz2`, `.tbz2` | Yes | Yes | Yes | Yes | No | Yes | No | No | libarchive |
| **TAR.XZ** | `.tar.xz`, `.txz` | Yes | Yes | Yes | Yes | No | Yes | No | No | libarchive |
| **TAR.ZST** | `.tar.zst`, `.tzst` | Yes | Yes | Yes | Yes | No | Yes | No | No | libarchive |
| **GZIP** | `.gz` | Yes | Yes | Yes | No | No | Yes | No | No | libarchive |
| **BZIP2** | `.bz2` | Yes | Yes | Yes | No | No | Yes | No | No | libarchive |
| **XZ** | `.xz` | Yes | Yes | Yes | No | No | Yes | No | No | libarchive |
| **Zstandard** | `.zst`, `.zstd` | Yes | Yes | Yes | No | No | Yes | No | No | libarchive |
| **LZ4** | `.lz4` | Yes | Yes | Yes | No | No | Yes | No | No | libarchive |
| **WIM** | `.wim`, `.esd`, `.swm` | Yes | Yes | Yes | No | No | Yes | Yes | No | 7-Zip |
| **ISO / UDF** | `.iso`, `.udf` | Yes | Yes | No | No | No | Yes | No | No | 7-Zip / libarchive |
| **CAB** | `.cab` | Yes | Yes | No | No | No | Yes | Yes | No | 7-Zip / libarchive |
| **ARJ / LZH / LHA** | `.arj`, `.lzh`, `.lha` | Yes | Yes | No | No | No | Yes | ARJ | No | 7-Zip / libarchive |
| **CPIO / RPM / DEB / XAR** | `.cpio`, `.rpm`, `.deb`, `.xar`, `.pkg` | Yes | Yes | No | No | No | Yes | No | No | 7-Zip / libarchive |
| **DMG / VHD / VHDX** | `.dmg`, `.vhd`, `.vhdx` | Yes | Yes | No | No | No | Yes | No | No | 7-Zip |
| **APK / JAR / WAR / EAR** | `.apk`, `.jar`, `.war`, `.ear` | Yes | Yes | No | No | No | Yes | No | No | 7-Zip / libarchive |
| **PE SFX** | `.exe` (7Z/ZIP/RAR5 payload) | Yes | Yes | No | No | Read | Yes | No | No | 7-Zip |

> **Policy**: RAR/RAR5 creation is permanently disabled because the RAR compression algorithm is proprietary. Unsupported options are dynamically disabled in `CreateArchiveDialog`.

## Application Features

- **GUI**: Dark/Light/System themes, custom & system accent color, Windows 11 Mica + Win10 fallback, Home Dashboard, collapsible Sidebar, browser-style Tabs (close, reorder, middle-click, `Ctrl+T`/`Ctrl+W`/`Ctrl+Shift+T`, duplicate), 5 File Browser view modes, Preview Panel (Text, Code, JSON, XML, Markdown, Images, Hex, CRC32/SHA-256), real-time Progress Dialog (Pause/Resume/Cancel/Background), Settings (6 categories), English & Bangla localization.
- **CLI**: `add`, `extract`, `list`, `test`, `info`, `hash`, `convert`, `benchmark`, `formats` with `--json` and masked password input.
- **Explorer Integration**: Per-user HKCU context menu verbs (individually toggleable), non-destructive OpenWith/Default Apps registration, and compiled COM shell extension `CatoRARShellExt.dll`.
