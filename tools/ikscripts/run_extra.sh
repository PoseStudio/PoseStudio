#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
# Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
#
# Runs the SUBFOLDER scripts — materials/, library/, softbody/, splats/, render/, hair/ — which
# run_all.sh leaves out because each needs a scene or assets of its own. This script makes those
# assets (the generators under tools/materials, tools/assets and tools/splat; no vendor content)
# and starts every script on the scene its header names.
#
#   POSESTUDIO_TEST_FIGURE=<figure preset> tools/ikscripts/run_extra.sh <outdir> [group ...]
#
# softbody/settle.txt and softbody/lying.txt are about a FULL bust and run on
# POSESTUDIO_FULL_BUST_FIGURE (a character preset of fullness 1.6 or more); with that unset they
# are SKIPPED, and said so — they do not fail. hair/gallery.txt is about card hair long enough to
# reach the shoulders and runs on POSESTUDIO_HAIR_FIGURE (a character whose hair is cards); with
# that unset it is SKIPPED the same way. hair/wearable.txt fits hair WEARABLES onto the test figure
# and needs two hairstyle presets made for its generation, POSESTUDIO_HAIR_WEARABLE and
# POSESTUDIO_HAIR_WEARABLE_2 (vendor content, never a test asset); with either unset it is SKIPPED.
# hair/fibres.txt is about hair made of single fibres and needs such a hairstyle preset,
# POSESTUDIO_HAIR_FIBRES, and a material preset that gives it its maps, POSESTUDIO_HAIR_FIBRES_LOOK
# (and, optionally, one that makes it dark, POSESTUDIO_HAIR_FIBRES_LOOK_2); SKIPPED without them.
# hair/braids.txt is about braids — hair bound into ropes — and needs a hairstyle preset with braids
# that hang, POSESTUDIO_HAIR_BRAIDS (fitted onto POSESTUDIO_HAIR_BRAIDS_FIGURE where the hairstyle
# was made for another figure than the test figure); SKIPPED without it.
#
# <outdir>/<group>_<script> is each script's folder (run.sh's rules apply to it); the generated
# assets go to <outdir>/assets, <outdir>/assets_smoothing and <outdir>/assets_library. With no
# group named, all six run; `render` needs a build with the render engine (the scripts fail
# their engine expectations without one). Needs Python with Pillow.
#
# One line a script is printed and kept in <outdir>/summary.txt. The exit code is the number of
# scripts that failed an expectation or did not finish.
#
# TO ADD A SCRIPT: put it in its subfolder and add its row to the table in `scene_of` below — a
# script with no row is reported as "no row in run_extra.sh" and counts as failed, so a new one
# cannot be forgotten.
set -u
here="$(cd "$(dirname "$0")" && pwd)"
. "$here/_common.sh"
python="$(ik_python)"
tools="$here/.."
if [ -z "${POSESTUDIO_TEST_FIGURE:-}" ]; then
    echo "set POSESTUDIO_TEST_FIGURE to a figure preset" >&2
    exit 2
