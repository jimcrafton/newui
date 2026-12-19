# newui → Linux (Wayland) port plan

Status: draft, 2026-12-13. Nothing implemented yet. Written against the `macport` branch (`6a3a9ad`), which already
holds the platform split this port builds on. Read [macport-handoff.md](macport-handoff.md) for how that split works.

## 1. Goal and shape

Same model as Windows and macOS: one native surface backs each `newui::RootView`, and everything else (`SubView`,
controls, layout, styles) is drawn by newui into a Blend2D buffer. No GTK, no Qt. Small libraries are fine (compression,
images, fonts, shaping, protocol plumbing), as long as none of them is a toolkit.

| newui            | Windows                         | macOS                               | Linux (Wayland)                                              |
|------------------|---------------------------------|-------------------------------------|--------------------------------------------------------------|
| `Application`    | message pump, dummy HWND        | `NSApplication`                     | `wl_display` connection, registry, seat, globals             |
| `Frame`          | top-level `HWND`                | `NSWindow`                          | `wl_surface` + `xdg_surface` + `xdg_toplevel`, newui-drawn decorations |
| `RootView`       | child `HWND`, `WndProc`         | `NUIRootView : NSView`              | the frame's surface (or an `xdg_popup` surface for popups)   |
| `PresentSurface` | GDI BitBlt / DXGI               | CGImage / IOSurface in a `CALayer`  | `wl_shm` buffers (memfd); Vulkan swapchain later (7.18)      |
| `RunLoop`        | `GetMessage`/`PeekMessage`      | `CFRunLoop`                         | `poll()` on the Wayland fd + `eventfd` + timers + D-Bus fd   |
| `PopupFrame`     | layered popup HWND + mouse hook | non-activating `NSPanel`            | `xdg_popup` (with grab)                                      |
| `ContextMenu`    | `HMENU` / `TrackPopupMenu`      | `NSMenu`                            | newui-drawn menu in an `xdg_popup` (new)                     |
| Text engine      | DirectWrite                     | Core Text                           | HarfBuzz + SheenBidi + libunibreak, drawn with Blend2D       |
| Fonts            | registry                        | Core Text                           | fontconfig                                                   |

Language: C++17 throughout. Linux-only code lives in `src/linux/`, with the display-server code in
`src/linux/wayland/`. The port targets Linux distributions only: eventfd, inotify, `/proc/self/exe` and D-Bus from
systemd/elogind make it Linux-specific, and other Unix systems aren't a goal.

## 2. Starting point (measured 2026-12-13)

Syntax-only compile with GCC 13 on Linux of the `macport` tree, with a scratch `NEWUI_PLATFORM_LINUX` in `platform.h`:

* **51 of 52** shared sources (the CMake shared list) compile. The one failure is vendored json5:
  `json5_output.hpp` uses `modf` without `#include <cmath>`.
* **22 of 23** pure-C++ files in `src/apple/` (the iOS stubs, `popuptool_apple`, `themedstyles_apple`, the in-process
  clipboard, ...) compile unchanged. `uicolormanager_apple.cpp` fails only on `#include <TargetConditionals.h>`.
* `src/text.cpp` and `src/popuptool.cpp` (both in the Apple list) compile.
* Files with real Apple API calls: `runloop_apple`, `text_apple`, `fontmanager_apple`, `bundle_apple` (and a line or two
  in `graphics_apple`, `uicolormanager_apple`). These are the parts Linux has to supply itself.
* Not checked: linking, reflectgen on Linux, Release builds, warnings.

So Phase 0 (a headless Linux build) is mostly CMake work and stubs. The Win32 extraction it needs was done for the Mac.

## 3. Decisions

* **Wayland only.** No X11 backend: an X11-only session isn't supported, and that's accepted.
* **Target and test desktop: GNOME.** It's the default on Ubuntu and Fedora Workstation, and the strictest case:
  Mutter never draws server-side decorations, so newui draws its own title bar and borders from Phase 1.
  Other compositors are best effort; use `xdg-decoration` server-side decorations where offered (KDE, wlroots).
* **Look: Fluent.** The Fluent styles are pure Blend2D and already shared (`src/fluentstyles.cpp`). On Linux the
  `Themed*` styles draw as Fluent. The self-drawn title bar uses Windows 11-style caption buttons to match.
* **Coordinates: device pixels**, `dpiScale` = the surface's buffer scale (integer or fractional), same as Windows
  DPI and the Mac's backing scale.
* **In-window `MenuBar`**, as on Windows. No global menu.
* **Dependencies:** system libraries for things tied to the session (Wayland, keymaps, fontconfig, D-Bus); vendored,
  permissive, pure-computation libraries for text. See section 5.
* **D-Bus: the `sd-bus` API**, found via `libsystemd`, `basu` or `libelogind` (same API). Portals are optional at runtime:
  every portal feature has a fallback. systemd itself is not required.
* **GUI test automation: two input paths** behind one driver API (section 7.16).
* **GPU: Vulkan.** GPU presenting and GPU content in views use Vulkan on Linux (section 7.18), matching the GPU
  Blend2D fork (Direct3D on Windows). Shared-memory presenting stays as the always-available fallback.
* Platform macros come from the compiler (`__linux__`), as on Apple, via `platform.h`. Prefer separate files over `#if`
  in shared code.

## 4. Layout and build

```
src/common/      pure-C++ stand-ins shared by iOS and Linux (moved from src/apple/, see 4.1)
src/linux/          Linux without the display server: run loop, fonts, text engine, bundle, paths,
                    file watcher, D-Bus/portals. Builds without Wayland libraries (the Phase 0 headless build).
src/linux/wayland/  the Wayland backend: window, present, input, popups, clipboard, Vulkan
3rdparty/wayland-protocols/   protocol XML files (vendored subset, MIT)
3rdparty/harfbuzz, sheenbidi, libunibreak    vendored text libraries
```

### 4.1 Shared-code changes (need a Windows and a Mac build each)

