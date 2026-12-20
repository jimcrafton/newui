# macOS / iOS port: handoff

Snapshot: 2026-11-22. Branch `macport`, last commit `271a0f4 phase 2.4 mac port`.
Read this first when resuming. The detailed plans are:

* [macos-ios-port-plan.md](macos-ios-port-plan.md): overall design, subsystem-by-subsystem, phased roadmap
* [phase0-portability-plan.md](phase0-portability-plan.md): Phase 0 step by step, with status table

## Working rules

* **Claude never commits and never pushes** (`CLAUDE.md`, still untracked: the user hasn't added it).
  Changes are left in the working tree for the user.
* **No Windows machine is available to Claude.** Anything touching MSVC-only code has to be built and tested on
  Windows by the user after each step. Say what was and wasn't verified.
* Scratch work goes in the session scratchpad, not in the repo (the spike build tree, venv and stub headers
  there are disposable).

## Decisions made

* Min OS: macOS 12, iOS 16. Coordinates: device pixels (same as Windows; `dpiScale` = backing scale).
* Closing the last window quits the app on macOS. macOS menu: global menu bar only (in-window `MenuBar` hidden).
* Settings: JSON5 files in Application Support (same format/API as Windows). Machine scope on macOS:
  `/Users/Shared/<company>/<app>/settings.json`; iOS and sandboxed apps fall back to the user file.
* reflectgen sizeof probe: skipped when targeting iOS (only feeds an optional memory estimate in the build log).
* Platform macros come from the compiler (`_WIN32`, `__APPLE__`, `TARGET_OS_*`) via `platform.h`, never from
  CMake `-D` flags. Prefer separate files (`src/win32|macos|ios`) over `#if` in shared code.
* Architecture: same as Windows. One native window, one native view backing `RootView`; Objective-C++ only in
  `src/apple|macos|ios/`; present via IOSurface-backed `CALayer` contents.

## Environment (this Mac, Apple Silicon)

| Tool | State |
|---|---|
| Xcode | 26.6 at `/Applications/Xcode-26.6.0.app`, selected with `xcode-select -s`; macOS 26.5 / iOS 26.5 SDKs |
| CMake | 4.4.5 at `/Applications/CMake.app` (not part of Xcode); **not yet on `PATH`**: call `/Applications/CMake.app/Contents/bin/cmake` or install the command-line links |
| Python | 3.13.1 from python.org (`/usr/local/bin/python3.13`), matches the Windows machine. Apple's 3.9.6 untouched |
| Homebrew | not installed |
| reflectgen venv | **not created in the repo** (the spike used a scratch venv, since deleted with the wrapper). Create: `python3.13 -m venv tools/reflectgen/.venv` then `.venv/bin/pip install -r tools/reflectgen/requirements.txt` (`clang==21.1.7`) |
| libclang | `LIBCLANG_PATH=/Applications/Xcode-26.6.0.app/Contents/Developer/Toolchains/XcodeDefault.xctoolchain/usr/lib/libclang.dylib` |

## What the spike established (2026-11-20/21)

* **Win32 coupling:** with stubbed Win32 headers, only 32/75 public headers and 4/62 sources compile with
  Apple Clang (`color`, `namemanager`, `newui`, `piecetree` are clean).
* **Confirmed on Apple Clang:** `wchar_t` is 4 bytes; `typeid().name()` is mangled (`N5newui4SizeE`);
  `size_t` ≠ `uint64_t` (but no per-type integer overloads found in `reflection.h`: downgraded to an audit).
* **Real Clang-vs-MSVC conformance errors:** `classinfo()` used in templates before its declaration (8 sites in
  `reflection.h`: lines 680, 688, 1081, 1254, 1335, 1868, 1870, 1943); `delegate.h:338` uses `RunLoop` while
  incomplete; wide-string-path `ifstream`/`ofstream` (`componentsettings.cpp:99,179`); `\` path separators
  (`bundle.cpp`, `fontmanager.cpp`); vendored `svgandme/svg/core_table.h` needs `<iostream>`.
* **CMake:** `cmake -G Xcode` configures the whole project with a venv wrapper at the Windows path
  (without it, `cmake/ReflectGen.cmake:46` fails on the hard-coded `.venv/Scripts/python.exe`). Blend2D and
  asmjit configure and build under Xcode on Apple Silicon.
* **reflectgen:** runs on the Mac (found 73 of 75 headers). Plain parse fails on `windows.h`; with Win32 stubs
  it fails on `<cstdint>` unless given `-isysroot <SDK>` and `-isystem <SDK>/usr/include/c++/v1`; with those it
  reaches the real `classinfo`/`RunLoop` errors above. So no generated output on the Mac until Steps 1.2/1.3
  (and 3.3 for `windows.h`).
* **sizeof probe:** does not build on macOS (includes `reflection.h` → `utils.h` → `windows.h`, plus the same
  two Clang errors), contrary to its own header comment.

## Uncommitted changes in the working tree

Only this handoff file (and the untracked `CLAUDE.md`, the user's call). Step 2.4 was committed by the user as `271a0f4`;
whether the examples/demos built on Windows was not confirmed to Claude (see Next actions).

What 2.4 contained, for reference:

* `ClipboardManager::setText/getText/textMimeData` and the drag-and-drop text API (`onProvideText`, `onTextDropped`,
  `onTextDroppedAt`, `onTextDragOver`, `extractUnicodeText`, `TextDataObject`, `StartDragOperation`, `currentText_`,
  `rootview.cpp`) use `std::u16string`. Mime names, format names and file paths stay `std::wstring`.
* The temporary `toWideString`/`fromWide` bridges from 2.2 were removed from `controls.cpp`/`test_texthistory.cpp`
  (the helpers stay in `utils.h`, `_WIN32` only, for the DirectWrite calls in `text.cpp`).
* Examples and demos that still used wide text with `TextField` were converted: `clipboard1`, `dragdrop1`,
  `uiinputmanager1`, `loadcoloreditor1`, `demos/manyrows`, `demos/sketch`. These are probably not in the user's default
  Windows target, so **ask them to build all targets**, not only `newui_tests`.

## What is done (all verified on Windows unless noted)

Step 1.1-1.8 and 2.1-2.4 are done and committed (2.4's Windows verification of examples/demos unconfirmed). Notes worth remembering:

* 1.2 needed more than the plan: forward declarations of `classinfo`, plus a `DependentOn<Tag, T>` alias in `reflection.h`
  so Clang accepts member access on the still-incomplete `Class`/`Property`.
* 1.7: `readableTypeName()` in `utils.h` (`__cxa_demangle` on Clang/GCC) underlies `demangleTypeName`, `extractNamespace`,
  `qualifiedTypeName`, `automation.cpp typeName`.
* 1.8 found two real bugs: `Property::readValue/writeValue` matched integer types by width typedef (broke `size_t`/`long`
  on Apple), and `ObjectWriter::writeInt*` ignored `signedVal` (negative ints never round-tripped). Both fixed. Known,
  left alone: `ClassReader` only has 32-bit `readInt()`; 64-bit values go through `double`.
* 2.1 portable `utf8ToUtf16`/`utf16ToUtf8`; 2.2 text core on `char16_t`; 2.3 UxTheme class names are `std::string`
  (converted to wide at `OpenThemeData`), dead `wstring` property branches removed.
* 1.9 (optional `clang-cl` build) skipped: the user never said whether the Clang tools are installed.

## Where we are in Phase 0

| Step | Status |
|---|---|
| 0.1 Windows baseline test count | never recorded (not needed so far: every step was verified by a green build + test run) |
| 1.0 Portability sweep script `tools/portcheck/` | not started (method lives in the scratchpad: stub `windows.h` + `clang++ -fsyntax-only`) |
| 1.1-1.8 | done, verified |
| 1.9 `clang-cl` | skipped (optional) |
| 2.1-2.3 | done, verified |
| 2.4 clipboard/dragndrop to `u16string` | done; all targets (examples, demos) build on Windows after include/`utf16ToUtf8` fixes (uncommitted) |
| 2.5 final grep | done (all hits are Win32-boundary files); only the emoji/CJK TextField hand-test is pending |
| 3 Win32 out of public headers | 3.1 done (`platform.h`, `win32/nativehandles.h`); 3.2 done in tree, Windows build pending (geometry already verified); 3.3 next |
| 4 first Mac build | not started |

## Step 3 order change (decided 2026-11-22)

3.3 (drop `<windows.h>` from `newui.h`) moves to the END of Step 3: 31 public headers still use Win32 types, so do 3.4, 3.5, 3.6
first, then 3.3. 3.2 is verified on Windows. 3.4 slice 1 (Cursor + RunLoop) is in the working tree, Windows build pending:
`NativeCursorHandle` (`platform.h`, `toNativeCursor/toHCURSOR` in `win32/nativehandles.h`), `Cursor::handle()` and
`View::resolvedCursor()` return it, `RunLoop::TimerHandle` is `std::uintptr_t`, `RunLoop::runModal` takes `NativeWindowHandle`,
`TimerProc` replaced by a file-local `winTimerProc` calling public-but-internal `RunLoop::timerFired`.
3.4 slice 1 verified on Windows. Slice 2a (Dialog + ContextMenu) in tree, Windows build pending: `Dialog::show*`/`dialogHandle()`/`showModal`
take/return `NativeWindowHandle`; `ContextMenu::show`, `handle()`, `MenuItem::ownerMenu_` use new `NativeMenuHandle`
(`toNativeMenu/toHMENU`); tests updated. Still to do: `MenuItem::bitmap()` (HBITMAP) check, `PopupTool`/`CalloutTool`
(their `HWND`+`HINSTANCE` feed the `RootView` constructor, so do with slice 3), `ClipboardScope` (3.5, detail namespace),
slice 3 (Frame/RootView accessors).
Slice 2a verified on Windows. Slice 3 in tree, Windows build pending: `Frame::frameHandle()`/`RootView::windowHandle()` return
`NativeWindowHandle`; `RootView(NativeWindowHandle, NativeInstanceHandle, ...)`, `PopupTool`/`CalloutTool` ctors likewise
(new `NativeInstanceHandle`, `toNativeInstance/toHINSTANCE`). Every call site in src/examples/demos/unittests was wrapped with
`newui::win32::toHWND(...)` by script (harmless where the callee takes a NativeWindowHandle). Private members (`frameHandle_`,
`viewHwnd_`, `externalParentHwnd_`, ...), `getTarget(HWND)`, `WndProc` and `Application::instanceHandle()` stay Win32 until 3.6.

## Next actions, in order

1. Ask the user to confirm all targets (examples and demos too) build after 2.4; fix any errors they paste.
2. Step 2.5: `grep -rnE 'wstring|wchar_t|\bL"' include src`; every remaining hit must be in a file that calls Win32 APIs
   (`uicolormanager`, `dialogs`, `filewatcher`, `clipboardmgr`/`dragndrop` internals, `automation` pipe code, `text.cpp`
   DirectWrite literals, `viewstyle.cpp` `OpenThemeData`). Hand-test: type/select/copy/paste emoji and CJK in a TextField.
   Update the plan's status table.
3. Decide on 1.0 (sweep script) and 1.9; then Step 3 (the big refactor: `windows.h` out of public headers), then Step 4.

## Working method that has worked (reuse it)

* Make the change, then check what can be checked on the Mac with Apple Clang `-fsyntax-only` and the stub `windows.h`
  (scratchpad `/tmp/stub2/windows.h` defines `WORD UINT HWND WPARAM LPARAM DWORD`; recreate if gone). In shell scripts,
  **quote include paths: the repo path contains a space** (`/Volumes/Music Data/...`); use a bash array.
* Pure-C++ pieces can be built and run natively on the Mac: `test_piecetree.cpp` + `piecetree.cpp` + the UTF-16 helpers
  + `3rdparty/googletest/googletest/src/gtest-all.cc`/`gtest_main.cc` (13 tests pass).
* MSVC stops at the first failing file, so expect the user to paste errors one file at a time. Blanket `L"..."` -> `u"..."`
  conversions caught DirectWrite literals once (`test_text.cpp`): when converting, always exclude `CreateTextFormat`,
  `CreateTextLayout`, `CreateWindow` and similar Win32 calls.
* Say plainly what was and wasn't verified; the user runs Windows builds and reports back ("works on windows, next step").

## Open items

* None of the design decisions are open.
* Not yet done: put CMake on `PATH`; create the repo venv; add `CLAUDE.md` to git (user's call).

## 3.4 done, 3.5 in progress (2026-11-22)

3.4 slices 1-3 verified on Windows. 3.5 in tree, Windows build pending: `dragndrop.h` keeps only `DropEffect`, `VirtualFile`,
`DropSource`, `DropTarget`; everything OLE (`extract*`, `TextDataObject`, `VirtualFileDataObject`, `COMDropSource`, `COMDropTarget`,
`StartDragOperation`, `StartVirtualFileDrag`, `toDropEffect*`) moved to `include/newui/win32/dragndrop_com.h`;
`enum_format_etc.h` moved to `include/newui/win32/`. `RootView::comDropTarget_` is a `std::shared_ptr<void>` holding a
`DropTargetRegistration` (defined in `rootview.cpp`). Not yet done from 3.5: `ClipboardScope`/`clipboardmgr.h` (UINT, HWND, HGLOBAL
types) and `MenuItem::bitmap()` (HBITMAP).

3.5 OLE part verified on Windows. 3.5 clipboard + bitmap in tree, Windows build pending: `clipboardmgr.h` uses `ClipboardFormat`
(`std::uint32_t`) instead of `UINT`, `handleRenderAllFormats(NativeWindowHandle)`; the `detail::` HGLOBAL/`ClipboardScope`/CF_HTML helpers moved to
`include/newui/win32/clipboard_win32.h`; `MenuItem::bitmap()/setBitmap()` use new `NativeBitmapHandle` (`toNativeBitmap/toHBITMAP`).
Then remaining before 3.3: 3.6 (peers, WndProc, `Application::instanceHandle()`, private HWND members, `getTarget(HWND)`), 3.7.

3.5 clipboard + bitmap verified on Windows (2026-11-22). 3.6a in tree, Windows build pending: `Application::instanceHandle()` /
`dummyWindowHandle()` return `NativeInstanceHandle`/`NativeWindowHandle`; `Frame/RootView::getTarget` take `NativeWindowHandle`;
private members renamed/retyped (`Frame::frameHandle_`, `RootView::viewHandle_`, `externalParentHandle_`, `externalInstanceHandle_`);
`PopupFrame/ToolFrame::initialize(NativeWindowHandle)`, `owner_`, `PopupTool::ownerHwnd_`, `enableDarkModeForWindow(NativeWindowHandle)`.
Still Win32 in public headers for 3.6b+: `handleMessage/WndProc/WNDPROC` (Frame, RootView, PopupFrame, ToolFrame, Dialog, Application),
`fromWindow(HWND)`, `PresentSurface::setWindow/window/paint(HDC)` + GDI/DXGI surfaces, `graphics.h` HDC/HBITMAP, `translateKeyEventInfo`,
`UINT commandId` (menus), `text.h systemCaretWidth`, `utils.h translateButtonMask`, `popupframe.h MouseHookProc/kDismissMessage`.

3.6a verified on Windows. 3.6b in tree, Windows build pending: new `NativeDeviceContextHandle` (`platform.h`, `toNativeDC/toHDC`);
`PresentSurface::setWindow/window/paint` and Gdi/Dxgi surfaces use `NativeWindowHandle`/`NativeDeviceContextHandle`; `Image::memDC()`
returns `NativeDeviceContextHandle`, its `dibSection_/memDC_/oldBitmap_` and `GdiPresentSurface`'s members are opaque; call sites in
popuptool.cpp/menus.cpp and unittests/test_graphics.cpp convert with `toHDC`.

3.6b verified on Windows (2026-11-26). 3.6c in tree, verified building on Windows (examples/demos included): `platform.h` gained
`NativeMessage/NativeWParam/NativeLParam/NativeLResult/NativeWindowProc` (bit-compatible with UINT/WPARAM/LPARAM/LRESULT/WNDPROC on x64 only);
`handleMessage`, `Frame/RootView::WndProc`, `Application::DummyWndProc`, `RootView::fromWindow`, `updatePenState`, the `WNDPROC` members use them
(definitions convert to `HWND` at the top; `lpfnWndProc` sites use `reinterpret_cast<WNDPROC>`). `platform.h` is now included from `newui.h`
and every header that uses a `Native*` type. `Image::memDC()` needs `//@reflect ignore=true`. Next: small leaks (`translateKeyEventInfo`, menu
`UINT commandId`, `systemCaretWidth`, `translateButtonMask`, `popupframe.h MouseHookProc/mouseHook_`), then 3.7, then 3.3.

