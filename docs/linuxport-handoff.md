# Linux port: handoff

Plan: [linux-wayland-port-plan.md](linux-wayland-port-plan.md). This file records what has been done, what was verified,
and what's open. Claude doesn't commit; changes stay in the working tree.

## Environment

* WSL 2, Ubuntu 24.04. GCC 13.3, Clang 18.1.3, CMake 3.28.3, Ninja, pkg-config, Python 3.
* Checkout: `/mnt/d/code/newui-linuxport` (the Windows drive), branch `linuxport`.

## Status

### Phase 0, step 1 (platform.h, Linux CMake branch, json5): BLOCKED, nothing changed

The plan was written against `macport` (`6a3a9ad`), which has the platform split (`NEWUI_PLATFORM_*` in `platform.h`,
`src/apple/`, `cmake/ReflectGen.cmake` Apple handling). The `linuxport` branch (`26e83c0`, same as `main`) doesn't
contain it:

* `6a3a9ad` and `origin/macport` (`d92cf4f`) are not ancestors of `linuxport`. Merge base: `c131976`.
* `linuxport` is 63 commits past the merge base, `origin/macport` 106.
* No `platform.h`, no `NEWUI_PLATFORM_` macros, no `src/apple/` in this tree.
* A trial merge (`git merge-tree`, nothing written) of `origin/macport` into `linuxport` conflicts in 42 files,
  including `CMakeLists.txt`, `cmake/ReflectGen.cmake`, `tools/reflectgen_lib/parser.py`, `src/runloop.cpp`,
  `src/text.cpp` and several headers.

Merge in progress (2026-12-13): on `linuxport`, `git merge --no-ff --no-commit macport`. Claude resolved and staged 29
of the 44 conflicted files, plus follow-on edits (unstaged): `include/newui/win32/dragndrop_com.h`
(`linuxport`'s `COMDropTarget` destructor, `setHoverView`, `hoverViewGoing_`), `src/win32/dialogs_win32.cpp`
(`Dialog::initialize` ends in `Component::initialize()`), `src/win32/popuptool_win32.cpp` and
`src/apple/popuptool_apple.cpp` (`free()` instead of `destroy(); delete this;`), `L"…"`/`wstring` → `u"…"`/`u16string`
in `test_backpointers.cpp` and `test_spreadsheet_controller.cpp`. The user resolves the remaining 15. Not compiled yet.

Later the same day: the user resolved the other 15, commenting out `linuxport`'s copies of moved code with
`Merge update WIN32`. Claude then moved those edits to where `macport` put the code and removed the blocks (the user's
versions are backed up in `.git/merge-backup-user-182746/`):

* `text_win32.cpp` (layout reuse when not wrapping), `uicolormanager.cpp` (derived roles, shared so the Mac gets them),
  `bundle_frames.cpp` (`writeDefaults`), `dragndrop.cpp` (`COMDropTarget` hover tracking through `onFreeing()`, around
  `macport`'s `detail::` drop helpers), `frame_win32.cpp` (`windowRect`, `WndProc` destroy handling, `quitsWith`,
  `initialize`), `frame.cpp` (`::DestroyWindow` → `detail::destroyNativeWindow`), `rootview_win32.cpp` (`penMessage`,
  pen tap/drag, `WM_SHOWWINDOW`, ANSI `WM_CHAR`, `FrameDispatchScope`), `fluentstyles.cpp` + both `themedstyles.h`
  (`FluentTabItem/TabPane/ScrollbarTrack/Thumb/Arrow` styles; `ThemedViewStyle::themeChanged()` on Windows).
* Design merges: hotkeys: `RunLoop::dispatchHotkey(target, vk, mask)` → `UIInputManager::routeHotkeyDown`, Windows
  finds the target from `msg.hwnd`, the Mac passes its `RootView` (`rootview_macos.mm`). Theme refresh: `linuxport`'s
  `themeChangedIn()`; `detail::releaseNativeThemes` removed on all platforms. Pen timing: `performanceSeconds()` in
  `pen.cpp`, QueryPerformanceCounter on Windows, `steady_clock` elsewhere.
* Fixed in the user's resolutions: `controls.cpp` (first conflict half-resolved; `Control::` functions live in
  `control.cpp` now), `parser.py` (`FALLBACK_CACHE_DIR` back to `tools/reflectgen/.venv`), `ReflectGen.cmake`
  (`linuxport`'s stamp-based pip install restored, `macport`'s delete-the-venv-on-failure dropped, `CMAKE_HOST_WIN32`),
  `reflection.cpp` (`isWritableType` lists exact built-in integer types and `u16string`).
