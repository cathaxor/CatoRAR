cmake_minimum_required(VERSION 3.26)
project(CatoRAR VERSION 1.0.2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(CATORAR_BUILD_GUI "Build Qt 6 desktop GUI (CatoRAR.exe)" ON)
option(CATORAR_BUILD_SHELL_EXT "Build Windows Explorer COM shell extension (CatoRARShellExt.dll)" ON)
option(CATORAR_BUILD_TESTS "Build GoogleTest suite" ON)

if(MSVC)
    add_compile_options(/W4 /utf-8 /EHsc /GS /sdl /permissive-)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX UNICODE _UNICODE WIN32_LEAN_AND_MEAN)
    if(CMAKE_BUILD_TYPE STREQUAL "Release")
        add_compile_options(/guard:cf /O2 /GL)
        add_link_options(/DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /GUARD:CF /LTCG /OPT:REF /OPT:ICF)
        set(CMAKE_STATIC_LINKER_FLAGS "${CMAKE_STATIC_LINKER_FLAGS} /LTCG")
    else()
        add_link_options(/DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT)
    endif()
endif()

find_package(LibArchive REQUIRED)
find_package(ZLIB REQUIRED)
find_package(zstd CONFIG REQUIRED)
find_package(LibLZMA REQUIRED)
find_package(BZip2 REQUIRED)
find_package(lz4 CONFIG REQUIRED)

# 1. Core shared archive & platform engine library
add_library(catorar_core STATIC
    src/core/FormatCapabilities.cpp
    src/core/FormatDetector.cpp
    src/core/Hasher.cpp
    src/core/Logger.cpp
    src/security/ExtractionGuard.cpp
    src/archive/backends/LibArchiveBackend.cpp
    src/archive/backends/SevenZipBackend.cpp
    src/archive/ArchiveEngine.cpp
    src/settings/AppSettings.cpp
    src/preview/SafePreviewEngine.cpp
    src/platform/windows/WindowsPlatform.cpp
)

target_include_directories(catorar_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(catorar_core PUBLIC
    LibArchive::LibArchive
    ZLIB::ZLIB
    zstd::libzstd
    LibLZMA::LibLZMA
    BZip2::BZip2
    lz4::lz4
    bcrypt
    crypt32
    dwmapi
    ole32
    oleaut32
    shell32
    shlwapi
    version
    advapi32
)

# 2. Command-line companion (catorar-cli.exe)
add_executable(catorar-cli
    src/cli/main.cpp
)
target_link_libraries(catorar-cli PRIVATE catorar_core)

# 3. Native Qt 6 Desktop GUI (CatoRAR.exe)
if(CATORAR_BUILD_GUI)
    set(CMAKE_AUTOMOC ON)
    set(CMAKE_AUTORCC ON)
    find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Svg LinguistTools)

    add_executable(CatoRAR WIN32
        src/app/main.cpp
        src/app/app.rc
        src/app/app.manifest
        src/operations/OperationWorker.h
        src/ui/themes/ThemeManager.h
        src/ui/themes/ThemeManager.cpp
        src/ui/models/ArchiveListModel.h
        src/ui/models/ArchiveListModel.cpp
        src/ui/widgets/HomeDashboardWidget.h
        src/ui/widgets/HomeDashboardWidget.cpp
        src/ui/widgets/PreviewPanel.h
        src/ui/widgets/PreviewPanel.cpp
        src/ui/widgets/NavigationSidebar.h
        src/ui/widgets/NavigationSidebar.cpp
        src/ui/widgets/BrowserTabWidget.h
        src/ui/widgets/BrowserTabWidget.cpp
        src/ui/dialogs/ProgressDialog.h
        src/ui/dialogs/ProgressDialog.cpp
        src/ui/dialogs/CreateArchiveDialog.h
        src/ui/dialogs/CreateArchiveDialog.cpp
        src/ui/dialogs/ExtractDialog.h
        src/ui/dialogs/ExtractDialog.cpp
        src/ui/dialogs/UtilityDialogs.h
        src/ui/dialogs/UtilityDialogs.cpp
        src/ui/windows/MainWindow.h
        src/ui/windows/MainWindow.cpp
        assets/resources.qrc
    )
    target_link_libraries(CatoRAR PRIVATE
        catorar_core
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Svg
    )

    # Compile English & Bangla Qt translation (.ts -> .qm)
    qt_add_lrelease(
        TS_FILES
            assets/translations/catorar_en.ts
            assets/translations/catorar_bn.ts
        QM_FILES_OUTPUT_VARIABLE CATORAR_QM_FILES
    )
    add_custom_target(catorar_translations ALL DEPENDS ${CATORAR_QM_FILES})
    add_custom_command(TARGET CatoRAR POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:CatoRAR>/translations"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CATORAR_QM_FILES} "$<TARGET_FILE_DIR:CatoRAR>/translations/"
    )
    add_dependencies(CatoRAR catorar_translations)
endif()

# 4. Windows Explorer COM Shell Extension (CatoRARShellExt.dll)
if(CATORAR_BUILD_SHELL_EXT)
    add_library(CatoRARShellExt SHARED
        src/integration/CatoRARShellExt.cpp
        src/integration/CatoRARShellExt.def
    )
    target_link_libraries(CatoRARShellExt PRIVATE shell32 ole32 user32 shlwapi)
endif()

# 5. Automated unit, security & integration tests
if(CATORAR_BUILD_TESTS)
    enable_testing()
    find_package(GTest CONFIG REQUIRED)
    add_executable(catorar_tests
        tests/unit/CoreAndSecurityTests.cpp
        tests/integration/ArchiveIntegrationTests.cpp
    )
    target_link_libraries(catorar_tests PRIVATE catorar_core GTest::gtest GTest::gtest_main)
    include(GoogleTest)
    gtest_discover_tests(catorar_tests)
endif()
