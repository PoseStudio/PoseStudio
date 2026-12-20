// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file ikharness.cpp
 * @brief The full-body-IK harness: unit tests for the IK math, the solver, the rig standard's roles
 *        and name rules and the soft body's acceleration reader (unitphases.h lists them), plus a
 *        drag-loop simulator that runs the REAL engine loop (Armature: beginIkDrag
 *        -> dragIkTo per tick -> the settle -> endIkDrag, through the same cursor filter and tick
 *        order as the viewport) on a figure's dumped skeleton and gates the measured behaviour.
 *
 * Every FBIK policy in scene/ik/ and scene/armatureik.cpp traces to a user-visible failure that
 * was first reproduced here; a change to either is not done until this passes. Build target
 * PoseStudioIkHarness (Qt-free, Vulkan-free); `ctest` runs it. The real-skeleton phases need a
 * dump of an imported figure — run the app once with POSESTUDIO_DUMP_SKELETON=<path> and pass
 * that file as an argument or in POSESTUDIO_IK_SKELETON; without one they are skipped (the
 * synthetic unit tests always run). The dump is a vendor's rig and stays out of the repo.
 * README.md beside this file is the guide: reading the output, adding a phase, the sweep.
 *
 * Usage (kUsage below is what the tool prints): the exit code is 0 when no phase failed, 1 when
 * one did, 2 for a command line it does not understand.
 *
 * The sources split by role: report.{h,cpp} (gates + printing), simulator.{h,cpp} with
 * scenariorun.{h,cpp} (the drag-loop simulator over the real Armature), unitphases.{h,cpp} (the
 * skeleton-free unit tests), realphases*.{h,cpp} (the gated real-figure phases), and this file
 * (argument parsing, --list, the --custom ad-hoc scenario, main).
 */

#include "armature.h"
#include "ikrig.h"
#include "realphases.h"
#include "report.h"
#include "simulator.h"
#include "skinshell.h"
#include "unitphases.h"

#include <glm/glm.hpp>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace pose;
using namespace ikharness;

