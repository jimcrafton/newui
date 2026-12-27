# Linux port: handoff

Plan: [linux-wayland-port-plan.md](linux-wayland-port-plan.md). This file records what has been done, what was verified,
and what's open. Claude doesn't commit; changes stay in the working tree.

## Environment

* WSL 2, Ubuntu 24.04. GCC 13.3, Clang 18.1.3, CMake 3.28.3, Ninja, pkg-config, Python 3.
* Checkout: `/mnt/d/code/newui-linuxport` (the Windows drive), branch `linuxport`.

## Status

### Frame::setBounds moves and sizes a shown window, on every platform (2026-12-19): not yet committed

* Was: once the window existed, `Frame::setBounds` only updated newui's record and the root view (frame.h even said
  frames are never moved after creation). The user called it a bug.
* Now (`src/frame.cpp`): on a shown frame it calls `detail::setNativeFrameBounds` (`src/frame_platform.h`), reading the
  rect as at creation, the outer window rect in screen coordinates: Windows `SetWindowPos` (no activation, no z-order
  change); the Mac `setFrame:display:` through `screenRectFrom` (`coordinates.h`); Wayland
  `WaylandWindow::requestSize()`, the size only (no placing windows there), applied as a configure would (geometry,
  `sizeChange`, decorations, a frame) while the window floats, ignored while maximized, fullscreen or tiled, kept for
  the first configure before it. The stub does nothing.
* A size that comes from the window (`sizeChange()`, from WM_SIZE, windowDidResize:, a configure) goes through
  setBounds without going back to the window (`sizeFromWindow_`). PopupFrame and ToolFrame place their own windows
  after setBounds (moveTo, show): `placesOwnWindow()` (virtual, overridden inline in their headers) keeps setBounds a
  record for them, as before.
* Unchanged: after a native resize, Windows and the Mac still record the client size in getBounds() (as frame.h says),
  Wayland the outer geometry.
* Tests: Windows `FrameWindowRect.SetBoundsOnAShownFrameMovesAndSizesItsWindow` (`test_framewindowrect.cpp`: the
  HWND's outer rect follows, the root view gets the new client area, a resize from outside isn't undone). Wayland: the
  last step of `newui_surfaceview_test` sizes the shown frame to 700 x 450 (the geometry sent, the root view's client
  width). On WSLg's Weston a throwaway copy of vulkanview1 sized its window ten times this way: the SurfaceView and the
  swapchain followed, no validation or protocol errors. wincheck clean on `frame.cpp`, `frame_win32.cpp`,
  `popupframe_win32.cpp`, `toolframe_win32.cpp`, `test_framewindowrect.cpp`. The Mac file couldn't be compiled here.

### G1 step 2: Vulkan in a SurfaceView, vulkanview1 (2026-12-19): not yet committed

* Vendored (Linux only): Vulkan-Headers `vulkan-sdk-1.4.370.0` (`3rdparty/vulkan-headers`: the C headers and
  `vk_video`, not the C++ bindings) and volk of the same tag (`3rdparty/volk`), each with a README (source, sha256,
  what was taken). CMake target `newui_vulkan` (static, `volk.c`; `VK_USE_PLATFORM_WAYLAND_KHR`; links only
  libwayland-client and libdl): nothing links to libvulkan, volk loads it at run time. The newui library itself doesn't
  use Vulkan yet (G2 will).
