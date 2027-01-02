<h1 align="center">newui</h1>

<p align="center">
  <b>A from-scratch C++17 UI framework with Blend2D rendering, declarative <code>.newui</code> layouts, and built-in GUI automation.</b><br>
  No Qt. No GTK. No Electron. Just a fast native app framework.
</p>

<p align="center">
  <img src="docs/screenshots/hero.png" alt="sketch, manyrows and curvy running on newui" width="900">
</p>

---

## What it can do

newui began as an experiment, and it now runs a full vector editor, a spreadsheet that holds a million rows, a node-based illustration tool and a code editor. The screenshots below come from real apps built on it.

### sketch: a vector illustration app

<p align="center">
  <img src="docs/screenshots/sketch_sc1.png" alt="sketch main window" width="880">
</p>

`demos/sketch` is a desktop vector editor that uses SVG as its native file format. It has:

- **Artboards, layers, groups, symbols and clipping**, with an appearance stack on each object (several fills, strokes and effects, each with its own opacity and blend mode)
- **Pen, pencil, shape, text, cut, transform and artboard tools**, plus snapping, guides and custom SVG cursors
- **Text on a path, warped text, and text to outlines**
- **Brushes, embedded images, and bitmap tracing**
- **Color in RGB, CMYK, Gray and HSB**, with CMYK kept as authored, swatches, and linear and radial gradients edited in a gradient bar
- **SVG read and write, raster export through Blend2D, and PDF export with CMYK operators**
- **Undo and redo for every edit**, clipboard support in several formats, and command-line export (`sketch.exe file.svg --export ...`)

<p align="center">
  <img src="docs/screenshots/sketch_sc2.png" alt="sketch screenshot 2" width="880">
</p>

**newui features it uses:** `.newui` layouts loaded through `Bundle`, reflected custom views (`CanvasView`, `GradientBar`, `SwatchGrid`, `PagePreview`), `Document`/`DocumentController`, `UndoStack`, `Action` and `CommandTable`, `Toolbar`, `ClipboardManager`, `Dialog`, `ListView`, and the GUI automation layer, which its Python tests use.

### manyrows: a spreadsheet with a million rows

<p align="center">
  <img src="docs/screenshots/manyrows_sc1.png" alt="manyrows showing 1,000,000 rows" width="880">
</p>

`demos/manyrows` is a spreadsheet-style table that holds **1,000,000 rows with about 10 typed columns** (int, double, string, date). It still starts almost instantly and keeps memory use small:

- **Rows are generated lazily** from a seeded function, and an edit overlay stores the cells you change
- **Sort and filter rearrange an index permutation**, so the row data never moves
- **Only the visible cells are painted**. Cell items are pooled and their text layout is cached. The target is a full repaint of the visible window in under 8 ms in a Release build.
- **Cell, range, row and column selection**, in-place editing, keyboard navigation, fill-down, column resizing, TSV clipboard, and undo and redo that stores only the changes
- **CSV, XLS and XLSX import and export**. The XLS and XLSX readers and writers are written from scratch, including the compound-file, zip and XML layers.
- **A live status bar** that shows the last, smoothed and worst render times, the visible range, selection count, sum and average, and the total number of rows

<p align="center">
  <img src="docs/screenshots/manyrows_sc2.png" alt="manyrows screenshot 2" width="880">
</p>

`manyrows_lite` is the same engine without any file I/O: a bare table over a million generated rows, which makes a good minimal example.

## Built with newui

### [curvy](https://github.com/jimcrafton/curvy/tree/v2)

<p align="center">
  <img src="docs/screenshots/curvy_sc1.png" alt="curvy main window" width="880">
</p>

<table>
  <tr>
    <td><img src="docs/screenshots/curvy_sc2.png" alt="curvy screenshot 2"></td>
    <td><img src="docs/screenshots/curvy_sc3.png" alt="curvy screenshot 3"></td>
    <td><img src="docs/screenshots/curvy_sc4.png" alt="curvy screenshot 4"></td>
  </tr>
