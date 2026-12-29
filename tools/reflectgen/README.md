# reflectgen (v1)

The header parsing (libclang setup, annotations, `ClassInfo`/`EnumInfo` collection, the combined
translation unit) lives in the sibling package `tools/reflectgen_lib` (`parser.py`, `driver.py`),
shared with the scriptgen tool; `reflectgen.py` is the registration-code generator on top of it and
re-exports the library's names, so `import reflectgen as rg` still works.

Scans a C++ header/source file with libclang and emits a `.cpp` that
registers each class it finds against `newui::reflection` (see
`include/newui/reflection.h`) - the same shape of code
`examples/reflection1.cpp` writes by hand for `Widget`.

v1 status: standalone script, run manually (also wired into the CMake
build for headers under `include/newui` - see `cmake/ReflectGen.cmake`
and `reflection.md`'s own "Automatic CMake integration" section at the
repo root). Handles: public/private data members (static or not) as
fields, getter/setter method pairs detected by naming convention as
properties (see below; an explicit annotation still works as an override,
just isn't required), explicitly-annotated whole-container-accessor/add/
remove method groups as collection properties (see below),
`newui::Delegate<SenderT, Args...>` members (typedef'd or not) as
delegates, non-overloaded-or-disambiguated public methods, public
non-copy/move constructors, base classes (see below), and enums
(namespace-scope or public nested - a private/protected nested enum's name
isn't spellable from the free `register...Enum()` function reflectgen
emits, so those are skipped). Static methods, templates, and operator
overloads are explicitly out of scope for now.

## `@reflect` annotations at a glance

Every annotation lives in a `//`/`/* */` comment directly above the
declaration it applies to (`-fparse-all-comments` is passed to clang
automatically so a plain `//` comment is seen at all - see the note near
the bottom of this file), in the form `@reflect key=value` (a bare `key`
with no `=value` is shorthand for `key=true`), and multiple `key=value`
pairs can share one annotation (`@reflect property=title tags=filepath`).

| Annotation | Goes above | Effect |
| --- | --- | --- |
| `@reflect ignore=true` | a class/struct | Excludes the whole class from generation entirely. |
| `@reflect ignore=true` | a method (getter, setter, or plain method) | Opts that one method out of automatic getter/setter-property detection, without touching the rest of the class. |
| `@reflect property` / `@reflect property=name` | a getter | Forces a method the heuristic wouldn't have picked up into a `.property(...)` entry, or renames the derived key. |
| `@reflect collection` / `@reflect collection=name` | a whole-container-returning getter | Registers a `.propertyCollection(...)` entry (opt-in only - never guessed from shape). |
| `add=methodName` | same comment as `@reflect collection` | Names the real add method to wire into that collection property. |
| `remove=methodName` | same comment as `@reflect collection` | Names the real remove method to wire into that collection property. |
| `@reflect tags=a,b` | a class, a property's getter, or a delegate member | Attaches comma-separated semantic hints (`Class`/`Property`/`Delegate::tags()`) for a consumer like an editor to key off of. |
| `@reflect category=a,b` | a class | Groups the class for toolbox/browsing UI (`Class::categories()`), comma-separated. |
| `@reflect proxy=ClassName` | a class | Names that class's design-time stand-in (`Class::proxy()`), e.g. `Frame` → `FrameProxy`. |
| `@reflect proxyfor=ClassName` | a class (the proxy itself) | Inverse of `proxy=` - names the real class this one stands in for (`Class::proxyFor()`). |
| `@reflect flags` | an `enum`/`enum class` | Opts the enum into array-of-decomposed-flag-names read/write treatment (`Enum::isFlags()`), always explicit, never guessed. |
| `@reflect connect=true` | a pointer-to-class data member (private is fine) | Registers the field with `Field::needsConnection()` set, so `RootController::initialize()` binds it to the child view named after it minus a trailing `_` (`progressBar_` → `"progressBar"`). Works without `NEWUI_REFLECT_PRIVATE()` - see "Private members" below. Warns if the member isn't a pointer to a class. |
| `@reflect stringvalue` | a class/struct | Opts the class into single-compact-string read/write treatment (`Class::isStringValue()`) instead of a nested keyed object of its own properties/fields - requires a matching `fromString()`/`toString()` pair (see below), always explicit, never guessed. |

Each is covered in more detail, with a full example, below.

**Getter/setter properties (detected automatically):** a public
getter-shaped method (zero args, non-`void` return) is registered as a
`.property(...)` entry instead of a `.method(...)` one whenever it matches
one of the naming conventions surveyed in `cpp_naming_conventions.md`
(repo root) - case- and underscore-insensitive, so `getTitle`/`get_title`/
`GETTITLE` all normalize to the same accessor:

- **CamelCase** / **snake_case**: `getName()`/`setName(...)`,
  `get_name()`/`set_name(...)`
- **Boolean query prefixes**: `isActive()`, `hasPermission()` - get-only,
  no setter expected
- **Property-style** (no getter prefix): `title()` paired with
  `setTitle(...)` or `set_title(...)`
- **Overloaded** (same name, disambiguated by arity/const, e.g.
  `int foobar() const` / `void foobar(int)`)

A **bare, unprefixed getter with no setter** (`title()` alone) is the one
shape that needs more than naming to trust - structurally identical to a
computed method like `View::computeDesiredSize()` or `View::cursor()`.
It's only registered as a read-only property if there's a matching
private backing member of the same type (`title_`, `_title`, or
`m_title`) - real evidence of storage, not just a query; no match, and it
stays a plain `.method()` entry, silently (the expected outcome for most
computed methods, not a failure). A `get`/`is`/`has`-prefixed getter needs
no such check - the prefix is already the deliberate signal.

`reflectgen` warns on stderr whenever it can't resolve something safely,
rather than guessing: two distinct methods normalizing to the same stem
(ambiguous which is "the" getter - neither becomes a property), a
`set`/`set_`-prefixed method with no matching getter at all (can't become
a `Property` - `ClassBuilder::property()` always needs a getter -
registered as a plain method instead), or a matched setter that's itself
ambiguously overloaded (property still registered, just read-only).

An overloaded getter (a const/non-const pair, e.g. `ViewStyle& style()`
vs. `const ViewStyle& style() const` - or the "same name" setter pattern
above) is disambiguated automatically:

```cpp
ViewStyle& style() { return *style_; }
const ViewStyle& style() const { return *style_; }
```

emits `.property("style", Scope::Public, selectOverload<ViewStyle&(View::*)()>(&View::style))`
- `&Class::getter` on its own doesn't compile there (see reflection.h's
own comment on `selectOverload`). Every overload of a detected getter
(and its setter, when it comes from the same overloaded name) is excluded
from separate `.method(...)` registration, so the same accessor never
ends up double-registered.

**`@reflect property`/`@reflect property=someName`** still work exactly
as before, written directly above a getter - now as an *override* (force
a method the heuristic wouldn't have picked up, e.g. a bare getter with no
backing member, or rename the derived key) rather than a requirement.
**`@reflect ignore=true` above a specific method** is new: the escape
hatch for a heuristic false positive, opting that one method out of
automatic detection without touching the rest of the class (`@reflect
ignore=true` above a *class* still excludes the whole class, as before).

**Plain data members - fields, not properties:** a member variable with
no accessor methods at all (static or not) becomes a `.field(...)` entry,
never `.property(...)` - `ClassBuilder<T>::field()`'s pointer-to-member
overload (`reflection.h`) covers both a real static `ValueT*` and a
non-static `ValueT T::*` the same way, so reflectgen emits the identical
`&Class::name` expression either way and lets the C++ type system pick
the right overload. Only a member actually reached *through* a getter/
setter method (see above) is a `.property(...)`.

**Collection properties:** a public, zero-argument, non-`void`-returning
method marked `// @reflect collection` (or `// @reflect
collection=someName`, same naming rule as `@reflect property`) directly
above it becomes a `.propertyCollection(...)` entry - the accessor-based
overload, for a class with one real method that returns the whole
container (e.g. `const std::vector<SubView*>& View::childViews() const`).
`add=methodName`/`remove=methodName` (either, both, or neither) name the
real add/remove methods (each public, one argument, `void`-returning) to
wire in - e.g.

```cpp
// @reflect collection add=addChild remove=removeChild
const std::vector<SubView*>& childViews() const { return childViews_; }
```

emits `.propertyCollection("childViews", Scope::Public, &View::childViews,
&View::addChild, &View::removeChild)`. Same opt-in-only reasoning as
`@reflect property` above - a getter/add/remove trio can't be told apart
from three unrelated methods by shape alone - and every method involved
(getter, add, remove) is excluded from `.method(...)` registration, same
"don't double-register the same accessor" rule.

Not currently generated: the no-single-accessor shape
`ClassBuilder<T>::propertyCollectionByCountAndIndex()` covers (a class with
only independent `count()`/`getAt(index)` methods and no method that
returns the whole container at all, e.g. `test_reflectionio.cpp`'s
`Sprocket`) - real, hand-writable, just not something reflectgen detects
yet; nothing in the real (non-test) codebase needs it generated today.

**Base classes:** a class with exactly one *public* base gets a
`.base<BaseClass>()` call emitted (first in the chain, before any
`.property()`/`.method()`/etc.) - the same call
`ClassBuilder<T>::base<BaseT>()` in `reflection.h` expects, which links
`Class::parentClass()` to `BaseClass`'s own already-registered `Class`. As
with hand-written registration, **the base's own `register...Reflection()`
function must be called before the derived class's** - reflectgen has no
way to enforce or automate that ordering across (possibly separately
generated) registration functions; get it wrong and `base<BaseT>()` throws
`std::logic_error` at the call site, not silently. A class with only a
private/protected base (or no base at all but some other real C++
inheritance reflectgen can see) gets a plain `.derived(true)` instead -
there's nothing for `base<BaseT>()` to usefully link to, but `isDerived()`
still reflects the truth. Multiple public bases aren't representable
(`Class::parentClass()` is a single pointer) - only the first is reflected,
with a warning on stderr naming the ones that were dropped.

**`@reflect tags=...`** attaches free-form semantic hints - read back via
`Class::tags()`/`Property::tags()`/`Delegate::tags()` (`reflection.h`) by a
consumer like cpp_codetools' `PropertyEditorRegistry`, never used by
reflectgen itself - to a class declaration, a property's getter, or a
delegate member. Comma-separated, no whitespace around the commas:

```cpp
// @reflect tags=file,pathlike
class Document {
public:
    // @reflect tags=filepath
    std::string getPath() const;
    void setPath(std::string path);

    // @reflect tags=notification
    Delegate<Document> onChanged;
};
```

emits `.tags({"file", "pathlike"})` on `Document`'s own registration,
`{"filepath"}` as the trailing arg on `.property("path", ...)`, and
`{"notification"}` as the trailing arg on `.delegate("onChanged", ...)`.
Empty for the overwhelming majority of properties/delegates/classes - most
types don't need a hint beyond their own C++ type.

**`@reflect category=...`** groups a class for toolbox/browsing UI (e.g.
cpp_codetools' `ToolboxRegistry` enumerating `ReflectionRegistry` by
grouping rather than a hardcoded per-class list) - class-level only, same
comma-separated shape as `tags`:

```cpp
// @reflect category=basic
class Button : public Control { ... };

// @reflect category=basic,input
class TextBox : public Control { ... };
```

emits `.categories({"basic"})` / `.categories({"basic", "input"})`.
`Class::allCategories()`-shaped enumeration (`reflection.h`) lets a
consumer discover the live set of values actually in use rather than
hardcoding one.

**`@reflect proxy=<ClassName>`/`@reflect proxyfor=<ClassName>`** name a
design-time stand-in relationship for a class that can't be nested as an
ordinary `SubView` child (`Frame`/`RootView` own an `HWND` directly - see
`FrameProxy`/`RootViewProxy`'s own class comments for why a design-time
tree needs a substitute):

```cpp
// @reflect proxy=FrameProxy
class Frame { ... };

// @reflect proxyfor=Frame
class FrameProxy { ... };
```

emits `.proxy("FrameProxy")` on `Frame`'s registration and
`.proxyFor("Frame")` on `FrameProxy`'s - nothing but a plain class-name
string either direction, resolved to a real `Class*` only when actually
needed (`ObjectReader`'s design-mode dynamic-type substitution,
`ObjectWriter`'s design-mode "write the real class's name, not the
proxy's" behavior - both `reflectionio.h`). See `Class::proxy()`/
`proxyFor()`'s own comments in `reflection.h`.

**`@reflect flags`** directly above an `enum`/`enum class` opts it into
`ObjectWriter`/`ObjectReader`'s "flags" treatment (a JSON5 array of
decomposed flag names instead of one plain name - `reflectionio.h`) -
always explicit, never guessed from the enum's own values/name/operators.
Every shape-based heuristic considered (power-of-two values, an
`operator|` overload, a `Mask`/`Flags` name suffix) either misses a real
flags enum in this project's own headers or misclassifies an ordinary
sequential enum whose small values are individually powers of two by pure
coincidence (`DialogResult`'s `Ok=1`/`Cancel=2`/`No=4`, where `Abort=5`
would decompose into the nonsensical `"Ok"|"No"`):

```cpp
// @reflect flags
enum class Anchor : std::uint8_t {
    None    = 0,
    Left    = 1 << 0,
    Top     = 1 << 1,
    Right   = 1 << 2,
    Bottom  = 1 << 3,
};
```

emits the enum's ordinary `EnumBuilder<Anchor>("Anchor")` registration
plus a trailing `.flags(true)`, so `Enum::isFlags()` reports true.

**`@reflect stringvalue`** directly above a class/struct opts it into
`ClassBuilder<T>::stringValue()` (`reflection.h`) - read/written as one
compact string wherever an ordinary nested `{type:"...", ...}` object of
its own properties/fields would otherwise be expected, instead of the
usual per-property recursion. Always explicit, same "never guessed"
reasoning as `@reflect flags` above - most classes that happen to have a
`toString()` (for logging, debugging, ...) don't mean "read/write me as a
single string", so this is never inferred from a class merely having one.
`T` must have exactly the shape `newui::Color` does for the generated
`.stringValue()` call to compile:

```cpp
// @reflect stringvalue
class Coordinate {
public:
    static bool fromString(const std::string& str, Coordinate& out);
    std::string toString() const;

    float x = 0.0f;
    float y = 0.0f;
};
```

emits the class's ordinary field/property/method registration (`x`/`y`
still get their own `.field(...)` entries, so direct introspection/editing
still works) plus a leading `.stringValue()` call. A real example already
in this codebase: `newui::Color` (`color.h`) - a `borderFill`/`textColor`/
etc. property reads/writes as `"#ff0000ff"`/`"red"`/`"WindowBackground"`
(hex, a CSS color name, or a live `UIColorRole` name - see
`Color::fromString()`'s own comment) in a `.newui` file instead of the
`{type:"Color", r, g, b, a}` object every other reflected value type still
uses. An old file already written with that nested-object form still reads
correctly either way - `stringvalue` only adds an *alternate* accepted
input shape and a more compact write, it doesn't remove support for the
object shape.

## Setup

```
cd tools/reflectgen
python -m venv .venv
.venv\Scripts\pip install -r requirements.txt
```

On Linux the venv is `.venv-linux` instead (`python3 -m venv .venv-linux`, then `.venv-linux/bin/pip install -r
requirements.txt`), so a checkout shared by Windows and WSL keeps one venv for each. CMake makes the right one by itself.

Uses the `clang` PyPI package (bindings only, no bundled native library) so
the venv stays in sync with whatever LLVM/libclang is actually installed on
the machine rather than an older bundled copy. It points at
`C:\Program Files\LLVM\bin\libclang.dll` by default - set the
`LIBCLANG_PATH` environment variable to override. The bindings (21.1.7 -
the newest published on PyPI as of writing) are newer than a system
libclang 19.1.0; `configure_libclang()` sets `Config.compatibility_check =
False` so bindings calling a handful of C API functions the older library
doesn't export (base-class layout queries reflectgen never uses) fail only
if actually invoked, not eagerly at startup.

**MSVC STL version gate:** this machine's MSVC STL headers hard-error via
a `static_assert` unless the compiler is Clang 20+ (or `-D_ALLOW_COMPILER_
AND_STL_VERSION_MISMATCH` is defined) - libclang 19.1.0 trips it the moment
a scanned file transitively includes `<string>`/`<vector>`/etc. reflectgen
passes that define automatically by default. It's a real compatibility
gap, not just noise - if it ever causes a genuine parse mismatch, the fix
is upgrading the system LLVM install (22.1.0 is current stable) rather
than relying on the bypass define indefinitely.

**No system LLVM found?** `configure_libclang()` falls back automatically:
if `LIBCLANG_PATH`/the default `C:\Program Files\LLVM\bin\libclang.dll`
doesn't exist, it uses the libclang that ships with Visual Studio's Clang
tools (found through `vswhere`, under `VC\Tools\Llvm\<arch>\bin`). That one
matches the installed MSVC STL. Only if there is none either does it pull just the native library out of the `libclang`
PyPI package's wheel (via `pip download`, not `pip install` - that avoids
clobbering the `clang` bindings package already in this venv, since both
packages occupy the same `clang/` import path) and caches it under
`tools/reflectgen/.venv/libclang-fallback/` - downloaded once, reused on
every run after. No version pin on the download: `libclang`'s own PyPI
releases lag real LLVM versions (latest published is 18.1.1 as of
writing) - "latest compatible" in practice means "latest published",
since libclang's stable C ABI tolerates the mismatch the same way this
tool already tolerates bindings 21.x against a system libclang 19.1.0.
Requires network access the one time it downloads; a real system LLVM
install is still the more capable option (the bundled fallback is old
enough to hit more MSVC-STL-compatibility errors than the system install
does - see above).

