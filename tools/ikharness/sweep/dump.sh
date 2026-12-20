#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
# Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
# Dumps the skeleton (and its body-mesh sidecar) of every figure preset listed on stdin, one path a
# line, into a folder — the input of run.sh. Each preset is imported by the real application (so
# the dump is the rig the app would pose: morphed joint centres, figure scale, floor grounding) and
# the app quits again; nothing is clicked, so it is safe on a desktop in use.
#   find <content folder> -name "*.duf" | tools/ikharness/sweep/dump.sh <dump folder>
# POSESTUDIO_EXE overrides the executable (default: build/Release/PoseStudio.exe).
# A dump is named after its preset's file (skeleton_<name>.txt); a second preset of the same file
# name in this run gets its folder's name in front, so that neither overwrites the other.
# The dumps are vendor rig data: keep the folder OUTSIDE the repository.
set -u
if [ $# -lt 1 ]; then
    echo "usage: <list of figure presets> | $0 <dump folder>" >&2
    exit 2
fi
here="$(cd "$(dirname "$0")" && pwd)"
exe="${POSESTUDIO_EXE:-$here/../../../build/Release/PoseStudio.exe}"
out="$1"
mkdir -p "$out"
quit="$out/.quit_only.txt"
printf 'quit\n' > "$quit"
slugOf() { printf '%s' "$1" | sed 's/\.[^.]*$//' | tr -c 'A-Za-z0-9' '_' | tr 'A-Z' 'a-z'; }
used=" "
while IFS= read -r preset; do
    [ -z "$preset" ] && continue
    slug="$(slugOf "$(basename "$preset")")"
    case "$used" in
        *" $slug "*) slug="$(slugOf "$(basename "$(dirname "$preset")")")_$slug" ;;
    esac
    used="$used$slug "
    dump="$out/skeleton_$slug.txt"
    rm -f "$dump" "$dump.mesh"
    # (stdin from /dev/null: the application must not read the list of presets this loop is reading.
    # QT_FORCE_STDERR_LOGGING is what puts the import's log lines into the file on a current Qt;
    # QT_LOGGING_TO_CONSOLE is its deprecated name, kept for an older one.)
    POSESTUDIO_DUMP_SKELETON="$dump" POSESTUDIO_IK_SCRIPT="$quit" POSESTUDIO_NO_PING=1 \
        POSESTUDIO_NO_UPDATE_CHECK=1 QT_FORCE_STDERR_LOGGING=1 QT_LOGGING_TO_CONSOLE=1 \
        timeout 300 "$exe" "$preset" > "$out/dump_$slug.log" 2>&1 < /dev/null
    if [ -f "$dump" ]; then
        echo "$slug: $(grep -c '' "$dump") bones$(grep -h -o 'rests .* as authored' "$out/dump_$slug.log" | head -1 | sed 's/^/, /')"
    else
        echo "$slug: NO DUMP (not a figure preset, or its content is not on a known root) - see $out/dump_$slug.log"
    fi
done
rm -f "$quit"
