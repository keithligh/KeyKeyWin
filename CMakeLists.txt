cmake_minimum_required(VERSION 3.16)
if(POLICY CMP0091)
    cmake_policy(SET CMP0091 NEW)
endif()
project(KeyKeyWin VERSION 2.0.0 LANGUAGES C CXX)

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
else()
    set(KEYKEY_ARCH_SUFFIX "32")
    set(KEYKEY_IS_X64 FALSE)
endif()

set(UPSTREAM_ROOT "${CMAKE_SOURCE_DIR}/YahooKeyKey-Source-1.1.2528")

# ---------------------------------------------------------------------------
# 1. Bundled C dependencies: SQLite 3 (threadsafe, unencrypted) + Expat
# ---------------------------------------------------------------------------
add_library(KeyKeyDeps STATIC
    "${UPSTREAM_ROOT}/ExternalLibraries/sqlite/sqlite3.c"
    "${UPSTREAM_ROOT}/ExternalLibraries/expat/lib/xmlparse.c"
    "${UPSTREAM_ROOT}/ExternalLibraries/expat/lib/xmlrole.c"
    "${UPSTREAM_ROOT}/ExternalLibraries/expat/lib/xmltok.c"
)
target_include_directories(KeyKeyDeps PUBLIC
    "${UPSTREAM_ROOT}/ExternalLibraries/sqlite"
    "${UPSTREAM_ROOT}/ExternalLibraries/expat/lib"
)
target_compile_definitions(KeyKeyDeps PUBLIC
    WIN32
    _WIN32
    XML_STATIC
    COMPILED_FROM_DSP
    SQLITE_THREADSAFE=1
    _CRT_SECURE_NO_WARNINGS
)
if(MSVC)
    target_compile_options(KeyKeyDeps PRIVATE /W0 /wd4090 /wd4244 /wd4267 /wd4996)
endif()

# ---------------------------------------------------------------------------
# 2. KeyKeyCore static C++17 library (OpenVanilla + PlainVanilla + Formosa + Manjusri + Modules + Facade)
# ---------------------------------------------------------------------------
add_library(KeyKeyCore STATIC
    "${UPSTREAM_ROOT}/Frameworks/OpenVanilla/Source/OVFrameworkInfo.cpp"
    "${UPSTREAM_ROOT}/Frameworks/PlainVanilla/Source/PVPropertyListExpat.cpp"
    "${UPSTREAM_ROOT}/Frameworks/Formosa/Source/Mandarin.cpp"
    "${UPSTREAM_ROOT}/Frameworks/Manjusri/Source/Node.cpp"
    "${UPSTREAM_ROOT}/Frameworks/Manjusri/Source/BPMFUserPhraseHelper.cpp"
    "${UPSTREAM_ROOT}/Loaders/CrossPlatform/OVLoaderUserPersistence.cpp"
    "${UPSTREAM_ROOT}/ModulePackages/OVIMMandarin/OVIMSmartMandarin.cpp"
    "${UPSTREAM_ROOT}/ModulePackages/OVIMMandarin/OVIMTraditionalMandarin.cpp"
    "${UPSTREAM_ROOT}/ModulePackages/OVIMMandarin/OVAFAssociatedPhrase.cpp"
    "${UPSTREAM_ROOT}/ModulePackages/OVIMGeneric/OVIMGeneric.cpp"
    "${UPSTREAM_ROOT}/ModulePackages/OVIMGeneric/OVIMGenericPackage.cpp"
    "${UPSTREAM_ROOT}/ModulePackages/OVAFBopomofoCorrection/OVAFBopomofoCorrection.cpp"
    "${UPSTREAM_ROOT}/ModulePackages/OVAFEval/OVAFEval.cpp"
    "${UPSTREAM_ROOT}/ModulePackages/OVAFReverseLookup/OVAFReverseLookup.cpp"
    "${UPSTREAM_ROOT}/ModulePackages/OVAFReverseLookup/OVAFReverseLookupPackage.cpp"
    "${UPSTREAM_ROOT}/ModulePackages/OVOFFullWidthCharacter/OVOFFullWidthCharacter.cpp"
    "${UPSTREAM_ROOT}/ModulePackages/OVOFHanConvert/OVOFHanConvert.cpp"
    "${UPSTREAM_ROOT}/ModulePackages/OVOFHanConvert/TC2SC.cpp"
    "${UPSTREAM_ROOT}/ModulePackages/OVOFHanConvert/VXHCTC2SCTable.c"
    "${UPSTREAM_ROOT}/ModulePackages/OVOFHanConvert/VXHCSC2TCTable.c"
    "${UPSTREAM_ROOT}/ModulePackages/StaticPack/StaticPack.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/Core/KeyKeyEngine.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/Core/PhraseBridge.cpp"
)
target_include_directories(KeyKeyCore PUBLIC
    "${UPSTREAM_ROOT}/Frameworks/OpenVanilla/Headers"
    "${UPSTREAM_ROOT}/Frameworks/OpenVanilla/Tools"
    "${UPSTREAM_ROOT}/Frameworks/PlainVanilla/Headers"
    "${UPSTREAM_ROOT}/Frameworks/Formosa/Headers"
    "${UPSTREAM_ROOT}/Frameworks/Manjusri/Headers"
    "${UPSTREAM_ROOT}/Loaders/CrossPlatform"
    "${UPSTREAM_ROOT}/ModulePackages/OVIMMandarin"
    "${UPSTREAM_ROOT}/ModulePackages/OVIMGeneric"
    "${UPSTREAM_ROOT}/ModulePackages/OVAFBopomofoCorrection"
    "${UPSTREAM_ROOT}/ModulePackages/OVAFEval"
    "${UPSTREAM_ROOT}/ModulePackages/OVAFReverseLookup"
    "${UPSTREAM_ROOT}/ModulePackages/OVOFFullWidthCharacter"
    "${UPSTREAM_ROOT}/ModulePackages/OVOFHanConvert"
    "${UPSTREAM_ROOT}/ModulePackages/StaticPack"
    "${CMAKE_SOURCE_DIR}/WindowsModern/Core"
)
target_compile_definitions(KeyKeyCore PUBLIC
    WIN32
    _WIN32
    UNICODE
    _UNICODE
    NOMINMAX
    OV_USE_SQLITE
    XML_STATIC
    _CRT_SECURE_NO_WARNINGS
    _SILENCE_CXX17_ADAPTOR_TYPEDEFS_DEPRECATION_WARNING
)
target_link_libraries(KeyKeyCore PUBLIC KeyKeyDeps advapi32 shell32 ole32)
if(MSVC)
    # /utf-8: sources are BOM-less UTF-8 with CJK wide literals; decode them identically on every build-host code page.
    target_compile_options(KeyKeyCore PUBLIC "/FI${CMAKE_SOURCE_DIR}/WindowsModern/Core/KeyKeyBuildConfig.h" /utf-8)
    target_compile_options(KeyKeyCore PRIVATE /W2 /wd4244 /wd4267 /wd4018 /wd4996 /wd4800 /wd4305 /wd4819 /EHsc)
