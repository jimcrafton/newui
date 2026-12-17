#!/usr/bin/env python3
"""docgen - writes newui's API reference (Markdown) from its headers and the comments in them.

Built on tools/reflectgen_lib, like reflectgen and scriptgen: the headers are parsed once with libclang,
the comment above each declaration is read from that parse (plain "//" comments; nothing doxygen-style is
needed), and reflectgen's own find_declarations() says which classes, properties, collections and events
reflection exposes - which is what a .newui file can use.

Usage:
    python docgen.py <header or directory>... -o <output dir> [--json model.json] [-- <extra clang args>]

See README.md.
"""

import argparse
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.dirname(HERE))  # tools/, for reflectgen_lib

from reflectgen_lib.driver import expand_inputs, translation_unit  # noqa: E402

from docgen_lib.model import DEFAULT_SKIP_NAMESPACES, build_model  # noqa: E402
from docgen_lib.render import GENERATED_NOTE, render_site  # noqa: E402


def write_pages(pages, out_dir):
    """Writes pages, and removes pages an earlier run generated that this run no longer does. Files
    without the generated-page note are never touched. Returns (written, unchanged, removed) counts."""
    os.makedirs(out_dir, exist_ok=True)
    written = unchanged = removed = 0
    for name, text in pages.items():
        path = os.path.join(out_dir, name)
        try:
            with open(path, "r", encoding="utf-8", newline="") as f:
                if f.read() == text:
                    unchanged += 1
                    continue
        except OSError:
            pass
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
        written += 1
    for name in os.listdir(out_dir):
        if not name.endswith(".md") or name in pages:
            continue
        path = os.path.join(out_dir, name)
        with open(path, "r", encoding="utf-8", errors="replace") as f:
            if f.readline().rstrip("\n") == GENERATED_NOTE:
                os.remove(path)
                removed += 1
    return written, unchanged, removed


def main(argv=None):
    argv = list(sys.argv[1:] if argv is None else argv)
    clang_args = []
    if "--" in argv:
        i = argv.index("--")
        argv, clang_args = argv[:i], argv[i + 1:]

    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("inputs", nargs="+", help="header files, or directories to scan for them")
    parser.add_argument("-o", "--output", required=True, help="directory to write the Markdown pages to")
    parser.add_argument("--json", help="also write the documentation model to this JSON file")
    parser.add_argument("--ext", action="append", help="header extension to scan directories for (default .h)")
    parser.add_argument("--no-recursive", action="store_true", help="scan only the top level of each directory")
    parser.add_argument("--prelude", action="append",
                        help="header #included before the inputs (default newui/newui.h; repeatable)")
    parser.add_argument("--skip-namespace", action="append",
                        help=f"namespace left out as implementation detail (default {', '.join(DEFAULT_SKIP_NAMESPACES)})")
    parser.add_argument("--root-namespace", default="newui",
                        help="namespace dropped from page names and titles (default newui)")
    parser.add_argument("--title", default="API reference", help="title of the index page")
    args = parser.parse_args(argv)

    extensions = {e if e.startswith(".") else "." + e for e in (args.ext or [".h"])}
    files = expand_inputs([os.path.abspath(p) for p in args.inputs], extensions, not args.no_recursive)
    if not files:
        sys.stderr.write("docgen: no headers found in the inputs\n")
        return 1
    prelude = tuple(args.prelude) if args.prelude else ("newui/newui.h",)
    skip = tuple(args.skip_namespace) if args.skip_namespace else DEFAULT_SKIP_NAMESPACES

    with translation_unit(files, clang_args, tool="docgen", prelude_includes=prelude) as unit:
        model = build_model(unit, skip)
        seconds = unit.parse_seconds

    if args.json:
        os.makedirs(os.path.dirname(os.path.abspath(args.json)) or ".", exist_ok=True)
        with open(args.json, "w", encoding="utf-8", newline="\n") as f:
            json.dump(model, f, indent=1, ensure_ascii=False)
            f.write("\n")

    pages = render_site(model, args.root_namespace, args.title)
    written, unchanged, removed = write_pages(pages, args.output)
    reflected = sum(1 for c in model["classes"] if c["reflected"])
    print(f"docgen: {len(files)} headers parsed in {seconds:.1f}s - {len(model['classes'])} classes "
          f"({reflected} reflected), {len(model['enums'])} enums, {len(model['functions'])} functions; "
          f"{written} pages written, {unchanged} unchanged, {removed} removed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