3.6c and the small leaks verified on Windows (2026-11-26): `translateKeyEventInfo`/`translateButtonMask`/`translateKeyMask`, menu `commandId`/`dispatchCommand`,
`Caret::systemCaretWidth`, `PopupFrame::mouseHook_/MouseHookProc/kDismissMessage` are now opaque (`utils.h` includes `platform.h`). Remaining: 3.7, then 3.3
(drop `<windows.h>` from `newui.h`).

3.3 in tree, Windows build pending (2026-11-26): `newui.h` no longer includes `<windows.h>`; the SDK setup moved to `include/newui/win32/winheaders.h`
(pulled in by `nativehandles.h`, the PCH `src/newuicommon_precomp.h`, `src/main.cpp`, and an explicit include added to every example/demo/unittest
file). `viewstyle.h` lost its uxtheme classes: `ThemedViewStyle` and every `Themed*/Fluent*` style are in `include/newui/win32/themedstyles.h`.
`DispatchMenuMeasureItem/DrawItem` moved to `include/newui/win32/menus_win32.h`. Mac check: every public header parses standalone with Apple Clang
(no windows.h) EXCEPT `controls.h` (and `textfolding.h` through it), which still includes `win32/themedstyles.h` and exposes `Themed*Style` types in its
public API (`Progress::fillState`, `ScrollBar`/`Edit`/`TabControl` members). That needs a design decision (platform-neutral style layer) before the Mac
control port. Check script: scratchpad `hdrcheck.sh` (syntax-checks each header with `clang++ -fsyntax-only`, repo path quoted).

3.3 verified building on Windows (2026-11-26) after adding `win32/themedstyles.h` includes to `viewstyle/rootview/menus/themedata.cpp` and
`test_viewstyle/test_menus.cpp`. Unit tests and example hand-tests not yet reported. Open: platform-neutral style layer for `controls.h`;
3.7 (new async APIs); then Step 4 (first Mac build).

3.6c, small leaks and 3.3: unit tests and example hand-tests OK on Windows (2026-11-26). Starting Step 4.

## Step 4 started (2026-11-26): first Mac build

Done and verified on this Mac (Xcode 26.6, CMake 4.4.5, `out/macos`, Debug): `libnewui.a` builds; `ctest` 78/78 pass.

    python3 -m venv tools/reflectgen/.venv && tools/reflectgen/.venv/bin/pip install -r tools/reflectgen/requirements.txt   # once
    cmake -S . -B out/macos -G Xcode
    cmake --build out/macos --config Debug -- -quiet
    ctest --test-dir out/macos -C Debug
    git checkout VERSION.state   # every build bumps this tracked file

* 4.1: `CMakeLists.txt` splits `newui` into a shared list and an `if(WIN32)` list (a `.cpp` moves up once it no longer needs `<windows.h>`);
  PCH, Windows libs, app/examples/demos/automation are WIN32-only. reflectgen/scriptgen use `.venv/bin/python3` off Windows, Xcode's
  `libclang.dylib` (`xcode-select`), SDK flags, and a new `generate_reflection.py --exclude` (Apple skips `include/newui/win32`,
  `controls.h`, `textfolding.h`). `reflectgen_lib` ignores libc++'s inline namespace (`std::__1`). `winheaders.h` is empty off Windows.
* 4.2: sizeof probe builds on macOS; skipped for iOS (iOS configure untested).
* 4.3: library builds, but there are NO Apple stub peers yet; the 30 Windows-dependent `.cpp` files are simply left out.
* 4.4: Mac `newui_tests` = version, delegate, curveinterpolation, namemanager, command, undostack. Others need either a left-out source
  (link: `utf16ToUtf8`/`utf8ToUtf16` in `utils.cpp`, `toBLCompOp`, `View`, `DisplayValue`, `FontManager`, `UIColorManager`, `RunLoop`) or have
  Windows code in the test file. Next: move the pure helpers in `utils.cpp` into a shared file, then `displayunit`, `pen`, `view`.
* Windows build and tests OK with these changes (2026-11-26).
* Not checked: generated registration `.cpp` diff vs Windows; Release config; the 493 compiler warnings.