</table>

curvy is a vector illustration tool with a node-based architecture under the hood, in the spirit of Houdini. Its nodes use AsmJit to get the most out of the CPU. Every part of curvy's UI is newui: the shell, ring menus, and the hold-key scrubbing HUD. Its Python test scripts drive the app through the same automation hooks that newui ships.

### [cpp_codetools](https://github.com/jimcrafton/cpp_codetools)

<p align="center">
  <img src="docs/screenshots/codetools_sc1.png" alt="cpp_codetools" width="880">
</p>

<table>
  <tr>
    <td><img src="docs/screenshots/codetools_sc2.png" alt="cpp_codetools screenshot 2"></td>
    <td><img src="docs/screenshots/codetools_sc3.png" alt="cpp_codetools screenshot 3"></td>
    <td><img src="docs/screenshots/codetools_sc4.png" alt="cpp_codetools screenshot 4"></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/codetools_sc5.png" alt="cpp_codetools screenshot 5"></td>
    <td><img src="docs/screenshots/codetools_sc6.png" alt="cpp_codetools screenshot 6"></td>
    <td><img src="docs/screenshots/codetools_sc7.png" alt="cpp_codetools screenshot 7"></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/codetools_sc8.png" alt="cpp_codetools screenshot 8"></td>
    <td><img src="docs/screenshots/codetools_sc9.png" alt="cpp_codetools screenshot 9"></td>
    <td><img src="docs/screenshots/codetools_sc10.png" alt="cpp_codetools screenshot 10"></td>
  </tr>
</table>

cpp_codetools is a set of native C++ development tools that runs inside Visual Studio as an extension. A small C# VSIX hosts the editor panes, and everything inside them is native newui. Its dialogs and panels are written as `.newui` layouts (find bar, go to line, explorer, debug launch and attach, color editor).

- **C++ editor**: syntax highlighting from its own lexers for C++, CMake and JSON5, plus a minimap, a document outline, document tabs and find/replace
- **Code intelligence**: parsing through libclang, symbol outlines, diagnostics, a project index built from compile flags, include analysis with an include-graph view, and code generation
- **Project and debugging**: a project explorer and debugger panels, backed by a debugger service that also has an MCP server
- **Visual designer**: a view designer with a toolbox, a property grid, a menu designer and color and gradient editors
- **GUI tests**: `guitest/` drives the editor with real mouse and keyboard input through newui's automation pipe

---

## Framework highlights

