# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
# Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
"""Writes two project files whose image backdrop is no longer where the project says.

    python tools/projectfile/make_backdrop_projects.py <folder>

makes, in <folder>:
  backdrop_moved.pss    the Image backdrop, naming a built-in picture ("Engin Akyurt 002.jpg")
                        at a place that is not there — as a project saved on another machine, or
                        before PoseStudio was moved, does. Opened, the picture is found again by
                        its file name in the backdrop menu's folders.
  backdrop_missing.pss  the same, naming a picture that no library has. Opened, the backdrop is
                        turned off and the log says so; the rest of the project opens as it is.
Both name no figure (the scene they open is empty) and leave every other setting at its default.
tools/ikscripts/render/backdrop.txt opens them (run_extra.sh makes them into its assets folder).
"""
import json
import os
import sys


def project(picture):
    return {
        "format": "posestudio.project",
        "version": 1,
        "figures": [],
        "environment": {
            "backdropImage": picture,
            "settings": {"backdropMode": 3, "backdropImageZoom": 120.0},
        },
    }


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    folder = sys.argv[1]
    os.makedirs(folder, exist_ok=True)
    gone = os.path.join(os.path.abspath(folder), "moved away", "Backdrops").replace("\\", "/")
    for name, picture in (("backdrop_moved.pss", gone + "/Engin Akyurt 002.jpg"),
                          ("backdrop_missing.pss", gone + "/A Picture No Library Has.jpg")):
        with open(os.path.join(folder, name), "w", encoding="utf-8") as out:
            json.dump(project(picture), out, indent=2)
            out.write("\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