* `examples/vulkanview1.cpp`: the Linux `swapchain2`. A label newui draws above a SurfaceView; a VkSurfaceKHR on the
  view's wl_surface, a device whose queue presents to it (a GPU before a CPU device), a swapchain of `pixelSize()`
  (B8G8R8A8_UNORM, transfer-dst images; MAILBOX, else IMMEDIATE, else FIFO). Each frame Blend2D draws swapchain2's
  picture (a ball circling a dark green gradient, a red border on the edges) into a host-visible buffer, copied into
  the acquired image. Frames every 16 ms from the run loop, and one in `onSurfaceResized` (the new size lands in the
  window's commit); swapchain made again on resize and on out-of-date; everything let go in `onSurfaceDestroyed`. No
  Vulkan loader or device: the label says why and the window runs on. The label shows the device, size, present mode
  and frame rate.
* Checked on WSLg (llvmpipe, CPU Vulkan): about 60 frames/s at 694x426 in mailbox mode. A throwaway copy resized the
  view ten times (by growing the label above it), hid and showed it, and quit, under VK_LAYER_KHRONOS_validation: no
  validation errors (none at teardown either), no Wayland protocol errors.
* Found on the way: `Frame::setBounds` didn't move or size a shown window on any platform; fixed in the same step
  (below).
* Step 3 (Fedora, by hand): live resize by dragging the window edge on GNOME with the GTX 970: the ball stays on its
  circle and the red border on the view's edges, no gaps, no stretched frames; then scroll clipping.

### G1 step 1: SurfaceView, a view with a Wayland subsurface of its own (2026-12-19): committed (d2b3321)

* G1 in three steps: (1) this view; (2) volk + Vulkan-Headers and an example animating Vulkan content in it (the Linux
  `swapchain2`); (3) live-resize smoothness and scroll clipping checked on Fedora.
* `include/newui/linux/surfaceview.h` (Linux only; `cmake/ReflectGen.cmake` now leaves `include/newui/linux` out of
  reflection on every platform). `SurfaceView` is a SubView with `nativeDisplay()`/`nativeSurface()` (wl_display*,
  wl_surface*), `pixelSize()`, and `onSurfaceCreated`/`onSurfaceResized`/`onSurfaceDestroyed` (main thread). Windows
  and the Mac have no counterpart yet: `swapchain2` there is plain Win32, and the plan's end state draws GPU content
  inside newui.
* `src/linux/wayland/surfaceview_wayland.cpp`: the wl_surface is made in the first frame of the window that shows the
  view, with an empty input region (input goes to the window) and a viewport. Before each window commit
  (`WaylandWindow::commit()`), each view's subsurface is placed: position (logical, `WaylandWindow::clientToSurface()`),
  destination size, and a source crop when a parent clips it. A change switches it to synchronized for that commit (the
  renderer's present inside `onSurfaceResized` lands in the same frame) and back to desynchronized after. Hidden (the
  view or a parent): the subsurface role goes, the wl_surface stays. The window's surface going, the view leaving the
  window or being destroyed: `onSurfaceDestroyed`, then the surface goes. No viewporter: integer buffer scale, no clip.
  The headless build has a stand-in (`src/linux/surfaceview_windowless.cpp`).
* Known limit: the crop is in pixels of `pixelSize()`; a renderer still presenting the old size while clipped could
  get a protocol error (out of buffer). Rendering in `onSurfaceResized` avoids it; step 3 revisits.
* Tests: `newui_surfaceview_test` (`surfaceview_wayland_test.cpp`): made with the window's frame as a subsurface of
  its surface taking no input, moved, resized, clipped by a parent (crop and destination), hidden, shown, destroyed;
  synchronized then desynchronized each time. The fake compositor (`fake_compositor_wayland.h`) now also offers
  `wl_subcompositor` and `wp_viewporter` and logs their requests. A throwaway program filled a SurfaceView from wl_shm
  on WSLg's Weston through the same steps without a protocol error.
* Windows and Mac: only `cmake/ReflectGen.cmake` changed for them; please build.

### A mouse's back and forward buttons, on every platform (2026-12-19): committed (42a1cbb)

* Shared: `mbmBackButton` (8) and `mbmForwardButton` (16) in `mouse_constants.h`, and a new event,
  `View::onNavigateButton` (sender, point, button, keys), fired on the press. Like the wheel it goes to the RootView's own
  handler first, then the view under the pointer and up through its parents until one returns Handled
  (`RootView::navigateButton()`). The side buttons are never `onMouseDown`/`onMouseUp`: the controls take a press of any
  button as a click (Button, list rows), so they would otherwise be clicked by them.
* Windows (`rootview_win32.cpp`): `WM_XBUTTONDOWN` and `WM_XBUTTONDBLCLK` (XBUTTON1 back, XBUTTON2 forward);
  `WM_XBUTTONUP` is taken and does nothing (so no `WM_APPCOMMAND`); all return TRUE.
* Mac (`rootview_macos.mm`): `otherMouseDown` with buttonNumber 3 (back) or 4 (forward), and their `otherMouseUp` is
  ignored. Before, these came through as the middle button.
* Linux (`window_wayland.cpp`): BTN_SIDE/BTN_BACK (back) and BTN_EXTRA/BTN_FORWARD (forward), over the client area,
  when the window isn't disabled by a modal dialog. Before, they were dropped (a TODO).
* Tests: `RootViewMouseEvents.SideButtonsBubbleToOnNavigateButtonAndAreNotPresses` (`test_controls.cpp`, every
  platform); `newui_gestures_test` also presses BTN_SIDE and BTN_EXTRA against the fake compositor. `newui_tests` 967
  GCC, Clang and pre-generated, 861 headless; wincheck clean on `rootview_win32.cpp`, `rootview.cpp`,
  `test_controls.cpp`, `test_rootview.cpp`. The Mac file couldn't be compiled here.
* Nothing in newui uses the event yet (no control has a back/forward of its own); it is for applications.

### Touchpad pinch as Ctrl+wheel (2026-12-19): committed (4e6d970)

* Linux only. The connection binds `zwp_pointer_gestures_v1` (pointer-gestures-unstable-v1, vendored from
  wayland-protocols 1.45, generated code committed) and gets a pinch gesture for the pointer. Each pinch update goes to
  the window under the pointer as the wheel, ln(change) / ln(1.15) notches (fingers apart is up), with Ctrl held for
  the turn (`WaylandConnection::keyMask()` adds `gestureKeys_`, so `currentKeyModifiers()` says Ctrl): what Windows
  does with a precision touchpad's pinch, and what newui programs zoom on. 1.15 a notch is sketch's zoom step, so sketch
  zooms with the fingers, about the pointer. Swipes and holds are ignored (decided with the user: no gesture API).
* Without the global (WSLg, older compositors) nothing changes. GNOME and KDE send two-finger pinches to the window
  (three and four fingers are the desktop's).
* Test: `newui_gestures_test` (`gestures_wayland_test.cpp`), a real window against the fake compositor, now shared with
  the pen test in `unittests/fake_compositor_wayland.h` (it offers a pen, or a pointer with gestures). Passes in all
  three windowed builds; `newui_tablet_test` still passes; `newui_tests` 966, 860 headless.
* Fedora: in sketch, pinch on the touchpad over the canvas (the Mac Pro needs a Magic Trackpad or other touchpad).

### Left and Right go the way they point in right-to-left text (2026-12-19): committed (2f868e7)

* Follow-up, committed (9b94c3f): `Button.PaintWithAnUnresolvedFontDoesNotThrowAndSkipsDrawingText` failed on Windows.
  Its font ("Trebuchet MS Bold" with bold ticked) resolves since `Font::blFont()` falls back to the nearest style
  (a4b2910); it was skipped on Linux (no Trebuchet MS), so this went unseen. It now uses a family that doesn't exist and
  runs everywhere; the fallback has its own test, `Font.ABoldFaceNameWithBoldTickedFallsBackToThatFace` (skips without
  Trebuchet MS).
* Shared code (`controls.cpp`, every platform). In a row with right-to-left text in it, Left and Right move the caret to
  the caret stop nearest on screen in that direction (`visualCaretStop()`), using the layout's own caret positions
  (`hitTestPosition`, the leading edge: a caret before a right-to-left letter is at its right edge, on all three
  platforms). Two stops drawn at one place (where runs meet) are told apart by which is logically nearer. Past the row's
  end on screen the caret goes on to the logically next or previous line, by the way the row reads. Shift extends the
  selection the same way.
* A row with no right-to-left text steps in text order as before (cheap check of the row's characters), so nothing
  changes for left-to-right text. Arrow keys now bring the layout up to date first (`ensureLayoutUpToDate()`, a no-op
  when nothing changed).
* Known limit: the caret is drawn only at a stop's leading edge, so where a left-to-right run meets a right-to-left one
  there is a place no stop is drawn at (between "c" and the first Hebrew letter drawn, in "abc" + Hebrew + "def"), and the
  caret steps over it. Fixing that needs a caret with an affinity (which edge it is drawn at).
* Tests (`test_controls.cpp`, all platforms): `TextField.LeftAndRightMoveTheWayTheyPointInRightToLeftText`,
  `TextControl.LeftAtTheEndOfARightToLeftLineGoesOnToTheNextLine`. `newui_tests` 965 GCC, Clang and pre-generated, 859
  headless; wincheck clean on `controls.cpp` and `test_controls.cpp`.
* Windows and Mac: please build and run `newui_tests` (the tests use Hebrew, which Segoe UI and the Mac's fonts have).

### The newui file dialog: icons, sizes and dates (2026-12-19): committed (ec2e41d)

* The file list's rows (`src/common/filedialog.cpp`, Linux only) draw an icon (a folder filled in the accent colour,
  a page outlined), the name, and on the right a file's size and every row's date. The columns give way to the name
  when the list is too narrow. A custom `ListController` (`FileRowController`, with its own item pool, as
  `GroupedListController` has) makes the rows; the list model still holds the names (a folder's with '/'), which GUI
  automation reads, so the GUI tests are unchanged.
* Sizes as GNOME Files shows them (decimal: "999 bytes", "1.5 kB", "234 MB"); dates in local time as "14:05" today,
  "Mar 4" this year, "Mar 4, 2025" before (English month names). `FileDialogEntry` gained `size` and `modified`
  (seconds since 1970, from `last_write_time`). Helpers `fileDialogSizeText()` and `fileDialogDateText()`.
* The window starts at 760 x 460 (was 680) for the columns; it could already be resized.
* Tests: `test_filedialog_linux.cpp` +4 (size text, date text, the listing's size and time, the rows painting icons
  and columns). `newui_tests` 963 GCC, Clang and pre-generated, 857 headless; `dialogs1`'s GUI suite passes (2 of 2).
  Screenshot under WSLg, with and without a row selected: icons and columns line up, the selection reads.
* Fedora: `NEWUI_FILE_DIALOG=newui ./dialogs1`, then Open.
* Left: no hidden-file toggle, no typed-name completion, no column headers or sorting by size or date, no icons
  for the places.

### The clause being converted, in composed text (2026-12-19): committed (ec2e41d)

* While an input method converts (Japanese, Chinese), the clause it is working on is underlined thicker (2.5) than
  the rest of the composed text (1.25), as Windows' input methods draw it. `TextComposition::set()` (shared,
  `textcomposition.h/.cpp`) takes the clause as two defaulted arguments and splits its underline in three.
* Linux: text-input-v3's preedit `cursor_end` past `cursor_begin` is the clause (it was read and ignored); the caret
  stays at `cursor_begin`. Mac: `setMarkedText:selectedRange:`'s range, when it has a length (`rootview_macos.mm`,
  not compiled here).
* GNOME 46 never sends one: GNOME Shell passes ibus's caret as both ends (`inputMethod.js`: `const anchor = pos`).
  KDE with fcitx5 does. So on Fedora GNOME nothing changes; on KDE with fcitx5 and Mozc, a conversion shows it.
* Test: `WaylandTextInput.TheClauseBeingConvertedIsUnderlinedThicker`. `newui_tests` 959 GCC, Clang and pre-generated,
  857 headless; the real-ibus rig on headless GNOME: 18 of 18 in both preedit modes; wincheck clean on
  `textcomposition.cpp`.
* Mac: please build (`rootview_macos.mm`) and, if you have a Japanese input method there, convert a phrase.

### Grapheme clusters for the caret, on every platform (2026-12-19): committed

* Plan 4.1 item 6. Left and Right, Shift+Left/Right, Backspace, Delete and overwrite typing in text controls step over
  a whole grapheme cluster (UAX 29): an emoji sequence (a family joined with ZWJs, a skin tone, a keycap), a flag, a
  letter with combining marks, "\r\n". They stepped by code point before, so the caret could land inside an emoji or
  Backspace leave half a family behind. Backspace removes an emoji sequence or a flag whole, and of a letter
  with a separate accent only the accent (one code point at a time), on every platform.
* Shared API: `TextStorage::nextCaretStop(offset)` / `previousCaretStop(offset)` (`text.h`, `text.cpp`), from
  libunibreak's grapheme breaking over the 1024 code units either side; text below U+0300 takes a shortcut without it.
  `TextLayoutEngine::nextCluster()` / `previousCluster()`, which `controls.cpp` uses, are these on Linux and the Mac;
  on Windows a step also keeps to DirectWrite's clusters.
* Build: libunibreak is on Linux already (`newui_textlibs`). Elsewhere its grapheme part (`unibreakbase.c`,
  `unibreakdef.c`, `emojidef.c`, `graphemebreak.c`) is an object library, `newui_textparts` (with HarfBuzz and SheenBidi), compiled into the newui
  library itself, so applications link nothing new; no warnings (`/W0` or `-w`), no precompiled header. This is the
  first C in the Windows and Mac builds of newui (`enable_language(C)`).
* Tests (`test_controls.cpp`, all platforms): `TextStorage.CaretStopsAreGraphemeClusterBoundaries`,
  `TextStorage.CaretStopsInPlainTextAreEveryUnit`, `TextField.AnEmojiSequenceIsMovedOverAndDeletedAsOneCharacter`.
  `newui_tests` 958 GCC, Clang and pre-generated, 857 headless; wincheck clean on `text.cpp`, `controls.cpp`,
  `test_controls.cpp` and the four C files (as C); GUI suites pass (`dialogs1`'s again timed out once straight after
  the builds, then passed 3 of 3).
* Windows and Mac: please build (the new CMake object library, Xcode included) and run `newui_tests`.
* Left: word movement (Ctrl+Left/Right) and double-click word selection use their own rules; Left and Right moved
  logically in right-to-left text (visual since, see above).

### The other examples on Linux (2026-12-19): committed (7534b15)

* 26 of the 33 examples now build and run on Linux (they were 10). Joined: `delegates1`, `fonts1`, `properties1`,
  `idletasks1`, `reflection1`, `reflection2` (console), `uiinputmanager1`, `shapes1`, `shapes2`, `imagefill1`,
  `svgimage1`, `clipboard1`, `loaddialog1`, `loadcoloreditor1`, `settings1`, `binding1`. One list in the Linux block of
  `CMakeLists.txt` (`newui_linux_examples`) gives each its target and .desktop entry; one loop copies the examples'
  files (photos, SVGs, `.newui` files) to `Resources/` beside the programs.
* Left out: Windows-only by design `directwrite1`, `custom_text_rndr` (DirectWrite), `swapchain1`, `swapchain2`,
  `presentbackend1` (DXGI), `crossthread1` (a WS_CHILD window on another thread). `overlay1` loads
  `Resources/overl1ay1.newui`, which is not in the repository, so it stops at startup on every platform.
* New public API: `Frame::requestClose()` (`frame.h`, `frame.cpp`): asks the window to close, as the title-bar X does
  (posted; `onClosing` can veto). It is `detail::requestNativeClose()`, which `Dialog::close()` already used. The Mac's
  version only handled dialog panels: it now asks any other window's delegate (`windowShouldClose:`) and closes it
  (`dialogs_macos.mm`; not compiled here). Checked on WSLg with a throwaway program: a vetoed request leaves the
  window open; the next closes it and `run()` returns.
* Example changes (shared): the `hwnd` printouts use `frameHandle()`, no `nativehandles.h`; `loaddialog1` and
  `loadcoloreditor1` close with `requestClose()` instead of posting WM_CLOSE; `fonts1`'s GDI part is `_WIN32` only;
  `imagefill1` makes its folder with `std::filesystem` and a `/`; `clipboard1` uses `ClipboardFormat` and
  `getOrRegisterFormat(L"text/plain")` (CF_UNICODETEXT on Windows) for the delayed text. `confirmdialog.newui` and
  `coloreditordialog.newui` name the UI font as `""` instead of "Segoe UI" (the same font on Windows).
* Fonts named by Windows and Mac documents now resolve on Linux instead of throwing in `LabelStyle::paint`
  (`fontmanager_linux.cpp`): "Segoe UI" (and its Bold, Semibold, Light, Semilight) is the bundled Selawik, which has
  its metrics; Consolas, Cascadia Mono/Code, Courier New, Lucida Console, Menlo, Monaco, SF Mono, Arial, Helvetica
  (Neue), Calibri, Tahoma, Verdana, SF Pro, Times New Roman, Georgia and Cambria are what fontconfig substitutes, in
  four styles, with monospace, sans-serif or serif as the last resort. They are hidden (not in `listFonts()`) and come
  after the installed fonts, so an installed font of the name wins. Test: `TextShapingLinux.WindowsFontNamesResolveToALookalike`.
* Screenshots on WSLg of every window example look right; the console ones run to the end.
* `newui_tests` 955 GCC, Clang and pre-generated, 854 headless; wincheck clean on the changed examples and
  `src/frame.cpp`; GUI suites `dialogs1`, `command1`, `mvc1` and sketch's pass. `dialogs1`'s suite timed out on one
  random test per run straight after the four builds; on a quiet machine it passed 4 of 4, as did the committed code.
* Fedora hand test: run a few (`shapes1`, `imagefill1`, `svgimage1`, `loadcoloreditor1`, `binding1`); in
  `loaddialog1` OK and Cancel close the window; `clipboard1`'s buttons against GNOME Text Editor.
* Mac: please build (`dialogs_macos.mm` changed); `Dialog::close()` goes through the changed function.

### GNOME's double-click time, caret blink and text scaling (2026-12-18): committed

* The settings portal's ReadAll now asks for `org.gnome.desktop.interface` and `org.gnome.desktop.peripherals.mouse`
  too (the keys GTK reads through it), and SettingChanged is followed for them: `double-click` (i, ms),
  `cursor-blink` (b), `cursor-blink-time` (i, a whole cycle), `text-scaling-factor` (d). `PortalAppearance`
  (`portal_linux.h`) carries them; `uicolormanager_linux.cpp` keeps them beside the colours, read the same way (first
  use waits at most 500 ms; changes on the run loop). Types checked against the GSettings schemas.
* Used by: `doubleClickMilliseconds()` (`controls_wayland.cpp`; 500 without), `caretBlinkMilliseconds()`
  (`text_linux.cpp`: half the cycle, 0 when blinking is off; 530 without), `FontManager::getSystemFont()`
  (`fontmanager_linux.cpp`: 12 px times the factor). A scaling change calls `FontManager::refreshSystemUiFont()`,
  which fires `onUiFontChanged` (every RootView re-measures), as Windows does on WM_SETTINGCHANGE. Out-of-range values
  (0 or less) mean the default. Other desktops' portals don't have these keys: the defaults.
* Not followed: GNOME's `cursor-blink-timeout` (blinking stops after 10 s idle); the caret's blink interval is taken
  when it starts blinking, so a change applies from the next focus.
* Tests: `LinuxAppearance.GnomesSettingsAndTheirDefaults`; against the fake portal `LinuxPortalBus.GnomesSettingsAreRead`,
  and the change test now also changes the text scaling (the UI font grows 1.5 times, `onUiFontChanged` fires, back
  again) and the double-click time. `newui_tests` 954 GCC and Clang, 853 headless; GUI suites and sketch's pass.
* Not checked against a real portal here: Ubuntu's xdg-desktop-portal-gtk 1.15 didn't offer Settings on a private bus
  in this setup. A Fedora hand test: Settings > Accessibility > Large Text makes the UI text bigger at once in a
  running example; Settings > Accessibility > Cursor Blinking off stops the caret; Settings > Mouse > Double-Click
  speed applies.
* Caution for later checks: `gsettings set` under `dbus-run-session` starts a dconf service that writes to the real
  `~/.config/dconf/user`, whatever `XDG_CONFIG_HOME` the script set afterwards. Reset with `dconf reset` the same way.

### manyrows demo on Linux (2026-12-18): committed

* `add_subdirectory(demos/manyrows)` in the Linux block of the top-level CMakeLists.txt. It needed no code changes:
  the Mac port had already made it portable.
* One Clang -Wswitch warning: `ManyRowsController::finishLoad()` had no case for `AwaitingSheet`; like `Running` it
  can't be reached there (it runs once the loader has finished). Grouped with them.
* Tests: `manyrows_tests` 131 (GCC and Clang); `manyrows --check` and `manyrows_lite --check` load the 1,000,000-row
  model. Driven through automation (newui's file dialog): a click selects B1 and fills the name box and formula bar,
  typing edits the cell, Ctrl+Z undoes it, Z-A sorts, Ctrl+End reaches J1000000, File > Save As writes a CSV of all
  1,000,001 lines. Screenshots of both apps under sway look right. No GUI suite of its own yet.

### Phase 3, step 6 (the sketch demo on Linux) (2026-12-18): committed

Phase 3's goal was "curvy runs on Linux"; curvy is another repository, so the sketch demo (`demos/sketch`, a vector
editor of about 27,000 lines) stands in for it.
* Built on Linux (`add_subdirectory(demos/sketch)` in the Linux block of the top-level CMakeLists.txt; WIC's
  `windowscodecs`/`ole32` only on Windows - images are Blend2D's readers off Windows, already the code's fallback).
  `winheaders.h` is empty off Windows, so its includes stay.
* sketch's own Windows calls, now portable: the wheel's Ctrl/Shift (`GetKeyState`) is `newui::currentKeyModifiers()`;
  the effects menu opens under its button (`localToScreen`) instead of at `GetCursorPos`; the dialogs take
  `frameHandle()` itself (no `win32::toHWND`); `std::vector<bool>::swap` for MSVC's `std::swap` of two `vector<bool>`
  elements; a missing `<cstdint>`.
* Its panel headers named "Segoe UI", which no other platform has: a font that doesn't resolve throws in
  `LabelStyle::paint`. They now use the UI font (`name: ""`, size 12 = the standard size; Segoe UI on Windows still),
  in `tools/gen_newui.py` and the regenerated `Resources/sketch.newui` (only those 11 lines changed).
* Library (shared): `Font::blFont()` for a style the family doesn't have (Selawik, the bundled Linux UI font, has no
  italic) now falls back to the nearest face it has - Bold Italic, Bold, plain - instead of returning null. Text
  drawing already did this; sketch takes glyph outlines straight from `blFont()`, so italic text came out empty (and
  was left out of saved files). Only changes what used to be a null font.
* Also: the appearance list named no paint for a pattern (Clang's -Wswitch).
* Tests: `sketch_tests` 253 (GCC and Clang); the GUI suite `demos/sketch/tests/gui/test_sketch_gui.py --exe
  ~/build/newui-gcc/demos/sketch/sketch` 16/16 (twice, and with the Clang build) - on Linux it sets
  `NEWUI_FILE_DIALOG=newui` and drives newui's own Save dialog for the PDF export; `sketch --check-tools` 395 ok and
  `--check-newdoc` 32 ok, no failures. Screenshot under sway looks right. `newui_tests` 952 GCC/Clang, 851 headless;
  GUI suites pass.
* Note: `newui_add_resources` copies `Resources/` after a link only, so a changed `.newui` reaches the build folder
  when the program relinks (all platforms, unchanged).
* Fedora hand test (2026-12-18, the user): sketch runs; drawing, blend modes and gradient fills work.
* A pen draws in sketch as the mouse does; sketch doesn't read `penState()` (no pressure) on any platform yet.

### Phase 3, step 5 (KDE and sway smoke test) (2026-12-18): not yet committed (one example fix)

* sway 1.9 (wlroots) and KWin 5.27, both Ubuntu 24.04's packages unpacked without installing
  (`~/build/linuxport-tools/sway/start.sh`, `~/build/linuxport-tools/kwin/start.sh`: headless, private sockets; sway with
  the pixman renderer, KWin `--virtual` in its own D-Bus session). The GUI suites with `WAYLAND_DISPLAY` pointed at
  each: mvc1 8, popuptool1 10, command1 13, dialogs1 20 (2 skipped: both compositors draw the decorations, so there is
  no newui close button), dragdrop1 5 - all pass on both. controls1, themes1, layout1, dialogs1 run without errors or
  warnings on both.
* Under sway (screenshots with grim): the main window tiles to the whole output with sway's own title bar (newui
  draws none, through xdg-decoration); a Dialog (fixed size) floats, centred, with focus.
* themes1 wrote its generated cursor into the current folder off the Mac (a desktop launch: the home folder): it uses
  the temp folder on Linux too now (`examples/themes1.cpp`, shared, Linux-only branch).
* Not covered: real input on these compositors (the suites use automation's in-app input), KWin with its Breeze
  decorations (not unpacked), KDE Plasma 6. A hand test on a KDE desktop is still worth doing.

### Phase 3, step 4 (pen: tablet-v2) (2026-12-18): committed

* Once a client binds `zwp_tablet_manager_v2` the compositor stops making pointer events from a pen for it, so
  `src/linux/wayland/tablet_wayland.cpp` does: a tool's proximity, motion, tip and stylus buttons, gathered per tool
  frame, become the pointer's enter, moves and left (tip), right (`BTN_STYLUS`) and middle (`BTN_STYLUS2`) buttons
  through `WaylandConnection::penFrame()` and the same `dispatchPointerFrame()` the mouse uses (decorations, popups,
  grabs, serials all as for the mouse). Before each, the window's `RootView::penState()` is set, as on Windows:
  in range, contact, pressure (0..1), tilt, twist (rotation), barrel, eraser (the eraser tool), position in client
  pixels, time on the steady clock. Out of range it is cleared.
* `RootView::penMessage()` on Linux stores the state and takes nothing: the mouse events already go straight to the
  view (no press-and-hold wait to avoid, which `takesPenDirectly()` is for on Windows).
* While a tool is over one of our windows the cursor goes on the tool (`cursor-shape` for tablet tools, else
  `zwp_tablet_tool_v2.set_cursor` with the proximity serial) and the mouse's own events are set aside (its place kept);
  when the tool leaves, the mouse enters again where it is. Pads (tablet buttons, rings, strips) are destroyed as they
  come: newui has no API for them.
* Tests: `newui_tablet_test` (`unittests/tablet_wayland_test.cpp`, its own program, built where libwayland-server is):
  a fake compositor in the test (wl_compositor, wl_shm, a seat without pointer, xdg_wm_base, the tablet manager; generic
  dispatchers by opcode, no generated server code) plays a pen over a real Frame: hover, a stroke from 25% to 75%
  pressure with tilt, the stylus button, out of range. Checks the mouse events, the pen state with each, its position
  against the event's, and the cursor set on the tool. Passes with GCC and Clang, 5 runs in a row.
* The headless GNOME rigs (act 10/10, dnd 8/8) still pass with Mutter's tablet manager bound. `newui_tests`: 952 GCC
  and Clang, 851 headless; GUI suites pass.
* Not done: pinch and swipe. newui has no gesture API on any platform (Windows gets a precision touchpad's pinch as
  Ctrl+wheel, the Mac nothing): a design decision before a port.

### Phase 3, step 3 (.desktop file and icon) (2026-12-18): committed

* App id: `Bundle::appIdentifier()` (shared: `bundle.h/.cpp`) reads an optional reverse-DNS `"identifier"` from
  Info.json; on Linux `detail::applicationId()` makes it the windows' app id (Frame, Dialog, ToolFrame, and the
  xdg-activation token's), else `Application::getName()` as before. `tools/bundlegen --identifier` writes it.
* `newui_add_desktop_entry(target ID NAME [ICON .svg/.png] [COMMENT] [CATEGORIES] [STARTUP_WM_CLASS])` (top-level
  `CMakeLists.txt`, does nothing off Linux): `<ID>.desktop` (Name, Icon, Categories, StartupNotify, StartupWMClass:
  the target's name unless given, which is the app id when there's no identifier) and the icon under
  `share/icons/hicolor` (scalable, or 256x256 for a PNG), installed by `cmake --install`. Targets
  `<target>-desktop-user` / `-desktop-user-remove` put them in (take them out of) `~/.local/share` with `Exec` at the
  program as built, for a build run from its folder.
* The Linux examples have entries: `org.newui.examples.<name>`, "newui <name>", `examples/example-icon.svg`. On Fedora:
  `cmake --build . --target controls1-desktop-user`, then run `./controls1`: the dock and Alt+Tab show "newui
  controls1" with the icon. Without it GNOME shows the program's name and a generic icon.
* Checked on headless GNOME Shell 46 (`~/build/linuxport-tools/appid/run.sh ~/build/newui-gcc`; an extension in the
  private session turns on unsafe mode so `Eval` can ask `Shell.WindowTracker`): no .desktop gives a window-only app;
  the generated one is matched through StartupWMClass and its Name shown; with an Info.json identifier the app id is
  the identifier and the file is matched by name. 4/4. `desktop-file-validate` passes on both generated files.
* Tests: `test_bundle_linux.cpp` +1 (the identifier, and none without the key or the file). `newui_tests`: 952 GCC and
  Clang, 851 headless; GUI suites pass.
* Left: no per-window icon (xdg-toplevel-icon: KDE has it, GNOME 46 doesn't); the Mac reads its identifier from
  Info.plist, not this key.

### Phase 3, step 2 (xdg-activation) (2026-12-17): committed (5a8ac7a, 858458c)

* `xdg-activation-v1` vendored (`3rdparty/wayland-protocols`, `generated/` regenerated with wayland-scanner 1.22.0) and
  bound where offered. `WaylandWindow::activate()` runs when a Frame is created and when a Dialog is shown (modal or
  not); not for a ToolFrame, which Windows shows with `SW_SHOWNOACTIVATE`, nor popups.
* The first such window takes the launcher's token (`XDG_ACTIVATION_TOKEN`), which is then removed from the environment
  with `DESKTOP_STARTUP_ID`, so programs the app starts don't inherit it. That also ends GNOME's launch feedback for the
  app. A later window asks for a token with the latest real input (`lastInputSerial`) in the window that has the
  keyboard, and activates itself when it arrives (the request is destroyed with the window's surface). Injected input
  has no serial: nothing is asked for.
* Checked on headless GNOME Shell 46 with a rig (`~/build/linuxport-tools/act/run.sh dragdrop1 dialogs1`; real keys and
  clicks through Mutter's RemoteDesktop, a GTK 3 window that gets a token as a launcher does): the first window is
  activated with the launcher's token and gets the typed keys; without a token nothing is activated; a dialog opened by a
  real click asks for a token with that click's serial (`set_serial`, `set_surface`, `set_app_id`) and activates with it.
  10/10. GNOME 46 also focuses a new window without a token, so the difference shows where a compositor holds new
  windows back (KDE's focus stealing prevention, GNOME when the user has moved on) and in the launch feedback ending.
* `newui_tests`: 951 GCC and Clang, 850 headless; GUI suites pass on WSLg (whose compositor has no xdg-activation).

### Phase 3, step 1 (colour emoji) (2026-12-17): committed (a487342, 007fe5c)

* Decided: no FreeType. HarfBuzz's paint API reads the colour glyph (COLR v0/v1 layers, gradients, groups and
  composite modes; CBDT/sbix PNG bitmaps) and `src/linux/colorglyphs_linux.cpp` draws what it says with Blend2D: clip
  glyphs as paths, linear/radial/sweep gradients as `BLGradient`s, PNGs through Blend2D's codec (halved first when much
  larger than drawn), groups as layers composited with Blend2D's matching comp op (the four HSL modes fall back to
  source-over). Blend2D clips only to rectangles: a paint fills the innermost clip path, and any outer ones are applied
  as masks.
* Each glyph is rendered once per face, size in device pixels and text colour into an image, kept (per thread, cleared
  past 2048), and blitted at 1/scale onto whole device pixels, so emoji are sharp at 200% and under rotation still drawn.
* Fonts: `loadFontFace()` (`fontmanager_linux.cpp`) loads bitmap-only colour fonts (Ubuntu's and Fedora's Noto Color
  Emoji are CBDT, with no `glyf`) by adding an empty `glyf`/`loca` in memory, which Blend2D needs; colour fonts are no
  longer skipped as fallbacks. `emojiFont()` is fontconfig's `emoji` family when it is a colour font.
* Presentation (`wantsEmoji()`): a cluster is shown as an emoji when its first character is Emoji_Presentation (a
  built-in table, near enough), or it has U+FE0F, a keycap, skin tone, tag or regional indicator; U+FE0E asks for text.
  Such clusters come from the emoji font even where the UI font has a plain glyph (U+2764 alone stays text, U+2764
  U+FE0F is red). ZWJ sequences, flags and keycaps are one cluster and one caret stop.
* Checked with Google Fonts' COLRv1 Noto Color Emoji and Ubuntu's CBDT one through `FONTCONFIG_FILE` (WSL has no emoji
  font): `TextShapingLinux.EmojiSample` images at 100% and 200% for both, and emoji typed into dragdrop1's text field.
* Tests: `test_textshaping_linux.cpp` +4 (presentation rules; colour, and twice the pixels at 200%; a ZWJ family one
  glyph wide; the sample image). The two that need an emoji font skip without one.
* `newui_tests`: 951 pass with GCC and Clang, 850 headless (953/852 with an emoji font, either kind); GUI suites pass.
  Linux-only files and the Linux source list in `CMakeLists.txt`.
* Left: SVG-only colour fonts (none common on Linux) aren't drawn; the sweep gradient's repeat/reflect modes pad.

### Phase 2b, step 4 (newui file dialog where there is no portal) (2026-12-17): committed (1489169, 9f8d0f6). Phase 2b is done.

* `src/common/filedialog.*` (shared, internal, like the message box): Open (one or several files), Save and Select
  Folder, built from the library's controls: Up and an editable path (Enter goes there), places (Home, Desktop,
  Documents, Downloads when they exist and differ, Computer), the folder's contents (folders first with a trailing `/`,
  then files through the chosen filter, by name without regard to case, hidden ones not listed), a name field (also takes
  a path: relative, absolute or `~/`), the filters (a DropDownList) and Cancel / Open|Save|Select Folder.
* As Windows: double click or Enter opens a folder and chooses a file; a folder typed opens it; Save adds the default
  extension to a name without one and asks "x already exists. Do you want to replace it?" (Yes/No); Escape and the close
  button cancel; a name that isn't there or a missing folder gets a warning box. Several files picked for a multiple Open
  show quoted in the name field and are all chosen.
* `dialogs_wayland.cpp`: the portal first; `PortalOutcome::Unavailable` (no session bus, no portal, the request failed)
  falls back to this dialog, modal over the owner like the message box (its views exposed to GUI automation the same way).
  `NEWUI_FILE_DIALOG=newui` asks for it even with a portal (tests, or a desktop whose chooser misbehaves). Checked: with
  the session bus pointed nowhere, `dialogs1`'s Open shows it at once.
* Tests: `test_filedialog_linux.cpp` (12: patterns, listing, paths, extension, and the dialog driven through its views
  headless); `test_dialogs1_gui.py` `OwnFileDialogTests` (6: Escape, a typed path + Enter, a double click after going to a
  folder, Save's extension, the replace question both ways, a folder).
* `newui_tests`: 950 pass with GCC and Clang, 849 headless; GUI suites mvc1, popuptool1, command1, dialogs1 (20),
  dragdrop1 pass on WSLg. No shared file outside `src/common`'s Linux-only pair and `dialogs_wayland.cpp` changed.
* Left: no icons (the library has no bundled icon images yet); no hidden-file toggle; no sizes or dates; no typed-name
  completion; the window is a fixed 680 x 460 (device pixels). (Icons, sizes and dates: done 2026-12-19, see above.)

### Phase 2b, step 3 (drag and drop) (2026-12-17): committed (c02999d, 2e77bfa)

* `src/linux/wayland/dragndrop_wayland.*`. The data device stays `clipboard_wayland.cpp`'s (one per seat); it passes a
  drag's enter/motion/leave/drop on, and now records each offer's `source_actions` and chosen `action`. It exposes the
  device, an offer's types and actions, reading an offer and writing a pipe (`clipboard_wayland.h`).
* Incoming: the offer's types become the shared `DropOffer` (`drop_routing.h`): `text/uri-list` is files (a file
  manager's names-as-text are ignored, as on Windows/Mac), `image/png`/`jpeg`/`bmp` an image, the UTF-8 text types text.
  Text is read when the drag comes in (hover handlers get it); files and images at the drop. `wl_data_offer.accept` and
  `set_actions(copy)` only where a View would take it; `finish` after a delivered drop, else the offer is just destroyed
  (the source sees cancelled). A modal dialog's owner takes no drops.
* Outgoing: `startNativeDrag()` (the stub in `rootview_wayland.cpp` is gone) makes a `wl_data_source` with the text types,
  or `text/uri-list` for files, copy only (as Windows and the Mac), and `start_drag` with the latest press's serial and
  an icon (the text's first line or the file names, in the UI font on a rounded panel, at the window's integer scale).
  Virtual files are written to `$TMPDIR/newui-drag-XXXXXX/` when the drag starts (no file promises on Wayland), removed
  at exit. `done` gets `dnd_finished` (with the target's action) or `cancelled` (None). RootView's capture is cleared at
  the start: the compositor has the pointer and the release never comes back.
* Our drags carry `application/x-newui-drag-<pid>`; over our own windows they are read in the app (a pipe read would wait
  for our own source).
* Injected input has no serial, so a drag it starts runs in the app (`dragInApp*`): injected moves hover, the release
  drops, Escape cancels, and the pointer then re-enters the window under it (`pointerAfterDrag()`).
* `dragdrop1` now builds on Linux, with `--automation` and view names; `examples/tests/gui/test_dragdrop1_gui.py` (5).
  `test_dragndrop_linux.cpp` (7): file names, actions, which types count as what.
* Checked with real compositor drags in a headless GNOME Shell 46 (`~/build/linuxport-tools/dnd/run.sh EXE`: Mutter's
  RemoteDesktop pointer, a GTK 3 program as the other side): newui to newui, newui text and a virtual file to GTK (the
  file is real and right), GTK text and a GTK file to newui, refusals over a box without a target, over the desktop, and
  GTK's drag over a box that takes nothing: 8/8. (The rig's reference point is the bottom-right corner: the top-left is
  GNOME's hot corner and opens the overview.)
* `newui_tests`: 938 pass with GCC and Clang, 849 headless; GUI suites mvc1, popuptool1, command1, dialogs1, dragdrop1 pass
  on WSLg. `dragdrop1.cpp` syntax-checked against the MSVC headers.
* For your hand test on GNOME: drag text to and from GNOME Text Editor, files from Files onto the drop target, the
  virtual file into a Files folder, an image from a browser; look at the drag icon (also at 200%).
* Left: the icon at a fractional scale uses the nearest integer one; a drag to a sandboxed (Flatpak) app gets a path it
  may not be able to read (the document portal isn't used); `ask` and `move` aren't offered.

### Phase 2b, step 2 (input methods) (2026-12-17): committed (cc3f227)

* `textinput_wayland.*`: `text-input-unstable-v3` (vendored with the other protocols). The compositor runs the input
  method; newui tells it the focused `TextField`/`TextControl`, the text around the caret (at most 4000 bytes; never a
  password's) and the caret's rectangle for the candidate window, and applies what comes back. `update()` compares that
  state with what was last sent each time the run loop is about to wait, so no control has to report changes.
* Composed text is in the control itself, underlined, one undo step: the Mac's `TextComposition`, moved from
  `src/macos/textinput*` to the shared `src/textcomposition.*` (unchanged but for two accessors, `view()` and `text()`).
  Committed text is typed as key presses, so a control's own rules hold.
* A click, a key the input method doesn't take (not a modifier) or focus moving to another control ends a composition
  where it stands, and the input method is told to start over. GNOME may then commit the same text itself; that one
  commit is recognized by the request serial and dropped. The window losing the keyboard drops what is composed, as the
  protocol asks: an input method that keeps it has committed it just before.
* Without the protocol (WSLg) nothing changes: keys type through xkbcommon's compose.
* Tests: `test_textinput_linux.cpp` (7). Checked end to end with real key events in a headless GNOME Shell 46
  (`--headless --virtual-monitor`, keys through Mutter's RemoteDesktop D-Bus interface) and a small ibus engine, in both
  of ibus's preedit modes: 18 checks each, all pass. Not checked: a real engine (Japanese, Chinese, Korean) by hand, where
  the candidate window opens, fcitx, KDE.
* That rig also does what plan Phase 3 wants for end-to-end tests with real input. GNOME 46 itself crashes if an input
  method asks to delete more text than there is before the caret (an assertion in Mutter); not ours.
* `newui_tests`: 931 pass with GCC and with Clang, 849 headless. GUI suites on WSLg: command1, popuptool1 and dialogs1
  pass; mvc1 failed one test once (which one wasn't recorded) and then passed 114 runs in a row, 48 of them four at a time.
* Left: a range highlighted inside the composed text (the clause being converted) isn't shown (done 2026-12-19, see
  above); views that aren't text
  controls get no input method; line breaks in committed text are ignored.

### Phase 2b, step 1 (text engine) (2026-12-17)

* `text_linux.cpp` no longer uses Blend2D's shaping. New `textshaping_linux.*` wraps three libraries, vendored in
  `3rdparty/` (each with a README saying what was taken from which release) and built as `newui_textlibs`, on Linux only:
  HarfBuzz 15.2.0 (shaping), SheenBidi 3.1.0 (bidi, scripts), libunibreak 8.0.1 (line breaks, grapheme clusters).
  HarfBuzz reads the tables of the face Blend2D loaded, so both always have the same font.
* A line is shaped once, in stretches of one font, direction and script; rows take its columns in logical order and put
  them in visual order. So a range can have several rects in a row, and a caret before a right-to-left character stands
  at its right edge. A line's base direction is its first strong character's; every line still starts at the left.
* Characters a font lacks come from the font fontconfig would use (`fallbackFont()` in `fontmanager_linux.cpp`), a whole
  grapheme cluster at a time. (Colour fonts were skipped here; Phase 3 step 1 draws them.)
* Rows break where UAX 14 allows (CJK without spaces, after hyphens), a word wider than the row between clusters.
  Clicks and carets keep to whole clusters.
* Text pieces of one colour are drawn as one, so a ligature or joined letters across them aren't cut or drawn twice.
* Tests: `test_textshaping_linux.cpp` (11, plus a sample image with `NEWUI_GALLERY_DIR` set).
  `newui_tests`: 924 pass with GCC and with Clang, 845 headless; the four GUI suites pass on WSLg. Run the test binaries
  one at a time: side by side, `BackupFixture` tests fail.
* Speed (Debug build, 20,000 lines, 1.3 MB): first layout about 0.7 s (0.43 s with Blend2D's shaping), an edit 8-9 ms, as
  before.
* Left: arrow keys and Backspace in `controls.cpp` still step by code point (shared code, plan 4.1 item 6; done
  2026-12-19, see above), and Left and Right moved logically in right-to-left text (visual since 2026-12-19); right-to-left lines aren't right-aligned; a word broken inside keeps its
  unbroken shapes; labels and buttons draw with Blend2D directly (`Font`), without fallback or bidi, as on the other
  platforms. CJK was tested only for line breaking: this machine has no CJK font.

### Phase 2a, step 11 (dark mode and accent from the portal) (2026-12-17)

* The desktop's light/dark choice and accent colour come from `org.freedesktop.portal.Settings`
  (`org.freedesktop.appearance`: `color-scheme`, `accent-color`): `readPortalAppearance()` and
  `watchPortalAppearance()` in `portal_linux.*`, used by `uicolormanager_linux.cpp` (`appearance_linux.h`).
* First read: when the first colour is asked for (an application builds its window before `run()`), on a connection of
  its own, from any thread, waiting at most 500 ms. `startPlatform()` then follows changes on the run loop (the portals'
  shared bus connection: `SettingChanged`, plus a second `ReadAll`, so a portal that was too slow is still heard).
* A change, in Windows' order: `ThemeData::reloadForCurrentMode()` (mode only), `notifyThemeChanged()`, then
  `Application::onThemeChanged` (mode) or `onColorizationColorChanged` (accent). `setDarkModeOverride()` still wins.
* The accent is `HighlightBackground` as it is, with black or white text by its luminosity, as on Windows. None chosen
  (out of range), or a desktop without one (GNOME before 47): the Fluent blue, as before.
* Title bars and borders are drawn again on every `UIColorManager::onThemeChanged` (also an application's own: before,
  they kept the old colours until the next resize or focus change).
* `themes1` is built on Linux now (and has File > Exit there).
* Tests: `test_appearance_linux.cpp` (4) and 3 in `test_portal_linux.cpp` against a fake Settings portal. The test
  binary sets `DBUS_SESSION_BUS_ADDRESS` to nothing usable, so results don't depend on the desktop's theme.
* Checked live with the real portal (1.18 + GTK backend; private bus, own `XDG_CONFIG_HOME`, `XDG_CURRENT_DESKTOP=GNOME`):
  dialogs1 starts dark on WSLg and follows `gsettings ... color-scheme` both ways; in nested GNOME 46 the portal
  itself took about 17 s to start, and the window went dark, title bar included, when it answered
  (`docs/screenshots/wayland-dialogs1-dark-gnome.png`). WSLg's normal session has no Settings portal: light.
  Not checked against a real desktop: the accent (needs GNOME 47 or KDE).
* Left: the desktop's double-click time, text scaling factor and caret blink time (TODO(linuxport) in
  `controls_wayland.cpp`, `fontmanager_linux.cpp`, `text_linux.cpp`).

### Phase 2a, step 10 (hotkeys) (2026-12-17)

* Hotkeys have been dispatched since Phase 1 (`WaylandWindow::keyDown`), but with the stub `uiinputmanager`, where every
  window stands alone. New `src/linux/wayland/uiinputmanager_wayland.cpp`: a popup or tool window belongs to its
  owner, so an Action scoped to a window also runs for keys in the windows it owns, as on Windows.
* Also there: `hidePointer()`/`showPointer()` (no cursor over the app's windows; the one wanted meanwhile comes back
  after) and `pointerScreenPosition()` (while the pointer is over one of ours). `setPointerScreenPosition()` is false:
  Wayland has no way to move the pointer (pointer-warp-v1 is too new).
* Top-row digits that need Shift (French, Czech) are the digit's virtual key, as on Windows, so Ctrl+1 works there; the
  key used to be `vkAmpersand` on French and undefined on Czech. What is typed doesn't change.
* Tests: `test_hotkeys.cpp` now runs on Linux too (its window tests need a compositor and skip without; the pointer
  tests stay Windows-only), `test_uiinputmanager_linux.cpp` (3), one more in `test_xkbkeyboard_linux.cpp`, two in
  `test_command1_gui.py` (Ctrl+C/Ctrl+V; no hotkeys in a menu).
* Not checked: hiding the pointer by eye (no example uses it on Linux).

Steps 10 and 11 together: `newui_tests` 913 pass (GCC, Clang), 838 headless; the pre-generated build is clean; the four
GUI suites pass on WSLg. For Windows and the Mac the only shared library file changed is a comment
(`src/uiinputmanager_platform.h`); Windows also builds `test_hotkeys.cpp` and `themes1.cpp` (syntax-checked from WSL), the
Mac `themes1.cpp`.

### Phase 2a, step 9 (primary selection) (2026-12-16): committed (63437e6, b00a4c2)

* New in `ClipboardManager` (shared header): `hasPrimarySelection()`, `setPrimaryText()`, `getPrimaryText()`, the X11/
  Wayland primary selection (text selected anywhere, pasted with a middle click; separate from the clipboard).
  Windows, macOS and the in-process clipboard (headless Linux, iOS): false / nothing / false.
* `TextController` (shared): where there is one, a focused control's selection becomes the primary selection on each
  change (not a secure-entry field's), and a middle click puts it in at the click point, replacing nothing
  (`pastePrimaryAt()`, public; not in a read-only field). `paste()` and it share `insertPasted()`. Elsewhere a middle
  click does what it did before.
* Wayland: `zwp_primary_selection_device_manager_v1` (vendored `primary-selection-unstable-v1.xml` + generated code),
  same ownership model as the clipboard (our marker type; reads from what was kept while ours). While ours, a new
  selection only changes the kept text (the source made once serves whatever is current), so a drag doesn't make a
  source per mouse move. GNOME, KDE and wlroots have the protocol; WSLg doesn't, and there the primary selection works
  inside the app only.
* Tests: 4 more in `test_clipboard_linux.cpp` (separate from the clipboard; a focused field's selection sets it, a
  secure field's doesn't; a middle click inserts at the point, not in a read-only field). 888 pass (GCC, Clang), 821
  headless; the four GUI suites pass on WSLg.
* Checked live in nested GNOME 46 with a GTK 3 program: text selected in a newui field (Shift+Left) is what GTK reads
  as PRIMARY; text GTK selects is read by the app and a middle click (automation) inserts it in the field.
* Needs the Windows and Mac builds: `clipboardmgr.h`, `controls.h/.cpp` and the two backends changed.

### Phase 2a, step 8 (clipboard) (2026-12-16): committed (9e190d4)

* `ClipboardManager` on Wayland is `src/linux/wayland/clipboard_wayland.cpp` (it replaces the in-process one there;
  headless Linux and iOS keep `clipboardmgr_inprocess.cpp`). Same contract as Windows and the Mac: a new set replaces
  everything (delayed renderers too), "text/plain" is null-terminated UTF-16 at the API.
* Copy: what the app sets is kept, and offered through a `wl_data_source` + `wl_data_device.set_selection` with the
  latest input serial. Data is produced when another program asks (`send`), so delayed renderers run only then. Paste:
  while the selection is ours (our offers carry a private `application/x-newui-selection-<pid>` marker; ours from our
  set until the compositor announces one without it), reads come from what was kept: no round trip, and copy/paste
  inside the app works even when the compositor refuses the selection (injected test input has no serial). Otherwise
  `wl_data_offer.receive` into a pipe, read with a 2 s timeout.
* Wire types: text as `text/plain;charset=utf-8`, `UTF8_STRING`, `text/plain`, `STRING`, `TEXT` (UTF-8); a file list as
  `text/uri-list` and `x-special/gnome-copied-files` (carries cut/copy, so `DropEffect::Move` survives to GNOME Files);
  an image as `image/png` plus `image/bmp` made on request (Windows programs through WSLg take that one); other mime
  types as themselves. Reading an image takes PNG, else any `image/*` Blend2D decodes.
* `wl_data_device_manager` is bound (v3) and the device made at connect, so the selection is followed from the start.
  Drag-and-drop offers were only freed then; Phase 2b step 3 handles them.
* `NEWUI_CLIPBOARD=private` keeps the clipboard inside the app; `unittests/test_clipboard_linux.cpp` sets it for the whole
  binary, so running the tests leaves your clipboard alone (checked: a marker on the Windows clipboard survived a full
  run). 9 tests: the contract (text, custom types, mime sets, file lists with effect, images, delayed renderers) and
  the wire formats (file URIs, uri-lists, GNOME's list, the offered types). `newui_tests`: 884 pass (GCC, Clang), 821
  headless; the four GUI suites pass on WSLg.
* Checked live on WSLg with a scratch app and real keystrokes (Windows' clipboard is bridged to the Wayland selection):
  Windows text (with é and 中) pastes with Ctrl+V; Ctrl+C reaches Windows; a delayed renderer's text reaches Windows,
  made only when Windows asked; an image reaches Windows as a bitmap; text set by Windows later is read from its offer.
  With a GTK 3 program: it reads our text, custom type, image (8x4) and file list (uris, and GNOME's `cut` list); text
  it copies pastes into the app. Not checkable on WSLg: files to Windows (the bridge takes no file lists).
* Not in this step: the primary selection (middle-click paste, plan 7.15). It needs the text controls to set it from
  their selection and paste on a middle click (shared code); next step.
* For your hand test on GNOME: copy/paste text between a newui text field (e.g. popuptool1's) and gedit/GNOME Text
  Editor both ways.

### Phase 2a, step 7 (portal file chooser) (2026-12-16): committed (1be1e3a)

* `showOpenFile`, `showOpenFileMulti`, `showSaveFile` and `showBrowseForFolder` on Wayland ask the desktop's own
  chooser through `org.freedesktop.portal.FileChooser` (`src/linux/portal_linux.h/.cpp`, all Linux builds): OpenFile
  (`multiple`; `directory` for a folder, no filters then) or SaveFile (`current_name` = defaultFileName plus
  defaultExtension when it has none), with `modal`, `filters` (`"*.txt;*.md"` → one glob each), `current_folder`
  (initialDirectory, a zero-terminated byte string) and the title (a default per kind when empty). The answer's
  `uris` become paths (file: URIs, percent-decoded); a saved name without an extension gets defaultExtension, as the
  Windows dialog does. Cancel, no portal, or no session bus: false. TODO(linuxport): a newui-drawn dialog where there
  is no portal (Phase 2b).
* D-Bus: sd-bus (libsystemd, linked dynamically, plan 5.2), optional at configure time (`pkg_check_modules(SDBUS ...)`;
  `NEWUI_HAS_SDBUS` on portal_linux.cpp; without it the pickers report cancelled). One session-bus connection, opened
  on first use and kept, joins the run loop through a new general hook: `PollWatch` / `addPollWatch()`
  (`displaysource.h`), polled with the wake fd and the display. A request subscribes to `Response` on the predicted
  request path first (our unique name + a `newuiN` token), then calls the method asynchronously (60 s allows for the
  portal service starting), re-subscribing if the reply names another path (old portals).
* Waiting: `RunLoop::runModal(nullptr, owner, done)` when the loop runs (else a plain sd-bus wait). The owner refuses
  input meanwhile: `dialogs_wayland.cpp` disables its toplevel around the request, since `runModal()` only disables
  for a modal window of ours (a menu's loop passes none and its popups belong to the owner: disabling there broke the
  menus, caught by test_command1_gui). A quit while waiting closes the portal's dialog (`Request.Close`).
* Parent: the owner's toplevel exported with xdg-foreign (`zxdg_exporter_v2`, vendored `xdg-foreign-unstable-v2.xml`;
  `WaylandWindow::exportedHandle()`, made once per mapping), sent as `"wayland:<handle>"`. GNOME 46 offers it (seen on
  the bus: `wayland:M2a$A...`); WSLg doesn't, so the parent is empty there.
* Checked with the real portal on WSLg (xdg-desktop-portal 1.18 + the GTK backend), dialogs1 driving the GTK chooser
  with Windows keystrokes: Open of a typed path → "Open: /tmp/.../pickme.txt"; Save of "saved" → ".../saved.txt";
  Escape → cancelled for Open, Save and folder; the main window ignores clicks while the chooser is up. Not checked:
  choosing a folder (GTK's folder mode takes Enter on a typed path as "open it"; we didn't find its Select key). The
  keystrokes only arrive when Windows lets the script bring the GTK window to the front, so runs can time out; that is
  the harness, not the app (dbus-monitor shows the requests and answers).
* `unittests/test_portal_linux.cpp` (10, when sd-bus is found): URIs, filters, default extensions, request paths, and
  whole requests against a fake FileChooser this test serves on a private `dbus-daemon` (options sent, paths back,
  cancel, a failing call, requests in a row). Skipped without dbus-daemon. `newui_tests`: 875 pass (GCC, Clang), 821
  headless; the four GUI suites pass on WSLg.
* For your hand test on GNOME: dialogs1's Open, Save and Choose folder should show GNOME's chooser in front of the
  window and modal to it (Ubuntu's GNOME uses xdg-desktop-portal-gnome).

### Phase 2a, step 6 (message boxes) (2026-12-16): committed (cefb96d)

* `Dialog::showMessageBox()` on Wayland is a box newui draws: `src/common/messagebox.h/.cpp` (shared C++, built on
  Linux only for now, like menupopup) fills a `Dialog` with an icon, the text and a strip of buttons, and returns the
  client size it needs; `dialogs_wayland.cpp` adds the decorations (`WaylandWindow::decorationExtent(scale)`, at the
  owner's scale) and runs it with `showModal(owner)`. `DialogPosition` is not used (GNOME centres it on the owner).
* Look: Fluent. Content on `ControlBackground` (white / #2D2D2D), buttons right-aligned on a `WindowBackground` strip
  with a `ControlBorder` line above it. Icons drawn, not themed: Information and Question an accent circle with a white
  "i" or "?", Warning a yellow triangle with a dark "!", Error a red circle with a white X (lighter colours with dark
  marks in a dark theme). Text in the UI font (`FontManager::uiFont()`, what labels and buttons use), wrapped at 400 px
  between words, at line breaks, and between characters inside a word wider than a line (whole UTF-8 sequences); one
  `Label` per line. Buttons are the standard button height (`Button::desiredSize()`, the font's `controlHeight()`:
  23 px at 100%), at least 88 px wide. Screenshot: `docs/screenshots/wayland-dialogs1-messagebox-gnome.png`.
* Behaviour as Windows' MessageBox: buttons in its order; the first is the default (Enter) and has the focus; Escape
  and the close button give Cancel where there is one, OK on an OK-only box, and do nothing on Yes/No and
  Abort/Retry/Ignore (the box vetoes `onClosing` until a button is pressed). No mnemonics (Windows takes Y/N keys).
* Automation: the box's views are the library's, so `automation_wayland.cpp` installs a hook
  (`detail::setMessageBoxShownHook`) that exposes each box's root as it comes up. Names: `messageBoxRoot`,
  `messageBoxIcon`, `messageBoxLine0..`, `messageBoxOk`/`Cancel`/`Yes`/`No`/`Retry`/`Abort`/`Ignore`.
* Bug met on the way: a view that lays out its children in `updateLayout()` must not touch them while it is being taken
  apart (each `removeChild()` lays the parent out again); `MessageBoxView` checks its child count first.
* Tests: `unittests/test_messagebox_linux.cpp` (16: choices, dismiss results, wrapping, the views, default/cancel
  controls, standard button height, sizes, the Yes/No close veto, the hook); `test_dialogs1_gui.py` gains
  `MessageBoxTests` (5; 14 in all). Pass on WSLg and nested GNOME 46; `newui_tests` 865 pass (GCC and Clang);
  headless and pre-generated builds clean. Only Linux files changed (and `unittests/CMakeLists.txt`'s Linux block).
* Seen in passing (shared, not changed): a `Button`'s height is always its font's, so dialogs1's
  `setDesiredSize(0, 28)` on its buttons only sets their width.

### Phase 2a, step 5 (dialogs and modality) (2026-12-16): committed (89b2c5f)

* `Dialog` on Wayland (`src/linux/wayland/dialogs_wayland.cpp`, replacing dialogs_stub in the Wayland list): a toplevel
  of its own (`WaylandWindow::setDialog()`), fixed in size (min = max size, no resize band) with only a close button,
  and marked as a dialog with `xdg_wm_dialog_v1.get_xdg_dialog` where the compositor offers it. `showModal(owner)`
  makes it with `xdg_toplevel.set_parent` on the owner's toplevel and leaves it unmapped; `RunLoop::runModal()` puts
  it up. `show()` (or `showModal()` without an owner) maps it at once, unowned. Closing takes down only the window:
  `onDestroyed`, then `RootView::releaseWindow()`; the views stay readable until the Dialog is freed, and closing a
  dialog never ends the app (`WaylandWindow::destroy()` skips `Frame::destroy()` and `quitsWith` for it).
* Modality: `runModal()` (runloop_linux.cpp) calls the display source's new `beginModal()`/`endModal()`
  (`displaysource.h`, no-ops by default, so headless Linux keeps the bare pump). `WaylandConnection::beginModal()`
  disables the owner's toplevel (`WaylandWindow::disable()`, counted for nested dialogs: ends a press in progress and
  the hover, as `ReleaseCapture()` does), marks the dialog modal (`xdg_dialog_v1.set_modal`, sent before the first
  commit) and maps it. While disabled, a window and its popups take no presses, moves, wheel or keys, and the
  compositor's close (`xdg_toplevel.close`) is ignored; the app can still close it. `endModal()` re-enables it.
* In a modal dialog, Escape asks it to close unless a view takes it (`UIInputManager::routeDialogKeyDown`), and every
  close of a modal dialog (button, Escape, `Dialog::close()`) goes through `RunLoop::onModalEnding` first (vetoable),
  as on Windows. No hotkeys while a modal dialog runs (Windows' modal loop doesn't look for them).
* Injected keys never go to a disabled window: the modal dialog gets them (`injectedKeyWindow()`), and automation's
  `isInFront` now follows that window.
* Not used on Wayland: `DialogPosition` and the dialog's position (plan 7.11). GNOME centres a dialog on its parent
  (screenshot: `docs/screenshots/wayland-dialogs1-modal-gnome.png`); for automation a dialog has a virtual place to the
  right of its owner, as a ToolFrame does.
* `xdg-dialog-v1.xml` vendored (wayland-protocols 1.45 staging) with its generated code. Neither test compositor has
  it: WSLg's Weston and GNOME 46 lack `xdg_wm_dialog_v1` (GNOME 47 and KDE 6 have it), so `set_modal` is untested;
  the owner's disabling is ours and works everywhere.
* `dialogs1` (shared example) builds on Linux now, with `--automation` and named views (`dialogButton`, `status`,
  `dialogRoot`, `dialogOk`, `dialogCancel`, ...); its dialog's root is exposed while open. New
  `test_dialogs1_gui.py`: 9 tests (OK/Cancel/Escape/close button results, the owner ignoring clicks and its close
  button while the dialog is up, reopening). All four GUI suites pass on WSLg and in nested GNOME 46.
* Still stubs (next steps): `showMessageBox` returns Cancel, the file pickers return false.
* Checked: GCC, Clang, headless and pre-generated builds; `newui_tests` 849 pass; `examples/dialogs1.cpp` syntax-checked
  against the MSVC headers and the macOS shim, with and without `NEWUI_EXAMPLE_AUTOMATION`.

### Phase 2a, step 4 (ToolFrame) (2026-12-15): committed (43ffcf3)

* `ToolFrame` on Wayland (`src/linux/wayland/toolframe_wayland.cpp`, replacing toolframe_stub in the Wayland list): a
  toplevel of its own with `xdg_toplevel.set_parent` on its owner's window. Made hidden (`WaylandWindow::prepare()`),
  mapped by `show()` and unmapped by `hide()` (`showToplevel()`/`hideToplevel()`; shown again, it is a new toplevel to
  the compositor, with its views and state kept). Its close button hides it and fires `onClosed`
  (`WaylandWindow::onCloseRequested`); `setMinimumSize` becomes `xdg_toplevel.set_min_size`; no minimize/maximize in our
  title bar or on a title double-click (a server-drawn frame, as in WSLg, may still offer maximize). It goes when its
  owner's window does (`destroyPopups()` now takes owned toplevels too).
* What Wayland can't do: `moveTo()` only sizes it (the compositor places toplevels, plan 7.11); a click always gives it
  the keyboard, so unless `activatesOnClick()` its keys go to the owner (`keyboardTarget()` follows `owner_`), which is
  what `WS_EX_NOACTIVATE` gives on Windows.
* Screen coordinates: an owned toplevel is given a virtual place to the right of its owner (after the owner's other
  shown ones) in `screenOrigin()`, so its views have coordinates of their own for automation and `windowRect()`, and
  injected input reaches it (`windowAt()` searches owned toplevels). An injected press also moves where injected keys
  go (`injectedKeyFocus_`), as a real click moves the keyboard.
* `popuptool1` (shared example) has a "Tool Window" button that shows/hides a ToolFrame with a counter button and a text
  field, and a "Tool window: shown/hidden" status line; the main window is 320x220. `test_popuptool1_gui.py` has five
  `ToolWindowTests` (10 tests in all). Screenshot: `docs/screenshots/wayland-popuptool1-toolwindow.png`.
* Checked by a scratch program: closing the main window with the tool shown, `RunLoop::quit()` with it shown, and
  closing the tool then the main window all exit 0.
* Seen in passing (shared, not changed): two clicks on a `Button` within the double-click time count once; the test
  waits 0.6 s between toggles.

### Clean quit with windows open; GNOME 46 popup crash (2026-12-15): committed (1d6319a)

* `RunLoop::quit()` with a frame's window still open (command1's File > Exit off Windows) aborted: `~Frame` throws
  "root view not destroyed". Wayland's `stopPlatform()` now destroys the toplevels still open
  (`WaylandWindow::destroyToplevels()`), as a close would. `test_command1_gui.py` checks File > Exit returns 0.
* GNOME 46 (mutter 46.2, Ubuntu 24.04) sometimes crashes when an app that has used a popup disconnects:
  `meta_wayland_xdg_popup_unmap()` → `g_signal_handler_disconnect` on a freed parent surface, from `wl_client_destroy`.
  It is mutter issue 3501 (a Qt app, Recoll, crashes GNOME on every File > Quit), fixed in mutter 47 by MR 3783
  ("Send unmapped signal when the surface goes away"); Ubuntu 24.04 is not patched. A WAYLAND_DEBUG log of a crashing
  run shows our client destroying everything in order (popup unmapped and destroyed long before the toplevel, which
  is then unmapped and destroyed), so there is no client-side fix; unmapping before destroying was tried and did not
  help. Qt does nothing about it either. Effect on testing: a nested GNOME 46 session running the GUI suites dies now
  and then (a few runs in ten); run them again in a fresh session. WSLg (Weston) is unaffected.
* Kept from chasing it: a dismissed popup's surface goes at once (its owner hears on a later turn); the Linux loop
  flushes Wayland requests after its posted tasks and timers (`DisplaySource::flush()`), so nothing it did waits behind
  idle work such as an automation reply; the Linux test driver closes the app's popups before killing it.

### Phase 2a, step 3 (context menus) (2026-12-15): committed (0ff296b)

* `ContextMenu::show()` on Wayland (`src/linux/wayland/menus_wayland.cpp`) runs a menu newui draws itself:
  `src/common/menupopup.h/.cpp` (shared C++, built on Linux only for now). One `PopupFrame` per open level; the root
  level takes the keyboard (`WaylandWindow::setTakesKeyboard`) and hands keys to the innermost level. Rows, separators,
  check marks and radio dots, shortcut text, submenus (hover after 300 ms, click, Right), owner-drawn items
  (`onMeasure`/`onDraw`), arrows/Home/End/Enter/Space/Escape/Left, mnemonics (else first letters). Runs in
  `RunLoop::runModal()`; the chosen item is dispatched after the menu is gone, as with `TPM_RETURNCMD`. The "native
  menu" handle is the `MenuItem` a level lists.
* Submenus are placed beside their row (positioner "beside" mode, flipped on X). A press outside every popup chain now
  dismisses popups for real input too (`dismissPopupsOutside`), and is swallowed with its release, as on Windows.
  Hotkeys don't fire in a menu. A popup shown resets double-click tracking.
* Automation: `popupMenu` answers from a snapshot of the innermost level (it is served on the socket thread); injected
  events are now one posted task each, so an event that opens a menu doesn't hold up the reply; the Linux driver uses
  the shared `open_menu`/`choose_menu`/`close_menu`; `bring_to_front` waits for a configured window.
* `command1` joins the Linux examples (automation, names, a right-click context menu per note with Copy/Paste, Lock
  and an Insert submenu). `examples/tests/gui/test_command1_gui.py` (11 tests); `unittests/test_menus_linux.cpp` (7).
* Shared bug found, not fixed: `MenuBar` accepts focus (`src/menus.cpp:281`), so clicking it takes the focus from the
  document and Edit > Copy/Paste from the bar are always disabled, on every platform.

### Phase 2a, step 2 (PopupTool and CalloutTool) (2026-12-15): committed (927914b)

* A PopupTool (and CalloutTool) has no Frame: its window is a "bare" popup (`WaylandWindow(WaylandWindow* parent)`,
  `frame_` null): no margin, border, corners or shadow, and the image it is handed shown as it is (transparent where the
  Underlay is). `RootView::initialize()` (`rootview_wayland.cpp`) makes it when there is no frame and `preCreateHints()`
  asks for `kTopLevelPopupStyle`, on the owner's window (`externalParentHandle_`), and shows it at once; the view owns
  it (`releaseWindow()` → `destroyOwned()`). `src/linux/wayland/popuptool_wayland.cpp` replaces `popuptool_stub.cpp`:
  place (positioner, slid onto the screen, never shortened), present (the composed image; the view's own surface
  `present()` is ignored for a bare window), return focus (nothing: the compositor does it).
* It takes the keyboard (`keyboardTarget()`: a bare popup is its own target; a PopupFrame's popup is still its
  parent's), so Escape and lost focus work as on Windows. `popup_done` (a click outside, or the grab refused) and its
  owner window going (`orphan()`) dismiss it, as on the Mac. A PopupTool with `dismissOnFocusLost` false is still
  closed by a click outside: a grabbing popup can't stay.
* Injected keys go to the newest shown bare popup of the toplevel (`injectedKeyTarget()`), which the compositor would
  have given the keyboard.
* `popuptool1` joins the Linux examples, with `--automation` (its popups are exposed while open) and names;
  `popup-card.svg` is copied to `Resources/` beside the programs. `examples/tests/gui/test_popuptool1_gui.py`: 5 tests
  (SVG popup's controls, Close, Escape, click outside, reopening each kind). Pass on WSLg and nested GNOME 46, as do
  mvc1's 8. Looked at on WSLg: both popups transparent, the callout's tail and the card's corners showing the desktop.
* Tooltips: newui has none yet (only a Fluent style token), so nothing to port.
* GCC 842, Clang 842, pregen 842, headless 811. wincheck clean: `examples/popuptool1.cpp`.
* Shared files for the Windows and Mac builds: `examples/popuptool1.cpp`, `CMakeLists.txt` (Linux block only).
* Still owed from step 1: the hand test of the real grab on GNOME.

### Phase 2a, step 1 (DropDownList popups) and GUI automation on Linux (2026-12-15): committed (b042fff)

* `PopupFrame` on Wayland (`src/linux/wayland/popupframe_wayland.cpp`): a `WaylandWindow` with a popup role, an
  `xdg_popup` on the owner's window (`window_wayland.cpp`). Placed by an `xdg_positioner`: below (or above) the anchor,
  flipped by the compositor when there's no room (`FLIP_Y | SLIDE_X | RESIZE_Y`, reactive); `xdg_popup.reposition` (v3)
  when it moves while shown. A surface only while shown (hide destroys the role, surface and buffers; the frame and view
  stay). Border, 8-pixel rounded corners and a shadow in an 8-unit margin that is outside the input region. Grab with the
  latest press or key serial; `popup_done` → `onPopupDone` → hide + `onDismissed` (on a later turn), as the Windows mouse
  hook does. Popups of a window are destroyed (window and views; the `PopupFrame` stays for its owner to free) before
  the window, and hidden before its surface goes.
* Screen coordinates of a popup are its toplevel's: `screenOrigin()` (the configured position over the parent's),
  used by `localToScreen`/`screenToLocal` (`rootview_wayland.cpp`).
* Keyboard: the focus is a toplevel. A leave is passed on only after the current batch of events, and an enter for a
  popup of the same toplevel cancels it, so the grab moving the keyboard to the popup (and back) is no focus change and
  keys keep going to the owner's view (as with `WS_EX_NOACTIVATE`); `DropDownList` handles them there.
* `src/linux/wayland/controls_wayland.cpp` replaces `controls_stub.cpp`: `popupOwnerWindow` = the root's frame window,
  `workAreaAround` false (the positioner flips).
* Double-click synthesis: two presses on one window only (a click on a popup in between breaks the pair, as on Windows).
  Without it a quick reopen of the drop-down was a double-click and ignored.
* Shared: `include/newui/popupframe.h` gets `setAnchor(Rect)` (inline, stored in `anchor_`; only Wayland reads it),
  `src/controls.cpp` sets it to the control's screen rect before placing the popup.
* GUI automation on Linux (plan 7.16 B, done early on request): the Mac's socket server moved to the shared
  `src/common/automation_unixsocket.cpp` (Mac: `automation_macos.mm` keeps the socket path and the AppKit parts; Linux:
  `SO_PEERCRED`, `MSG_NOSIGNAL`); `src/linux/wayland/automation_wayland.cpp` (socket in `$XDG_RUNTIME_DIR`); a new
  `input` command (`src/automation.cpp`, events → `detail::injectInput`; Windows and the Mac refuse it) that
  `WaylandConnection::inject*` feeds through the real pointer-frame dispatch and `keyDown`/`keyUp` (Windows VK →
  newui vk in `automation.cpp`; key text as xkb gives it on a US layout; modifiers kept apart from xkb's). Pointer input
  goes to the newest shown toplevel or its popup under the point. A popup opened by injected input gets no grab
  (`lastInputInjected`); an injected press outside it dismisses it and is swallowed.
* Driver: `tools/guitest/newui_guitest/_linux_app.py` (`LinuxApp`, chosen in `_platform.py`): the socket transport,
  input as `input` events, no input guard or foreground, `PR_SET_PDEATHSIG` so the app dies with the driver.
* `mvc1` joins the Linux examples, with `--automation <name>` where CMake defines `NEWUI_EXAMPLE_AUTOMATION` (Linux only)
  and names on its drop-down and label. `examples/tests/gui/test_mvc1_gui.py`: 8 tests (drop-down: row click, click
  elsewhere, arrow closes, keyboard + Enter, Escape, reopen; list: row click, wheel). Pass on WSLg and nested GNOME 46.
* Screenshot: `docs/screenshots/wayland-mvc1-dropdown.png` (WSLg).
* Unit tests: `test_automation.cpp` (shared) and `test_automation_linux.cpp` now run on Linux. GCC 842, Clang 842,
  pregen 842, headless 811. wincheck clean: `src/automation.cpp`, `src/win32/automation_win32.cpp`, `src/controls.cpp`,
  `examples/mvc1.cpp`.
* Not verified: the real grab path with a real mouse (the tests can't make one): on GNOME, click the drop-down, then
  click outside it, on the arrow again, and in another app; use the arrow keys while it is open. The Mac's automation
  after the move (build, `newui_tests --gtest_filter='*Automation*'`, and a `manyrows` GUI run if handy).
* Shared files for the Windows build: `include/newui/popupframe.h`, `src/controls.cpp`, `src/automation.cpp`,
  `src/automation_platform.h`, `src/win32/automation_win32.cpp`, `examples/mvc1.cpp`, `CMakeLists.txt`,
  `tools/guitest` (Python; `_platform.py`). Mac: those plus `src/macos/automation_macos.mm`,
  `src/common/automation_unixsocket.cpp`.

### Nested GNOME testing and progress bars (2026-12-15): committed (b03af47)

* Nested GNOME 46 in WSL (the user installed `gnome-shell`): `dbus-run-session -- gnome-shell --nested --wayland
  --no-x11 --wayland-display=newui-gnome` (`--no-x11`: WSLg's `/tmp/.X11-unix` lacks the sticky bit Xwayland needs).
  `MUTTER_DEBUG_DUMMY_MODE_SPECS=WxH` sizes its monitor, `MUTTER_DEBUG_DUMMY_MONITOR_SCALES=2` (or `1.5`, with
  `gsettings set org.gnome.mutter experimental-features "['scale-monitor-framebuffer']"`, reset to `[]` afterwards)
  scales it. It starts in the overview; leave it without input with
  `gdbus call --session --dest org.gnome.Shell --object-path /org/gnome/Shell --method
  org.freedesktop.DBus.Properties.Set org.gnome.Shell OverviewActive "<false>"` on the nested session's bus
  (`DBUS_SESSION_BUS_ADDRESS` from gnome-shell's `/proc/PID/environ`). Run apps with `WAYLAND_DISPLAY=newui-gnome`;
  capture the "gnome-shell" window.
* Mutter 46 offers wl_compositor v6, xdg_wm_base v6, viewporter and fractional-scale; no cursor-shape (GNOME 47+) and
  no xdg-decoration (CSD).
* Verified there with `controls1`: 100% (CSD, rounded corners, shadow visible on GNOME's blue, all caption buttons
  from wm_capabilities); 200% (`preferred_scale(240)`, 2× buffers through the viewport, crisp decorations, content
  half-size as the device-pixel model predicts); 150% (`preferred_scale(180)` taken over `preferred_buffer_scale(2)`,
  804×1104 buffer = 536×736 × 1.5; cursor theme at 2×). Screenshots: `wayland-gnome-controls1.png`,
  `wayland-gnome-controls1-200.png` (taken before the progress bar fix). The window's logical size comes from the
  device size at scale 1: GNOME's scale arrives after create().
* Progress bars (shared, `src/fluentstyles.cpp`): track and fill radii were half the short side, so thick bars were
  giant pills and the fill a separate pill inside the track. Now `min(half the short side, kFluentProgressRadius)`,
  6 (the user picked it over 4 and 8 from side-by-side captures). Thin bars stay pills.
* `examples/controls1.cpp` (shared): the "vertical" bar was stretched across the window (wider than tall); it is
  now 24×80, centred, and the window 60 taller (780) to fit it.
* Shared files for the Windows build: `src/fluentstyles.cpp`, `examples/controls1.cpp` (wincheck clean). GCC 826,
  Clang 826, headless 811.

### Phase 1, step 5 (wm_capabilities, shadow and corners, protocol fallback): done, committed

* `xdg_toplevel.wm_capabilities` (xdg-shell v5; applied with the configure that follows it): caption buttons are a list
  (`captionButtons()`): close always, maximize and minimize only if offered; drawing, hit-testing and the title's clip
  follow it. Double-click-to-maximize needs maximize, right-click needs window_menu. Compositors that don't send it
  (WSLg, xdg_wm_base v1) get all three, as before. Checked with a throwaway build that forced maximize off: minimize
  moves next to close.
* Floating windows (not maximized, tiled, fullscreen or server-decorated) get Windows 11's 8-unit rounded corners and a
  shadow in the 8-unit resize margin: one-pixel rings from the edge out, alpha 0.20 (inactive 0.10) falling with the
  square of the distance, partitioned with even-odd fills so nothing double-blends. The title bar and hovered caption
  buttons are filled through the inner rounded shape (`innerShape()`); the client image is drawn through it as a
  pattern (Blend2D clips are rectangles only), so its bottom corners are clipped. The geometry excludes the margin,
  so tiling and snapping ignore the shadow.
* `3rdparty/wayland-protocols/generated/` (wayland-scanner 1.22 output, committed) and `regenerate.sh`: used when
  `wayland-scanner` isn't installed or with `-DNEWUI_WAYLAND_PREGENERATED=ON`; otherwise generated at build time.
* Back/forward mouse buttons: not done. newui has no X-button masks on any platform (`MouseButtonMasks` stops at
  middle), so it is a shared API addition (Windows WM_XBUTTON*, the Mac's buttons 3/4, Linux BTN_SIDE/BTN_EXTRA).
* Verified: rounded corners and the clipped client corners zoomed in on a WSLg capture with the margin kept
  (`SHOT_MARGIN=0` for the screenshot helper); screenshots retaken; GCC 826, Clang 826, pregenerated build 826, headless
  811; window_wayland.cpp warning-free.
* Not verified: the shadow over a light background (WSLg captures had dark windows behind); maximize/tile switching
  the corners off (needs a click); any compositor that sends wm_capabilities.

### Phase 1, step 4 (cursors): done, not yet built on Windows or the Mac

* Standard shapes through `wp_cursor_shape_v1` where the compositor has it (GNOME 46+, KDE, wlroots): the compositor
  draws them, themed, animated and at the output's scale. The CSS cursor names (first in every name list) map to
  shapes, the decorations' resize edges included. Protocols vendored: `cursor-shape-v1.xml`, plus `tablet-v2.xml` only
  because cursor-shape refers to `zwp_tablet_tool_v2` (wayland-protocols 1.45, as the others).
* Otherwise the theme (`libwayland-cursor`, `XCURSOR_THEME`/`XCURSOR_SIZE`) as before; a cursor with several frames
  (wait, progress) now animates: each frame's delay is a one-shot `postDelayed`, stopped on leave, enter, or any other
  cursor.
* Custom cursors (`Cursor::setImage`, `loadPath`, `setPath`): `src/linux/wayland/cursor_wayland.cpp` replaces
  `cursor_stub.cpp` in the Wayland build (headless keeps the stub). The handle is a `WaylandCursorImage` the Cursor
  owns: the image, a logical hotspot (clamped inside), and a buffer scale; the wl_buffer is made the first time it is
  shown, on the pointer's cursor surface. Loading as on the Mac: the path, else the Bundle's `Resources/Cursors/`; SVG
  rendered at 2× and shown at buffer scale 2; PNG and the rest 1:1; `maxSize` and `MaxCursorSize` as Windows/the Mac.
  Freeing a shown custom cursor switches the pointer to the arrow first. `WaylandConnection::existing()` (new) gives
  the connection without connecting, for destructors.
* `setPointerCursor` takes the whole `Cursor` (rootview `applyCursor`, the window's hover).
* `unittests/test_cursor_linux.cpp` (new, Wayland build): 5 tests mirroring the Mac's (image, hotspot, too big/empty,
  PNG and SVG files, back to the kind on an empty path).
* Verified: GCC and Clang 826 pass / 4 skip; headless 811; new code warning-free; controls1 runs.
* Not verified: anything on screen. WSLg has no cursor-shape (so the theme path is what runs there), screenshots don't
  show the pointer, and the pointer can't be moved from here. To check by hand: hover text fields (I-beam), links
  (hand), the window edges (resize arrows), a wait cursor (animates), on WSLg and on GNOME (shapes).

### Phase 1, step 3 (display scale): done, not yet built on Windows or the Mac

* Plan 7.4. `WaylandWindow` keeps its scale in 120ths (`scale120_`, wp_fractional_scale_v1's unit); `scale()` is
  what `DisplayMetrics::forWindow` reads (dpiScale). Sources, first that applies: `NEWUI_SCALE` (new, as `GDK_SCALE`
  / `QT_SCALE_FACTOR`: "2", "1.5"); `wp_fractional_scale_v1.preferred_scale`; `wl_surface.preferred_buffer_scale`
  (wl_compositor now bound at v6); the largest `wl_output.scale` of the outputs the surface has entered (outputs are
  bound, tracked through `done`, and dropped on `global_remove`).
* Fractional: a `wp_viewport` (created when the compositor has fractional-scale, or `NEWUI_SCALE` isn't whole); the
  buffer is round(logical × scale) and the viewport's destination is the logical surface size. Integer, without a
  viewport: `wl_surface.set_buffer_scale`.
* Every logical-to-buffer conversion goes through `px()` (rounded from the surface origin), so the border, title bar,
  caption cells and client area meet without gaps at 1.25/1.5/1.75. Caption glyph strokes are whole pixels.
  Pointer → client: logical × scale − the client rect's buffer origin. Cursors load at ceil(scale).
* A scale change, like WM_DPICHANGED / the Mac's viewDidChangeBackingProperties: `refreshDisplayMetrics()`, then
  `sizeChange` + `updateViewBounds` (the logical size stays, so the device-pixel size changes), new buffers.
* The size a Frame asks for at creation is device pixels at the scale known then (`NEWUI_SCALE`, else 1: the
  compositor names the window's outputs only once it is mapped), as on Windows (per-monitor DPI aware: device pixels).
* Verified on WSLg (100% outputs, viewporter, no fractional-scale, wl_compositor v4): `NEWUI_SCALE=2` (integer path)
  and `1.5` (viewport path) draw the decorations at the same on-screen size and sharp, edges meeting; the default 1×
  capture is byte-identical to before the change. GCC and Clang 821 pass / 4 skip; headless 811; new code warning-free.
* Not verified: a compositor that sends a real scale (GNOME at 200% or fractional; WSLg can't, and running an
  unpacked Weston nested at `--scale=2` was not allowed); pointer hit-testing at a scale (no clicking into WSLg);
  moving a window between outputs of different scales.
* Design note written for the user's decision, to be done on its own branch: `docs/logical-units-plan.md` (logical
  units for the whole View model, the scale applied once at the RootView).
* Found, for the user to decide (shared model, not Linux-specific): newui content is device pixels, so at 2× an app's
  literal sizes (controls1's 24px rows, the 12px UI font) come out half as big on screen, the same as Windows (per-
  monitor DPI aware) and the Mac (pixel-sized views). Windows' UI font does follow the system DPI
  (SPI_GETNONCLIENTMETRICS), Linux's doesn't yet.
* No shared-code changes in this step.

### Phase 1, step 2 (keyboard) and the Selawik UI font: done, not yet built on Windows or the Mac

* `src/linux/wayland/xkbkeyboard.h` + `keyboard_wayland.cpp`: `XkbKeyboard` (no Wayland in it, so it is unit-tested)
  holds the xkbcommon keymap, modifier state and compose state. Virtual keys: named keys by keysym (NumLock decides
  keypad keys; Shift/Ctrl/Alt keys report vkShift/vkCtrl/vkAlt as on Windows); letters, digits and punctuation by the
  key's unshifted character in the active layout (shortcuts follow the layout: German QWERTZ's Z key is vkLetterZ);
  a non-Latin layout takes the letter from another layout in the keymap, else from the key's US QWERTY position
  (Ctrl+C on Russian is copy, as on Windows). Text: `xkb_state_key_get_utf8`, through the locale's compose table
  (`LC_ALL`/`LC_CTYPE`/`LANG`, else en_US.UTF-8: WSL's `C.UTF-8` has none) for dead keys and compose sequences.
  Modifiers: Shift, Control → kmCtrl, Mod1 → kmAlt; AltGr (level 3) is none of them, so it types.
* Wayland side: `wl_keyboard` keymap (mmap'd fd), modifiers, enter/leave (focus: `gotFocus`/`lostFocus`, replacing
  the activated-state stand-in from step 1; a half-typed compose sequence is dropped on leave), repeat (client-side:
  `repeat_info` rate/delay, a RunLoop `postDelayed` chain; only keys the keymap says repeat).
  `WaylandWindow::keyDown`: `RunLoop::dispatchHotkey` first, then keKeyDown (ASCII character or 0, as the Mac), then a
  keKeyPress per UTF-16 unit of the text unless Ctrl or Alt is held; Delete (0x7F) types nothing. keKeyUp on release.
  Mouse events now carry the key mask; `currentKeyModifiers()` returns it.
* `unittests/test_xkbkeyboard_linux.cpp` (Linux, `NEWUI_WAYLAND` only; skips without xkb data): 10 tests: US text and
  named keys, modifier mask, repeat flags, German QWERTZ shortcuts, AltGr+Q = "@" without kmAlt/kmCtrl, dead ´ + e =
  é, reset on focus loss, Russian (alone and as "us,ru") Ctrl+C, French AZERTY.
* UI font: Selawik (`3rdparty/selawik/`, OFL 1.1, Microsoft's metric-compatible Segoe UI stand-in; plan section 10's
  open question, decided 2026-12-15). Five faces (Regular, Semilight, Light, Semibold, Bold, 44 KB each) compiled into
  libnewui with `.incbin` (`src/linux/bundledfonts_linux.cpp`), handed to FontManager ahead of the installed fonts as
  sealed memfds (`/proc/self/fd/N` paths, so the path-based loading is unchanged). `getSystemFont()` → Selawik 12px
  (the desktop's sans-serif only if the bundled copy can't load). Before it, WSL's only sans-serif, DejaVu Sans, made
  everything look oversized. Latin only; no italic faces (synthesized).
* Examples: `controls1` added (it runs; it has a TextField and a TextControl for typing).
* Verified: GCC and Clang build; `newui_tests` 819 pass / 4 skip (809 + the 10 keyboard tests) with both; headless
  build; new files clean under `-Wall -Wextra`; all five Selawik faces resolve by name and `listFonts()` lists them;
  screenshots retaken with Selawik (`docs/screenshots/wayland-{example1,layout1,controls1}.png`).
* Not verified: typing into a real window (Claude can't type into WSLg): keys, text, repeat, dead keys, hotkeys,
  focus changes. No shared-code changes in this step.
* Text field padding (Linux): `ThemedEditStyle::computeClientBounds` returned the whole control, so TextField and
  TextControl text touched the border's top-left. It now uses FluentEditStyle's insets (6/4/6/6, the border and the
  focus underline); ListView/TreeView/TableView set `listLike` (`styleAsListEdit` in `src/common/controls_fluent.cpp`,
  `#if !defined(_WIN32)`, since Windows' ThemedEditStyle has no such field) and keep their rows at the 1px border.
  Shared files touched: `src/common/controls_fluent.cpp` (Windows compiles it; wincheck clean) and a comment in
  `include/newui/common/themedstyles.h`.
* Open: with Selawik the user finds sizes close to Windows, perhaps 5-10% larger: not chased for now. A TextField
  stretched past `Font::controlHeight()` (controls1's 32px row; the field's own height is 23px) keeps its line at the
  top, as TextField does on every platform (`LabelAlignment.TextFieldTextAlignsBothWays` pins that default), so the
  room goes below the text. Whether single-line fields should centre by default is a shared-code decision for the user.
  Compared with the user's Windows capture (`docs/screenshots/win32-controls1.png`): Windows' field also keeps the text
  at the top of the stretched row, and the "Vertical, 70%" bar is horizontal and full-width there too (the example, not
  a bug). Text and control sizes match closely.
* Checkbox (Linux): `ThemedCheckBoxStyle` painted FluentCheckBoxStyle over the Toggle's whole size, so controls1's
  16x24 toggle was a tall rounded rect with its border half clipped. It now draws a square of at most 16px, centred,
  half a pixel in so the border is whole (as Windows' native 13px box and the Mac's 14pt one). The shared
  FluentCheckBoxStyle is unchanged: `LabelAlignment.ToggleGlyphIsPlacedInsideTheView` pins its fill-the-view default.
  `unittests/test_themedstyles_linux.cpp` (new, Linux only): 2 tests.

### Phase 1, step 1 (first Wayland window: toplevel, present, decorations, pointer): done, not yet built on Windows or the Mac

* Hand test on WSLg so far, not GNOME: WSLg's Weston offers `wl_compositor` v4, `xdg_wm_base` v1, `wl_seat` v7,
  `wp_viewporter`; no `xdg-decoration`, fractional scale or cursor-shape (so newui draws its frame there too).
* `src/linux/wayland/` (CMake `NEWUI_WAYLAND`, default ON; OFF = the old headless build with the src/common stand-ins
  and no Wayland libraries):
  * `wayland.h`: internals. Handles: a Frame's `NativeWindowHandle` is a `WaylandWindow*`, a RootView's a `WaylandView*`
    (both start with a `WaylandHandle` kind tag; `windowOf()` maps either to the window). `WaylandAccess` is the friend
    door into Frame, RootView and Application (as `MacAccess` on the Mac).
  * `connection_wayland.cpp`: `WaylandConnection::get()` connects on first use and becomes the run loop's
    `DisplaySource` on that thread; binds compositor (v4), shm, xdg_wm_base (v5, ping/pong), the first seat (v8),
    viewporter, fractional-scale and xdg-decoration (the last three bound, not used yet). Pointer events are gathered per
    `wl_pointer.frame` (immediately before seat v5). Wheel: `axis_value120`/`axis_discrete` (notches × 120, sign flipped
    to newui's), touchpad: precise pixels (40 logical units per notch for wheel-only listeners, as on the Mac). Cursors
    from the XCursor theme (`XCURSOR_THEME`/`XCURSOR_SIZE`, libwayland-cursor), freedesktop names then X11 ones.
    A lost connection prints once and quits the run loop.
  * `window_wayland.cpp`: `WaylandWindow` = `wl_surface` + `xdg_surface` + `xdg_toplevel` (+ server-side decoration
    request where offered). `create()` commits without a buffer and round-trips until the first configure;
    `start()` (after `frameCreated()`) applies it. Each configure is acked, applied (states, size, decorations;
    `Frame::sizeChange` + `updateViewBounds`) and committed at once. Self-drawn decorations: 32-unit title bar with the
    title (UI font, 12 units) and Windows 11-style caption buttons (46 × 32; close hover red), 1-unit border, an 8-unit
    transparent resize margin outside it (`set_window_geometry` excludes it); none of them when maximized/fullscreen/
    tiled (margin) or with server-side decorations. Hit-testing: edges and 16-unit corners → `xdg_toplevel.resize`;
    caption → `move`, double-click → maximize toggle, right-click → `show_window_menu`; buttons act on release over the
    same button. Client area: mouse down/up/move/enter/leave/scroll to the RootView, implicit grab while a button is
    held, double-click synthesised (Windows' down/up/dblclick/up, 500ms, 4-pixel slop).
    Present: the view renders into its own image; `present()` marks the changed client pixels stale in every buffer;
    a commit takes a free ARGB8888 memfd buffer (at most 4), redraws decorations only if they changed since that
    buffer had them, copies the client pixels it is behind on, `damage_buffer`s what changed since the last commit.
    Pacing: while a `wl_surface.frame` callback is out, commits wait for it (a configure commits at once).
    Close: `xdg_toplevel.close` and the close button post `requestClose()` (`onClosing` veto, `onClosed`), then
    `destroy()` does what Win32's WM_DESTROY does (views go, `quitsWith` → quit, an owned frame frees itself next turn).
  * `frame_wayland.cpp`: `startPlatform` connects (and says so on stderr if it can't), `Frame::initialize`,
    `windowRect` (geometry at 0,0: no positions on Wayland), title, client size, `destroyNativeWindow`,
    `requestNativeClose`. The app id is `Application::getName()`.
  * `rootview_wayland.cpp`: `RootView::initialize` for a frame's root view only (hosted views and PopupTool windows:
    Phase 2a, return false), `View::localToScreen`/`screenToLocal` (geometry coordinates, plan 7.11),
    `DisplayMetrics::forWindow` (scale), the PresentSurface, `applyCursor`.
* `src/linux/displaysource.h` + `runloop_linux.cpp`: the display fd joins the poll set of the thread that connected
  (prepare_read / flush, POLLOUT when the flush is short / read_events or cancel_read / dispatch_pending), events
  before posted tasks.
* `3rdparty/wayland-protocols/`: `xdg-shell`, `viewporter`, `fractional-scale-v1`, `xdg-decoration-unstable-v1` XML
  from wayland-protocols 1.45; `wayland-scanner` generates code at build time (required; no pre-generated fallback yet).
  C is enabled on Linux for the generated code.
* Shared changes: `frame.h`, `rootview.h`, `application.h` gain `friend struct detail::WaylandAccess`;
  `destroyNativeWindow`/`requestNativeClose` stubs moved from `src/common/dialogs_stub.cpp` to `frame_stub.cpp`
  (iOS and the headless build); `platform.h` comment.
* Examples on Linux: `example1`, `layout1`, `animation1` (`animation1` is console-only).
* Verified: GCC and Clang build; new files clean under `-Wall -Wextra` with both; `example1` and `layout1` draw
  correctly on WSLg (checked from a dump of the committed buffer: title bar, buttons, border, client content, the
  example1 colour animation); `newui_tests` 809 pass / 4 skip with `WAYLAND_DISPLAY` set, headless, and in a
  `NEWUI_WAYLAND=OFF` build (no test opens a window on Linux yet). Windows syntax check (MSVC headers) of `frame.cpp`,
  `application.cpp`, `rootview.cpp` and macOS-shim check of `frame.cpp`, `application.cpp`, `frame_stub.cpp`,
  `dialogs_stub.cpp`: clean.
* Not verified: any pointer interaction (Claude can't drive the WSLg pointer): move, resize, caption buttons,
  double-click, hover, cursors, scrolling; GNOME at all.
* Fix found by the Windows test run (`ReflectionDefaults.FreshInstanceOfEveryRegisteredClassWritesOnlyItsType`:
  Frame, Dialog and PopupFrame wrote `rootView` from a fresh instance): `macport` 2475d3c put `View::asRootView()`
  between `rootView()` and its `//@reflect ignore=true`, so reflectgen registered `View::rootView` as a property. A
  RootView's `rootView` is itself; the default snapshot recursed to its depth limit and left the deepest property
  (`Fill.gradient`) untracked, which never compares as default. `include/newui/view.h`: `asRootView()` moved above
  the comment. `macport` has the same bug; the Mac and Linux test lists don't run `test_reflection_defaults.cpp`.
* Left for later Phase 1 steps: keyboard (xkbcommon, compose, repeat; focus follows the activated state until then),
  integer and fractional scale (scale is fixed at 1), cursor-shape-v1, animated cursors, shadows/rounded corners,
  `wm_capabilities`, back/forward buttons, a pre-generated protocol fallback.

### Phase 0, step 5 (newui_tests headless on Linux): done, not yet built on Windows or the Mac

* Result: GCC and Clang, no `DISPLAY`/`WAYLAND_DISPLAY`: 813 tests, 809 pass, 4 skip, 0 fail; `ctest` the same.
  `FileWatcherTest.*`, `RunLoopCommon.*` and `LinuxBundle*` passed 10 repeats in a row. Skips: no 'Trebuchet MS Bold'
  face, no "<name> Regular" font, ClearType (Windows only), the style gallery (`NEWUI_GALLERY_DIR` unset).
* `unittests/CMakeLists.txt`: the off-Windows list is shared by the Mac, iOS and Linux; `test_bundle_apple.cpp` moved
  under `if(APPLE)`; the `.mm` tests now under `CMAKE_SYSTEM_NAME STREQUAL "Darwin"` (was `NOT iOS`, which Linux also
  matched); Linux adds `test_bundle_linux.cpp` and `test_filewatcher.cpp`.
* Renamed (`git mv`): `test_runloop_apple.cpp` → `test_runloop_common.cpp` (suite `RunLoopApple` → `RunLoopCommon`),
  `reflection_environment_apple.cpp` → `reflection_environment_common.cpp`: neither uses Apple API.
* New `unittests/test_bundle_linux.cpp`: executable dir from `/proc/self/exe`, Resources beside it, Info.json metadata.
* `unittests/test_filewatcher.cpp`: `GetCurrentProcessId`/`winheaders.h` → `_getpid`/`getpid`; the case-insensitive
  `watchFile` test is Windows-only, with a case-sensitive counterpart elsewhere.
* Fixes the tests found:
  * `FontManager::monospaceFont()` (shared): DejaVu Sans Mono, Liberation Mono, Noto Sans Mono and Ubuntu Mono join the
    list before the Courier New fallback (with none of the Windows/Mac fonts installed every code control had no font).
  * `text_linux.cpp`: italic asked of a family with no italic face (DejaVu Sans here) is drawn as a synthesized oblique
    (glyphs slanted about the baseline), as DirectWrite and Core Text do.
  * `themedstyles_fluent.cpp`: `ThemedEditStyle::computeClientBounds` is the plain bounds, as on Windows (lists and
    tables share the style and lay out to its edge; borrowing the Fluent text-field padding moved table hit-testing).
* Phase 0 exit criteria (plan 8): met on Linux; the Windows and Mac builds and test runs are pending.

### Phase 0, step 4 (src/linux): done, built on Windows, committed

* `src/linux/` (all headless; the Wayland fd joins the run loop in Phase 1):
  * `runloop_linux.cpp`: `poll()` on an eventfd (tasks, quit) with the nearest timer as the timeout; timers are
    periodic on `steady_clock`, minimum 1ms. `run()` follows the Apple loop (1ms idle slices while idle tasks are queued;
    `onEnding` can veto a quit); `runModal` is a nested pump; `runTillNotified` a 100ms wait plus one pump.
  * `fontmanager_linux.cpp`: fontconfig. `listFonts()`: TrueType/CFF faces, English family and style names, a regular
    face named by its family, aliases "Family Bold" / "Italic" / "Bold Italic" for `Font::blFont()`. Variable-font named
    instances are skipped. `getSystemFont()`: fontconfig's `sans-serif` match, 12px (Windows' 9pt).
  * `text_linux.cpp`: `TextLayoutEngine`/`TextRenderer` on Blend2D's own shaper (plan 7.8, first cut). The line,
    fold and incremental re-layout model is the Mac engine's; each line is shaped once per font run, each UTF-16 column
    gets the advance of the glyph clusters that start there, word wrap at spaces/tabs (a too-long word breaks where it
    stops fitting), caret stops at cluster starts and never inside a surrogate pair. Drawn straight into the Blend2D
    context (no intermediate bitmap). Left for Phase 2b: bidi, font fallback, grapheme clusters, UAX 14 line breaking.
  * `bundle_linux.cpp`: executable from `/proc/self/exe`; resources in `<exe dir>/Resources`.
  * `specialfolders_linux.cpp`: XDG: `user-dirs.dirs` for Desktop/Documents/Downloads, `XDG_DATA_HOME` (localAppData),
    `XDG_CONFIG_HOME` (roamingAppData), `/etc/xdg` (programData), `/usr` (programFiles), `TMPDIR` or `/tmp`.
  * `uicolormanager_linux.cpp`: the Fluent light palette (dark mode is wired but `systemIsDarkMode()` is false until the
    portal in Phase 2a). Theme data wins, as elsewhere.
  * `filewatcher_linux.cpp`: inotify. Recursive watches are added as folders appear (their existing contents
    reported as Added); renames are paired by cookie (an unpaired half becomes Removed/Added); a renamed folder's
    watched paths are rewritten; `IN_Q_OVERFLOW` → Overflow; the root itself going away ends the watch. Paths are
    case-sensitive.
  * `themedstyles_fluent.cpp`: the Themed* parts with a Fluent twin paint through it (copying their state into the
    Fluent class: it adds none); the rest (toolbar drop-downs/separators, spin buttons, list/tree rows, headers,
    tooltips, ticks, menu bar) are drawn here in the Fluent idiom (WindowText state layer, 4px radii, accent).
* The file watcher's platform split (shared code changed): `src/filewatcher_platform.h` (new hooks: open, start, wait
  for raw events, stop, finish, `fileKey`); `src/win32/filewatcher_win32.cpp` (the `ReadDirectoryChangesW` code moved
  out of `src/filewatcher.cpp`, unchanged in behaviour); `src/filewatcher.cpp` keeps the debouncing, rename pairing and
  delivery, now over `RawFileEvent`s. `watchFile()` compares paths through `fileKey()` (lower-cased on Windows only).
* `CMakeLists.txt`: Windows list adds `filewatcher_win32.cpp`/`filewatcher_platform.h`; Linux adds `text.cpp`,
  `bundle_frames.cpp`, `filewatcher.cpp` and the `src/linux` files, and links fontconfig (`pkg-config`, PRIVATE).
* Verified: GCC 13 and Clang 18 build `libnewui.a`; a whole-archive link of it (`--whole-archive`, blend2d,
  fontconfig) has no undefined symbols; the new files are clean under `-Wall -Wextra` with both compilers. Windows check
  of `filewatcher.cpp` and `filewatcher_win32.cpp`: clean. A throwaway smoke program (not in the repo): 24 fonts
  listed, UI font DejaVu Sans, bold resolves; a wrapped layout with a tab, CRLF and an emoji lays out, hit-tests and
  draws; XDG folders right; periodic timers fire and stop; the watcher reported add, rename pair, new folder plus its
  file, a file in a subfolder, and delete.
* Not verified: anything on Windows by MSVC (the watcher split needs a Windows build and `newui_tests`' file watcher
  tests there); the Mac doesn't build the file watcher, so nothing changes for it.
* `unittests/test_filewatcher.cpp` is Windows-only as written (`winheaders.h`, `GetCurrentProcessId`, a
  case-insensitive `watchFile` test): step 5 adapts it.

### Phase 0, step 3 (src/common, common themedstyles.h): done, built on Windows and the Mac, committed

* `git mv` from `src/apple/` to `src/common/` (history kept):
  * Pure C++, built on macOS, iOS and Linux (CMake `newui_common_sources`): `controllers_common`,
    `themedata_common`, `environment_common`, `graphics_common`, `popuptool_common` + `popuptool_platform.h`.
  * Inert stand-ins for a platform with no native windows, built on iOS and (until Phase 1) Linux
    (`newui_windowless_sources`): `view_stub`, `cursor_stub`, `displaymetrics_stub`, `uiinputmanager_stub`,
    `controls_stub` (was `controls_ios_stub`), `popuptool_stub` (was `popuptool_ios_stub`), `application_stub`,
    `frame_stub`, `rootview_stub`, `menus_stub`, `popupframe_stub`, `dialogs_stub`, `toolframe_stub`,
    `presentsurface_memory`, `clipboardmgr_inprocess`.
  * Still in `src/apple/` (Apple API or the macOS look): `bundle`, `fontmanager`, `runloop`, `text`, `specialfolders`,
    `uicolormanager`, `themedstyles`, `controls` (drawing hooks), `mainloop.h`.
* `src/common/controls_fluent.cpp`: the Fluent drawing hooks (`buttonLabelColor`, `groupCaptionHasBackdrop`,
  `paintExpandGlyph`, `paintDropDownArrow`, `styleAsListEdit`, `textEditKey`), moved out of
  `src/win32/controls_win32.cpp`; built on Windows and Linux.
* `include/newui/apple/themedstyles.h` → `include/newui/common/themedstyles.h`; `themedstyles.h` dispatches to it off
  Windows. `cmake/ReflectGen.cmake`: Windows now excludes `include/newui/common`; Linux excludes only `win32` (scans the
  common header, like the Mac).
* `src/macos/popuptool_macos.mm`, `rootview_macos.mm`: include `../common/popuptool_platform.h`. Comments in the
  `*_platform.h` headers and the moved files name the new paths.
* `macport` `6c610ab` (not merged yet) edits `frame_apple.cpp`/`rootview_apple.cpp`: a trial merge carries the edits
  over to `frame_stub.cpp`/`rootview_stub.cpp` without conflicts. To keep it that way the comment above
  `Frame::handleMessage` in `frame_stub.cpp` still says "on Apple"; reword it after that merge.
* Verified: GCC and Clang build `libnewui.a` on Linux with the common files. Windows check of `controls_win32.cpp`,
  `controls_fluent.cpp`, `controls.cpp`, `fluentstyles.cpp`: clean. macOS-shim syntax check of every `src/common`
  file, `controls_apple.cpp`, `themedstyles_apple.cpp`: clean. The `.mm` files were not compiled.

### Phase 0, step 2 (reflectgen on Linux): done

* Venv folder (`.venv-linux`), `.gitignore` and the Linux scan excludes: done in step 1 (below).
* `tools/reflectgen_lib/parser.py`: `default_linux_libclang_path()`: the newest `/usr/lib/llvm-N/lib/libclang.so*`,
  else `/usr/lib64/libclang.so` (Fedora), `/usr/lib/libclang.so` (Arch). `LIBCLANG_PATH` still overrides. Here it
  picks `/usr/lib/llvm-18/lib/libclang.so` and the bindings load it.
* Fedora (found 2026-12-17, first Fedora build): its `/usr/lib64/libclang.so` (from `clang-devel`) can't find its own
  builtin headers (`'stddef.h' file not found`): they live in `/usr/lib/clang/N/include`, not beside the library.
  `parser.linux_resource_dir()` finds them (the library's own major version, else the newest) and
  `driver.prepare_clang_args()` passes `-resource-dir`, unless the args already have one. Left alone for
  `/usr/lib/llvm-N` (Debian, Ubuntu).
* `.gitattributes`: `*.py`, `*.sh`, `*.cmake`, `*.xml`, `*.md` with `eol=lf`. Every such file newui owns is already LF
  in the repo; four vendored WIL files (`3rdparty/wil`, two `.md`, two `.cmake`) are stored CRLF and would be
  renormalized if ever touched. Harmless (Windows-only).
* The broken shared `tools/reflectgen/.venv` stays deleted; Windows recreates it on its next configure. The user
  confirmed (2026-12-13) building this checkout on Windows was temporary.

### Phase 0, step 1 (platform.h, Linux CMake branch, json5): done, built on Windows and the Mac, committed

* `include/newui/platform.h`: `NEWUI_PLATFORM_LINUX` (`__linux__`), 0 on the other platforms; `#error` for anything else.
* json5: `#include <cstring>` (`json5.hpp`), `<cstdlib>`/`<cstring>` (`json5_input.hpp`), `<cmath>`
  (`json5_output.hpp`), each marked `newui patch`; noted in the json5 comment in `CMakeLists.txt`. The plan listed only
  `<cmath>`; GCC also needed the other two.
* `CMakeLists.txt`: `FATAL_ERROR` on an unsupported `CMAKE_SYSTEM_NAME`; a Linux block (Threads; platform sources come
  in steps 3-4; `-Wno-c++11-narrowing` on `src/svgimage.cpp` for Clang, because svgandme's `maths.h` narrows
  `double` `sin`/`cos` results under libstdc++); WIL include path on Windows only (plan 5.1).
* Pulled forward from step 2, because the first Linux configure broke the Windows venv:
  * `cmake/ReflectGen.cmake`: Linux hosts use `tools/reflectgen/.venv-linux` (and `.gitignore`); `parser.py`'s
    libclang fallback cache follows. README notes it.
  * `cmake/ReflectGen.cmake`: Linux excludes `include/newui/win32` and `include/newui/apple` from the scan.
  * The broken `tools/reflectgen/.venv` was deleted; the next Windows configure recreates it.
* Merge bug found by GCC (`-Wreturn-type`), affects every platform: `src/reflection.cpp` `DefaultSnapshot::matches()`
  had lost its final `return true;` in the merge (so leaving defaults out of saved files was undefined behaviour).
  Restored to `linuxport`'s version.
* Verified on Linux (build dirs `~/build/newui-gcc`, `~/build/newui-clang`, outside the checkout): configure, reflectgen
  and `ninja newui` succeed with GCC 13 and Clang 18. Only the static library: nothing links yet (no platform
  sources). Windows syntax check of `reflection.cpp`, `componentsettings.cpp`, `test_reflectionio.cpp`: clean.
* Left alone: `src/frame.cpp:77` throws in `~Frame` (GCC `-Wterminate`); on both branches before the merge, deliberate.
* Builds bump `VERSION.state`: restored with `git checkout VERSION.state` after the Linux builds.

### The macport merge (done: `a05db5e`, then `6f1a02d` for three later macport commits)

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

Phase 1 step 1: `include/newui/view.h` (`asRootView()` moved: reflection fix), `include/newui/frame.h`, `include/newui/rootview.h`, `include/newui/application.h` (a friend
declaration each), `include/newui/platform.h` (comment), `CMakeLists.txt` (Linux block only). Any Windows and Mac build
of the library covers them.

Step 5: Windows: `include/newui/fontmanager.h`, `src/fontmanager.cpp`, `unittests/test_filewatcher.cpp` (run
`newui_tests`, the FileWatcher tests in particular). Mac: `unittests/CMakeLists.txt` (renamed files, the `Darwin`
condition), `include/newui/fontmanager.h`, `src/fontmanager.cpp`; run `newui_tests` (`RunLoopCommon.*` is the old
`RunLoopApple.*`).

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
