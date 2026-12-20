#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
# Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
# Runs one in-app posing script and builds a contact sheet of its shots.
#   POSESTUDIO_TEST_FIGURE=<figure preset> tools/ikscripts/run.sh <script.txt> <outdir> [NAME=value ...]
# Extra NAME=value arguments are passed to the app as environment (IK_… probes for an A/B).
# POSESTUDIO_EXE overrides the executable (default: the build tree's — build/Release/PoseStudio.exe,
# else build/PoseStudio, else build/Release/PoseStudio); PYTHON the Python that builds the sheet.
#
# <outdir> is the RUN's folder, and a run starts from an empty one: what an earlier run left
# there is removed first — its ui/ and render/ pictures, the projects and materials a script
# saved, a texture store — or this run's file checks (`exists.`, `count.`, `matfile.copied`)
# would read the last run's files. Only an earlier run's folder is emptied — one that holds the
# marker this script writes (.ikscript-run), or, made before the marker, a log.txt of nothing
# but `[ikscript]` lines: a folder that is not empty and is no run's is REFUSED and left as it
# is, and so is one that holds what this run reads (the figure, the script,
# POSESTUDIO_IK_SCRIPT_ASSETS). Keep a script's inputs in the assets folder, never in the
# output folder.
#
# The exit code is the app's — the number of `expect` lines that failed — when the script reached
# its end. A run that did NOT reach it never exits 0: the app's own code where it has one (a
# crash's), else 101, the code the app itself ends with when it cannot read the script. 102: the
# output folder was refused and nothing was run.
set -u
here="$(cd "$(dirname "$0")" && pwd)"
. "$here/_common.sh"
exe="${POSESTUDIO_EXE:-$(ik_default_exe "$here")}"
python="$(ik_python)"
if [ -z "${POSESTUDIO_TEST_FIGURE:-}" ]; then
    echo "set POSESTUDIO_TEST_FIGURE to a figure preset" >&2
    exit 2
fi
script="$1"; out="$2"; shift 2

# --- the run's folder: empty before the app starts (see the header) ---
# A folder's absolute path, lower-cased (a Windows path is the same folder whatever its case);
# empty where there is no such folder.
canon() { ( cd "$1" 2>/dev/null && pwd -P | tr '[:upper:]' '[:lower:]' ); }
# Whether folder $1 is, or holds, folder $2 (both as canon gives them).
holds() { [ -n "$2" ] && case "$2/" in "$1"/*) return 0 ;; esac; return 1; }
is_empty() { [ -z "$(ls -A "$1" 2>/dev/null)" ]; }
# Whether folder $1 is an EARLIER RUN's, and so this script's to empty: it holds the marker a run
# writes — or, for a folder made before the marker (2026-12-01), a log.txt that can only be a
# run's: not empty, and every line of it an `[ikscript]` line. (Any file NAMED log.txt, raw.txt
# or unfinished.txt used to do. Those are everyday names: pointed by mistake at a project folder
# that happens to hold some tool's log.txt, this script would have emptied it.)
marker=".ikscript-run"
is_run_folder() {
    [ -e "$1/$marker" ] && return 0
    [ -s "$1/log.txt" ] && ! grep -qv '\[ikscript\]' "$1/log.txt"
}
refuse() {
    echo "run.sh: $1" >&2
    echo "run.sh: ${2:-nothing was run, and nothing in $out was changed.}" >&2
    exit 102
}
mkdir -p "$out"
if ! is_empty "$out"; then
    if ! is_run_folder "$out"; then
        refuse "$out is not empty and no earlier run made it (it holds no $marker, and no log.txt of a run's own lines). A run starts from an empty folder: name another, or empty this one."
    fi
    folder="$(canon "$out")"
    case "$folder" in
        ""|/|/?) refuse "$out is no folder to empty." ;;
    esac
    if [ "$folder" = "$(canon "${HOME:-/}")" ]; then
        refuse "$out is the home folder."
    fi
    # (The assets folder is named in the environment, or among this run's NAME=value arguments.)
    assets="${POSESTUDIO_IK_SCRIPT_ASSETS:-}"
    for argument in "$@"; do
        case "$argument" in POSESTUDIO_IK_SCRIPT_ASSETS=*) assets="${argument#*=}" ;; esac
    done
    for input in "$here" "$(dirname "$script")" "$(dirname "$POSESTUDIO_TEST_FIGURE")" "$(dirname "$exe")" ${assets:+"$assets"}; do
        if holds "$folder" "$(canon "$input")"; then
            refuse "$out is an earlier run's folder, but it holds $input, which this run reads. Name another output folder."
        fi
    done
    # (In a subshell: the globbing options are this one command's.)
    ( shopt -s dotglob nullglob; rm -rf -- "$out"/* )
    if ! is_empty "$out"; then
        refuse "the earlier run's files in $out could not all be removed (is one of them open in another program?)." "nothing was run."
    fi
fi

# (From here on the folder is this run's: the next run may empty it.)
: > "$out/$marker"

# (QT_FORCE_STDERR_LOGGING is what puts the application's own Qt log lines into the file on a
# current Qt; QT_LOGGING_TO_CONSOLE is its deprecated name, kept for an older one.)
env "$@" POSESTUDIO_IK_SCRIPT="$script" POSESTUDIO_IK_SCRIPT_OUT="$out" POSESTUDIO_NO_PING=1 \
    POSESTUDIO_NO_UPDATE_CHECK=1 QT_FORCE_STDERR_LOGGING=1 QT_LOGGING_TO_CONSOLE=1 "$exe" "$POSESTUDIO_TEST_FIGURE" > "$out/raw.txt" 2>&1
code=$?
grep -E "\[ikscript\]" "$out/raw.txt" > "$out/log.txt"
if grep -q "\[ikscript\] done" "$out/log.txt"; then
    rm -f "$out/raw.txt" "$out/unfinished.txt"
else
    # The app went away mid-script (a crash, a lost device, a window someone closed): keep what it
    # said, and how it ended, for the post-mortem.
    mv "$out/raw.txt" "$out/unfinished.txt"
    echo "DID NOT FINISH (exit code $code): the app's whole output is in $out/unfinished.txt"
    # (The app sets its exit code only at the script's end; a window closed by hand ends it
    # through Qt, with 0. An unfinished run is never a pass.)
    if [ "$code" -eq 0 ]; then code=101; fi
fi
grep -E "\]   \[|EXPECT|picked|began no drag|unknown|NOT SAVED|FAILED:|\] done" "$out/log.txt"
"$python" "$here/montage.py" "$out" "$out/sheet.png" "${SHEET_COLS:-4}" "${SHEET_CROP:-0.42}"
exit $code