Next step done (2026-11-26), Windows build OK: pure code moved out of Windows-only files - new `src/stringutils.cpp` (UTF-8/16,
`normalizePath`, type names), `src/compositing.cpp` (`toBLCompOp`), `src/displayunit.cpp` and `src/graphics.cpp` and `src/pen.cpp` are now shared,
with their Windows halves in new `src/win32/graphics_win32.cpp` and `displaymetrics_win32.cpp` (`DisplayMetrics::forWindow/forDpi`). Mac tests add
piecetree, enumserialization, delegateserialization (106 total at time of writing: check ctest). Remaining link blockers: `FontManager`
(property, shapes, font, displayunit), `View`/`Cursor`/`RootView` (layout, viewpath, splitter, proxies, segmentedcontrol), `UIColorManager`, `RunLoop`.

Round 1 of the `view.cpp` split (2026-11-26), Windows build OK. `view.cpp`, `viewstyle.cpp`, `cursor.cpp` are shared; Windows halves are
`src/win32/view_win32.cpp` (screen conversions), `themedstyles.cpp` (Themed*/Fluent* + their pixel helpers), `cursor_win32.cpp`; Apple
placeholders in `src/apple/` (`view_stub.cpp` aborts, `cursor_stub.cpp` returns no handle). Seam: new `View::asRootView()` replaces the
`dynamic_cast<RootView*>`; `RootView::markDirty(view, rect)`, `notifySubViewRemoved`, `generateDefaultName` are virtual. Mac: build OK, ctest 106.
Round 2 (agreed): Core Text `FontManager` + fixed-palette `UIColorManager` on Apple, `forDpi` into shared code, and an Apple `gfx::Image` backing (`createDibBackedImage`, `releaseGdiResources`). Full `rootview.cpp` split is
left to Phase 1.

Round 2 (2026-11-26), Windows build pending. Mac: build OK, ctest 213/213. `FontManager` and `UIColorManager` are shared with a per-platform hook
(`src/fontmanager_platform.h`, `uicolormanager_platform.h`; Windows halves in `src/win32/*`, Core Text and a fixed palette in `src/apple/*`).
`SystemFontInfo` gained `faceIndex` (.ttc faces). `forDpi` is shared; Apple `forWindow` is a stub; Apple `gfx::Image` is plain Blend2D memory.
`bundle.cpp` is shared (std::filesystem; `bundle_platform.h` for executable path / app name); Frame/Dialog/RootView load-save moved to
`src/bundle_frames.cpp` (Windows list for now); removed a duplicate explicit instantiation. Apple UI font is Helvetica Neue (TODO: San Francisco).
Next blockers for the reflection tests (property, shapes, reflectionio): the generated registration covers every class, so linking it needs either
excluding unported headers from the Apple scan (tried: leaves 18 missing symbols) or porting those: `RunLoop`, `Frame` binding lookups,
`Controller`/`ItemController`/`ListController`, `SpecialFolders`.

## Session state (2026-12-11), saved before restart

* Mac: Round 2 builds, ctest 213/213 (re-verified this session). Everything is still uncommitted (user commits).
* Windows checkout is `D:\code\newui-macport`. Round 2 Windows build in progress:
  * `cmake/ReflectGen.cmake` now creates `tools/reflectgen/.venv` and pip-installs `requirements.txt` automatically on first
    configure (a fresh checkout has no venv). Confirmed working: configure succeeded and the build reached object 286/547.
  * Fixed `src/win32/uicolormanager_win32.cpp`: duplicated `namespace newui {` (C2039/C1075). Windows rebuild result not yet reported:
    expect further errors one file at a time (MSVC stops at the first failing file); the other new files' braces/namespaces look sane.
* clangd-lsp plugin: `/plugin` reported "Not installed: clangd-lsp". After restart check `/plugin` Installed tab / `/reload-plugins`.
  `clangd` exists on this Mac (`/usr/bin/clangd`) but there is no `compile_commands.json` (Xcode generator doesn't make one; would need a
  Ninja tree with `-DCMAKE_EXPORT_COMPILE_COMMANDS=ON`).
* Next: (1) user's Windows rebuild/errors; (2) Mac reflection-test link blockers: `RunLoop`, `Frame` binding lookups,
  `Controller`/`ItemController`/`ListController`, `SpecialFolders` (Apple stubs/ports; 18 missing symbols).
* Reminder: `git checkout VERSION.state` after each build; CMake is at `/Applications/CMake.app/Contents/bin`.

## Round 2 verified on Windows; reflection-test blockers re-examined (2026-12-11)

* Windows build OK with Round 2 (after the `uicolormanager_win32.cpp` duplicate-namespace fix). Mac: build OK, ctest 213/213.
* Added `src/apple/specialfolders_apple.cpp` (`roamingAppData` = `~/Library/Application Support`, `programData` = `/Users/Shared`).
* `.clangd` (repo root, untracked) points clangd at `out/clangd/compile_commands.json` (configure-only Makefiles tree:
  `cmake -S . -B out/clangd -G "Unix Makefiles" -DCMAKE_EXPORT_COMPILE_COMMANDS=ON`).
* Tried adding `test_property/test_shapes/test_reflectionio` to the Mac tests. Without registration they segfault (`classinfo<T>()` is null):
  they need `registerReflectionData()` run first (`test_reflection.cpp` does it via a global gtest Environment, but includes `controls.h`; a small
  Apple-only Environment file works for that part). Linking `registerReflectionData` then needs every registered class, and stubbing does NOT
  converge: even `Controller`/`ViewController` stubs pull `Frame`, `Dialog`, `MenuBar`, `RunLoop`, `DocumentController`, `FrameController`, the whole
  `text::` layer (`TextStorage/Selection/Layout/Caret/Renderer`). Excluding `popupframe.h`/`popuptool.h` from the scan doesn't help either.
  Reverted; tree is back to the 213-test state. Decision needed: port `RunLoop`, `Frame`/`Dialog` (headless parts) and `text.cpp` for real (Phase 1),
  or scan only a curated subset of headers on Apple so registration covers the portable classes.

## Option 1 chosen: real ports, in dependency order (2026-12-11)

Order: **RunLoop** (done, below) -> headless `Frame`/`Dialog`/`MenuBar`/`Application` pieces -> `text.cpp` (+ `TextStorage/Selection/Layout/Caret/Renderer`)
-> `controllers.cpp` (needs Frame/Dialog) -> then add `test_property/test_shapes/test_reflectionio` and an Apple global Environment calling
`registerReflectionData()` (see the previous section for why those need every registered class to link).

RunLoop split (Windows build pending): shared `src/runloop.cpp` (queues, timers, actions, thread map); `src/win32/runloop_win32.cpp` = the old
pump (`run`, `runModal`, `runTillNotified`, wake-ups) moved verbatim plus `currentThreadId/startTimer/stopTimer/initPlatform`;
`src/apple/runloop_apple.cpp` = CFRunLoop (version-0 source for post/quit, CFRunLoopTimer for postDelayed, idle between slices, quit veto via
`onEnding`). `runloop.h` gained only private members: `initPlatform()`, `currentThreadId()`, `startTimer()`, `stopTimer()`,
`std::shared_ptr<void> platform_`. `newui_app` still lists `src/runloop.cpp` itself (pre-existing duplication, harmless).
Apple gaps (TODO in the file): hotkey `Action` matching in the pump, `runModal` owner disabling/close/Escape, cooperation with NSApplication.
New `unittests/test_runloop_apple.cpp` (13 tests). Mac: build OK, ctest 226/226, RunLoop tests stable over 5 repeats.

## RunLoop verified on Windows; RootView/Frame/etc. split (2026-12-11), Windows build pending

Same pattern each time: shared `.cpp` + `src/<name>_platform.h` (free-function hooks in `newui::detail`) + `src/win32/<name>_win32.cpp` + `src/apple/<name>_apple.cpp`.

* `rootview.cpp` shared (hooks in `rootview_platform.h`: `applyNativeBounds`, `applyCursor`, `releaseNativeThemes`, `startNativeDrag`, `debugOutput`).
  Moved verbatim to `win32/rootview_win32.cpp`: `handleMessage`, `WndProc`, `fromWindow`, `initialize`, `viewCreated`, `releaseWindow`, `updatePenState`,
  the COM drop-target registration, `closeThemedStyles`. Apple: inert lifecycle (`initialize()` returns false), no-op hooks. `rootview.h` unchanged.
* `frame.cpp` shared (hooks in `frame_platform.h`: `setNativeTitle`, `nativeClientSize`); `WndProc/handleMessage/initialize` -> `win32/frame_win32.cpp`.
* `presentsurface.cpp` shared; `createPresentSurface` per platform. New `PresentBackend::Memory` (Apple: plain Blend2D buffer, presents nowhere).
* New `newui::environmentVariable()` (utils.h; `_dupenv_s` on Windows, `getenv` on Apple), used by presentsurface/rootview env reads.
* `controllers.cpp`, `themedata.cpp`, `uiinputmanager.cpp` shared (hooks: `controllers_platform.h` `activeNativeWindow/postQuit`;
  `themedata_platform.h` the uxtheme part/state name tables, Windows only).
* `Control` split out of `controls.h` into `include/newui/control.h` + `src/control.cpp` (no `Themed*` dependency) so `uiinputmanager.cpp` can be shared.
* Mac: build OK, ctest 226/226. Windows build NOT yet verified for any of the above.

Still unresolved for `registerReflectionData()` to link on Mac (reflection tests stay out of the Mac list; the Apple Environment file
`unittests/reflection_environment_apple.cpp` is ready): `Application` (run/setName/setFrame), `PopupFrame`, `PopupTool/CalloutTool`,
`MenuItem` (tree logic: portable)/`MenuBar`/`ContextMenu::dispatchCommand`, `Dialog` (+ showMessageBox/OpenFile/SaveFile), and the `text::` layer
(`text.cpp`: TextStorage/Selection/LayoutEngine/Caret/Renderer; DirectWrite today, needs a Core Text layout engine = the largest piece).
Suggested order: menus.cpp (MenuItem shared) -> application.cpp -> dialogs.cpp (stubs/hook) -> popupframe/popuptool -> text.cpp.

## Frame/RootView split verified on Windows; menus split (2026-12-11), Windows build pending

`menus.cpp` shared: `MenuItem` tree, `ContextMenu::dispatchCommand/setChecked/setEnabled` (model + hooks), `MenuBar` and its buttons. Hooks in
`src/menus_platform.h`: `createMenuBarBackgroundStyle/ItemStyle` (Windows: `ThemedMenuBar*Style`; Apple: plain `ViewStyle`),
`checkNativeMenuItem/enableNativeMenuItem`. `win32/menus_win32.cpp` = the HMENU building, `show()` (TrackPopupMenuEx), `DispatchMenuMeasureItem/DrawItem`,
GDI fallback measure. `apple/menus_apple.cpp` = `ContextMenu::show()` returns false (TODO NSMenu), native build functions empty.
Mac: build OK, ctest 226/226. Remaining link blockers for `registerReflectionData()`: `Application` (instance/run/setName/setFrame), `Dialog`,
`PopupFrame`, `PopupTool/CalloutTool`, and the `text::` layer (47 symbols). Next: `application.cpp`, then `dialogs.cpp`, popups, `text.cpp`.

