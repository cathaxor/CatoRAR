# CatoRAR — Build Instructions (Windows x64)

## Prerequisites

- **Windows 10 or Windows 11 (x64)**
- **Rust & Cargo** (`x86_64-pc-windows-msvc`, tested with `rustc 1.100.1`)
- **Visual Studio 2022 / 2026** (MSVC x64 C++20 compiler + Windows SDK — **no `vcpkg` required**)
- **CMake 3.26+** and **Ninja**
- **Qt 6.8.3+** (`msvc2022_64` kit with `Qt6Core`, `Qt6Gui`, `Qt6Widgets`, `Qt6Svg`, `Qt6LinguistTools` installed in `C:\Qt\6.8.3\msvc2022_64`)
- **Inno Setup 6** (for building `CatoRAR-Setup-x64.exe`)
- **7-Zip x64** (`C:\Program Files\7-Zip\7z.dll`, LGPL-2.1 runtime backend loaded via Rust COM FFI)

## 1. Configure & Build (Release x64)

From an **x64 Native Tools Command Prompt for VS** at the repository root:

```bat
cmake --preset windows-x64-release
cmake --build --preset windows-x64-release
```

Cargo automatically builds the entire Rust workspace (`catorar_engine.dll`, `catorar-cli.exe`, `CatoRARShellExt.dll`) and CMake links only the lightweight native Qt 6 GUI shell (`CatoRAR.exe`).

## 2. Run Automated Rust Test Suite

```bat
ctest --preset windows-x64-release --output-on-failure
```

Or run directly with Cargo:

```powershell
cd rust
cargo test --workspace
```

## 3. Package Distribution Artifacts

```powershell
powershell -ExecutionPolicy Bypass -File packaging\package_release.ps1
```

This stages Release x64 binaries, deploys the lean Qt 6 runtime via `windeployqt.exe`, runs a live GUI smoke launch, runs the Rust CLI benchmark and 7-Zip cross-verification, verifies binary hardening, and builds `dist\CatoRAR-Portable-x64.zip` and `dist\CatoRAR-Setup-x64.exe`.
