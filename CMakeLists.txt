cmake_minimum_required(VERSION 3.24)

# Apple Silicon architecture handling
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin")
    execute_process(COMMAND sysctl -n hw.optional.arm64
        OUTPUT_VARIABLE _helm_arm64 OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(_helm_arm64 STREQUAL "1")
        if(NOT CMAKE_OSX_ARCHITECTURES)
            set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "")
        endif()
        if(NOT VCPKG_TARGET_TRIPLET)
            set(VCPKG_TARGET_TRIPLET "arm64-osx" CACHE STRING "")
        endif()
    endif()
endif()

# vcpkg toolchain detection (top-level subproject builds only; prebuilt libbro
# carries its dependencies via BRO_VCPKG_INSTALLED_DIR on non-Windows).
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR
   AND NOT DEFINED CMAKE_TOOLCHAIN_FILE
   AND NOT (NOT CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows" AND DEFINED bro_DIR AND NOT HELM_STATIC_ENGINE))
    if(DEFINED ENV{VCPKG_ROOT})
        set(_helm_vcpkg "$ENV{VCPKG_ROOT}")
    else()
        foreach(_c "$ENV{HOME}/vcpkg" "${CMAKE_CURRENT_SOURCE_DIR}/../vcpkg" "D:/vcpkg" "C:/vcpkg"
                   "/opt/vcpkg" "/usr/local/vcpkg")
            if(EXISTS "${_c}/scripts/buildsystems/vcpkg.cmake")
                set(_helm_vcpkg "${_c}")
                break()
            endif()
        endforeach()
    endif()
    if(DEFINED _helm_vcpkg)
        message(STATUS "helm: vcpkg toolchain from ${_helm_vcpkg}")
        set(CMAKE_TOOLCHAIN_FILE "${_helm_vcpkg}/scripts/buildsystems/vcpkg.cmake" CACHE STRING "")
    endif()
endif()

project(helm VERSION 0.1.0 LANGUAGES C CXX)

# Objective-C and Objective-C++ at the top level on Apple, as bro's own
# CMakeLists does: enabled first inside a subproject (bro's Metal and
# CoreAudio code, SDL's .m sources), their CMAKE_OBJC*_ variables come out
# wrong for the other targets, and SDL's .m files compile as Objective-C++
# with a C++ -std, which clang refuses.
if(APPLE)
    enable_language(OBJC OBJCXX)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ---- bro engine resolution ---------------------------------------------------
# A bro_dependency (cmake/bro_deps.cmake): the ../bro working tree beside this
# repo, else the head of bro's main (a release tag: the commit
# cmake/bro_lock.cmake locks), fetched at configure;
# -DFETCHCONTENT_SOURCE_DIR_BRO=<path> picks another tree. bro declares every
# library it builds itself, so helm declares only bro.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/bro_deps.cmake)

# How helm links the engine (bro BUILDING.md, "The engine library"):
#
#   * Linux and macOS: libbro, the engine as one shared library, so helm and
#     every app it launches map one copy of the engine's code. With
#     -Dbro_DIR=<a bro build tree> helm links THAT tree's libbro: the one the
#     installed apps run on (their executables load it), which is what makes
#     the sharing real. halo's live build is configured that way, against
#     ~/projects/bro/build-release. Without it, bro is built here as a
#     subproject and helm links that libbro.
#   * Windows: libbro.dll exports only bro's C entry points, so helm links the
#     engine's static libraries, as before.
#   * -DHELM_STATIC_ENGINE=ON links the static libraries everywhere (a
#     subproject build): one self-contained helm, and the baseline to compare
#     the shared engine against.
option(HELM_STATIC_ENGINE "Link the engine's static libraries instead of libbro" OFF)
if(NOT WIN32 AND bro_DIR AND NOT HELM_STATIC_ENGINE)
    find_package(bro CONFIG REQUIRED)
    message(STATUS "helm: linking libbro of the bro build at ${BRO_BINARY_DIR}")
    set(BRO_DIR "${BRO_SOURCE_DIR}")
    set(HELM_ENGINE bro::libbro)
    set(HELM_PREBUILT_BRO ON)
    if(BRO_VCPKG_INSTALLED_DIR AND EXISTS "${BRO_VCPKG_INSTALLED_DIR}")
        list(APPEND CMAKE_PREFIX_PATH "${BRO_VCPKG_INSTALLED_DIR}")
    endif()
else()
    # bro's own bro and bro-headless, built with the engine they run on:
    # test_permissions.js and test_permission_prompt.js drive them (below).
    set(BRO_BUILD_EXECUTABLES ON)
    bro_dependency(bro GITHUB wlejon/bro TARGET bro_engine)
    set(BRO_DIR "${bro_SOURCE_DIR}")
    if(WIN32 OR HELM_STATIC_ENGINE)
        set(HELM_ENGINE bro_windowed bro_engine bro_bronze_host bro_bronze_js bronze::runtime_shared)
    else()
        set(HELM_ENGINE bro::libbro)
    endif()
    set(HELM_PREBUILT_BRO OFF)
endif()

# ---- desktop host layer (desktop APIs + Bronze JS desktop modules) -----------
add_subdirectory(src/desktop)

# ---- helm sources & executables ----------------------------------------------
set(HELM_COMMON_SOURCES
    src/paths.cpp
)

# Windowed desktop application executable
add_executable(helm WIN32
    src/main.cpp
    ${HELM_COMMON_SOURCES}
)
target_include_directories(helm PRIVATE "${BRO_DIR}/src" "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(helm PRIVATE HELM_VERSION="${PROJECT_VERSION}")
target_link_libraries(helm PRIVATE helm_desktop ${HELM_ENGINE})

# Headless desktop application test driver executable
add_executable(helm-headless
    src/headless_main.cpp
    ${HELM_COMMON_SOURCES}
)
target_include_directories(helm-headless PRIVATE "${BRO_DIR}/src" "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(helm-headless PRIVATE
    HELM_VERSION="${PROJECT_VERSION}"
    HELM_SOURCE_UI_DIR="${CMAKE_CURRENT_SOURCE_DIR}/ui"
)
target_link_libraries(helm-headless PRIVATE helm_desktop ${HELM_ENGINE})
if(NOT HELM_PREBUILT_BRO)
    # bronze's runtime (and libbro) staged beside the executables, found
    # through $ORIGIN. A prebuilt bro's libraries are found where they are:
    # their absolute directory is in the build tree's rpath.
    bro_bronze_stage_runtime(helm)
    bro_bronze_stage_runtime(helm-headless)
elseif(TARGET bro::bromux)
    # A terminal's persistent sessions start bromux from beside the
    # executable; a subproject bro builds it here, a prebuilt one in its own
    # tree, so it is copied over.
    foreach(_helm_exe helm helm-headless)
        add_custom_command(TARGET ${_helm_exe} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:bro::bromux>" "$<TARGET_FILE_DIR:${_helm_exe}>"
            VERBATIM)
    endforeach()
endif()

if(MSVC)
    target_link_options(helm PRIVATE /STACK:33554432 /ENTRY:mainCRTStartup)
    target_link_options(helm-headless PRIVATE /STACK:33554432)
endif()
if(WIN32)
    target_link_libraries(helm PRIVATE ws2_32 advapi32 shell32 ole32)
    target_link_libraries(helm-headless PRIVATE ws2_32 advapi32 shell32 ole32)
endif()

# Stage ui/ beside the executables in build tree
add_custom_target(helm_stage_ui ALL
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/ui"
        "$<TARGET_FILE_DIR:helm>/ui"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/ui"
        "$<TARGET_FILE_DIR:helm>/system/helm"
    COMMENT "Staging ui/ beside helm executable"
)
add_dependencies(helm helm_stage_ui)
add_dependencies(helm-headless helm_stage_ui)

# ---- Installation -------------------------------------------------------------
include(GNUInstallDirs)
install(TARGETS helm helm-headless RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
# system/ beside the executable is where bro trusts a shell app to live.
install(DIRECTORY ui/ DESTINATION ${CMAKE_INSTALL_BINDIR}/system/helm)
if(NOT HELM_PREBUILT_BRO)
    install(FILES $<TARGET_FILE:bronze_runtime_shared> DESTINATION ${CMAKE_INSTALL_BINDIR})
    if(NOT WIN32 AND NOT HELM_STATIC_ENGINE)
        install(FILES $<TARGET_FILE:libbro> DESTINATION ${CMAKE_INSTALL_BINDIR})
        foreach(_pack_tgt IN LISTS BRO_SHARED_PACK_TARGETS)
            if(TARGET ${_pack_tgt})
                install(FILES $<TARGET_FILE:${_pack_tgt}> DESTINATION ${CMAKE_INSTALL_BINDIR})
            endif()
        endforeach()
    endif()
endif()

# ---- Tests --------------------------------------------------------------------
enable_testing()
# Tests that need real Wayland clients (test_frames.js) spawn brocompositor's
# test client from here; they skip when it is absent.
set(BC_TEST_CLIENT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../brocompositor/build-release/tests"
    CACHE PATH "Directory holding brocompositor's bc_wl_client test client")
# test_permissions.js changes the grant store from other processes with bro's
# own executables from bro's build beside helm (`bro --revoke-app`,
# `--dev-mode`, a fake app picking files in bro-headless), and
# test_permission_prompt.js runs fake apps in bro-headless that ask helm's
# prompt; each skips without them. A subproject build has its own, built with
# its engine, and uses those; never a tree beside it, which can be months old.
set(_bro_cli "")
if(TARGET bro AND TARGET bro-headless)
    set(_bro_cli "$<TARGET_FILE:bro>")
    # bro is added EXCLUDE_FROM_ALL: built with the test runner, as it is used.
    add_dependencies(helm-headless bro bro-headless)
endif()
foreach(_c "${BRO_BINARY_DIR}/Release/bro.exe" "${BRO_BINARY_DIR}/bro.exe" "${BRO_BINARY_DIR}/bro"
           "${BRO_DIR}/build/Release/bro.exe" "${BRO_DIR}/build-release/bro" "${BRO_DIR}/build/bro")
    if(NOT _bro_cli AND EXISTS "${_c}")
        set(_bro_cli "${_c}")
    endif()
endforeach()
set(HELM_BRO_CLI "${_bro_cli}" CACHE FILEPATH "bro executable test_permissions.js runs for its outside changes" FORCE)
file(GLOB _helm_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_*.js")
# Each test's config and home live in the temp directory, not the build tree:
# a single-config build puts helm-headless in the build directory itself, and
# the folder bro runs from is bro's own, which no app writes (docs/apps.md,
# Permissions), so a home under it could not be written.
if(DEFINED ENV{TMPDIR})
    set(_helm_tmp "$ENV{TMPDIR}")
elseif(WIN32 AND DEFINED ENV{TEMP})
    set(_helm_tmp "$ENV{TEMP}")
else()
    set(_helm_tmp "/tmp")
endif()
file(TO_CMAKE_PATH "${_helm_tmp}" _helm_tmp)
string(MD5 _helm_build_hash "${CMAKE_CURRENT_BINARY_DIR}")
string(SUBSTRING "${_helm_build_hash}" 0 10 _helm_build_hash)
set(_helm_cfg_root "${_helm_tmp}/helm-test-config-${_helm_build_hash}")
foreach(_t IN LISTS _helm_tests)
    get_filename_component(_name "${_t}" NAME_WE)
    string(REGEX REPLACE "^test_" "" _name "${_name}")
    set(_cfg "${_helm_cfg_root}/${_name}")
    add_test(NAME clean-${_name} COMMAND "${CMAKE_COMMAND}" -E rm -rf "${_cfg}")
    set_tests_properties(clean-${_name} PROPERTIES FIXTURES_SETUP cfg-${_name})
    add_test(NAME ui-${_name}
             COMMAND helm-headless --width 1920 --height 1080
                     "${CMAKE_CURRENT_SOURCE_DIR}/ui" "${_t}")
    # bro.conf is under XDG_CONFIG_HOME on Linux and %APPDATA% on Windows;
    # BRO_APP_HOME isolates it everywhere. Set all three.
    set(_env "HELM_CONFIG_DIR=${_cfg};XDG_CONFIG_HOME=${_cfg}/xdg;APPDATA=${_cfg}/appdata;BRO_APP_HOME=${_cfg}/home;HELM_TEST=1")
    if(_name STREQUAL "frames")
        # The DRM shell host's compositor and input router, headless.
        list(APPEND _env "BRO_HEADLESS_COMPOSITOR=1" "BC_TEST_CLIENT_DIR=${BC_TEST_CLIENT_DIR}")
    elseif((_name STREQUAL "permissions" OR _name STREQUAL "permission_prompt") AND HELM_BRO_CLI)
        list(APPEND _env "BRO_CLI=${HELM_BRO_CLI}")
    endif()
    set_tests_properties(ui-${_name} PROPERTIES
        ENVIRONMENT "${_env}"
        FIXTURES_REQUIRED cfg-${_name}
        SKIP_RETURN_CODE 77
        TIMEOUT 180)
endforeach()

# Desktop API & module tests (migrated from bro into helm).
set(_helm_desktop_grants "declared,files,net,spawn,mic,env,mpris,wl,displays,clip,pulse,remote,screen,schedule,sys.power,sys.audio,sys.network,sys.bluetooth,sys.notifications,sys.tray,sys.processes,sys.journal,sys.disks,shell,compositor,seat,cred,portal,permissions")
file(GLOB_RECURSE _helm_desktop_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/desktop/*/test_*.js")
foreach(_dt IN LISTS _helm_desktop_tests)
    get_filename_component(_dt_dir "${_dt}" DIRECTORY)
    get_filename_component(_dt_group "${_dt_dir}" NAME)
    get_filename_component(_dt_name "${_dt}" NAME_WE)
    string(REGEX REPLACE "^test_" "" _dt_name "${_dt_name}")
    set(_dt_id "desktop-${_dt_group}-${_dt_name}")
    set(_dt_cfg "${_helm_cfg_root}/${_dt_id}")
    add_test(NAME clean-${_dt_id} COMMAND "${CMAKE_COMMAND}" -E rm -rf "${_dt_cfg}")
    set_tests_properties(clean-${_dt_id} PROPERTIES FIXTURES_SETUP cfg-${_dt_id})
    add_test(NAME ${_dt_id}
             COMMAND helm-headless --width 1280 --height 800
                     --grant "${_helm_desktop_grants}"
                     "${CMAKE_CURRENT_SOURCE_DIR}/tests/desktop/test_app" "${_dt}"
             WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(${_dt_id} PROPERTIES
        ENVIRONMENT "BRO_APP_HOME=${_dt_cfg}/home;XDG_DATA_HOME=${_dt_cfg}/xdg-data;XDG_CONFIG_HOME=${_dt_cfg}/xdg;APPDATA=${_dt_cfg}/appdata;HELM_HEADLESS=$<TARGET_FILE:helm-headless>;BRO_HEADLESS=$<TARGET_FILE:helm-headless>;HELM_TEST=1"
        FIXTURES_REQUIRED cfg-${_dt_id}
        SKIP_RETURN_CODE 77
        TIMEOUT 120)
endforeach()

if(TARGET bronze)
    add_test(NAME bronze-check
             COMMAND $<TARGET_FILE:bronze> check "${CMAKE_CURRENT_SOURCE_DIR}/ui/js/shell.js")
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../bronze/build/src/cli/bronze")
    add_test(NAME bronze-check
             COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/../bronze/build/src/cli/bronze" check
                     "${CMAKE_CURRENT_SOURCE_DIR}/ui/js/shell.js")
endif()

if(UNIX AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/scripts/sync-desktop-libs.sh")
    add_test(NAME desktop-libs-sync-check
             COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/scripts/sync-desktop-libs.sh" --check --skip-if-missing)
    set_tests_properties(desktop-libs-sync-check PROPERTIES SKIP_RETURN_CODE 77)
endif()