| | |
|---|---|
| **Rendering** | Every pixel is drawn by [Blend2D](https://blend2d.com), with JIT-compiled pipelines through AsmJit. Frames reach the screen through a pluggable present surface: GDI, or a Direct3D 11 / DXGI flip-model swap chain. See [Rendering pipeline](#rendering-pipeline). Controls take their look from themes in `Resources/Themes` (Fluent-style). |
| **Declarative UI** | Layouts are written in JSON5 `.newui` files and loaded with `Bundle`. Your own views can be named in them through generated reflection (`tools/reflectgen`). |
| **Component ownership** | An ownership model like Delphi's `TComponent`: an owner destroys what it owns, and close order and queued work follow defined rules. |
| **Data binding** | Control properties bind to data sources, with converters, validation rules and form-level groups, all of which can be declared in `.newui` files. |
| **Persisted settings** | Reflected properties are saved to per-user or machine-wide JSON5 files and restored on the next run. |
| **GUI automation** | `newui_automation`, an opt-in library, exposes named views over a local named pipe, so test scripts can read state and send real input. See [automation.md](automation.md). |
| **App infrastructure** | `Document`/`DocumentController`, `UndoStack`, `Action`/`CommandTable`, `ClipboardManager`, `Dialog`, `Toolbar`, `ListView`, `TableController` and more. |

## Rendering pipeline

newui renders on the CPU with Blend2D and repaints only the parts that changed. Each top-level window has a `RootView` that owns an `XRGB32` back buffer. A `PresentSurface` gets that buffer onto the screen, using either GDI or a DXGI swap chain.

### From invalidation to pixels

Views report the areas that need repainting, and newui merges them into one dirty rect. The repaint happens once, when the run loop goes idle, so a burst of changes costs a single paint and a single present.

```mermaid
flowchart LR
    A["view.markDirty(rect)"] --> B["RootView unions rect<br/>into dirtyRect_"]
    B --> C{"repaint already<br/>scheduled?"}
    C -- no --> D["RunLoop::postIdle()"]
    C -- yes --> E(("wait"))
    D --> F["repaint()"]
    F --> G["clear dirty region<br/>(BLContext, clipped)"]
    G --> H["onRedrawNeeded<br/>(content drawn beneath the tree)"]
    H --> I["paintTree()<br/>style → paint → children → overlay"]
    I --> J["surface_->present(dirtyRect_)"]
```

`paintTree()` clips its `BLContext` to the dirty region, so views outside it cost almost nothing. The layers are painted from bottom to top:

```mermaid
flowchart BT
    L1["cleared dirty region"] --> L2["onRedrawNeeded listeners<br/>(custom / external content)"]
    L2 --> L3["RootView style + paint"]
    L3 --> L4["child views, in z-order"]
    L4 --> L5["overlay (always on top)"]
```

### The DXGI swap chain

`DxgiPresentSurface` keeps Blend2D's CPU rendering but sends the result through Direct3D 11 and a flip-model swap chain, the same presentation path games and GPU apps use. Each present uploads only the dirty rect to a GPU texture whose layout matches Blend2D's `XRGB32`/`PRGB32` byte for byte, so no conversion is needed.

```mermaid
flowchart LR
    subgraph CPU["CPU / system memory"]
        IMG["BLImage<br/>XRGB32 back buffer"]
    end
    subgraph GPU["GPU (D3D11)"]
        TEX["ID3D11Texture2D<br/>B8G8R8A8_UNORM"]
        SC["IDXGISwapChain1<br/>FLIP_DISCARD · 2 buffers"]
    end
    IMG -- "UpdateSubresource<br/>(dirty box only)" --> TEX
    TEX -- "CopyResource" --> SC
    SC -- "Present1" --> DWM["DWM compositor"]
```

How it's set up:

- **Device**: `D3D11CreateDevice` on the hardware adapter (feature level 11_0, falling back to 10_x), with BGRA support turned on
- **Swap chain**: `CreateSwapChainForHwnd` with `B8G8R8A8_UNORM`, two buffers, `DXGI_SWAP_EFFECT_FLIP_DISCARD`, `DXGI_SCALING_NONE`, and DXGI's own window-message handling (Alt+Enter and so on) turned off
- **Uploads**: only the dirty rect is uploaded, snapped outward to whole pixels. A full upload happens after a resize or a device rebuild.
- **Full copy to the back buffer**: flip-discard leaves back-buffer contents undefined, so the whole texture is copied into the buffer before every `Present1`
- **Resizing**: `ResizeBuffers` resizes in place. If that fails, the device and swap chain are rebuilt from scratch.
- **WM_PAINT**: does nothing on the DXGI path. DWM keeps showing the last frame presented, and drawing with GDI into a flip-model window would flicker.

### Choosing a backend, and falling back

GDI is the default. To opt in to DXGI, set an environment variable or make one API call:

```cpp
newui::setDefaultPresentBackend(newui::PresentBackend::Dxgi);
```

```sh
set NEWUI_PRESENT=dxgi
```

If DXGI can't do the job, the surface falls back to GDI without the app noticing. It copies the current pixels across, so no frame is lost.

```mermaid
flowchart TD
    S["createPresentSurface(backend)"] --> Q{"backend"}
    Q -- Gdi --> GDI["GdiPresentSurface"]
    Q -- Dxgi --> DX["DxgiPresentSurface"]
    DX --> C1{"hardware D3D11 device<br/>and not WARP?"}
    C1 -- no --> FB["fallBackToGdi(reason)"]
    C1 -- yes --> C2{"swap chain + texture<br/>created?"}
    C2 -- no --> FB
    C2 -- yes --> P["present()"]
    P --> C3{"device removed / reset?"}
    C3 -- no --> OK(("frame on screen"))
    C3 -- "first time" --> RB["rebuild device + swap chain,<br/>full upload, present again"]
    RB --> P
    C3 -- "again, before a good frame" --> FB
    FB --> GDI
```

`backend()` returns the backend that is actually in use, and the fallback reason is logged with `OutputDebugStringA`.

## Platforms

| Platform | Status |
|---|---|
| Windows (Win32) | ✅ Primary platform |
| macOS / iOS | 🚧 In progress (`macport` branch) |
| Linux (Wayland, GNOME) | 🚧 In progress (`linuxport` branch). No GTK or Qt. |

## Building

You need **CMake 3.24+** and a **C++17 compiler** (MSVC, GCC or Clang). Blend2D, AsmJit, zlib and GoogleTest are vendored under `3rdparty/`, so you need neither a package manager nor a network connection.

```sh
cmake -S . -B build
cmake --build build --config Debug
```

This builds the `newui` static library, the `newui_app` sample, the `sketch` and `manyrows` demos, and the test binaries.

### Using another Blend2D

Two CMake variables choose the sources, with the vendored copies as their defaults:

| Variable | Folder |
| --- | --- |
| `NEWUI_BLEND2D_DIR` | Blend2D: the folder that holds its `CMakeLists.txt` and `blend2d/blend2d.h` |
| `NEWUI_ASMJIT_DIR` | the AsmJit that Blend2D is built with |

```sh
cmake -S . -B build-blend2d -DNEWUI_BLEND2D_DIR=D:/src/blend2d
```

Configuring prints which one is used, and stops when a folder is not what it should be:

```
-- newui: Blend2D from D:/src/blend2d (external), float pixels
```

"float pixels" means that this Blend2D has the format `BL_FORMAT_PRGB128F`; `NEWUI_BLEND2D_FLOAT=1` is then defined for newui and everything that links
it. The vendored copy has no float format, so code that needs one goes inside `#if NEWUI_BLEND2D_FLOAT`. A project that adds newui with
`add_subdirectory()` finds Blend2D's include folder in `NEWUI_BLEND2D_INCLUDE_DIR`.

**The other Blend2D must carry three fixes** that the vendored copy has:

| Fix | File under `blend2d/` | newui commit |
| --- | --- | --- |
| PNG checksum: MSVC 19.52 at `/O2` compiles the end of `adler32_update_simd()` wrongly (it drops the modulo of `s2`), and most PNGs written then have a wrong checksum, which strict readers refuse. The lines `s1 %= kAdler32Divisor;` and `s2 %= kAdler32Divisor;` are moved out of the last `if (size)` block, to just before `return s1 \| (s2 << 16);` | `compression/checksumadler32simdimpl_p.h` | db32554 |
| Turned or skewed radial gradients were up to a pixel off: `init_radial_gradient()` adds `(xx + yx) * 0.5, (xy + yy) * 0.5` for the pixel centre, not `(xx + xy), (yx + yy)` | `pipeline/pipedefs.cpp` | 93e1205 |
| Wrong colours where gradient stops lie within one entry of the colour table (AVX2): `interpolate_prgb32_avx2()` needs parentheses, `div255_u16((c_pix \| argb64_a255) * cA)` | `pixelops/interpolation_avx2.cpp` | 93e1205 |

`ImageDecode.ReadsEveryRowOfWhatBlend2dWrites` in `newui_tests` tells whether the first is there. The float fork (`blend2d_gpu_port`) has all three: 07da204
(checksum), 1e90a3b (radial gradients, its B16) and 8478331 (close stops).

A newer Blend2D or AsmJit may ask for C++20 of everything that links it. newui is C++17 and its `CMakeLists.txt` takes that request away; the
library itself is still compiled as it asks.

To keep the choice to yourself, put it in a `CMakeUserPresets.json` beside the project's `CMakePresets.json` (git ignores it). For curvy, whose
presets include `x64-release`; the new preset has a build folder of its own:

```json
{
  "version": 6,
  "configurePresets": [
    {
      "name": "x64-release-blend2d",
      "inherits": "x64-release",
      "cacheVariables": { "NEWUI_BLEND2D_DIR": "D:/src/blend2d" }
    }
  ],
  "buildPresets": [
    { "name": "x64-release-blend2d", "configurePreset": "x64-release-blend2d" }
  ]
}
```

### Running the tests

```sh
ctest --test-dir build -C Debug --output-on-failure
```

Each demo also has its own test suite (`sketch_tests`, `manyrows_tests`). sketch also comes with Python GUI tests in `demos/sketch/tests/gui`, which drive the running app over the automation pipe.

```sh
build\unittests\Debug\newui_tests.exe
```

## Lifetime and ownership

`Component` (views, models, controllers and frames) can own other components, after Delphi's
`TComponent`. [demos/sketch](demos/sketch/main.cpp) is the reference example.

### The rule

A component has an owner (initially null) and a list of the components it owns. Destroying a
component destroys what it owns, last added first, and takes it out of its owner's list. An owned
component is a heap object, and its owner frees it.

```cpp
auto* frame = app.createFrame<newui::Frame>();         // the application owns the frame
app.setFrame(frame);
frame->addComponent(new MainController(*frame));       // the frame owns its controller

// in MainController::frameDidLoad():
search_ = frame().rootView().createOwned<SearchController>(frame().rootView());
```

`createOwned<T>(args...)` makes and attaches in one step. `addComponent` takes an object that
already exists, moving it from any previous owner. `removeComponent` hands it back without freeing.

Ownership is opt-in: a component nothing owns, and that owns nothing, behaves as any other C++
object. The exception is `FrameController`, which loads only when its frame owns it.

Ownership is separate from the view tree. Destroying a view deletes the children nothing owns and
only detaches the owned ones, so an owned view can move between parents, and between windows.

A stack `Frame` still works while it owns nothing but its root view. One that owns more (a
controller, a tool frame) must come from `createFrame`, or from `new` and be ended with `free()`.

### Who owns what

| Object | Owner |
|---|---|
| Main and other long-lived frames | the application (`createFrame`) |
| A `FrameController` | its frame |
| Controllers for a window's features | that window's root view |
| Tool and popup frames | whatever opened them: a controller or a frame |
| A control's controller (`TextField`, `TextControl`, `ListView`, `TreeView`, `TableView`, `DropDownList`) | the control, unless something already owns it |
| A `DropDownList`'s popup frame | the drop-down list |
| A controller's model (`setModel`, also through a view's `setModel`) | the controller, unless something already owns it |