fi
if [ $# -lt 1 ]; then
    echo "usage: run_extra.sh <outdir> [materials|library|softbody|splats|render|hair ...]" >&2
    exit 2
fi
out="$1"; shift
groups=("$@")
if [ ${#groups[@]} -eq 0 ]; then groups=(materials library softbody splats render hair); fi
figure="$POSESTUDIO_TEST_FIGURE"

mkdir -p "$out"
out="$(cd "$out" && pwd)"
assets="$out/assets"
smoothing="$out/assets_smoothing"
library="$out/assets_library"
enhance="$out/assets_enhance"
# The AI Enhance pass's TEST helper, beside the application the runs start (render/enhance.txt).
exe="${POSESTUDIO_EXE:-$(ik_default_exe "$here")}"
fake="$(dirname "$exe")/PoseStudioEnhanceFake"
[ -e "$fake.exe" ] && fake="$fake.exe"

# --- the assets, made once per output folder ---------------------------------------------------
# generate <marker file> <generator.py> <its argument>: runs one generator unless its marker is
# there, and writes the marker only when the generator ENDED WELL. (The test used to be "its
# first file is there": a generator stopped half way — it writes dozens of files — left a folder
# the next run took for complete, and the scripts that read the later files failed for no
# visible reason.) The marker is a dot file inside the folder it speaks for, so the two are
# removed together.
generate() {
    local marker="$1" generator="$2" argument="$3"
    if [ -e "$marker" ]; then return 0; fi
    mkdir -p "$(dirname "$marker")"
    "$python" "$tools/$generator" "$argument" >> "$out/assets.log" 2>&1 \
        || { echo "$generator failed: see $out/assets.log" >&2; exit 2; }
    : > "$marker"
}
make_assets() {
    generate "$assets/.made-test-assets"      materials/make_test_assets.py      "$assets"
    generate "$assets/.made-test-scene"       splat/make_test_scene.py           "$assets/test_scene.ply"
    generate "$smoothing/.made-smoothing"     materials/make_smoothing_assets.py "$smoothing"
    generate "$library/.made-test-library"    assets/make_test_library.py        "$library"
    generate "$enhance/.made-standin-models"  enhance/make_standin_models.py     "$enhance"
    generate "$assets/.made-backdrop-projects" projectfile/make_backdrop_projects.py "$assets"
}

# --- the table: what each script starts on -----------------------------------------------------
# Sets `scene` (the file on the command line) and `extra` (NAME=value arguments for run.sh) for
# the script <group>/<name>; returns 1 for a script that has no row, and 2 for one whose scene
# is not set (`skip` says which variable). $dir is the script's folder.
scene_of() {
    local key="$1" dir="$2"
    scene=""; extra=(); skip=""
    case "$key" in
        materials/ext_cube)          scene="$assets/ext_cube.gltf" ;;
        materials/obj_cube)          scene="$assets/pbr_cube.obj" ;;
        materials/sg_cube)           scene="$assets/sg_scalar.gltf" ;;
        materials/textured_cube)     scene="$assets/sg_textured.gltf" ;;
        materials/showcase)          scene="$assets/showcase.gltf"; extra=("SHEET_COLS=3") ;;
        materials/materialx|materials/save|materials/store|materials/shaderpreset|materials/materialpreset)
                                     scene="$assets/showcase.gltf"
                                     extra=("POSESTUDIO_IK_SCRIPT_ASSETS=$assets") ;;
        materials/normal_convention) scene="$assets/wall.obj"
                                     extra=("POSESTUDIO_IK_SCRIPT_ASSETS=$assets" "POSESTUDIO_TAB=Materials") ;;
        materials/smoothing)         scene="$smoothing/smooth_faceted.obj"
                                     extra=("POSESTUDIO_IK_SCRIPT_ASSETS=$smoothing") ;;
        materials/overlays|materials/textures)
                                     scene="$figure"
                                     extra=("POSESTUDIO_IK_SCRIPT_ASSETS=$assets") ;;
        materials/overlays_header)   scene="$figure"; extra=("POSESTUDIO_TAB=Materials") ;;
        library/file_operations)     scene="$assets/showcase.gltf"
                                     extra=("POSESTUDIO_IK_SCRIPT_ASSETS=$assets"
                                            "POSESTUDIO_MATERIALS_DIR=$dir/lib"
                                            "POSESTUDIO_TAB=Materials Library") ;;
        library/materials_library|library/favorites)
                                     scene="$library/triangle.obj"
                                     extra=("POSESTUDIO_MATERIALS_DIR=$library/Materials"
                                            "POSESTUDIO_TAB=Materials Library") ;;
        softbody/boneless)           scene="$figure"; extra=("POSESTUDIO_BREAST_AS_FIELD=1") ;;
        softbody/folds|softbody/thighs)
                                     scene="$figure" ;;
        softbody/settle|softbody/lying)
                                     scene="${POSESTUDIO_FULL_BUST_FIGURE:-}"
                                     [ -n "$scene" ] || { skip="POSESTUDIO_FULL_BUST_FIGURE"; return 2; } ;;
        splats/edge|splats/pick)     scene="$figure"
                                     extra=("POSESTUDIO_IK_SCRIPT_ASSETS=$assets") ;;
        render/button|render/figure|render/rendered_mode|render/window|render/camera|render/post|render/outline)
                                     scene="$figure" ;;
        render/monitor)              scene="$figure"
                                     extra=("POSESTUDIO_MONITOR_FAKE=1" "POSESTUDIO_MONITOR_INTERVAL_MS=50") ;;
        render/splats)               scene="$figure"
                                     extra=("POSESTUDIO_IK_SCRIPT_ASSETS=$assets") ;;
        render/displacement)         scene="$assets/showcase.gltf"
                                     extra=("POSESTUDIO_IK_SCRIPT_ASSETS=$assets") ;;
        render/normal_convention)    scene="$assets/wall.obj"
                                     extra=("POSESTUDIO_IK_SCRIPT_ASSETS=$assets") ;;
        render/enhance)              scene="$figure"
                                     extra=("POSESTUDIO_ENHANCE_HELPER=$fake"
                                            "POSESTUDIO_ENHANCE_FAKE_DEVICES=Vulkan0|Stand-in card|24576|22000;CPU|Stand-in processor|32768|30000"
                                            "POSESTUDIO_ENHANCE_MANIFESTS=$enhance/manifests"
                                            "POSESTUDIO_ENHANCE_MODELS_DIR=$enhance/standard") ;;
        render/backdrop)             scene="$figure"
                                     extra=("POSESTUDIO_IK_SCRIPT_ASSETS=$assets"
                                            "POSESTUDIO_TAB=Environment"
                                            "POSESTUDIO_ENHANCE_HELPER=$fake"
                                            "POSESTUDIO_ENHANCE_MANIFESTS=$enhance/manifests"
                                            "POSESTUDIO_ENHANCE_MODELS_DIR=$enhance/standard") ;;
        hair/gallery)                scene="${POSESTUDIO_HAIR_FIGURE:-}"
                                     [ -n "$scene" ] || { skip="POSESTUDIO_HAIR_FIGURE"; return 2; }
                                     extra=("POSESTUDIO_SOFTBODY_SCROLL=1") ;;
        hair/wearable)               scene="$figure"
                                     [ -n "${POSESTUDIO_HAIR_WEARABLE:-}" ] || { skip="POSESTUDIO_HAIR_WEARABLE"; return 2; }
                                     [ -n "${POSESTUDIO_HAIR_WEARABLE_2:-}" ] || { skip="POSESTUDIO_HAIR_WEARABLE_2"; return 2; }
                                     extra=("POSESTUDIO_IK_SCRIPT_HAIR=$POSESTUDIO_HAIR_WEARABLE"
                                            "POSESTUDIO_IK_SCRIPT_HAIR2=$POSESTUDIO_HAIR_WEARABLE_2") ;;
        hair/fibres)                 scene="$figure"
                                     [ -n "${POSESTUDIO_HAIR_FIBRES:-}" ] || { skip="POSESTUDIO_HAIR_FIBRES"; return 2; }
                                     [ -n "${POSESTUDIO_HAIR_FIBRES_LOOK:-}" ] || { skip="POSESTUDIO_HAIR_FIBRES_LOOK"; return 2; }
                                     extra=("POSESTUDIO_HAIR_FIBRES=$POSESTUDIO_HAIR_FIBRES"
                                            "POSESTUDIO_HAIR_FIBRES_LOOK=$POSESTUDIO_HAIR_FIBRES_LOOK"
                                            "POSESTUDIO_HAIR_FIBRES_LOOK_2=${POSESTUDIO_HAIR_FIBRES_LOOK_2:-$POSESTUDIO_HAIR_FIBRES_LOOK}") ;;
        hair/braids)                 scene="${POSESTUDIO_HAIR_BRAIDS_FIGURE:-$figure}"
                                     [ -n "${POSESTUDIO_HAIR_BRAIDS:-}" ] || { skip="POSESTUDIO_HAIR_BRAIDS"; return 2; }
                                     extra=("POSESTUDIO_HAIR_BRAIDS=$POSESTUDIO_HAIR_BRAIDS") ;;
        *) return 1 ;;
    esac
    return 0
}

