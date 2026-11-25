cmake_minimum_required(VERSION 3.28)

set(RACINGBUDDY_DEFAULT_VERSION "0.5.0") # x-release-please-version
if(DEFINED RACINGBUDDY_VERSION AND NOT "${RACINGBUDDY_VERSION}" STREQUAL "")
    set(RACINGBUDDY_PROJECT_VERSION "${RACINGBUDDY_VERSION}")
else()
    set(RACINGBUDDY_PROJECT_VERSION "${RACINGBUDDY_DEFAULT_VERSION}")
endif()

project(RacingBuddy
    VERSION ${RACINGBUDDY_PROJECT_VERSION}
    DESCRIPTION "Native C++20 iRacing Companion App for Toyota GR86"
    LANGUAGES CXX C
)

option(RACINGBUDDY_BUILD_TESTS "Build RacingBuddy unit test suite" ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Ensure consistent dynamic CRT (/MD / /MDd) across all statically linked submodules
if(MSVC AND NOT DEFINED CMAKE_MSVC_RUNTIME_LIBRARY)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
endif()

# Verify required git submodules are checked out
foreach(_rb_submod IN ITEMS
    third_party/imgui/imgui.cpp
    third_party/implot/implot.cpp
    third_party/sqlite3/sqlite3.c
    third_party/simdjson/CMakeLists.txt
    third_party/yaml-cpp/CMakeLists.txt
    third_party/zlib/CMakeLists.txt
    third_party/Catch2/CMakeLists.txt
    third_party/irsdk/irsdk_defines.h
    third_party/spdlog/CMakeLists.txt
)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_rb_submod}")
        message(FATAL_ERROR "Missing third-party git submodule file '${_rb_submod}'. Run: git submodule update --init --recursive")
    endif()
endforeach()

# Strict warning and performance flags for RacingBuddy's own translation units (SKILL_CPP_MODERN-v2.md)
add_library(racingbuddy_warnings INTERFACE)
if(MSVC)
    target_compile_options(racingbuddy_warnings INTERFACE
        $<$<COMPILE_LANGUAGE:CXX>:/W4>
        $<$<COMPILE_LANGUAGE:CXX>:/WX>
        $<$<COMPILE_LANGUAGE:CXX>:/wd4324>
        $<$<COMPILE_LANGUAGE:CXX>:/permissive->
        $<$<COMPILE_LANGUAGE:CXX>:/utf-8>
        $<$<COMPILE_LANGUAGE:CXX>:/arch:AVX2>
    )
    target_compile_definitions(racingbuddy_warnings INTERFACE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
        SPDLOG_ACTIVE_LEVEL=SPDLOG_LEVEL_TRACE
    )
else()
    target_compile_options(racingbuddy_warnings INTERFACE
        $<$<COMPILE_LANGUAGE:CXX>:-Wall>
        $<$<COMPILE_LANGUAGE:CXX>:-Wextra>
        $<$<COMPILE_LANGUAGE:CXX>:-Werror>
        $<$<COMPILE_LANGUAGE:CXX>:-pedantic>
        $<$<COMPILE_LANGUAGE:CXX>:-mavx2>
    )
endif()

# ---------------------------------------------------------------------------
# Third-party dependencies built directly from git submodules (third_party/)
# ---------------------------------------------------------------------------