A frame's component owner and its native owner window are separate: pass the latter to
`initialize()`.

A control makes and owns a default controller. `setController(new MyController(...))` hands the
control a new one, which it then owns; the one it replaces is freed if the control owned it. A
controller that already has an owner is only used, so one controller can back several views (a
`DropDownList` and its popup list share one) and outlives them all. Models follow the same rule:
`setModel(new MyModel())` hands the controller a model it then owns, and a model owned elsewhere
can back several controllers.

### `free()`

`free()` destroys the component now, with everything it owns, last added first. Deleting it does
the same, after its own destructor has run. Never free a component from inside its own event
handler: that returns into freed memory. To close a window from one of its own handlers (or its
views'), post `WM_CLOSE`; an owned frame frees itself once its window is gone.

Override `beforeDestruction()` to stop what would otherwise reach the object later: timers,
background work (cancel, then wait), then the work it queued, and run-loop actions. It runs while
the object is whole, after its `connections()` have been disconnected.

### Queued work

A task queued for an object is queued under it, and the object withdraws it as it goes:

```cpp
loop.post(this, [this]() { finish(); });             // also postIdle(this, ...), postDelayed(this, ...)
void MyController::beforeDestruction() {
    worker_.stop();                                    // nothing posts for this any more
    loop_.cancelPosts(this);                           // drops what is still waiting
}
```

`post()` is safe from any thread; `cancelPosts()` runs on the loop's thread once whatever posts
for the object from other threads has stopped. A queued task never checks whether its object still
exists.

### Close order

When the user closes a window:

1. `onClosing` (`FrameController::frameShouldClose`), which may veto. Nothing is freed on a veto.
2. `FrameController::frameWillClose`: the window and views still exist.
3. The window is destroyed. The root view frees what it owns, then tears down its views. Closing
   the main frame also ends the run loop.
4. An owned frame frees itself, and its controller. This happens on a later loop turn, or
   when `Application::run()` ends: **the views are already gone.** (A `Dialog` stays until freed,
   so its caller can read it.)

`frame->free()` takes the frame apart in the same order: owned frames first, last added first,
while the window still exists; then the window, what the root view owns and the views; then the
frame's other components. A frame-owned controller therefore never has the window or views while
it is being freed. Anything that needs them belongs in `frameWillClose()`, or in a component the
root view owns.

`run()` frees the application's frames before it returns. Call `app.freeFrames()` on any path that
creates frames and returns without calling `run()`. Anything a controller refers to but does not
own, such as a document on the stack in `main`, must outlive the frame. A value needed after
`run()` must be copied out first, for example in an `onFreeing()` listener.

A `ToolFrame`'s close button only hides it and fires `onClosed`. To free it then, destroy its
window from that handler (`DestroyWindow(frame.frameHandle())`); the frame frees itself on the next
loop turn.

### Pointing at things you do not own

| Use | For |
|---|---|
| a plain pointer | something that outlives the holder |
| `connect(delegate, fn)`, inside a component | a subscription that ends when the component starts being freed |
| `Connections` | the same for several subscriptions held by a non-component |
| `ScopedConnection` | one subscription that ends with the variable holding it |
| a query `Delegate` (the result is its last parameter, a reference) | asking for a value: the caller fills in the fallback and calls `syncCallFirst`; the first listener that returns Handled answers |
| `connect(other.onFreeing(), fn)` | being told that another component is going, while it is still whole |
| `other.onFreeing().add(fn)` | the same for a holder that is not a component; remove the listener if the holder goes first |

An object refers only to something that outlives it. Where the target can go first, the target
tells the holder through `onFreeing()` (the last two rows); nothing in newui turns null by itself.
An owner hears about its own components through `notification()` (added, and leaving). A plain
`delegate += fn` lasts as long as the delegate does: use it only when what `fn` captures lives at
least that long.

Ownership calls belong to the UI thread.

## Raised views

A view that has to reach past the view it sits in (a dock that magnifies out of a toolbar, a card or
preview that opens over the content) is marked raised: `view->setRaised(true)`, or `raised: true` in a
`.newui` file. It stays an ordinary child of its parent: the parent owns it, its bounds are in the
parent's space, the parent's layout places it, and its events, focus and style work as usual. Only the
order changes:

- The `RootView` paints raised views after the whole tree and before its `Overlay`, clipped by none of
  their ancestors (only by the window and the region being repainted). The one raised last is on top; a
  raised view inside another raised view is above it. `RootView::raisedViews()` lists them in that order.
- Mouse and drag-and-drop hit-testing (`RootView::hitTest()`) tries raised views first, topmost first,
  then the tree.
- A raised view shows only while it and all its ancestors are visible.
- Moving, hiding or scrolling an ancestor repaints the raised views inside it (`redrawRaisedWithin()`).

Usually a raised view is also layout-ignored (`setLayoutIgnored(true)`) so that it can be bigger than the
place its parent's layout would give it. Its bounds then often cover more than it draws: override
`View::hitsAt(localPt)` to return false where it is see-through, and points there go to whatever lies
beneath. `hitsAt()` works for any view, raised or not; it is asked after the view's children.

A raised view that is not attached to a `RootView` (a subtree being built) paints and hit-tests inside its
parent as usual. `examples/raised1.cpp` is a dock of snapshots in a top bar, magnified like the macOS dock,
with a preview that springs open below it.

## GUI automation (opt-in)

`newui_automation` is a separate library that lets a test driver find named views and read state
over a named pipe while it drives the app with real `SendInput` input. It is **not** part of
`newui`: an app has to link it, call `Automation::expose(rootView)` and `Automation::start(pipe,
runLoop)` itself, ideally behind its own `#ifdef`, so a shipping build has none of it.

Setup in an app:

```cmake
option(MYAPP_GUI_AUTOMATION "Build with newui's automation server" ON)
if(MYAPP_GUI_AUTOMATION)
    target_link_libraries(myapp PRIVATE newui_automation)
    target_compile_definitions(myapp PRIVATE MYAPP_GUI_AUTOMATION)
endif()
```

```cpp
#ifdef MYAPP_GUI_AUTOMATION
#include <newui/automation.h>
#endif

#ifdef MYAPP_GUI_AUTOMATION
if (!pipeName.empty()) {                       // e.g. from a --automation <pipe> option
    newui::Automation::expose(frame.rootView());
    newui::Automation::start(pipeName, app.runLoop());
}
#endif
```

Enable or disable:

- **Off for good:** build with the app's option OFF (the library isn't linked, the code isn't
  compiled).
