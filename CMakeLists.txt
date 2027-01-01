# Dragon Ball Z: Burst Limit Recompiled
#
# SDK boilerplate lives in generated/rexglue.cmake. The ReXGlue SDK is taken
# from thirdparty/rexglue-sdk (git submodule) unless REXSDK_DIR is set.

cmake_minimum_required(VERSION 3.25)
project(burstlimit LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT REXSDK_DIR AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk/CMakeLists.txt")
    set(REXSDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk" CACHE PATH
        "Path to rexglue-sdk source tree")
endif()

include(generated/rexglue.cmake)

set(BURSTLIMIT_SOURCES
    src/main.cpp
    src/burstlimit_achievements.cpp
    src/burstlimit_branding.cpp
    src/burstlimit_buttons.cpp
    src/burstlimit_buttonmap.cpp
    src/burstlimit_buttonscreen.cpp
    src/burstlimit_camera.cpp
    src/burstlimit_cpk.cpp
    src/burstlimit_agree.cpp
    src/burstlimit_feel.cpp
    src/burstlimit_loadwait.cpp
    src/burstlimit_forms.cpp
    src/burstlimit_ultimates.cpp
    src/burstlimit_install.cpp
    src/burstlimit_kicharge.cpp
    src/burstlimit_launcher.cpp
    src/burstlimit_texpack.cpp
    src/burstlimit_discord.cpp
    src/burstlimit_crates.cpp
    src/burstlimit_dragon.cpp
    src/burstlimit_tail.cpp
    src/burstlimit_drama.cpp
    src/burstlimit_exit.cpp
    src/burstlimit_menuart.cpp
    src/burstlimit_menusound.cpp
    src/burstlimit_mods.cpp
    src/burstlimit_native.cpp
    src/burstlimit_native_device.cpp
    src/burstlimit_native_scope.cpp
    src/burstlimit_netinput.cpp
    src/burstlimit_online.cpp
    src/burstlimit_modmusic.cpp
    src/burstlimit_modstage.cpp
    src/burstlimit_modstage_menu.cpp
    src/burstlimit_online_rules.cpp
    src/burstlimit_patches.cpp
    src/burstlimit_quickfight.cpp
    src/burstlimit_rb2.cpp
    src/burstlimit_ranked.cpp
    src/burstlimit_saves.cpp
    src/burstlimit_signin.cpp
    src/burstlimit_slots.cpp
    src/burstlimit_stages.cpp
    src/burstlimit_stagechange.cpp
    src/burstlimit_texreg.cpp
    src/burstlimit_training.cpp
    src/burstlimit_widescreen.cpp
)

if(WIN32)
    # Exe / window / taskbar icon.
    enable_language(RC)
    list(APPEND BURSTLIMIT_SOURCES res/burstlimit.rc)
    add_executable(burstlimit WIN32 ${BURSTLIMIT_SOURCES})
else()
    add_executable(burstlimit ${BURSTLIMIT_SOURCES})
endif()

rexglue_setup_target(burstlimit GPU_PLUGINS xenos)

# Online version string: the lobby only lists rooms between identical strings.
# Release tag + git hash; a build id when the tree isn't a git checkout (point
# BURSTLIMIT_GIT_DIR at one to use its tag and hash).
set(BURSTLIMIT_VERSION_OVERRIDE "" CACHE STRING "Online version string (empty = git tag + hash)")
set(BURSTLIMIT_GIT_DIR "" CACHE PATH "Git checkout that names this build (default: the source tree)")
set(_bl_version "${BURSTLIMIT_VERSION_OVERRIDE}")
if(NOT _bl_version)
    set(_bl_git_dir "${CMAKE_CURRENT_SOURCE_DIR}")
    if(BURSTLIMIT_GIT_DIR)
        set(_bl_git_dir "${BURSTLIMIT_GIT_DIR}")
    endif()
    find_package(Git QUIET)
    set(_bl_hash "")
    set(_bl_tag "")
    if(GIT_FOUND)
        execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${_bl_git_dir}" rev-parse --short HEAD
            OUTPUT_VARIABLE _bl_hash OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET
            RESULT_VARIABLE _bl_hash_result)
        if(NOT _bl_hash_result EQUAL 0)
            set(_bl_hash "")
        endif()
        execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${_bl_git_dir}" describe --tags
            --match "v[0-9]*" --abbrev=0
            OUTPUT_VARIABLE _bl_tag OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET
            RESULT_VARIABLE _bl_tag_result)
        if(NOT _bl_tag_result EQUAL 0)
            set(_bl_tag "")
        endif()
    endif()
    if(_bl_hash AND _bl_tag)
        set(_bl_version "${_bl_tag}+${_bl_hash}")
    elseif(_bl_hash)
        set(_bl_version "g${_bl_hash}")
    else()
        string(TIMESTAMP _bl_stamp "%Y%m%d%H%M" UTC)
        set(_bl_version "build${_bl_stamp}")
    endif()
