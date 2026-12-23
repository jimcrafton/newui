# Logical units: design note

Status: proposal (2026-12-15). Not started. Meant to be implemented on its own branch off `main`, separate from the
platform ports: it changes the shared core and every backend.

## 1. The problem

newui's coordinates are device pixels everywhere: `View::bounds()`, layout, font sizes, style metrics, mouse
positions, the RootView's image. That is Win32's model, and the Windows backend is per-monitor DPI aware
(`SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2)`), so it gets device pixels. The Mac backend sizes views in
backing pixels, and the Wayland backend multiplies by the buffer scale. All three agree.

The cost is that every size written as a number means pixels. At 200% an app's `setDesiredSize(…, 24)`, the 12px UI
font (on Linux and the Mac; Windows' UI font does follow the system DPI), `Font::kControlPadding`, the Fluent styles'
radii and insets, and layout spacing all come out half as big on screen. Seen on Linux with `NEWUI_SCALE=2`
(`docs/linuxport-handoff.md`, Phase 1 step 3); the same holds on a 200% Windows display or a Retina Mac.

`DisplayValue` / `DisplayMetrics` (`include/newui/displayunit.h`) solves this one value at a time: a `Dip` or `Dlu`
value resolves to pixels against the window's metrics. It works on every backend today, but nothing in `src/` or
`examples/` uses it yet, and fixing scaling that way means converting every literal at every call site. Any one missed
stays half-size.

## 2. The proposal

Make the unit of the whole View model a **logical unit**: 1/96 inch at the display's scale, what Windows calls a DIP,
the Mac a point, and Wayland a surface unit. Bounds, layout, fonts, styles, mouse positions, scroll offsets and
`Overlay` all stay in logical units. Only the RootView, at the boundary with the platform, knows the scale:

* its image is allocated at `ceil(logical size × scale)` device pixels;
* `paintTree()` starts with `ctx.scale(scale)`, so everything below it draws in logical units;
* input from the platform is divided by the scale before it reaches `mouseDown` and the rest;
* dirty rects are kept in logical units and converted to device pixels (rounded outward) when presenting.

Existing code keeps working unchanged and becomes the right size at every scale: "24" means 24 logical units.
This is how AppKit, WinUI, GTK 4, Qt 6 and Flutter work.

`DisplayMetrics::dpiScale()` remains the window's scale, for code that needs device pixels. `DisplayValue` keeps:

* `Dip`: now the identity (a logical unit *is* a DIP);
* `Dlu`: font-relative sizes, which is what it is really for (classic dialog layout);
* `Px`: real device pixels, resolved as `value / dpiScale` logical units (a 1-device-pixel hairline at any scale).

## 3. What has to change

### 3.1 Shared core

* **RootView** (`src/rootview.cpp`): image size, the root `ctx.scale()`, dirty-rect conversion in `repaint()` /
  `presentRepaintedBuffer()`, `resizeImageBuffer()`, the input entry points, `verifyPrunedRepaint()` (compares device
  pixels), `refreshDisplayMetrics()` (a scale change now resizes the image but leaves bounds alone: no relayout
  unless fonts change).
* **Clipping at fractional scales.** `paintTree()` and `View::paintChildren()` clip to whole-pixel rects on purpose: a
  clip with fractional edges hits a Blend2D JIT bug (`is_rect_fill()` assertion; comment in `RootView::paintTree`).
  Under a 1.25× or 1.5× transform, logical clip rects map to fractional device edges. Clips must be snapped to device
  pixels (convert to device, round outward or to nearest, convert back), in one helper used everywhere a clip is set.
  The same applies to the pruning region.
* **Pixel snapping for crisp lines.** 1-unit borders at 1.5× land across pixel boundaries and blur. Styles that draw
  hairlines (Fluent borders, focus rings, separators, the checkbox border) need a snap helper:
  `snap(rect, metrics)` that rounds edges to device pixels in logical coordinates. Integer scales need nothing.
* **Text.** Font sizes become logical (12 = 12 DIPs = 9pt at 100%). Shaping and metrics can stay in logical units,
  but rasterization must happen at device resolution:
  * Linux (`text_linux.cpp`, Blend2D `fill_glyph_run`): the transform handles it, though outlines are then unhinted
    at the device size. Acceptable (Linux is unhinted already), or create the `BLFont` at `size × scale` and draw with
    an inverse-scaled transform.
  * Windows (`text_win32.cpp`): DirectWrite draws into a WIC bitmap of the text area's size, then it is blitted. The
    bitmap must be `size × scale` with the D2D render target's DPI set to `96 × scale`, blitted with the transform
    removed. The ClearType ("opaque") path requires a whole-pixel translation: check the *device* origin
    (`final_transform()` with scale), not the logical one.
  * Mac (`text_apple.cpp`): the CGBitmapContext is sized `width × height`; it must be `× scale` with
    `CGContextScaleCTM(scale)`, and blitted 1:1 in device space.
* **Images and icons.** A `BLImage` drawn at logical size is stretched by the scale. Icon/image APIs need a device-scale
  variant (an @2x asset, or an SVG rendered at device size). The SVG path (svgandme) can render at device size
  directly.
* **Caret, selection, hit-testing in text**: already logical if the layout engine is; check the places that round to
  whole pixels (caret x) round in device space.
* **Layout code that rounds** (`std::floor`/`std::round` on positions in FlexLayout, ScrollView, list rows) is
  rounding logical units. Mostly harmless at integer scales; at fractional scales prefer rounding in device space or
  leave unrounded and let clipping snap.
* **Reflection / `.newui` files**: stored numbers are pixels today. Under logical units they become logical, which is
  what a designer means anyway. Old files read the same numbers, so at 100% nothing changes. `DisplayValue`'s "no
  suffix = Px" rule must change to "no suffix = logical" (or files keep meaning device pixels, which would be wrong at
  every other scale). Note it in the format's version.
