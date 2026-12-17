# docgen

Writes newui's API reference, as Markdown, from the headers in `include/newui` and the comments in them.
The output is [docs/reference](../../docs/reference/README.md).

docgen is built on `tools/reflectgen_lib`, like reflectgen and scriptgen. It parses the headers once with
libclang and uses two views of that parse:

- **The C++ API.** Every public and protected class, struct, class template, enum, method, field, type
  alias and free function, with the comment written above it.
- **The reflected view.** reflectgen's own `find_declarations()` says which classes are reflected and what
  properties, collections and events (delegates) they expose, with their categories and tags. That is
  what a `.newui` file can name and set, so each class page lists it first.

The comments stay as they are: plain `//` comments, hard-wrapped. libclang only attaches doxygen-style
comments unless it is given `-fparse-all-comments`, which `reflectgen_lib` already passes (it reads the
`@reflect` markers the same way).

## Running it

With CMake, from the build directory you already have:

```sh
cmake --build build --target newui_docs
```

`newui_docs` is not part of the default build. Run it when headers or their comments change, and commit
`docs/reference` with the change, so the reference reads on GitHub without building anything.

By hand, with reflectgen's venv (docgen needs the same `clang` package; see reflectgen's README for setup):

```powershell
..\reflectgen\.venv\Scripts\python docgen.py ..\..\include\newui -o ..\..\docs\reference `
    --json docs.json -- "-I..\..\include" "-I..\..\3rdparty\json5\include" "-I..\..\3rdparty\blend2d"
```

Options:

| Option | |
|---|---|
| `-o DIR` | where the pages go (required) |
| `--json FILE` | also write the model the pages are made from (see below) |
| `--prelude HEADER` | headers `#include`d before the inputs (default `newui/newui.h`, as reflectgen) |
| `--skip-namespace NAME` | namespaces left out as implementation detail (default `detail`, `impl`, `internal`) |
| `--root-namespace NAME` | namespace dropped from page names and titles (default `newui`) |
| `--ext`, `--no-recursive` | which headers a directory input contributes, as in reflectgen |
| `-- ARGS` | extra clang arguments: include paths, defines |

A run rewrites only the pages whose text changed, and removes pages an earlier run generated that this run
no longer does (a class that was renamed or removed). A file without docgen's first-line note is never
touched, so hand-written pages can sit next to the generated ones.

## What it writes

| Page | |
|---|---|
| `README.md` | the index: reflected classes by category, then other classes, enums and functions |
| `<Class>.md` | one page per class: header, bases and subclasses, the comment, properties (with defaults and inherited ones), collections, events, nested types, constructors, methods (overloads together), fields, and a protected section for subclasses |
| `enums.md` | every enum with its values |
| `functions.md` | free functions by header |

Page names drop the root namespace (`GridLayout.md`). A nested class keeps its outer class
(`GridLayout.GridGeometry.md`), and a name used in two namespaces keeps its namespace.

## Writing comments for it

Nothing changes in how comments are written. What docgen does with them:

- An empty `//` line separates paragraphs. Wrapped lines in between are one paragraph.
- Lines starting `- `, `* ` or `1. ` are a list. An indented line after an item continues it.
- A paragraph indented two or more spaces past the text around it is shown as code.
- `@reflect`, `@scriptable` and `@docgen` markers and `// -----` rules are removed.
- Names that look like code (`Frame::rootView()`, `setBounds()`, `my_value`, `std::vector<int>`) are
  shown as code, and those naming a documented class, enum or member become links. Only the first mention
  of each in a comment is linked. `name()` alone links to a member of the class being documented.
- The index and the tables use the first sentence as a summary, cut at a ` - ` aside when the part before
  it stands alone.
- A comment that libclang does not attach to its declaration because of an empty line or a `// ----`
  rule between them, with only a marker line attached, is still found: docgen reads the block above.
- A trailing `// comment` on a field or enum value is used when nothing sits above it.
- `// @docgen hide` above a declaration leaves it out of the reference.

## The JSON model

`--json` writes everything the pages are made from: classes (with bases, subclasses, members, comments as
lines of text, and the reflected properties, collections and events), enums and functions. It is meant
for other tools: a JSON Schema for `.newui` files, completion in an editor, or the cpp_codetools designer.
The `version` field changes if the shape does.

## Tests

```powershell
..\reflectgen\.venv\Scripts\python -m unittest discover -s unittests -p "test_*.py" -v
```

The comment and Markdown tests are pure Python. The model tests parse a small header with libclang. On a
machine where libclang cannot find its own built-in headers, pass them in `DOCGEN_TEST_CLANG_ARGS`
(for example `-resource-dir=/usr/lib/llvm-18/lib/clang/18`).

## Files

```
docgen.py              command line: parse, build the model, write the pages
docgen_lib/comments.py raw comment -> text lines -> Markdown, summaries
docgen_lib/model.py    the AST walk, reflected view merge, signatures
docgen_lib/render.py   the Markdown pages
unittests/             tests
```