endif()

# ---------------------------------------------------------------------------
# 3. Native Database Cooker (Tools/KeyKeyDbCooker.cpp)
# ---------------------------------------------------------------------------
add_executable(KeyKeyDbCooker "${CMAKE_SOURCE_DIR}/Tools/KeyKeyDbCooker.cpp")
target_link_libraries(KeyKeyDbCooker PRIVATE KeyKeyCore)

# ---------------------------------------------------------------------------
# 4. User Phrase C-ABI DLL (KeyKeyPhraseHelper.dll) for KeyKeyPreferences.exe
# ---------------------------------------------------------------------------
add_library(KeyKeyPhraseHelper SHARED
    "${CMAKE_SOURCE_DIR}/WindowsModern/Core/PhraseBridge.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/Core/KeyKeyPhraseHelper.def"
)
target_link_libraries(KeyKeyPhraseHelper PRIVATE KeyKeyCore)

# ---------------------------------------------------------------------------
# 5. Native Windows 11 TSF COM DLL (KeyKeyTSF64.dll / KeyKeyTSF32.dll)
# ---------------------------------------------------------------------------
add_library(KeyKeyTSF SHARED
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/ComServer.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/Registrar.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/DisplayAttribute.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/UIElement.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/CandidateWindow.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/NotifyWindow.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/SymbolWindow.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/LangBarButton.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/EditSession.cpp"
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
endif()

# ---------------------------------------------------------------------------
# 6. Modernized .NET Framework 4.8 Preferences & User Phrase Editor (x64)
# ---------------------------------------------------------------------------
if(KEYKEY_IS_X64)
    find_program(KEYKEY_CSC_EXE
        NAMES csc.exe
        PATHS
            "C:/Program Files/Microsoft Visual Studio/2022/Enterprise/MSBuild/Current/Bin/Roslyn"
            "C:/Program Files/Microsoft Visual Studio/2022/Professional/MSBuild/Current/Bin/Roslyn"
            "C:/Program Files/Microsoft Visual Studio/2022/Community/MSBuild/Current/Bin/Roslyn"
            "C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/MSBuild/Current/Bin/Roslyn"
            "C:/Program Files (x86)/Microsoft Visual Studio/2019/Enterprise/MSBuild/Current/Bin/Roslyn"
            "C:/Program Files (x86)/Microsoft Visual Studio/2019/Professional/MSBuild/Current/Bin/Roslyn"
            "C:/Program Files (x86)/Microsoft Visual Studio/2019/Community/MSBuild/Current/Bin/Roslyn"
            "C:/Program Files (x86)/Microsoft Visual Studio/2019/BuildTools/MSBuild/Current/Bin/Roslyn"
            "C:/Windows/Microsoft.NET/Framework64/v4.0.30319"
    )
    if(KEYKEY_CSC_EXE)
        set(PREF_SRC_DIR "${CMAKE_SOURCE_DIR}/WindowsModern/Preferences")
        set(PREF_OUT_EXE "${CMAKE_BINARY_DIR}/KeyKeyPreferences.exe")
        add_custom_command(
            OUTPUT "${PREF_OUT_EXE}"
            COMMAND "${KEYKEY_CSC_EXE}"
                /nologo
                /target:winexe
                /platform:x64
                /optimize+
                /utf8output
                "/win32manifest:${PREF_SRC_DIR}/app.manifest"
                "/win32icon:${CMAKE_SOURCE_DIR}/WindowsModern/Resources/KeyKey.ico"
                "/out:${PREF_OUT_EXE}"
                /r:System.dll
                /r:System.Drawing.dll
                /r:System.Windows.Forms.dll
                /r:System.Xml.dll
                "${PREF_SRC_DIR}/Program.cs"
                "${PREF_SRC_DIR}/PlistStore.cs"
                "${PREF_SRC_DIR}/PhraseNative.cs"
                "${PREF_SRC_DIR}/PreferencesForm.cs"
            DEPENDS
                KeyKeyPhraseHelper
                "${CMAKE_SOURCE_DIR}/WindowsModern/Resources/KeyKey.ico"
                "${PREF_SRC_DIR}/app.manifest"
                "${PREF_SRC_DIR}/Program.cs"
                "${PREF_SRC_DIR}/PlistStore.cs"
                "${PREF_SRC_DIR}/PhraseNative.cs"
                "${PREF_SRC_DIR}/PreferencesForm.cs"
            COMMENT "Compiling KeyKeyPreferences.exe (.NET Framework 4.8, Per-Monitor DPI V2)"
            VERBATIM
        )
        add_custom_target(KeyKeyPreferences ALL DEPENDS "${PREF_OUT_EXE}")
    else()
        message(WARNING "csc.exe not found; skipping KeyKeyPreferences.exe build.")
    endif()
endif()

# ---------------------------------------------------------------------------
# 7. Automated CTest Verification Suites (x64 & Win32)
# ---------------------------------------------------------------------------
enable_testing()

set(KEYKEY_COOKED_DATA_DIR "${CMAKE_SOURCE_DIR}/build/data")

add_executable(KeyKeyCoreTests "${CMAKE_SOURCE_DIR}/Tests/KeyKeyCoreTests.cpp")
target_link_libraries(KeyKeyCoreTests PRIVATE KeyKeyCore)
add_test(NAME KeyKeyCoreTests COMMAND KeyKeyCoreTests "${KEYKEY_COOKED_DATA_DIR}")

add_executable(KeyKeyTsfTests
    "${CMAKE_SOURCE_DIR}/Tests/KeyKeyTsfTests.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/CandidateWindow.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/NotifyWindow.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/SymbolWindow.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/LangBarButton.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/ComServer.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/Registrar.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/DisplayAttribute.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/UIElement.cpp"
    "${CMAKE_SOURCE_DIR}/WindowsModern/TSF/EditSession.cpp"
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
)
add_dependencies(KeyKeyTsfTests KeyKeyTSF)
add_test(NAME KeyKeyTsfTests COMMAND KeyKeyTsfTests "$<TARGET_FILE:KeyKeyTSF>" "${KEYKEY_COOKED_DATA_DIR}")

if(KEYKEY_IS_X64 AND KEYKEY_CSC_EXE)
    add_test(
        NAME KeyKeyPreferencesSelfTest
        COMMAND "${CMAKE_BINARY_DIR}/KeyKeyPreferences.exe" --self-test "${CMAKE_BINARY_DIR}/pref_selftest_appdata"
    )
    set_tests_properties(KeyKeyPreferencesSelfTest PROPERTIES
        ENVIRONMENT "KEYKEYWIN_DATA_DIR=${KEYKEY_COOKED_DATA_DIR}"
    )
endif()