1. `platform.h`: add `NEWUI_PLATFORM_LINUX` (`__linux__`), keep the `#error` for anything else.
2. json5: add `#include <cmath>` to `json5_output.hpp` (vendored; note the patch in the CMake comment).
3. Move the pure-C++ files that iOS and Linux both use out of `src/apple/` into `src/common/` and rename them
   (`view_stub`, `cursor_stub`, `displaymetrics_stub`, `controllers_apple`, `themedata_apple`, `environment_apple`,
   `popuptool_apple` + `popuptool_platform.h`, `controls_apple` drawing hooks where they are not macOS-look specific,
   the in-process `clipboardmgr_apple`). Linux then never builds a file named `*_apple`.
4. `include/newui/themedstyles.h` dispatches `_WIN32` → win32 header, else → `apple/themedstyles.h`. Move the
   non-Windows declarations to `include/newui/common/themedstyles.h` (they're already platform-neutral: same public
   members as the Windows header, no uxtheme). Implementation per platform: `src/apple/themedstyles_apple.cpp`
   (macOS look), `src/linux/themedstyles_fluent.cpp` (Themed* drawn through the Fluent paint code).
   `cmake/ReflectGen.cmake` excludes the right header set per platform, as it does now for Apple.
5. `uicolormanager_apple.cpp`: guard `TargetConditionals.h`, or split it.
6. Grapheme clusters (optional, all platforms): `controls.cpp` moves caret and deletes by surrogate pair, not grapheme
   cluster (open item in the Mac handoff). libunibreak's grapheme breaking fixes it everywhere.
7. Screen coordinates on Wayland (7.11) need no API change, only a documented meaning. Check the 13 shared call
   sites of `localToScreen`/`screenToLocal`/`workAreaAround` against it.

### 4.2 CMake

* A third branch next to `if(WIN32)` and `if(APPLE)`: `elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")`.
* System libraries through `pkg-config`: `wayland-client`, `wayland-cursor`, `xkbcommon`, `fontconfig`, and the first of
  `libsystemd` / `basu` / `libelogind` found.
* Protocol code: `wayland-scanner client-header` / `private-code` per XML at build time. If the scanner is missing,
  fall back to pre-generated files committed under `3rdparty/wayland-protocols/generated/` (regenerate when updating).
* reflectgen:
  * Venv: a separate folder on Linux (e.g. `tools/reflectgen/.venv-linux`), not the shared `.venv`. Today Windows uses
    `.venv/Scripts` and every other host `.venv/bin`; in a checkout used from both Windows and WSL, a Linux configure
    finds no `.venv/bin/python3`, runs `python -m venv` over the Windows venv, and on failure `ReflectGen.cmake`
    deletes the whole `.venv`. The libclang fallback cache (`.venv/libclang-fallback`) moves with it.
  * libclang: `default_libclang_path()` (`tools/reflectgen_lib/parser.py`) returns the Windows path on every
    non-Apple host. Add a Linux branch: the highest `/usr/lib/llvm-*/lib/libclang.so*` (Debian/Ubuntu), else
    `/usr/lib64/libclang.so` (Fedora). `LIBCLANG_PATH` still overrides. Bindings 21.x run against libclang 18
    (Ubuntu 24.04) and 23 (Fedora 45); the compatibility check is already off.
  * `generate_reflection.py --exclude` for `include/newui/win32` and `include/newui/apple`.
* `.gitattributes`: add `*.py`, `*.sh`, `*.cmake`, `*.xml`, `*.md` with `eol=lf`.
* Examples and demos: enable one by one as they become portable (same as the Mac).
* Blend2D JIT: fine on Linux (no entitlement needed).

## 5. Third-party libraries

### 5.1 Already vendored

| Library               | Linux                                                                 |
|-----------------------|-----------------------------------------------------------------------|
| Blend2D, asmjit       | supported (x86-64, ARM64). Built-in PNG/JPEG codecs cover clipboard and drag images. |
| zlib, googletest      | fine                                                                  |
| svgandme              | fine (compiled in the probe)                                          |
| json5                 | needs the `<cmath>` fix (4.1)                                         |
| WIL                   | Windows only: off the Linux include path                              |

### 5.2 New, required

