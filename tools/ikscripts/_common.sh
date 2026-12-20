# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
# Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
#
# What the runners of this folder share — SOURCED by run.sh, run_all.sh and run_extra.sh
# (`. "$here/_common.sh"`), never run by itself. A rule that two of them need is written here
# once: which Python runs the helpers, which executable a run starts by default, how ONE script
# is run and its verdict read.

# This folder (tools/ikscripts), whatever the sourcing script calls its own.
ik_here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# ik_python: prints the command that runs this folder's Python helpers (montage.py, compare.py)
# and the asset generators under tools/. $PYTHON where it is set; else `python` where that is a
# WORKING Python 3; else `python3`. (Current Linux and macOS have no `python`, only `python3` —
# and where they have one it may be Python 2: the version is asked. On Windows it is the other
# way round: `python` is the interpreter and `python3` is often the Store's install stub — on
# the PATH, printing "Python was not found", running nothing, and seconds slow to say so. Hence
# `python` first, and tried, not merely looked up.)
ik_python() {
    if [ -n "${PYTHON:-}" ]; then
        echo "$PYTHON"
    elif python -c "import sys; sys.exit(sys.version_info[0] < 3)" > /dev/null 2>&1; then
        echo python
    else
        echo python3
    fi
}

# ik_default_exe <tools/ikscripts folder>: prints the application a run starts when POSESTUDIO_EXE
# names none — the first that exists of the build tree's usual places: a multi-config build's
# Release folder (Visual Studio: build/Release/PoseStudio.exe), a single-config build
# (build/PoseStudio), a multi-config build elsewhere (build/Release/PoseStudio). The first of
# them when none exists, so the "not found" message names the usual one.
ik_default_exe() {
    local build="$1/../../build" candidate
    for candidate in "$build/Release/PoseStudio.exe" "$build/PoseStudio" "$build/Release/PoseStudio"; do
        if [ -x "$candidate" ] || [ -f "$candidate" ]; then
            echo "$candidate"
            return 0
        fi
    done
    echo "$build/Release/PoseStudio.exe"
}

# ik_run_one <script.txt> <dir> <logfile> [NAME=value ...]: runs ONE script through run.sh into
# its folder <dir> — run.sh's own output (what it echoes of the log, the sheet's line, a refusal)
# goes to <logfile> — and reads the outcome into three variables of the caller:
#   ran      run.sh's exit code (102: it refused the folder and ran nothing)
#   verdict  the script's last line ("12 expectation(s), 0 FAILED"), "DID NOT FINISH" for a run
#            that did not reach it, "NOT RUN (...)" for a refused folder
#   passed   1 when the script reached its end with nothing failed, else 0
# The scene is the caller's POSESTUDIO_TEST_FIGURE (run_extra.sh sets it per script:
# `POSESTUDIO_TEST_FIGURE="$scene" ik_run_one ...`).
# THE ONE PLACE A VERDICT IS READ. A folder run.sh refused still holds an EARLIER run's log.txt,
# and its "0 FAILED" is not this run's: run_all.sh knew, run_extra.sh did not, and printed and
# summed the old verdict as the new one.
ik_run_one() {
    local script="$1" dir="$2" log="$3"
    shift 3
    bash "$ik_here/run.sh" "$script" "$dir" "$@" > "$log" 2>&1
    ran=$?
    verdict=""
    passed=0
    if [ "$ran" -eq 102 ]; then
        verdict="NOT RUN (run.sh refused the output folder: see $log)"
        return 0
    fi
    verdict="$(grep -E "\[ikscript\] done" "$dir/log.txt" 2>/dev/null | sed 's/.*done: //')"
    if [ -z "$verdict" ]; then
        verdict="DID NOT FINISH"
    elif echo "$verdict" | grep -q " 0 FAILED"; then
        passed=1
    fi
    return 0
}
