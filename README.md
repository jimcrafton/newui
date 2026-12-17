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
| **Rendering** | Every pixel is drawn by [Blend2D](https://blend2d.com), with JIT-compiled pipelines through AsmJit. Frames reach the screen through a pluggable present surface: GDI, or a Direct3D 11 / DXGI flip-model swap chain. See [Rendering pipeline](docs/rendering.md). Controls take their look from themes in `Resources/Themes` (Fluent-style). |
| **Declarative UI** | Layouts are written in JSON5 `.newui` files and loaded with `Bundle`. Your own views can be named in them through generated reflection (`tools/reflectgen`). |
| **Component ownership** | An ownership model like Delphi's `TComponent`: an owner destroys what it owns, and close order and queued work follow defined rules. See [Lifetime and ownership](docs/ownership.md). |
| **Data binding** | Control properties bind to data sources, with converters, validation rules and form-level groups, all of which can be declared in `.newui` files. See [Data binding](docs/binding.md). |
| **Persisted settings** | Reflected properties are saved to per-user or machine-wide JSON5 files and restored on the next run. See [Component settings](docs/settings.md). |
| **GUI automation** | `newui_automation`, an opt-in library, exposes named views over a local named pipe, so test scripts can read state and send real input. See [automation.md](automation.md). |
| **App infrastructure** | `Document`/`DocumentController`, `UndoStack`, `Action`/`CommandTable`, `ClipboardManager`, `Dialog`, `Toolbar`, `ListView`, `TableController` and more. |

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

```sh
build\unittests\Debug\newui_tests.exe
```

## Documentation

Start at the [guide](docs/guide.md). The [API reference](docs/reference/README.md) covers every class in the
public headers, generated from their comments. In depth:

- [Lifetime and ownership](docs/ownership.md): who owns what, `free()`, queued work, close order
- [Rendering pipeline](docs/rendering.md): invalidation, painting, and the GDI and DXGI present surfaces
- [Raised views](docs/raised-views.md): views that draw and hit-test above the rest of the tree
- [Data binding and validation](docs/binding.md): bindings, converters, rules and groups in `.newui` files
- [Component settings](docs/settings.md): saving reflected properties between runs
- [GUI automation](automation.md): turning the automation server on in an app, the protocol, and writing tests against it
- Tools: [reflectgen](tools/reflectgen/README.md), [bundlegen](tools/bundlegen/README.md), [scriptgen](tools/scriptgen/README.md), [themesgen](tools/themesgen/README.md), [guitest](tools/guitest/README.md), [docgen](tools/docgen/README.md)

## Project layout


```
include/newui/   public headers
src/             framework implementation
docs/            framework documentation (start at docs/guide.md)
demos/           sketch and manyrows (see demos/PLAN.md)
examples/        smaller focused examples
tools/           reflectgen and other build tools
unittests/       framework tests (GoogleTest)
Resources/       themes and shared resources
3rdparty/        vendored dependencies
```

## License

_TBD_
