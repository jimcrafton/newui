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

### Running the tests

```sh
ctest --test-dir build -C Debug --output-on-failure
```

Each demo also has its own test suite (`sketch_tests`, `manyrows_tests`). sketch also comes with Python GUI tests in `demos/sketch/tests/gui`, which drive the running app over the automation pipe.

## Repository layout

```
include/newui/   public headers
src/             framework implementation
demos/           sketch and manyrows (see demos/PLAN.md)
examples/        smaller focused examples
tools/           reflectgen and other build tools
unittests/       framework tests (GoogleTest)
Resources/       themes and shared resources
3rdparty/        vendored dependencies
```

## Further reading

- [automation.md](automation.md): the GUI automation protocol and how to write tests against it
- [demos/PLAN.md](demos/PLAN.md): the design and plans for the sketch and manyrows demos
- `docs/guide.md`: component ownership, close order, settings, and data binding in depth

## License

_TBD_
