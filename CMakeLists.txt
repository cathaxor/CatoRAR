cmake_minimum_required(VERSION 3.26)
project(CatoRAR VERSION 2.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(CATORAR_BUILD_GUI "Build Qt 6 desktop GUI (CatoRAR.exe)" ON)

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

# 1. 100% Rust Workspace:
#    - catorar_engine.dll   (archive codecs, 7-Zip COM, security, preview, settings, platform, logger)
#    - catorar-cli.exe      (pure Rust CLI)
#    - CatoRARShellExt.dll  (pure Rust Windows Explorer COM shell extension)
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
set(RUST_SHELL_DLL  "${RUST_TARGET_DIR}/CatoRARShellExt.dll")

add_custom_target(catorar_rust_workspace ALL
    COMMAND ${CARGO_EXECUTABLE} ${CARGO_BUILD_ARGS}
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${RUST_ENGINE_DLL}" "${CMAKE_CURRENT_BINARY_DIR}/catorar_engine.dll"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${RUST_CLI_EXE}"    "${CMAKE_CURRENT_BINARY_DIR}/catorar-cli.exe"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${RUST_SHELL_DLL}"  "${CMAKE_CURRENT_BINARY_DIR}/CatoRARShellExt.dll"
    BYPRODUCTS "${RUST_ENGINE_LIB}" "${RUST_ENGINE_DLL}" "${RUST_CLI_EXE}" "${RUST_SHELL_DLL}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/rust"
    COMMENT "Building 100% Rust backend, CLI, and COM Shell Extension"
)

# 2. Native Qt 6 Desktop GUI (CatoRAR.exe) + thin FFI bridge to Rust
if(CATORAR_BUILD_GUI)
    set(CMAKE_AUTOMOC ON)
    set(CMAKE_AUTORCC ON)

    add_executable(CatoRAR WIN32
        src/app/main.cpp
        src/app/app.rc
        src/app/app.manifest
        src/ffi/RustBackendBridge.cpp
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
    add_dependencies(CatoRAR catorar_rust_workspace)
    target_include_directories(CatoRAR PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(CatoRAR PRIVATE
        "${RUST_ENGINE_LIB}"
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

# 3. 100% Rust Automated Test Suite via CTest -> cargo test --workspace
enable_testing()
add_test(
    NAME catorar_rust_tests
    COMMAND ${CARGO_EXECUTABLE} test --workspace
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/rust"
)
