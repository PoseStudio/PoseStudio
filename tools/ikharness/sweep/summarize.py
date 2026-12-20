# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
# Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
"""Tabulates a sweep's failed gates (see run.sh): per rig, how many are NEAR-MISSES — a gate set
on the reference rigs, exceeded by no more than a quarter — and how many are REAL, and lists the
real ones. Rows of the left/right asymmetry gate are listed apart and not counted. The exit code
is the number of real failures.
    python summarize.py <results folder> [near-miss share, default 0.25]

What counts as REAL beside a gate missed by more than the share: a gate whose value is not a
number (a solve that blew up); a scenario that could not run, or a measure whose bone the rig
lacks (`run failed: ...`, `bone not found: ...`); a failed row this script cannot read (never
dropped: it is listed as it stands); a phase the harness counts as failed without a failed row;
and a rig whose run DID NOT FINISH (no `N phase(s):` line — the harness crashed or was killed).
A sweep in which a character's run died must not exit 0.
"""
import glob
import os
import re
import sys

# A gated row as report.cpp prints it: `       <label> <value>  <=|>= <limit>   <-- FAIL`. The label
# is padded to 34 characters and the value to 10, so a long label followed by a wide value leaves
# ONE space between them: the label is matched greedily and the value is the LAST number before
# the operator. A value that is no number prints as nan, -nan(ind), inf or -inf.
ROW = re.compile(r"^\s+(.*\S)\s+(-?(?:[0-9.]+|nan(?:\([a-z]+\))?|inf))\s+(<=|>=)\s+(-?[0-9.]+)")
VERDICT = re.compile(r"^(\d+) phase\(s\): (\d+) failed, (\d+) skipped")
FAILURE = re.compile(r"^(run failed|bone not found): ")


def number(text):
    """The row's value: a float, or None for nan / inf (which no gate can be near)."""
    try:
        value = float(text.replace("(ind)", ""))
    except ValueError:
        return None
    return value if value == value and abs(value) != float("inf") else None


def summarize(results, near_share):
    near_total = real_total = 0
    real_rows = []
    lopsided_rows = []
    for path in sorted(glob.glob(os.path.join(results, "*.txt"))):
        rig = os.path.basename(path)[:-4]
        phase = "(before the first phase)"
        phase_no = 0
        verdict = "did not finish"
        failed_by_verdict = None
        phases_with_failed_row = set()
        near = real = 0
        for line in open(path, encoding="utf-8", errors="replace"):
            line = line.rstrip()
            m = re.match(r"^\[(PASS|FAIL|SKIP)\] (.*)$", line)
            if m:
                phase = m.group(2)
                phase_no += 1
                continue
            v = VERDICT.match(line)
            if v:
                verdict = line
                failed_by_verdict = int(v.group(2))
            if "<-- FAIL" not in line:
                continue
            phases_with_failed_row.add(phase_no)  # (by number: two phases may share a name)
            g = ROW.match(line)
            if not g:
                real += 1
                real_rows.append(f"  {rig}: {phase[:64]} | UNREADABLE ROW: {line.strip()[:110]}")
                continue
            label, op, limit = g.group(1), g.group(3), float(g.group(4))
            value = number(g.group(2))
            if FAILURE.match(label):
                # (A scenario that could not run, or a measure whose bone the rig lacks: the harness
                # prints the reason as a gate `<reason>  0.0000  >= 1.0000`. Listed as it reads.)
                real += 1
                real_rows.append(f"  {rig}: {phase[:64]} | {label[:120]}")
                continue
            if value is None:
                real += 1
                real_rows.append(f"  {rig}: {phase[:64]} | {label[:48]} = {g.group(2)} (not a number; gate {op} {limit:g})")
                continue
            if "asymmetry" in label:
                # (The left/right gate is applied only on a rig that is exactly symmetric at rest; on
                # such a CHARACTER a lopsided result is the body's own as often as a symmetry break -
                # skin that differs left to right kneels askew on a symmetric skeleton: listed apart.)
                lopsided_rows.append(f"  {rig}: {phase[:64]} | gained {value:g} mm")
                continue
            over = (value - limit if op == "<=" else limit - value) / max(abs(limit), 1e-6)
            if over <= near_share:
                near += 1
            else:
                real += 1
                real_rows.append(f"  {rig}: {phase[:64]} | {label[:48]} = {value:g} (gate {op} {limit:g})")
        if failed_by_verdict is None:
            real += 1
            real_rows.append(f"  {rig}: DID NOT FINISH (the output ends without its `N phase(s):` line: a crash or a kill)")
        elif failed_by_verdict > len(phases_with_failed_row):
            # (A phase counted as failed with no failed row: an unreadable skeleton dump is one.)
            missing = failed_by_verdict - len(phases_with_failed_row)
            real += missing
            real_rows.append(f"  {rig}: {missing} phase(s) failed without a failed row (see the output)")
        print(f"{rig:24s} {verdict:40s} near-misses {near:2d}   real {real:2d}")
        near_total += near
        real_total += real
    print(f"TOTAL: near-misses {near_total}, real {real_total}")
    if real_rows:
        print("\n".join(real_rows))
    if lopsided_rows:
        print("LOPSIDED after a symmetric gesture (the body's own asymmetry, or a symmetry break - look):")
        print("\n".join(lopsided_rows))
    return real_total


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    total = summarize(sys.argv[1], float(sys.argv[2]) if len(sys.argv) > 2 else 0.25)
    sys.exit(min(total, 255))