* **GPU content** (the Direct3D / Vulkan / Metal views of the GPU plan): they render in device pixels into their own
  targets; they get their logical bounds × scale and the scale itself.
* **Tests** that check pixel positions in an image render at scale 1 and keep passing. Add tests at 2× and 1.5×
  (RootView rendering into a known image, clip snapping, `DisplayValue::Px`).

### 3.2 Windows

* Window messages carry device pixels. `WM_MOUSEMOVE` and the rest: divide by `GetDpiForWindow / 96` before the
  RootView. `WM_SIZE`: client size in device pixels → logical bounds. `WM_DPICHANGED`: new scale, image reallocated,
  bounds unchanged (the suggested rect is already handled).
* Child HWNDs (`applyNativeBounds`), popups and tool windows are positioned with logical × scale.
* Screen coordinates (`localToScreen` / `screenToLocal`) stay device pixels in the API, or become logical with a
  documented per-monitor scale. Device pixels are safer, since monitors have different scales; decide and document.
* `FontManager::getSystemFont` returns sizes scaled to the system DPI (`SPI_GETNONCLIENTMETRICS`). Under logical units
  it must return DIPs: divide by `GetDpiForSystem()/96`, or use `SystemParametersInfoForDpi(…, 96)`.
* Native theme parts (uxtheme `DrawThemeBackground` in the Themed* styles) draw into a DC in device pixels: render at
  device size and blit without the transform, like text.

### 3.3 macOS / iOS

* Views are sized in backing pixels today (`pixelSize`). Switch to points: bounds = the NSView's frame size in points,
  image = points × `backingScaleFactor`. `viewDidChangeBackingProperties` reallocates the image only.
* Mouse events: AppKit gives points already, so stop multiplying.
* `coreTextUiSize` returns points, which are already logical: the Mac UI font becomes the right size at Retina
  without change.

### 3.4 Linux / Wayland

Least work: the backend already works in logical units internally (`WaylandWindow` keeps the logical size and
converts with `px()`). Frame bounds, client size and pointer positions are passed as logical instead of `× scale`;
`WaylandPresentSurface` gets an image of `px()` size. The decorations already draw at device scale.
`NEWUI_SCALE` keeps working.

## 4. Order of work

1. Shared core at scale 1: RootView owns a scale (always 1 so far), the input division, dirty-rect conversion and the
   clip/snap helpers. Nothing visible changes; every test passes.
2. Text at device resolution on all three platforms (behind the scale; still 1).
3. Turn on real scales, one platform at a time: Linux first (simplest, `NEWUI_SCALE` to test without a high-DPI
   screen), then the Mac (Retina is common), then Windows (most native pieces: HWNDs, uxtheme, ClearType).
4. Fractional scales: snapping, hairlines, clip snapping tests at 1.25 / 1.5 / 1.75.
5. `DisplayValue` semantics, `.newui` file meaning, docs.

## 5. Risks and open questions

* **Fractional-scale crispness** is the hard part (every toolkit struggles here). Snapping helpers must be used by the
  styles that draw hairlines; text and images handled at device resolution.
* **Blend2D clip bug** with fractional edges: all clips must go through the snapping helper, or the bug returns.
* **Screen coordinates across monitors** with different scales: keep the public screen API in device pixels?
* **ClearType** on Windows depends on whole-device-pixel text origins; logical positions at 1.25× aren't, so text
  positions should be snapped in device space before drawing.
* **Third-party code** that draws with raw device-pixel assumptions into a `BLContext` (custom `paint()` overrides in
  apps) keeps working but at logical size, which is usually what the author meant.
* Is there any code that must stay in device pixels and would be wrong in logical units? Known so far: theme part
  sizes from `ThemeData` (`partSize`, in pixels at 96 DPI, so effectively logical already), GPU targets, screenshots
  and automation (`automation_macos.mm` already reads `backingScaleFactor`).