- **Off for a run:** start the app without the pipe option; nothing listens.
- **On for a run:** start the app with the pipe option (`myapp.exe --automation my_pipe`).

Views are found by name, so name the ones a test needs. The pipe is local-only and restricted to
the current user. Requests are one JSON object per line (`hello`, `findView`, `focused`, `getText`,
`screenshot`, `idle`). See [automation.md](automation.md) for the full protocol, security notes and
limits.

## Component settings

A `Component` can persist some of its reflected properties between runs. Mark a property as a
setting, register the component with the application's `SettingsManager`, and the stored value is
applied immediately and written back when the frame closes:

```cpp
splitter->assignSetting("splitPosition");                              // per user (default)
slider->assignSetting("value", newui::SettingScope::Machine);          // shared by all users

auto& settings = newui::Application::instance().settings();
settings.registerComponent(*splitter, "mainSplitter");                 // key must be stable and unique
settings.registerComponent(*slider, "slider");
settings.setAutosaveInterval(std::chrono::seconds(5));                 // optional: also store periodically
```

- The property must be reflected, have a getter and setter, and be a `bool`, integer, `float`/`double`
  or `std::string`.
- Values live in JSON5 files: `%APPDATA%\<company>\<app>\settings.json` (user) and
  `%PROGRAMDATA%\<company>\<app>\settings.json` (machine). Company and app come from the bundle's
  `Info.json` (`"company"`, `"name"`) or can be set with `setCompanyName()`/`setAppName()`.