* Checked: all 55 shared sources syntax-checked with GCC as a non-Windows platform (scratch `platform.h` shim): 52 pass;
  `uiinputmanager.cpp`/`.h` (Win32 calls from `linuxport`, needs a platform split before the Mac builds),
  `componentsettings.cpp` (json5 `<cmath>`, Phase 0 step 1), `newui.cpp` (generated `version.h`). Nothing built on
  Windows or the Mac yet.
* `uiinputmanager` platform split (done after the merge): `src/uiinputmanager_platform.h` (top-level/owner window,
  hide/show pointer, pointer position), implemented in `src/win32/uiinputmanager_win32.cpp` (the code that was in the
  shared file), `src/macos/uiinputmanager_macos.mm` (AppKit: `parentWindow`/`sheetParent`, `NSCursor`,
  `CGWarpMouseCursorPosition`; not compiled) and `src/apple/uiinputmanager_stub.cpp` (iOS). Shared syntax check: 53 of 55
  pass (left: json5 `<cmath>`, generated `version.h`).
* Still open after the merge: `test_rootview.cpp` and other Win32-only tests in the
  shared test list; `uicolormanager`/`text` changes not mirrored in the Apple text engine (optional).

Decision: the user merges `macport` and `linuxport` by hand. Claude triaged the 44 conflicts (diff3, measured per
hunk); summary:

* Moved code (`macport` split Win32 code into `src/win32/*_win32.cpp`, `include/newui/win32/`, `src/fluentstyles.cpp`,
  `src/bundle_frames.cpp`; `linuxport` edited it in place): take `macport`'s side, then re-apply `linuxport`'s edit
  in the new file. Worst: `rootview.cpp` (new `penMessage` → `rootview_win32.cpp`), `viewstyle.cpp`/`.h`
  (`FluentTabItemStyle` → fluentstyles, `themeChanged` → `win32/themedstyles.h`), `frame.cpp` (quitsWith,
  notifyThemeChanged → `frame_win32.cpp`), `runloop.cpp` (hotkey routing → `runloop_win32.cpp`; `registerAction`
  removed on `linuxport`), `uicolormanager.cpp` (derived roles: shared, not Win32-only), `bundle.cpp`, `text.cpp`.
* Both sides rewrote: `reflection.cpp` (keep both blocks), `controls.cpp`, `ReflectGen.cmake`, `frame.h`, `parser.py`.
* Mechanical: tests (`L"…"` → `u"…"` from `macport` combined with `TestOwner`/`owner.make<>` from `linuxport`), one-line
  includes/headers.
* Clean merges that may still not build: `linuxport` adds Win32 calls to shared files (`uiinputmanager.cpp`, `pen.cpp`,
  `controls.cpp`, headers) and new tests with Win32 calls (`test_frameownership`, `test_hotkeys`, `test_viewownership`,
  `test_backpointers`, `test_windowclose`, ...), which the Mac build will reject.

## Files changed (need Windows and Mac builds)

None yet.

### Windows build fixes after the merge
* `examples/example1.cpp`: dropped `_CRTDBG_MAP_ALLOC` (its `free` macro broke `Component::free()`).
* `demos/sketch/imagedata.cpp`, `unittests/presentsurface_test_helpers.h`: `newui/newui.h` → `newui/win32/winheaders.h`
  (`newui.h` no longer pulls in `<windows.h>`).
* Tests written on `linuxport` after the split point (`test_frameownership`, `test_windowclose`, `test_backpointers`,
  `test_framewindowrect`, `test_viewownership`, `test_hotkeys`) plus `linuxport` additions to `test_rootview` and
  `test_dialogs`: include `newui/win32/nativehandles.h` (and `dragndrop_com.h` / `geometryconv.h` where used), wrap
  `windowHandle()`/`frameHandle()`/`dialogHandle()` in `newui::win32::toHWND(...)`, `Rect(RECT)` → `fromRECT`, one
  `std::wstring` expectation → `std::u16string`.
* Checked from WSL with Clang targeting `x86_64-pc-windows-msvc` against the installed MSVC and SDK headers, on all 328
  non-3rdparty sources in `out/build/x64-Debug/build.ninja`: 325 clean. The other 3 are artefacts of using Clang
  (`stringutils.cpp` takes its `__clang__` branch; `std::swap` on a `vector<bool>` element is an MSVC extension),
  and MSVC itself compiled both files on `linuxport`.
* Verified on Windows by the user (2026-12-13): full rebuild OK, `newui_tests` run, examples OK, sketch demo runs.
* Mac test build: the non-Windows `newui_tests` uses its own explicit file list (top of `unittests/CMakeLists.txt`), so
  the Win32-only tests need no `#ifdef`. Fixed in that list: `test_stylegallery.cpp` listed twice; it,
  `test_popup_macos.mm` and `test_textinput_macos.mm` passed `unique_ptr` models to `setModel`, which now takes a raw
  pointer (`linuxport`'s ownership: a model nobody owns becomes the controller's). The `.mm` tests are not compiled here.