make_assets
failed=0
: > "$out/summary.txt"
for group in "${groups[@]}"; do
    if [ ! -d "$here/$group" ]; then
        echo "run_extra.sh: no such group: $group" >&2
        failed=$((failed + 1))
        continue
    fi
    echo "=== $group" | tee -a "$out/summary.txt"
    for script in "$here/$group"/*.txt; do
        name="$(basename "$script" .txt)"
        dir="$out/${group}_$name"
        row=0
        scene_of "$group/$name" "$dir" || row=$?
        if [ "$row" -eq 2 ]; then
            echo "  $name: SKIPPED ($skip is not set)" | tee -a "$out/summary.txt"
            continue
        fi
        if [ "$row" -ne 0 ]; then
            echo "  $name: no row in run_extra.sh" | tee -a "$out/summary.txt"
            failed=$((failed + 1))
            continue
        fi
        # (ik_run_one, _common.sh: sets ran, verdict and passed — a folder run.sh refused is
        # NOT RUN, whatever verdict an earlier run left in it.)
        POSESTUDIO_TEST_FIGURE="$scene" ik_run_one "$script" "$dir" "$dir.runlog" ${extra[@]+"${extra[@]}"}
        if [ "$passed" -ne 1 ]; then failed=$((failed + 1)); fi
        echo "  $name: $verdict" | tee -a "$out/summary.txt"
    done
done
exit $failed