- Settings that aren't a single property (restored window state, recent-files lists) can override
  `Component::loadSettings()`/`storeSettings()` and read/write through `SettingsAccess`.
- A registered component must outlive the manager's `storeAll()`, or be unregistered first.

See [examples/settings1.cpp](examples/settings1.cpp) for a runnable demo (`settings1.exe --reset`
clears the stored files) and [include/newui/componentsettings.h](include/newui/componentsettings.h)
for the full API.

## Data binding and validation

A `Binding` connects one property of a control to one value of a source and keeps the two in step.
Bindings, converters and validation rules are plain reflected objects declared in the frame's `.newui`
file, so a form designer can edit them; C++ only supplies the data:

```json5
bindings: [
  { type: "Binding", name: "age", group: "form", target: "ageField", property: "text",
    source: "form", key: "age", converter: "integer", trigger: "OnCommit",
    rules: [ { type: "RangeRule", min: 0, max: 120, message: "Age must be 0 to 120" } ] },
  { type: "Binding", target: "volumeLabel", property: "text", source: "volume", key: "value",
    converter: "percent", mode: "OneWay" },            // control to control, no code
],
converters: [ { type: "NumberTextConverter", name: "integer", decimals: 0 } ],
groups: [ { type: "BindingGroup", name: "form",
            rules: [ { type: "CompareRule", left: "password", right: "repeat", op: "Equal" } ] } ],
```