## Menus verified on Windows; application split (2026-12-11), Windows build pending

`application.cpp` shared (singleton, name/frame, settings, `FrameClosed`, the `run()` skeleton). Hooks in `src/application_platform.h`:
`startPlatform(appName, instanceHandle&, dummyWindowHandle&)` (Windows: DPI awareness, dark-mode opt-in, `ThemeData::reloadForCurrentMode()`,
common controls, buffered paint, the hidden helper window), `stopPlatform()`, `destroyDummyWindow()`. `win32/application_win32.cpp` holds the comctl32
manifest pragma and the dummy window's WndProc, now a file-local `dummyWndProc` (the private static `Application::DummyWndProc` declaration was
removed from `application.h`). Apple: no native setup yet, so `Application::run()` throws "Failed to initialize frame" (TODO NSApplication/UIApplicationMain).
Mac: build OK, ctest 226/226. Remaining link blockers for `registerReflectionData()`: `Dialog` (12 symbols), `PopupFrame` (6), `PopupTool/CalloutTool` (14), and the 47 `text::`.

## Application verified on Windows; dialogs split (2026-12-11), Windows build pending

`dialogs.cpp` shared: `Dialog()`/`~Dialog()`, result/closed state, `show`, `showModal` (x3), `close`, `ensureInitialized`, `handleFrameClosed`.
Hooks in `src/dialogs_platform.h`: `destroyNativeWindow`, `requestNativeClose` (Windows: DestroyWindow / PostMessage WM_CLOSE).
`win32/dialogs_win32.cpp` = the static `showMessageBox/showOpenFile/showOpenFileMulti/showSaveFile/showBrowseForFolder` (IFileDialog), the
anchor/centering helpers, `Dialog::initialize()`, `Dialog::handleMessage()`. `apple/dialogs_apple.cpp`: native dialogs report cancelled/false
(TODO NSAlert/NSOpenPanel/NSSavePanel, UIKit equivalents), `initialize()` false. Mac: build OK, ctest 226/226.
Remaining link blockers for `registerReflectionData()`: `PopupFrame` (6), `PopupTool/CalloutTool` (14), `text::` (47).

## Dialogs verified on Windows (assumed pending); PopupFrame split (2026-12-11), Windows build pending

`popupframe.cpp` is entirely Win32 (window class, WH_MOUSE_LL hook, DWM corners), so it moved verbatim (`git mv`) to
`src/win32/popupframe_win32.cpp`; `src/apple/popupframe_apple.cpp` is an inert stub (`initialize()` false, show/hide no-ops; TODO NSPanel + event monitor).
Mac: build OK. Remaining link blockers for `registerReflectionData()`: `PopupTool/CalloutTool` (14; derives from `ToolFrame`, which is not yet
in the Apple build, so it needs a `toolframe` split first) and the 47 `text::` symbols.

## PopupFrame verified on Windows; ToolFrame/PopupTool split (2026-12-11), Windows build pending

`toolframe.cpp` was all Win32: moved verbatim to `src/win32/toolframe_win32.cpp`; `src/apple/toolframe_apple.cpp` is an inert stub.
`popuptool.cpp` now holds only `CalloutTool` (shared; its `postCreate` guard changed from `toHWND(windowHandle())==nullptr` to `underlay()==nullptr`,
equivalent on Windows since the underlay is created only when the window exists). `PopupTool` moved verbatim to `src/win32/popuptool_win32.cpp`;
`src/apple/popuptool_apple.cpp` keeps the dismiss/key/size logic but has no native window or underlay yet (`present()` no-op, TODO transparent NSPanel).
`src/popuptool.cpp` is therefore in BOTH the win32 and Apple source lists. Mac: build OK, ctest 226/226.
Remaining link blocker for `registerReflectionData()`: the 47 `text::` symbols (`text.cpp`; needs a Core Text layout engine).

## ToolFrame/PopupTool verified on Windows; text split (2026-12-11), Windows build pending

`text.cpp` now holds only the portable half (Caret, TextSelection, TextStorage, TextModel, `drawTextDecoration`). Hooks in `src/text_platform.h`
(`detail::caretBlinkMilliseconds()`); `Caret::systemCaretWidth()` is defined per platform. `src/win32/text_win32.cpp` = everything DirectWrite/Direct2D/WIC
moved verbatim (DirectWriteResources, TextRenderer, TextLayoutEngine, `TextFormatCache`). `src/text.cpp` is in both source lists.
`src/apple/text_apple.cpp` is a first-cut engine on Blend2D shaping (`Font::blFont()` via Core Text lookup): one layout line per text line, hit-testing by
prefix-width measuring (O(n^2) per line), colour runs; NOT yet: word wrap, `TextFontRun` styling, folds, whitespace marks, bidi/complex scripts
(TODO Core Text layout). `DirectWriteResources` is an empty shell there.
**`registerReflectionData()` now links on Mac**: added `reflection_environment_apple.cpp`, `test_property`, `test_shapes`, `test_reflectionio` to the
Mac tests. Mac: build OK, ctest 296/296 (was 226). `textfolding.cpp` is still Windows-only.

## Text split verified on Windows (2026-12-11)

Windows build OK with the text split (`text.cpp` / `win32/text_win32.cpp`). Next: Core Text layout engine for `apple/text_apple.cpp`, then `textfolding.cpp` on Mac.

## Apple text engine: word wrap + tabs (2026-12-11), Windows build pending

