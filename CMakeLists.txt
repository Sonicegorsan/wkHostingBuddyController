cmake_minimum_required(VERSION 3.21)
set(CMAKE_SYSTEM_NAME Windows)
if(DEFINED ENV{MINGW32_ROOT} AND NOT "$ENV{MINGW32_ROOT}" STREQUAL "")
    set(_hbc_compiler_bin "$ENV{MINGW32_ROOT}/bin")
    find_program(
        CMAKE_C_COMPILER
        NAMES gcc
        REQUIRED
        PATHS "${_hbc_compiler_bin}"
        NO_DEFAULT_PATH
    )
    find_program(
        CMAKE_CXX_COMPILER
        NAMES g++
        REQUIRED
        PATHS "${_hbc_compiler_bin}"
        NO_DEFAULT_PATH
    )
    find_program(
        CMAKE_RC_COMPILER
        NAMES windres
        REQUIRED
        PATHS "${_hbc_compiler_bin}"
        NO_DEFAULT_PATH
    )
else()
    find_program(CMAKE_C_COMPILER NAMES i686-w64-mingw32-gcc gcc REQUIRED)
    find_program(CMAKE_CXX_COMPILER NAMES i686-w64-mingw32-g++ g++ REQUIRED)
    find_program(
        CMAKE_RC_COMPILER
        NAMES i686-w64-mingw32-windres windres
        REQUIRED
    )
endif()
project(wkHostingBuddyController VERSION 0.1.3 LANGUAGES C CXX)
if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(
        FATAL_ERROR
        "wkHostingBuddyController requires a 32-bit Windows toolchain"
    )
endif()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MINGW)
    add_link_options(-static -static-libgcc -static-libstdc++)
endif()

enable_language(RC)
set_property(
    DIRECTORY
    APPEND
    PROPERTY
        CMAKE_CONFIGURE_DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/minhook/LICENSE.txt"
)
file(
    READ "${CMAKE_CURRENT_SOURCE_DIR}/third_party/minhook/LICENSE.txt"
    HBC_MINHOOK_NOTICE
)
set(HBC_MINHOOK_NOTICE_PATH
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/minhook/LICENSE.txt"
)
configure_file(src/EmbeddedText.h.in generated/EmbeddedText.h @ONLY)
configure_file(src/BundledNotices.rc.in generated/BundledNotices.rc @ONLY)
add_library(
    minhook
    STATIC
    third_party/minhook/src/hook.c
    third_party/minhook/src/buffer.c
    third_party/minhook/src/trampoline.c
    third_party/minhook/src/hde/hde32.c
)
target_include_directories(minhook PUBLIC third_party/minhook/include)
add_library(
    wkHostingBuddyController
    SHARED
    src/dllmain.cpp
    src/Config.cpp
    src/Hooks.cpp
    src/Lobby.cpp
    src/Ownership.cpp
    src/Options.cpp
    src/Weapons.cpp
    src/Cheats.cpp
    src/Teams.cpp
    src/Extended.cpp
    src/Maps.cpp
    src/MapForecastHooks.cpp
    src/Schemes.cpp
    src/Roster.cpp
    src/RosterButton.cpp
    src/AgainButton.cpp
    src/HostSchemeLayout.cpp
    src/FrontendMetrics.cpp
    src/Hosting.cpp
    src/LobbyExitHooks.cpp
    "${CMAKE_CURRENT_BINARY_DIR}/generated/BundledNotices.rc"
)
target_link_libraries(
    wkHostingBuddyController
    PRIVATE minhook advapi32 version comctl32 gdi32
)
set_target_properties(wkHostingBuddyController PROPERTIES PREFIX "")
target_include_directories(
    wkHostingBuddyController
    PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated"
)
if(MINGW)
    target_link_options(
        wkHostingBuddyController
        PRIVATE $<$<CONFIG:Release>:-Wl,--strip-all>
    )
