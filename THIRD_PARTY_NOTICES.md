# Third-Party Open-Source Notices — CatoRAR

CatoRAR is original software developed by CatHaxor (https://cathaxor.com) and licensed under the MIT License.
CatoRAR uses the following third-party libraries and components under their respective licenses:

1. **Qt 6 (QtBase, QtSvg, QtImageFormats, QtTranslations)**
   - Copyright (C) The Qt Company Ltd. and other contributors.
   - License: GNU Lesser General Public License version 3 (LGPL-3.0).
   - Dynamically linked so users may replace the Qt shared libraries in compliance with LGPL-3.0.
   - Source: https://code.qt.io/

2. **libarchive**
   - Copyright (c) Tim Kientzle and contributors.
   - License: BSD-2-Clause License.
   - Source: https://www.libarchive.org/

3. **7-Zip (`7z.dll` COM runtime interface)**
   - Copyright (C) 1999-2026 Igor Pavlov.
   - License: GNU Lesser General Public License version 2.1 (LGPL-2.1), with the RARlabs unRAR restriction for RAR decompression code (unRAR code may only be used for decompression and may not be used to recreate the RAR compression algorithm).
   - Dynamically loaded at runtime (`7z.dll`). CatoRAR does NOT implement or enable RAR/RAR5 creation.
   - Source: https://www.7-zip.org/

4. **zlib**
   - Copyright (C) 1995-2026 Jean-loup Gailly and Mark Adler.
   - License: zlib License.
   - Source: https://zlib.net/

5. **Zstandard (zstd)**
   - Copyright (c) Meta Platforms, Inc. and affiliates.
   - License: BSD-3-Clause License.
   - Source: https://facebook.github.io/zstd/

6. **XZ Utils / liblzma**
   - Authors: Lasse Collin, Igor Pavlov, and contributors.
   - License: BSD Zero Clause License (0BSD) / Public Domain.
   - Source: https://tukaani.org/xz/

7. **bzip2**
   - Copyright (C) 1996-2019 Julian R Seward.
   - License: bzip2 BSD-style License.
   - Source: https://sourceware.org/bzip2/

8. **LZ4**
   - Copyright (c) 2011-2026 Yann Collet.
   - License: BSD-2-Clause License.
   - Source: https://github.com/lz4/lz4

9. **GoogleTest (test suite only, not distributed in end-user packages)**
   - Copyright (c) Google Inc.
   - License: BSD-3-Clause License.
   - Source: https://github.com/google/googletest

Note: Cryptographic hashing (SHA-256), CSPRNG random password generation, and optional credential encryption use native Windows Cryptography API: Next Generation (`bcrypt.dll`) and Windows DPAPI (`crypt32.dll`). OpenSSL is not linked or redistributed.
