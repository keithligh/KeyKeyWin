cmake_minimum_required(VERSION 3.16)
if(POLICY CMP0091)
    cmake_policy(SET CMP0091 NEW)
endif()
project(KeyKeyWin VERSION 1.0.23 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# Link static MSVC CRT (/MT) so staged TSF & helper DLLs run on clean Windows 11 without VC++ redistributables.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(NOT WIN32)
    message(FATAL_ERROR "KeyKeyWin targets Windows 10/11 (MSVC x64 and Win32).")
endif()

if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(KEYKEY_ARCH_SUFFIX "64")
    set(KEYKEY_IS_X64 TRUE)
    set(KEYKEY_RUST_TARGET "x86_64-pc-windows-msvc")
else()
    set(KEYKEY_ARCH_SUFFIX "32")
    set(KEYKEY_IS_X64 FALSE)
    set(KEYKEY_RUST_TARGET "i686-pc-windows-msvc")
endif()

# ---------------------------------------------------------------------------
# 1. Pure-Rust 2026 IME Core Engine (`EngineRust/keykey_engine.lib` + `KeyKeyDbCooker.exe`)
#    Zero external crates, static CRT (`+crt-static`), Windows 11 inbox `winsqlite3.dll`,
#    zero-copy `KeyKeyLexicon.klm` mmap (MIT License).
# ---------------------------------------------------------------------------
find_program(KEYKEY_CARGO_EXE
    NAMES cargo cargo.exe
    HINTS
        "$ENV{CARGO_HOME}/bin"
        "$ENV{USERPROFILE}/.cargo/bin"
        "C:/Users/$ENV{USERNAME}/.cargo/bin"
)
if(NOT KEYKEY_CARGO_EXE)
    message(FATAL_ERROR "Rust cargo.exe not found. Install rustup/cargo and add x86_64-pc-windows-msvc + i686-pc-windows-msvc.")
endif()

set(RUST_CRATE_DIR "${CMAKE_SOURCE_DIR}/EngineRust")
set(RUST_TARGET_DIR "${RUST_CRATE_DIR}/target/${KEYKEY_RUST_TARGET}/release")
set(RUST_STATIC_LIB "${RUST_TARGET_DIR}/keykey_engine.lib")

file(GLOB_RECURSE RUST_ENGINE_SOURCES CONFIGURE_DEPENDS
    "${RUST_CRATE_DIR}/Cargo.toml"
    "${RUST_CRATE_DIR}/.cargo/config.toml"
    "${RUST_CRATE_DIR}/src/*.rs"
)
list(APPEND RUST_ENGINE_SOURCES
    "${CMAKE_SOURCE_DIR}/DataTables/Relaxhk.cin"
    "${CMAKE_SOURCE_DIR}/DataTables/NewYale.cin"
)

if(KEYKEY_IS_X64)
    set(RUST_COOKER_SRC "${RUST_TARGET_DIR}/KeyKeyDbCooker.exe")
    set(RUST_COOKER_DST "${CMAKE_BINARY_DIR}/KeyKeyDbCooker.exe")
    add_custom_command(
        OUTPUT "${RUST_STATIC_LIB}" "${RUST_COOKER_DST}"
        COMMAND "${KEYKEY_CARGO_EXE}" build --release --manifest-path "${RUST_CRATE_DIR}/Cargo.toml" --target-dir "${RUST_CRATE_DIR}/target" --target "${KEYKEY_RUST_TARGET}" --lib --bin KeyKeyDbCooker
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${RUST_COOKER_SRC}" "${RUST_COOKER_DST}"
        DEPENDS ${RUST_ENGINE_SOURCES}
        WORKING_DIRECTORY "${RUST_CRATE_DIR}"
        COMMENT "Building Rust keykey_engine.lib and KeyKeyDbCooker.exe (${KEYKEY_RUST_TARGET})"
        VERBATIM
    )
    add_custom_target(KeyKeyRustEngine ALL DEPENDS "${RUST_STATIC_LIB}" "${RUST_COOKER_DST}")
    add_custom_target(KeyKeyDbCooker DEPENDS "${RUST_COOKER_DST}")
else()
    add_custom_command(
        OUTPUT "${RUST_STATIC_LIB}"
        COMMAND "${KEYKEY_CARGO_EXE}" build --release --manifest-path "${RUST_CRATE_DIR}/Cargo.toml" --target-dir "${RUST_CRATE_DIR}/target" --target "${KEYKEY_RUST_TARGET}" --lib
        DEPENDS ${RUST_ENGINE_SOURCES}
        WORKING_DIRECTORY "${RUST_CRATE_DIR}"
        COMMENT "Building Rust keykey_engine.lib (${KEYKEY_RUST_TARGET})"
        VERBATIM
    )
    add_custom_target(KeyKeyRustEngine ALL DEPENDS "${RUST_STATIC_LIB}")
endif()

add_library(KeyKeyRustLib STATIC IMPORTED GLOBAL)
set_target_properties(KeyKeyRustLib PROPERTIES
    IMPORTED_LOCATION "${RUST_STATIC_LIB}"
)
add_dependencies(KeyKeyRustLib KeyKeyRustEngine)

# ---------------------------------------------------------------------------
# 2. KeyKeyCore static C++17 facade (`WindowsModern/Core` + Rust staticlib)
# ---------------------------------------------------------------------------
# Compile PhraseBridge.cpp once into a shared OBJECT library reused by KeyKeyCore
# and KeyKeyPhraseHelper.dll (eliminating duplicate compilation while keeping .def exports).
add_library(KeyKeyPhraseBridgeObj OBJECT
    "${CMAKE_SOURCE_DIR}/WindowsModern/Core/PhraseBridge.cpp"
)
target_include_directories(KeyKeyPhraseBridgeObj PRIVATE
    "${CMAKE_SOURCE_DIR}/WindowsModern/Core"
)
target_compile_definitions(KeyKeyPhraseBridgeObj PRIVATE
    WIN32
    _WIN32
    UNICODE
    _UNICODE
    NOMINMAX
    _CRT_SECURE_NO_WARNINGS
)
if(MSVC)
    target_compile_options(KeyKeyPhraseBridgeObj PRIVATE "/FI${CMAKE_SOURCE_DIR}/WindowsModern/Core/KeyKeyBuildConfig.h" /utf-8 /W3 /wd4996 /EHsc)
endif()

add_library(KeyKeyCore STATIC
    "${CMAKE_SOURCE_DIR}/WindowsModern/Core/KeyKeyEngine.cpp"
    $<TARGET_OBJECTS:KeyKeyPhraseBridgeObj>
)
target_include_directories(KeyKeyCore PUBLIC
    "${CMAKE_SOURCE_DIR}/WindowsModern/Core"
)
target_compile_definitions(KeyKeyCore PUBLIC
    WIN32
    _WIN32
    UNICODE
    _UNICODE
    NOMINMAX
    _CRT_SECURE_NO_WARNINGS
)
target_link_libraries(KeyKeyCore PUBLIC
    KeyKeyRustLib
    winsqlite3
    ws2_32
    userenv
    bcrypt
    ntdll
    synchronization
    advapi32
    shell32
    ole32
)
if(MSVC)
    # /utf-8: sources are BOM-less UTF-8 with CJK wide literals; decode identically on every host code page.
    target_compile_options(KeyKeyCore PUBLIC "/FI${CMAKE_SOURCE_DIR}/WindowsModern/Core/KeyKeyBuildConfig.h" /utf-8)
    target_compile_options(KeyKeyCore PRIVATE /W3 /wd4996 /EHsc)
endif()

# ---------------------------------------------------------------------------
# 3. User Phrase C-ABI DLL (KeyKeyPhraseHelper.dll) for KeyKeyPreferences.exe
# ---------------------------------------------------------------------------
add_library(KeyKeyPhraseHelper SHARED
    $<TARGET_OBJECTS:KeyKeyPhraseBridgeObj>
    "${CMAKE_SOURCE_DIR}/WindowsModern/Core/KeyKeyPhraseHelper.def"
    "${CMAKE_SOURCE_DIR}/WindowsModern/Core/KeyKeyPhraseHelper.rc"
)
target_link_libraries(KeyKeyPhraseHelper PRIVATE KeyKeyCore)
if(MSVC)
    target_link_options(KeyKeyPhraseHelper PRIVATE /RELEASE)
endif()

# ---------------------------------------------------------------------------
# 4. Native Windows 11 TSF COM DLL (KeyKeyTSF64.dll / KeyKeyTSF32.dll)
# ---------------------------------------------------------------------------
set_source_files_properties(
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/KeyKeyTSF.rc"
    PROPERTIES OBJECT_DEPENDS "${CMAKE_SOURCE_DIR}/WindowsModern/Resources/KeyKey.ico"
)
add_library(KeyKeyTSF SHARED
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/ComServer.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/Registrar.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/DisplayAttribute.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/UIElement.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/CandidateWindow.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/FloatingBarWindow.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/InputBufferWindow.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/NotifyWindow.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/PunctuationKeyboardWindow.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/SymbolWindow.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/LangBarButton.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/EditSession.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/UiHostClient.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/TextService.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/KeyKeyTSF.def"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/KeyKeyTSF.rc"
)
set_target_properties(KeyKeyTSF PROPERTIES
    OUTPUT_NAME "KeyKeyTSF${KEYKEY_ARCH_SUFFIX}"
)
target_include_directories(KeyKeyTSF PRIVATE "${CMAKE_SOURCE_DIR}/WindowsModern/TSF")
target_link_libraries(KeyKeyTSF PRIVATE
    KeyKeyCore
    ole32
    oleaut32
    uuid
    advapi32
    user32
    gdi32
    shell32
    d2d1
    dwrite
    dwmapi
)
if(MSVC)
    target_compile_options(KeyKeyTSF PRIVATE /W3 /wd4996 /EHsc)
    target_link_options(KeyKeyTSF PRIVATE /RELEASE)
endif()

# ---------------------------------------------------------------------------
# 4b. Lightweight Medium-IL Immersive UI Host (KeyKeyUIHost.exe, x64)
#     Hosts the 6 popup classes for Band-15 / DWM-cloaked UWP AppContainers
#     with zero Rust, SQLite, or network library dependencies.
# ---------------------------------------------------------------------------
if(KEYKEY_IS_X64)
    set_source_files_properties(
        "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/KeyKeyUIHost.rc"
        PROPERTIES OBJECT_DEPENDS "${CMAKE_SOURCE_DIR}/WindowsModern/Resources/KeyKey.ico"
    )
    add_executable(KeyKeyUIHost WIN32
        "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/KeyKeyUIHost.cpp"
        "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/CandidateWindow.cpp"
        "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/FloatingBarWindow.cpp"
        "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/InputBufferWindow.cpp"
        "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/NotifyWindow.cpp"
        "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/PunctuationKeyboardWindow.cpp"
        "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/SymbolWindow.cpp"
        "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/KeyKeyUIHost.rc"
        "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/KeyKeyUIHost.manifest"
    )
    target_include_directories(KeyKeyUIHost PRIVATE "${CMAKE_SOURCE_DIR}/WindowsModern/TSF")
    target_compile_definitions(KeyKeyUIHost PRIVATE
        WIN32
        _WIN32
        UNICODE
        _UNICODE
        NOMINMAX
        _CRT_SECURE_NO_WARNINGS
    )
    target_link_libraries(KeyKeyUIHost PRIVATE
        user32
        gdi32
        shell32
        advapi32
        d2d1
        dwrite
        dwmapi
    )
    if(MSVC)
        target_compile_options(KeyKeyUIHost PRIVATE /utf-8 /W3 /wd4996 /EHsc)
        target_link_options(KeyKeyUIHost PRIVATE /RELEASE)
    endif()
endif()

# ---------------------------------------------------------------------------
# 5. Modernized .NET Framework 4.8 Preferences & User Phrase Editor (x64)
# ---------------------------------------------------------------------------
if(KEYKEY_IS_X64)
    find_program(KEYKEY_CSC_EXE
        NAMES csc.exe
        PATHS
            "C:/Program Files/Microsoft Visual Studio/2022/Enterprise/MSBuild/Current/Bin/Roslyn"
            "C:/Program Files/Microsoft Visual Studio/2022/Professional/MSBuild/Current/Bin/Roslyn"
            "C:/Program Files/Microsoft Visual Studio/2022/Community/MSBuild/Current/Bin/Roslyn"
            "C:/Program Files/Microsoft Visual Studio/2022/BuildTools/MSBuild/Current/Bin/Roslyn"
            "C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/MSBuild/Current/Bin/Roslyn"
            "C:/Program Files (x86)/Microsoft Visual Studio/2019/Enterprise/MSBuild/Current/Bin/Roslyn"
            "C:/Program Files (x86)/Microsoft Visual Studio/2019/Professional/MSBuild/Current/Bin/Roslyn"
            "C:/Program Files (x86)/Microsoft Visual Studio/2019/Community/MSBuild/Current/Bin/Roslyn"
            "C:/Program Files (x86)/Microsoft Visual Studio/2019/BuildTools/MSBuild/Current/Bin/Roslyn"
            "C:/Windows/Microsoft.NET/Framework64/v4.0.30319"
    )
    if(KEYKEY_CSC_EXE)
        set(KEYKEY_CSC_DETERMINISTIC_FLAG "")
        if(KEYKEY_CSC_EXE MATCHES "Roslyn")
            set(KEYKEY_CSC_DETERMINISTIC_FLAG "/deterministic")
        endif()

        get_filename_component(KEYKEY_MSVC_BIN_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)
        find_program(KEYKEY_EDITBIN_EXE
            NAMES editbin.exe editbin
            HINTS "${KEYKEY_MSVC_BIN_DIR}"
        )

        set(PREF_SRC_DIR "${CMAKE_SOURCE_DIR}/WindowsModern/Preferences")
        set(PREF_OUT_EXE "${CMAKE_BINARY_DIR}/KeyKeyPreferences.exe")
        if(KEYKEY_EDITBIN_EXE)
            set(KEYKEY_STAMP_PREF_CMD COMMAND "${KEYKEY_EDITBIN_EXE}" /NOLOGO /RELEASE "${PREF_OUT_EXE}")
            set(KEYKEY_STAMP_UNINST_CMD COMMAND "${KEYKEY_EDITBIN_EXE}" /NOLOGO /RELEASE "${CMAKE_BINARY_DIR}/KeyKeyUninstall.exe")
        else()
            set(KEYKEY_STAMP_PREF_CMD "")
            set(KEYKEY_STAMP_UNINST_CMD "")
        endif()

        add_custom_command(
            OUTPUT "${PREF_OUT_EXE}"
            COMMAND "${KEYKEY_CSC_EXE}"
                /nologo
                /target:winexe
                /platform:x64
                /optimize+
                /utf8output
                ${KEYKEY_CSC_DETERMINISTIC_FLAG}
                "/win32manifest:${PREF_SRC_DIR}/app.manifest"
                "/win32icon:${CMAKE_SOURCE_DIR}/WindowsModern/Resources/KeyKey.ico"
                "/resource:${CMAKE_SOURCE_DIR}/WindowsModern/Resources/KeyKey.ico,KeyKey.ico"
                "/out:${PREF_OUT_EXE}"
                /r:System.dll
                /r:System.Drawing.dll
                /r:System.Runtime.Serialization.dll
                /r:System.Windows.Forms.dll
                /r:System.Xml.dll
                "${PREF_SRC_DIR}/Program.cs"
                "${PREF_SRC_DIR}/PlistStore.cs"
                "${PREF_SRC_DIR}/PhraseNative.cs"
                "${PREF_SRC_DIR}/CinHelper.cs"
                "${PREF_SRC_DIR}/WinFormsDpiHelper.cs"
                "${PREF_SRC_DIR}/UpdateChecker.cs"
                "${PREF_SRC_DIR}/PreferencesForm.cs"
            ${KEYKEY_STAMP_PREF_CMD}
            DEPENDS
                KeyKeyPhraseHelper
                "${CMAKE_SOURCE_DIR}/WindowsModern/Resources/KeyKey.ico"
                "${PREF_SRC_DIR}/app.manifest"
                "${PREF_SRC_DIR}/Program.cs"
                "${PREF_SRC_DIR}/PlistStore.cs"
                "${PREF_SRC_DIR}/PhraseNative.cs"
                "${PREF_SRC_DIR}/CinHelper.cs"
                "${PREF_SRC_DIR}/WinFormsDpiHelper.cs"
                "${PREF_SRC_DIR}/UpdateChecker.cs"
                "${PREF_SRC_DIR}/PreferencesForm.cs"
            COMMENT "Compiling KeyKeyPreferences.exe (.NET Framework 4.8, Per-Monitor DPI V2)"
            VERBATIM
        )
        add_custom_target(KeyKeyPreferences ALL DEPENDS "${PREF_OUT_EXE}")

        set(INST_SRC_DIR "${CMAKE_SOURCE_DIR}/WindowsModern/Installer")
        set(UNINST_OUT_EXE "${CMAKE_BINARY_DIR}/KeyKeyUninstall.exe")
        add_custom_command(
            OUTPUT "${UNINST_OUT_EXE}"
            COMMAND "${KEYKEY_CSC_EXE}"
                /nologo
                /target:winexe
                /platform:x64
                /optimize+
                /utf8output
                ${KEYKEY_CSC_DETERMINISTIC_FLAG}
                "/win32manifest:${INST_SRC_DIR}/app.manifest"
                "/win32icon:${CMAKE_SOURCE_DIR}/WindowsModern/Resources/KeyKey.ico"
                "/resource:${CMAKE_SOURCE_DIR}/WindowsModern/Resources/KeyKey.ico,KeyKey.ico"
                "/out:${UNINST_OUT_EXE}"
                /r:System.dll
                /r:System.Drawing.dll
                /r:System.Windows.Forms.dll
                "${INST_SRC_DIR}/KeyKeyUninstall.cs"
                "${INST_SRC_DIR}/TsfHotSwapInterop.cs"
                "${PREF_SRC_DIR}/WinFormsDpiHelper.cs"
            ${KEYKEY_STAMP_UNINST_CMD}
            DEPENDS
                KeyKeyPhraseHelper
                "${CMAKE_SOURCE_DIR}/WindowsModern/Resources/KeyKey.ico"
                "${INST_SRC_DIR}/app.manifest"
                "${INST_SRC_DIR}/KeyKeyUninstall.cs"
                "${INST_SRC_DIR}/TsfHotSwapInterop.cs"
                "${PREF_SRC_DIR}/WinFormsDpiHelper.cs"
            COMMENT "Compiling KeyKeyUninstall.exe (.NET Framework 4.8, Per-Monitor DPI V2)"
            VERBATIM
        )
        add_custom_target(KeyKeyUninstall ALL DEPENDS "${UNINST_OUT_EXE}")
    else()
        message(WARNING "csc.exe not found; skipping KeyKeyPreferences.exe and KeyKeyUninstall.exe builds.")
    endif()
endif()

# ---------------------------------------------------------------------------
# 6. Automated CTest Verification Suites (x64 & Win32)
# ---------------------------------------------------------------------------
enable_testing()

set(KEYKEY_COOKED_DATA_DIR "${CMAKE_SOURCE_DIR}/build/data")

add_executable(KeyKeyCoreTests "${CMAKE_SOURCE_DIR}/Tests/KeyKeyCoreTests.cpp")
target_link_libraries(KeyKeyCoreTests PRIVATE KeyKeyCore)
add_test(NAME KeyKeyCoreTests COMMAND KeyKeyCoreTests "${KEYKEY_COOKED_DATA_DIR}")

add_executable(KeyKeyTsfTests
    "${CMAKE_SOURCE_DIR}/Tests/KeyKeyTsfTests.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/CandidateWindow.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/FloatingBarWindow.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/InputBufferWindow.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/NotifyWindow.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/PunctuationKeyboardWindow.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/SymbolWindow.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/LangBarButton.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/ComServer.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/Registrar.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/DisplayAttribute.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/UIElement.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/EditSession.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/UiHostClient.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/TextService.cpp"
)
target_include_directories(KeyKeyTsfTests PRIVATE "${CMAKE_SOURCE_DIR}/WindowsModern/TSF")
target_link_libraries(KeyKeyTsfTests PRIVATE
    KeyKeyCore
    ole32
    oleaut32
    uuid
    advapi32
    user32
    gdi32
    shell32
    d2d1
    dwrite
    dwmapi
    windowscodecs
)
add_dependencies(KeyKeyTsfTests KeyKeyTSF)
if(KEYKEY_IS_X64)
    add_dependencies(KeyKeyTsfTests KeyKeyUIHost)
endif()
add_test(NAME KeyKeyTsfTests COMMAND KeyKeyTsfTests "$<TARGET_FILE:KeyKeyTSF>" "${KEYKEY_COOKED_DATA_DIR}")

if(KEYKEY_IS_X64 AND KEYKEY_CSC_EXE)
    add_test(
        NAME KeyKeyPreferencesSelfTest
        COMMAND "${CMAKE_BINARY_DIR}/KeyKeyPreferences.exe" --self-test "${CMAKE_BINARY_DIR}/pref_selftest_appdata"
    )
    set_tests_properties(KeyKeyPreferencesSelfTest PROPERTIES
        ENVIRONMENT "KEYKEYWIN_DATA_DIR=${KEYKEY_COOKED_DATA_DIR}"
        TIMEOUT 420
    )
    add_test(
        NAME KeyKeyUninstallSelfTest
        COMMAND "${CMAKE_BINARY_DIR}/KeyKeyUninstall.exe" --self-test "${CMAKE_BINARY_DIR}/uninst_selftest_dir"
    )
endif()