```cpp
frame.setBindingSource("form", model);   // before Bundle::loadFrame(), which resolves the bindings
auto& group = frame.bindingGroup("form");
if (!group.commit()) { /* group.errors() */ }   // all or nothing
```

- **Sources:** a `Model` (addressed by `key`), any reflected object (`key` is a property name), or
  another control found by name. Register them with `Frame::setBindingSource()`; they must outlive the frame.
- **Mode:** `OneTime`, `OneWay`, `TwoWay` (default), `ValidateOnly` (no source or key: the control is
  only checked, e.g. a "repeat password" box that a group's `CompareRule` compares with the real one). **Trigger** (for `TwoWay`): `OnChange` writes back at
  every edit, `OnCommit` when the control loses focus or the group commits, `Manual` only on `commit()`.
- **Pipeline:** read the control, convert to the source's type, run the rules, then write. A value that
  fails conversion or a rule is never written, and the control is outlined in red until it is fixed. Set a binding's `errorTarget` to the name of a
  `Label` (placed under or beside the field, its space reserved by the layout) to show the message there;
  it is emptied again once the value is fine. Enter in a `TextField` commits an `OnCommit` binding too.
- **Converters** (named, in the frame's `converters` list): `ScaleConverter`, `InvertConverter`,
  `NumberTextConverter`; the default is a strict conversion between numbers, bool and text.
- **Rules** (a binding's `rules`, all must pass): `RequiredRule`, `MinRule`, `MaxRule`, `RangeRule`,
  `LengthRule`, `RegexRule`, `OneOfRule`, `AnyOfRule` (OR), `CustomRule` (a C++ check registered by name
  with `registerValidator()`).
- **Groups:** bindings naming the same `group` form one form: `load()`/`revert()`, `dirty()`, `validate()`,
  `commit()`, `errors()`. Group rules (`CompareRule`, `CustomGroupRule`) check across fields.

See [examples/binding1.cpp](examples/binding1.cpp) and [examples/binding1.newui](examples/binding1.newui),
and [include/newui/binding.h](include/newui/binding.h) for the full API.

## Project layout


```
include/newui/   public headers
src/             framework implementation
demos/           sketch and manyrows (see demos/PLAN.md)
examples/        smaller focused examples
tools/           reflectgen and other build tools
unittests/       framework tests (GoogleTest)
Resources/       themes and shared resources
3rdparty/        vendored dependencies (Blend2D, asmjit, GoogleTest; HarfBuzz, SheenBidi, libunibreak on Linux)
```

## Further reading

- [automation.md](automation.md): the GUI automation protocol and how to write tests against it
- [demos/PLAN.md](demos/PLAN.md): the design and plans for the sketch and manyrows demos
- `docs/guide.md`: component ownership, close order, settings, and data binding in depth

## License

_TBD_