## Testing

`unittests/test_reflectgen.py` covers the naming/type heuristics directly
(accessor-prefix stripping, property-key derivation, type-spelling
normalization/qualification, copy-constructibility, delegate sender/arg
matching, the `NEWUI_REFLECT_PRIVATE()` detection, ...) - real clang
parsing of small, self-contained snippets for anything that needs a real
`Type`/`Cursor`, not mocks. Run from this directory (stdlib `unittest`, no
extra dependency beyond the `.venv` set up above):

```
.venv\Scripts\python -m unittest unittests.test_reflectgen -v
```

Not wired into `ctest`/`enable_testing()` - this project runs
`newui_tests.exe` directly rather than through `ctest`, so this stays a
plain, separately-run command the same way.

## Memory footprint estimate

`src/sizeof_probe.cpp` (built as the `reflectgen_sizeof_probe` CMake
target) prints `sizeof()` for every `newui::reflection` registry class
(`Class`, `Property`, `PropertyCollection`, `Field`, `FieldCollection`,
`Method`, `Delegate`, `Constructor`, `Enum`, `EnumValue`, `Argument`) -
real, current numbers off whatever `include/newui/reflection.h`
*presently* says, not anything hardcoded and left to drift. Build it like
any other target:

```
cmake --build <build dir> --target reflectgen_sizeof_probe
```

