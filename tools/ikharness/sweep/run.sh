#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
# Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
# Runs the whole IK harness on every skeleton dump in a folder, several at a time, and tabulates
# the gates that failed (summarize.py). The harness's real-figure gates are calibrated on the
# reference rigs; a sweep over many CHARACTER rigs — other proportions, joint centres, scales — is
# the robustness report: which gates are rig-calibrated numbers a few percent over, and which are
# behaviour that breaks on some body.
#   tools/ikharness/sweep/run.sh <dump folder> <results folder> [NAME=value ...]
# Extra NAME=value arguments reach the harness as environment (IK_… probes for an A/B sweep).
# POSESTUDIO_HARNESS overrides the executable; SWEEP_JOBS the parallelism (default 4); PYTHON the
# interpreter of the summary. The exit code is summarize.py's: the number of real failures.
set -u
if [ $# -lt 2 ]; then
    echo "usage: $0 <dump folder> <results folder> [NAME=value ...]" >&2
    exit 2
fi
here="$(cd "$(dirname "$0")" && pwd)"
exe="${POSESTUDIO_HARNESS:-$here/../../../build/Release/PoseStudioIkHarness.exe}"
dumps="$1"; results="$2"; shift 2
if [ ! -x "$exe" ] && [ ! -f "$exe" ]; then
    echo "$0: no harness at $exe (build PoseStudioIkHarness, or set POSESTUDIO_HARNESS)" >&2
    exit 2
fi
mkdir -p "$results"
export SWEEP_EXE="$exe" SWEEP_RESULTS="$results"
# One harness run per dump. The dump's path and the NAME=value probes are handed to the inner shell
# as ARGUMENTS ($1, then the rest), never pasted into its program text: a path with a quote, a
# dollar sign or a space in it is a path, not shell.
find "$dumps" -maxdepth 1 -name 'skeleton_*.txt' -print0 | sort -z |
    xargs -0 -P "${SWEEP_JOBS:-4}" -I{} bash -c '
        dump="$1"; shift
        slug="$(basename "$dump" .txt | sed "s/^skeleton_//")"
        env "$@" "$SWEEP_EXE" "$dump" --verbose > "$SWEEP_RESULTS/$slug.txt" 2>&1
    ' _ {} "$@"
py="${PYTHON:-}"
if [ -z "$py" ]; then
    if command -v python > /dev/null 2>&1; then py=python; else py=python3; fi
fi
"$py" "$here/summarize.py" "$results"
