// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanwindow_script_metrics.cpp
 * @brief The scripted in-app test's METRICS — the numbers `expect` asserts on — and `report`.
 *
 * One of the three files of the script runner on VulkanWindow (see vulkanwindow_script.cpp, the
 * step driver, and ikscript.h). scriptMetric hands a name to the family that owns it — the
 * document's, the pictures', the Materials tab's, the widgets', and what is read off the figure —
 * and each family reads what a user would see, off the same state the application shows it from.
 * The metrics of a feature that has a translation unit of its own are forwarded there (`traced.`,
 * `toon.`, `lamp`). tools/ikscripts/README.md lists the metrics: one added here is added there.
 */

#include "vulkanwindow.h"

#include "colorcurves.h"
#include "ikscript.h"
#include "rendering/vulkanrenderer.h"
#include "enhanceservice.h" // the scripted `enhanceloaded`
#include "rendersession.h" // the scripted `renderactive`
#include "scene/armature.h"
#include "scene/ik/ikrig.h"
#include "scene/mesh.h"
#include "scene/model.h"
#include "scene/scene.h"
#include "smoothnormals.h" // the scripted `matfaceted`
#include "figuredata.h"    // (FigureFitBasis: her scale, for the cover's reading)
#include "wearablecover.h" // the scripted `haircover…`
#include "vulkanwindow_script_detail.h"

#include <QDir>
#include <QFileInfo>
#include <QImage>

#include <algorithm>
#include <cmath>
#include <string>

