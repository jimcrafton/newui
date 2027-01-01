cmake_minimum_required(VERSION 3.24)
project(newui VERSION 0.1.0 LANGUAGES CXX)

# Windows, macOS, iOS and Linux (docs/linux-wayland-port-plan.md). include/newui/platform.h refuses anything else too.
if(NOT WIN32 AND NOT APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "newui builds on Windows, macOS, iOS and Linux, not ${CMAKE_SYSTEM_NAME}")
endif()

if(APPLE)
    enable_language(OBJCXX)
    set(CMAKE_OBJCXX_STANDARD 17)
    set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# macOS: every executable and app is signed with the hardened runtime (what notarization requires), plus cmake/macos.entitlements, which
# carries the JIT entitlement Blend2D needs under it. The signing identity stays the Xcode default (ad hoc, "-") until a developer
# identity is chosen: pass -DCMAKE_XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY="Developer ID Application: ..." and -DCMAKE_XCODE_ATTRIBUTE_DEVELOPMENT_TEAM=...
# to sign for distribution. Debug builds still get get-task-allow from Xcode, so they can be debugged.
if(APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(CMAKE_XCODE_ATTRIBUTE_ENABLE_HARDENED_RUNTIME YES)
    set(CMAKE_XCODE_ATTRIBUTE_CODE_SIGN_ENTITLEMENTS "${CMAKE_CURRENT_SOURCE_DIR}/cmake/macos.entitlements")
endif()

# Version header (Major.Minor.Release.Build)
# ============================================
# Build advances by 1 every time the project is *built*, not just
# configured - so this can't be a plain configure_file() (which only runs
# once, at `cmake` configure time). Instead newui_version is a custom
# target with no declared OUTPUT, so every generator (Ninja, MSBuild, Make)
# treats it as always out-of-date and reruns it on every build.
#
# Build rolls over at 9999 into Release, Release rolls over at 999 into
# Minor, Minor rolls over at 99 into Major (see GenerateVersion.cmake) -
# so Major/Minor/Release aren't fixed at configure time either; they're
# state that can change purely from accumulated builds. That state is
# persisted in VERSION.state at the repo root - deliberately a *tracked*
# source-tree file, not a build-tree one, so version progression survives
# a `build/` wipe-and-reconfigure. project(VERSION) above only seeds
# VERSION.state the very first time it's created.
add_custom_target(newui_version ALL
    COMMAND ${CMAKE_COMMAND}
        -DINITIAL_MAJOR=${newui_VERSION_MAJOR}
        -DINITIAL_MINOR=${newui_VERSION_MINOR}
        -DINITIAL_RELEASE=${newui_VERSION_PATCH}
        -DSTATE_FILE=${CMAKE_CURRENT_SOURCE_DIR}/VERSION.state
        -DIN_FILE=${CMAKE_CURRENT_SOURCE_DIR}/include/newui/version.h.in
        -DOUT_FILE=${CMAKE_CURRENT_BINARY_DIR}/include/newui/version.h
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/GenerateVersion.cmake
    BYPRODUCTS ${CMAKE_CURRENT_BINARY_DIR}/include/newui/version.h
    COMMENT "Generating newui/version.h (incrementing build number)"
    VERBATIM
)

# Blend2D - Dependency
# ====================
# Vendored under 3rdparty/ as a permanent part of the project (commit
# 6dbc2cefbc996379e07104e34519a440b49b15d7). asmjit is Blend2D's required
# JIT dependency, vendored alongside it (commit
# 0bd5787b54b575ed94bf32ac452153b34385c514); Blend2D's own CMakeLists.txt
# add_subdirectory()s whatever ASMJIT_DIR points to.
# Another Blend2D or asmjit can be used instead: README.md, "Using another Blend2D".

set(NEWUI_BLEND2D_DIR ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/blend2d CACHE PATH "Blend2D's source folder")
set(NEWUI_ASMJIT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/asmjit CACHE PATH "The source folder of the asmjit Blend2D is built with")

foreach(needed CMakeLists.txt blend2d/blend2d.h)
    if(NOT EXISTS "${NEWUI_BLEND2D_DIR}/${needed}")
        message(FATAL_ERROR "newui: NEWUI_BLEND2D_DIR is not a Blend2D source folder: \"${NEWUI_BLEND2D_DIR}\" has no ${needed}")
    endif()
endforeach()
if(NOT EXISTS "${NEWUI_ASMJIT_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "newui: NEWUI_ASMJIT_DIR is not an asmjit source folder: \"${NEWUI_ASMJIT_DIR}\" has no CMakeLists.txt")
endif()

# For the parent project too (reflectgen's include folders, for one).
set(NEWUI_BLEND2D_INCLUDE_DIR ${NEWUI_BLEND2D_DIR} CACHE INTERNAL "Blend2D's include folder")

# Checked again when the folder or its format.h is another one.
set(newui_blend2d_formats "")
if(EXISTS "${NEWUI_BLEND2D_DIR}/blend2d/core/format.h")
    file(SHA256 "${NEWUI_BLEND2D_DIR}/blend2d/core/format.h" newui_blend2d_formats)
endif()
if(NOT "${NEWUI_BLEND2D_DIR}|${newui_blend2d_formats}" STREQUAL "${NEWUI_BLEND2D_CHECKED}")
    unset(NEWUI_BLEND2D_HAS_FLOAT CACHE)
endif()
include(CheckCXXSourceCompiles)
include(CMakePushCheckState)
cmake_push_check_state(RESET)
set(CMAKE_REQUIRED_INCLUDES ${NEWUI_BLEND2D_DIR})
set(CMAKE_REQUIRED_DEFINITIONS -DBL_STATIC)
set(CMAKE_REQUIRED_QUIET ON)
set(newui_try_compile_target_type ${CMAKE_TRY_COMPILE_TARGET_TYPE})
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
check_cxx_source_compiles("#include <blend2d/blend2d.h>
BLFormat floatFormat() { return BL_FORMAT_PRGB128F; }" NEWUI_BLEND2D_HAS_FLOAT)
set(CMAKE_TRY_COMPILE_TARGET_TYPE ${newui_try_compile_target_type})
cmake_pop_check_state()
set(NEWUI_BLEND2D_CHECKED "${NEWUI_BLEND2D_DIR}|${newui_blend2d_formats}" CACHE INTERNAL "What NEWUI_BLEND2D_HAS_FLOAT was checked for")

file(REAL_PATH "${NEWUI_BLEND2D_DIR}" newui_blend2d_chosen)
file(REAL_PATH "${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/blend2d" newui_blend2d_vendored)
if(newui_blend2d_chosen STREQUAL newui_blend2d_vendored)
    set(newui_blend2d_kind "vendored")
else()
    set(newui_blend2d_kind "external")
endif()
if(NEWUI_BLEND2D_HAS_FLOAT)
    set(newui_blend2d_pixels "float pixels")
else()
    set(newui_blend2d_pixels "no float pixels")
endif()
message(STATUS "newui: Blend2D from ${NEWUI_BLEND2D_DIR} (${newui_blend2d_kind}), ${newui_blend2d_pixels}")

set(BLEND2D_STATIC ON CACHE BOOL "" FORCE)
set(ASMJIT_DIR ${NEWUI_ASMJIT_DIR} CACHE PATH "" FORCE)

add_subdirectory(${NEWUI_BLEND2D_DIR} ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/blend2d)

# A newer Blend2D is C++20 and asks it of everything that links it; its headers are used from C++17 here and in the projects above.
foreach(newui_blend2d_target blend2d asmjit)
    if(TARGET ${newui_blend2d_target})
        set_property(TARGET ${newui_blend2d_target} PROPERTY INTERFACE_COMPILE_FEATURES "")
    endif()
endforeach()

# zlib - Dependency
# =================
# Vendored under 3rdparty/ as a permanent part of the project (madler/zlib
# v1.3.1, zlib license, C) - inflate and deflate. Used by the manyrows demo to read
# .xlsx (ZIP) files and by the sketch demo for .svgz (gzip) files; linked by those
# targets alone, not by the newui library.
add_subdirectory(3rdparty/zlib)

# WIL - Dependency
# =================
# Vendored under 3rdparty/ as a permanent part of the project (microsoft/wil,
# tag v1.0.260126.7, MIT, header-only) - RAII wrappers (wil::unique_hglobal,
# wil::com_ptr, etc.) used by the OLE drag-and-drop implementation (see
# include/newui/dragndrop.h).

# json5 - Dependency
# ==================
# Vendored under 3rdparty/ as a permanent part of the project (P-i-N/json5,
# MIT, header-only) - used by the reflection-driven save/load format (see
# include/newui/reflection.h/reflectionio.h).
# Patched here: json5.hpp, json5_input.hpp and json5_output.hpp include <cstring>, <cstdlib> and <cmath> for the C
# functions they call (each line marked "newui patch"). MSVC and libc++ pull those in through other headers;
# libstdc++ (GCC and Clang on Linux) doesn't. Keep the patch when updating json5.

# svgandme - Dependency
# =====================
# Vendored under 3rdparty/ as a permanent part of the project (wiladams/
# svgandme, commit 2bacca9c4a75de90481c28ac88d58d6c01d4f939, MIT,
# header-only) - only the svg/ subdirectory (the reusable SVG parser +
# Blend2D renderer, namespace waavs); the rest of upstream (app/, testy/,
# ...) is Win32/GDI-specific example-app scaffolding we don't need. Pinned
# to an exact commit rather than tracking upstream - it's active but
# pre-1.0 (only tag is v0.1.0-alpha) and its own example projects have
# already drifted out of sync with its headers once. Used by
# include/newui/svgimage.h/src/svgimage.cpp only - kept out of
# include/newui/graphics.h so its ~150 headers don't end up as a transitive
# include of every graphics.h consumer.

# reflectgen build integration - see cmake/ReflectGen.cmake's own header
# comment for the full two-stage (configure-time discovery, build-time
# generation) design. include()'d before add_library(newui ...) below
# purely so newui_add_reflectgen_output(newui) reads top-to-bottom next to
# the target it's registering generated output for; the discovery/
# execute_process() work this include() triggers doesn't depend on
# `newui` existing yet either way.
include(cmake/ReflectGen.cmake)

# reflectgen_sizeof_probe (tools/reflectgen/src) - built before
# newui_add_reflectgen_output(newui) below so its DEPENDS on the probe
# target resolves - see reflectgen.py's --sizeof-probe / that target's own
# CMakeLists.txt for what it's for.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    add_subdirectory(tools/reflectgen/src)
endif()

# Shared core: compiles on every platform. A file moves here from the Windows list below once it no longer
# needs <windows.h> (or its platform part has moved to src/win32, src/macos, ...).
add_library(newui STATIC
    src/newui.cpp
    "include/newui/pen.h" "src/pen.cpp"
    "include/newui/presentsurface.h"
    src/subview.cpp
    "include/newui/keyboard_constants.h"
    "include/newui/utils.h" "src/stringutils.cpp"
    "include/newui/system.h" "src/system_platform.h" "src/system.cpp"
    "include/newui/displayunit.h" "src/displayunit.cpp"
    "src/compositing.cpp"
    "src/fontmanager.cpp" "src/fontfallback_platform.h" "src/fontfallback.cpp" "src/uicolormanager.cpp"
    "include/newui/textshaping.h" "src/textshaping.cpp" "src/harfbuzzfont.h" "src/harfbuzzfont.cpp"
    "src/colorglyphs.h" "src/colorglyphs.cpp"
    "include/newui/runloop.h" "src/runloop.cpp"
    "src/presentsurface.cpp"
    "src/rootview.cpp"
    "src/drop_routing.h" "src/drop_routing.cpp"
    "src/controllers.cpp" "src/themedata.cpp" "src/uiinputmanager.cpp"
    "include/newui/control.h" "src/control.cpp"
    "include/newui/menus.h" "src/menus.cpp"
    "include/newui/application.h" "src/application.cpp"
    "include/newui/dialogs.h" "src/dialogs.cpp"
    "include/newui/frame.h" "src/frame.cpp"
    "include/newui/mouse_constants.h"
    "include/newui/color.h" "src/color.cpp"
    "include/newui/color_constants.h"
    "include/newui/viewstyle.h" "src/viewstyle.cpp" "include/newui/fontmanager.h"
    "src/view.cpp"
    "include/newui/font.h"
    "include/newui/property.h"
    "src/property.cpp"
    "include/newui/custom_message_constants.h"
    "include/newui/animation.h"
    "src/animation.cpp"
    "include/newui/animationframe.h"
    "include/newui/curveinterpolation.h"
    "include/newui/layout.h"
    "src/layout.cpp"
    "include/newui/bundle.h" "src/bundle.cpp"
    "include/newui/viewpath.h" "src/viewpath.cpp"
    "include/newui/namemanager.h" "src/namemanager.cpp"
    "include/newui/filewatcher.h"
    "include/newui/reflection.h" "src/reflection.cpp"
    "include/newui/cursor.h" "src/cursor.cpp"
    "include/newui/graphics.h" "src/graphics.cpp"
    "include/newui/menus.h"
    "include/newui/dialogs.h"
    "include/newui/textinputdialog.h" "src/textinputdialog.cpp"
    "include/newui/popupframe.h"
    "include/newui/uicolormanager.h"
    "include/newui/models.h" "src/models.cpp"
    "include/newui/items.h" "src/items.cpp"
    "include/newui/controllers.h"
    "include/newui/component.h" "src/component.cpp"
    "include/newui/componentproxy.h"
    "include/newui/groupedlist.h" "src/groupedlist.cpp"
    "include/newui/rootcontroller.h"
    "include/newui/controls.h" "src/controls.cpp" "src/fluentstyles.cpp"
    "include/newui/shapes.h" "src/shapes.cpp"
    "include/newui/themedata.h"
    "include/newui/reflectionio.h"
    "include/newui/text.h"
    "include/newui/piecetree.h" "src/piecetree.cpp"
    "include/newui/editedruns.h"
    "include/newui/tokenruns.h"
    "include/newui/texthistory.h" "src/texthistory.cpp"
    "include/newui/textinputclient.h" "src/textcomposition.h" "src/textcomposition.cpp"
    "include/newui/textstyle.h" "src/textstyle.cpp"
    "include/newui/markdown.h" "src/markdown.cpp"
    "include/newui/textfolding.h" "src/textfolding.cpp"
    "include/newui/overlay.h" "src/overlay.cpp"
    "include/newui/underlay.h" "src/underlay.cpp"
    "include/newui/popuptool.h"
    "include/newui/action.h"
    "include/newui/actioncontext.h" "src/actioncontext.cpp"
    "include/newui/command.h" "src/command.cpp"
    "include/newui/clipboardmgr.h"
    "include/newui/dibimage.h"
    "include/newui/imagedecode.h" "src/imagedecode_platform.h" "src/imagedecode.cpp"
    "include/newui/dragndrop.h"
    "include/newui/component.h"
    "include/newui/componentsettings.h" "src/componentsettings.cpp"
    "include/newui/binding.h" "src/binding.cpp"
    "include/newui/undostack.h" "src/undostack.cpp"
    "include/newui/viewbuilder.h"
    "include/newui/frameproxy.h" "src/frameproxy.cpp"
    "include/newui/rootviewproxy.h" "src/rootviewproxy.cpp"
    "include/newui/splitter.h" "src/splitter.cpp"
    "include/newui/toolframe.h"
    "include/newui/segmentedcontrol.h" "src/segmentedcontrol.cpp"
    "include/newui/svgimage.h" "src/svgimage.cpp"
    "include/newui/uiinputmanager.h"
    ${REFLECTION_GENERATED_CPP})

if(WIN32)
    target_sources(newui PRIVATE
        "src/win32/application_win32.cpp"
        "src/win32/system_win32.cpp"
        "src/win32/rootview_win32.cpp" "src/win32/textinput_win32.h" "src/win32/textinput_win32.cpp" "src/win32/frame_win32.cpp" "src/win32/presentsurface_win32.cpp" "src/win32/environment_win32.cpp"
        "include/newui/gdipresentsurface.h" "src/gdipresentsurface.cpp"
        "include/newui/dxgipresentsurface.h" "src/dxgipresentsurface.cpp"
        "src/win32/fontmanager_win32.cpp" "src/win32/fontfallback_win32.cpp"
        "src/win32/runloop_win32.cpp"
        "src/utils.cpp"
        "src/win32/view_win32.cpp"
        "src/win32/displaymetrics_win32.cpp"
        "src/win32/themedstyles.cpp"
        "src/bundle_frames.cpp"
        "src/win32/bundle_win32.cpp"
        "src/filewatcher_platform.h" "src/filewatcher_internal.h" "src/filewatcher.cpp" "src/filewatcher_thread.cpp" "src/win32/filewatcher_win32.cpp"
        "src/win32/cursor_win32.cpp"
        "src/win32/uiinputmanager_win32.cpp"
        "src/win32/graphics_win32.cpp"
        "src/win32/menus_win32.cpp"
        "src/win32/dialogs_win32.cpp"
        "src/win32/popupframe_win32.cpp"
        "src/win32/uicolormanager_win32.cpp"
        "src/win32/controls_win32.cpp"
        "src/common/controls_fluent.cpp"
        "src/win32/text_win32.cpp"
        "src/text.cpp"
        "src/popuptool.cpp"
        "src/win32/popuptool_win32.cpp"
        "src/win32/clipboardmgr_win32.cpp"
        "src/dibimage.cpp"
        "src/win32/imagedecode_win32.cpp"
        "src/dragndrop.cpp"
        "include/newui/win32/enum_format_etc.h" "include/newui/win32/dragndrop_com.h" "src/enum_format_etc.cpp"
        "src/win32/toolframe_win32.cpp"
        "src/win32/controllers_win32.cpp"
        "src/win32/themedata_win32.cpp"
        # Docking and FileLock are Windows-only so far (cmake/ReflectGen.cmake leaves their headers out elsewhere).
        "include/newui/filelock.h" "src/filelock.cpp"
        "include/newui/docklayout.h" "src/docklayout.cpp"
        "include/newui/panel.h" "src/panel.cpp"
        "include/newui/paneldock.h" "src/paneldock.cpp"
        "include/newui/panelframe.h" "src/panelframe.cpp"
        "include/newui/dockcontroller.h" "src/dockcontroller.cpp")
endif()

# Off Windows: src/common holds the pure-C++ halves that need no platform API, and the inert stand-ins for platforms
# that have no native windows yet (iOS, and Linux until its Wayland half).
set(newui_common_sources
    "src/common/controllers_common.cpp"
    "src/common/themedata_common.cpp"
    "src/common/environment_common.cpp"
    "src/common/graphics_common.cpp"
    "src/common/popuptool_platform.h" "src/common/popuptool_common.cpp")
set(newui_windowless_sources
    "src/common/system_stub.cpp"
    "src/common/view_stub.cpp"
    "src/common/displaymetrics_stub.cpp"
    "src/common/rootview_stub.cpp"
    "src/common/frame_stub.cpp"
    "src/common/application_stub.cpp"
    "src/common/presentsurface_memory.cpp"
    "src/common/clipboardmgr_inprocess.cpp"
    "src/common/menus_stub.cpp"
    "src/common/popupframe_stub.cpp"
    "src/common/controls_stub.cpp"
    "src/common/popuptool_stub.cpp"
    "src/common/dialogs_stub.cpp"
    "src/common/cursor_stub.cpp"
    "src/common/uiinputmanager_stub.cpp"
    "src/common/toolframe_stub.cpp")

if(APPLE)
    target_sources(newui PRIVATE
        ${newui_common_sources}
        "src/apple/fontmanager_apple.cpp" "src/apple/fontfallback_apple.cpp"
        "src/apple/uicolormanager_apple.cpp"
        "src/bundle_frames.cpp"
        "src/apple/bundle_apple.cpp"
        "src/apple/specialfolders_apple.cpp"
        "src/apple/system_apple.cpp"
        "src/apple/stringutils_apple.cpp"
        "src/apple/runloop_apple.cpp"
        "src/apple/text_apple.cpp"
        "src/apple/imagedecode_apple.cpp"
        "src/text.cpp"
        "src/popuptool.cpp"
        "src/apple/controls_apple.cpp"
        "src/apple/themedstyles_apple.cpp")
    target_link_libraries(newui PUBLIC "-framework CoreText" "-framework CoreGraphics" "-framework ImageIO" "-framework CoreFoundation" "-framework IOSurface" "-framework Metal")

    # Windows, views and the application object: AppKit on macOS, inert stand-ins on iOS until there is a UIKit half.
    if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
        target_sources(newui PRIVATE ${newui_windowless_sources})
    else()
        set(newui_macos_sources
            "src/macos/view_macos.mm"
            "src/macos/displaymetrics_macos.mm"
            "src/macos/rootview_macos.mm"
            "src/macos/frame_macos.mm"
            "src/macos/application_macos.mm"
            "src/macos/presentsurface_macos.mm"
            "src/macos/iosurfacepresentsurface_macos.mm"
            "src/macos/metalpresentsurface_macos.mm"
            "src/macos/clipboardmgr_macos.mm"
            "src/macos/menus_macos.mm"
            "src/macos/popupframe_macos.mm"
            "src/macos/controls_macos.mm"
            "src/macos/popuptool_macos.mm"
            "src/macos/toolframe_macos.mm"
            "src/macos/dialogs_macos.mm"
            "src/macos/cursor_macos.mm"
            "src/macos/uiinputmanager_macos.mm"
            "src/macos/dragndrop_macos.mm"
            "src/macos/appearance_macos.mm"
            "src/macos/system_macos.mm")
        target_sources(newui PRIVATE ${newui_macos_sources} "src/filewatcher.cpp" "src/filewatcher_internal.h" "src/macos/filewatcher_macos.cpp")
        set_source_files_properties(${newui_macos_sources} PROPERTIES COMPILE_FLAGS "-fobjc-arc")
        target_link_libraries(newui PUBLIC "-framework CoreServices" "-framework AppKit" "-framework QuartzCore"
                              "-framework UniformTypeIdentifiers")
    endif()
endif()

# Linux (docs/linux-wayland-port-plan.md). src/linux has no display-server code; src/linux/wayland is the Wayland
# backend. With NEWUI_WAYLAND off the build needs no Wayland libraries and windows are the src/common stand-ins (a
# headless build: Frame::initialize() fails).
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    option(NEWUI_WAYLAND "Build the Wayland backend (off: no windows, no Wayland libraries needed)" ON)
    enable_language(C)   # wayland-scanner's private-code
    find_package(Threads REQUIRED)
    find_package(PkgConfig REQUIRED)

    if(NEWUI_WAYLAND)
        pkg_check_modules(WAYLAND REQUIRED IMPORTED_TARGET wayland-client wayland-cursor xkbcommon)
        find_program(WAYLAND_SCANNER wayland-scanner)
        # Without wayland-scanner (or with this on), the code committed in 3rdparty/wayland-protocols/generated/
        # (regenerate.sh there) stands in for generating it.
        option(NEWUI_WAYLAND_PREGENERATED "Use the committed Wayland protocol code instead of running wayland-scanner" OFF)

        # Client header and marshalling code for each vendored protocol (3rdparty/wayland-protocols/README.md).
        set(newui_wayland_protocols xdg-shell viewporter fractional-scale-v1 xdg-decoration-unstable-v1 cursor-shape-v1 tablet-v2
            xdg-dialog-v1 xdg-foreign-unstable-v2 primary-selection-unstable-v1 text-input-unstable-v3 xdg-activation-v1
            pointer-gestures-unstable-v1)
        set(newui_wayland_generated)
        if(WAYLAND_SCANNER AND NOT NEWUI_WAYLAND_PREGENERATED)
            set(newui_wayland_generated_dir "${CMAKE_CURRENT_BINARY_DIR}/wayland-protocols")
            file(MAKE_DIRECTORY "${newui_wayland_generated_dir}")
            foreach(protocol ${newui_wayland_protocols})
                set(xml "${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/wayland-protocols/${protocol}.xml")
                set(header "${newui_wayland_generated_dir}/${protocol}-client-protocol.h")
                set(code "${newui_wayland_generated_dir}/${protocol}-protocol.c")
                add_custom_command(OUTPUT "${header}" "${code}"
                    COMMAND "${WAYLAND_SCANNER}" client-header "${xml}" "${header}"
                    COMMAND "${WAYLAND_SCANNER}" private-code "${xml}" "${code}"
                    DEPENDS "${xml}"
                    COMMENT "wayland-scanner: ${protocol}")
                list(APPEND newui_wayland_generated "${header}" "${code}")
            endforeach()
        else()
            message(STATUS "newui: Wayland protocol code from 3rdparty/wayland-protocols/generated (no wayland-scanner run)")
            set(newui_wayland_generated_dir "${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/wayland-protocols/generated")
            foreach(protocol ${newui_wayland_protocols})
                list(APPEND newui_wayland_generated "${newui_wayland_generated_dir}/${protocol}-client-protocol.h"
                                                    "${newui_wayland_generated_dir}/${protocol}-protocol.c")
            endforeach()
        endif()

        target_sources(newui PRIVATE
            ${newui_wayland_generated}
            "src/linux/wayland/wayland.h"
            "src/linux/wayland/connection_wayland.cpp"
            "src/common/system_stub.cpp"
            "src/linux/wayland/window_wayland.cpp"
            "src/linux/wayland/keyboard_wayland.cpp"
            "src/linux/wayland/frame_wayland.cpp"
            "src/linux/wayland/rootview_wayland.cpp"
            "src/linux/wayland/popupframe_wayland.cpp"
            "src/linux/wayland/controls_wayland.cpp"
            "src/linux/wayland/popuptool_wayland.cpp"
            "src/linux/wayland/menus_wayland.cpp"
            "src/common/menupopup.h"
            "src/common/menupopup.cpp"
            "src/common/messagebox.h"
            "src/common/messagebox.cpp"
            "src/common/filedialog.h"
            "src/common/filedialog.cpp"
            "src/linux/wayland/dialogs_wayland.cpp"
            "src/linux/wayland/clipboard_wayland.h"
            "src/linux/wayland/clipboard_wayland.cpp"
            "src/linux/wayland/dragndrop_wayland.h"
            "src/linux/wayland/dragndrop_wayland.cpp"
            "src/linux/wayland/cursor_wayland.cpp"
            "src/linux/wayland/textinput_wayland.h"
            "src/linux/wayland/textinput_wayland.cpp"
            "src/linux/wayland/tablet_wayland.h" "src/linux/wayland/tablet_wayland.cpp"
            "src/linux/wayland/surfaceview_wayland.cpp"
            "src/linux/wayland/uiinputmanager_wayland.cpp"
            "src/linux/wayland/toolframe_wayland.cpp")
        target_include_directories(newui PRIVATE "${newui_wayland_generated_dir}")
        target_link_libraries(newui PRIVATE PkgConfig::WAYLAND)
    else()
        target_sources(newui PRIVATE ${newui_windowless_sources} "src/linux/surfaceview_windowless.cpp")
    endif()

    target_sources(newui PRIVATE
        ${newui_common_sources}
        "src/common/controls_fluent.cpp"
        "src/popuptool.cpp"
        "src/text.cpp"
        "src/bundle_frames.cpp"
        "src/filewatcher_platform.h" "src/filewatcher_internal.h" "src/filewatcher.cpp" "src/filewatcher_thread.cpp"
        "src/linux/runloop_linux.cpp"
        "src/linux/fontmanager_linux.cpp" "src/linux/fontfallback_linux.cpp"
        "src/linux/text_linux.cpp"
        "src/linux/imagedecode_linux.cpp"
        "src/linux/textshaping_linux.h" "src/linux/textshaping_linux.cpp"
        "src/linux/bundle_linux.cpp"
        "src/linux/specialfolders_linux.cpp"
        "src/linux/system_linux.cpp"
        "src/linux/uicolormanager_linux.cpp"
        "src/linux/filewatcher_linux.cpp"
        "src/linux/themedstyles_fluent.cpp"
        "src/linux/bundledfonts_linux.cpp"
        "src/linux/displaysource.h"
        "src/linux/appearance_linux.h"
        "src/linux/portal_linux.h" "src/linux/portal_linux.cpp"
        "include/newui/linux/surfaceview.h")
    # The text engine's libraries (plan 5.2), each vendored under 3rdparty/ with a README.md: HarfBuzz (shaping), SheenBidi
    # (bidirectional text, scripts), libunibreak (line breaks, grapheme clusters). Compiled in a target of their own,
    # without newui's warnings or precompiled header, and optimized in every configuration: unoptimized HarfBuzz is
    # slow enough to notice in an editor.
    enable_language(C)
    add_library(newui_textlibs STATIC
        3rdparty/harfbuzz/src/harfbuzz.cc
        3rdparty/sheenbidi/Source/SheenBidi.c
        3rdparty/libunibreak/src/unibreakbase.c 3rdparty/libunibreak/src/unibreakdef.c
        3rdparty/libunibreak/src/linebreak.c 3rdparty/libunibreak/src/linebreakdata.c 3rdparty/libunibreak/src/linebreakdef.c
        3rdparty/libunibreak/src/eastasianwidthdef.c 3rdparty/libunibreak/src/emojidef.c
        3rdparty/libunibreak/src/graphemebreak.c)
    set_target_properties(newui_textlibs PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_compile_features(newui_textlibs PRIVATE cxx_std_17)
    target_compile_options(newui_textlibs PRIVATE -O2 -w "$<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions;-fno-rtti>")
    target_compile_definitions(newui_textlibs PRIVATE SB_CONFIG_UNITY)
    target_include_directories(newui_textlibs PRIVATE 3rdparty/sheenbidi/Source)
    target_include_directories(newui_textlibs SYSTEM PUBLIC 3rdparty/harfbuzz/src 3rdparty/sheenbidi/Headers 3rdparty/libunibreak/src)
    target_link_libraries(newui PRIVATE newui_textlibs)
    # The UI font, compiled in (3rdparty/selawik/README.md).
    file(GLOB newui_selawik_files "${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/selawik/*.ttf")
    set_source_files_properties(src/linux/bundledfonts_linux.cpp PROPERTIES
        COMPILE_DEFINITIONS "NEWUI_SELAWIK_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/selawik\""
        OBJECT_DEPENDS "${newui_selawik_files}")
    pkg_check_modules(FONTCONFIG REQUIRED IMPORTED_TARGET fontconfig)
    # The desktop portals (file chooser, dark mode and accent colour) over D-Bus with sd-bus, linked dynamically (plan
    # 5.2). Optional: without it the file pickers report "cancelled" and the look is light with the default accent.
    pkg_check_modules(SDBUS QUIET IMPORTED_TARGET libsystemd)
    if(SDBUS_FOUND)
        target_link_libraries(newui PRIVATE PkgConfig::SDBUS)
        set_source_files_properties(src/linux/portal_linux.cpp PROPERTIES COMPILE_DEFINITIONS NEWUI_HAS_SDBUS=1)
        message(STATUS "newui: desktop portals through sd-bus (libsystemd ${SDBUS_VERSION})")
    else()
        set_source_files_properties(src/linux/portal_linux.cpp PROPERTIES COMPILE_DEFINITIONS NEWUI_HAS_SDBUS=0)
        message(STATUS "newui: no libsystemd (sd-bus): no desktop portals; the file pickers report cancelled")
    endif()
    target_link_libraries(newui PUBLIC Threads::Threads PRIVATE PkgConfig::FONTCONFIG)
    # svgandme's maths.h brace-initializes floats from sin()/cos(). With libc++ (the Mac) those calls pick the float
    # overloads; with libstdc++ they are the C double functions, and Clang makes the narrowing an error (GCC warns).
    set_source_files_properties(src/svgimage.cpp PROPERTIES
        COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:Clang>:-Wno-c++11-narrowing>")
endif()

# Grapheme clusters (TextStorage::nextCaretStop(), text.cpp) and the line breaks of documents (lineBreaks(), textshaping.h) come
# from libunibreak (3rdparty/libunibreak/README.md) and the text of documents (textshaping.h) is shaped with HarfBuzz and
# SheenBidi on every platform. Linux has all of them in newui_textlibs above; elsewhere what is used is compiled into the newui
# library itself (an object library: no extra library for applications to link), without newui's warnings or precompiled header.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    enable_language(C)
    add_library(newui_textparts OBJECT
        3rdparty/harfbuzz/src/harfbuzz.cc
        3rdparty/sheenbidi/Source/SheenBidi.c
        3rdparty/libunibreak/src/unibreakbase.c 3rdparty/libunibreak/src/unibreakdef.c
        3rdparty/libunibreak/src/linebreak.c 3rdparty/libunibreak/src/linebreakdata.c 3rdparty/libunibreak/src/linebreakdef.c
        3rdparty/libunibreak/src/eastasianwidthdef.c 3rdparty/libunibreak/src/emojidef.c
        3rdparty/libunibreak/src/graphemebreak.c)
    target_compile_features(newui_textparts PRIVATE cxx_std_17)
    target_compile_options(newui_textparts PRIVATE "$<IF:$<C_COMPILER_ID:MSVC>,/W0;/bigobj,-w>")
    target_compile_definitions(newui_textparts PRIVATE SB_CONFIG_UNITY)
    target_include_directories(newui_textparts PRIVATE 3rdparty/sheenbidi/Source 3rdparty/sheenbidi/Headers)
    target_sources(newui PRIVATE $<TARGET_OBJECTS:newui_textparts>)
    target_include_directories(newui SYSTEM PRIVATE 3rdparty/libunibreak/src 3rdparty/harfbuzz/src 3rdparty/sheenbidi/Headers)
endif()

add_dependencies(newui newui_version)

# Adds this build's combined reflectgen-generated registration .cpp (see
# cmake/ReflectGen.cmake) to newui's own sources - scan-all by default
# (NEWUI_REFLECTGEN_REQUIRE_MARKER OFF), so this reflects every real class
# under include/newui unless it opts out. Nothing calls the generated
# register_*Reflection() functions yet - examples/reflection2.cpp still
# registers its own small example classes by hand to demonstrate that path
# deliberately - see reflection.md's "Automatic CMake integration".
newui_add_reflectgen_output(newui)

# controls.cpp outgrew the default COFF section limit (C1128).
if(MSVC)
    set_source_files_properties(src/controls.cpp PROPERTIES COMPILE_OPTIONS "/bigobj")
endif()

if(WIN32)
# Win32 calls name their W form (tools/checkWin32Wide.py); this catches any generic one that slips by. Private: apps choose for themselves.
target_compile_definitions(newui PRIVATE UNICODE _UNICODE)

# newui's strings and paths are UTF-8. In every executable that links newui this makes UTF-8 the process code page too (Windows 10 1903 or
# later), so fopen, the streams, std::filesystem::path and main's argv take and give UTF-8.
target_sources(newui INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/cmake/utf8CodePage.manifest)

set(NEWUI_WIDE_CHECK_STAMP ${CMAKE_CURRENT_BINARY_DIR}/checkWin32Wide.stamp)
file(GLOB_RECURSE NEWUI_WIDE_CHECK_FILES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/include/*.h ${CMAKE_CURRENT_SOURCE_DIR}/include/*.in
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.h ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)
add_custom_command(OUTPUT ${NEWUI_WIDE_CHECK_STAMP}
    COMMAND ${NEWUI_REFLECTGEN_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tools/checkWin32Wide.py --stamp ${NEWUI_WIDE_CHECK_STAMP}
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tools/checkWin32Wide.py ${CMAKE_CURRENT_SOURCE_DIR}/tools/win32WideNames.txt ${NEWUI_WIDE_CHECK_FILES}
    COMMENT "Checking that Win32 calls name their W form"
    VERBATIM)
add_custom_target(checkWin32Wide DEPENDS ${NEWUI_WIDE_CHECK_STAMP})
add_dependencies(newui checkWin32Wide)
endif()

target_include_directories(newui PUBLIC
    include
    ${CMAKE_CURRENT_BINARY_DIR}/include
    3rdparty/json5/include
)
if(WIN32)
    # WIL wraps Windows handles and COM; only the Windows drag-and-drop code uses it.
    target_include_directories(newui PUBLIC 3rdparty/wil/include)
endif()

# PRIVATE, not PUBLIC like json5/wil above - svgandme is only ever included
# from src/svgimage.cpp, never from a public newui/ header, so there's no
# reason for it to leak into consumers' include paths.
target_include_directories(newui PRIVATE
    3rdparty/svgandme/svg
)

# Ole32/Uuid: COM (CoCreateInstance/CoInitializeEx and the CLSID_FileOpenDialog/
# CLSID_FileSaveDialog symbol storage) for dialogs.h's Common Item Dialog
# (IFileDialog) support. Shell32: SHCreateItemFromParsingName, used to turn
# an initial-directory path into the IShellItem SetFolder() wants. Advapi32:
# RegGetValueW, used by UIColorManager::isDarkMode() (uicolormanager.cpp)
# to read HKCU's AppsUseLightTheme value. Dwmapi: DwmGetColorizationColor,
# used by UIColorManager::colorFor() for the real Windows accent color.
# Shlwapi: SHCreateMemStream, used by VirtualFileDataObject (dragndrop.cpp)
# to hand Explorer an in-memory CFSTR_FILECONTENTS IStream per virtual file.
target_link_libraries(newui PUBLIC blend2d::blend2d)
if(NEWUI_BLEND2D_HAS_FLOAT)
    target_compile_definitions(newui PUBLIC NEWUI_BLEND2D_FLOAT=1)
endif()
if(WIN32)
    target_link_libraries(newui PUBLIC Comctl32.lib Imm32.lib Uxtheme.lib Ole32.lib Uuid.lib Shell32.lib Advapi32.lib Dwmapi.lib Shlwapi.lib d3d11.lib dxgi.lib dxguid.lib)
endif()

# Precompiled header
# ===================
# Only stable, externally-owned headers live in src/newuicommon_precomp.h
# (stdlib, vendored blend2d, and newui/newui.h itself, which hasn't changed
# since the initial commit) - see that file's header comment for why the
# actively-developed local headers (view.h, subview.h, rootview.h, etc.)
# are deliberately left out of it. PRIVATE so PCH usage doesn't leak into
# targets that link against newui.
# The precompiled header pulls in <windows.h>, so it is Windows-only.
if(WIN32)
    target_precompile_headers(newui PRIVATE src/newuicommon_precomp.h)
endif()

# Resource bundles
# =================
# Copies resourceSourceDir next to target's built .exe as "Resources/" -
# see include/newui/bundle.h, which only ever looks in
# <executable directory>/Resources (no dev-vs-deployed search-path
# fallback), so this keeps a dev build and a deployed one identical in
# structure. Call this for any target that has its own resourceSourceDir
# (e.g. newui_add_resources(newui_app "${CMAKE_CURRENT_SOURCE_DIR}/Resources")) -
# not called anywhere by default, since no target has resources of its own yet.
function(newui_add_resources target resourceSourceDir)
    if(EXISTS "${resourceSourceDir}")
        # A .app keeps them in Contents/Resources (see bundle_apple.cpp), not beside the executable.
        set(resourceDestination "$<TARGET_FILE_DIR:${target}>/Resources")
        get_target_property(isBundle ${target} MACOSX_BUNDLE)
        if(APPLE AND isBundle)
            set(resourceDestination "$<TARGET_BUNDLE_CONTENT_DIR:${target}>/Resources")
        endif()
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${resourceSourceDir}" "${resourceDestination}"
            COMMENT "Copying resources for ${target}")
    endif()
endfunction()

# Copies infoJsonPath next to target's built .exe as "Info.json" - see
# include/newui/bundle.h's Bundle::appName()/appVersion(), which reads it
# from <executable directory>/Info.json the same way newui_add_resources()
# above expects Resources/ there. Independent of that call - a target may
# want one, the other, both (e.g. via tools/bundlegen, which scaffolds
# both an Info.json and a Resources/ tree together), or neither - not
# called anywhere by default, since no target has an Info.json of its own
# yet.
function(newui_add_bundle_info target infoJsonPath)
    if(EXISTS "${infoJsonPath}")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy
                "${infoJsonPath}" "$<TARGET_FILE_DIR:${target}>/Info.json"
            COMMENT "Copying Info.json for ${target}")
    endif()
endfunction()

# Linux: the .desktop file that names a program to the desktop (its name and icon in the dock, the app grid, Alt+Tab),
# and its icon. ID: reverse-DNS, the file's name (<ID>.desktop) and the icon's; NAME: what the desktop shows. The
# desktop finds the file for a window by its app id: Info.json's "identifier" (which should then be ID), else
# Application::getName(), which StartupWMCLASS (default: the target's name) names.
#
#   newui_add_desktop_entry(target ID org.example.MyApp NAME "My App"
#                           [ICON path/to/icon.svg|.png (256x256)] [COMMENT "..."] [CATEGORIES "Utility;"]
#                           [STARTUP_WM_CLASS name])
#
# `cmake --install` puts both under <prefix>/share (installing the program itself to <prefix>/bin is the app's own
# install(TARGETS) call). The target <target>-desktop-user puts them in ~/.local/share for the program as built, so a
# build run from its folder shows with its name and icon; <target>-desktop-user-remove takes them out again.
# Elsewhere than Linux this does nothing.
function(newui_add_desktop_entry target)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        return()
    endif()
    cmake_parse_arguments(entry "" "ID;NAME;ICON;COMMENT;STARTUP_WM_CLASS" "CATEGORIES" ${ARGN})
    if(NOT entry_ID OR NOT entry_NAME)
        message(FATAL_ERROR "newui_add_desktop_entry(${target}): ID and NAME are required")
    endif()
    if(NOT entry_STARTUP_WM_CLASS)
        set(entry_STARTUP_WM_CLASS "${target}")
    endif()
    if(NOT entry_CATEGORIES)
        set(entry_CATEGORIES "Utility")
    endif()
    list(JOIN entry_CATEGORIES ";" categories)
    include(GNUInstallDirs)
    set(icon "application-x-executable")
    if(entry_ICON)
        get_filename_component(iconPath "${entry_ICON}" ABSOLUTE)
        get_filename_component(iconExt "${iconPath}" LAST_EXT)
        string(TOLOWER "${iconExt}" iconExt)
        if(iconExt STREQUAL ".svg")
            set(iconDir "icons/hicolor/scalable/apps")
        elseif(iconExt STREQUAL ".png")
            set(iconDir "icons/hicolor/256x256/apps")
        else()
            message(FATAL_ERROR "newui_add_desktop_entry(${target}): ICON must be .svg or .png")
        endif()
        set(icon "${entry_ID}")
    endif()
    set(body "[Desktop Entry]\nType=Application\nName=${entry_NAME}\n")
    if(entry_COMMENT)
        string(APPEND body "Comment=${entry_COMMENT}\n")
    endif()
    string(APPEND body "Icon=${icon}\nCategories=${categories};\nStartupNotify=true\nStartupWMClass=${entry_STARTUP_WM_CLASS}\n")
    set(out "${CMAKE_CURRENT_BINARY_DIR}/newui-desktop/${target}")
    file(GENERATE OUTPUT "${out}/installed/${entry_ID}.desktop"
         CONTENT "${body}Exec=\"${CMAKE_INSTALL_FULL_BINDIR}/$<TARGET_FILE_NAME:${target}>\"\n")
    file(GENERATE OUTPUT "${out}/user/${entry_ID}.desktop"
         CONTENT "${body}Exec=\"$<TARGET_FILE:${target}>\"\n")
    install(FILES "${out}/installed/${entry_ID}.desktop" DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
    set(userData "$ENV{XDG_DATA_HOME}")
    if(NOT userData)
        set(userData "$ENV{HOME}/.local/share")
    endif()
    set(copyIcon "")
    set(removeIcon "")
    if(entry_ICON)
        install(FILES "${iconPath}" DESTINATION "${CMAKE_INSTALL_DATADIR}/${iconDir}" RENAME "${entry_ID}${iconExt}")
        set(copyIcon COMMAND ${CMAKE_COMMAND} -E make_directory "${userData}/${iconDir}"
                     COMMAND ${CMAKE_COMMAND} -E copy "${iconPath}" "${userData}/${iconDir}/${entry_ID}${iconExt}")
        set(removeIcon COMMAND ${CMAKE_COMMAND} -E rm -f "${userData}/${iconDir}/${entry_ID}${iconExt}")
    endif()
    add_custom_target(${target}-desktop-user
        COMMAND ${CMAKE_COMMAND} -E make_directory "${userData}/applications"
        COMMAND ${CMAKE_COMMAND} -E copy "${out}/user/${entry_ID}.desktop" "${userData}/applications/${entry_ID}.desktop"
        ${copyIcon}
        COMMENT "Putting ${entry_ID}.desktop for ${target} in ${userData}"
        VERBATIM)
    add_dependencies(${target}-desktop-user ${target})
    add_custom_target(${target}-desktop-user-remove
        COMMAND ${CMAKE_COMMAND} -E rm -f "${userData}/applications/${entry_ID}.desktop"
        ${removeIcon}
        COMMENT "Taking ${entry_ID}.desktop for ${target} out of ${userData}"
        VERBATIM)
endfunction()

# The app, examples, demos, automation and unit tests are still Windows-only (TODO(macport): Step 4.4 brings the
# platform-neutral tests over).
if(WIN32)

add_executable(newui_app
    src/main.cpp
 "src/runloop.cpp" "include/newui/keyboard_constants.h" "include/newui/utils.h" "src/utils.cpp" "src/view.cpp" "include/newui/mouse_constants.h" "include/newui/color_constants.h" "include/newui/custom_message_constants.h" "src/viewstyle.cpp" "include/newui/reflectionio.h")

target_link_libraries(newui_app PRIVATE newui)
target_compile_definitions(newui_app PRIVATE UNICODE _UNICODE)

add_subdirectory(examples)
add_subdirectory(demos)

endif() # WIN32

# The examples that run on macOS so far (the rest join as their Windows-only code is removed).
if(APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    # Built as real .app bundles: Info.plist, and resources (if any) in Contents/Resources.
    foreach(example example1 layout1 animation1 themes1 mvc1 popuptool1 dialogs1 controls1 dragdrop1 command1)
        add_executable(${example} MACOSX_BUNDLE examples/${example}.cpp)
        target_link_libraries(${example} PRIVATE newui)
        set_target_properties(${example} PROPERTIES
            MACOSX_BUNDLE_BUNDLE_NAME ${example}
            MACOSX_BUNDLE_GUI_IDENTIFIER org.newui.examples.${example}
            MACOSX_BUNDLE_BUNDLE_VERSION 1
            MACOSX_BUNDLE_SHORT_VERSION_STRING 1.0
            XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER org.newui.examples.${example})
    endforeach()
    target_sources(popuptool1 PRIVATE examples/popup-card.svg)
    set_source_files_properties(examples/popup-card.svg PROPERTIES MACOSX_PACKAGE_LOCATION Resources)

    # The demos that run on macOS so far.
    add_subdirectory(demos/manyrows)
    add_subdirectory(demos/sketch)
endif()

# The examples that run on Linux (Wayland) so far: plan section 8, Phase 1, and Phase 2a as it goes.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NEWUI_WAYLAND)
    # Not here, Windows-only by design: directwrite1 and custom_text_rndr (DirectWrite), swapchain1/2 and
    # presentbackend1 (DXGI), crossthread1 (a WS_CHILD window on another thread). overlay1 needs a
    # Resources/overl1ay1.newui that is not in the repository.
    set(newui_linux_examples example1 layout1 animation1 themes1 controls1 mvc1 popuptool1 command1 dialogs1 dragdrop1
        delegates1 fonts1 properties1 idletasks1 reflection1 reflection2 uiinputmanager1 shapes1 shapes2
        imagefill1 svgimage1 clipboard1 loaddialog1 loadcoloreditor1 settings1 binding1)
    foreach(example ${newui_linux_examples})
        add_executable(${example} examples/${example}.cpp)
        target_link_libraries(${example} PRIVATE newui)
    endforeach()
    # Vulkan for GPU content (plan 5.3, 7.18): volk loads libvulkan at run time, so nothing links to it and a machine
    # without Vulkan still runs (3rdparty/volk, 3rdparty/vulkan-headers). vulkanview1: Vulkan in a SurfaceView (G1).
    add_library(newui_vulkan STATIC 3rdparty/volk/volk.c)
    target_include_directories(newui_vulkan SYSTEM PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/volk" "${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/vulkan-headers/include")
    target_compile_definitions(newui_vulkan PUBLIC VK_USE_PLATFORM_WAYLAND_KHR)
    target_link_libraries(newui_vulkan PUBLIC PkgConfig::WAYLAND ${CMAKE_DL_LIBS})
    set_target_properties(newui_vulkan PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_executable(vulkanview1 examples/vulkanview1.cpp)
    target_link_libraries(vulkanview1 PRIVATE newui newui_vulkan)
    newui_add_desktop_entry(vulkanview1 ID org.newui.examples.vulkanview1 NAME "newui vulkanview1"
        ICON "${CMAKE_CURRENT_SOURCE_DIR}/examples/example-icon.svg" COMMENT "A newui example" CATEGORIES "Development")
    # Their .desktop files and icon (`cmake --build . --target dialogs1-desktop-user` for a build run from here).
    foreach(example ${newui_linux_examples})
        newui_add_desktop_entry(${example} ID org.newui.examples.${example} NAME "newui ${example}"
            ICON "${CMAKE_CURRENT_SOURCE_DIR}/examples/example-icon.svg" COMMENT "A newui example" CATEGORIES "Development")
    endforeach()
    # GUI automation (automation.md): `mvc1 --automation <name>` serves it to the test driver (examples/tests/gui).
    foreach(example mvc1 popuptool1 command1 dialogs1 dragdrop1)
        target_link_libraries(${example} PRIVATE newui_automation)
        target_compile_definitions(${example} PRIVATE NEWUI_EXAMPLE_AUTOMATION)
    endforeach()
    # The demos that run on Linux so far.
    add_subdirectory(demos/sketch)
    add_subdirectory(demos/manyrows)
    # The examples' files, in Resources/ beside the program, where Bundle looks.
    foreach(pair popuptool1:popup-card.svg imagefill1:st-enterprise-nc1701-a.png imagefill1:robot1.png
            imagefill1:robot2.png svgimage1:peacockspider.svg loaddialog1:confirmdialog.newui
            loadcoloreditor1:coloreditordialog.newui binding1:binding1.newui)
        string(REPLACE ":" ";" pair "${pair}")
        list(GET pair 0 example)
        list(GET pair 1 file)
        add_custom_command(TARGET ${example} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/examples/${file}"
                    "$<TARGET_FILE_DIR:${example}>/Resources/${file}")
    endforeach()
endif()

# GoogleTest - Testing Framework
# ==============================
# Vendored under 3rdparty/ as a permanent part of the project (release v1.17.0).

set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)

add_subdirectory(3rdparty/googletest)

enable_testing()
# Opt-in GUI-test automation (see include/newui/automation.h): only test builds link this.
if(WIN32 OR (APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS") OR (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NEWUI_WAYLAND))
    add_library(newui_automation STATIC include/newui/automation.h src/automation.cpp src/automation_platform.h)
    if(WIN32)
        target_sources(newui_automation PRIVATE src/win32/automation_win32.cpp)
        target_compile_definitions(newui_automation PRIVATE UNICODE _UNICODE)
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_sources(newui_automation PRIVATE src/linux/wayland/automation_wayland.cpp src/common/automation_unixsocket.cpp)
        target_include_directories(newui_automation PRIVATE "${newui_wayland_generated_dir}")
        target_link_libraries(newui_automation PRIVATE PkgConfig::WAYLAND)
    else()
        target_sources(newui_automation PRIVATE src/macos/automation_macos.mm src/common/automation_unixsocket.cpp)
        set_source_files_properties(src/macos/automation_macos.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    endif()
    target_link_libraries(newui_automation PUBLIC newui)
endif()

add_subdirectory(unittests)
