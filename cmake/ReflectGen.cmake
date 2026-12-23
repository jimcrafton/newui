# reflectgen build integration
# =============================
# Discovery and generation both happen inside ONE build-time step -
# tools/reflectgen/generate_reflection.py, invoked by the add_custom_command()
# in newui_add_reflectgen_output() below - not split across a CMake-
# configure-time discovery pass and a separate build-time generation pass.
# That split (this file's own earlier design) had a real gap: CMake's build
# graph (a custom command's fixed COMMAND/DEPENDS) is set once at configure
# time, so a discovery step that only *finds* newly-marked files has no way
# to hand its results to a generation step that was already configured
# without them - editing an existing header to add its first "@reflect"/
# NEWUI_REFLECT_PRIVATE() marker silently did nothing until a manual
# reconfigure. generate_reflection.py runs discovery fresh every single
# time it's invoked instead (cheap - discovery is a plain substring scan,
# not a real parse, see its own timing output), so there's nothing to go
# stale.
#
# Real incrementality is kept anyway: each call's custom command DEPENDS
# lists every *candidate* header under that call's own scan directories
# (not just the ones currently reflectable), so Ninja/MSBuild only invokes
# it at all when some candidate's content actually changed (or the scripts
# themselves did) - not on every build. A brand new header (one CMake
# doesn't know to depend on yet) still needs file(GLOB_RECURSE ...
# CONFIGURE_DEPENDS ...) to notice and trigger a reconfigure - reliable
# under Ninja/Makefiles, less so under the Visual Studio generator (this
# project's other build tree - out/build/<config> is Ninja, build/ is VS -
# see HANDOFF.md "Where things stand"), where a manual reconfigure may
# occasionally still be needed for that specific case.
#
# Needs reflectgen's own venv (tools/reflectgen/.venv, .venv-linux on Linux; see its README's
# "Setup" section), not a bare system Python - reflectgen.py needs the
# `clang` bindings package installed there specifically.
#
# Reusable beyond newui itself: newui_add_reflectgen_output() takes SCAN_DIRS/
# INCLUDE_DIRS arguments (see its own comment) so a project that uses newui
# as a library can call it again for its *own* target/classes, independently
# of newui's own use of the same machinery for the `newui` target below -
# see reflection.md's "Using reflectgen in your own project" section for the
# full walkthrough.

set(NEWUI_REFLECTGEN_DIR ${CMAKE_CURRENT_SOURCE_DIR}/tools/reflectgen)
set(NEWUI_REFLECTGEN_LIB_DIR ${CMAKE_CURRENT_SOURCE_DIR}/tools/reflectgen_lib)

# Linux gets its own venv folder: one checkout is often used from both Windows and WSL, and a venv only works for the
# Python that made it (a Linux `python -m venv` over the Windows .venv rewrites its pyvenv.cfg and breaks it).
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    set(NEWUI_REFLECTGEN_VENV_DIR ${NEWUI_REFLECTGEN_DIR}/.venv-linux)
else()
    set(NEWUI_REFLECTGEN_VENV_DIR ${NEWUI_REFLECTGEN_DIR}/.venv)
endif()
if(CMAKE_HOST_WIN32)
    set(NEWUI_REFLECTGEN_PYTHON ${NEWUI_REFLECTGEN_VENV_DIR}/Scripts/python.exe)
else()
    set(NEWUI_REFLECTGEN_PYTHON ${NEWUI_REFLECTGEN_VENV_DIR}/bin/python3)
endif()

# Bootstrap reflectgen's venv automatically at configure time: create it if
# missing (a fresh checkout/worktree never has it: .venv is untracked), and
# (re)install requirements.txt whenever it's newer than the stamp file
# written after the last successful install. Uses whatever Python 3 CMake
# finds on the host; set Python3_EXECUTABLE to pick a specific one. A failed
# setup leaves the venv in place, to be looked at or deleted by hand.
set(NEWUI_REFLECTGEN_REQUIREMENTS ${NEWUI_REFLECTGEN_DIR}/requirements.txt)
set(NEWUI_REFLECTGEN_VENV_STAMP ${NEWUI_REFLECTGEN_VENV_DIR}/.requirements.stamp)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${NEWUI_REFLECTGEN_REQUIREMENTS})