namespace pose {

using namespace scriptdetail;

namespace {

/// How far two pictures of one size are apart: the mean difference of their channels, 0-255.
/// -1 where either is missing or their sizes differ.
double meanDifference(const QImage& a, const QImage& b) {
    if (a.isNull() || b.isNull() || a.size() != b.size()) {
        return -1.0;
    }
    const QImage x = a.convertToFormat(QImage::Format_RGB888);
    const QImage y = b.convertToFormat(QImage::Format_RGB888);
    double       total = 0.0;
    for (int row = 0; row < x.height(); ++row) {
        const uchar* p = x.constScanLine(row);
        const uchar* q = y.constScanLine(row);
        for (int i = 0; i < 3 * x.width(); ++i) {
            total += std::abs(static_cast<int>(p[i]) - static_cast<int>(q[i]));
        }
    }
    return total / (3.0 * static_cast<double>(x.width()) * static_cast<double>(x.height()));
}

/// How ALIKE two pictures' changes are: the correlation, -1..1, of (a - base) with (b - base)
/// over the brightness of every pixel — what two pictures of one view ADD to a third. Where a
/// relief is shaded, +1 is the same relief lit the same way and -1 the relief turned over,
/// whatever their strengths. 0 where a picture is missing, sizes differ, or nothing changed.
double changeCorrelation(const QImage& a, const QImage& b, const QImage& base) {
    if (a.isNull() || b.isNull() || base.isNull() || a.size() != b.size() || a.size() != base.size()) {
        return 0.0;
    }
    const QImage x = a.convertToFormat(QImage::Format_RGB888);
    const QImage y = b.convertToFormat(QImage::Format_RGB888);
    const QImage z = base.convertToFormat(QImage::Format_RGB888);
    double       sx = 0.0, sy = 0.0, sxx = 0.0, syy = 0.0, sxy = 0.0, n = 0.0;
    for (int row = 0; row < x.height(); ++row) {
        const uchar* p = x.constScanLine(row);
        const uchar* q = y.constScanLine(row);
        const uchar* r = z.constScanLine(row);
        for (int i = 0; i < x.width(); ++i) {
            const double zero = r[3 * i] + r[3 * i + 1] + r[3 * i + 2];
            const double u = p[3 * i] + p[3 * i + 1] + p[3 * i + 2] - zero;
            const double v = q[3 * i] + q[3 * i + 1] + q[3 * i + 2] - zero;
            sx += u;
            sy += v;
            sxx += u * u;
            syy += v * v;
            sxy += u * v;
            n += 1.0;
        }
    }
    const double cov = sxy - sx * sy / n;
    const double var = (sxx - sx * sx / n) * (syy - sy * sy / n);
    return var > 0.0 ? cov / std::sqrt(var) : 0.0;
}

/// Whether two pictures can be compared: both there, at one size.
bool comparable(const QImage& a, const QImage& b) {
    return !a.isNull() && !b.isNull() && a.size() == b.size();
}

/// Whether the last press recorded where @p bone stood — false before any press of the run, and
/// for a bone the figure does not have: `moved.<bone>`, `hips` and `head` then have NO value (the
/// expectation fails) where they used to read 0, a travel nothing was measured for.
bool recordedAtPress(const IkScript& s, int bone) {
    return bone >= 0 && static_cast<std::size_t>(bone) < s.pressPositions.size();
}

/// How far @p bone has moved since the press (mm), 0 for a bone the press did not record.
double movedSincePress(const Armature& arm, const IkScript& s, int bone) {
    return bone >= 0 && static_cast<std::size_t>(bone) < s.pressPositions.size()
               ? glm::length(arm.boneWorldPosition(static_cast<std::size_t>(bone)) -
                             s.pressPositions[static_cast<std::size_t>(bone)]) * 1000.0
               : 0.0;
}

/// The unit direction from @p bone's joint to its LONGEST child's (what `hang` and `swing` read a
/// limb's direction off). False for a bone with no child, or none a tenth of a millimetre away.
bool longestChildDirection(const Armature& arm, int bone, glm::vec3& direction) {
    int   child = -1;
    float longest = 0.0f;
    for (std::size_t i = 0; i < arm.boneCount(); ++i) {
        if (arm.boneParent(i) != bone) {
            continue;
        }
        const float len = glm::length(arm.boneWorldPosition(i) - arm.boneWorldPosition(static_cast<std::size_t>(bone)));
        if (len > longest) {
            longest = len;
            child = static_cast<int>(i);
        }
    }
    if (child < 0 || longest < 1.0e-4f) {
        return false;
    }
    direction = (arm.boneWorldPosition(static_cast<std::size_t>(child)) - arm.boneWorldPosition(static_cast<std::size_t>(bone))) / longest;
    return true;
}

} // namespace

/// A NUMBER A SCRIPT CAN `expect` ON, by its name; false for a name nothing knows (the
/// expectation then FAILS). The names and what each reads are tools/ikscripts/README.md's
/// "Metrics" table — the one list, kept there. Here a name goes to the family that owns it:
///   traced.*                          the Rendered mode       (scriptTracedMetric, vulkanwindow_traced.cpp)
///   toon.*                            the cartoon renderer    (scriptToonMetric, vulkanwindow_toon.cpp)
///   post.*                            the post processing     (scriptPostMetric, vulkanwindow_post.cpp)
///   lamps, lampselected, lamp.*       the light objects       (scriptLampMetric, vulkanwindow_lights.cpp)
///   backdrop.*                        the image backdrop      (scriptBackdropMetric, vulkanwindow_backdrop.cpp)
///   light.*                           the Environment tab's dials, by their keys (lightingsettings.h's tables)
///   figures, dirty, shademode, selection, exists.*, count.*   the document and the run's folder
///   shot.*, render.*, matfile.*, matpreset.*, maticon.*       pictures read as numbers
///   zones, zone, zonename.*, matselected, mathidden, mat.*, matimported.*, matmap.*, mattex.*, matstore.*,
///   matfaceted …, overlays, overlayzones, overlay.*, metalbaked         the Materials tab
///   selstyle.*, uicount.*, uivalue.*, uienabled.*, uivisible.*,         the widgets
///   uitipwidth.*, uitiplines.*
///   everything else                   read off the figure     (scriptFigureMetric: the Figure rows,
///                                     the drag, the joints, the dials, the soft body, the folds)
bool VulkanWindow::scriptMetric(const QString& name, double& value) {
    // THE RENDERED MODE: traced.on / .shown / .done / .sample / .samples / .updates / .scenes / .held.
    if (name.startsWith(QLatin1String("traced."), Qt::CaseInsensitive)) {
        return scriptTracedMetric(name, value);
    }
    // THE CARTOON RENDERER: toon.<key>, toon.<color>.<r|g|b>, toon.style … (scriptToonMetric).
    if (name.startsWith(QLatin1String("toon."), Qt::CaseInsensitive)) {
        return scriptToonMetric(name, value);
    }
    // THE POST PROCESSING: post.<key> (scriptPostMetric).
    if (name.startsWith(QLatin1String("post."), Qt::CaseInsensitive)) {
        return scriptPostMetric(name, value);
    }
    // THE IMAGE BACKDROP: backdrop.on / .image / .mode / .width / .height / .failed.
    if (name.startsWith(QLatin1String("backdrop."), Qt::CaseInsensitive)) {
        return scriptBackdropMetric(name, value);
    }
    // THE ENVIRONMENT TAB'S DIALS: light.<key>, any dial by its key in lightingsettings.h's
    // tables (a switch reads 0 / 1, a choice its index) — what the tab's last gesture left.
    if (name.startsWith(QLatin1String("light."), Qt::CaseInsensitive)) {
        const QString           key = name.mid(6);
        const LightingSettings& lighting = m_deferred.lighting;
        const auto              named = [&key](const char* k) { return key.compare(QLatin1String(k), Qt::CaseInsensitive) == 0; };
        for (const LightingFloat& dial : kLightingFloats) {
            if (named(dial.key)) {
                value = lighting.*dial.member;
                return true;
            }
        }
        for (const LightingSwitch& dial : kLightingSwitches) {
            if (named(dial.key)) {
                value = (lighting.*dial.member) ? 1.0 : 0.0;
                return true;
            }
        }
        for (const LightingChoice& dial : kLightingChoices) {
            if (named(dial.key)) {
                value = lighting.*dial.member;
                return true;
            }
        }
        return false;
    }
    // THE LIGHT OBJECTS: lamps, lampselected, lamp.<n>.<field> (scriptLampMetric).
    if (name.startsWith(QLatin1String("lamp"), Qt::CaseInsensitive)) {
        return scriptLampMetric(name, value);
    }
    // THE SCENE PANEL: outline.<quantity> (scriptOutlineMetric).
    if (name.startsWith(QLatin1String("outline."), Qt::CaseInsensitive)) {
        return scriptOutlineMetric(name, value);
    }
    // THE SCENE CAMERAS AND THE VIEWS: cameras, camerashown, cameraview, camera.<n>.<field>,
    // view, view.<quantity> (scriptCameraMetric).
    if (name.startsWith(QLatin1String("camera"), Qt::CaseInsensitive) || name.compare(QLatin1String("view"), Qt::CaseInsensitive) == 0 ||
        name.startsWith(QLatin1String("view."), Qt::CaseInsensitive)) {
        return scriptCameraMetric(name, value);
    }
    // Every other name belongs to one family — asked in turn; the last takes what is read off the figure.
    bool mine = false;
    bool known = scriptDocumentMetric(name, value, mine);
    if (mine) {
        return known;
    }
    known = scriptPictureMetric(name, value, mine);
    if (mine) {
        return known;
    }
    known = scriptMaterialMetric(name, value, mine);
    if (mine) {
        return known;
    }
    known = scriptUiMetric(name, value, mine);
    if (mine) {
        return known;
    }
    known = scriptHairMetric(name, value, mine);
    if (mine) {
        return known;
    }
    return scriptFigureMetric(name, value);
}

/// THE HAIR (armaturehair.cpp): hairjoints, hairguides, hairfree, hairropes, hairropeshung, hairriders, hairsolidriders, hairstray, hairswing, hairswingmax, hairfloat, hairfloatmax, hairoff, hairoffmax,
/// hairdepth, hairfloor, hairmeshlow, hairmoving, hairshade, hairshadedeep — of the ACTIVE figure (the posing target, so a
/// hair selected is read too) read TOGETHER with every piece attached to her: her own card hair
/// or a VRM's chains are in her model, a hair preset fitted onto her is a model of its own.
bool VulkanWindow::scriptHairMetric(const QString& name, double& value, bool& mine) {
    const QString key = name.toLower();
    mine = key.startsWith(QLatin1String("hair"));
    if (!mine || !m_renderer) {
        return false;
    }
    const int figure = scene().activeFigureIndex();
    if (figure < 0) {
        return false;
    }
    std::vector<const Armature*> arms{&scene().modelAt(static_cast<std::size_t>(figure))->armature()};
    for (const int piece : scene().attachmentsOf(figure)) {
        arms.push_back(&scene().modelAt(static_cast<std::size_t>(piece))->armature());
    }
    if (key == QLatin1String("hairjoints")) {
        // Its joints after the bones (0: no card hair, or none that hangs) ...
        std::size_t joints = 0;
        for (const Armature* arm : arms) {
            joints += arm->hairSim().jointCount();
        }
        value = static_cast<double>(joints);
    } else if (key == QLatin1String("hairguides") || key == QLatin1String("hairfree")) {
        // ... its guide chains, and how many of them hang (the rest ride the head) ...
        int guides = 0, free = 0;
        for (const Armature* arm : arms) {
            for (const hair::Guide& g : arm->hairSim().guides()) {
                ++guides;
                free += g.free() ? 1 : 0;
            }
        }
        value = static_cast<double>(key == QLatin1String("hairguides") ? guides : free);
    } else if (key == QLatin1String("hairropes") || key == QLatin1String("hairropeshung")) {
        // ... its ROPES (braids: hair bound into one body — a chain of the hairstyle's own bones, or
        // a braid read from its own shape), and how many of them hang ...
        int ropes = 0, hung = 0;
        for (const Armature* arm : arms) {
            for (const hair::Guide& g : arm->hairSim().guides()) {
                ropes += g.rope ? 1 : 0;
                hung += g.rope && g.free() ? 1 : 0;
            }
        }
        value = static_cast<double>(key == QLatin1String("hairropes") ? ropes : hung);
    } else if (key == QLatin1String("hairriders") || key == QLatin1String("hairsolidriders") || key == QLatin1String("hairstray")) {
        // ... what rides hair that hangs — cards (flyaways, tufts) and solid pieces (beads, ties) —
        // and the hair's vertices far from the head that hang from nothing (hair::Build) ...
        int riders = 0, solid = 0, stray = 0;
        for (const Armature* arm : arms) {
            riders += arm->hairRiders();
            solid += arm->hairSolidRiders();
            stray += arm->hairStrayVertices();
        }
        value = static_cast<double>(key == QLatin1String("hairriders") ? riders : key == QLatin1String("hairsolidriders") ? solid : stray);
    } else if (key == QLatin1String("hairswing") || key == QLatin1String("hairswingmax")) {
        // ... how far its free nodes stand from where they would ride the head rigidly, mm, on
        // average and at most (0 with the hair off: it rides the head) ...
        double sum = 0.0;
        float  most = 0.0f;
        int    nodes = 0;
        for (const Armature* arm : arms) {
            float mean = 0.0f, armMost = 0.0f;
            int   count = 0;
            arm->hairSwingMm(mean, armMost, &count);
            sum += static_cast<double>(mean) * count;
            nodes += count;
            most = std::max(most, armMost);
        }
        value = key == QLatin1String("hairswing") ? (nodes > 0 ? sum / nodes : 0.0) : static_cast<double>(most);
    } else if (key == QLatin1String("hairfloat") || key == QLatin1String("hairfloatmax")) {
        // ... how far its free hair that nothing holds stands from hanging, degrees, on average
        // and at most (hair::Sim::floating: hair that keeps a tilted head's tilt reads the tilt) ...
        double sum = 0.0;
        float  most = 0.0f;
        int    segments = 0;
        for (const Armature* arm : arms) {
            float mean = 0.0f, armMost = 0.0f;
            int   count = 0;
            arm->hairFloatDeg(mean, armMost, &count);
            sum += static_cast<double>(mean) * count;
            segments += count;
            most = std::max(most, armMost);
        }
        value = key == QLatin1String("hairfloat") ? (segments > 0 ? sum / segments : 0.0) : static_cast<double>(most);
    } else if (key == QLatin1String("hairlean") || key == QLatin1String("hairleanmax")) {
        // ... how far each free lock's hanging part, where nothing pushes it, stands from PLUMB,
        // degrees, on average and at most over the locks (hair::Sim::leaning) ...
        double sum = 0.0;
        float  most = 0.0f;
        int    locks = 0;
        for (const Armature* arm : arms) {
            float mean = 0.0f, armMost = 0.0f;
            int   count = 0;
            arm->hairLeanDeg(mean, armMost, &count);
            sum += static_cast<double>(mean) * count;
            locks += count;
            most = std::max(most, armMost);
        }
        value = key == QLatin1String("hairlean") ? (locks > 0 ? sum / locks : 0.0) : static_cast<double>(most);
    } else if (key == QLatin1String("hairoff") || key == QLatin1String("hairoffmax")) {
        // ... how far its free hair stands from its styled place re-hung for the head as it
        // stands, mm, on average and at most (hair::Sim::fromHang: what it still has to travel
        // to hang, or what the body keeps it from) ...
        double sum = 0.0;
        float  most = 0.0f;
        int    nodes = 0;
        for (const Armature* arm : arms) {
            float mean = 0.0f, armMost = 0.0f;
            int   count = 0;
            arm->hairOffHangMm(mean, armMost, &count);
            sum += static_cast<double>(mean) * count;
            nodes += count;
            most = std::max(most, armMost);
        }
        value = key == QLatin1String("hairoff") ? (nodes > 0 ? sum / nodes : 0.0) : static_cast<double>(most);
    } else if (key == QLatin1String("hairkept")) {
        // ... whether the last pose that ARRIVED (an undo, a pose file, a reset) left the hair where
        // it lay (1) or put it at rest anew (0): Armature::reposeHair ...
        value = arms.front()->hairKeptAtLastJump() ? 1.0 : 0.0;
    } else if (key.startsWith(QLatin1String("haircover"))) {
        // ... THE COVER (import/figure/wearablecover.h), read on the skin AS DRAWN: her opaque,
        // unmasked zones and every cap she wears (a zone that covers her skin), each posed by the
        // vertex stage on the CPU (Model::bakePosedMesh: skin, correctives, soft-body fields), her
        // skin read against the caps by the fit's own reading. haircover = the cap zones,
        // haircoverunder = her skin's vertices under a cap, haircoverthrough = of them, those
        // standing OUTSIDE it (her skin shows there), haircoverdeepest / haircovernearest = how
        // far the worst of those stands out and the least gap under a cap, mm ...
        Model* her = scene().modelOrNull(figure);
        std::vector<glm::vec3> skin, skinNormals, cover;
        std::vector<uint32_t>  coverTriangles;
        int zones = 0;
        Model::PosedMesh posed;
        for (std::size_t i = 0; her && i < her->meshCount(); ++i) {
            const Mesh& m = her->mesh(i);
            if (m.isTransparent() || m.hasOpacityMask() || !her->bakePosedMesh(i, posed)) {
                continue;
            }
            skin.insert(skin.end(), posed.positions.begin(), posed.positions.end());
            skinNormals.insert(skinNormals.end(), posed.normals.begin(), posed.normals.end());
        }
        for (const int piece : scene().attachmentsOf(figure)) {
            Model* worn = scene().modelOrNull(piece);
            for (std::size_t i = 0; worn && i < worn->meshCount(); ++i) {
                if (!worn->mesh(i).coversSkin() || !worn->bakePosedMesh(i, posed)) {
                    continue;
                }
                ++zones;
                const auto base = static_cast<uint32_t>(cover.size());
                cover.insert(cover.end(), posed.positions.begin(), posed.positions.end());
                for (const uint32_t index : posed.indices) {
                    coverTriangles.push_back(base + index);
                }
            }
        }
        const float scale = her && her->fitBasis() ? her->fitBasis()->figureScale : 1.0f;
        const CoverReading read = cover.empty() ? CoverReading{}
                                                : readCover(skin, skinNormals, cover, coverTriangles, 0.01f * scale);
        if (key == QLatin1String("haircover")) {
            value = static_cast<double>(zones);
        } else if (key == QLatin1String("haircoverunder")) {
            value = static_cast<double>(read.under);
        } else if (key == QLatin1String("haircoverthrough")) {
            value = static_cast<double>(read.through);
        } else if (key == QLatin1String("haircoverdeepest")) {
            value = 1000.0 * static_cast<double>(read.deepest);
        } else if (key == QLatin1String("haircovernearest")) {
            value = 1000.0 * static_cast<double>(read.nearest);
        } else {
            return false;
        }
    } else if (key == QLatin1String("hairdepth")) {
        // ... how much deeper than as modelled any of its nodes stands inside the body's skin, mm
        // (and, when it is a millimetre or more, which node it is: said in the log) ...
        float       worst = 0.0f;
        std::string where;
        for (const Armature* arm : arms) {
            std::string armWhere;
            const float depth = arm->hairDepthMm(&armWhere);
            if (depth > worst) {
                worst = depth;
                where = armWhere;
            }
        }
        value = static_cast<double>(worst);
        if (value >= 1.0 && !where.empty()) {
            say("[ikscript]   hairdepth: %s\n", where.c_str());
        }
    } else if (key == QLatin1String("hairfloor")) {
        // ... how high its lowest node stands over the floor, mm ...
        bool  any = false;
        float lowest = 0.0f;
        for (const Armature* arm : arms) {
            if (arm->hairSim().jointCount() == 0) {
                continue;
            }
            const float floor = arm->hairFloorMm();
            lowest = any ? std::min(lowest, floor) : floor;
            any = true;
        }
        value = static_cast<double>(lowest);
    } else if (key == QLatin1String("hairmeshlow")) {
        // ... how high its lowest point AS DRAWN stands over the floor (the cards round the nodes), mm ...
        float lowestY = 0.0f;
        if (!scene().figureHairLowest(lowestY)) {
            return false;
        }
        value = static_cast<double>(lowestY) * 1000.0;
    } else if (key == QLatin1String("hairshade") || key == QLatin1String("hairshadedeep")) {
        // ... how many of HER vertices what is fitted onto her shades (Model::refreshAttachmentOcclusion:
        // a factor under 0.99 on the light around them), and the deepest of those factors (1: none) ...
        const Model* her = scene().modelAt(static_cast<std::size_t>(figure));
        std::size_t  shaded = 0;
        float        deepest = 1.0f;
        for (std::size_t m = 0; m < her->meshCount(); ++m) {
            for (const float factor : her->mesh(m).occlusionFactor()) {
                shaded += factor < 0.99f ? 1u : 0u;
                deepest = std::min(deepest, factor);
            }
        }
        value = key == QLatin1String("hairshade") ? static_cast<double>(shaded) : static_cast<double>(deepest);
    } else if (key == QLatin1String("hairmoving")) {
        // ... and whether it still moves.
        bool moving = false;
        for (const Armature* arm : arms) {
            moving = moving || arm->hairSim().moving();
        }
        value = moving ? 1.0 : 0.0;
    } else {
        mine = false;
        return false;
    }
    return true;
}

/// The document and the run's folder: figures, dirty, shademode, selection, exists.<path>, count.<glob>.
/// @p mine false when the name is none of them (as for every family below).
bool VulkanWindow::scriptDocumentMetric(const QString& name, double& value, bool& mine) {
    IkScript&       s = *m_script;
    mine = true;
    // (The document metrics need no figure: an empty scene is what they are asked about.)
    if (name.compare(QLatin1String("figures"), Qt::CaseInsensitive) == 0) {
        value = m_renderer ? static_cast<double>(scene().modelCount()) : 0.0;
        return true;
    }
    if (name.compare(QLatin1String("dirty"), Qt::CaseInsensitive) == 0) {
        value = isProjectDirty() ? 1.0 : 0.0;
        return true;
    }
    if (name.compare(QLatin1String("parkedmodels"), Qt::CaseInsensitive) == 0) {
        value = static_cast<double>(parkedModelCount()); // deleted models the history keeps alive for Undo
        return true;
    }
    if (name.compare(QLatin1String("hover"), Qt::CaseInsensitive) == 0 ||
        name.compare(QLatin1String("hovermodel"), Qt::CaseInsensitive) == 0) {
        // THE HOVER HIGHLIGHT: the hovered joint's bone index / its figure's model index (-1: none).
        int model = -1;
        int bone = -1;
        scene().hoverJoint(model, bone);
        value = name.compare(QLatin1String("hover"), Qt::CaseInsensitive) == 0 ? bone : model;
        return true;
    }
    if (name.compare(QLatin1String("hairshading"), Qt::CaseInsensitive) == 0) {
        // 1 while a fitted hair's shading is being baked or waited for (VulkanWindow::syncHairShade).
        value = hairShadePending() ? 1.0 : 0.0;
        return true;
    }
    if (name.compare(QLatin1String("wearables"), Qt::CaseInsensitive) == 0) {
        // The pieces (hair) attached to the figure being posed (0 without one: vulkanwindow_hair.cpp).
        const int index = m_renderer ? scene().activeFigureIndex() : -1;
        value = index >= 0 ? static_cast<double>(scene().attachmentsOf(index).size()) : 0.0;
        return true;
    }
    if (name.compare(QLatin1String("selectionattached"), Qt::CaseInsensitive) == 0) {
        // 1 while the selection is a piece ATTACHED to a figure (her hair), else 0.
        value = m_renderer && scene().attachedToIndex(scene().selectedModelIndex()) >= 0 ? 1.0 : 0.0;
        return true;
    }
    if (name.compare(QLatin1String("shademode"), Qt::CaseInsensitive) == 0) {
        // shademode: the viewport's shade mode — the picker's row, as `shade <row>` sets it
        // (0 = PBR Shaded; scene/shademode.h). What a project saved in a mode opens in.
        value = static_cast<double>(shadeMode());
        return true;
    }
    if (name.compare(QLatin1String("selection"), Qt::CaseInsensitive) == 0) {
        value = m_renderer ? static_cast<double>(scene().selectedModelIndex()) : -1.0; // -1 = nothing selected
        return true;
    }
    if (name.startsWith(QLatin1String("exists."), Qt::CaseInsensitive)) {
        // exists.<path>: 1 when that file or folder is in the run's folder (the path is
        // relative to it and may hold dots and slashes, no spaces).
        value = QFileInfo::exists(s.absoluteRunPath(name.mid(7))) ? 1.0 : 0.0;
        return true;
    }
    if (name.startsWith(QLatin1String("count."), Qt::CaseInsensitive)) {
        // count.<folder>/<pattern>: how many files and folders of that folder of the run's
        // folder match the pattern (`*`, `?`) — for names a script cannot spell (a space).
        const QFileInfo what(s.absoluteRunPath(name.mid(6)));
        value = static_cast<double>(what.absoluteDir().entryList({what.fileName()}, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot).size());
        return true;
    }
    mine = false;
    return false;
}

/// How much FINE DETAIL @p image holds: the root-mean-square step of brightness (the three
/// colors' mean, in display levels) between a pixel and its right and lower neighbours. The same
/// picture out of focus holds less — the SQUARE is what says so: a blurred edge is as many levels
/// high as a sharp one, spread over more pixels, so the plain mean step of the two is the same.
/// (`shot.detail`, `render.detail`.)
static double pictureDetail(const QImage& image) {
    const auto luma = [&](int x, int y) {
        const QRgb p = image.pixel(x, y);
        return (qRed(p) + qGreen(p) + qBlue(p)) / 3.0;
    };
    double sum = 0.0;
    for (int y = 0; y + 1 < image.height(); ++y) {
        for (int x = 0; x + 1 < image.width(); ++x) {
            const double here = luma(x, y);
            const double right = luma(x + 1, y) - here;
            const double below = luma(x, y + 1) - here;
            sum += right * right + below * below;
        }
    }
    return std::sqrt(sum / (2.0 * (image.width() - 1) * (image.height() - 1)));
}

/// Pictures read as numbers: shot., matfile., maticon., render.
bool VulkanWindow::scriptPictureMetric(const QString& name, double& value, bool& mine) {
    IkScript&       s = *m_script;
    mine = true;
    // THE LAST SHOT's picture, read as numbers: `shot.darkest` — its darkest pixel's brightness
    // (the three channels' mean, 0-255) — and `shot.below.<n>` — how many of its pixels are
    // darker than n. For a view framed so that everything in it is bright, they catch a dark
    // line that should not be there (a silhouette blended with the backdrop instead of with
    // the Gaussian splats behind it: tools/ikscripts/splats/edge.txt). UNKNOWN before any shot,
    // as the two comparisons are without the pictures they compare: a number read off nothing
    // (-1, or a correlation of 0) passed every `<` gate.
    if (name.startsWith(QLatin1String("shot."), Qt::CaseInsensitive)) {
        const QString what = name.mid(5).toLower();
        if (what == QLatin1String("fromref")) {
            value = meanDifference(s.shotImage, s.shotReference); // (see `shotref`)
            return comparable(s.shotImage, s.shotReference);
        }
        if (what == QLatin1String("likeref")) {
            value = changeCorrelation(s.shotImage, s.shotReference, s.shotBase); // (see `shotbase`)
            return comparable(s.shotImage, s.shotReference) && comparable(s.shotImage, s.shotBase);
        }
        // shot.detail: how much fine detail the shot holds (pictureDetail: the Rendered mode's
        // picture through a camera whose depth of field blurs it holds less).
        if (what == QLatin1String("detail")) {
            if (s.shotImage.width() < 2 || s.shotImage.height() < 2) {
                return false;
            }
            value = pictureDetail(s.shotImage);
            return true;
        }
        // shot.px.<r|g|b>.<x>.<y>: the shot at x, y percent of its width and height — the mean of
        // a 5 × 5 block, 8-bit display values (lum: the three channels' mean).
        if (what.startsWith(QLatin1String("px."))) {
            const QStringList part = what.mid(3).split(QLatin1Char('.'));
            const int         channel = part.isEmpty() ? -1 : channelIndex(part[0]);
            if (part.size() != 3 || (channel < 0 && part[0] != QLatin1String("lum")) || channel == 3 || s.shotImage.isNull()) {
                return false;
            }
            const int w = s.shotImage.width();
            const int h = s.shotImage.height();
            const int cx = std::clamp(static_cast<int>(part[1].toDouble() / 100.0 * w), 2, w - 3);
            const int cy = std::clamp(static_cast<int>(part[2].toDouble() / 100.0 * h), 2, h - 3);
            double    sum = 0.0;
            for (int y = cy - 2; y <= cy + 2; ++y) {
                const uchar* row = s.shotImage.constScanLine(y); // (RGB888)
                for (int x = cx - 2; x <= cx + 2; ++x) {
                    sum += channel < 0 ? (row[3 * x] + row[3 * x + 1] + row[3 * x + 2]) / 3.0 : row[3 * x + channel];
                }
            }
            value = sum / 25.0;
            return true;
        }
        // ... and their twins for a view in which nothing should be bright: `shot.brightest` and
        // `shot.above.<n>` (a white glint or a flare on dark hair: tools/ikscripts/hair/fibres.txt).
        const bool    darkest = what == QLatin1String("darkest");
        const bool    brightest = what == QLatin1String("brightest");
        const bool    isBelow = what.startsWith(QLatin1String("below."));
        const bool    isAbove = what.startsWith(QLatin1String("above."));
        bool          numbered = false;
        const double  limit = (isBelow || isAbove) ? what.mid(6).toDouble(&numbered) : 0.0;
        if ((!darkest && !brightest && !numbered) || s.shotImage.isNull()) {
            return false;
        }
        double least = 255.0;
        double most = 0.0;
        double below = 0.0;
        double above = 0.0;
        for (int y = 0; y < s.shotImage.height(); ++y) {
            const uchar* row = s.shotImage.constScanLine(y); // (RGB888: three bytes a pixel)
            for (int x = 0; x < s.shotImage.width(); ++x) {
                const double brightness = (row[3 * x] + row[3 * x + 1] + row[3 * x + 2]) / 3.0;
                least = std::min(least, brightness);
                most = std::max(most, brightness);
                below += brightness < limit ? 1.0 : 0.0;
                above += brightness > limit ? 1.0 : 0.0;
            }
        }
        value = darkest ? least : brightest ? most : isAbove ? above : below;
        return true;
    }
    // THE LAST `savematerial` / `applymaterial`: matfile.ok, matfile.embedded, matfile.missing,
    // matfile.copied, matfile.reused, matfile.written, matfile.linked, matfile.relocated;
    // maticon.ok, maticon.engine (1 = the render engine made it), maticon.size, and the icon's
    // pixel at a place given in percent of its width and height: maticon.<r|g|b|a>.<x>.<y>.
    if (name.startsWith(QLatin1String("matfile."), Qt::CaseInsensitive)) {
        const QString what = name.mid(8).toLower();
        const struct {
            const char*   name;
            const double* value;
        } counts[] = {
            {"ok", &s.matFileOk},           {"embedded", &s.matFileEmbedded},   {"missing", &s.matFileMissing},
            {"copied", &s.matFileCopied},   {"reused", &s.matFileReused},       {"written", &s.matFileWritten},
            {"linked", &s.matFileLinked},   {"relocated", &s.matFileRelocated}, {"materials", &s.matFileMaterials},
            {"notes", &s.matFileNotes},
        };
        for (const auto& count : counts) {
            if (what == QLatin1String(count.name)) {
                value = *count.value;
                return true;
            }
        }
        return false; // (a name that is none of them — `matfile.mising` — used to read 0)
    }
    // THE LAST `applymaterial` OF A MATERIAL PRESET: matpreset.surfaces, .matched, .zones,
    // .models, .unmatched, .inert (VulkanWindow::MaterialPresetReport).
    if (name.startsWith(QLatin1String("matpreset."), Qt::CaseInsensitive)) {
        const QString what = name.mid(10).toLower();
        const struct {
            const char*   name;
            const double* value;
        } counts[] = {
            {"surfaces", &s.matPresetSurfaces}, {"matched", &s.matPresetMatched},     {"zones", &s.matPresetZones},
            {"models", &s.matPresetModels},     {"unmatched", &s.matPresetUnmatched}, {"inert", &s.matPresetInert},
        };
        for (const auto& count : counts) {
            if (what == QLatin1String(count.name)) {
                value = *count.value;
                return true;
            }
        }
        return false;
    }
    if (name.startsWith(QLatin1String("maticon."), Qt::CaseInsensitive)) {
        const QStringList part = name.mid(8).toLower().split(QLatin1Char('.'));
        if (part[0] == QLatin1String("ok")) {
            value = s.matIconOk;
        } else if (part[0] == QLatin1String("engine")) {
            value = s.matIconEngine;
        } else if (part[0] == QLatin1String("size")) {
            value = s.matIcon.isNull() ? 0.0 : s.matIcon.width();
        } else if (const int c = channelIndex(part[0]); c >= 0 && part.size() >= 3 && !s.matIcon.isNull()) {
            const int  x = qBound(0, static_cast<int>(part[1].toDouble() / 100.0 * s.matIcon.width()), s.matIcon.width() - 1);
            const int  y = qBound(0, static_cast<int>(part[2].toDouble() / 100.0 * s.matIcon.height()), s.matIcon.height() - 1);
            const QRgb p = s.matIcon.pixel(x, y);
            value = c == 0 ? qRed(p) : c == 1 ? qGreen(p) : c == 2 ? qBlue(p) : qAlpha(p);
        } else {
            return false; // (no icon to read a pixel of, a name that is none, a channel that is not r / g / b / a)
        }
        return true;
    }
    // renderactive: how many final renders run in the process now — the Render window's, a
    // scripted one, an AI Enhance pass (RenderSession::activeRenders; the Rendered mode's is none).
    if (name.compare(QLatin1String("renderactive"), Qt::CaseInsensitive) == 0) {
        value = RenderSession::activeRenders();
        return true;
    }
    // enhanceloaded: 1 while the AI Enhance helper holds a model (kept loaded between renders: THE
    // CARD in enhanceservice.h); enhancedevices: how many devices it has said it can run on;
    // enhanceonprocessor: 1 when its last model was loaded on the processor (the Device row).
    if (name.compare(QLatin1String("enhanceloaded"), Qt::CaseInsensitive) == 0) {
        value = EnhanceService::instance() != nullptr && EnhanceService::instance()->modelLoaded() ? 1.0 : 0.0;
        return true;
    }
    if (name.compare(QLatin1String("enhanceonprocessor"), Qt::CaseInsensitive) == 0) {
        value = EnhanceService::instance() != nullptr && EnhanceService::instance()->lastFit().device.isProcessor() ? 1.0 : 0.0;
        return true;
    }
    if (name.compare(QLatin1String("enhancedevices"), Qt::CaseInsensitive) == 0) {
        value = EnhanceService::instance() != nullptr ? EnhanceService::instance()->devices().size() : 0;
        return true;
    }
    // THE LAST `render`: render.ok (1 = it finished), render.seconds, render.mean (the picture's
    // mean display value, 0-255), render.covered (percent of pixels that are not the backdrop),
    // render.chroma (the most COLOR any of its pixels has: its largest channel less its smallest,
    // 0-255 — 0 is a grey picture).
    if (name.startsWith(QLatin1String("render."), Qt::CaseInsensitive)) {
        const QString what = name.mid(7).toLower();
        if (what == QLatin1String("ok")) {
            value = s.renderOk;
        } else if (what == QLatin1String("chroma")) {
            if (s.renderImage.isNull()) {
                return false; // (no picture is not "a grey picture")
            }
            int most = 0;
            for (int y = 0; y < s.renderImage.height(); ++y) {
                for (int x = 0; x < s.renderImage.width(); ++x) {
                    const QRgb p = s.renderImage.pixel(x, y);
                    most = std::max(most, std::max({qRed(p), qGreen(p), qBlue(p)}) - std::min({qRed(p), qGreen(p), qBlue(p)}));
                }
            }
            value = most;
        } else if (what == QLatin1String("detail")) {
            // render.detail: how much FINE DETAIL the picture holds (pictureDetail). A picture out
            // of focus (a camera's depth of field) holds less than the same one sharp.
            if (s.renderImage.width() < 2 || s.renderImage.height() < 2) {
                return false;
            }
            value = pictureDetail(s.renderImage);
        } else if (what == QLatin1String("seconds")) {
            value = s.renderSeconds;
        } else if (what == QLatin1String("mean")) {
            value = s.renderMean;
        } else if (what == QLatin1String("covered")) {
            value = s.renderCovered;
        } else if (what == QLatin1String("splats")) {
            value = s.renderSplats;
        } else if (what == QLatin1String("enhanced")) {
            value = s.renderEnhanced;
        } else if (what == QLatin1String("enhanceseconds")) {
            value = s.renderEnhanceSeconds;
        } else if (what == QLatin1String("plainmean")) {
            value = s.renderPlainMean;
        } else if (what == QLatin1String("enhancediff")) {
            value = s.renderEnhanceDiff;
        } else if (what == QLatin1String("enhanceparts")) { // the hands, feet and face the render showed
            value = s.renderEnhanceParts;
        } else if (what == QLatin1String("enhancecloseups")) { // the close-ups the pass's result was made with
            value = s.renderEnhanceCloseups;
        } else if (what == QLatin1String("enhancetiles")) { // the tiles it was made of (0: one whole pass)
            value = s.renderEnhanceTiles;
        } else if (what == QLatin1String("enhanceloras")) { // the LoRAs the pass's result was made with
            value = s.renderEnhanceLoras;
        } else if (what == QLatin1String("enhanceloraleftout")) { // the LoRAs asked for that it left out
            value = s.renderEnhanceLorasLeftOut;
        } else if (what == QLatin1String("enhanceseed")) { // the seed the pass's result was made at (-1: none)
            value = s.renderEnhanceSeed;
        } else if (what == QLatin1String("enhancebackdropdiff")) { // over an image backdrop: the pass's change to the backdrop alone (-1: none)
            value = s.renderEnhanceBackdropDiff;
        } else if (what == QLatin1String("backdropcovered")) { // over an image backdrop: the share the render covers
            value = s.renderBackdropCovered;
        } else if (what == QLatin1String("compare")) { // a Cartoon render's comparison (1: it has one)
            value = s.renderCompare;
        } else if (what == QLatin1String("comparemean")) {
            value = s.renderCompareMean;
        } else if (what == QLatin1String("comparediff")) { // … how far it and the picture differ, in levels
            value = s.renderCompareDiff;
        } else if (what == QLatin1String("comparecovered")) { // … the share of it that is not the backdrop
            value = s.renderCompareCovered;
        } else if (what == QLatin1String("fromref")) {
            value = meanDifference(s.renderImage, s.renderReference); // (see `shotref`)
            return comparable(s.renderImage, s.renderReference);
        } else if (what == QLatin1String("likeref")) {
            value = changeCorrelation(s.renderImage, s.renderReference, s.renderBase); // (see `shotbase`)
            return comparable(s.renderImage, s.renderReference) && comparable(s.renderImage, s.renderBase);
        } else if (what.startsWith(QLatin1String("px."))) {
            // render.px.<r|g|b|a|lum>.<x>.<y>: the render at x, y percent of its width and
            // height — the mean of a 5 × 5 block, 8-bit display values.
            const QStringList part = what.mid(3).split(QLatin1Char('.'));
            const int         channel = part.isEmpty() ? -1 : channelIndex(part[0]);
            if (part.size() != 3 || (channel < 0 && part[0] != QLatin1String("lum")) || s.renderImage.isNull() ||
                s.renderImage.width() < 5 || s.renderImage.height() < 5) {
                return false;
            }
            const int w = s.renderImage.width();
            const int h = s.renderImage.height();
            const int cx = std::clamp(static_cast<int>(part[1].toDouble() / 100.0 * w), 2, w - 3);
            const int cy = std::clamp(static_cast<int>(part[2].toDouble() / 100.0 * h), 2, h - 3);
            double    sum = 0.0;
            for (int y = cy - 2; y <= cy + 2; ++y) {
                for (int x = cx - 2; x <= cx + 2; ++x) {
                    const QRgb pixel = s.renderImage.pixel(x, y);
                    sum += channel == 0   ? qRed(pixel)
                           : channel == 1 ? qGreen(pixel)
                           : channel == 2 ? qBlue(pixel)
                           : channel == 3 ? qAlpha(pixel)
                                          : (qRed(pixel) + qGreen(pixel) + qBlue(pixel)) / 3.0;
                }
            }
            value = sum / 25.0;
        } else if (what.startsWith(QLatin1String("probe."))) {
            // The last render where the probe's world point is seen: the mean of a 5 x 5 block,
            // as 8-bit display values (lum: the three channels' mean). UNKNOWN — the expectation
            // fails — with no `probe`, no render, a point that is not on the picture, or a
            // channel that is none of r / g / b / a / lum (it used to read -1, or the luminance).
            const QString which = what.mid(6);
            const int     channel = channelIndex(which);
            QPointF       at;
            if ((channel < 0 && which != QLatin1String("lum")) || !s.probeSet || s.renderImage.isNull() || !m_renderer || width() <= 0 ||
                height() <= 0 || !projectToScreen(glm::vec3(s.probe[0], s.probe[1], s.probe[2]), at)) {
                return false;
            }
            const int cx = static_cast<int>(at.x() / width() * s.renderImage.width());
            const int cy = static_cast<int>(at.y() / height() * s.renderImage.height());
            if (cx < 2 || cy < 2 || cx >= s.renderImage.width() - 2 || cy >= s.renderImage.height() - 2) {
                return false;
            }
            double r = 0.0, g = 0.0, b = 0.0, a = 0.0;
            for (int y = cy - 2; y <= cy + 2; ++y) {
                for (int x = cx - 2; x <= cx + 2; ++x) {
                    const QRgb pixel = s.renderImage.pixel(x, y);
                    r += qRed(pixel);
                    g += qGreen(pixel);
                    b += qBlue(pixel);
                    a += qAlpha(pixel);
                }
            }
            value = channel == 0   ? r / 25.0
                    : channel == 1 ? g / 25.0
                    : channel == 2 ? b / 25.0
                    : channel == 3 ? a / 25.0 // (a transparent render's coverage)
                                   : (r + g + b) / 75.0;
        } else {
            return false;
        }
        return true;
    }
    mine = false;
    return false;
}

/// The Materials tab: zones, zone, matselected, mathidden, the smoothing's readings, matmap. /
/// mattex. / matstore., the overlays', zonename., mat. / matimported.
bool VulkanWindow::scriptMaterialMetric(const QString& name, double& value, bool& mine) {
    IkScript&       s = *m_script;
    mine = true;
    // THE MATERIALS TAB's metrics (materialparams.h): `zones` (the selected object's material
    // count), `zone` (the active material's index, -1 with nothing selected), `zonename.<name>` (1
    // when that material is the active one), `matselected` (how many are selected), `mathidden`
    // (how many have their eye shut),
    // `mat.<field>` / `matimported.<field>` (the active material's values in the tab's display units,
    // as they stand / as imported; `mat.color.<r|g|b>` the linear base color).
    if (name.compare(QLatin1String("zones"), Qt::CaseInsensitive) == 0) {
        const MaterialView view = materialView();
        value = view.valid ? static_cast<double>(view.zones.size()) : 0.0;
        return true;
    }
    if (name.compare(QLatin1String("zone"), Qt::CaseInsensitive) == 0) {
        const MaterialView view = materialView();
        value = view.valid ? static_cast<double>(view.zone) : -1.0;
        return true;
    }
    if (name.compare(QLatin1String("matselected"), Qt::CaseInsensitive) == 0) {
        // How many materials of the selected object are selected (the list: an edit reaches them all).
        value = static_cast<double>(materialView().selected.size());
        return true;
    }
    if (name.compare(QLatin1String("mathidden"), Qt::CaseInsensitive) == 0) {
        // How many materials of the selected object have their eye shut.
        const MaterialView view = materialView();
        value = static_cast<double>(std::count_if(view.looks.begin(), view.looks.end(), [](const MaterialListLook& l) { return l.hidden; }));
        return true;
    }
    // THE SMOOTHING, read off the geometry the zone is drawn with: `matfaceted` (the share of its
    // triangles whose corners carry the triangle's own normal, in percent: 100 faceted, 0 smooth),
    // `matvertices` and `mattriangles` (its vertex and triangle counts) and `matfilekept` (1 while
    // the file's own geometry is kept beside a smoothed one).
    if (name.compare(QLatin1String("matfaceted"), Qt::CaseInsensitive) == 0 || name.compare(QLatin1String("matvertices"), Qt::CaseInsensitive) == 0 ||
        name.compare(QLatin1String("mattriangles"), Qt::CaseInsensitive) == 0 || name.compare(QLatin1String("matfilekept"), Qt::CaseInsensitive) == 0) {
        const MaterialView view = materialView();
        const Model*       model = (m_renderer && view.valid) ? scene().modelAt(static_cast<std::size_t>(view.model)) : nullptr;
        if (model == nullptr || view.zone < 0 || static_cast<std::size_t>(view.zone) >= model->meshCount()) {
            return false; // (nothing selected: no geometry to read — it used to read -1)
        }
        const Mesh& mesh = model->mesh(static_cast<std::size_t>(view.zone));
        if (name.compare(QLatin1String("matfaceted"), Qt::CaseInsensitive) == 0) {
            value = 100.0 * static_cast<double>(facetedShare(mesh.cpuVertices(), mesh.cpuIndices()));
        } else if (name.compare(QLatin1String("matvertices"), Qt::CaseInsensitive) == 0) {
            value = static_cast<double>(mesh.cpuVertices().size());
        } else if (name.compare(QLatin1String("mattriangles"), Qt::CaseInsensitive) == 0) {
            value = static_cast<double>(mesh.cpuIndices().size() / 3);
        } else {
            value = (&mesh.fileVertices() != &mesh.cpuVertices()) ? 1.0 : 0.0;
        }
        return true;
    }
    if (name.startsWith(QLatin1String("matmap."), Qt::CaseInsensitive) || name.startsWith(QLatin1String("mattex."), Qt::CaseInsensitive)) {
        // matmap.<slot>: 1 when the selected zone carries that map — the slot names are the
        // Materials tab's (materialMapName, materialparams.h: thirty-five, listed in
        // tools/ikscripts/README.md); mattex.<slot>: where the slot's map comes from — 0 none,
        // 1 the imported map, 2 a file chosen in the tab.
        const MaterialView view = materialView();
        if (!view.valid) {
            return false;
        }
        const bool    tex = name.startsWith(QLatin1String("mattex."), Qt::CaseInsensitive);
        const QString which = name.mid(7).toLower();
        MaterialMap   map = MaterialMap::BaseColor;
        if (!materialMapByName(which.toStdString(), map)) {
            return false;
        }
        const std::string& source = view.params.maps[static_cast<std::size_t>(map)].source;
        value = tex ? (source.empty() ? 0.0 : source == kImportedTexture ? 1.0 : 2.0) : (view.maps.has(map) ? 1.0 : 0.0);
        return true;
    }
    if (name.startsWith(QLatin1String("matstore."), Qt::CaseInsensitive)) {
        // matstore.<slot>: 1 when the slot's file lies in a TEXTURE STORE of this run's folder (a
        // `.textures` folder beside a material `savematerial` wrote: assets/assetstore.h) — what
        // an applied material's map must be, not the file the material was saved from.
        const MaterialView view = materialView();
        MaterialMap        map = MaterialMap::BaseColor;
        if (!view.valid || !materialMapByName(name.mid(9).toLower().toStdString(), map)) {
            return false;
        }
        const QString path = QDir::cleanPath(QString::fromStdString(view.mapPaths[static_cast<std::size_t>(map)]));
        const QString run = QDir::cleanPath(s.outDir);
        value = !path.isEmpty() && path.startsWith(run, Qt::CaseInsensitive) && path.contains(QLatin1String("/.textures/"), Qt::CaseInsensitive) ? 1.0 : 0.0;
        return true;
    }
    // THE OVERLAYS' metrics: `overlays` (how many the selected zone carries), `overlayzones` (the
    // zones the stack is painted on — those sharing the zone's color map, itself included),
    // `overlay.<n>.<field>` (the tab's units; `blend` the mode's index), `overlay.<n>.tint.<r|g|b>`
    // and `overlay.<n>.has.<color|bump|normal|displacement>` (1 when that image is set).
    if (name.compare(QLatin1String("overlays"), Qt::CaseInsensitive) == 0) {
        const MaterialView view = materialView();
        value = view.valid ? static_cast<double>(view.params.overlays.size()) : 0.0;
        return true;
    }
    if (name.compare(QLatin1String("overlayzones"), Qt::CaseInsensitive) == 0) {
        value = static_cast<double>(materialView().overlayZones.size());
        return true;
    }
    if (name.compare(QLatin1String("metalbaked"), Qt::CaseInsensitive) == 0) {
        // The Metallic value (percent) the selected zone's bound metalness was baked for — an
        // overlay's metal is painted on the zone's absolute metalness — or -1: not baked.
        // Unknown with no zone selected (that is not "not baked").
        const MaterialView view = materialView();
        if (!view.valid || view.zone < 0) {
            return false;
        }
        const float baked = scene().meshMetalBaked(scene().selectedModelIndex(), scene().selectedZoneIndex());
        value = baked < 0.0f ? -1.0 : static_cast<double>(baked) * 100.0;
        return true;
    }
    if (name.startsWith(QLatin1String("overlay."), Qt::CaseInsensitive)) {
        const MaterialView view = materialView();
        const QStringList  part = name.toLower().split(QLatin1Char('.'));
        bool               ok = false;
        const int          n = part.size() > 2 ? part[1].toInt(&ok) : -1;
        if (!view.valid || !ok || n < 0 || static_cast<std::size_t>(n) >= view.params.overlays.size()) {
            return false;
        }
        const MaterialOverlay& o = view.params.overlays[static_cast<std::size_t>(n)];
        if (part[2] == QLatin1String("tint") && part.size() > 3) {
            const int channel = channelIndex(part[3]);
            if (channel < 0 || channel > 2) {
                return false; // (not r, g or b: it used to read the red)
            }
            value = o.tint[channel];
            return true;
        }
        if (part[2] == QLatin1String("has") && part.size() > 3) {
            OverlayElement element = OverlayElement::Color;
            if (!overlayElementByName(part[3].toStdString(), element)) {
                return false;
            }
            value = overlayElementSource(o, element).empty() ? 0.0 : 1.0;
            return true;
        }
        if (part.size() > 3 && part[2] == QLatin1String("named")) {
            // overlay.<n>.named.<name>: 1 if that is its name (case ignored, a space written _).
            value = QString::fromStdString(o.name).toLower().replace(QLatin1Char(' '), QLatin1Char('_')) == part.mid(3).join(QLatin1Char('.')) ? 1.0 : 0.0;
            return true;
        }
        OverlayField field = OverlayField::Opacity;
        if (!overlayFieldByName(part[2].toStdString(), field)) {
            return false;
        }
        value = overlayFieldValue(o, field);
        return true;
    }
    if (name.startsWith(QLatin1String("zonename."), Qt::CaseInsensitive)) {
        const MaterialView view = materialView();
        const QString      want = name.mid(9);
        value = (view.valid && view.zone >= 0 && static_cast<std::size_t>(view.zone) < view.zones.size() &&
                 QString::fromStdString(view.zones[static_cast<std::size_t>(view.zone)]).compare(want, Qt::CaseInsensitive) == 0)
                    ? 1.0
                    : 0.0;
        return true;
    }
    if (name.startsWith(QLatin1String("mat."), Qt::CaseInsensitive) || name.startsWith(QLatin1String("matimported."), Qt::CaseInsensitive)) {
        const MaterialView view = materialView();
        if (!view.valid) {
            return false;
        }
        const bool            imported = name.startsWith(QLatin1String("matimported."), Qt::CaseInsensitive);
        const MaterialParams& p = imported ? view.imported : view.params;
        const QString         rest = name.mid(imported ? 12 : 4).toLower();
        {
            // mat.color.<r|g|b> is the linear base color; mat.<color>.<r|g|b> any of the
            // material's colors by the tab's names (materialColorName).
            const int dot = rest.indexOf(QLatin1Char('.'));
            if (dot > 0) {
                const QString colorName = rest.left(dot);
                MaterialColor which = MaterialColor::Base;
                if (colorName == QLatin1String("color") || materialColorByName(colorName.toStdString(), which)) {
                    const glm::vec3 c = materialColorValue(p, which);
                    const int       channel = channelIndex(rest.mid(dot + 1));
                    if (channel < 0 || channel > 2) {
                        return false; // (not r, g or b: it used to read the red)
                    }
                    value = c[channel];
                    return true;
                }
            }
        }
        MaterialField field = MaterialField::Roughness;
        if (!materialFieldByName(rest.toStdString(), field)) {
            return false;
        }
        value = materialFieldValue(p, field);
        return true;
    }
    mine = false;
    return false;
}

/// The application's widgets and Preferences -> Selection: selstyle., uicount. / uivalue. /
/// uienabled. / uivisible.
bool VulkanWindow::scriptUiMetric(const QString& name, double& value, bool& mine) {
    mine = true;
    // PREFERENCES → SELECTION as the viewport holds it: `selstyle.outline.<r|g|b|opacity>` and
    // `selstyle.joint.<r|g|b|opacity>` — the color as display bytes (0-255), the opacity in percent.
    if (name.startsWith(QLatin1String("selstyle."), Qt::CaseInsensitive)) {
        const QStringList part = name.toLower().split(QLatin1Char('.'));
        if (part.size() == 3 && (part[1] == QLatin1String("outline") || part[1] == QLatin1String("joint") ||
                                 part[1] == QLatin1String("hover"))) {
            const bool       outline = part[1] == QLatin1String("outline");
            const bool       hover = part[1] == QLatin1String("hover"); // (the hover highlight: `selstyle.hover.*`)
            const glm::vec3& linear = outline ? m_selectionStyle.outlineColor
                                              : hover ? m_selectionStyle.hoverColor : m_selectionStyle.jointColor;
            const auto displayByte = [](float c) { return std::round(colorcurves::linearToSrgb(c) * 255.0f); };
            if (part[2] == QLatin1String("opacity")) {
                value = std::round((outline ? m_selectionStyle.outlineOpacity
                                            : hover ? m_selectionStyle.hoverOpacity : m_selectionStyle.jointOpacity) *
                                   100.0f);
                return true;
            }
            const int channel = channelIndex(part[2]);
            if (channel >= 0 && channel < 3) {
                value = displayByte(linear[channel]);
                return true;
            }
        }
        return false;
    }
    // THE WIDGETS' metrics (the `ui` command's): `uicount.<id>` (how many widgets carry that
    // testId), `uivalue.<id>.<n>` (the n-th's value: a scrub field's, a checkbox's 0 / 1, a
    // picker's index, a label's number), `uienabled.<id>.<n>` and `uivisible.<id>.<n>` (shown, as
    // far as its window goes), `uitipwidth.<id>.<n>` / `uitiplines.<id>.<n>` (the tooltip it
    // shows when the pointer rests on it: its width in pixels, its lines; 0 for none). An id may
    // itself contain dots.
    if (name.startsWith(QLatin1String("uicount."), Qt::CaseInsensitive) || name.startsWith(QLatin1String("uivalue."), Qt::CaseInsensitive) ||
        name.startsWith(QLatin1String("uienabled."), Qt::CaseInsensitive) || name.startsWith(QLatin1String("uivisible."), Qt::CaseInsensitive) ||
        name.startsWith(QLatin1String("uitipwidth."), Qt::CaseInsensitive) || name.startsWith(QLatin1String("uitiplines."), Qt::CaseInsensitive)) {
        const int     dot = name.indexOf(QLatin1Char('.'));
        const QString what = name.left(dot).mid(2).toLower(); // count / value / enabled / visible / tipwidth / tiplines
        QString       id = name.mid(dot + 1);
        int           index = 0;
        if (what != QLatin1String("count")) {
            const int last = id.lastIndexOf(QLatin1Char('.'));
            bool      isNumber = false;
            const int n = last > 0 ? id.mid(last + 1).toInt(&isNumber) : 0;
            if (isNumber) {
                index = n;
                id = id.left(last);
            }
        }
        notifyMaterialView(); // (the tabs follow the rendered frame: bring them up to date)
        bool ok = false;
        emit uiQueryRequested(what, id, index, &value, &ok);
        return ok;
    }
    mine = false;
    return false;
}

/// THE SOFT BODY's readings (the soft-body round's parts: the breasts on their bones or as fields,
/// the buttocks, the thighs): how far the flesh has moved from the sculpt. @p mine false when
/// @p key is none of them.
bool VulkanWindow::scriptSoftBodyMetric(const QString& key, const Armature& arm, double& value, bool& mine) {
    mine = true;
    if (key == QLatin1String("breastl") || key == QLatin1String("breastr")) {
        // THE SOFT BREASTS: the left / right breast's swing from the sculpt, degrees (0 with the
        // soft body switched off, or on a flat chest).
        value = static_cast<double>(scene().breastSwingDeg(key == QLatin1String("breastl") ? 0 : 1));
    } else if (key == QLatin1String("breasthangl") || key == QLatin1String("breasthangr")) {
        // THE SOFT BREASTS: how far the left / right breast is drawn out along its tether, mm (0
        // standing, where the tether is level; a level-chested bow reads 30 on a full breast).
        value = static_cast<double>(scene().breastHangMm(key == QLatin1String("breasthangl") ? 0 : 1));
    } else if (key == QLatin1String("breastsidel") || key == QLatin1String("breastsider")) {
        // THE SOFT BREASTS: how far the left / right breast has moved sideways, mm, + outward toward the armpit
        // (on her back the spread, on her side the fall toward the lower side).
        value = static_cast<double>(scene().breastSideMm(key == QLatin1String("breastsidel") ? 0 : 1));
    } else if (key == QLatin1String("breastupl") || key == QLatin1String("breastupr")) {
        // THE SOFT BREASTS: how far the left / right breast has moved along the chest, mm, + up toward
        // the head (a bow's lift, a jolt's or a landing's bounce; below 0 only by the floor's give).
        value = static_cast<double>(scene().breastUpMm(key == QLatin1String("breastupl") ? 0 : 1));
    } else if (key == QLatin1String("breastfields")) {
        // THE BONELESS BREASTS: how many of the figure's breasts are delta fields (a rig with no
        // breast bone: 2; a figure whose pectoral bones carry them, or a flat chest: 0).
        value = static_cast<double>(arm.breastFieldCount());
    } else if (key == QLatin1String("breastfieldl") || key == QLatin1String("breastfieldr")) {
        // ... and how far the left / right one's field moves the skin at its apex, mm: what the GPU
        // blends (the mass's displacement within the field's travel limit).
        value = static_cast<double>(arm.breastFieldMoveMm(key == QLatin1String("breastfieldl") ? 0 : 1));
    } else if (key == QLatin1String("breastpushl") || key == QLatin1String("breastpushr")) {
        // A LIMB PRESSES A BREAST (armaturebreastcontact.cpp): how far the contact has moved the left /
        // right breast, mm (0 with nothing pressing on it) ...
        value = static_cast<double>(arm.breastContactPushMm(key == QLatin1String("breastpushl") ? 0 : 1));
    } else if (key == QLatin1String("breastliftl") || key == QLatin1String("breastliftr")) {
        // ... how far that has RAISED its skin at the apex up the chest, mm (the move and the change of
        // shape together: what the eye sees of a lift) ...
        value = static_cast<double>(arm.breastLiftMm(key == QLatin1String("breastliftl") ? 0 : 1));
    } else if (key == QLatin1String("breastinl") || key == QLatin1String("breastinr")) {
        // ... how deep a limb still stands in it as shown, mm (what the breast could not give) ...
        value = static_cast<double>(arm.breastContactResidualMm(key == QLatin1String("breastinl") ? 0 : 1));
    } else if (key == QLatin1String("breastgapl") || key == QLatin1String("breastgapr") || key == QLatin1String("breastdentl") ||
               key == QLatin1String("breastdentr") || key == QLatin1String("breastthroughl") || key == QLatin1String("breastthroughr")) {
        // THE DENT (breastdent.h), read off the breast's DRAWN skin against the limbs' own: how near
        // the limbs' skin comes to the left / right breast before it is dented, mm (negative: how
        // deep a limb stands in it — the true contact; 9999 with no limb near), how deep it is
        // dented, mm, and how deep a limb still stands through it after the dent, mm.
        scene().refreshBreastDent();
        const int side = key.endsWith(QLatin1Char('l')) ? 0 : 1;
        if (key.startsWith(QLatin1String("breastgap"))) {
            const float gap = arm.breastDentGap(side);
            value = gap > 9.0f ? 9999.0 : 1000.0 * static_cast<double>(gap);
        } else if (key.startsWith(QLatin1String("breastdent"))) {
            value = 1000.0 * static_cast<double>(arm.breastDentDepth(side));
        } else {
            value = 1000.0 * static_cast<double>(arm.breastDentThrough(side));
        }
    } else if (key == QLatin1String("breasttouchl") || key == QLatin1String("breasttouchr")) {
        // ... and how many points of the limbs' skin press on it.
        value = static_cast<double>(arm.breastContactTouches(key == QLatin1String("breasttouchl") ? 0 : 1));
    } else if (key == QLatin1String("breastsquashl") || key == QLatin1String("breastsquashr")) {
        // THE SQUASH (armaturebreastsquash.cpp): how far the left / right breast is compressed
        // where a limb presses on it, percent of its own extent along the push (0 with nothing on it) ...
        value = static_cast<double>(arm.breastSquashPct(key == QLatin1String("breastsquashl") ? 0 : 1));
    } else if (key == QLatin1String("breastbulgel") || key == QLatin1String("breastbulger")) {
        // ... and how far its skin swells out across the push at its widest, mm.
        value = static_cast<double>(arm.breastBulgeMm(key == QLatin1String("breastbulgel") ? 0 : 1));
    } else if (key == QLatin1String("breastfromrestl") || key == QLatin1String("breastfromrestr")) {
        // THE SOFT BODY RUNS ON: how far the left / right breast's free mass stands from where the
        // pose would have it rest, mm — the lag and the swing of a bounce (0 at rest).
        value = static_cast<double>(arm.breastFromRestMm(key == QLatin1String("breastfromrestl") ? 0 : 1));
    } else if (key == QLatin1String("breastupfromrestl") || key == QLatin1String("breastupfromrestr")) {
        // ... and how far the left / right breast as shown stands up the chest from the pose's rest, mm,
        // + toward the head: a bounce read from where the Weight dial settles the breast (breastupl
        // reads from the sculpt, which the settle has moved off).
        value = static_cast<double>(arm.breastUpFromRestMm(key == QLatin1String("breastupfromrestl") ? 0 : 1));
    } else if (key == QLatin1String("softbodymoving")) {
        // ... whether the figure's soft body is still moving (1) or at rest (0) ...
        value = arm.softBodyMoving() ? 1.0 : 0.0;
    } else if (key == QLatin1String("softtail")) {
        // ... and how many figures the window's soft tail is ticking.
        value = static_cast<double>(m_softTail.figures.size());
    } else if (key == QLatin1String("thighl") || key == QLatin1String("thighr")) {
        // THE SOFT THIGHS: how far that thigh's flesh has moved (mm); 0 at rest, between drags, or off.
        value = static_cast<double>(scene().thighMoveMm(key == QLatin1String("thighl") ? 0 : 1));
    } else if (key == QLatin1String("buttl") || key == QLatin1String("buttr")) {
        // THE SOFT BUTTOCKS: how far the left / right cheek has moved from the sculpt, mm (0 at
        // rest in any pose — they never hang — and while the soft body is switched off).
        value = static_cast<double>(scene().buttockMoveMm(key == QLatin1String("buttl") ? 0 : 1));
    } else {
        mine = false;
        return false;
    }
    return true;
}

/// FOLD CONTACT's readings (where a knee or an elbow folds a limb onto itself): `folds`, and the
/// per-fold ones named by the fold's own bone @p bone (-1: the name had none, or an unknown one).
/// @p mine false when @p key is none of them.
bool VulkanWindow::scriptFoldMetric(const QString& key, const Armature& arm, int bone, double& value, bool& mine) {
    mine = true;
    if (key == QLatin1String("folds")) {
        // FOLD CONTACT: the limb folds the figure has contact fields for (two knees and two elbows
        // on a whole rig whose limbs meet themselves).
        int baked = 0;
        for (int f = 0; f < arm.foldCount(); ++f) {
            baked += arm.fold(f).samples > 0 ? 1 : 0;
        }
        value = static_cast<double>(baked);
    } else if (key == QLatin1String("foldrungs") || key == QLatin1String("foldonset") || key == QLatin1String("folddeg") ||
               key == QLatin1String("foldpress") || key == QLatin1String("foldspread") || key == QLatin1String("foldoverlap") ||
               key == QLatin1String("foldvolume") ||
               key == QLatin1String("foldbare") || key == QLatin1String("foldresolved")) {
        // ... and of the fold whose own bone is named (the shin for a knee, the forearm for an
        // elbow): its ladder's rungs, the fold at which the skins first press (degrees), the fold
        // as posed, the sum of the rungs' weights (0 apart, 1 from the first rung on, 0 with the
        // part off), and how far the two segments stand INSIDE EACH OTHER in the pose as it is
        // drawn — the deepest, in mm, and the volume they share, in cm3; `foldbare` is that volume
        // with the contact fields left out of the same pose, and `foldresolved` the share of it
        // the fields take away (1 = the two stand apart; 0 while nothing presses, or the part is off).
        const int f = bone >= 0 ? arm.foldOfBone(bone) : -1;
        if (f < 0) {
            return false;
        }
        if (key == QLatin1String("foldrungs")) {
            value = static_cast<double>(arm.fold(f).samples);
        } else if (key == QLatin1String("foldonset")) {
            value = static_cast<double>(arm.fold(f).onsetDeg);
        } else if (key == QLatin1String("folddeg")) {
            value = static_cast<double>(arm.foldDeg(f));
        } else if (key == QLatin1String("foldpress")) {
            value = static_cast<double>(arm.foldContactShare(f));
        } else if (key == QLatin1String("foldspread")) {
            value = static_cast<double>(arm.foldContactShare(f, true));
        } else if (key == QLatin1String("foldbare")) {
            value = static_cast<double>(scene().foldOverlap(f, true).overlapVolume) * 1.0e6;
        } else if (key == QLatin1String("foldresolved")) {
            const double bare = static_cast<double>(scene().foldOverlap(f, true).overlapVolume);
            const double drawn = static_cast<double>(scene().foldOverlap(f).overlapVolume);
            value = bare > 1.0e-9 ? 1.0 - drawn / bare : 0.0;
        } else {
            const foldcontact::Report report = scene().foldOverlap(f);
            value = key == QLatin1String("foldoverlap") ? static_cast<double>(report.overlapDepth) * 1000.0
                                                        : static_cast<double>(report.overlapVolume) * 1.0e6;
        }
    } else {
        mine = false;
        return false;
    }
    return true;
}

/// What is read off the figure: the Figure group's rows, and everything on the armature (the soft
/// body's readings and fold contact's through their own functions above).
bool VulkanWindow::scriptFigureMetric(const QString& name, double& value) {
    IkScript&       s = *m_script;
    if (name.startsWith(QLatin1String("dims."), Qt::CaseInsensitive)) {
        // (The Properties tab's Dimensions group, in METRES: dims.x / dims.y / dims.z the
        // selection's width / height / length, dims.standing a figure's standing height,
        // dims.editable 1 for a static model's. Unknown with nothing measurable selected.)
        const ObjectDimensions dims = objectDimensions();
        const QString          which = name.mid(5).toLower();
        if (!dims.valid) {
            return false;
        }
        if (which == QLatin1String("x") || which == QLatin1String("y") || which == QLatin1String("z")) {
            value = dims.size[which.at(0).unicode() - 'x'];
            return true;
        }
        if (which == QLatin1String("standing") && dims.hasStanding) {
            value = dims.standingHeight;
            return true;
        }
        if (which == QLatin1String("editable")) {
            value = dims.editable ? 1.0 : 0.0;
            return true;
        }
        return false;
    }
    if (name.startsWith(QLatin1String("figure."), Qt::CaseInsensitive)) {
        // (The Figure group's rows: a posable figure's, or a selected STATIC model's — a splat
        // scene, an OBJ — which has no armature.)
        // Unknown — the expectation fails — with neither (the rows would read zeros for nothing),
        // and for a row that is none of these (it used to read the Turn).
        const JointTransform::Figure fig = jointTransform().figure;
        const QString                which = name.mid(7).toLower();
        const struct {
            const char* name;
            float       value;
        } rows[] = {
            {"x", fig.x},         {"y", fig.y},           {"z", fig.z},              {"turn", fig.turnDeg},
            {"tip", fig.tipDeg},  {"tilt", fig.tiltDeg},  {"scale", fig.scalePct[0]},   {"static", fig.isStatic ? 1.0f : 0.0f},
            {"scalex", fig.scalePct[0]}, {"scaley", fig.scalePct[1]}, {"scalez", fig.scalePct[2]},
        };
        for (const auto& row : rows) {
            if (fig.valid && which == QLatin1String(row.name)) {
                value = row.value;
                return true;
            }
        }
        return false;
    }
    const Armature* arm = scene().figureArmature();
    if (arm == nullptr) {
        return false;
    }
    const auto moved = [&](int bone) { return movedSincePress(*arm, s, bone); };
    const auto axisOf = [&](int bone, const glm::vec3& local) {
        return glm::normalize(glm::mat3(arm->poseGlobal(static_cast<std::size_t>(bone))) * local);
    };
    const QStringList part = name.split(QLatin1Char('.'));
    const QString     key = part[0].toLower();
    const int         bone = part.size() > 1 ? scriptBone(arm, part[1].toStdString()) : -1;
    const int         head = scriptBone(arm, "head"); // (by role on a rig in another convention)
    {
        bool mine = false;
        bool known = scriptSoftBodyMetric(key, *arm, value, mine);
        if (mine) {
            return known;
        }
        known = scriptFoldMetric(key, *arm, bone, value, mine);
        if (mine) {
            return known;
        }
    }
    if (key == QLatin1String("grab")) {
        glm::vec3 grab(0.0f);
        if (!s.dragging || !scene().ikGrabPointWorld(grab)) {
            return false;
        }
        value = glm::length(grab - s.cursorWorld) * 1000.0;
    } else if ((key == QLatin1String("dial") || key == QLatin1String("dialmin") || key == QLatin1String("dialmax")) &&
               part.size() > 1) {
        const JointTransform transform = jointTransform();
        int                  dial = 0;
        if (!dialByName(part[1].toLower(), dial) || !transform.valid || !transform.dials[dial].enabled) {
            return false; // (a name that is no dial used to read the Twist)
        }
        value = key == QLatin1String("dial") ? transform.dials[dial].value
                : key == QLatin1String("dialmin") ? transform.dials[dial].minValue : transform.dials[dial].maxValue;
    } else if (key == QLatin1String("modal")) {
        value = m_modal.kind; // the dial the mouse turns (0/1/2), -1 with the mode off
    } else if (key == QLatin1String("dialjoint") && bone >= 0) {
        const JointTransform transform = jointTransform();
        value = transform.valid && transform.name == arm->boneName(static_cast<std::size_t>(bone)) ? 1.0 : 0.0;
    } else if (key == QLatin1String("palm") && bone >= 0 && part.size() > 2) {
        const glm::vec3 pn = arm->handPalmNormal(bone);
        if (glm::length(pn) < 0.5f) {
            return false;
        }
        const QString axis = part[2].toLower();
        if (axis != QLatin1String("x") && axis != QLatin1String("y") && axis != QLatin1String("z")) {
            return false; // (it used to read z)
        }
        value = axis == QLatin1String("x") ? pn.x : axis == QLatin1String("y") ? pn.y : pn.z;
    } else if (key == QLatin1String("grabpx")) {
        // ... on SCREEN, in pixels: what the user sees. (A knee pulled up in a front view is taken
        // FORWARD onto its thigh's reach: under the pointer, and 40cm from the cursor's plane.)
        glm::vec3 grab(0.0f);
        QPointF   at;
        if (!s.dragging || !scene().ikGrabPointWorld(grab) || !projectToScreen(grab, at)) {
            return false;
        }
        value = std::hypot(at.x() - s.cursorPx.x(), at.y() - s.cursorPx.y());
    } else if (key == QLatin1String("hips")) {
        const int hip = scriptBone(arm, "hip"); // (by the alias layer: any rig's hips)
        if (!recordedAtPress(s, hip)) {
            return false;
        }
        value = moved(hip);
    } else if (key == QLatin1String("head") && part.size() == 1) {
        if (!recordedAtPress(s, head)) {
            return false;
        }
        value = moved(head);
    } else if (key == QLatin1String("group")) {
        value = static_cast<double>(scene().groupBones().size()) + (arm->selectedBone() >= 0 ? 1.0 : 0.0); // the selected joints
    } else if (key == QLatin1String("ingroup") && bone >= 0) {
        const int posed = arm->knownPosingBone(bone);
        value = (posed == arm->selectedBone() || arm->inGroup(posed)) ? 1.0 : 0.0;
    } else if (key == QLatin1String("joined") && part.size() == 1) {
        value = static_cast<double>(arm->joinedPins().size()); // the joined pins (pairs)
    } else if ((key == QLatin1String("joined") || key == QLatin1String("apart")) && part.size() > 2) {
        // joined.<a>.<b>: the two joints are pinned together (1 / 0); apart.<a>.<b>: how far apart
        // they stand (mm).
        const int other = scriptBone(arm, part[2].toStdString());
        if (bone < 0 || other < 0) {
            return false;
        }
        if (key == QLatin1String("joined")) {
            value = arm->bonesPinnedTogether(arm->knownPosingBone(bone), arm->knownPosingBone(other)) ? 1.0 : 0.0;
        } else {
            value = glm::length(arm->boneWorldPosition(static_cast<std::size_t>(bone)) -
                                arm->boneWorldPosition(static_cast<std::size_t>(other))) * 1000.0;
        }
    } else if (key == QLatin1String("skindepth") || key == QLatin1String("skindepthfingers") || key == QLatin1String("skindepthall")) {
        // THE SKIN SHELL's measure: how far one body part's skin stands inside another's (mm), beyond
        // what the bind and the last drag's start had — over the pairs of parts the shell keeps apart
        // (hands and arms against the legs, a foot — and a leg that is being moved — against the other leg, limbs pinned to each other);
        // `skindepthfingers` counts the fingers' skin too (held softly: fingers give), `skindepthall`
        // every pair of parts, also those left to the body volumes (thigh against thigh).
        int probeBone = -1, fieldBone = -1;
        value = static_cast<double>(arm->skinPenetration(key == QLatin1String("skindepthfingers"), &probeBone, &fieldBone,
                                                         key == QLatin1String("skindepthall"))) * 1000.0;
        if (value > 1.0 && probeBone >= 0 && fieldBone >= 0) { // (which parts: the first thing a failed expectation is asked)
            say("[ikscript]   skin: %s's stands %.1f mm inside %s's\n", arm->boneName(static_cast<std::size_t>(probeBone)).c_str(), value,
                arm->boneName(static_cast<std::size_t>(fieldBone)).c_str());
        }
    } else if (key == QLatin1String("skingap")) {
        // skingap.<bone>: how far the skin of the named bone's part (a forearm, a hand's palm)
        // stands from the TRUNK's skin (mm; negative: inside it; 9999 where nothing is within reach).
        if (bone < 0) {
            return false;
        }
        int         fieldBone = -1;
        const float gap = arm->skinGapToTrunk(bone, &fieldBone);
        value = gap > 1.0e8f ? 9999.0 : static_cast<double>(gap) * 1000.0;
        if (fieldBone >= 0) {
            say("[ikscript]   gap: %s's part stands %.1f mm from %s's skin\n", arm->boneName(static_cast<std::size_t>(bone)).c_str(), value,
                arm->boneName(static_cast<std::size_t>(fieldBone)).c_str());
        }
    } else if ((key == QLatin1String("skinapart") || key == QLatin1String("skinapartparts")) && part.size() > 2) {
        // skinapart.<a>.<b>: how far the skin of <a>'s LIMB stands from <b>'s limb's skin (mm;
        // negative: inside; 9999 where nothing of one is within reach of the other) — every part of
        // each, fingers and toes left out: do the thighs, the knees, the wrists TOUCH.
        // skinapartparts.<a>.<b>: the same between the two bones' own PARTS (a shin and a shin).
        const int other = scriptBone(arm, part[2].toStdString());
        if (bone < 0 || other < 0) {
            return false;
        }
        int         probeBone = -1, fieldBone = -1;
        const float gap = arm->skinGapBetween(bone, other, &probeBone, &fieldBone, key == QLatin1String("skinapartparts"));
        value = gap > 1.0e8f ? 9999.0 : static_cast<double>(gap) * 1000.0;
        if (probeBone >= 0 && fieldBone >= 0) {
            say("[ikscript]   apart: %s's skin stands %.1f mm from %s's\n", arm->boneName(static_cast<std::size_t>(probeBone)).c_str(), value,
                arm->boneName(static_cast<std::size_t>(fieldBone)).c_str());
        }
    } else if (key == QLatin1String("dragrest")) {
        value = arm->ikDragAtRest() ? 1.0 : 0.0; // a held drag has come to rest: its ticks solve nothing until the cursor moves
    } else if (key == QLatin1String("tickwork")) {
        value = static_cast<double>(arm->ikTickWork()); // the last tick's solver passes and trials (0 for a tick at rest)
    } else if (key == QLatin1String("joinerror")) {
        value = arm->joinedPinMaxError() * 1000.0; // the most a pair is off the distance its last drag began with (mm)
    } else if (key == QLatin1String("pinlit")) {
        value = scene().pinPointMark().valid() ? 1.0 : 0.0; // a joined pin's marker is drawn lit (under the pointer, or held)
    } else if ((key == QLatin1String("pinoff") || key == QLatin1String("pinbone") || key == QLatin1String("tie") ||
                key == QLatin1String("pinaxis")) &&
               part.size() > 2) {
        // THE PIN POINTS of the pin made on <joint> and <partner>:
        //   pinoff.<joint>.<partner>          how far <joint>'s pin point stands from that joint (mm; 0 = at it)
        //   pinbone.<joint>.<partner>.<bone>  1 where the bone that carries <joint>'s pin point is <bone>
        //   pinaxis.<joint>.<partner>         how far <joint>'s pin point stands from the LINE of the limb segment
        //                                     its bone lies on (mm): small in the middle of a limb, its half
        //                                     thickness on the skin
        //   tie.<joint>.<partner>             the tie's length now: the distance between its two pin points (mm)
        const int joint = arm->knownPosingBone(bone);
        const int partner = arm->knownPosingBone(scriptBone(arm, part[2].toStdString()));
        const int pin = arm->findJoinedPin(joint, partner);
        if (joint < 0 || partner < 0 || pin < 0) {
            return false;
        }
        const Armature::JoinedPin& held = arm->joinedPins()[static_cast<std::size_t>(pin)];
        const int                  end = held.a == joint ? 0 : 1;
        if (key == QLatin1String("pinoff")) {
            value = glm::length(arm->joinedPinPointWorld(static_cast<std::size_t>(pin), end) -
                                arm->boneWorldPosition(static_cast<std::size_t>(joint))) * 1000.0;
        } else if (key == QLatin1String("tie")) {
            value = glm::length(arm->joinedPinPointWorld(static_cast<std::size_t>(pin), 0) -
                                arm->joinedPinPointWorld(static_cast<std::size_t>(pin), 1)) * 1000.0;
        } else if (key == QLatin1String("pinaxis")) {
            int nearJoint = -1;
            int farJoint = -1;
            if (held.point(end).bone < 0 || !arm->segmentJoints(held.point(end).bone, nearJoint, farJoint)) {
                return false; // (its bone is no limb segment: there is no line to measure from)
            }
            const glm::vec3 from = arm->boneWorldPosition(static_cast<std::size_t>(nearJoint));
            const glm::vec3 along = arm->boneWorldPosition(static_cast<std::size_t>(farJoint)) - from;
            const glm::vec3 to = arm->joinedPinPointWorld(static_cast<std::size_t>(pin), end) - from;
            const float     length2 = glm::dot(along, along);
            value = glm::length(to - along * (length2 > 1.0e-12f ? glm::dot(to, along) / length2 : 0.0f)) * 1000.0;
        } else {
            const int carrier = part.size() > 3 ? scriptBone(arm, part[3].toStdString()) : -1;
            if (carrier < 0) {
                return false;
            }
            value = held.point(end).bone == carrier ? 1.0 : 0.0;
        }
    } else if (key == QLatin1String("steps")) {
        value = arm->ikRig() != nullptr ? arm->ikRig()->stepsTaken() : 0;
    } else if (key == QLatin1String("jump")) {
        value = s.jumpMax * 1000.0;
    } else if (key == QLatin1String("lowest")) {
        // (Not the figure node and its like: parentless, or hanging straight off a parentless node
        // at the origin — the hip's own parent.)
        const int hip = scriptBone(arm, "hip");
        if (hip < 0) {
            return false; // (a rig with no hips the alias layer knows: it used to read 1e9)
        }
        value = 1.0e9;
        for (std::size_t i = 0; i < arm->boneCount(); ++i) {
            bool body = false;
            for (int cur = static_cast<int>(i); cur >= 0 && !body; cur = arm->boneParent(static_cast<std::size_t>(cur))) {
                body = cur == hip;
            }
            if (body) {
                value = std::min(value, static_cast<double>(arm->boneWorldPosition(i).y) * 1000.0);
            }
        }
    } else if (key == QLatin1String("meshlow")) {
        // The posed MESH's lowest point over the floor, mm (the Ground button's measure: the skin,
        // CPU-skinned): negative is flesh through the floor, which no joint reading shows.
        float lowestY = 0.0f;
        if (!scene().figureGroundGap(lowestY)) {
            return false;
        }
        value = static_cast<double>(lowestY) * 1000.0;
    } else if (key == QLatin1String("gaze") && head >= 0) {
        value = glm::degrees(std::asin(glm::clamp(axisOf(head, glm::vec3(0.0f, 0.0f, 1.0f)).y, -1.0f, 1.0f)));
    } else if (key == QLatin1String("headroll") && head >= 0) {
        value = glm::degrees(std::asin(glm::clamp(axisOf(head, glm::vec3(1.0f, 0.0f, 0.0f)).y, -1.0f, 1.0f)));
    } else if (key == QLatin1String("tilt") && bone >= 0) {
        value = glm::degrees(std::acos(glm::clamp(axisOf(bone, glm::vec3(0.0f, 1.0f, 0.0f)).y, -1.0f, 1.0f)));
    } else if (key == QLatin1String("hang") && bone >= 0) {
        // (An upper arm hanging by the side reads 15-25; one held out in front 60 and more.)
        glm::vec3 dir(0.0f);
        if (!longestChildDirection(*arm, bone, dir)) {
            return false;
        }
        value = glm::degrees(std::acos(glm::clamp(-dir.y, -1.0f, 1.0f)));
    } else if (key == QLatin1String("swing") && bone >= 0) {
        // The bone's fore-aft angle from straight down, degrees, + forward of the figure (the hips'
        // heading): an upper arm swung forward reads +20, one hanging back -20.
        glm::vec3 dir(0.0f);
        const int hip = scriptBone(arm, "hip");
        if (!longestChildDirection(*arm, bone, dir) || hip < 0) {
            return false;
        }
        glm::vec3       fore = glm::mat3(arm->poseGlobal(static_cast<std::size_t>(hip))) * glm::vec3(0.0f, 0.0f, 1.0f);
        fore.y = 0.0f;
        fore = glm::length(fore) > 1.0e-4f ? glm::normalize(fore) : glm::vec3(0.0f, 0.0f, 1.0f);
        value = glm::degrees(std::atan2(glm::dot(dir, fore), -dir.y));
    } else if (key == QLatin1String("y") && bone >= 0) {
        value = arm->boneWorldPosition(static_cast<std::size_t>(bone)).y * 1000.0;
    } else if (key == QLatin1String("moved") && recordedAtPress(s, bone)) {
        value = moved(bone);
    } else if (key == QLatin1String("selected") && bone >= 0) {
        value = arm->selectedBone() >= 0 && arm->sameRigidSegment(arm->selectedBone(), bone) ? 1.0 : 0.0;
    } else if (key == QLatin1String("lit") && bone >= 0) {
        // (What the mesh shader is told to tint: the highlighted joint and its twin — and what is lit
        // WITH the selection: the face rig under a selected head, a carpal under a selected hand.)
        value = arm->highlightBone() >= 0 && (bone == arm->highlightBone() || bone == arm->selectedHighlightTwin() ||
                                              arm->highlightedWithSelection(bone))
                    ? 1.0
                    : 0.0;
    } else if (key == QLatin1String("hoverlit") && bone >= 0) {
        // THE HOVER HIGHLIGHT: 1 when that bone's flesh is lit by it (the hovered joint, its twin,
        // and what lights with it); `hoverbone.<bone>`: 1 when the hovered joint IS that bone.
        value = arm->hoveredWith(bone) ? 1.0 : 0.0;
    } else if (key == QLatin1String("hoverbone") && bone >= 0) {
        value = arm->hoverBone() == bone ? 1.0 : 0.0;
    } else if (key == QLatin1String("movedxz") && bone >= 0) {
        const std::size_t b = static_cast<std::size_t>(bone);
        if (b >= s.pressPositions.size()) {
            return false;
        }
        const glm::vec3 d = arm->boneWorldPosition(b) - s.pressPositions[b];
        value = static_cast<double>(glm::length(glm::vec2(d.x, d.z))) * 1000.0;
    } else if (key == QLatin1String("euler") && bone >= 0 && part.size() > 2) {
        const QString letter = part[2].toLower();
        const int     axis = letter == QLatin1String("x") ? 0 : letter == QLatin1String("y") ? 1 : letter == QLatin1String("z") ? 2 : -1;
        if (axis < 0) {
            return false; // (it used to read z)
        }
        value = arm->boneEuler(static_cast<std::size_t>(bone))[axis];
    } else {
        return false;
    }
    return true;
}

/// What a user would see, as numbers: where the grabbed point is against the cursor, what the
/// body did since the press, the feet, the steps.
void VulkanWindow::scriptReport(const char* label) {
    IkScript&       s = *m_script;
    const Armature* arm = scene().figureArmature();
    if (arm == nullptr) {
        return;
    }
    const auto moved = [&](int bone) { return static_cast<float>(movedSincePress(*arm, s, bone)); };
    glm::vec3 grab(0.0f);
    const bool hasGrab = s.dragging && scene().ikGrabPointWorld(grab);
    const int  hip = scriptBone(arm, "hip"); // (through the alias layer, as the metrics: any rig's hips and head)
    const int  head = scriptBone(arm, "head");
    const IkRig* rig = arm->ikRig();
    double gaze = 0.0;
    double lowest = 0.0;
    scriptMetric(QStringLiteral("gaze"), gaze);
    double meshLow = 0.0;
    scriptMetric(QStringLiteral("lowest"), lowest);
    scriptMetric(QStringLiteral("meshlow"), meshLow);
    say("[ikscript]   [%s] gaze %.1f deg | lowest joint %.0f mm | lowest skin %.0f mm | worst move: %s at tick %d\n", label, gaze,
        lowest, meshLow, s.jumpBone >= 0 ? arm->boneName(static_cast<std::size_t>(s.jumpBone)).c_str() : "-", s.jumpTick);
    say("[ikscript]   [%s] grab-to-cursor %.1f mm | hips moved %.1f mm, head %.1f mm | pelvis euler (%.1f %.1f %.1f) | "
        "steps %d | worst single-tick joint move %.1f mm\n",
        label, hasGrab ? glm::length(grab - s.cursorWorld) * 1000.0f : 0.0f, moved(hip), moved(head),
        hip >= 0 ? arm->boneEuler(static_cast<std::size_t>(hip)).x : 0.0f,
        hip >= 0 ? arm->boneEuler(static_cast<std::size_t>(hip)).y : 0.0f,
        hip >= 0 ? arm->boneEuler(static_cast<std::size_t>(hip)).z : 0.0f,
        rig != nullptr ? rig->stepsTaken() : 0, s.jumpMax * 1000.0f);
    // The posed channels, for a record of what the pose IS (bones turned more than half a degree).
    QString posed;
    int     listed = 0;
    for (std::size_t i = 0; i < arm->boneCount() && listed < 40; ++i) {
        const glm::vec3& e = arm->boneEuler(i);
        if (std::max({std::abs(e.x), std::abs(e.y), std::abs(e.z)}) > 0.5f && arm->boneWorldPosition(i).y > -1.0f) {
            const std::string& name = arm->boneName(i);
            // (Digits are noise here: by the reference figure's names — and, for a rig that names
            // them otherwise, by what the rig itself reads as a finger's or a toe's joint.)
            const RigRole role = rig != nullptr && rig->roles().built() ? rig->roles().role(static_cast<int>(i)) : RigRole::None;
            if (name.find("Toe") != std::string::npos || name.find("Carpal") != std::string::npos ||
                name.find("Index") != std::string::npos || name.find("Mid") != std::string::npos ||
                name.find("Ring") != std::string::npos || name.find("Pinky") != std::string::npos ||
                name.find("Thumb") != std::string::npos || role == RigRole::Finger || role == RigRole::Toe) {
                continue;
            }
            posed += QStringLiteral(" %1(%2 %3 %4)").arg(QString::fromStdString(name)).arg(e.x, 0, 'f', 0).arg(e.y, 0, 'f', 0).arg(e.z, 0, 'f', 0);
            ++listed;
        }
    }
    say("[ikscript]   [%s] posed:%s\n", label, qPrintable(posed));
}

} // namespace pose
