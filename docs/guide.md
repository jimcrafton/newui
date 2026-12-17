# newui guide

This is the starting point for the framework's documentation. The [README](../README.md) covers what newui is,
how to build it and how to run the tests. The pages below explain how the framework works.

## Read these first

Most bugs in a newui app come from lifetime mistakes, so read the ownership page before you write your first controller.

1. [Lifetime and ownership](ownership.md): how components own each other, what `free()` does, how queued work is cancelled,
   and the order things are torn down in when a window closes.
2. [Data binding and validation](binding.md): connecting controls to models and to each other in `.newui` files, with
   converters, validation rules and form-level groups.

## Rendering and views

- [Rendering pipeline](rendering.md): how invalidation becomes one repaint per idle turn, the order layers are painted in,
  and the GDI and DXGI present surfaces, including how DXGI falls back to GDI.
- [Raised views](raised-views.md): views that paint and hit-test above the rest of the tree while staying ordinary
  children of their parent.

## App infrastructure

- [Component settings](settings.md): saving reflected properties to per-user or machine-wide JSON5 files and
  restoring them on the next run.

## Testing

- [GUI automation](../automation.md): the opt-in automation server, its protocol, and how to write GUI tests against
  a running app.
- [guitest](../tools/guitest/README.md): the Python reference driver for that protocol.

## Build tools

- [reflectgen](../tools/reflectgen/README.md): generates reflection registration from your headers, so your own
  classes can be named in `.newui` files.
- [bundlegen](../tools/bundlegen/README.md), [scriptgen](../tools/scriptgen/README.md) and
  [themesgen](../tools/themesgen/README.md).

## Examples

`examples/` holds small programs, each showing one feature. The ones linked from the pages above are a good place to start:
[binding1](../examples/binding1.cpp), [settings1](../examples/settings1.cpp) and [raised1](../examples/raised1.cpp).
For a complete application, see [demos/sketch](../demos/sketch/main.cpp).