or run the built exe directly for just the raw numbers. `reflectgen.py`'s
own `--sizeof-probe <exe>` flag feeds those numbers into
`estimate_memory_footprint()`, which combines them with what reflectgen
itself already knows it's about to register (every class's fields/
properties/methods/delegates/constructors, every name's real length) to
print an estimated total heap footprint for the generated registry - real
struct sizes, but rough heap-allocation-overhead/`std::string`-SSO
assumptions (see that function's own comment for exactly what's measured
vs. assumed). `cmake/ReflectGen.cmake`'s `newui_add_reflectgen_output()`
already wires this in automatically (`reflectgen_sizeof_probe` is built
and its path passed to every `generate_reflection.py`/`reflectgen.py`
invocation) - the estimate just shows up in normal build output, nothing
extra to run. Every registered `Field`/`Property`/`Method`/`Delegate`/
`Constructor`/`Class`/`Enum` instance is a separate, permanent (never
freed) heap allocation for the life of the process - this is what that
actually costs.

## Usage

```
.venv\Scripts\python reflectgen.py <header_or_source.h/.cpp> [more files or directories...] -o <output.cpp>
```

Any input that's a directory is scanned recursively for `.h` files (pass
`--ext .hpp` etc. - repeatable - to scan other extensions instead of/in
addition to `.h`; pass `--no-recursive` to only scan that directory's top
level). Every class/enum found across every input, file or directory,
still lands in the single `-o` output. The CMake build passes the list in a response file (`@<output>.args.txt`, one argument
per line), because a long one does not fit on a Windows command line:

```powershell
.venv\Scripts\python reflectgen.py ..\..\include\newui -o all.gen.cpp `
    -- "-Id:\code\newui\include" "-Id:\code\newui\3rdparty\json5\include" -std=c++17
```

Each matched file is parsed as its own standalone translation unit (not
through `newui.h`), so a header that relies on another header having
already pulled in a standard header for it (rather than including its own
dependencies directly) can fail to parse in isolation - reflectgen reports
that file's errors to stderr and moves on to the rest rather than aborting
the whole scan.

Extra clang args (include paths, `-std=...`) can be passed after `--`:

```powershell
.venv\Scripts\python reflectgen.py ..\..\examples\reflection1.cpp -o widget.gen.cpp `
    -- "-Id:\code\newui\include" "-Id:\code\newui\3rdparty\json5\include" -std=c++17
```

**Quote every `-I...` path in PowerShell.** An unquoted `-Id:\code\...`
argument that appears *after* a literal `--` gets split by PowerShell's
own tokenizer into two argv entries (`-Id:` and `\code\...`) before
reflectgen (or even Python) ever sees it - not a reflectgen bug, and not
reproducible in cmd.exe or with `--` omitted, only that specific
`-- <unquoted -I...>` combination in PowerShell. Symptom: `warning:
'linker' input unused` plus `fatal error: '...' file not found` for a
header that really is on the path you passed. Fix is either quoting
(`"-Id:\code\newui\include"`, as above) or using forward slashes
(`-Id:/code/newui/include`, which Clang accepts natively and PowerShell
doesn't mangle).

### Private members

Only classes with a `NEWUI_REFLECT_PRIVATE()` in their body get their
private/protected members reflected; classes without it are still
scanned, but only their public members are emitted.

The one exception is a member marked `@reflect connect=true`: it is
reflected even when private, in a class with no `NEWUI_REFLECT_PRIVATE()`.
Nothing else in that class's private section is reflected.

```cpp
class SaveDialogController : public newui::RootController {
private:
    //@reflect connect=true
    newui::Button* saveButton_ = nullptr;   // bound to the child named "saveButton"
    int notReflected_ = 0;                  // private, unmarked: left alone
};
```

Since `&Class::privateMember` is an access error outside the class,
reflectgen reaches such a member with `detail::AccessThief` (reflection.h):
an explicit template instantiation, which the standard exempts from access
checks. The generated tag struct has to sit in `newui::reflection::detail`
(where the thief's friend function is defined), which reflectgen does for
you; a hand-written registration needs to do the same.

A class/struct can opt out of generation entirely with a `// @reflect
ignore=true` comment directly above its declaration:

```cpp
// @reflect ignore=true
class NotReflectable {
    ...
};
```

(`-fparse-all-comments` is passed to clang automatically so a plain `//`
comment like this is visible at all - libclang only attaches a
doxygen-style comment, `///`/`/** */`/`//!`, to a cursor by default.)