if(NOT EXISTS ${NEWUI_REFLECTGEN_PYTHON})
    find_package(Python3 COMPONENTS Interpreter)
    if(NOT Python3_FOUND)
        message(FATAL_ERROR
            "reflectgen: no Python 3 found to create ${NEWUI_REFLECTGEN_VENV_DIR} - install Python 3 "
            "or pass -DPython3_EXECUTABLE=<path>.")
    endif()
    message(STATUS "reflectgen: creating venv in ${NEWUI_REFLECTGEN_VENV_DIR}")
    execute_process(
        COMMAND ${Python3_EXECUTABLE} -m venv ${NEWUI_REFLECTGEN_VENV_DIR}
        RESULT_VARIABLE venv_result
        OUTPUT_VARIABLE venv_output
        ERROR_VARIABLE venv_output)
    if(NOT venv_result EQUAL 0 OR NOT EXISTS ${NEWUI_REFLECTGEN_PYTHON})
        message(FATAL_ERROR "reflectgen: 'python -m venv' failed (manual steps: tools/reflectgen/README.md):\n${venv_output}")
    endif()
    file(REMOVE ${NEWUI_REFLECTGEN_VENV_STAMP})
endif()

if(NOT EXISTS ${NEWUI_REFLECTGEN_VENV_STAMP}
   OR ${NEWUI_REFLECTGEN_REQUIREMENTS} IS_NEWER_THAN ${NEWUI_REFLECTGEN_VENV_STAMP})
    message(STATUS "reflectgen: installing requirements into venv")
    execute_process(
        COMMAND ${NEWUI_REFLECTGEN_PYTHON} -m pip install -r ${NEWUI_REFLECTGEN_REQUIREMENTS}
        RESULT_VARIABLE pip_result
        OUTPUT_VARIABLE pip_output
        ERROR_VARIABLE pip_output)
    if(NOT pip_result EQUAL 0)
        message(FATAL_ERROR "reflectgen: pip install failed:\n${pip_output}")
    endif()
    file(TOUCH ${NEWUI_REFLECTGEN_VENV_STAMP})
endif()

# Directories newui's own newui_add_reflectgen_output(newui) call (below, in
# the top-level CMakeLists.txt) scans by default - include/newui is its
# whole public API surface. A caller with its own classes to reflect passes
# its own SCAN_DIRS explicitly instead (see the function's own comment) -
# this default only applies to a call that omits SCAN_DIRS entirely.
set(NEWUI_REFLECTGEN_SCAN_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/include/newui)

# Captured once, here, at the point this file is include()'d from newui's
# own top-level CMakeLists.txt (whether that happens directly, in-tree, or
# via a downstream project's add_subdirectory(newui) - either way
# CMAKE_CURRENT_SOURCE_DIR/CMAKE_CURRENT_BINARY_DIR at *this* point in
# processing are still newui's own root/build dirs, not the caller's) -
# every reflected class needs newui/reflection.h and friends visible
# regardless of whose classes they are, so newui_add_reflectgen_output()
# always adds these, on top of whatever INCLUDE_DIRS a caller passes for
# its own headers.
set(NEWUI_REFLECTGEN_BASE_INCLUDE_DIRS
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_BINARY_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/json5/include
    ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/blend2d
)

# libclang, called from Python, doesn't know where Apple's SDK or libc++ headers are (without these every parse
# fails on <cstdint>). Headers that only parse for Windows are left out of the Apple scan.
set(NEWUI_REFLECTGEN_PLATFORM_CLANG_ARGS)
set(NEWUI_REFLECTGEN_PLATFORM_EXCLUDES)
if(APPLE)
    if(CMAKE_OSX_SYSROOT)
        set(newui_sdk ${CMAKE_OSX_SYSROOT})
    else()
        set(newui_sdk macosx)
    endif()
    execute_process(COMMAND xcrun --sdk ${newui_sdk} --show-sdk-path
        OUTPUT_VARIABLE newui_sdk_path OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE newui_sdk_result)
    if(NOT newui_sdk_result EQUAL 0)
        message(FATAL_ERROR "reflectgen: 'xcrun --sdk ${newui_sdk} --show-sdk-path' failed")
    endif()
    set(NEWUI_REFLECTGEN_PLATFORM_CLANG_ARGS
        -isysroot ${newui_sdk_path} -isystem ${newui_sdk_path}/usr/include/c++/v1)
    if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
        if(newui_sdk_path MATCHES "iPhoneSimulator")
            list(APPEND NEWUI_REFLECTGEN_PLATFORM_CLANG_ARGS -target arm64-apple-ios16.0-simulator)
        else()
            list(APPEND NEWUI_REFLECTGEN_PLATFORM_CLANG_ARGS -target arm64-apple-ios16.0)
        endif()
    endif()
    set(NEWUI_REFLECTGEN_PLATFORM_EXCLUDES
        ${CMAKE_CURRENT_SOURCE_DIR}/include/newui/win32)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(NEWUI_REFLECTGEN_PLATFORM_EXCLUDES
        ${CMAKE_CURRENT_SOURCE_DIR}/include/newui/win32)
