#!/bin/sh
# Regenerates generated/ from the XML here with wayland-scanner: the code a build without wayland-scanner uses
# (CMakeLists.txt, NEWUI_WAYLAND_PREGENERATED). Run after updating or adding an XML file; commit the result.
set -e
here=$(cd "$(dirname "$0")" && pwd)
scanner=${WAYLAND_SCANNER:-wayland-scanner}
mkdir -p "$here/generated"
for xml in "$here"/*.xml; do
    name=$(basename "$xml" .xml)
    "$scanner" client-header "$xml" "$here/generated/$name-client-protocol.h"
    "$scanner" private-code "$xml" "$here/generated/$name-protocol.c"
done
echo "regenerated with $("$scanner" --version 2>&1)"
