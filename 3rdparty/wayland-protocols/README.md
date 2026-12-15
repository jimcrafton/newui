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

To update: copy the newer files from `/usr/share/wayland-protocols` (or the upstream repository) over these.
Every optional global is checked when it is bound; the code works without each one.