`apple/text_apple.cpp`: layout lines now hold wrapped rows (`Row{start,length,x0}`); word wrap breaks after spaces/tabs/hyphens (trailing
whitespace hangs), forced break when a word exceeds the width; tab stops every `tabWidth` digit widths. Column x-positions come from one shaping
pass per tab-free segment (cluster-based, scaled to Blend2D's measured advance), replacing the O(n^2) prefix measuring. `lineRange` returns the
wrapped row and excludes the line break (matches Windows). Renderer draws per row. Still NOT done: `TextFontRun`, folds, whitespace marks, bidi.
New portable test file `unittests/test_textlayout.cpp` (in both the Mac and Windows lists; `test_text.cpp` itself includes d2d1.h so stays
Windows-only). Mac: build OK, ctest 297 (1 disabled).

## Word wrap + tabs verified on Windows (2026-12-11)

Windows build OK with `test_textlayout.cpp` and the Apple engine changes. Next: `TextFontRun` styling in `apple/text_apple.cpp`, then folds / whitespace marks.

## Apple text engine on Core Text (2026-12-11), Windows build pending

`apple/text_apple.cpp` rewritten on Core Text, mirroring the DirectWrite split on Windows (Blend2D elsewhere, platform engine for text):
one `CTTypesetter` per text line, wrapped into `CTLine` rows (`CTTypesetterSuggestLineBreak`, or one row with wordWrap off); tab stops via
`CTParagraphStyle` (`tabWidth` digit widths); hit-testing through `CTLineGetOffsetForStringIndex` / `CTLineGetStringIndexForPosition`
(so ligatures, clusters and bidi come from Core Text); per-row heights from the fonts used. `TextFontRun` done (bold/italic/name/size via
`CTFontCreateCopyWithSymbolicTraits`; underline/strikethrough drawn manually from font metrics, in the colour-run colour). `whitespaceMarks` done.
Drawing: a `CGBitmapContext` (premultiplied BGRA, grayscale AA) per `render()`, text drawn with `CTLineDraw` clipped per colour-run piece,
then copied into a `BLImage` and `blit_image`d. `-framework CoreGraphics` added to the link line. Still NOT done: folds (placeholders),
RTL-aware range rects (a bidi selection should be several rects), fonts are cached per engine only.
Tests added to `unittests/test_textlayout.cpp` (tab stop, font run, hit-test point, renderer smoke test). Mac: ctest 297+4.

## Apple text folds (2026-12-11), Windows build pending

`apple/text_apple.cpp` now mirrors the Windows engine's model: a layout line is the visible text with collapsed folds' placeholders, with
`LayoutSegment`s / `Placeholder`s mapping layout columns <-> text offsets (`toLayout` / `toText`); rows, hit-testing, whitespace marks and
font runs all work in layout columns. `placeholderRects`, `foldAtPoint` and `hitTestRange` (a range reaching hidden text covers its
placeholder, plus the line-break sliver) are done; placeholders draw in `foldColor`. Also fixed `lineLength()` to exclude the line break,
as `text.h` documents (the first cut included it). Tests: two more in `unittests/test_textlayout.cpp`. Mac: ctest 303.
`textfolding.cpp` (FoldingController etc.) can't move yet: it includes `controls.h`, and `controls.cpp` is still Windows-only, so it follows
the controls split. Still open in the text engine: RTL-aware range rects.

## Core Text engine, folds verified on Windows (2026-12-11)

Windows build OK. Next: the `controls.cpp` split (then `textfolding.cpp` follows it).

## controls.cpp, textfolding.cpp, clipboard on Apple (2026-12-11), Windows build pending

**Shared now:** `controls.cpp`, `textfolding.cpp`, `fluentstyles.cpp` (new). **Mac:** build OK, ctest 729 (was 303; 1 disabled, 2 skipped).
* `controls.h` includes `newui/themedstyles.h`, which dispatches to `win32/themedstyles.h` (Windows) or the new `include/newui/apple/themedstyles.h`
  (generated from the Windows header by stripping the uxtheme parts: same public fields/enums/constructors, the Themed* classes draw as a plain
  `ViewStyle` for now, `ThemedViewStyle::paintFromThemeData` is false). If the Windows header gains public members, mirror them in the Apple one.
  Reflection: `cmake/ReflectGen.cmake` no longer excludes `controls.h`/`textfolding.h` on Apple, and excludes `include/newui/apple` on Windows (the
  two headers declare the same class names).
* The Fluent* paint code is pure Blend2D: moved verbatim from `win32/themedstyles.cpp` to `src/fluentstyles.cpp` (shared). On Apple, controls still
  *default* to the Themed* styles, so they are unpainted; making the controls default to Fluent* on Apple is the quick way to get visible controls.
* `controls_platform.h` hooks: `doubleClickMilliseconds/SlopX/SlopY`, `destroyPopupWindow`, `popupOwnerWindow`, `workAreaAround`, `focusNativeWindow`.
  `win32/controls_win32.cpp` = the old inline Win32 calls; `apple/controls_apple.cpp` = defaults + no popup owner (so `DropDownList::openPopup()` does nothing yet).
* `ClipboardManager`: `clipboardmgr.cpp` moved verbatim (git mv) to `src/win32/clipboardmgr_win32.cpp`; `apple/clipboardmgr_apple.cpp` is an in-process
  clipboard with the same contract (text/plain = null-terminated UTF-16 bytes, a set replaces the content, delayed renderers). TODO NSPasteboard.
* Tests now on Mac: `test_texthistory, test_items, test_controllers, test_documents, test_controls, test_table, test_textfolding`. `test_items.cpp` and
  `test_documents.cpp` used Win32 file calls for temp dirs: ported to `std::filesystem` (also valid on Windows); the ClearType test skips off Windows.
* Core Text engine fixes found by those tests: text must be drawn with `kCTForegroundColorFromContextAttributeName` (else Core Text draws black
  regardless of the fill colour: colour runs / text colour were silently ignored); row ascent/height are whole pixels (underline decorations sat on
  half pixels); edits now re-lay out only the touched lines (head/tail line reuse like the Windows engine; `layoutsBuiltLastUpdate`).
* Still Windows-only: `test_text.cpp` (includes d2d1.h), and everything outside the shared list (`rootview` real window, menus native, drag and drop...).

## controls/textfolding/clipboard split verified on Windows (2026-12-11)

Windows build OK. Next: remaining Windows-only modules (see the CMake Windows list), e.g. dragndrop, dibimage, popups/menus natives; or make Apple controls default to Fluent* styles.

## Apple control look (2026-12-11), Windows build pending

Goal: the shared controls should look like macOS, not Windows or Fluent. The Themed* styles are now drawn in the macOS look (Big Sur and later) with Blend2D:
`src/apple/themedstyles_apple.cpp` (push button incl. accent-filled default button, check box / radio, group box, text field with focus ring, progress, slider with
accent fill + white knob, scroll bar as a legacy capsule thumb with **no arrow buttons** (`ThemedScrollbarArrowStyle::partSize` is 0x0), stepper, segmented-control
tabs + tab pane, list/tree selection, disclosure chevrons, header, toolbar buttons, menu bar items, tooltip). Palette = macOS system colours
(`apple/uicolormanager_apple.cpp`, light + dark; accent systemBlue). `include/newui/apple/themedstyles.h` is hand-maintained now (mirror public members of the
Windows header). Shared-code hooks in `controls_platform.h` (Windows impls = the old inline code, moved verbatim): `buttonLabelColor` (white on the default button),
`groupCaptionHasBackdrop` (Apple: no), `paintExpandGlyph` / `paintDropDownArrow` (Apple: chevrons; pop-up button end cap), `styleAsListEdit` (Apple: list/tree/table content
runs to the border: `ThemedEditStyle::listLike`). `ThemedTrackbarTrackStyle::fillFraction` (new, in BOTH headers; Slider sets it; Windows ignores it).
Look at it: `NEWUI_GALLERY_DIR=<dir> newui_tests --gtest_filter='StyleGallery.*'` writes `gallery_light.png` / `gallery_dark.png` (skipped without the variable).
Tests adjusted to be platform-neutral: the 2 ScrollBar arrow-click tests skip when arrows have no size; the TextControl width/ink tests and the Table border-drag test
use the style's client bounds instead of assuming zero padding. Mac: ctest 730.
Not done / known: the UI font is still Helvetica Neue for Blend2D-drawn text (San Francisco is a variable font; Blend2D can't pick weights; Core Text text controls
use the real system font); list rows are plain Items (square selection, not the rounded "inset" look); no iOS variants; colours are hard-coded, not read from NSColor
or the user's accent; the pop-up/menu popups and context menus are still unimplemented natively.

## Phase 1 started: real macOS window (2026-12-12), Windows build pending

`src/macos/` (Objective-C++, ARC, macOS only; iOS keeps the inert `src/apple` stubs): `frame_macos.mm` (NSWindow + delegate),
`rootview_macos.mm` (`NUIRootView`: mouse, wheel, keys, focus, cursor shapes), `application_macos.mm` (NSApplication, Quit menu item),
`presentsurface_macos.mm` (CGImage copy into a layer-hosting view), `view_macos.mm` (screen conversions), `displaymetrics_macos.mm`.
`macaccess.h` is the door into `Frame`/`RootView` private members: both headers now declare `friend struct detail::MacAccess` (the only
shared-header change). `RunLoop::run()` on the main thread hands over to `[NSApp run]` when the application registered it
(`src/apple/mainloop.h`); idle tasks run from a BeforeWaiting observer. Without that registration (tests) it behaves as before.
`Color::fromSystemColor()` has an Apple mapping onto `UIColorManager` roles. `example1`, `layout1`, `animation1` build and run on macOS
(their Windows-only includes are now guarded). Mac: build OK, ctest 730.

Verified on this Mac (non-Retina, scale 1) by driving a real window with synthesized NSEvents: click, typing/Backspace in a TextField,
Cmd+A, programmatic resize, idle tasks, localToScreen/screenToLocal, close and Quit both returning from `run()`.
NOT verified: anything seen on screen (screencapture is blocked from Claude's shell; only the layer's image was inspected), a real
mouse/trackpad/keyboard, live drag-resize, Retina (scale 2), multiple monitors.

Not done: NSTextInputClient (dead keys, emoji, IME), Command vs Control (`kmCtrl` covers both), Option/Cmd caret movement, `Action`
hotkeys, the app's menus in the global menu bar, `runModal` owner disabling, popups/dialogs/context menus, custom cursors, drag and drop,
NSPasteboard, Light/Dark change notifications, IOSurface present.

Next: user hand-test of `out/macos/Debug/example1` and `layout1`; then NSPasteboard, the global menu bar, and popups (NSPanel) so that
`DropDownList` and context menus work.

## NSPasteboard clipboard (2026-12-12)

User hand-tested `example1`, `layout1`, `animation1` on the Mac: all run and seem OK.

`src/macos/clipboardmgr_macos.mm` backs `ClipboardManager` on macOS (`apple/clipboardmgr_apple.cpp` is now iOS only): known mime types use
the system pasteboard types, others become `org.newui.mime.<hex>`; file lists are file URLs (drop effect is private to newui apps);
images are written as PNG and read from PNG or TIFF; delayed renderers use a pasteboard owner and need a real window, as on Windows.
`NEWUI_PASTEBOARD=<name>` selects a private pasteboard; `unittests/test_clipboard_macos.mm` sets it for the whole test binary, so ctest
leaves the user's clipboard alone. Mac: build OK, ctest passes. No Windows code changed (CMake edits are in the non-Windows branches).
Not verified: paste to/from another real application by hand.

Next: the global menu bar, then popups (NSPanel) for `DropDownList` and context menus.

User confirmed (2026-12-12): live resize of the examples is smooth on the Mac (Phase 1 exit criterion). Retina (scale 2) is still unverified.
`layout1` matches Windows (user confirmed; the "missing parts" were `themes1`, which is not yet built on the Mac). Added the missing
`darkgreen` named colour (shared `color_constants.h`). Mac: ctest 738/738.

## Global menu bar and .app bundles (2026-12-12), Windows build pending

User direction: the Mac port follows Apple conventions (no in-window menu bar; `Bundle` works like a macOS bundle).

* `src/macos/menus_macos.mm`: a `MenuBar` hides itself and its `MenuItem` tree is published to the global menu bar for the active window
  (app menu, the app's menus, Window, Help); menus refill when opened, keeping the items AppKit adds. `ContextMenu` builds a real `NSMenu`.
  "Ctrl+X" shortcut text becomes Command-X. New shared hooks `menuBarIsNative()`/`menuBarChanged()`; `MenuBar` gained a destructor.
  `apple/menus_apple.cpp` is iOS only. Not done: item icons, owner-drawn items.
* `Bundle` in a `.app`: `Contents/Resources` (plus `.lproj`), `Info.plist` (`CFBundleDisplayName`/`Name`, `ShortVersionString`,
  `NewuiCompanyName`), read-only (the `write*()` calls on `resourcesDir()` return false). Unbundled programs behave as before.
  Hooks `bundleLayout`/`readPackageInfo`/`localizedResourcePath` in `bundle_platform.h`.
* Mac examples (now including `themes1`) build as `.app` bundles in `out/macos/Debug/`. `themes1` has no File > Exit on the Mac.
* Mac: build OK, ctest 742/742. Not verified by hand: clicking the menus, Command shortcuts, launching the `.app`s from Finder.

Next: popups (NSPanel) so `DropDownList` and tooltips work; custom cursors (`themes1` reports `loadPath()` failing).

## Popups: DropDownList on the Mac (2026-12-12)

The menu bar and `.app` bundle work is committed (`f6808c6`).

`src/macos/popupframe_macos.mm` backs `PopupFrame`: a borderless non-activating `NSPanel`, a child window of its owner, never key (so
arrow keys, Return and Escape stay with the `DropDownList`). Local/global event monitors and owner notifications dismiss it (click
elsewhere, which is swallowed; owner resize/close/resign key; app deactivation). `src/macos/controls_macos.mm` implements the
native-window hooks of `controls_platform.h` (the drawing hooks stay in `apple/controls_apple.cpp`; iOS gets `controls_ios_stub.cpp`).
Popup panels get hover tracking although never key, and Quit ignores them. No shared C++ changed; CMake edits are in the non-Windows
branches. Mac: build OK, ctest 748 (6 new in `test_popup_macos.mm`). Not verified by hand: how it looks, hover, wheel scrolling in a
long list, clicks in another application, a drop-down near the bottom of the screen.

Still stubs on the Mac: `ToolFrame`, `PopupTool`/`CalloutTool` (needs a transparent panel), dialogs. Custom cursors (`themes1` reports
`loadPath()` failing).

`mvc1` (it has a `DropDownList`) now builds on the Mac as `out/macos/Debug/mvc1.app`; its two Windows includes are guarded and the
closed-frame `printf` no longer prints the HWND. Windows build of that edit pending.

User hand-tested (2026-12-12): `mvc1`, its `DropDownList` popup and keyboard input all seem OK.

## PopupTool and ToolFrame on the Mac (2026-12-12), Windows build pending

`PopupTool`/`CalloutTool`: `src/apple/popuptool_apple.cpp` keeps the shared model (underlay, compositing, dismiss); the window is
behind `src/apple/popuptool_platform.h` (`src/macos/popuptool_macos.mm`: transparent borderless `NSPanel`, child of its owner,
takes the keyboard, resigning key = lost focus; iOS: `popuptool_ios_stub.cpp`). `RootView::initialize()` on macOS asks
`preCreateHints()` for `kTopLevelPopupStyle`. `ToolFrame`: `src/macos/toolframe_macos.mm` (utility `NSPanel`, close hides,
key only if `activatesOnClick()`); `src/apple/toolframe_apple.cpp` is iOS only now.
`popuptool1` builds on the Mac (`popuptool1.app`) and no longer uses Win32 calls (it centres on the frame's client area through
`localToScreen`): Windows build of that example pending. Mac: build OK, ctest 754 (6 new in `test_toolwindows_macos.mm`).
Not verified by hand: how popups look (shadow, shape), clicking in them, dismissal by clicking elsewhere, ToolFrame dragging and
resizing (no example uses it). `ToolFrame::setMinimumSize()` takes effect at the next `show()` on the Mac.

Next: dialogs, custom cursors.

## Windows build verified; example comparison (2026-12-12)

Windows builds with the popup/ToolFrame work, so the "Windows build pending" notes above are cleared. Win32 screenshots are in
`docs/screenshots/*-win32.png`. Mac window images of `layout1`, `mvc1`, `themes1` (scale 1) match them in layout. Differences seen are
the intended macOS look: global menu bar, chevrons, capsule scroll bars without a track, and unselected list/header/tree items
drawn with no fill (the "missing" white boxes in `themes1`'s middle panel).

## Dialogs on the Mac (2026-12-12), Windows build not needed for behaviour

`src/macos/dialogs_macos.mm` backs `Dialog` (`apple/dialogs_apple.cpp` is iOS only now): `showMessageBox` is an `NSAlert`, the file
pickers are `NSOpenPanel`/`NSSavePanel` (filter patterns become content types; no filter pop-up, so Open allows every listed type
and Save appends the first one or `defaultExtension`), and a `Dialog` is an `NSPanel`. With `DialogPosition::CenterOnRootView` (the
default) and an owner, alerts and dialogs are sheets (no visible title); other positions give an app-modal window.
`RunLoop::runModal()` on Apple now puts the window up through three new hooks in `apple/mainloop.h`; Escape/Command-. and
`onModalEnding`/`onClosing` vetoes behave as on Windows. Quit is refused (beep) while a sheet or modal dialog is up.
New `examples/dialogs1.cpp` (portable code, only built on the Mac so far). Mac: build OK, ctest 760 (6 new in
`test_dialogs_macos.mm`). Changes outside Apple folders are CMake's non-Windows branches and the new files.
Not verified by hand: the file panels on screen (only their configuration is tested), how sheets look.

Possible Windows bug seen while reading (not touched): `Dialog::show()` only calls `initialize()`, which creates a window without
`WS_VISIBLE` and never calls `ShowWindow`, so a non-modal dialog may never appear there.

Not done: the async dialog APIs of plan 4.8 (needed for iOS).

Next: custom cursors.

## Custom cursors on the Mac (2026-12-12), Windows build pending (themes1 only)

`src/macos/cursor_macos.mm` backs `Cursor` (`apple/cursor_stub.cpp` is iOS only now): `handle()` is an `NSCursor`; PNG/SVG files and
`BLImage`s load as on Windows (same size limits, `Resources/Cursors/` fallback), one point per pixel, SVG rasterized at 2x for Retina.
macOS has no public wait, app-starting or help cursor (arrow); diagonal resize shapes need macOS 15. `themes1` writes its demo cursor
PNG to the temp directory on Apple (a Finder-launched app runs in `/`). Mac: build OK, ctest 764. Not verified by hand: how the
cursors look and change on hover.

## Text input on the Mac (2026-12-12), Windows build pending

(`themes1` Windows build verified by the user.) `NUIRootView` is an `NSTextInputClient`: for a focused `TextField`/`TextControl`, typing
goes through `interpretKeyEvents:`, so dead keys, the accent and emoji pickers and input methods work; composed text is inserted
underlined (`src/macos/textinput_macos.mm`) and is one undo step (on a `HistoryTextModel`). Other views still get plain `keKeyPress`.
Shared change in `controls.cpp`: surrogate pairs are moved over, deleted and overwritten as one character (not full grapheme
clusters). `controls1` is portable now and builds on the Mac. Mac: build OK, ctest 770.
Not verified by hand: any real input method or picker (tests call the protocol directly), candidate window placement.

Next: Command vs Control and Option/Command caret movement (plan 4.5), then drag and drop.

## Command vs Control, Option/Command caret movement (2026-12-12), Windows build pending

Text input was hand-tested (`controls1`, user) and committed (`f0e4c7a`). Decided with the user, instead of the plan's `kmPrimary`:
`kmCtrl` means "the shortcut key" (Ctrl on Windows, Command on Apple) and the Mac's Control key has its own bit, `kmMacControl`
(never set on Windows). Apps, saved hotkeys and demos need no change. Where shared code tests for "no modifiers", it includes it.
`TextController` asks a new hook, `detail::textEditKey()` (`controls_platform.h`), for word/line/paragraph/document movement and
deletion: Option and Command keys on Apple, nothing on Windows (so Ctrl+arrows there behave as before).
Mac: build OK, ctest 774. Not verified by hand. Not done: Control-A/E/K and the other Control editing keys of Mac text fields;
`Action` hotkeys are still not matched by the Mac run loop.

Next: drag and drop.

## Drag and drop on the Mac (2026-12-12), Windows build OK, `dragdrop1` works on Windows

The Command/Option work was committed (`6f45216`) and built OK on Windows.

* `src/drop_routing.{h,cpp}` (new, shared): which View takes a drop and what it is told, moved out of `dragndrop.cpp`.
  `COMDropTarget` and the Mac view both use it.
* `detail::startNativeDrag()` now takes a completion callback: Windows calls it before returning, the Mac when the
  `NSDraggingSession` ends. Public API unchanged, except `DropSource::lifetime()`, so a destroyed source is not called.
* `src/macos/dragndrop_macos.mm`: incoming files, images (PNG/TIFF) and text; outgoing text, and virtual files as
  `NSFilePromiseProvider`s. When file URLs are offered, the accompanying text/icon are ignored (as on Windows).
* `utf8ToWide`/`wideToUtf8` had no Apple definition; added in `stringutils.cpp`.
* `dragdrop1` builds on the Mac (`.app`).

Mac: build OK, all tests pass. Not verified by hand (a real drag needs a real mouse). Not done: accepting other apps'
file promises (Photos, Mail), iOS drag and drop.

## Action hotkeys on the Mac (2026-12-12), Windows build OK

Drag and drop was committed and builds on Windows.

The matching loop moved from the Windows pump into `RunLoop::dispatchHotkey()`; the Mac calls it from `NUIRootView`
(`performKeyEquivalent:` and `keyDown:`), so an Action wins over the focused control and the menu bar, as on Windows,
and nothing matches while something modal is up. `kmCtrl` hotkeys are Command. Hotkeys need a RootView in the key
window. `command1` builds on the Mac (`.app`). Mac: build OK, all tests pass. Not verified by hand.
Not done: the Control-A/E/K editing keys of Mac text fields.

## Control-A, E and K (2026-12-12), Windows build OK

Text fields on the Mac: Control-A/E go to the paragraph's start/end (Shift extends), Control-K deletes to its end, or the
line break when already there. In `detail::textEditKey()` (Apple) and `TextController::handleEditKey()`; Windows returns
`None` as before. No kill buffer, so no Control-Y; Control-B/F/N/P/D/H are not mapped. Mac: build OK, all tests pass.

## Light/Dark switching (2026-12-12), Windows build and tests OK

* Mac: `systemIsDarkMode()` (`src/macos/appearance_macos.mm`) reads `NSApp.effectiveAppearance`; `NUIRootView`'s
  `viewDidChangeEffectiveAppearance` reloads the theme file, calls `refreshThemes()` and fires `onThemeChanged`.
* Shared (changes Windows too): controls no longer copy system colours when built. Unset colour = looked up when painted
  (`Button`, `Label`, `GroupBox`, `ToolbarButton`, `StatusPane`, text). Root and `Splitter` backgrounds follow while
  still equal to the system colour. `TextController::textColor()` (and the forwarders) return `Color` by value.
* Not covered: colours application code copied itself (e.g. `setBackgroundColor(colorFor(...))` on a child view); react
  to `onThemeChanged`. The accent colour is still fixed blue.

Mac: build OK; `newui_tests` run directly passes in Light and Dark (two `MacDialog` tests had been failing that way
because of a quit request left by earlier tests' windows; fixed in the test helper). Not verified by eye.

Hand-tested on the Mac by the user (2026-12-12): Light/Dark in `controls1` and `dragdrop1` work. `command1`'s Edit >
Copy/Paste were disabled because its note views never called `setAcceptsFocus(true)`; fixed in the example (not Mac-specific).

## Horizontal and trackpad scrolling (2026-12-12), Windows build pending

* New `View::onScroll(sender, pt, amount, precise)`: both axes; pixels when precise, else wheel units. A view with only
  `onMouseWheel` still gets the vertical part as wheel units (40 trackpad points = one notch).
* `ScrollView` handles it (whole pixels, remainder kept); a vertical wheel notch still goes through `onMouseWheel`.
* Sources: the Mac view (both axes, momentum comes as ordinary events), Windows `WM_MOUSEHWHEEL` (new).
* Not done: rubber-banding; `TextField` and other non-`ScrollView` controls don't scroll sideways.

Mac: build OK, `newui_tests` 790 pass, 5 skipped. Not tried with a real trackpad.


## manyrows on the Mac (2026-12-13), Windows build pending

Horizontal scrolling is committed (`6a3a9ad`). `manyrows` and `manyrows_lite` now build on the Mac as `.app` bundles under
`out/macos/demos/manyrows/Debug/`.

* `src/bundle_frames.cpp` (`Bundle::loadFrame()` and friends) is now in the Apple library; it needed no changes.
* New `newui::currentKeyModifiers()` (`utils.h`; Win32, Mac, iOS stub returns 0), for Shift-Return in the cell editor.
  `demos/sketch/canvasview.cpp` still calls `GetKeyState` and can use it.
* `newui_add_resources()` copies into `Contents/Resources` for `.app` targets.
* The demo passes `frameHandle()` straight to `Dialog` (no `toHWND`). One saver test used a `C:\` path.

Mac: full build OK, `manyrows_tests` 128 pass, `newui_tests` 790 pass, 5 skipped, both apps' `--check` runs. Not verified by
eye or by hand. Known cosmetic gap: the Keyboard Shortcuts help text says "Ctrl" and "Alt"; Exit shows Alt+F4.

## GUI automation on the Mac, step 1: the server (2026-12-13), Windows build and tests OK

`manyrows` is committed (`d92cf4f`); the user built and ran it on Windows with no problems.

* `src/automation.cpp` is now the protocol only. Transport, "which window is in front" and native popup menus are behind
  `src/automation_platform.h`: `src/win32/automation_win32.cpp` (named pipe, moved code) and `src/macos/automation_macos.mm`.
* Mac endpoint: a Unix domain socket, `$TMPDIR/<name>.sock` (or `<name>` itself when it starts with `/`), mode 0600 and
  same-user only. A killed app leaves the file; the next start on that name removes it.
* Shared change (Windows too): a request the loop never runs no longer blocks `stop()`.
* `manyrows --automation <name>` (CMake option `MANYROWS_GUI_AUTOMATION`, ON; since 2026-12-18 only in non-release configurations).
* `screenshot` needs no Screen Recording permission (the app writes its own frame; `.png` works). This is how to look at
  a Mac build: run it with `--automation` and ask for a screenshot.

Mac: build OK, `newui_tests` 804 pass, `manyrows_tests` 128 pass; `manyrows` queried and screenshotted over the socket.

Not done: step 2, a macOS backend for `tools/guitest` (`CGEvent`, needs Accessibility permission). The server reports device
pixels, `CGEvent` wants points, so it must also report the window's scale. Step 3: `popupMenu` (answers "not supported"),
`menuBar` (the in-window bar is hidden on the Mac, so its buttons have no height) and native dialogs.

## GUI automation on the Mac, step 2: the driver (2026-12-13), Windows build pending

Step 1 and the clipboard test fix are committed; the user's Windows build and unit tests pass.

* `tools/guitest`: `MacApp` (`_mac_app.py`, `_mac.py`, ctypes only) replaces the OS parts of `App`; `_platform.py` picks
  it. Tests see device pixels as on Windows. `ctrl` in `key()` is Command, `maccontrol` is Control.
* The Windows path in `app.py` only got refactored (event constants, `_write_line`/`_read_available`/`_release_left`).
  It has NOT been run: on Windows run `python -m unittest discover -s tools/guitest/tests` and one `check` or GUI test.
* Server (Windows too): replies with rectangles carry `scale` (`detail::inputScale()`, 1 on Windows).
* Events arrive through the window server, so `wait_idle()` sleeps 50 ms before asking for `idle`.

Mac: build OK, `newui_tests` 804 pass, 5 skipped; driver tests pass; `check`, `find`, `screenshot` work on `manyrows`.
**Real input has never been sent**: the terminal had no Accessibility permission. Unverified: clicks, typing, chords,
double click, drag, wheel direction, the hit test and bring-to-front, the user-is-busy guard, and Retina (scale 2; this
display is 1x).

Next: live check of the input, then step 3 (menus, `menuBar`, native dialogs).

## GUI automation on the Mac, step 2 live check and step 3 (2026-12-18), driver only, nothing committed

* Live check of step 2 done through Terminal.app (SSH sessions have no Accessibility identity; run
  `osascript -e 'tell application "Terminal" to do script "python3 script.py > log 2>&1; exit"'` and read the log):
  click, double click, typing (screen changed), chords, wheel, drag all ran against `manyrows.app`. Wheel direction, Retina
  (scale 2), and the user-busy guard are still unverified.
* Step 3 as a driver-only change (no server change): the Mac menus are the global menu bar, so `_mac_app.py` reads them through
  Accessibility (`_mac.py` got `application/children/text/flag/frame/perform` helpers). `open_menu`, `_popup_entries` (menu bar
  menu, submenu, or an `AXMenu` child of the app), `close_menu` (+0.3 s fade-out), `wait_for_dialog` (`AXSheet`, +1 s),
  `press_dialog_button`; `_require_ours_at` retries 0.6 s. Live-tested on `manyrows`: View > Show Headers toggles, File >
  Open... sheet appears and closes with Esc or Cancel, manyrows > Services submenu lists.
* Context menu (2026-12-18, live-tested): `manyrows` got a right-click menu in the grid (Cut / Copy / Paste / Clear Cells).
  The framework needed a new `TableView::onCellContextMenu(row, column, point)` delegate: `TableView`'s own mouse-down
  handler returns `Handled`, which stops the delegate chain, so an app could not see a right click. It fires for the
  right button on a cell (selecting the cell first unless it is already inside the selection) and the right button
  no longer starts a drag selection. `SpreadsheetController::setContextMenu()` shows a `ContextMenu` from it. Driver:
  `MacApp.open_context_menu` / `choose_context_item`. Windows (user, 2026-12-18): builds, `manyrows` works and shows the context menu. This changes right-click in every
  `TableView` there too; `sketch` and the examples were not mentioned, so a right-click there is unchecked. `bring_to_front` falls back to System Events when
  Accessibility's `AXFrontmost` is refused (AnyDesk in front).
* Server `popupMenu` on the Mac still answers "not supported", and `menuBar` has no Mac meaning (the in-window bar is hidden):
  the driver does not need either. Save panel (live-tested): File > Save As..., Go to Folder, name, Save wrote a 1M-row CSV that reloads as 1,000,001 lines;
  `dialog_go_to_folder`, `set_dialog_text`, `dialog_text_fields`. Untried: `key_raw` with a Command chord (Go to Folder uses one and works).


## Security notes for GUI automation on the Mac (2026-12-18)

Read these before changing the automation server or the driver, or before turning either on outside a dev machine.

**1. The Accessibility permission is a large grant.**
*Why it exists:* `CGEvent` input and the Accessibility (AX) tree are how the driver clicks, types and reads menus. macOS
only lets a process do that if it is listed under System Settings > Privacy & Security > Accessibility.
*Why it matters:* the permission belongs to the whole program (Terminal, an IDE), not to the test. Anything run from it can
then drive any app on the desktop: read its windows and menus, type into password fields, press "Delete" buttons.
*How to work with it:* grant it only to the one terminal/IDE you run tests from, on a machine you control. Do not grant it
to a shared or CI account, and revoke it (remove the entry) when you stop doing GUI tests. The driver checks
`AXIsProcessTrusted` and stops with an error if it is missing; `check`, screenshots and questions need no permission.

**2. An SSH session cannot be trusted for input, and should not be.**
*Why:* a process started over SSH is a child of `sshd`, with no GUI identity, so macOS ignores the terminal's grant
(`AXIsProcessTrusted()` is `False`).
*How to work with it:* do not add `/usr/libexec/sshd-keygen-wrapper` to Accessibility: that lets every remote login drive
the desktop. Instead start the driver inside the logged-in GUI session, which already has the grant, and read its log:
`osascript -e 'tell application "Terminal" to do script "python3 script.py > log 2>&1; exit"'`. This needs someone
logged in at the console with the screen unlocked, and the real mouse and keyboard move while it runs. Anyone who can run
`osascript` over SSH can use this too, so it is only as private as your SSH access: keep SSH keys-only and limited.

**3. The automation server is a back door into the app, so it is compiled out of release builds.**
*Why it exists:* the driver asks the app questions (view positions, text, reflected properties, a screenshot) that the
screen alone cannot answer. That is also a way to read everything the app shows.
*How it is switched:* two guards. (a) Build time: each app has a CMake option (`MANYROWS_GUI_AUTOMATION`,
`SKETCH_GUI_AUTOMATION`, default ON) that, in a Debug build, links the `newui_automation` library and defines the same
name as a preprocessor symbol; `main.cpp` wraps the start/stop calls in `#ifdef` on it. The
link and the define are per configuration (`$<NOT:$<CONFIG:Release,MinSizeRel,RelWithDebInfo>>`), so a Release,
MinSizeRel or RelWithDebInfo build has no server, whatever the option says (the app still recognizes `--automation`, but
prints "ignored: this build has no automation server" and starts nothing), and this also holds
for Xcode and Visual Studio, which choose the configuration at build time. The framework itself has no define: a build
has the server only if an app links `newui_automation`. (b) Run time: even a Debug build serves nothing until it is
started with `--automation <name>`.
*How to work with it:* a new app that adds automation must copy the per-configuration guard, not only the option. Do not
pass `--automation` in a launcher, login item or script that is not a test. To check a release build, run
`strings` on it for `popupMenu` or `findView` (protocol words): it should find nothing. (`--automation` itself is still in
the binary, for the "ignored" message, and the `Automation` class's reflection metadata is in the core library.) Turn the option OFF to drop the server from Debug builds too.

**4. The Unix socket is same-user only; keep it that way.**
`$TMPDIR/<name>.sock` is `chmod 0600`, `$TMPDIR` is per-user, and each connection is checked with `getpeereid` against
the app's own uid, so another account cannot connect. The file is removed on exit; a killed app leaves it and the next start
on that name removes it, but only if nothing is answering on it (so a live server is never hijacked). If you pass an
absolute path as the name, put it in a private folder: a world-writable place like `/tmp` lets others pre-create or
watch the path. `sun_path` is only 104 bytes, so long names fail rather than get truncated.
`screenshot` writes to a path the caller names, as the app's user: only same-user callers can reach it, but do not widen
the socket's access without limiting that.

**5. Screen Recording is deliberately not needed.** The app renders its own frame to a file, so the driver never needs
Screen Recording permission and cannot see other apps' windows through it. Do not "fix" a screenshot problem by adding
that permission to the terminal.

**6. Not done yet that affects security.** Every Mac build is now signed with the hardened runtime and the JIT entitlement (see "Hardened
runtime" at the end), but with an ad hoc identity: nothing is notarized for distribution; the automation build is for development only. The driver kills the app it started
when it ends normally, but not if it is killed outright, so a stray automation-enabled `manyrows` may be left listening
(same-user only): `pkill manyrows` and delete leftover `ng_*.sock` files in `$TMPDIR`.

## FileWatcher on the Mac (2026-12-18), Windows build pending

`FileWatcher` (include/newui/filewatcher.h) was entirely Win32. Now split: `src/filewatcher.cpp` is portable (delivery to the
loop, watch/watchFile bookkeeping), `src/filewatcher_internal.h` has the shared pieces (`State`, `Watch`, `Pending`),
`src/win32/filewatcher_win32.cpp` is the old worker moved verbatim (plus `Watch::Native`), and
`src/macos/filewatcher_macos.cpp` is new: one FSEvents stream per watch on a private serial queue, debounce by a timer on that
queue. `Watch` and `State` are now public (declared) in the header, as implementation details the per-platform files name.
FSEvents flags are cumulative and include events from just before the stream started, so a startup scan of the tree
(`Worker::scan`) decides added / modified / removed, with `lstat` at event time. The cost is one directory scan per watch.
Also new: `src/apple/stringutils_apple.cpp` (`toLowerCase` via CoreFoundation; it was Windows-only). Not built on iOS (no
FSEvents) or Linux (inotify later). `test_filewatcher.cpp` now builds on the Mac (it used `GetCurrentProcessId`).
Mac: 23 FileWatcher tests pass, repeated 6 times; whole suite 882 pass. **Windows: please build and run
`newui_tests` (the code moved but should be identical).**

## Upstream merge brought onto the Mac (2026-12-13), Windows build pending

Fast-forwarded `macport` to `6f1a02d` (the user merged `main`'s ownership / control-size / input-manager work, via
`linuxport`). Fixes needed here:

* `fontmanager_apple.cpp`: local `uiFontSize()` renamed (clashed with `FontManager::uiFontSize`).
* `Frame::windowRect()` (Mac, iOS stub) and `RootView::penMessage()` (returns false) had Win32 definitions only, and the
  generated reflection refers to both: `reflectgen` registers methods even when marked `ignore=true`.
* Mac tests moved to `UIInputManager::registerAction()`, raw-pointer `MenuItem` ownership, `resolvedItemHeight()`.
* Shared (affects Windows): `TextFoldingController::gutterColumns()` had lost the mark column's width (added in
  `333fc7f`); restored. A `test_controls.cpp` test asked for "Segoe UI"; it now uses the UI font's name.

Mac: all targets build, `newui_tests` 859 pass, 5 skipped (3 runs), `manyrows_tests` 131 pass. iOS not built.
To check on a Retina display: UI text comes from `getSystemFont(Message)` (13 on Apple) and is not multiplied by the
backing scale, while the rest of the UI is in device pixels.

## sketch on the Mac (2026-12-19), Windows build pending

`demos/sketch` builds as `sketch.app` (and `sketch_tests`) under `out/macos/demos/sketch/Debug/`.

* `demos/sketch/CMakeLists.txt`: `windowscodecs ole32` only on Windows; `-framework ImageIO` on Apple; `MACOSX_BUNDLE`. The top-level
  `CMakeLists.txt` adds `demos/sketch` to the Apple block.
* `imagedata.cpp`: new `decodeWithImageIO()` (Apple), the counterpart of the WIC decoder: PNG/JPEG/BMP/GIF/TIFF/HEIC, EXIF turn applied by the
  thumbnail request, into premultiplied BGRA. Not exercised by a test here: the photo tests skip without their sample files.
* `GetKeyState` in `CanvasView::handleMouseWheel` became `currentKeyModifiers()` (`kmCtrl` = Command on the Mac, `kmShift`).
  The mouse wheel's delta scale (120 per notch) on the Mac is unchecked: zoom and pan by wheel need a hand test.
* `toHWND(frame.frameHandle())` is now just `frameHandle()` (`sketchcontroller.cpp`); `newui/win32/nativehandles.h` is no longer included.
* `StylePanel::showEffectMenu()` used `GetCursorPos`; the menu now opens under the "new effect" button (both platforms).
* `SpecialFolders::temp()` and `createTempFile()` on Apple (`src/apple/specialfolders_apple.cpp`; `$TMPDIR`, `mkstemp`).
* Framework fix (shared, affects Windows): `ViewStyle::resolvedFont()` falls back to the system UI font (keeping size and style) when the
  named face does not resolve. `sketch.newui` names "Segoe UI" in a dozen labels, and without this the first paint threw
  "LabelStyle::paint: font not resolved". `FontManager::getFont()` still returns null for an unknown name (tests rely on it).

Mac: `sketch_tests` 253 pass, 4 skipped (sample files absent); `--check`, `--check-tools`, `--check-newdoc` all OK (395 `ok`, no failures);
`newui_tests` 882 pass; `manyrows_tests` 131 pass. A framework screenshot of the window looks right (toolbars, rulers, canvas, panels).
Real input was NOT sent (no drawing, no menus, no GUI tests run). Visible gaps: the Zoom, Spread and Apply drop-downs show no text
(not compared with Windows). **Windows: build all targets and run `newui_tests`, `sketch_tests`, and `sketch`.**

## IOSurface present (2026-12-19), Windows build pending (Mac-only code, but `CMakeLists.txt` changed)

`src/macos/presentsurface_macos.mm`: `PresentSurface` now draws straight into IOSurface memory and `present()` sets the surface as
`layer.contents`; no copy per frame. (The old `detail::setLayerImage()` / `createCGImage()` stay for popup windows and cursors.)

* Three BGRA IOSurfaces (sRGB tagged) take turns. The drawing target is never the surface just shown, and prefers one that is not
  `IOSurfaceIsInUse()`, the longest idle first. The back surface is locked read-write while `image()` (a `BLImage` over its memory, made with
  `create_from_data`) is drawn into; `present()` resets `image_`, unlocks, shows it, then picks and locks the next one.
* `RepaintMode::Dirty` stays valid: each surface keeps a `stale` box (union of the dirty rectangles shown since it was last drawn into) and only
  that box is copied from the newest frame when the surface becomes the target again (`catchUp()`).
* `layer.opaque` is set per present: YES for `BL_FORMAT_XRGB32` (its X byte is not alpha), NO for `PRGB32`.
* `-framework IOSurface` added to `newui`'s Apple link line. iOS still uses `src/common/presentsurface_memory.cpp`.
* New `unittests/test_presentsurface_macos.mm` (7 tests): zeroed resize, release, layer gets an IOSurface with the frame, opaque flag, no window,
  24 scattered small repaints each compared with a model of the whole frame (checked to fail with `catchUp()` disabled), resize clears.

Mac: `newui_tests` 889 pass (882 + 7), `sketch` and `manyrows` build. **Not seen on screen**: the framework screenshot reads `image()`, not what the
compositor shows, and Screen Recording is deliberately not granted (see the security notes). Hand-test a drag, a window resize and a fast
repaint (animation1) for tearing, a flash on resize, or a wrong color. Untried: a surface still `IsInUse` when every candidate is busy (it draws
into the longest idle one anyway), a Retina display (scale 2), and a very large window (3 surfaces of width x height x 4 bytes).

## Hardened runtime and the JIT entitlement (2026-12-19), Windows unaffected

Top-level `CMakeLists.txt` (macOS only, not iOS): `ENABLE_HARDENED_RUNTIME=YES` and `CODE_SIGN_ENTITLEMENTS=cmake/macos.entitlements`
for every target, through `CMAKE_XCODE_ATTRIBUTE_*`. The entitlements file holds `com.apple.security.cs.allow-jit`, which Blend2D's asmjit needs
(`MAP_JIT`). Debug builds also get `get-task-allow` from Xcode. The identity is still Xcode's default, ad hoc; to sign for distribution pass
`-DCMAKE_XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY="Developer ID Application: ..."` and `-DCMAKE_XCODE_ATTRIBUTE_DEVELOPMENT_TEAM=...` (this Mac has
no signing identities, so that path is untried, and so are notarization and Release builds).

Finding: with the hardened runtime and NO entitlement the app does not crash. It paints (a framework screenshot works), because Blend2D falls
back to its fixed pipelines when the JIT memory cannot be mapped; it is only slower. So a missing entitlement is invisible except as speed.
Not measured: how much slower, and whether the entitlement really switches the JIT back on (no timing was taken).

Mac: all targets build (`ALL_BUILD`); `newui_tests` 889, `manyrows_tests` 131, `sketch_tests` 253 pass signed with `flags=0x10002(adhoc,runtime)`;
`codesign -d --entitlements` on `sketch.app` shows `allow-jit` and `get-task-allow`; `sketch` still starts and answers a screenshot.

## Metal present backend (2026-12-19), Windows build pending

`PresentBackend::Metal`, the macOS counterpart of `Dxgi`: `include/newui/metalpresentsurface.h` (`MetalPresentSurface`), `src/macos/metalpresentsurface_macos.mm`.
Ask for it with `NEWUI_PRESENT=metal`, `setDefaultPresentBackend()` or `RootView::setPresentBackend()`; the default is unchanged (the plain layer surface).

* Blend2D still renders on the CPU. The IOSurface pool is now a base class, `src/macos/iosurfacepresentsurface.h/_macos.mm` (three surfaces, the
  dirty-rectangle catch-up), shared by `LayerPresentSurface` (layer contents, `presentsurface_macos.mm`) and the Metal surface, which differ only in
  `show(IOSurfaceRef)`. Each IOSurface is also a `MTLTexture` (`newTextureWithDescriptor:iosurface:plane:`, no copy); `present()` has the GPU blit
  the newest frame into the `CAMetalLayer`'s next drawable and presents it. A surface is not drawn into again until the command buffer that reads
  it has completed (`waitUntilUnused`).
* The `CAMetalLayer` (BGRA8, sRGB, `framebufferOnly = NO`) is a sublayer of the view's layer, autoresizing with it, `drawableSize` = the buffer size;
  it stays across `resize()` and goes when the surface is destroyed or the view changes.
* GPU plumbing for apps that draw on the GPU: `setGpuPass(fn)` is called once per frame with a `GpuFrame` (device, command buffer, the drawable's
  texture with the UI already in it) before the commit, so an app's own Metal rendering goes on top; `presentAgain()` shows the newest frame again
  (runs the pass, no CPU repaint); `device()`, `commandQueue()`, `metalLayer()`. Reach the surface with the new `RootView::presentSurface()` and
  `dynamic_cast`.
* Falls back by itself to the layer-contents path (backend() then says `Memory`, `fallbackReason()` says why): no Metal device, a GPU without unified
  memory (Intel Macs with a discrete GPU are not supported yet: that would be a Managed texture needing synchronisation), a view with no layer,
  or a texture that cannot be made.
* `PresentBackend::Metal` and "metal" in `parsePresentBackend()` are in shared code; Windows treats anything that is not Dxgi as Gdi.
* Linked: `-framework Metal`. New tests `unittests/test_metalpresentsurface_macos.mm` (9): the drawable is read back from the GPU inside the pass
  and compared with a model of the frame, for a full frame, 24 scattered small repaints, a pass that clears (draws on top), `presentAgain()`, resize,
  teardown and the fallback.

Mac: all targets build; `newui_tests` 898, `manyrows_tests` 131, `sketch_tests` 253 pass; `sketch` starts and paints under `NEWUI_PRESENT=metal` with no
fallback. **Not seen on screen** and not timed: no comparison of the Metal and layer paths for latency or CPU use, nothing on a Retina display, and
`presentsWithTransaction` is off so live resizing may show stretched frames. **Windows: build all targets and run `newui_tests` (enum value added).**
