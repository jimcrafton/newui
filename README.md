# newui

## Requirements

- CMake 3.24+
- A C++17 compiler (MSVC, GCC, or Clang)

All third-party dependencies (Blend2D, asmjit, GoogleTest) are vendored under
[3rdparty/](3rdparty/), so no network access or package manager is needed to build.

## Building

Configure and build from the repository root:

```sh
cmake -S . -B build
cmake --build build --config Debug
```

This produces:

- `newui` — static library
- `newui_app` — sample executable linking against `newui`
- `newui_tests` — GoogleTest test binary

Build artifacts are written under `build/` (e.g. `build/Debug/newui_app.exe` for a
multi-config generator like Visual Studio, or `build/newui_app` for a single-config
generator like Ninja/Makefiles).

## Building with Visual Studio from the command line

Visual Studio ships its own copy of CMake and MSBuild. The easiest way to get
both on `PATH` is to open a **Developer Command Prompt for VS** (or
**Developer PowerShell for VS**) from the Start Menu, then run the same
commands as above:

```bat
cmake -S . -B build
cmake --build build --config Debug
```

`cmake --build` drives MSBuild for you. To invoke MSBuild directly on the
generated solution instead:

```bat
msbuild build\newui.slnx /p:Configuration=Debug
```

If you're in a plain (non-Developer) terminal and `cmake` isn't on `PATH`,
call the CMake bundled with your Visual Studio install directly, e.g.:

```bat
"C:\Program Files\Microsoft Visual Studio\<version>\<edition>\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" -S . -B build
```

replacing `<version>`/`<edition>` with your installed Visual Studio version
(e.g. `2022`) and edition (`Community`, `Professional`, `Enterprise`).

## Running tests

Tests are maintained in [unittests/](unittests/) and run through CTest:

```sh
ctest --test-dir build -C Debug --output-on-failure
```

Or run the test binary directly:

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
| `Callback<R(Args...)>` ([callback.h](include/newui/callback.h)) | one listener that returns a value, unset once its owner goes |
| `connect(other.onFreeing(), fn)` | being told that another component is going, while it is still whole |
| `other.onFreeing().add(fn)` | the same for a holder that is not a component; remove the listener if the holder goes first |

An object refers only to something that outlives it. Where the target can go first, the target
tells the holder through `onFreeing()` (the last two rows); nothing in newui turns null by itself.
An owner hears about its own components through `notification()` (added, and leaving). A plain
`delegate += fn` lasts as long as the delegate does: use it only when what `fn` captures lives at
least that long.

Ownership calls belong to the UI thread.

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

## Project layout

```
include/newui/   public headers
src/             library and app sources
unittests/       GoogleTest-based test suite
3rdparty/        vendored dependencies (Blend2D, asmjit, GoogleTest)
```
