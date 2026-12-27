# HarfBuzz (vendored)

HarfBuzz 15.2.0 (https://github.com/harfbuzz/harfbuzz, "Old MIT" licence, `COPYING`): text shaping for the text of
documents on every platform (`src/textshaping.cpp`) and for the Linux text engine (`src/linux/textshaping_linux.cpp`).

From `harfbuzz-15.2.0.tar.xz` (sha256 `e2ec49090744383cdbe7df808c1cedaafba06a97be8dc4211fe546ba585f12cb`): only the files
`src/harfbuzz.cc`, the single-file build, includes. Unmodified. To update: compile the new release's `harfbuzz.cc` with
`g++ -std=c++17 -MD -MF deps` and copy the files `deps` names.
