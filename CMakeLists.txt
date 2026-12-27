cmake_minimum_required(VERSION 3.26)
project(CatoRAR VERSION 2.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(CATORAR_BUILD_GUI "Build Qt 6 desktop GUI (CatoRAR.exe)" ON)
option(CATORAR_BUILD_SHELL_EXT "Build Windows Explorer COM shell extension (CatoRARShellExt.dll)" ON)
option(CATORAR_BUILD_TESTS "Build GoogleTest FFI verification suite" ON)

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

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Svg LinguistTools)

# 1. Full Rust Backend Workspace (catorar_engine.dll + pure Rust catorar-cli.exe)
find_program(CARGO_EXECUTABLE cargo REQUIRED)
if(CMAKE_BUILD_TYPE STREQUAL "Release")
    set(RUST_PROFILE_DIR "release")
    set(CARGO_BUILD_ARGS build --release --workspace)
else()
    set(RUST_PROFILE_DIR "debug")
    set(CARGO_BUILD_ARGS build --workspace)
endif()

set(RUST_TARGET_DIR "${CMAKE_CURRENT_SOURCE_DIR}/rust/target/${RUST_PROFILE_DIR}")
set(RUST_ENGINE_DLL "${RUST_TARGET_DIR}/catorar_engine.dll")
set(RUST_ENGINE_LIB "${RUST_TARGET_DIR}/catorar_engine.dll.lib")
set(RUST_CLI_EXE    "${RUST_TARGET_DIR}/catorar-cli.exe")

add_custom_target(catorar_rust_backend ALL
    COMMAND ${CARGO_EXECUTABLE} ${CARGO_BUILD_ARGS}
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${RUST_ENGINE_DLL}" "${CMAKE_CURRENT_BINARY_DIR}/catorar_engine.dll"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${RUST_CLI_EXE}" "${CMAKE_CURRENT_BINARY_DIR}/catorar-cli.exe"
    BYPRODUCTS "${RUST_ENGINE_LIB}" "${RUST_ENGINE_DLL}" "${RUST_CLI_EXE}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/rust"
    COMMENT "Building 100% Rust backend (catorar_engine.dll & catorar-cli.exe)"
)

# 2. Thin C++ FFI facade + Windows platform helpers (zero C++ archive/codec/security logic)
add_library(catorar_core STATIC
    src/ffi/RustBackendBridge.cpp
    src/core/Logger.cpp
    src/platform/windows/WindowsPlatform.cpp
)
add_dependencies(catorar_core catorar_rust_backend)
target_include_directories(catorar_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(catorar_core PUBLIC
    "${RUST_ENGINE_LIB}"
    Qt6::Core
    dwmapi
    ole32
    oleaut32
    shell32
    shlwapi
    version
    advapi32
)

# 3. Native Qt 6 Desktop GUI (CatoRAR.exe)
if(CATORAR_BUILD_GUI)
    set(CMAKE_AUTOMOC ON)
    set(CMAKE_AUTORCC ON)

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

# 5. Automated C++ <-> Rust FFI unit, security & integration tests
if(CATORAR_BUILD_TESTS)
    enable_testing()
    find_package(GTest CONFIG REQUIRED)
    add_executable(catorar_tests
        tests/unit/CoreAndSecurityTests.cpp
        tests/integration/ArchiveIntegrationTests.cpp
    )
    target_link_libraries(catorar_tests PRIVATE catorar_core GTest::gtest GTest::gtest_main)
    include(GoogleTest)
    gtest_discover_tests(catorar_tests DISCOVERY_MODE PRE_TEST)
endif()