namespace {

const char* const kUsage =
    "Usage: PoseStudioIkHarness [<skeleton dump>] [--only <text>] [--verbose]\n"
    "       PoseStudioIkHarness --list\n"
    "       PoseStudioIkHarness <skeleton dump> --custom <bone> <dx> <dy> <dz> <moveTicks> <holdTicks> [<pin> ...]\n"
    "                 [--pose <bone> <x> <y> <z>]... [--before <bone> <dx> <dy> <dz>]... [--share <0..1>]\n"
    "                 [--pin-after] [--join <bone> <bone> [--join-at <bone> <share> <bone> <share>]]... [--ctrl] [--to-rest] [--return <ticks>] [--hover <m>] [--scale <s>]\n"
    "\n"
    "  <skeleton dump>  written by the application: POSESTUDIO_DUMP_SKELETON=<path> with a figure on its\n"
    "                   command line. POSESTUDIO_IK_SKELETON names one too; an argument wins. Without a\n"
    "                   dump only the unit phases run.\n"
    "  --only <text>    the phases whose KEY contains <text> (--only kneel: every kneel phase);\n"
    "                   --only =<key> the phases of exactly that key; --list prints the keys.\n"
    "  --verbose, -v    the information rows, the leg diagnostics and each run's motion profile.\n"
    "  --custom ...     ONE drag of <bone> by (dx dy dz) metres over <moveTicks> ticks, held <holdTicks>,\n"
    "                   reported in full; bones by their canonical name or the rig's own id.\n"
    "  --skin-slices <folder>  the skin shell's fields as pictures (<bone>.ppm: three middle slices each).\n"
    "\n"
    "Exit code: 0 no phase failed, 1 a phase failed, 2 the command line was not understood.\n";

/// The command line was not understood: says what, prints the usage, exits 2. (An unknown option
/// used to be taken for the skeleton's path - `--verbos` ended in "could not read --verbos".)
[[noreturn]] void usageError(const std::string& what) {
    std::fprintf(stderr, "PoseStudioIkHarness: %s\n\n%s", what.c_str(), kUsage);
    std::exit(2);
}

bool fileExists(const char* path) { return std::ifstream(path).good(); }

/// --skin-slices: every field of the figure's skin shell (skinshell.h) as a picture — its three
/// middle slices side by side (x-y, x-z, z-y), four pixels a node. Inside the skin is red, darker
/// the deeper; outside is grey, lighter the further, with a white line every centimetre and the
/// surface itself black; a node that is not this bone's skin to answer for is tinted blue. What
/// the solve is asked to keep the other parts out of, to be LOOKED at.
bool writeSkinSlices(const std::vector<ArmatureBone>& bones, const std::string& folder) {
    Armature arm;
    arm.build(bones);
    applyBodyMesh(arm, 1.0f);
    arm.prepareIkRig();
    const IkRig*     rig = arm.ikRig();
    const SkinShell* skin = rig != nullptr ? rig->skin() : nullptr;
    if (skin == nullptr) {
        std::fprintf(stderr, "no skin shell on this rig (no body mesh sidecar, or the roles could not be placed)\n");
        return false;
    }
    std::printf("[info] skin shell: %d fields, %d nodes, %d probes, built in %.0f ms; self-check %.2f%% off, worst %.1f mm\n", skin->fieldCount,
                skin->nodeCount, skin->probeCount, skin->buildMs, 100.0 * skin->checkOffShare, skin->checkWorst * 1000.0);
    {
        std::error_code failed; // (the folder is made if it is not there; a failure shows at the first file)
        std::filesystem::create_directories(std::filesystem::u8path(folder), failed);
    }
    const int px = 4;
    for (std::size_t b = 0; b < skin->boneCount(); ++b) {
        const SkinField& f = skin->field(static_cast<int>(b));
        if (f.empty()) {
            continue;
        }
        const int width = (f.nx + f.nx + f.nz + 2) * px;
        const int height = std::max(f.ny, f.nz) * px;
        std::vector<unsigned char> image(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3, 40);
        const auto shade = [&](int x, int y, int z, unsigned char* rgb) {
            const std::size_t at = static_cast<std::size_t>(x) + static_cast<std::size_t>(f.nx) * (static_cast<std::size_t>(y) + static_cast<std::size_t>(f.ny) * static_cast<std::size_t>(z));
            const float       d = f.dist[at];
            const float       v = static_cast<float>(f.valid[at]) / 255.0f;
            float             r, g, bl;
            if (std::abs(d) < 0.0015f) {
                r = g = bl = 0.0f;
            } else if (d < 0.0f) {
                const float k = std::max(0.25f, 1.0f + d / 0.08f);
                r = 255.0f * k;
                g = bl = 60.0f * k;
            } else {
                const float k = std::min(1.0f, 0.45f + d / 0.06f);
                r = g = bl = 255.0f * k;
                if (std::fmod(d, 0.01f) < 0.0012f) {
                    r = g = bl = 255.0f;
                }
            }
            rgb[0] = static_cast<unsigned char>(r * (0.35f + 0.65f * v));
            rgb[1] = static_cast<unsigned char>(g * (0.35f + 0.65f * v));
            rgb[2] = static_cast<unsigned char>(bl * (0.35f + 0.65f * v) + 120.0f * (1.0f - v));
        };
        const auto put = [&](int ox, int u, int w, const unsigned char* rgb) {
            for (int dy = 0; dy < px; ++dy) {
                for (int dx = 0; dx < px; ++dx) {
                    const std::size_t at = (static_cast<std::size_t>((height - 1) - (w * px + dy)) * static_cast<std::size_t>(width) + static_cast<std::size_t>(ox + u * px + dx)) * 3;
                    if (at + 2 < image.size()) {
                        image[at] = rgb[0];
                        image[at + 1] = rgb[1];
                        image[at + 2] = rgb[2];
                    }
                }
            }
        };
        unsigned char rgb[3];
        for (int y = 0; y < f.ny; ++y) { // x-y at the middle z (seen from the front)
            for (int x = 0; x < f.nx; ++x) {
                shade(x, y, f.nz / 2, rgb);
                put(0, x, y, rgb);
            }
        }
        for (int z = 0; z < f.nz; ++z) { // x-z at the middle y (seen from above)
            for (int x = 0; x < f.nx; ++x) {
                shade(x, f.ny / 2, z, rgb);
                put((f.nx + 1) * px, x, z, rgb);
            }
        }
        for (int y = 0; y < f.ny; ++y) { // z-y at the middle x (seen from the side)
            for (int z = 0; z < f.nz; ++z) {
                shade(f.nx / 2, y, z, rgb);
                put((2 * f.nx + 2) * px, z, y, rgb);
            }
        }
        const std::string path = folder + "/" + bones[b].name + ".ppm";
        std::ofstream     out(path, std::ios::binary);
        if (!out) {
            std::fprintf(stderr, "could not write %s\n", path.c_str());
            return false;
        }
        out << "P6\n" << width << " " << height << "\n255\n";
        out.write(reinterpret_cast<const char*>(image.data()), static_cast<std::streamsize>(image.size()));
        std::printf("  %-22s %d samples, spacing %.1f mm, %dx%dx%d nodes at %.1f mm\n", bones[b].name.c_str(), f.samples, f.spacing * 1000.0f, f.nx,
                    f.ny, f.nz, f.cell * 1000.0f);
    }
    return true;
}

// --custom <bone> <dx> <dy> <dz> <moveTicks> <holdTicks> [pin ...]: one ad-hoc scenario, fully
// reported (verbose), for investigating a behaviour before it becomes a gated phase.
struct CustomSpec {
    bool     set = false;
    Scenario scenario;
};

/// The unit phases the report wants, by a key each (`--only "[unit]"` runs them all; `--only
/// "[unit] solver"` one).
void unitPhases(Report& report) {
    report.group("unit phases (no skeleton needed)");
    if (report.wants("[unit] euler")) {
        testEulerRoundTrip(report);
    }
    if (report.wants("[unit] graph")) {
        testSkeletonGraph(report);
    }
    if (report.wants("[unit] balance")) {
        testBalance(report);
    }
    if (report.wants("[unit] zero-euler")) {
        testZeroEulerIsBind(report);
    }
    if (report.wants("[unit] solver")) {
        testJointSolver(report);
    }
    if (report.wants("[unit] gates")) {
        testGateVerdict(report);
    }
    if (report.wants("[unit] roles")) {
        testRigRoles(report);
    }
    if (report.wants("[unit] names")) {
        testSegmentWords(report);
    }
    if (report.wants("[unit] accel-reader")) {
        testSoftBodyAccelReader(report);
    }
}

} // namespace