endif()
include(CTest)
if(BUILD_TESTING)
    function(hbc_test name)
        add_executable(hbc-${name} tests/${name}.cpp ${ARGN})
        target_include_directories(hbc-${name} PRIVATE src)
    endfunction()

    hbc_test(config src/Config.cpp)
    target_link_libraries(hbc-config PRIVATE advapi32 version)
    add_test(NAME optional_ini_and_bounded_diagnostic_log COMMAND hbc-config)

    hbc_test(executable-profile)
    target_link_libraries(hbc-executable-profile PRIVATE version)
    add_test(
        NAME executable_version_layout_and_rva_signatures
        COMMAND hbc-executable-profile
    )

    hbc_test(map-preview)
    add_test(NAME map_preview_first_click_and_history COMMAND hbc-map-preview)

    hbc_test(lobby-exit src/LobbyExitHooks.cpp)
    add_test(
        NAME accepted_lobby_exit_preserves_disconnect_background
        COMMAND hbc-lobby-exit
    )

    hbc_test(
        extended-init
        src/FrontendMetrics.cpp
        src/HostSchemeLayout.cpp
        src/Config.cpp
    )
    target_link_libraries(
        hbc-extended-init
        PRIVATE comctl32 gdi32 advapi32 version
    )
    add_test(
        NAME extended_binds_when_frontend_replaces_native_init
        COMMAND hbc-extended-init
    )

    hbc_test(map-forecast src/MapForecastHooks.cpp)
    add_test(
        NAME private_map_forecast_native_filename_abi
        COMMAND hbc-map-forecast
    )

    hbc_test(
        extended-disconnect
        src/FrontendMetrics.cpp
        src/HostSchemeLayout.cpp
        src/Config.cpp
    )
    target_link_libraries(
        hbc-extended-disconnect
        PRIVATE comctl32 gdi32 advapi32 version
    )
    add_test(
        NAME extended_disconnect_does_not_reenter_enable
        COMMAND hbc-extended-disconnect
    )

    hbc_test(map-import)
    add_test(NAME map_priority_during_scheme_import COMMAND hbc-map-import)

    hbc_test(translation)
    target_include_directories(
        hbc-translation
        PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated"
    )
    add_test(
        NAME game_language_external_utf8_translation
        COMMAND hbc-translation
    )

    hbc_test(hosting)
    add_test(NAME hosting_catalog_and_safe_commands COMMAND hbc-hosting)

    hbc_test(
        frontend
        src/FrontendMetrics.cpp
        src/HostSchemeLayout.cpp
        src/Config.cpp
    )
    target_link_libraries(hbc-frontend PRIVATE gdi32 advapi32 version)
    add_test(NAME adaptive_layout_and_indexed_graphics COMMAND hbc-frontend)

    hbc_test(roster-button src/Config.cpp)
    target_link_libraries(hbc-roster-button PRIVATE gdi32 advapi32 version)
    add_test(
        NAME memory_lamp_frames_palette_and_lifetime
        COMMAND hbc-roster-button
    )

    hbc_test(map-queue)
    add_test(
        NAME map_queue_batching_prediction_and_cancellation
        COMMAND hbc-map-queue
    )

    hbc_test(roster)
    add_test(
        NAME roster_identity_encoding_and_compact_team_numbers
        COMMAND hbc-roster
    )

    hbc_test(new-match)
    target_link_libraries(hbc-new-match PRIVATE comctl32)
    add_test(NAME new_match_waits_for_map_cleanup COMMAND hbc-new-match)

    hbc_test(native-host-buttons src/Config.cpp)
    target_link_libraries(hbc-native-host-buttons PRIVATE advapi32 version)
    target_include_directories(
        hbc-native-host-buttons
        PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated"
    )
    add_test(
        NAME native_host_buttons_layout_and_lifetime
        COMMAND hbc-native-host-buttons
    )

    hbc_test(queue)
    add_test(NAME confirmed_queue_coalescing_and_cancellation COMMAND hbc-queue)

    hbc_test(schemes)
    add_test(
        NAME scheme_versions_normalization_and_sequential_diff
        COMMAND hbc-schemes
    )

    hbc_test(
        scheme-session
        src/FrontendMetrics.cpp
        src/HostSchemeLayout.cpp
        src/Config.cpp
    )
    target_include_directories(
        hbc-scheme-session
        PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated"
    )
    target_link_libraries(
        hbc-scheme-session
        PRIVATE comctl32 gdi32 advapi32 version
    )
    add_test(
        NAME scheme_import_round_return_and_replacement
        COMMAND hbc-scheme-session
    )

    hbc_test(maps)
    add_test(NAME map_commands_buffers_and_editor_limits COMMAND hbc-maps)

    hbc_test(extended)
    add_test(NAME extended_fixed_units_and_input COMMAND hbc-extended)

    hbc_test(teams)
    add_test(NAME team_commands_and_native_ranges COMMAND hbc-teams)

    hbc_test(weapons)
    add_test(NAME weapon_grid_and_command_units COMMAND hbc-weapons)

    hbc_test(menu)
    add_test(NAME options_menu_commands_and_wire_values COMMAND hbc-menu)

    hbc_test(settings)
    add_test(NAME settings_units_and_native_cycles COMMAND hbc-settings)

    hbc_test(ownership src/Ownership.cpp)
    add_test(NAME session_ownership_evidence COMMAND hbc-ownership)

    hbc_test(selection)
    add_test(NAME native_selection_boundaries COMMAND hbc-selection)

    hbc_test(smoke)
    target_include_directories(
        hbc-smoke
        PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated"
    )
    add_dependencies(hbc-smoke wkHostingBuddyController)
    add_test(
        NAME unsupported_executable_installs_no_hooks
        COMMAND hbc-smoke $<TARGET_FILE:wkHostingBuddyController>
    )
endif()

file(
    GENERATE OUTPUT
        "${CMAKE_CURRENT_BINARY_DIR}/generated/wkHostingBuddyController.ini"
    CONTENT
        [=[; Default settings. Restart W:A after editing.

[General]
; 0 disables the module.
EnableModule=1

; Enable HBC automatically in your HostingBuddy lobby.
; 0 requires /hbc on each time.
AutoEnable=1

; Allow HBC to send commands to HostingBuddy.
AllowLive=1

; Show changes immediately while waiting for HostingBuddy.
; 0 shows only confirmed settings.
OptimisticUI=1

; 0: interactive host lamp. 1: Start / Next Round buttons.
NativeHostButtons=0

; Enable the scheme dropdown in the lobby.
NativeSchemeSelector=1

; Schemes use the game's User\Schemes folder by default.
; Uncomment and change the path to use another folder.
;SchemesDirectory=D:\Games\Worms Armageddon\User\Schemes

[Debug]
; Write Data\hbc.log for troubleshooting.
; At 4 MiB the log is replaced, keeping one backup.
LogToFile=0
]=]
    NEWLINE_STYLE LF
)
install(
    FILES
        "$<TARGET_FILE:wkHostingBuddyController>"
        "${CMAKE_CURRENT_BINARY_DIR}/generated/wkHostingBuddyController.ini"
    DESTINATION .
)
set(CPACK_GENERATOR ZIP)
set(CPACK_SOURCE_GENERATOR "")
set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY OFF)
set(CPACK_PACKAGE_FILE_NAME "${PROJECT_NAME}-${PROJECT_VERSION}-win32")
include(CPack)