# 1. Dear ImGui (docking branch + Win32 + DX11 backends)
add_library(imgui STATIC
    third_party/imgui/imgui.cpp
    third_party/imgui/imgui_demo.cpp
    third_party/imgui/imgui_draw.cpp
    third_party/imgui/imgui_tables.cpp
    third_party/imgui/imgui_widgets.cpp
    $<$<BOOL:${WIN32}>:${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui/backends/imgui_impl_win32.cpp>
    $<$<BOOL:${WIN32}>:${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui/backends/imgui_impl_dx11.cpp>
)
target_include_directories(imgui SYSTEM PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui/backends"
)
add_library(imgui::imgui ALIAS imgui)

# 2. ImPlot
add_library(implot STATIC
    third_party/implot/implot.cpp
    third_party/implot/implot_demo.cpp
    third_party/implot/implot_items.cpp
)
target_include_directories(implot SYSTEM PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/implot"
)
target_link_libraries(implot PUBLIC imgui::imgui)
add_library(implot::implot ALIAS implot)

# 3. SQLite3 amalgamation
add_library(sqlite3_vendor STATIC
    third_party/sqlite3/sqlite3.c
)
target_include_directories(sqlite3_vendor SYSTEM PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/sqlite3"
)
target_compile_definitions(sqlite3_vendor PRIVATE
    SQLITE_DEFAULT_MEMSTATUS=0
    SQLITE_DEFAULT_WAL_SYNCHRONOUS=1
    SQLITE_DQS=0
    SQLITE_LIKE_DOESNT_MATCH_BLOBS
    SQLITE_MAX_EXPR_DEPTH=0
    SQLITE_OMIT_DEPRECATED
    SQLITE_OMIT_PROGRESS_CALLBACK
    SQLITE_OMIT_SHARED_CACHE
    SQLITE_USE_ALLOCA
    SQLITE_ENABLE_MATH_FUNCTIONS
)
add_library(unofficial::sqlite3::sqlite3 ALIAS sqlite3_vendor)

# 4. simdjson
set(SIMDJSON_INSTALL OFF CACHE BOOL "" FORCE)
set(SIMDJSON_ENABLE_THREADS ON CACHE BOOL "" FORCE)
add_subdirectory(third_party/simdjson EXCLUDE_FROM_ALL)
if(TARGET simdjson)
    get_target_property(_simdjson_inc simdjson INTERFACE_INCLUDE_DIRECTORIES)
    if(_simdjson_inc)
        set_target_properties(simdjson PROPERTIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${_simdjson_inc}")
    endif()
endif()

# 5. yaml-cpp
set(YAML_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(YAML_MSVC_SHARED_RT ON CACHE BOOL "" FORCE)
set(YAML_CPP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(YAML_CPP_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(YAML_CPP_BUILD_CONTRIB OFF CACHE BOOL "" FORCE)
set(YAML_CPP_INSTALL OFF CACHE BOOL "" FORCE)
set(YAML_CPP_FORMAT_SOURCE OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/yaml-cpp EXCLUDE_FROM_ALL)
if(TARGET yaml-cpp)
    get_target_property(_yaml_inc yaml-cpp INTERFACE_INCLUDE_DIRECTORIES)
    if(_yaml_inc)
        set_target_properties(yaml-cpp PROPERTIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${_yaml_inc}")
    endif()
endif()

# 6. zlib (static)
set(ZLIB_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(ZLIB_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(ZLIB_BUILD_STATIC ON CACHE BOOL "" FORCE)
set(ZLIB_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/zlib EXCLUDE_FROM_ALL)
if(TARGET zlibstatic)
    get_target_property(_zlib_inc zlibstatic INTERFACE_INCLUDE_DIRECTORIES)
    if(_zlib_inc)
        set_target_properties(zlibstatic PROPERTIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${_zlib_inc}")
    endif()
endif()

# 7. Official iRacing SDK C++ headers
add_library(irsdk_headers INTERFACE)
target_include_directories(irsdk_headers SYSTEM INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/irsdk"
)

# 8. spdlog (asynchronous disk logger)
set(SPDLOG_INSTALL OFF CACHE BOOL "" FORCE)
set(SPDLOG_BUILD_EXAMPLE OFF CACHE BOOL "" FORCE)
set(SPDLOG_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(SPDLOG_SYSTEM_INCLUDES ON CACHE BOOL "" FORCE)
set(SPDLOG_MSVC_UTF8 ON CACHE BOOL "" FORCE)
add_subdirectory(third_party/spdlog EXCLUDE_FROM_ALL)
if(TARGET spdlog)
    get_target_property(_spdlog_inc spdlog INTERFACE_INCLUDE_DIRECTORIES)
    if(_spdlog_inc)
        set_target_properties(spdlog PROPERTIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${_spdlog_inc}")
    endif()
endif()

# Generate compile-time SemVer header and Windows VERSIONINFO resource
set(RACINGBUDDY_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/core/version.hpp.in"
    "${RACINGBUDDY_GENERATED_DIR}/core/version.hpp"
    @ONLY
)
if(WIN32)
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/racingbuddy.rc.in"
        "${RACINGBUDDY_GENERATED_DIR}/racingbuddy.rc"
        @ONLY
    )
endif()

# Core static library shared between application and test suite
add_library(racingbuddy_core STATIC
    src/core/foundation.cpp
    src/core/logger.cpp
    src/core/input_bindings.cpp
    src/core/input_manager.cpp
    src/cars/car_registry.cpp
    src/cars/toyota_gr86/gr86_guardrail.cpp
    src/cars/toyota_gr86/gr86_profile.cpp
    src/cars/generic_car/generic_profile.cpp
    src/core/session_info_parser.cpp
    src/core/ibt_reader.cpp
    src/core/garage61_importer.cpp
    src/core/irsdk_client.cpp
    src/core/telemetry_pipeline.cpp
    src/analysis/math_channels.cpp
    src/analysis/ghost_manager.cpp
    src/analysis/coaching_engine.cpp
    src/analysis/telemetry_interpreter.cpp
    src/analysis/stint_validator.cpp
    src/analysis/tire_calculator.cpp
    src/analysis/empirical_lab.cpp
    src/analysis/setup_diagnostics.cpp
    src/ai/setup_guardrail.cpp
    src/ai/llm_advisor.cpp
    src/audio/tts_engine.cpp
    src/audio/ptt_controller.cpp
    src/audio/voice_backends_advanced.cpp
    src/ui/telemetry_views.cpp
    src/ui/help_widget.cpp
    src/ui/interpretation_view.cpp
    src/ui/tire_visual_widget.cpp
    src/ui/suspension_visual_widget.cpp
    src/ui/empirical_lab_view.cpp
    src/ui/setup_view.cpp
    src/ui/settings_view.cpp
    src/ui/dashboard_panels.cpp
    src/ui/hud_layout.cpp
    src/ui/hud_renderer.cpp
    src/db/storage_repository.cpp
)

target_include_directories(racingbuddy_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${RACINGBUDDY_GENERATED_DIR}"
)

target_link_libraries(racingbuddy_core
    PUBLIC
        racingbuddy_warnings
        imgui::imgui
        implot::implot
        unofficial::sqlite3::sqlite3
        simdjson::simdjson
        yaml-cpp::yaml-cpp
        ZLIB::ZLIBSTATIC
        irsdk_headers
        spdlog::spdlog
)

if(WIN32)
    target_link_libraries(racingbuddy_core PUBLIC winhttp ole32 oleaut32 uuid dinput8 dxguid)
endif()

# Main executable
set(RACINGBUDDY_APP_SOURCES
    src/main.cpp
    src/ui/dx11_overlay.cpp
    src/ui/ui_controller.cpp
)
if(WIN32)
    list(APPEND RACINGBUDDY_APP_SOURCES "${RACINGBUDDY_GENERATED_DIR}/racingbuddy.rc")
endif()

add_executable(RacingBuddy ${RACINGBUDDY_APP_SOURCES})

target_link_libraries(RacingBuddy PRIVATE
    racingbuddy_core
    imgui::imgui
    implot::implot
)

if(WIN32)
    set_target_properties(RacingBuddy PROPERTIES WIN32_EXECUTABLE TRUE)
    if(MSVC)
        target_link_options(RacingBuddy PRIVATE "/ENTRY:mainCRTStartup")
    endif()
    target_link_libraries(RacingBuddy PRIVATE
        d3d11
        dxgi
        dwmapi
        dcomp
        winmm
        winhttp
        comdlg32
        shell32
    )
endif()

# Unit tests (Catch2 git submodule)
if(RACINGBUDDY_BUILD_TESTS)
    include(CTest)
    set(CATCH_INSTALL_DOCS OFF CACHE BOOL "" FORCE)
    set(CATCH_INSTALL_EXTRAS OFF CACHE BOOL "" FORCE)
    add_subdirectory(third_party/Catch2 EXCLUDE_FROM_ALL)
    list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/third_party/Catch2/extras")
    include(Catch)

    add_executable(racingbuddy_tests
        tests/test_phase0_foundation.cpp
        tests/test_ibt_and_math.cpp
        tests/test_storage_repository.cpp
        tests/test_ghost_manager.cpp
        tests/test_telemetry_interpreter.cpp
        tests/test_gr86_setup_and_tires.cpp
        tests/test_empirical_lab.cpp
        tests/test_ai_guardrail_and_clients.cpp
        tests/test_spsc_ghost_and_coaching.cpp
        tests/test_audio_queue.cpp
        tests/test_benchmarks_and_packaging.cpp
        tests/test_hud_layout.cpp
        tests/test_input_bindings.cpp
        tests/test_logger.cpp
        tests/test_car_registry_and_multicar.cpp
    )

    target_compile_definitions(racingbuddy_tests PRIVATE
        RACINGBUDDY_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    )

    target_link_libraries(racingbuddy_tests PRIVATE
        racingbuddy_core
        Catch2::Catch2WithMain
    )
    if(WIN32)
        target_link_libraries(racingbuddy_tests PRIVATE ws2_32)
    endif()

    catch_discover_tests(racingbuddy_tests)
endif()

# Installation layout for CPack / NSIS Windows x64 installer
include(GNUInstallDirs)
if(WIN32)
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION ".")
    set(CMAKE_INSTALL_UCRT_LIBRARIES TRUE)
    include(InstallRequiredSystemLibraries)
endif()

install(TARGETS RacingBuddy
    RUNTIME_DEPENDENCY_SET racingbuddy_runtime_deps
    RUNTIME DESTINATION "."
)

if(WIN32)
    install(RUNTIME_DEPENDENCY_SET racingbuddy_runtime_deps
        DESTINATION "."
        DIRECTORIES
            "$<TARGET_FILE_DIR:RacingBuddy>"
        PRE_EXCLUDE_REGEXES
            "^api-ms-win-.*"
            "^ext-ms-.*"
            "^azureattest.*"
            "^hvsifiletrust.*"
            "^[Vv][Cc][Rr][Uu][Nn][Tt][Ii][Mm][Ee].*"
            "^[Mm][Ss][Vv][Cc][Pp].*"
            "^[Cc][Oo][Nn][Cc][Rr][Tt].*"
            "^[Uu][Cc][Rr][Tt][Bb][Aa][Ss][Ee].*"
        POST_EXCLUDE_REGEXES
            ".*[/\\\\][Ss][Yy][Ss][Tt][Ee][Mm]32[/\\\\].*"
            ".*[/\\\\][Ww][Ii][Nn][Dd][Oo][Ww][Ss][/\\\\].*"
    )
endif()

install(FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/config.example.json"
    DESTINATION "."
)

install(DIRECTORY
    "${CMAKE_CURRENT_SOURCE_DIR}/db/migrations"
    DESTINATION "db"
)

# CPack configuration (Windows x64 NSIS Installer + Portable ZIP)
set(CPACK_PACKAGE_NAME "RacingBuddy")
set(CPACK_PACKAGE_VENDOR "RacingBuddy")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Native C++20 iRacing Companion App for Toyota GR86")
set(CPACK_PACKAGE_VERSION_MAJOR ${PROJECT_VERSION_MAJOR})
set(CPACK_PACKAGE_VERSION_MINOR ${PROJECT_VERSION_MINOR})
set(CPACK_PACKAGE_VERSION_PATCH ${PROJECT_VERSION_PATCH})
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "RacingBuddy")
set(CPACK_PACKAGE_EXECUTABLES "RacingBuddy;RacingBuddy")
set(CPACK_CREATE_DESKTOP_LINKS "RacingBuddy")

if(WIN32)
    set(CPACK_GENERATOR "NSIS;ZIP")
    set(CPACK_NSIS_PACKAGE_NAME "RacingBuddy ${PROJECT_VERSION}")
    set(CPACK_NSIS_DISPLAY_NAME "RacingBuddy")
    set(CPACK_NSIS_INSTALL_ROOT "$PROGRAMFILES64")
    set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)
    set(CPACK_NSIS_MODIFY_PATH OFF)
    set(CPACK_NSIS_EXECUTABLES_DIRECTORY ".")
    set(CPACK_NSIS_DEFINES "RequestExecutionLevel admin
!include \\\"x64.nsh\\\"")
    set(CPACK_NSIS_EXTRA_PREINSTALL_COMMANDS "
        \\\${IfNot} \\\${RunningX64}
            MessageBox MB_OK|MB_ICONSTOP \\\"RacingBuddy requiere Windows x64 (64-bit).\\\"
            Abort
        \\\${EndIf}
    ")
    set(CPACK_NSIS_EXTRA_UNINSTALL_COMMANDS "
        IfSilent +4 0
        MessageBox MB_YESNO|MB_ICONQUESTION \\\"Deseas conservar tus vueltas Ghost, setups y base de datos en \$LOCALAPPDATA\\\\RacingBuddy?\\\" IDYES +2
        RMDir /r \\\"\$LOCALAPPDATA\\\\RacingBuddy\\\"
    ")
    set(CPACK_PACKAGE_FILE_NAME "RacingBuddy-Setup-v${PROJECT_VERSION}-win64")
endif()

include(CPack)
