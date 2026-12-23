# Selawik (vendored)

[Selawik](https://github.com/microsoft/Selawik) 1.01 (`Selawik_Release.zip`), Microsoft's open-source stand-in for
Segoe UI with matching metrics. SIL Open Font License 1.1 (`LICENSE.txt`; "Selawik" is a Reserved Font Name, so the files
are bundled unmodified).

The Linux UI font (docs/linux-wayland-port-plan.md, section 10): the Fluent look's sizes are Segoe UI's, so Linux text
and controls come out the size they are on Windows whatever fonts a distribution installs. The files are compiled
into `libnewui` (`src/linux/bundledfonts_linux.cpp`, `.incbin`), so no app has to ship them.

| File           | Face              |
|----------------|-------------------|
| `selawk.ttf`   | Selawik (Regular) |
| `selawksl.ttf` | Selawik Semilight |
| `selawkl.ttf`  | Selawik Light     |
| `selawksb.ttf` | Selawik Semibold  |
| `selawkb.ttf`  | Selawik Bold      |

Latin scripts only: other scripts come from font fallback (plan 7.8, Phase 2b). No italic faces: italic is synthesized
(`src/linux/text_linux.cpp`).