else()
    # include/newui/common/themedstyles.h declares the same Themed*Style names as the Windows header.
    set(NEWUI_REFLECTGEN_PLATFORM_EXCLUDES
        ${CMAKE_CURRENT_SOURCE_DIR}/include/newui/common)
endif()
if(NOT WIN32)
    # Docking and FileLock are only built on Windows (CMakeLists.txt).
    foreach(header filelock docklayout panel paneldock panelframe dockcontroller)
        list(APPEND NEWUI_REFLECTGEN_PLATFORM_EXCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/include/newui/${header}.h)
    endforeach()
endif()
# include/newui/linux (SurfaceView) is Linux's own and not reflected anywhere.
list(APPEND NEWUI_REFLECTGEN_PLATFORM_EXCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/include/newui/linux)

# Default OFF - scan-all is the real default (see reflection.md and this
# file's own HANDOFF.md entry): every real header under include/newui is
# reflectable unless explicitly opted out via "@reflect ignore=true" or
# NEWUI_REFLECT_PRIVATE()'s own per-member opt-in, without requiring a
# developer to go mark up every class by hand first. This used to default
# ON because scan-all produced a build-breaking cascade of real compile
# errors (headers that don't parse standalone outside newui.h's
# aggregation, has_reflect_friend() matching an unrelated friend
# declaration, unqualified nested-type spellings, inherited/mismatched
# Delegate senders, non-copy-constructible getters/setters/collection
# elements, abstract-class constructors, non-const-reference method
# params, and - the last and most surprising one - MSVC's own
# std::is_copy_constructible_v<T> being simply wrong for a T that holds a
# std::vector<std::unique_ptr<T>> of itself, undermining reflection.h's
# own if-constexpr safety guards) - every one of those is now either
# fixed in reflectgen.py itself or worked around by skipping the specific
# unsupported shape (still real, directly-callable C++, just not
# reflected) - verified via a full scan + standalone compile of every
# real header in this project. Set this back ON locally to return to the
# old opt-in-only behavior, or to experiment on a class-by-class basis.
# Applies to every newui_add_reflectgen_output() call, not just newui's
# own - a downstream project's classes may hit a gap of their own reflectgen
# doesn't cover yet, same as this project did (the option is process-wide,
# simplest and consistent - see reflection.md if a call ever needs to
# differ).
option(NEWUI_REFLECTGEN_REQUIRE_MARKER
    "Only reflect a header that contains an '@reflect' annotation or NEWUI_REFLECT_PRIVATE() \
somewhere, instead of scanning every header under its scan directories unconditionally"
    OFF)

