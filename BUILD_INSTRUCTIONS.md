# CatoRAR — Build Instructions (Windows x64)

## Prerequisites

- **Windows 10 or Windows 11 (x64)**
- **Rust & Cargo** (`x86_64-pc-windows-msvc`, tested with `rustc 1.100.1`)
- **Visual Studio 2022 / 2026** (MSVC x64 C++20 compiler + Windows SDK + bundled `vcpkg` for GoogleTest only)
- **CMake 3.26+** and **Ninja**
- **Qt 6.8.3+** (`msvc2022_64` kit with `Qt6Core`, `Qt6Gui`, `Qt6Widgets`, `Qt6Svg`, `Qt6LinguistTools` installed in `C:\Qt\6.8.3\msvc2022_64`)
- **Inno Setup 6** (for building `CatoRAR-Setup-x64.exe`)
- **7-Zip x64** (`C:\Program Files\7-Zip\7z.dll`, LGPL-2.1 runtime backend loaded via Rust COM FFI)

## 1. Install C++ Dependencies via vcpkg

```powershell
# From the repository root:
& "C:\Program Files\Microsoft Visual Studio\18\Community\VC\vcpkg\vcpkg.exe" install --triplet x64-windows --x-install-root=".\build\vcpkg_installed"
```

## 2. Configure & Build (Debug or Release x64)

From an **x64 Native Tools Command Prompt for VS** at the repository root:

```bat
REM Release x64 (hardened /O2 /guard:cf)
cmake -S . -B build\release -G Ninja ^
  -DCMAKE_BUILD_TYPE=Release ^
  -DCATORAR_BUILD_GUI=ON ^
  -DCATORAR_BUILD_SHELL_EXT=ON ^
  -DCATORAR_BUILD_TESTS=ON ^
  -DCMAKE_PREFIX_PATH=C:/Qt/6.8.3/msvc2022_64 ^
  -DCMAKE_TOOLCHAIN_FILE="C:/Program Files/Microsoft Visual Studio/18/Community/VC/vcpkg/scripts/buildsystems/vcpkg.cmake" ^
  -DVCPKG_MANIFEST_INSTALL=OFF ^
  -DVCPKG_INSTALLED_DIR="%CD%\build\vcpkg_installed" ^
  -DVCPKG_TARGET_TRIPLET=x64-windows

cmake --build build\release --parallel
```

## 3. Run Automated Tests (Debug & Release)

```bat
ctest --test-dir build\release --output-on-failure
```

## 4. Deploy & Package Distribution Artifacts

Run the staging and packaging steps in `packaging\package_release.ps1` (deploys Qt 6 DLLs via `windeployqt.exe`, copies `7z.dll` + codec DLLs + translations + licenses, builds `dist\CatoRAR-Portable-x64.zip`, and compiles `dist\CatoRAR-Setup-x64.exe` via Inno Setup `ISCC.exe`).