| Need                            | Library                         | License    | How                                   |
|---------------------------------|---------------------------------|------------|---------------------------------------|
| Wayland connection              | `libwayland-client`             | MIT        | system                                |
| Protocol code                   | XML + `wayland-scanner`         | MIT        | vendor the XML, generate (4.2)        |
| Keymaps, dead keys, compose     | `libxkbcommon`                  | MIT        | system (reads the user's keymap/compose config) |
| Cursor themes (fallback)        | `libwayland-cursor`             | MIT        | system                                |
| Font discovery, fallback        | `fontconfig`                    | MIT-style  | system (only meaningful with the distro's config) |
| Shaping                         | HarfBuzz                        | MIT        | vendor (amalgamated `harfbuzz.cc`)    |
| Bidi                            | SheenBidi                       | Apache-2.0 | vendor (not FriBidi: LGPL, and newui links statically) |
| Line/word/grapheme breaking     | libunibreak                     | zlib       | vendor                                |
| D-Bus for portals               | `sd-bus` (libsystemd/basu/libelogind) | LGPL-2.1 | system, dynamic                    |

Protocols (vendored XML): `xdg-shell`, `viewporter`, `fractional-scale-v1`, `cursor-shape-v1`, `xdg-decoration`
(unstable; GNOME doesn't offer it), `text-input-unstable-v3`, `primary-selection-unstable-v1`, `xdg-activation-v1`,
`xdg-dialog-v1`, `tablet-v2`, `pointer-gestures-unstable-v1`. Every optional global is checked at bind time; the code
works without each one. Check the GNOME version on the test machine against each protocol before relying on it.

### 5.3 GPU (section 7.18)

| Need                    | Library                          | License        | How                                  |
|-------------------------|----------------------------------|----------------|--------------------------------------|
| Vulkan loader           | `libvulkan` (the Khronos loader)  | Apache-2.0     | system, loaded at runtime (via volk) |
| Vulkan headers          | Vulkan-Headers                   | Apache-2.0/MIT | vendor                               |
| Runtime loading         | volk                             | MIT            | vendor: no hard link to `libvulkan`, so a machine without Vulkan falls back to shared memory |
| GPU memory              | Vulkan Memory Allocator (VMA)    | MIT            | vendor (optional; plain allocations are enough for a few textures) |
| Shaders                 | DXC (build-time tool)            | LLVM/NCSA      | HLSL → SPIR-V, the same source as the Direct3D backend |

### 5.4 Optional

* **FreeType**, only if needed for (a) colour emoji: as far as known Blend2D does not draw COLR/CBDT colour glyphs,
  and GNOME's emoji font uses them (check the vendored Blend2D version first); (b) hinting, to match GNOME's
  hintslight. Unhinted grayscale Blend2D output is close to GNOME's default.
* **Test driver only** (never linked into newui): libei, and a pure-Python D-Bus library (jeepney or dbus-next).

### 5.5 Not used

GTK, Qt, libdecor (its good GNOME plugin uses GTK), cairo, pango, ICU, libpng/libjpeg, libinput, EGL and OpenGL
(Vulkan instead, see 7.18).

## 6. Run loop and threads ⚠

`src/linux/runloop_linux.cpp`, shaped like `runloop_apple.cpp` (shared `src/runloop.cpp` keeps queues, timers, actions):

* `poll()` over: the Wayland display fd, an `eventfd` (wake-up for `post()`/`quit()` from any thread), the D-Bus fd
  when connected. Timeout = next timer due (a min-heap of `postDelayed` timers; no timerfd needed).
* Wayland read protocol: `wl_display_prepare_read` → flush → poll → `wl_display_read_events` or `cancel_read` →
  `wl_display_dispatch_pending`. Get this exactly right or events stall.
* Idle tasks run when a poll pass finds nothing pending (like the Windows idle step).
* Key repeat is client-side on Wayland: a RunLoop timer driven by `wl_keyboard.repeat_info`.
* `runModal`: nested loop, as on Windows and the Mac.
* Wayland objects belong to the main thread. Other threads only `post()`.
* `RunLoop::runThreaded()` loops without a Wayland connection: eventfd + timers only.

## 7. Subsystem design and problem areas

### 7.1 Frame and RootView

* `Frame` = `wl_surface` + `xdg_surface` + `xdg_toplevel`. `set_title`, `set_app_id` (from the bundle), `set_min_size`,
  `set_max_size`. `ToolFrame` and `Dialog` set `set_parent` on their owner.
* The first commit is unbuffered; draw only after the first `configure`, and `ack_configure` before committing a buffer
  of the new size. Toplevel states (`maximized`, `fullscreen`, `resizing`, `activated`, `tiled_*`) feed the frame and
  the decoration drawing (inactive title bar, no rounded corners or shadow when tiled/maximized).
* `wm_capabilities` (xdg-shell v5) hides title-bar buttons the compositor won't honour.
* Close: `xdg_toplevel.close` → the normal `onClosing` veto path.
* `Frame::setBounds` keeps only the size: toplevels can't be positioned on Wayland (7.11).
* Shared `frame.cpp`/`rootview.cpp` and their hook headers stay as they are; the Wayland halves are
  `src/linux/wayland/frame_wayland.cpp`, `rootview_wayland.cpp`, with a `waylandaccess.h` like the Mac's `macaccess.h`.

### 7.2 Decorations (client-side) ⚠

GNOME means newui draws the window frame:

* A title-bar strip in the root's coordinate space (not a `SubView` the app can see; part of the frame's own
  drawing), caption buttons in the Fluent style, title text, active/inactive state.
* Pointer down on the title bar → `xdg_toplevel.move(seat, serial)`; on the border band → `resize(edge)`; double-click
  → maximize toggle; right-click → `show_window_menu`.
* Resize border: a few pixels outside or inside the visible frame. Outside needs `xdg_surface.set_window_geometry`
  to exclude the shadow/margin from the window size; start with an inside band and no shadow, add the shadow later.
* Server-side when offered: bind `zxdg_decoration_manager_v1`, request `server_side`; if granted, skip all of the above.
* Optional later: let apps draw into the title bar (like curvy's custom shell), with hit-test regions marked as
  "caption".

### 7.3 Present

* `src/linux/wayland/presentsurface_wayland.cpp`: a pool on a `memfd`, 2–3 buffers (the compositor holds one until
  `wl_buffer.release`). Format `WL_SHM_FORMAT_ARGB8888`, which is premultiplied little-endian BGRA: the same bytes as
  Blend2D's `PRGB32`, so Blend2D renders straight into the mapped buffer (`BLImage::createFromData`).
* Reusing a buffer: copy the previous frame's other dirty rects in first (buffer age), or re-render the union.
* `present(dirty)` → `wl_surface_damage_buffer` + `attach` + `commit`. Pace with `wl_surface.frame` callbacks:
  a repaint requested while a frame is pending waits for the callback (smooth live resize, no wasted frames).
* Opaque region set when the window has no transparency (a compositor optimisation).

### 7.4 Scale

* Integer: `wl_surface.preferred_buffer_scale` (wl_compositor v6), or the scale of the outputs the surface is on.
  `wl_surface.set_buffer_scale`.
* Fractional: `wp_fractional_scale_v1.preferred_scale` (in 120ths) + `wp_viewporter` destination size; buffer =
  logical size × scale, rounded.
* Either way `dpiScale` = the scale, and newui keeps working in device pixels. A scale change re-runs layout and
  allocates new buffers, like `WM_DPICHANGED`.
* GNOME's fractional scaling may be an experimental setting depending on version; test 100%, 200% and one fractional value.

### 7.5 Input: pointer

* `wl_pointer`: events arrive in groups closed by `frame`. Collect enter/motion/button/axis and dispatch on `frame`.
* Coordinates are surface-local logical units (fixed point): × scale → device pixels.
* Double-click: synthesised from time and slop (`detail::doubleClickMilliseconds/Slop` already exist as hooks).
* Capture: implicit while a button is held (Wayland gives the pressed surface all motion). Nothing else to do.
* Leave → `onMouseLeave`. The serial of the last press is kept: popups, move/resize, clipboard and drags need it.
* Scrolling: `axis_value120` (high-resolution wheel) → wheel units; `axis_source == finger` → precise pixels.
  Both go to the new `View::onScroll(…, precise)`; `axis_stop` ends a gesture. No kinetic scrolling from the
  compositor: momentum would be ours to synthesise (later, if wanted).
* Pen (`WM_POINTER*` equivalent): `zwp_tablet_v2`, Phase 3.

### 7.6 Input: keyboard ⚠

* `wl_keyboard.keymap` (fd) → xkbcommon keymap + state; `modifiers` updates the state.
* keysym → `VirtualKeyCode` table (`src/linux/wayland/keymap_wayland.cpp`), keysym → text via `xkb_state_key_get_utf8`.
* Modifiers: `kmCtrl` = Ctrl (the shortcut key, as on Windows), `kmAlt`, `kmShift`. Super is not a shortcut key.
* Dead keys and compose (no IME): `xkb_compose_table` from the user's locale.
* Repeat: RunLoop timer (6).
* Focus: `wl_keyboard.enter/leave` per surface → frame activation, `onFocus` / `onLostFocus`.
* Hotkeys: `RunLoop::dispatchHotkey()` (already shared, used by the Mac) before the focused view.

### 7.7 Input: text input and IME

* `zwp_text_input_v3` on the seat: `enable` when a `TextField`/`TextControl` takes focus, `set_cursor_rectangle`
  (surface-local) for candidate placement, `set_surrounding_text`, `commit` after each change.
* Events: `preedit_string` (with cursor range) → the composed-text path built for the Mac
  (`src/textcomposition.cpp`, shared: underlined, one undo step); `commit_string`; `delete_surrounding_text`; applied on `done`.
* Without text-input-v3 (or with an IME that only does XIM): fall back to xkb compose.

### 7.8 Text engine ⚠⚠ (largest work item)

`src/linux/text_linux.cpp`, implementing the same `TextLayoutEngine` / `TextRenderer` surface as
`win32/text_win32.cpp` and `apple/text_apple.cpp`, and passing the same `unittests/test_textlayout.cpp`:

* Itemize: SheenBidi paragraphs → runs by level; script runs; font runs (`TextFontRun`) and fallback runs (a font
  missing a character → fontconfig fallback font, cached per character/script).
* Shape each run with HarfBuzz (`hb_font_t` from the same font file/face index Blend2D loads) → glyph ids, advances,
  offsets, clusters.
* Line breaking: libunibreak break opportunities + measured widths, honouring `wordWrap`, tab stops (`tabWidth` digit
  widths), hanging whitespace; forced break inside over-long words. Same row model as the Apple engine.
* Folds: reuse the Apple engine's layout-column ↔ text-offset mapping (`LayoutSegment`/`Placeholder`); it's plain C++.
  Consider moving it to a shared file first.
* Hit-testing and caret positions from clusters (ligatures and clusters come out right), visual order for bidi;
  range rects can be several per row with bidi.
* Rendering: Blend2D `fillGlyphRun` per run with the run's font and colour, decorations from font metrics (as on the Mac).
* First cut (Phase 0, no HarfBuzz available yet): Blend2D's own shaping, single direction, like the Mac's first cut.
* Colour emoji: see 5.4.

### 7.9 Fonts

* `src/linux/fontmanager_linux.cpp` behind `fontmanager_platform.h`: enumerate with fontconfig (family, style, file,
  index; `SystemFontInfo::faceIndex` already exists for `.ttc`), load with Blend2D as on Windows.
* UI font: ask fontconfig for `sans-serif` (on GNOME: Cantarell or Adwaita Sans depending on version). A Fluent look
  might prefer a specific bundled font; decide when it's on screen.
* Fallback: `FcFontSort` for a pattern + charset, cached.

### 7.10 Styles, theme, colours

* Fluent `Themed*` (4.1 item 4). `UIColorManager` palette: Fluent light/dark, accent from the portal.
* Dark mode and accent: portal `org.freedesktop.portal.Settings`, `org.freedesktop.appearance` `color-scheme` and
  `accent-color`, plus `SettingChanged` → reload theme, `refreshThemes()`, `onThemeChanged` (the path the Mac added).
* No portal: light, fixed blue accent.

### 7.11 Screen coordinates ⚠ (Wayland has none)

Clients can't place toplevels and don't know where they are. newui's API uses screen rects in a few places
(`PopupFrame::moveTo(screenBounds)`, `ToolFrame::moveTo`, `View::localToScreen`/`screenToLocal`,
`detail::workAreaAround`, `DialogPosition`).

Rule on Wayland: **"screen" means the owning toplevel's surface coordinates** (device pixels, origin at the frame's
top-left). `localToScreen` is then exact for everything inside one toplevel, and a popup's screen rect converts back
to a positioner anchor on its parent. Consequences:

* Popups and menus work unchanged (7.12).
* `Frame::setBounds` position, `DialogPosition` and centring are ignored; dialogs use `set_parent` (+ `xdg_dialog_v1`
  modal), and the compositor centres them.
* `workAreaAround` returns the output's size (from `wl_output`/`xdg_output`) around the frame, which is only used to
  pre-flip popups; the positioner's constraint adjustment does the real work.
* Cross-toplevel coordinates (dragging a view from one frame to another by screen position) are not meaningful.

### 7.12 Popups (PopupFrame, PopupTool, CalloutTool, DropDownList, tooltips) ⚠

* `xdg_popup` on the owner's `xdg_surface`, `xdg_positioner` with anchor rect = the screen rect from 7.11, gravity
  and `constraint_adjustment` (flip, slide, resize), so the compositor keeps it on screen.
* Menus and drop-downs: `grab(seat, serial)` from the press that opened them; the compositor sends `popup_done` on an
  outside click, which replaces the Windows mouse hook and the Mac's event monitors. Keyboard focus goes to a
  grabbing popup; the `DropDownList` model already handles keys from either place.
* Nested popups (submenus): popups of popups.
* `PopupTool`/`CalloutTool`: `xdg_popup` with an ARGB buffer (transparent corners/arrow). Keyboard: grab.
* Tooltips: `xdg_popup` without grab (no input), or a subsurface; dismissed by newui.
* `xdg_popup.reposition` (v3) for a popup that resizes while open.
* `ToolFrame`: a separate `xdg_toplevel` with `set_parent`. Can't be positioned (7.11).

### 7.13 Menus

* `MenuBar`: in-window, as on Windows (`menuBarIsNative()` false).
* `ContextMenu::show()`: no native menu on Linux. New `MenuPopup` (shared C++, a `PopupFrame` with a menu view):
  items, separators, check marks, accelerators text, submenus, keyboard navigation, Fluent style. Built from the same
  `MenuItem` tree as the native menus. Could also replace owner-drawn menus elsewhere later.

### 7.14 Dialogs and modality

* `Dialog`: a toplevel with `set_parent` + `xdg_wm_dialog_v1.get_xdg_dialog` → `set_modal`. Owner disabling and
  `RunLoop::runModal` as on the other platforms.
* `showMessageBox`: a newui `Dialog` (shared, Fluent).
* File pickers: portal `org.freedesktop.portal.FileChooser` (`OpenFile`/`SaveFile`, filters, current folder,
  `multiple`, `directory`), parented to the frame with an `xdg_foreign` handle if available. Requests are async
  (`Response` signal); the blocking API waits in a nested loop. No portal → a newui-drawn file dialog (Phase 2b).
* The async dialog APIs from the Mac plan (4.8) would also suit this.

### 7.15 Clipboard and drag and drop

* `wl_data_device_manager` on the seat. Copy = `wl_data_source` with offered MIME types + `set_selection(serial)`;
  the serial must come from a recent user input event (keyboard or press), so copying only works from user actions.
* Paste: the current `wl_data_offer` lists types; `receive(mime, fd)` and read the pipe. `getText()` is synchronous in
  newui: read with a nested dispatch and a timeout (copying from our own process: answer directly without a pipe).
* MIME mapping: newui already speaks MIME; text = `text/plain;charset=utf-8`, files = `text/uri-list`, images = `image/png`.
* Delayed renderers: natural on Wayland (data is produced when `wl_data_source.send` asks).
* Middle-click paste: `zwp_primary_selection_v1`, set from text selections.
* Drag and drop: `wl_data_device.start_drag(source, origin, icon, serial)` with an icon surface; incoming `enter`/
  `motion`/`drop` → shared `drop_routing`. Actions (copy/move/ask) ↔ `DropEffect`. Virtual files: written to a temp
  directory and offered as `text/uri-list` (no file-promise mechanism).
* Async like the Mac: `startNativeDrag` completion callback on `dnd_finished`/`cancelled`.

### 7.16 GUI test automation ⚠

`automation.cpp` was Windows-only (named pipe server; the driver uses `SendInput`); the Mac added a Unix socket and
CGEvent. Path B below is done (2026-12-15, ahead of 2b, at the user's request): the socket server shared with the Mac,
the `input` command, `LinuxApp` in the driver, `examples/tests/gui/test_mvc1_gui.py`. Path A is still to do.

* App side: transport behind a small interface; Unix domain socket in `$XDG_RUNTIME_DIR` on Linux. The JSON command
  protocol stays the same, so the Python driver keeps its API.
* Input, two paths, chosen by the driver:
  * **A. Real input through GNOME:** the RemoteDesktop portal (`ConnectToEIS` + libei, or the portal's own
    `NotifyPointerMotionAbsolute`/`NotifyPointerButton`/`NotifyKeyboardKeycode`). On a desktop session it asks the user
    once (a restore token can keep the permission). Unattended: `mutter --wayland --headless --virtual-monitor WxH`
    under a private D-Bus session. The app can't report its screen position (7.11), so the app under test goes
    fullscreen on the virtual monitor (origin 0,0), or the driver locates it once.
  * **B. In-app injection:** a new `inject` command feeds synthetic pointer/key events into the RootView input path just
    below the Wayland layer. Works on any desktop while the user keeps using the mouse (the input guard isn't needed),
    deterministic, no permissions. Doesn't exercise the Wayland input code or anything that needs a real input serial
    (popup grabs, compositor dismissal, clipboard copy, drag start).
* Most tests run with B (CI and the user's desktop); an end-to-end set runs with A under headless mutter: popups,
  focus, clipboard, drag and drop.
* `automation.md` gets a Linux section (done).

### 7.17 System services

| Service                | Linux                                                                          |
|------------------------|--------------------------------------------------------------------------------|
| Bundle path            | `/proc/self/exe`; `Resources/` and `Info.json` next to it, as on Windows        |
| App identity           | `app_id` = Info.json `"identifier"` (reverse-DNS, the `.desktop` file name), else the app name (`StartupWMClass`) |
| Settings               | `$XDG_CONFIG_HOME/<company>/<app>/settings.json`; machine scope read from `/etc/xdg/<company>/<app>/` (not writable by users: machine writes fail, as for sandboxed Apple apps) |
| Special folders        | XDG base dirs and `user-dirs.dirs`                                             |
| File watcher           | inotify                                                                        |
| Environment            | `getenv`                                                                       |
| Open URL / file        | portal `OpenURI`, fallback `xdg-open`                                          |
| Activation             | `xdg_activation_v1` (raise/focus another window of ours, startup notification) |
| Cursors                | `wp_cursor_shape_v1` for standard shapes; else `libwayland-cursor` from the theme (`XCURSOR_THEME`/`SIZE`); custom cursors = our own buffer on the pointer's cursor surface |
| Packaging              | `.desktop` file + icons (Phase 3); Flatpak later, which the portals already suit |

### 7.18 GPU presenting and GPU content (Vulkan) ⚠

Why: apps that render on the GPU (3D views, video, GPU canvases), the same reason the DXGI path exists on Windows,
and the GPU Blend2D fork (Direct3D on Windows today), whose Linux backend would be Vulkan.

**Vulkan over OpenGL ES:** the long-term API on Linux, the same on Mesa and NVIDIA (NVIDIA's Wayland EGL path has
historically been the weak one), close to D3D12 and to compute-based rendering, and portable to the Mac through MoltenVK
if a native Metal backend isn't wanted. One shader source: HLSL compiled by DXC to DXIL (Direct3D) and SPIR-V (Vulkan);
SPIRV-Cross → MSL if Metal is ever needed. Windows keeps Direct3D (WARP fallback, Remote Desktop, driver coverage).

**Present backend (`PresentBackend::Vulkan`, falls back to `Shm`):**

* `VkSurfaceKHR` from the frame's `wl_surface` (`VK_KHR_wayland_surface`), swapchain FIFO (or MAILBOX for lower
  latency). Mesa's WSI does the frame-callback pacing.
* Persistent render target: swapchain images are undefined after a present, and RootView repaints only the dirty rect
  into a buffer it expects to keep. Same answer as `DxgiPresentSurface`: a persistent texture is the render target,
  copied into the acquired swapchain image each frame.
* Damage: `VK_KHR_incremental_present` → `wl_surface.damage_buffer` (the dirty rects that `Present1` rejected on
  `FLIP_DISCARD`).
* Fractional scale through `wp_viewporter` works on a Vulkan surface as on a shared-memory one. The newui-drawn
  decorations are part of the same frame.
* Falls back on its own, like `DxgiPresentSurface`: no Vulkan loader (volk), no suitable device, surface or swapchain
  creation failing, an unrecoverable device loss. A recoverable loss rebuilds and re-uploads.
* With CPU Blend2D, Vulkan presenting only moves the upload from the compositor into our process (staging buffer →
  texture). It pays off once the fork renders on the GPU directly into the persistent texture. Measure before making it
  the default.

**GPU content in a view (two shapes):**

1. **Subsurface per GPU view** (the Wayland version of the `swapchain2` spike's child-HWND swap chain): the view owns a
   `wl_subsurface` with its own `VkSurfaceKHR`/swapchain, positioned in the parent's coordinates (synchronized mode
   during resize, desynchronized while animating), rendering on its own thread if wanted. Works while the main UI is
   still on shared memory. Limits: fixed stacking relative to the main surface, so newui can't draw over it except
   through another subsurface; clipping by a scrolling parent needs `wp_viewporter` source cropping; popups over it are
   fine (they're separate surfaces).
2. **Composited inside newui** (once the whole UI is on the GPU through the fork): the view renders into a texture that
   newui draws into the frame. Clipping, overlays and z-order behave like any other view. Likely the end state.

**Shared-code impact (affects Windows first):** `PresentSurface` hands out a CPU `BLImage&` and `present(dirty)`. A GPU
Blend2D renders into a GPU resource, so `image()` becomes a render-target abstraction on every platform. Design it with
the fork's Windows backend; Linux follows. The subsurface route (1) doesn't need that change and can come earlier.

### 7.19 Unit tests

* Phase 0: the Mac's test list, minus Apple-only files, plus Linux-only files where needed (runloop, text layout,
  fontmanager). Must run headless (no `WAYLAND_DISPLAY`): anything needing a window skips.
* Phase 1+: window tests under headless mutter in CI, like `test_popup_macos.mm`.

## 8. Phased roadmap

| Phase | Deliverable | Exit criteria |
|-------|-------------|---------------|
| 0 | Headless Linux build: 4.1 shared changes, CMake branch, reflectgen on Linux, `src/common` stubs, Linux RunLoop, fontconfig FontManager, first-cut text engine (Blend2D shaping), XDG paths, bundle, inotify | `libnewui.a` builds with GCC and Clang; `newui_tests` passes headless; Windows and Mac still build and pass |
| 1 | First Wayland window: connection/registry/seat, toplevel, shm present with frame pacing, CSD (move, resize, caption buttons, maximize), integer + fractional scale, pointer, keyboard + xkb + repeat, cursors, close/quit | `example1`, `layout1`, `animation1` run on GNOME; live resize smooth; typing works with a non-US layout and dead keys; 100% and 200% scale |
| 2a | Popups (`DropDownList`, `PopupTool`, `CalloutTool`, tooltips), `MenuPopup` context menus, `ToolFrame`, dialogs + modality, message boxes, portal file chooser, clipboard (+ primary), hotkeys, portal appearance (dark/accent) | `mvc1`, `controls1`, `themes1`, `dialogs1`, `command1` behave as on Windows |
| 2b | HarfBuzz + SheenBidi + libunibreak text engine, font fallback, text-input-v3 (IME), drag and drop, newui file dialog fallback (automation socket + in-app injection: done early, in 2a) | the text tests pass; Arabic/Hebrew and CJK hand test; an IME (ibus) works; `dragdrop1` works with Files |
| 3 | Polish: tablet (pen), pinch/swipe gestures, xdg-activation, colour emoji decision (FreeType?), `.desktop`/icons, headless-mutter end-to-end tests with real input, KDE/sway smoke test | curvy runs on Linux (for now the sketch demo, `demos/sketch`, stands in: curvy is another repository) |
| G1 | GPU views via subsurface: volk + Vulkan-Headers, a view that owns a `wl_subsurface` + swapchain, resize in synchronized mode, scroll clipping with viewporter (can start any time after Phase 1) | a Linux counterpart of `swapchain2`: an animated Vulkan view inside a newui window, smooth through live resize |
| G2 | `PresentBackend::Vulkan` with shared-memory fallback, timed with the fork's Linux backend and the shared `PresentSurface` render-target change | the fork renders a whole window on the GPU on GNOME; falls back cleanly with no Vulkan device; measured against shared memory |

## 9. Top risks

1. **Text engine** (7.8): the largest piece, and bidi/complex scripts are easy to get subtly wrong. Mitigated by the
   shared `test_textlayout.cpp` and by mirroring the Core Text engine's structure.
2. **Decorations** (7.2): GNOME requires them from day one; a half-working title bar makes everything feel broken.
3. **No screen coordinates** (7.11): any shared code that assumes global positions shows up here first.
4. **Run loop** (6): the prepare-read/dispatch protocol and frame pacing; mistakes mean hangs or stutter.
5. **Serial-gated operations** (7.12, 7.15): popups, copy and drag need a fresh input serial; triggering them from a
   timer or a test without real input silently does nothing.
6. **Protocol availability by GNOME version** (5.2): check each optional protocol; every one needs a fallback.
7. **Colour emoji and font rendering** (5.4): may force FreeType in.
8. **Automation** (7.16): real input needs permission or a headless compositor; in-app injection can't cover everything.
9. **GPU presenting** (7.18): the `PresentSurface` render-target change touches every platform, and GPU views in
   subsurfaces have stacking and clipping limits that app code can run into.

## 10. Open questions

* Test machine: Fedora Workstation on the 2012 Mac Pro (section 12). Record its GNOME version once installed: it decides
  fractional-scale, cursor-shape and xdg-dialog support.
* When to replace the GTX 970 with an AMD card (section 12).
* ~~UI font for the Fluent look on Linux: system `sans-serif` or a bundled font.~~ Decided 2026-12-15: Selawik, bundled
  (`3rdparty/selawik`), for Segoe UI's metrics; GNOME's text-scaling factor on top later.
* Should the in-window title bar be customisable by apps from Phase 1 (curvy's shell), or later?
* ~~Colour emoji: accept monochrome/missing, or FreeType for emoji only.~~ Decided 2026-12-17: neither; HarfBuzz paint
  drawn with Blend2D (`src/linux/colorglyphs_linux.cpp`), COLR v0/v1 and CBDT/sbix.
* GPU Blend2D fork: D3D11 or D3D12, compute-based or not, and what it renders into (a `BLImage`/`BLContext` on a GPU
  texture, or its own target type). Decides the shape of `PresentSurface::image()` on every platform.
* Mac GPU backend: MoltenVK (reuse the Vulkan backend) or native Metal.

## 11. Working method

Same as the Mac port (see [macport-handoff.md](macport-handoff.md)): Claude doesn't commit or push; changes are left in
the working tree. Shared-code changes need a Windows build (user) and a Mac build after each step. Claude runs inside the Linux
environment (section 12) and builds and tests there; you do the hand tests on GNOME. Say what was and wasn't verified.

Screenshots: when a step changes what the examples look like (a new window feature, an example that runs for the first
time, a new phase), take a screenshot of the affected apps and save it to `docs/screenshots/` as
`wayland-<app>.png`, replacing the older one. Under WSLg, Claude can capture the real window from the Windows desktop with
PowerShell (find the window by title, copy its screen rectangle, crop off the transparent resize margin). On the GNOME
machine, use GNOME's screenshot tool or `gnome-screenshot -w`.

## 12. Development setup (driven from Windows)

The Windows 11 PC stays the main machine. Linux runs beside it in two places. Claude runs inside the Linux
environment, so it can build and run the tests itself, as on the Mac. You do the hand tests at the GNOME desktop.

| Stage | Phases | Environment | Why |
|-------|--------|-------------|-----|
| A | 0 | WSL 2 (Ubuntu), on the Windows PC | headless build and unit tests; nothing to see yet |
| B | 1–3, G1, G2 | Fedora Workstation (GNOME, Wayland) natively on the Mac Pro (2012, MacPro5,1, GeForce GTX 970, 24–32 GB) | the real target desktop on a real GPU: hand tests, headless-mutter tests, Vulkan |

A Fedora VM in VMware Workstation Pro on the Windows PC (B′ below) is the fallback if the Mac Pro is unavailable.

### A. WSL 2 for Phase 0

On Windows (PowerShell as administrator):

```
wsl --install -d Ubuntu-24.04
```

Inside Ubuntu:

```
sudo apt update
sudo apt install build-essential clang libclang-dev cmake ninja-build pkg-config git gdb python3-venv \
    libfontconfig-dev libwayland-dev wayland-protocols libxkbcommon-dev libsystemd-dev \
    libvulkan-dev vulkan-tools vulkan-validationlayers mesa-vulkan-drivers
```

(The Wayland, xkbcommon and Vulkan packages aren't needed until later, but cost nothing now.) Then:

* Clone into the Linux filesystem (`~/code/newui`), not under `/mnt/c`: it's many times faster, and Windows tools can
  still open it as `\\wsl$\Ubuntu-24.04\home\<you>\code\newui`.
* Install Claude Code inside WSL and run it from the repo there.
* Editing: Visual Studio's "Linux and embedded development with C++" workload opens the CMake project in WSL directly
  (build and debug with gdb from the VS UI), or VS Code with the WSL extension.

WSLg can show a Wayland window, but it isn't GNOME (a Weston-based compositor shown through RDP, with limited protocol
support), so don't use it to judge Phase 1 and later.

### B. The Mac Pro (2012) as the Linux machine

**Hardware notes**

* CPU: Westmere Xeons, 6–12 cores: fine for builds. No AVX, so Blend2D's JIT uses its SSE paths: slower than a
  modern CPU, which makes it a useful low-end performance check.
* Disk: a whole drive for Linux: the drive that holds only Windows 10, or a spare (not the macOS drive, and not a drive
  shared with macOS). A hard drive is fine; with 24-32 GB of RAM, builds run from the page cache after the first one.
  Expect slow boots, cold builds and first app launches, and time performance tests with a warm cache. A SATA SSD is
  an optional later upgrade. Find the drives with `diskutil list` in macOS. While installing Fedora, pull every other
  drive's sled, so neither the wrong disk nor the macOS drive can be touched; choose that one disk and delete everything
  on it. Windows 10 is dropped (unsupported); macOS stays for firmware updates and rescue.
* This machine's drives: 1 TB Seagate ST1000DM003 = macOS (`Macintosh HD`, `Models`); 3 TB Toshiba HDWD130 = data
  (`data`, `foobar`); 2 TB Seagate ST2000DM008 = Windows 10 only (`BOOTCAMP`) → wiped for Fedora (back up first, and
  check `diskutil list` shows nothing else on it). The ST2000DM008 is a shingled (SMR) drive: long write bursts, like
  big updates, can be slow at times.
* Display: a 1920×1080 Samsung SyncMaster, so GNOME runs at 100%. 200% and fractional scales can still be set in
  Settings → Displays for testing; a real high-DPI screen would need another monitor.
* Boot screen: the GTX 970 is a Mac-flashed card, so the boot picker (hold Option) and the Fedora installer display
  work natively; no OpenCore needed. Fedora is reported to install fine on the 5,1.
* Mac-flashed NVIDIA cards have occasionally behaved differently from the PC version under NVIDIA's Linux driver (an old
  report: a Mac-ROM GTX 680 gave a black login screen with the 390/396 drivers, while nouveau worked). The installer and
  first boot use nouveau, so a working desktop comes first; if the 580 driver then shows a black screen, check kernel
  modesetting for the NVIDIA driver, try another output, read `journalctl -b` over SSH, and fall back to nouveau until
  the AMD swap.
* Power and noise: higher than a modern machine, even idle.

**GPU: GeForce GTX 970 (Maxwell)**

* Driver: NVIDIA's 580 branch is the last to support Maxwell, Pascal and Volta. It gets security-only updates
  (quarterly, through 2028), so no new Vulkan features, and it will fall gradually further behind Fedora's kernel,
  Mesa and GNOME. Install the 580 legacy driver from RPM Fusion (not the current branch, which no longer sees the card).
* Open-source alternative (nouveau + NVK): conformant Vulkan 1.3 on Maxwell, but stuck at boot clocks. Useful to check
  correctness against a second Vulkan driver, not for performance.
* NVIDIA proprietary on Wayland is a configuration many users run, so it's a valuable test target while it lasts.
* Planned swap: a cheap AMD card (an RX 580 is a well-trodden choice in these machines; an RX 6600 class card works with
  power-cable adapters) when the NVIDIA driver starts getting in the way or G1/G2 need current Vulkan features. AMD
  uses Mesa's RADV, which keeps getting updates, and Mesa (AMD/Intel) is what most Linux desktops run.

**Software**

* Fedora Workstation (current GNOME and Mesa, Wayland by default, little vendor customisation).
* Packages:

  ```
  sudo dnf install gcc-c++ clang clang-devel cmake ninja-build pkgconf-pkg-config git gdb python3 \
      fontconfig-devel wayland-devel wayland-protocols-devel libxkbcommon-devel systemd-devel \
      vulkan-loader-devel vulkan-headers vulkan-tools vulkan-validation-layers mesa-vulkan-drivers \
      openssh-server
  sudo systemctl enable --now sshd
  ```

  Plus RPM Fusion and its NVIDIA 580 legacy driver package (check the current package name on RPM Fusion's NVIDIA
  page). `vulkaninfo --summary` afterwards should list the GTX 970 (and lavapipe as a CPU device).
* GNOME, mutter and the GNOME portal backend come with Fedora Workstation. For text and input testing: GNOME Settings →
  Keyboard (add a second layout, e.g. German, for dead keys) and an input method (`ibus` is installed; add Japanese
  or Chinese in the same settings page). Scale: Settings → Displays (100%, 200%, fractional where offered).
* DXC for the fork's shaders: the Linux binaries from DXC's GitHub releases (or the Vulkan SDK).

**Working from Windows**

* Windows 11 has an OpenSSH client built in: `ssh` into the Mac Pro (set up key login). Visual Studio's Linux workload
  or VS Code Remote-SSH can build and debug there over SSH.
* Claude Code runs on the Mac Pro (in an SSH session or its own terminal), and builds and tests there.
* Hand tests happen at the Mac Pro's own screen and keyboard (or through GNOME's built-in Remote Desktop, Settings →
  System → Remote Desktop, from Windows' Remote Desktop client: fine for looking, not for judging smoothness or
  input latency).

### B′. Fallback: Fedora VM on the Windows PC

* VMware Workstation Pro (free for any use since late 2024; download needs a Broadcom account), "Accelerate 3D
  graphics" on: the guest gets OpenGL 4.3 through Mesa's `svga` driver. With WSL 2 installed, VMware runs on top of the
  Windows hypervisor; it works, a little slower. Hyper-V has no 3D for Linux guests.
* Same Fedora packages as B (without the NVIDIA driver). 4+ cores, 8 GB+, 60 GB disk.
* Vulkan in the VM is only `lavapipe` (CPU): enough to run the code paths and the validation layers, not for real GPU
  behaviour. No Windows VM hands a real GPU to a Linux guest in a usable way.

### Repo notes

* `.gitattributes` covers `*.txt`, `*.h`, `*.cpp`. Add `*.py`, `*.sh`, `*.cmake`, `*.xml`, `*.md` with `eol=lf`: a
  checkout made on Windows and copied over would otherwise give CRLF scripts that fail on Linux. (A clone made on Linux
  is fine either way.)
* Every build bumps `VERSION.state`, as on the Mac: `git checkout VERSION.state` after builds, or keep one machine
  responsible for it.
* Shared-code steps still need a Windows build (yours) and a Mac build; the Linux machine is a third checkout of the
  same branch.