# Registers a build-time custom command that discovers and generates in one
# step (see this file's own header comment for why) and adds the resulting
# single combined .cpp to `target`'s sources.
#
#   newui_add_reflectgen_output(<target>
#       [SCAN_DIRS <dir>...]        # default: NEWUI_REFLECTGEN_SCAN_DIRS
#                                   # (newui's own include/newui)
#       [INCLUDE_DIRS <dir>...]    # extra -I paths beyond
#                                   # NEWUI_REFLECTGEN_BASE_INCLUDE_DIRS
#                                   # (newui's own headers + 3rdparty deps,
#                                   # always included)
#       [REGISTER_FUNCTION <name>]) # default: registerReflectionData -
#                                   # name of the generated master function
#                                   # (see reflectgen.py's own
#                                   # DEFAULT_REGISTER_FUNCTION_NAME/
#                                   # generate()) that calls every
#                                   # individual register_*Reflection()/
#                                   # register_*Enum() function once, base
#                                   # classes before derived - override this
#                                   # when a target needs more than one
#                                   # newui_add_reflectgen_output() call of
#                                   # its own (each generated .cpp still
#                                   # only ever emits one master function,
#                                   # per SCAN_DIRS - a target compiling
#                                   # more than one such .cpp needs distinct
#                                   # names to call each independently,
#                                   # since two functions with the same
#                                   # name in one binary won't link).
#
# Call once per target that wants generated registration functions
# compiled in - newui's own top-level CMakeLists.txt calls this once for
# the `newui` target itself with no extra arguments (scans include/newui);
# a project using newui as a library calls it again for its *own* target,
# passing its own SCAN_DIRS (see reflection.md's "Using reflectgen in your
# own project" for the full walkthrough) - the two calls are completely
# independent, each gets its own generated .cpp.
function(newui_add_reflectgen_output target)
    cmake_parse_arguments(ARG "" "REGISTER_FUNCTION" "SCAN_DIRS;INCLUDE_DIRS" ${ARGN})

    if(NOT ARG_SCAN_DIRS)
        set(ARG_SCAN_DIRS ${NEWUI_REFLECTGEN_SCAN_DIRS})
    endif()

    set(register_function_args)
    if(ARG_REGISTER_FUNCTION)
        set(register_function_args --register-function ${ARG_REGISTER_FUNCTION})
    endif()

    set(output ${CMAKE_CURRENT_BINARY_DIR}/generated/${target}_reflection_generated.cpp)
    set(REFLECTION_GENERATED_CPP ${output})

    set(require_marker_arg)
    if(NEWUI_REFLECTGEN_REQUIRE_MARKER)
        set(require_marker_arg --require-marker)
    endif()

    set(scan_dir_args)
    set(candidate_headers)
    foreach(dir ${ARG_SCAN_DIRS})
        list(APPEND scan_dir_args --scan-dir ${dir})
        # CONFIGURE_DEPENDS: re-runs configure the next time CMake
        # configures if this dir's file *set* changes - see this file's
        # own header comment for the Ninja-vs-VS-generator caveat.
        file(GLOB_RECURSE dir_headers CONFIGURE_DEPENDS ${dir}/*.h)
        list(APPEND candidate_headers ${dir_headers})
    endforeach()

    set(include_args)
    foreach(dir ${NEWUI_REFLECTGEN_BASE_INCLUDE_DIRS} ${ARG_INCLUDE_DIRS})
        list(APPEND include_args --clang-arg=-I${dir})
    endforeach()

    foreach(arg ${NEWUI_REFLECTGEN_PLATFORM_CLANG_ARGS})
        list(APPEND include_args --clang-arg=${arg})
    endforeach()

    set(exclude_args)
    foreach(path ${NEWUI_REFLECTGEN_PLATFORM_EXCLUDES})
        list(APPEND exclude_args --exclude ${path})
    endforeach()

    # The probe runs on the build machine, so it can't run when cross-compiling for iOS.
    set(probe_args)
    set(probe_depends)
    if(TARGET reflectgen_sizeof_probe)
        set(probe_args --sizeof-probe $<TARGET_FILE:reflectgen_sizeof_probe>)
        set(probe_depends reflectgen_sizeof_probe)
    endif()

    add_custom_command(
        OUTPUT ${output}
        COMMAND ${NEWUI_REFLECTGEN_PYTHON}
            ${NEWUI_REFLECTGEN_DIR}/generate_reflection.py
            --python ${NEWUI_REFLECTGEN_PYTHON}
            ${scan_dir_args}
            -o ${output}
            ${require_marker_arg}
            ${include_args}
            ${register_function_args}
            ${exclude_args}
            ${probe_args}
        DEPENDS
            ${candidate_headers}
            ${NEWUI_REFLECTGEN_DIR}/generate_reflection.py
            ${NEWUI_REFLECTGEN_DIR}/discover_reflectable.py
            ${NEWUI_REFLECTGEN_DIR}/reflectgen.py
            ${NEWUI_REFLECTGEN_LIB_DIR}/parser.py
            ${NEWUI_REFLECTGEN_LIB_DIR}/driver.py
            ${probe_depends}
        COMMENT "reflectgen: discovering + regenerating ${output}"
        VERBATIM
    )

    target_sources(${target} PRIVATE ${output})

    if(MSVC)
        # Scan-all's own generated .cpp - one registration function per
        # reflected class/enum, all in a single translation unit - is
        # large enough (114 classes across newui's own headers alone) to
        # exceed MSVC's default per-object-file section count (C1128)
        # well before it exceeds any real code-size concern. Scoped to
        # just this one generated file rather than the whole target - no
        # other source approaches that limit.
        set_source_files_properties(${output} PROPERTIES COMPILE_OPTIONS "/bigobj")
    endif()
endfunction()
