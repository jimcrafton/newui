find_package(Threads REQUIRED)

# Off Windows only the tests whose code is already in the shared core are built (TODO(macport, linuxport): add files
# here as their sources move out of the Windows-only list in the top-level CMakeLists.txt). The list below is shared by
# the Mac, iOS and Linux; each adds its own platform tests after it.
if(NOT WIN32)
    add_executable(newui_tests
        test_version.cpp
        test_delegate.cpp
        test_curveinterpolation.cpp
        test_namemanager.cpp
        test_command.cpp
        test_undostack.cpp
        test_imagedecode.cpp
        test_piecetree.cpp
        test_enumserialization.cpp
        test_delegateserialization.cpp
        test_displayunit.cpp
        test_font.cpp
        test_fontfallback.cpp
        test_textshaping.cpp
        test_textinputclient.cpp
        test_layout.cpp
        test_segmentedcontrol.cpp
        test_splitter.cpp
        test_runloop_common.cpp
        reflection_environment_common.cpp
        test_property.cpp
        test_shapes.cpp
        test_reflectionio.cpp
        test_textlayout.cpp
        test_texthistory.cpp
        test_items.cpp
        test_controllers.cpp
        test_documents.cpp
        test_controls.cpp
        test_table.cpp
        test_textfolding.cpp
        test_stylegallery.cpp
        test_system.cpp
    )
    if(APPLE)
        target_sources(newui_tests PRIVATE test_bundle_apple.cpp)
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_sources(newui_tests PRIVATE test_bundle_linux.cpp test_filewatcher.cpp test_themedstyles_linux.cpp
            test_hotkeys.cpp test_appearance_linux.cpp test_textshaping_linux.cpp)
        if(SDBUS_FOUND)
            # The portal file chooser and settings against a fake portal on a private dbus-daemon.
            target_sources(newui_tests PRIVATE test_portal_linux.cpp)
            target_link_libraries(newui_tests PRIVATE PkgConfig::SDBUS)
        endif()
        if(NEWUI_WAYLAND)
            # Wayland backend pieces that need no compositor: xkbcommon keys (xkbkeyboard.h), custom cursor images.
            target_sources(newui_tests PRIVATE test_xkbkeyboard_linux.cpp test_cursor_linux.cpp
                test_uiinputmanager_linux.cpp test_textinput_linux.cpp)
            target_sources(newui_tests PRIVATE test_automation.cpp test_automation_linux.cpp)
            target_sources(newui_tests PRIVATE test_menus_linux.cpp test_messagebox_linux.cpp test_clipboard_linux.cpp
                test_dragndrop_linux.cpp test_filedialog_linux.cpp)
            target_link_libraries(newui_tests PRIVATE newui_automation)
            target_include_directories(newui_tests PRIVATE "${CMAKE_SOURCE_DIR}/src/linux/wayland")
        endif()
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        target_sources(newui_tests PRIVATE test_clipboard_macos.mm test_menus_macos.mm test_popup_macos.mm test_toolwindows_macos.mm test_dialogs_macos.mm test_cursor_macos.mm test_textinput_macos.mm test_dragdrop_macos.mm test_hotkeys_macos.mm test_appearance_macos.mm test_scroll_macos.mm test_presentsurface_macos.mm test_metalpresentsurface_macos.mm test_filewatcher.cpp)
        target_sources(newui_tests PRIVATE test_automation.cpp test_automation_macos.mm)
        set_source_files_properties(test_automation_macos.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
        target_link_libraries(newui_tests PRIVATE newui_automation)
        set_source_files_properties(test_clipboard_macos.mm test_menus_macos.mm test_popup_macos.mm test_toolwindows_macos.mm test_dialogs_macos.mm test_cursor_macos.mm test_textinput_macos.mm test_dragdrop_macos.mm test_hotkeys_macos.mm test_appearance_macos.mm test_scroll_macos.mm test_presentsurface_macos.mm test_metalpresentsurface_macos.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    endif()
    target_link_libraries(newui_tests PRIVATE newui GTest::gtest_main Threads::Threads)
    include(GoogleTest)
    # A pen against a fake compositor in the test itself (tablet_wayland_test.cpp, fake_compositor_wayland.h): its own program, as it opens a
    # window. Needs libwayland-server (libwayland-dev on Ubuntu, wayland-devel on Fedora).
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NEWUI_WAYLAND)
        pkg_check_modules(WAYLAND_SERVER IMPORTED_TARGET wayland-server)
        if(WAYLAND_SERVER_FOUND)
            add_executable(newui_tablet_test tablet_wayland_test.cpp)
            target_link_libraries(newui_tablet_test PRIVATE newui PkgConfig::WAYLAND_SERVER GTest::gtest_main Threads::Threads)
            gtest_discover_tests(newui_tablet_test DISCOVERY_MODE PRE_TEST)
            # A touchpad pinch, as the wheel with Ctrl held, against the same fake compositor with a pointer.
            add_executable(newui_gestures_test gestures_wayland_test.cpp)
            target_link_libraries(newui_gestures_test PRIVATE newui PkgConfig::WAYLAND_SERVER GTest::gtest_main Threads::Threads)
            gtest_discover_tests(newui_gestures_test DISCOVERY_MODE PRE_TEST)
            # SurfaceView's subsurface, placed with the window's frames.
            add_executable(newui_surfaceview_test surfaceview_wayland_test.cpp)
            target_link_libraries(newui_surfaceview_test PRIVATE newui PkgConfig::WAYLAND_SERVER GTest::gtest_main Threads::Threads)
            gtest_discover_tests(newui_surfaceview_test DISCOVERY_MODE PRE_TEST)
        endif()
    endif()
    # PRE_TEST: Xcode code-signs after post-build rules, and Apple Silicon kills an unsigned binary, so discovery
    # can't run as part of the build.
    gtest_discover_tests(newui_tests DISCOVERY_MODE PRE_TEST)
    return()
endif()

add_executable(newui_tests
    privatefolders_win32.cpp
    test_version.cpp
    test_automation.cpp
    test_application.cpp
    test_delegate.cpp
    test_component.cpp
    test_viewownership.cpp
    test_freenotification.cpp
    test_windowclose.cpp
    test_frameownership.cpp
    test_framewindowrect.cpp
    test_backpointers.cpp
    test_runloop.cpp
    test_color.cpp
    test_viewstyle.cpp
    test_fontmanager.cpp
    test_font.cpp
    test_fontfallback.cpp
    test_textshaping.cpp
    test_textinputclient.cpp
    test_controlsize.cpp
    test_property.cpp
    test_animation.cpp
    test_curveinterpolation.cpp
    test_view.cpp
    test_displayunit.cpp
    test_cursor.cpp
    test_graphics.cpp
    test_menus.cpp
    test_tabcontrol.cpp
    test_rootview.cpp
    test_unicode.cpp
    test_textinput_win32.cpp
    test_raisedviews.cpp
    test_pen.cpp
    test_gdipresentsurface.cpp
    test_dxgipresentsurface.cpp
    test_layout.cpp
    test_bundle.cpp
    test_componentsettings.cpp
    test_binding.cpp
    test_viewpath.cpp
    test_namemanager.cpp
    test_filewatcher.cpp
    test_filelock.cpp
    test_utils.cpp
    test_system.cpp
    test_system_win32.cpp
    test_reflection.cpp
    test_reflectionio.cpp
    test_reflection_defaults.cpp
    test_componentrefs.cpp
    test_delegateserialization.cpp
    test_enumserialization.cpp
    test_dialogs.cpp
    test_popuptool.cpp
    test_controllers.cpp
    test_documents.cpp
    test_controls.cpp
    test_table.cpp
    test_items.cpp
    test_themedata.cpp
    test_shapes.cpp
    test_text.cpp
    test_markdown.cpp
    test_textlayout.cpp
    test_piecetree.cpp
    test_texthistory.cpp
    test_textfolding.cpp
    test_command.cpp
    test_actioncontext.cpp
    test_hotkeys.cpp
    test_clipboard.cpp
    test_dragndrop.cpp
    test_undostack.cpp
    test_imagedecode.cpp
    test_viewbuilder.cpp
    test_rootviewproxy.cpp
    test_frameproxy.cpp
    test_splitter.cpp
    test_docklayout.cpp
    test_docking.cpp
    test_segmentedcontrol.cpp
    test_svgimage.cpp
)

target_compile_definitions(newui_tests PRIVATE UNICODE _UNICODE)
if(MSVC)
    set_source_files_properties(test_controls.cpp PROPERTIES COMPILE_OPTIONS "/bigobj")
endif()
target_include_directories(newui_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../src/win32")
target_link_libraries(newui_tests PRIVATE newui newui_automation GTest::gtest_main Threads::Threads)

include(GoogleTest)
gtest_discover_tests(newui_tests)
