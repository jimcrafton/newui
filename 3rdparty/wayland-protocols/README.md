# Wayland protocol XML (vendored subset)

From [wayland-protocols](https://gitlab.freedesktop.org/wayland/wayland-protocols) 1.45 (MIT; each file carries its
own copyright and licence text). CMake runs `wayland-scanner` on them at build time (`client-header` and
`private-code`), see the Linux block of the top-level `CMakeLists.txt`.

| File                              | From                       | Used for                                  |
|-----------------------------------|----------------------------|-------------------------------------------|
| `xdg-shell.xml`                   | `stable/xdg-shell`         | toplevel windows, popups                  |
| `viewporter.xml`                  | `stable/viewporter`        | fractional scale (buffer → surface size)  |
| `fractional-scale-v1.xml`         | `staging/fractional-scale` | the compositor's preferred fractional scale |
| `xdg-decoration-unstable-v1.xml`  | `unstable/xdg-decoration`  | server-side decorations where offered     |
| `cursor-shape-v1.xml`             | `staging/cursor-shape`     | standard pointer shapes by name (the compositor draws them) |
| `tablet-v2.xml`                   | `stable/tablet`            | pens: a tool's proximity, tip and buttons as the pointer, with `RootView::penState()` (`tablet_wayland.cpp`) |
| `xdg-dialog-v1.xml`               | `staging/xdg-dialog`       | marking a Dialog's toplevel as a dialog, modal while `showModal()` runs |
| `xdg-foreign-unstable-v2.xml`     | `unstable/xdg-foreign`     | a handle for a window, so a portal's dialog (another process) can be its child |
| `primary-selection-unstable-v1.xml` | `unstable/primary-selection` | the primary selection: text selected anywhere, pasted with a middle click |
| `text-input-unstable-v3.xml`      | `unstable/text-input`      | input methods (IME): composed text, the caret's place for the candidate window |
| `xdg-activation-v1.xml`           | `staging/xdg-activation`   | focus for a window shown at launch (the launcher's token) or from a click in another of the app's windows |
| `pointer-gestures-unstable-v1.xml` | `unstable/pointer-gestures` | touchpad pinches, delivered as Ctrl+wheel (zoom), as Windows does |

To update: copy the newer files from `/usr/share/wayland-protocols` (or the upstream repository) over these, then run
`./regenerate.sh` and commit `generated/` with them.

`generated/` holds wayland-scanner's output for each XML (client header and private code). A build uses it when
`wayland-scanner` isn't installed, or with `-DNEWUI_WAYLAND_PREGENERATED=ON`; otherwise the code is generated at build
time.
Every optional global is checked when it is bound; the code works without each one.