endif()
message(STATUS "Online version: burstlimit-${_bl_version}")
target_compile_definitions(burstlimit PRIVATE "BURSTLIMIT_VERSION=\"${_bl_version}\"")

# ReXGlue UI sources use ImGui directly.
target_link_libraries(burstlimit PRIVATE imgui::imgui)
# stb_image's zlib decoder (save import reads compressed zips).
target_include_directories(burstlimit PRIVATE "${REXSDK_DIR}/thirdparty/stb")
# nlohmann/json (the start screen reads the lobby's room list).
target_include_directories(burstlimit PRIVATE "${REXSDK_DIR}/thirdparty/inja/third_party/include")
if(WIN32)
    target_link_libraries(burstlimit PRIVATE shell32)
endif()

# Download HD Texture Pack: extracts .rar (RAR5) / .zip / .7z in the game with libarchive (BSD
# licence) - Windows 10's own tar.exe has no RAR5 and Wine / Proton have no tar.exe. Point
# BURSTLIMIT_LIBARCHIVE_ROOT at a static libarchive, e.g. vcpkg's
# "libarchive[core,lzma]:x64-windows-static-md" (C:/vcpkg/installed/x64-windows-static-md).
# Without it the system tar.exe is used.
set(BURSTLIMIT_LIBARCHIVE_ROOT "" CACHE PATH "Static libarchive prefix (include/, lib/archive.lib, zlib.lib, lzma.lib)")
if(WIN32 AND BURSTLIMIT_LIBARCHIVE_ROOT)
    target_include_directories(burstlimit PRIVATE "${BURSTLIMIT_LIBARCHIVE_ROOT}/include")
    target_compile_definitions(burstlimit PRIVATE BURSTLIMIT_HAVE_LIBARCHIVE LIBARCHIVE_STATIC)
    target_link_libraries(burstlimit PRIVATE
        "${BURSTLIMIT_LIBARCHIVE_ROOT}/lib/archive.lib"
        "${BURSTLIMIT_LIBARCHIVE_ROOT}/lib/zlib.lib"
        "${BURSTLIMIT_LIBARCHIVE_ROOT}/lib/lzma.lib"
        bcrypt advapi32 crypt32)
    message(STATUS "HD texture pack extraction: libarchive (${BURSTLIMIT_LIBARCHIVE_ROOT})")
endif()
target_include_directories(burstlimit PRIVATE "${CMAKE_BINARY_DIR}/rexglue-sdk/include")

# The default achievement sounds (achievement_sound = "tiers"; trophy sounds by
# Spade, free): sounds\trophy_*.mp3 next to the exe, their credit in licenses\.
set(BURSTLIMIT_TROPHY_SOUNDS
    "${CMAKE_CURRENT_SOURCE_DIR}/res/sounds/trophy_bronze.mp3"
    "${CMAKE_CURRENT_SOURCE_DIR}/res/sounds/trophy_silver.mp3"
    "${CMAKE_CURRENT_SOURCE_DIR}/res/sounds/trophy_gold.mp3"
    "${CMAKE_CURRENT_SOURCE_DIR}/res/sounds/trophy_platinum.mp3")
add_custom_command(TARGET burstlimit POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:burstlimit>/sounds"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${BURSTLIMIT_TROPHY_SOUNDS}
            "$<TARGET_FILE_DIR:burstlimit>/sounds"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:burstlimit>/licenses"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/res/sounds/CREDITS.txt"
            "$<TARGET_FILE_DIR:burstlimit>/licenses/trophy-sounds-CREDITS.txt"
    VERBATIM)