int main(int argc, char** argv) {
    // Unbuffered, so the harness's per-tick rows and the rig's stderr events interleave in order.
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    Report report;
    std::string skeletonPath;
    bool pathGiven = false;
    CustomSpec custom;
    int customReturnTicks = 0; // --return <ticks>: bring the cursor back to the start, then hold
    std::string skinSlices;    // --skin-slices <folder>
    if (const char* env = std::getenv("POSESTUDIO_IK_SKELETON")) {
        skeletonPath = env;
    }
    // An option that takes values and did not get them all is an error, not a skeleton path.
    const auto values = [&](int i, int count) {
        if (i + count >= argc) {
            usageError(std::string(argv[i]) + " needs " + std::to_string(count) + (count == 1 ? " value" : " values"));
        }
    };
    for (int i = 1; i < argc; ++i) {
        const auto is = [&](const char* option) { return std::strcmp(argv[i], option) == 0; };
        if (is("--verbose") || is("-v")) {
            report.verbose = true;
        } else if (is("--help") || is("-h")) {
            std::printf("%s", kUsage);
            return 0;
        } else if (is("--list")) {
            report.listing = true;
        } else if (is("--only")) {
            values(i, 1);
            report.only = argv[++i];
        } else if (is("--custom")) {
            values(i, 6);
            custom.set = true;
            custom.scenario.grab = argv[i + 1];
            const glm::vec3 offset(static_cast<float>(std::atof(argv[i + 2])),
                                   static_cast<float>(std::atof(argv[i + 3])),
                                   static_cast<float>(std::atof(argv[i + 4])));
            custom.scenario.path = pullPath(offset, std::atoi(argv[i + 5]), std::atoi(argv[i + 6]));
            i += 6;
            // (The pins: every following argument up to the next option - or up to one that names a
            // file, which is the skeleton dump written after the --custom block, not a bone.)
            while (i + 1 < argc && argv[i + 1][0] != '-' && !fileExists(argv[i + 1])) {
                custom.scenario.userPins.emplace_back(argv[++i]);
            }
            report.only = "custom";
            report.verbose = true;
        } else if (is("--pose")) {
            // --pose <bone> <x> <y> <z>: an FK pre-pose (Euler degrees) for --custom; repeatable.
            values(i, 4);
            custom.scenario.prePose.emplace_back(
                argv[i + 1], glm::vec3(static_cast<float>(std::atof(argv[i + 2])),
                                       static_cast<float>(std::atof(argv[i + 3])),
                                       static_cast<float>(std::atof(argv[i + 4]))));
            i += 4;
        } else if (is("--before")) {
            // --before <bone> <dx> <dy> <dz>: a drag made and RELEASED before the custom one
            // (repeatable, in order) — the custom drag starts from the pose it left.
            values(i, 4);
            PreludeDrag pre;
            pre.grab = argv[i + 1];
            pre.offset = glm::vec3(static_cast<float>(std::atof(argv[i + 2])),
                                   static_cast<float>(std::atof(argv[i + 3])),
                                   static_cast<float>(std::atof(argv[i + 4])));
            custom.scenario.before.push_back(pre);
            i += 4;
        } else if (is("--share")) {
            // --share <0..1>: grab the bone's BODY, that share of the way along its rigid limb
            // segment (what a click on the flesh takes hold of), instead of its joint.
            values(i, 1);
            custom.scenario.grabShare = static_cast<float>(std::atof(argv[++i]));
        } else if (is("--join")) {
            // --join <bone> <bone>: the two joints pinned TO EACH OTHER before the drag (repeatable).
            values(i, 2);
            custom.scenario.joined.emplace_back(argv[i + 1], argv[i + 2]);
            i += 2;
        } else if (is("--join-at")) {
            // --join-at <bone> <share> <bone> <share>: the PIN POINTS of the --join before it, each
            // moved onto that bone's limb segment, that share of the way along ("-" = at its joint).
            values(i, 4);
            custom.scenario.joinedPoints.resize(custom.scenario.joined.size());
            if (!custom.scenario.joinedPoints.empty()) {
                Scenario::JoinedPoints& points = custom.scenario.joinedPoints.back();
                points.boneA = std::string(argv[i + 1]) == "-" ? std::string() : argv[i + 1];
                points.shareA = std::strtof(argv[i + 2], nullptr);
                points.boneB = std::string(argv[i + 3]) == "-" ? std::string() : argv[i + 3];
                points.shareB = std::strtof(argv[i + 4], nullptr);
            }
            i += 4;
        } else if (is("--pin-after")) {
            // --pin-after: the pins go on after the --before drags ("sit her down, then pin the hips").
            custom.scenario.pinsAfterBefore = true;
        } else if (is("--ctrl")) {
            // --ctrl: the custom drag is made with Ctrl held (a scoped drag; the hips: the figure move).
            custom.scenario.scoped = true;
        } else if (is("--to-rest")) {
            // --to-rest: the custom drag takes the joint back to where it sat before the --before
            // drags (the given offset only says "move"; its ticks are kept).
            custom.scenario.toRest = true;
        } else if (is("--return")) {
            // --return <ticks>: after the hold, the cursor returns to where the drag began over
            // this many ticks and holds there 60 more — a there-and-back gesture.
            values(i, 1);
            customReturnTicks = std::atoi(argv[++i]);
        } else if (is("--skin-slices")) {
            // --skin-slices <folder>: the skin shell's fields as pictures (one .ppm a field: its three
            // middle slices), to LOOK at what the solve is asked to keep out of. Nothing else runs.
            values(i, 1);
            skinSlices = argv[++i];
        } else if (is("--hover")) {
            values(i, 1);
            custom.scenario.hover = static_cast<float>(std::atof(argv[++i]));
        } else if (is("--scale")) {
            values(i, 1);
            custom.scenario.scale = static_cast<float>(std::atof(argv[++i]));
        } else if (argv[i][0] == '-' && argv[i][1] != '\0') {
            usageError(std::string("unknown option ") + argv[i]);
        } else {
            if (pathGiven) {
                usageError("two skeleton dumps: " + skeletonPath + " and " + argv[i]);
            }
            skeletonPath = argv[i];
            pathGiven = true;
        }
    }

    if (report.listing) {
        // Nothing runs: every phase block is ASKED for its key (Report::wants records it) and the
        // keys are printed as they were asked - the code's own list, which cannot go stale.
        unitPhases(report);
        realPhases(report, {});
        std::printf("The phase keys, in the order the phases run. `--only <text>` runs every phase whose key\n"
                    "CONTAINS the text (kneel: all the kneel-... phases too); `--only =<key>` that key alone.\n\n");
        for (const auto& group : report.listed) {
            std::string line;
            for (const std::string& key : group.second) {
                line += (line.empty() ? "" : ", ") + key;
            }
            std::printf("  %-34s %s\n", group.first.c_str(), line.c_str());
        }
        return 0;
    }

    if (custom.set && customReturnTicks > 0 && !custom.scenario.path.empty()) {
        const int last = custom.scenario.path.back().tick;
        custom.scenario.path.push_back({last + customReturnTicks, glm::vec3(0.0f), "return"});
        custom.scenario.path.push_back({last + customReturnTicks + 60, glm::vec3(0.0f), "hold-return"});
    }
    unitPhases(report);

    std::vector<ArmatureBone> bones;
    if (skeletonPath.empty()) {
        report.skip("[real] figure phases", "no skeleton dump: pass a .skel path or set POSESTUDIO_IK_SKELETON");
    } else if (!Armature::loadDump(skeletonPath, bones) || bones.empty()) {
        report.skip("[real] figure phases", ("could not read " + skeletonPath).c_str());
        ++report.failedPhases;
    } else {
        std::printf("[info] skeleton %s: %zu bones\n", skeletonPath.c_str(), bones.size());
        if (loadBodyMesh(skeletonPath + ".mesh", g_bodyMesh)) {
            std::printf("[info] body mesh %s.mesh: %zu points (the volumes are fitted to it)\n",
                        skeletonPath.c_str(), g_bodyMesh.size());
        } else {
            std::printf("[info] no body mesh sidecar (%s.mesh): skeleton-sized volumes\n", skeletonPath.c_str());
        }
        if (!skinSlices.empty()) {
            return writeSkinSlices(bones, skinSlices) ? 0 : 1;
        }
        if (custom.set) {
            const RunResult r = runScenario(bones, custom.scenario, true);
            std::vector<Gate> gates{info("grab start y (m)", r.grabStart.y),
                                    info("grab start z (m)", r.grabStart.z),
                                    info("hip drop at release (m)", r.hipDropAtRelease),
                                    info("hip displacement (m)", r.hipDisp),
                                    info("head displacement (m)", r.headDisp),
                                    info("chest displacement (m)", r.chestDisp),
                                    info("grab rise (m)", r.grabEnd.y - r.grabStart.y),
                                    info("body-volume penetration, drag+settle (mm)", r.volumePenetrationMax * 1000.0),
                                    info("body-volume penetration at the end (mm)", r.volumePenetrationEnd * 1000.0),
                                    info("skin penetration as the drag began (mm)", r.skinPenetrationStart * 1000.0),
                                    info("skin penetration, drag+settle (mm)", r.skinPenetrationMax * 1000.0),
                                    info("skin penetration at the end (mm)", r.skinPenetrationEnd * 1000.0),
                                    info("... with the fingers counted, drag+settle (mm)", r.fingerPenetrationMax * 1000.0),
                                    info("... with the fingers counted, at the end (mm)", r.fingerPenetrationEnd * 1000.0),
                                    info("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0),
                                    info("contact drift, drag (mm)", r.contactDriftMaxDrag * 1000.0),
                                    info("contact drift, after (mm)", r.contactDriftMax * 1000.0),
                                    info("lowest contact vs floor (mm)", (r.contactMinY - r.contactBindMinY) * 1000.0),
                                    info("heel lift max (mm)", r.contactRiseMax * 1000.0),
                                    info("floor penetration (mm)", r.penetrationMax * 1000.0),
                                    info("lowest joint vs its bind height (mm)", r.minJointY * 1000.0),
                                    info("feet min y at the end (m)", r.feetMinY),
                                    info("steps", r.stepsTaken),
                                    info("suspended", r.suspended ? 1.0 : 0.0),
                                    info("user pin max distance (mm)", r.userPinDistMax * 1000.0),
                                    info("joined pins: worst change of a pair's distance (mm)", r.joinedDevMax * 1000.0),
                                    info("pins max / at mouse-up", r.pinsMax * 100 + r.pinsAtRelease),
                                    info("live pins max", r.livePinsMax),
                                    info("live pin slide (mm)", r.livePinSlideMax * 1000.0)};
            if (!r.ok) {
                gates.push_back(gateMin(("error: " + r.error).c_str(), 0.0, 1.0));
            }
            for (const auto& d : r.topEulerDeltas) {
                gates.push_back(info(("largest channel move: " + d.first + " (deg)").c_str(), d.second));
            }
            // Where a few named joints ended up at mouse-up (world height) — the floor checks. By
            // CANONICAL name (resolveBone): the literal reference names found nothing on the other
            // generations, and these rows were missing there.
            {
                Armature named;
                named.build(bones);
                for (const char* name : {"lHand", "rHand", "head", "lShin", "rShin"}) {
                    const int bone = resolveBone(named, name);
                    if (bone >= 0 && static_cast<std::size_t>(bone) < r.dragEndPos.size()) {
                        gates.push_back(info((std::string(name) + " y at mouse-up (m)").c_str(),
                                             r.dragEndPos[static_cast<std::size_t>(bone)].y));
                    }
                }
            }
            if (r.penetrationNode >= 0) {
                std::printf("         worst floor penetration: %s\n",
                            bones[static_cast<std::size_t>(r.penetrationNode)].name.c_str());
            }
            if (r.skinPenetrationProbe >= 0 && r.skinPenetrationField >= 0) {
                std::printf("         worst skin penetration: %s's skin in %s's (tick %d)\n",
                            bones[static_cast<std::size_t>(r.skinPenetrationProbe)].name.c_str(),
                            bones[static_cast<std::size_t>(r.skinPenetrationField)].name.c_str(), r.skinPenetrationTick);
            }
            report.phase("[custom] " + custom.scenario.grab, gates);
        } else {
            realPhases(report, bones);
        }
    }

    std::printf("\n%d phase(s): %d failed, %d skipped\n", report.phases, report.failedPhases,
                report.skippedPhases);
    return report.failedPhases == 0 ? 0 : 1;
}
