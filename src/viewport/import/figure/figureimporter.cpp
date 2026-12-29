// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file figureimporter.cpp
 * @brief Implementation of FigureImporter — the figure import pipeline, step by step. See
 *        figureimporter.h.
 *
 * This file is the readable spine of the figure importer: loadFigureFile() runs the stages in
 * order and every stage lives in its own module — geometryparser (the cage), morphresolver +
 * morphparser (the character's shape), nodeparser + bonefixups (the skeleton), skinparser (the
 * weights), correctivescan (the pose correctives), uvparser + subdivision (the render mesh),
 * scenematerials (the materials), followeraddons (the followers). What stays here is what JOINS
 * modules, each a function above loadFigureFile, in the order it runs: where the base geometry
 * is (locateBaseGeometry), the dialed-morph bake (bakeDialedMorphs — the one place the cage is
 * mutated in place), which UV set each material zone reads (resolveZoneUvSets — it joins the
 * geometry, the scene's materials and the resolver), the skeleton and its skin
 * (loadSkeletonAndSkin), and the per-addon loop (mergePostLoadAddons), which recurses into
 * loadFigureFile itself. One UriResolver serves the whole import, addons included (same roots;
 * the document cache is what keeps a shared base file from being inflated once per addon) — and
 * the figure's own documents are let go of as soon as its correctives are found, before the
 * render mesh is assembled (see loadFigureFile).
 */

#include "figureimporter.h"

#include "bonefixups.h"
#include "correctivescan.h"
#include "figuredocument.h"
#include "figurescope.h"
#include "figureutils.h"
#include "followeraddons.h"
#include "wearablecover.h"
#include "geometryparser.h"
#include "morphnameindex.h"
#include "morphparser.h"
#include "morphresolver.h"
#include "nodeparser.h"
#include "scenematerials.h"
#include "skinparser.h"
#include "subdivision.h"
#include "uriresolver.h"
#include "uvparser.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace pose {

namespace {

// THE PARTS A PRESET HIDES. A figure's polygons are sorted into FACE GROUPS, each named after the
// node — the bone — whose part of the figure it is, and the format shows or hides a part by that
// node's "Visible" channel: set in the scene itself (a node's own channel), or DRIVEN by a dial of
// the preset (a hairstyle's "hide the back hair", "hide the fringe": a switch whose formula takes
// the node's Visible to nothing — ResolvedShape::nodeVisibility). A hairstyle commonly ships
// several styles in one mesh and hides what the chosen style does not use; drawn with every part
// shown it wore them all at once (an updo with its long back hair hanging down under it).
//
// A node is hidden when (its own Visible + what the formulas add) x what they multiply by is
// under a half. Its face group's polygons are taken out of @p geo — before the subdivision, the
// UV sets and the assembly, which key on each face's own source index and are indifferent to a
// face that is not there; the cage's VERTICES stay (every index, weight and morph keeps its
// place). The figure node itself is never hidden here (a figure saved hidden is still imported:
// the user asked for it), and a node hides its own group alone, not its children's.
// POSESTUDIO_FIGURE_SHOW_HIDDEN_PARTS=1 keeps every part (the import as it was).
void hidePartsOf(const nlohmann::json& root, const nlohmann::json* figureNode, const ResolvedShape& shape,
                 GeometryData& geo, ShapeReport& report) {
    static const bool kShowAll = std::getenv("POSESTUDIO_FIGURE_SHOW_HIDDEN_PARTS") != nullptr;
    if (kShowAll || geo.faceGroups.empty() || figureNode == nullptr) {
        return;
    }
    const std::string figureId = stringOf(*figureNode, "id");
    // The scene's nodes: each one's parent, the bone it instances (its url's fragment — a scene
    // of several figures renames the node, "hip-1", and keeps the url), and its own Visible.
    struct SceneNode {
        std::string parent;
        std::string bone;
        double      visible = 1.0;
    };
    std::unordered_map<std::string, SceneNode> nodes;
    const nlohmann::json* scene = childOf(&root, "scene");
    const nlohmann::json* list = childOf(scene, "nodes");
    if (list != nullptr && list->is_array()) {
        for (const auto& n : *list) {
            if (!n.is_object()) {
                continue;
            }
            const std::string id = stringOf(n, "id");
            if (id.empty()) {
                continue;
            }
            SceneNode node;
            const std::string parent = stringOf(n, "parent");
            node.parent = urlDecode(!parent.empty() && parent[0] == '#' ? parent.substr(1) : parent);
            const std::string url = stringOf(n, "url");
            const std::size_t hash = url.rfind('#');
            node.bone = hash == std::string::npos ? id : urlDecode(url.substr(hash + 1));
            if (const auto extra = n.find("extra"); extra != n.end() && extra->is_array()) {
                for (const auto& block : *extra) {
                    const nlohmann::json* channels = childOf(&block, "channels");
                    if (channels == nullptr || !channels->is_array()) {
                        continue;
                    }
                    for (const auto& entry : *channels) {
                        const nlohmann::json* channel = childOf(&entry, "channel");
                        if (channel == nullptr || !channel->is_object() || stringOf(*channel, "id") != "Visible") {
                            continue;
                        }
                        if (!numberOf(*channel, "current_value", node.visible)) {
                            numberOf(*channel, "value", node.visible);
                        }
                    }
                }
            }
            nodes.emplace(id, std::move(node));
        }
    }
    // Is @p id a node of THIS figure (the figure node an ancestor of it)? Every node of a scene
    // of one figure is; the walk is bounded against a parent loop in a damaged file.
    const auto ofThisFigure = [&](const std::string& id) {
        std::string at = id;
        for (std::size_t step = 0; step <= nodes.size(); ++step) {
            const auto it = nodes.find(at);
            if (it == nodes.end()) {
                return false;
            }
            if (it->second.parent == figureId) {
                return true;
            }
            at = it->second.parent;
        }
        return false;
    };
    // Each bone's visibility: its node's own, with what the dials' formulas drive of it.
    std::unordered_map<std::string, double> visible;
    for (const auto& [id, node] : nodes) {
        if (id != figureId && ofThisFigure(id)) {
            visible[node.bone] = node.visible;
        }
    }
    for (const auto& [bone, driven] : shape.nodeVisibility) {
        if (bone == figureId || bone == stringOf(*figureNode, "name")) {
            continue;
        }
        const auto   it = visible.find(bone);
        const double own = it != visible.end() ? it->second : 1.0; // (a bone the scene does not list: shown)
        visible[bone] = (own + static_cast<double>(driven.plus)) * static_cast<double>(driven.times);
    }
    std::vector<char>        hiddenGroup(geo.faceGroups.size(), 0);
    std::vector<std::size_t> polygons(geo.faceGroups.size(), 0);
    bool                     any = false;
    for (std::size_t g = 0; g < geo.faceGroups.size(); ++g) {
        const auto it = visible.find(geo.faceGroups[g]);
        if (it != visible.end() && it->second < 0.5) {
            hiddenGroup[g] = 1;
            any = true;
        }
    }
    if (!any) {
        return;
    }
    const auto hiddenFace = [&](const GeometryData::Face& f) {
        return f.group >= 0 && static_cast<std::size_t>(f.group) < hiddenGroup.size() &&
               hiddenGroup[static_cast<std::size_t>(f.group)] != 0;
    };
    for (const GeometryData::Face& f : geo.faces) {
        if (hiddenFace(f)) {
            ++polygons[static_cast<std::size_t>(f.group)];
        }
    }
    geo.faces.erase(std::remove_if(geo.faces.begin(), geo.faces.end(), hiddenFace), geo.faces.end());
    for (std::size_t g = 0; g < geo.faceGroups.size(); ++g) {
        if (hiddenGroup[g] != 0) {
            report.hidden.push_back({geo.faceGroups[g], polygons[g]});
        }
    }
}

// Applies the preset's dialed shape morphs to the base vertices — this is what turns the generic
// base figure into the specific character. A character rarely dials the shape morphs directly; it
// dials a *control* whose driver formulas drive the real morphs — often several, a head, a body,
// the feet — so resolveDialedMorphs() walks that graph (for the figure @p scope names: a scene
// lists every figure's dials side by side) and returns each reached morph file + weight. We then
// bake its sparse deltas (position += weight · delta). Controls/scales resolve to no deltas and
// no-op; a morph that fails to load is skipped rather than aborting the whole import, and SAID:
// @p report lists what was applied and what could not be. Returns the resolved shape — the
// reached channels (the corrective scan needs both their folders and their weights), the figure
// scale and the joint-centre offsets the same formulas drive.
ResolvedShape bakeDialedMorphs(const nlohmann::json& presetRoot, UriResolver& resolver,
                               const std::string& presetDir, const FigureScope& scope,
                               MorphNameIndex& morphNames, GeometryData& geo, ShapeReport& report) {
    ResolvedShape shape =
        resolveDialedMorphs(presetRoot, resolver, presetDir, scope, geo.positions.size(), &morphNames);
    report.missing = shape.missing;
    // (Every morph document the loop below asks for is in the resolver's cache already: the walk
    // read each reached channel's file to find its formulas — across cores, a wave at a time.)
    for (const DialedMorph& dialed : shape.morphs) {
        std::shared_ptr<const FigureDocument> morphDoc; // keeps a morph file alive through its bake
        const nlohmann::json*                 morphRoot = nullptr;
        std::string                           fragment;
        if (!dialed.url.empty() && dialed.url[0] == '#') {
            morphRoot = &presetRoot; // a morph the preset carries in its own modifier_library
            fragment = dialed.id;
        } else {
            const ResolvedUri ru = resolver.resolve(dialed.url, presetDir);
            if (!ru.resolved()) {
                continue; // the walk already reported its file as missing
            }
            try {
                morphDoc = resolver.loadDocument(ru);
            } catch (const std::exception&) {
                continue;
            }
            morphRoot = &morphDoc->root();
            fragment = ru.fragment;
        }
        std::size_t             authoredFor = 0;
        std::vector<MorphDelta> deltas;
        try {
            deltas = parseMorphDeltas(*morphRoot, fragment, &authoredFor);
        } catch (const std::exception&) {
            // A delta that is no number, a morph block of the wrong type: this one morph is left
            // out — and said — where it used to take the whole import with it.
            report.missing.push_back(dialed.id + ": its deltas could not be read");
            continue;
        }
        if (deltas.empty()) {
            continue; // a control, a scale
        }
        // A morph says how many vertices the geometry it was made for has. One made for another
        // geometry indexes other vertices: added to this cage it moves whichever of ours happen to
        // share the numbers. (The walk refuses such a morph before it reads anything of it, so
        // none reaches this loop: the test stays as the bake's own guard.)
        if (authoredFor != 0 && authoredFor != geo.positions.size()) {
            report.missing.push_back(dialed.id + ": made for another geometry (" +
                                     std::to_string(authoredFor) + " vertices, this one has " +
                                     std::to_string(geo.positions.size()) + ")");
            continue;
        }
        for (const auto& [vertexIndex, delta] : deltas) {
            if (vertexIndex < geo.positions.size()) {
                geo.positions[vertexIndex] += dialed.weight * delta;
            }
        }
        report.applied.push_back({dialed.id, dialed.weight, deltas.size()});
    }
    return shape;
}

// The UV set each material zone reads its maps through, and the sets themselves (`perZone` points
// into this object, which is why it is filled in place and never copied).
struct ZoneUvSets {
    UvSet                                                   defaultSet;
    std::unordered_map<std::string, std::unique_ptr<UvSet>> own;     // by resolved key; null = refused
    std::vector<const UvSet*>                               perZone; // one per material zone (>= 1)
    int                                                     zonesOnOwnSet = 0;

    ZoneUvSets() = default;
    ZoneUvSets(const ZoneUvSets&) = delete;
    ZoneUvSets& operator=(const ZoneUvSets&) = delete;
};

// The UV sets. The base geometry names the DEFAULT (resolved relative to the base file, @p baseDir),
// and each scene material may name the set ITS zone's maps are painted on (`uv_set`, resolved
// relative to the preset): a newer generation's character commonly keeps the previous
// generation's skin maps and names that generation's layout for the skin zones while its eyes
// and nails use the new one. The two layouts differ by a few dozen UVs and seam entries —
// read through the default alone, every skin feature landed a little off: a crack along the
// scalp's seam, a patch between the shoulder blades, the throat's notch displaced (found
// 2026-10-26). Each distinct set is parsed once and shared by the zones that name it; a set
// authored for another cage (its vertex_count is not this geometry's) is refused — indexed by
// base vertex, it would scramble the mapping — and the zone keeps the default, as a zone whose
// set cannot be read does. POSESTUDIO_UV_DEFAULT_ONLY is the A/B: the default for every zone.
void resolveZoneUvSets(const GeometryData& geo, const nlohmann::json& root, const FigureScope& scope,
                       UriResolver& resolver, const std::string& baseDir,
                       const std::string& presetDir, ZoneUvSets& sets, std::vector<std::string>& skipped) {
    std::string defaultUvKey; // the resolved "path#fragment": a material naming it shares the parse
    if (!geo.defaultUvSetUri.empty()) {
        const ResolvedUri uru = resolver.resolve(geo.defaultUvSetUri, baseDir);
        if (uru.resolved()) {
            // The mapping is an OPTIONAL part of a figure: a UV file that is missing leaves it
            // unmapped, and so does one that is there and cannot be read — said, where it used to
            // fail the whole import (every zone's own set, below, was already guarded so).
            try {
                std::shared_ptr<const FigureDocument> uvDoc = resolver.loadDocument(uru);
                sets.defaultSet = parseUvSet(uvDoc->root(), uru.fragment);
                defaultUvKey = uru.path + '#' + uru.fragment;
            } catch (const std::exception& e) {
                sets.defaultSet = UvSet();
                skipped.push_back(std::string("the default UV set: ") + e.what());
            }
        }
    }
    // At least one entry: untagged geometry is one zone to the assembly (subdivision.cpp's
    // zoneOf), and reads the default set through it.
    sets.perZone.assign(std::max<std::size_t>(geo.materialZones.size(), 1), &sets.defaultSet);
    if (std::getenv("POSESTUDIO_UV_DEFAULT_ONLY") == nullptr) {
        const std::unordered_map<std::string, std::string> zoneUris = sceneMaterialUvSets(root, scope);
        for (std::size_t zone = 0; zone < geo.materialZones.size(); ++zone) {
            const auto named = zoneUris.find(geo.materialZones[zone]);
            if (named == zoneUris.end()) {
                continue;
            }
            try {
                const ResolvedUri uru = resolver.resolve(named->second, presetDir);
                if (!uru.resolved()) {
                    continue;
                }
                const std::string key = uru.path + '#' + uru.fragment;
                if (key == defaultUvKey) {
                    continue;
                }
                auto it = sets.own.find(key);
                if (it == sets.own.end()) {
                    auto set = std::make_unique<UvSet>(
                        parseUvSet(resolver.loadDocument(uru)->root(), uru.fragment));
                    const bool fits = !set->empty() &&
                                      (set->vertexCount == 0 ||
                                       set->vertexCount == geo.positions.size());
                    if (!fits) {
                        set.reset(); // remembered as refused, so it is not re-read per zone
                    }
                    it = sets.own.emplace(key, std::move(set)).first;
                }
                if (it->second) {
                    sets.perZone[zone] = it->second.get();
                    ++sets.zonesOnOwnSet;
                }
            } catch (const std::exception&) {
                // An unreadable set: the zone keeps the default, as every zone did before.
            }
        }
    }
}


// HER SKIN AS A SURFACE for the clearance a wearable keeps (FitSurface, figuredata.h): the render
// triangles of her own visible, unmasked zones — read before any follower is merged in — welded
// by subdivided-cage vertex, at their morphed places and at the places the subdivision gives the
// UNMORPHED cage: her morph deltas carried over the subdivision's own stencils (the correctives'
// carry, over one dense field), taken off the morphed positions. Catmull-Clark is linear, so that
// is the base figure's render surface to the rounding, with no second subdivision.
FitSurface buildFitSurface(const SubdivisionResult& sub, std::size_t cageVertexCount,
                           const std::vector<glm::vec3>& cageDeltas, const std::vector<FigureMesh>& meshes) {
    FitSurface surface;
    if (sub.vertexCount == 0) {
        return surface;
    }
    std::vector<PoseCorrective> carried(1);
    carried[0].deltas.reserve(cageDeltas.size());
    for (std::size_t i = 0; i < cageDeltas.size() && i < cageVertexCount; ++i) {
        if (glm::dot(cageDeltas[i], cageDeltas[i]) > 0.0f) {
            carried[0].deltas.emplace_back(static_cast<uint32_t>(i), cageDeltas[i]);
        }
    }
    carryCorrectivesToSubdivided(sub, cageVertexCount, carried);
    std::vector<glm::vec3> delta(sub.vertexCount, glm::vec3(0.0f));
    for (const auto& [index, d] : carried[0].deltas) {
        if (index < delta.size()) {
            delta[index] = d;
        }
    }
    surface.morphed.assign(sub.vertexCount, glm::vec3(0.0f));
    surface.base.assign(sub.vertexCount, glm::vec3(0.0f));
    surface.normals.assign(sub.vertexCount, glm::vec3(0.0f));
    surface.joints.assign(sub.vertexCount, glm::uvec4(0));
    surface.weights.assign(sub.vertexCount, glm::vec4(1.0f, 0.0f, 0.0f, 0.0f));
    std::vector<uint8_t> placed(sub.vertexCount, 0);
    for (const FigureMesh& zone : meshes) {
        // (A hidden zone, a clear shell or a masked card is no skin a wearable keeps off: the
        // followers' projection draws the same line at opacity 0.06.)
        if (zone.material.opacity <= 0.06f || !zone.material.opacityMapPath.empty() || zone.baseVertex.size() != zone.vertices.size()) {
            continue;
        }
        for (std::size_t i = 0; i < zone.vertices.size(); ++i) {
            const uint32_t b = zone.baseVertex[i];
            if (b < sub.vertexCount && !placed[b]) {
                surface.morphed[b] = zone.vertices[i].pos;
                surface.base[b] = zone.vertices[i].pos - delta[b];
                surface.normals[b] = zone.vertices[i].normal; // (whole-surface normals: a seam's copies agree)
                surface.joints[b] = zone.vertices[i].joints;
                surface.weights[b] = zone.vertices[i].weights;
                placed[b] = 1;
            }
        }
        for (std::size_t i = 0; i + 2 < zone.indices.size(); i += 3) {
            const uint32_t a = zone.baseVertex[zone.indices[i]];
            const uint32_t b = zone.baseVertex[zone.indices[i + 1]];
            const uint32_t c = zone.baseVertex[zone.indices[i + 2]];
            if (a < sub.vertexCount && b < sub.vertexCount && c < sub.vertexCount && a != b && b != c && a != c) {
                surface.triangles.push_back(a);
                surface.triangles.push_back(b);
                surface.triangles.push_back(c);
            }
        }
    }
    return surface;
}

FigureData loadFigureFile(const std::string& path, UriResolver& resolver, bool includeAddons,
                          const std::string& nodeId = {});

// Where a file's figure geometry is, and the file it is in.
struct BaseGeometry {
    const nlohmann::json*                 entry = nullptr; ///< The geometry_library entry (never null once located).
    std::shared_ptr<const FigureDocument> document;        ///< The referenced base file, kept alive; null when the geometry is the loaded file's own.
    std::string                           directory;       ///< The base file's folder (its Morphs tree, its UV references).
    std::string                           file;            ///< The base figure .dsf itself (sibling-base corrective matching).
};

// Locate the base geometry: the one the scene's figure node names. For a preset that is another
// file (geometries[0].url = "/data/…/Figure.dsf#geometry"); for a base .dsf it is the file's
// own geometry_library ("#geometry", or no figure node at all). The figure node is asked
// FIRST: a user-saved character can carry a geometry_library of its own — a prop that was never
// saved as an asset is embedded in the scene file — and taken for a base file on the strength
// of that key, one such character imported as her prop (found 2026-11-10).
BaseGeometry locateBaseGeometry(const nlohmann::json& root, const std::string& path,
                                const std::string& presetDir, UriResolver& resolver, const std::string& nodeId) {
    BaseGeometry base;
    base.directory = presetDir;
    base.file = path;

    const std::string geomUri = findGeometryUri(root, nodeId);
    if (geomUri.empty() || geomUri[0] == '#') {
        if (!root.contains("geometry_library")) {
            throw FigureImportError(FigureImportError::Kind::NotAFigure,
                                    "figure import: no geometry reference found in " + path);
        }
        base.entry = findGeometryEntry(root, referencedId(geomUri));
    } else {
        const ResolvedUri ru = resolver.resolve(geomUri, presetDir);
        if (!ru.resolved()) {
            throw FigureImportError(FigureImportError::Kind::ContentNotFound,
                                    "figure import: cannot resolve base geometry '" + geomUri + "'");
        }
        base.document = resolver.loadDocument(ru);
        base.directory = directoryOf(ru.path);
        base.file = ru.path;
        base.entry = findGeometryEntry(base.document->root(), ru.fragment);
    }
    if (!base.entry) {
        throw std::runtime_error("figure import: base geometry library is empty");
    }
    return base;
}

// How many times a FOLLOWER's or a FITTED WEARABLE's cage is subdivided: as its own file says.
// The figure herself is always subdivided once (every reading the engine makes of a body — the skin
// shell, the body mesh sample, the fold contacts — is calibrated on that mesh), but a figure loaded
// beside her is its author's: of the hair figures in one content library (surveyed 2026-12-17) 148
// of 204 declare their geometry a POLYGON MESH — cards as they were modelled, never smoothed — and
// subdivided like a body a hairstyle had four times the vertices it was made with (a long one 181,000
// of them, 720,000 after), card corners rounded, and four times the memory and the time to fit.
// The geometry instance in the scene node says it ("type", "current_subdivision_level"), else the
// geometry itself: a polygon mesh is not subdivided, a subdivision surface once at most (a level of
// 2 or 3 is a render setting: the viewport's level is one), and a file that says nothing is
// subdivided once, as every file was. POSESTUDIO_FIGURE_SUBDIVIDE_ALL is the A/B (every file once).
int declaredSubdivisionLevels(const nlohmann::json* figureNode, const nlohmann::json& geometryEntry) {
    if (std::getenv("POSESTUDIO_FIGURE_SUBDIVIDE_ALL") != nullptr) {
        return 1;
    }
    const nlohmann::json* instance = nullptr;
    if (figureNode != nullptr) {
        const auto g = figureNode->find("geometries");
        if (g != figureNode->end() && g->is_array() && !g->empty() && g->front().is_object()) {
            instance = &g->front();
        }
    }
    const auto typeOf = [](const nlohmann::json* object) -> std::string {
        if (object == nullptr || !object->is_object()) {
            return {};
        }
        const auto it = object->find("type");
        return it != object->end() && it->is_string() ? it->get<std::string>() : std::string();
    };
    const auto levelOf = [](const nlohmann::json* object) -> int {
        if (object == nullptr || !object->is_object()) {
            return -1;
        }
        const auto it = object->find("current_subdivision_level");
        return it != object->end() && it->is_number() ? std::max(0, it->get<int>()) : -1;
    };
    std::string type = typeOf(instance);
    if (type.empty()) {
        type = typeOf(&geometryEntry);
    }
    if (type == "polygon_mesh") {
        return 0;
    }
    int level = levelOf(instance);
    if (level < 0) {
        level = levelOf(&geometryEntry);
    }
    return level < 0 ? 1 : std::min(level, 1);
}

// Skeleton + skin weights (from the base file's node_library + its SkinBinding modifier), parsed
// *before* assembly so each de-indexed render vertex can carry its base vertex's joint weights.
// Fills @p out.bones (moved by the shape's joint-centre offsets, twist bones locked) and
// @p out.shape.jointsMoved; returns the weights per BASE-cage vertex, which subdivision refines
// onto the render mesh's vertices (empty for an unrigged figure).
std::vector<VertexSkin> loadSkeletonAndSkin(const nlohmann::json& baseRoot, const ResolvedShape& shape,
                                            const GeometryData& geo, FigureData& out) {
    const JointCenterOffsets& jointCenterOffsets = shape.jointCenterOffsets; // per-bone rest-origin shifts
    if (const auto nodeLib = baseRoot.find("node_library"); nodeLib != baseRoot.end()) {
        out.bones = parseSkeleton(*nodeLib);
    }

    // Shift each joint's rest origin by the morph-driven center_point adjustments, so the skeleton
    // matches the character's morphed proportions (a base-figure rig around a morphed mesh would pivot
    // limbs at the wrong places, and the joint overlay would float off the body).
    applyJointCenterOffsets(out.bones, jointCenterOffsets);
    for (const FigureBone& bone : out.bones) {
        const auto moved = jointCenterOffsets.find(bone.name);
        if (moved != jointCenterOffsets.end() && glm::length(moved->second) > 1e-4f) {
            ++out.shape.jointsMoved;
        }
    }

    std::vector<VertexSkin> vertexSkins;
    if (!out.bones.empty()) {
        // Twist bones sit mid-limb where there's no real joint; keep their axial twist but forbid the
        // mid-bone bend the figure would otherwise allow. Done after the origins (incl. morph-driven
        // offsets) are final, so each bone's length direction reflects the character's proportions.
        lockTwistBoneBendAxes(out.bones);

        std::unordered_map<std::string, int> boneNameToIndex;
        for (int i = 0; i < static_cast<int>(out.bones.size()); ++i) {
            boneNameToIndex.emplace(out.bones[i].name, i);
        }
        if (const auto modLib = baseRoot.find("modifier_library"); modLib != baseRoot.end()) {
            if (const nlohmann::json* skin = findSkinBinding(*modLib)) {
                // The binding's own vertex_count wins over the cage size where it is SMALLER: the
                // tail cage vertices then get no entry and subdivision pads them as zero-weight
                // (unskinned) vertices rather than failing. It never exceeds the cage — the count
                // sizes two arrays, a file that says two thousand million asked for a hundred
                // gigabytes, and weights past the cage are never read anyway — and a count that is
                // no count (zero, negative) is the cage's.
                const int cage = static_cast<int>(geo.positions.size());
                int       vc = intOf(*skin, "vertex_count", cage);
                if (vc <= 0 || vc > cage) {
                    vc = cage;
                }
                vertexSkins = parseSkinWeights(*skin, vc, boneNameToIndex);
            }
        }
    }
    return vertexSkins;
}

// Fitted follower addons (anime eyeballs, lashes, …) the preset declares in its post-load block.
// Characters built this way deliberately hide the standard surfaces the follower replaces (e.g.
// every stock eye surface dialed to cutout 0), so WITHOUT this step such a figure imports with
// empty eye sockets. Each addon is a self-describing wearable figure: load it through this same
// pipeline, apply its materials preset, and merge it into the figure. Failures skip just that
// addon — a missing follower must not sink the character import. @p geo is the figure's MORPHED
// cage, @p baseCagePositions its positions before the morphs: the followers are authored against
// the latter and projected onto the former.
void mergePostLoadAddons(FigureData& out, const nlohmann::json& root, const AddonProjection& projection,
                         const std::vector<glm::vec3>& baseCagePositions, UriResolver& resolver,
                         const std::string& presetDir) {

    // Every follower is loaded and given the presets ITS slot lists first, in slot order; a
    // failure skips that follower alone.
    struct LoadedAddon {
        FigureData               data;
        std::vector<std::string> presetUris; // the slot's own, applied in full below
    };
    std::vector<LoadedAddon> loaded;
    for (const AddonRef& addonRef : findPostLoadAddons(root)) {
        try {
            const ResolvedUri location = resolver.resolve(addonRef.assetUri, presetDir);
            if (!location.resolved()) {
                continue;
            }
            LoadedAddon entry{loadFigureFile(location.path, resolver, false), addonRef.presetUris};
            for (const std::string& presetUri : addonRef.presetUris) {
                try {
                    const ResolvedUri presetLoc = resolver.resolve(presetUri, presetDir);
                    const std::shared_ptr<const FigureDocument> addonPresetDoc =
                        resolver.loadDocument(presetLoc);
                    // Relative (non-root-relative) references inside the preset resolve against
                    // the preset document's OWN directory — not the character preset's — or a
                    // relative image_file path would silently miss and drop the map.
                    const std::string addonPresetDir = directoryOf(presetLoc.path);
                    // A materials preset comes in either form; each applier no-ops when its
                    // section is absent (the anime-eye presets use the animation-track form),
                    // so a non-material preset document just passes through harmlessly.
                    applySceneMaterials(entry.data, addonPresetDoc->root(), resolver,
                                        addonPresetDir, nullptr, /*followerPreset=*/true);
                    applyAnimationMaterials(entry.data, addonPresetDoc->root(), resolver,
                                            addonPresetDir);
                } catch (const std::exception&) {
                    // Unresolvable preset: the follower keeps its own materials.
                }
            }
            loaded.push_back(std::move(entry));
        } catch (const std::exception&) {
            continue;
        }
    }

    // A hierarchical-materials preset addresses each figure BY NODE NAME, and the format's own
    // loader applies it to the whole hierarchy whichever slot lists it. One generation's
    // "add-on maps" preset carries its eyelash AND its tear follower's materials side by side,
    // and the base figure and several characters list it under the TEAR slot alone — while the
    // eyelash follower's own file holds only a grey placeholder material. Applied to the tear
    // alone, the lashes rendered as opaque grey strips (the known gap until 2026-10-26). So
    // every slot's presets reach every OTHER follower too, restricted to the tracks addressed
    // to that follower's node; the scene-materials form stays with its own slot (it has no
    // node to filter by, and no content needs it across slots). POSESTUDIO_ADDON_PRESETS_OWN_SLOT
    // is the A/B: each follower gets its own slot's presets alone, as before.
    const bool ownSlotOnly = std::getenv("POSESTUDIO_ADDON_PRESETS_OWN_SLOT") != nullptr;
    for (std::size_t i = 0; i < loaded.size() && !ownSlotOnly; ++i) {
        std::unordered_set<std::string> applied(loaded[i].presetUris.begin(),
                                                loaded[i].presetUris.end());
        for (std::size_t j = 0; j < loaded.size(); ++j) {
            if (j == i) {
                continue;
            }
            for (const std::string& presetUri : loaded[j].presetUris) {
                if (!applied.insert(presetUri).second) {
                    continue; // its own slot applied it in full, or another slot already did
                }
                try {
                    const ResolvedUri presetLoc = resolver.resolve(presetUri, presetDir);
                    const std::shared_ptr<const FigureDocument> otherSlotPresetDoc =
                        resolver.loadDocument(presetLoc);
                    applyAnimationMaterials(loaded[i].data, otherSlotPresetDoc->root(), resolver,
                                            directoryOf(presetLoc.path),
                                            /*onlyFigureNode=*/true);
                } catch (const std::exception&) {
                    // Unresolvable preset: this follower keeps what it has.
                }
            }
        }
    }

    for (LoadedAddon& entry : loaded) {
        // Shape-follow only the followers authored against the BASE figure. A populated
        // graft marks a vendor-fitted in-place replacement (e.g. an anime character's
        // custom eyeballs) — projecting the morph onto those double-shifts them off the
        // face, verified both ways on real content.
        if (projection.anyDelta && !entry.data.graftPopulated) {
            followParentShape(entry.data, baseCagePositions, projection.cageDeltas,
                              projection.eligibleCageVerts);
        }
        mergeAddonFigure(out, std::move(entry.data));
    }
}

// The full loader. `includeAddons` is true for the user-facing entry point and false for the
// follower-addon recursion (an addon must not pull in further addons — one level is what the
// format's addon loader does, and it also bounds the recursion). The same flag also means "this is
// the top-level figure": pose correctives are only discovered and carried for it, since a merged
// follower's correctives are dropped anyway (their delta indices mean nothing in the merged
// base-vertex space). @p resolver is shared with the recursion — same roots, one document cache.
FigureData loadFigureFile(const std::string& path, UriResolver& resolver, bool includeAddons,
                          const std::string& nodeId) {
    const std::string presetDir = directoryOf(path);

    FigureDocument presetDoc = FigureDocument::loadFromFile(path);
    const nlohmann::json& root = presetDoc.root();

    // WHICH figure node: the scene's first (findFigureNode), or the one a wearable's piece names.
    const nlohmann::json* figureNode = findFigureNode(root, nodeId);
    if (!nodeId.empty() && figureNode == nullptr) {
        throw std::runtime_error("figure import: no figure node '" + nodeId + "' in " + path);
    }

    BaseGeometry base = locateBaseGeometry(root, path, presetDir, resolver, nodeId);
    GeometryData geo = parseGeometry(*base.entry);
    // (Read now: the figure's own geometry entry is let go of below, before the subdivision.)
    const int subdivisionLevels = includeAddons ? 1 : declaredSubdivisionLevels(figureNode, *base.entry);

    // Pre-morph copy of the base cage: follower addons are authored against THIS shape, so their
    // shape-follow projection (followParentShape) needs base positions + the morph deltas.
    std::vector<glm::vec3> baseCagePositions;
    if (includeAddons) {
        baseCagePositions = geo.positions;
    }

    // WHICH FIGURE of the scene this load is for. A user-saved character is a scene of several —
    // the character, her eyelashes, her hair, a ring — whose dials and materials are listed side
    // by side; everything read out of the scene below is read for this one (see FigureScope).
    const FigureScope scope = figureScopeOf(root, figureNode);

    // The character's shape: bake the dialed morphs into the cage.
    FigureData out;
    // (The figure's morph files by name, for the references that name a channel by id alone:
    // one list for the walk and for the corrective scan's gates, made when the first asks.)
    MorphNameIndex      morphNames(resolver, scope.assetFile);
    const ResolvedShape shape = bakeDialedMorphs(root, resolver, presetDir, scope, morphNames, geo, out.shape);
    // The parts the preset hides are left out (a hairstyle's unused styles: hidePartsOf).
    hidePartsOf(root, figureNode, shape, geo, out.shape);

    // The UV set each material zone reads (the geometry's default, or the one its material names).
    ZoneUvSets uvSets;
    resolveZoneUvSets(geo, root, scope, resolver, base.directory, presetDir, uvSets, out.skipped);

    out.figureScale = shape.figureScale;
    out.zonesOnOwnUvSet = uvSets.zonesOnOwnSet;
    out.graftPopulated = geo.graftPopulated;
    if (figureNode != nullptr) {
        out.figureNodeId = stringOf(*figureNode, "id");
        out.figureNodeName = stringOf(*figureNode, "name");
    }

    // The skeleton (following the shape's joint centres) and the skin weights per cage vertex.
    const std::vector<VertexSkin> vertexSkins =
        loadSkeletonAndSkin(base.document ? base.document->root() : root, shape, geo, out);

    // Pose correctives: auto-applied morphs driven by these joints' rotations. Discovered
    // structurally (see correctivescan), so they work across figure generations that name
    // their corrective files differently. Only meaningful once we have a skeleton to drive them,
    // and only for the top-level figure — a follower's are dropped at the merge.
    if (includeAddons && !out.bones.empty()) {
        std::unordered_set<std::string> boneNames;
        boneNames.reserve(out.bones.size());
        for (const FigureBone& b : out.bones) {
            boneNames.insert(b.name);
        }
        out.correctives = discoverCorrectives(resolver, base.directory, boneNames, shape.morphs,
                                              shape.channelValues, base.file, geo.positions.size(),
                                              &out.skipped, &morphNames);
    }

    // THE DOCUMENTS GO HERE. Everything read out of the base file and the morph files — the cage,
    // the shape, the skeleton, the skin, the correctives (whose scan was the last reader that
    // profits from the cache: it reuses the walked morph files) — is in our own structures by
    // now, and what follows reads none of them: subdivision works on the cage, the materials on
    // the preset (and on shader files it loads itself), the followers on files of their own. Kept
    // until load() returned, as they were, the parsed JSON of the base figure and of every dialed
    // morph (megabytes each) stood beside the render mesh being assembled: the importer's peak
    // memory was a fifth to a third higher (measured on six characters, 2026-12-01: 99 -> 72 MB
    // with 95 morphs, 121 -> 77 MB with 45). The resolver stays usable — a document asked for
    // again is read again. Top-level figure only: a follower's load must not drop what the
    // followers after it share. POSESTUDIO_FIGURE_KEEP_DOCUMENTS is the A/B (kept to the end).
    if (includeAddons && std::getenv("POSESTUDIO_FIGURE_KEEP_DOCUMENTS") == nullptr) {
        base.entry = nullptr;
        base.document.reset();
        resolver.releaseDocuments();
    }

    // Catmull-Clark subdivision: smooth the low-resolution base cage into the render mesh. Positions
    // follow the smooth rules while UVs (per corner, so seams stay put) and skin weights refine
    // linearly, then the result is assembled exactly like the un-subdivided path — so skinning and pose
    // correctives run unchanged, just on more vertices. Because Catmull-Clark is a *linear* operator,
    // each corrective's sparse base-cage deltas are carried onto the subdivided cage by the SAME
    // stencils (carryCorrectivesToSubdivided), so the GPU's live corrective blend needs no change.
    // Level 1 (4x faces) is a good editing-time smoothness; raise for finer at a vertex-count cost.
    // A follower or a wearable is subdivided as its file says (declaredSubdivisionLevels): hair
    // cards are mostly polygon meshes, used as modelled.
    SubdivisionResult sub = subdivideFigure(geo, uvSets.perZone, vertexSkins, subdivisionLevels);
    out.meshes = std::move(sub.meshes);
    out.baseVertexCount = sub.vertexCount;
    // Each zone says whose it is (a follower's, merged in below, said so in its own load).
    for (FigureMesh& zone : out.meshes) {
        zone.figureNode = out.figureNodeId;
        zone.figureNodeName = out.figureNodeName;
    }
    if (!out.correctives.empty()) {
        carryCorrectivesToSubdivided(sub, geo.positions.size(), out.correctives);
    }

    // Materials come from the preset's scene (a base .dsf on its own carries none -> zones keep the
    // default base color) — the ones it lists for THIS figure's geometry. Texture URIs are resolved
    // to on-disk paths inside.
    applySceneMaterials(out, root, resolver, presetDir, &scope, /*followerPreset=*/!includeAddons);

    // The followers the preset declares in its post-load block, fitted to her shape and merged in
    // (the projection is read off the figure's own zones, before any follower is merged) — and
    // what a WEARABLE fitted onto her later needs of her (FigureFitBasis: the same projection, her
    // skeleton with the followers' bones in it, her scale), so that it is fitted exactly as a
    // follower is, as a model of its own (FigureImporter::loadWearable), with no re-import of her.
    if (includeAddons) {
        AddonProjection projection = buildAddonProjection(geo, baseCagePositions, out.meshes);
        // (Her skin as a surface, read off her own zones before the followers join them: for the
        // clearance keep of a figure with a shape of her own, and for THE COVER of every figure —
        // a cap needs its margin over the base figure's own skin too, and her skinning to move
        // with it: wearablecover.h.)
        FitSurface surface = buildFitSurface(sub, geo.positions.size(), projection.cageDeltas, out.meshes);
        mergePostLoadAddons(out, root, projection, baseCagePositions, resolver, presetDir);
        auto basis = std::make_shared<FigureFitBasis>();
        basis->surface = std::move(surface);
        basis->baseCage = std::move(baseCagePositions);
        basis->cageDeltas = std::move(projection.cageDeltas);
        basis->eligibleCageVerts = std::move(projection.eligibleCageVerts);
        basis->anyDelta = projection.anyDelta;
        basis->bones = out.bones;
        basis->figureScale = out.figureScale;
        basis->correctives = out.correctives; // (her own, on her subdivided cage: the cover's)
        out.fitBasis = std::move(basis);
    }

    return out;
}

} // namespace

FigureData FigureImporter::load(const std::string& path, const std::vector<std::string>& contentRoots) const {
    UriResolver resolver(contentRoots);
    return loadFigureFile(path, resolver, /*includeAddons=*/true);
}

FigureData FigureImporter::loadWearable(const std::string& path, const std::vector<std::string>& contentRoots,
                                        const FigureFitBasis& basis) const {
    // A self-describing wearable preset (hair, today): every FITTED figure of its scene
    // (fittedFigureNodes: a hairstyle and the cap it is fitted onto, a ponytail and its bun — a prop
    // that only hangs from a bone is not one) loaded through the same pipeline a post-load follower
    // is — its own preset's materials applied — its shape made to follow the character's morphs by
    // her own projection (a wearable is authored against the base figure, as the followers are),
    // and merged, its bones matched to hers by name (mergeAddonFigure), onto HER SKELETON: the
    // wearable's FigureData begins as her bones (in her order, so that what it shares with her comes
    // out at her indices) and its own bones follow. Each zone is marked with the file
    // (FigureMesh::wearable). A piece that cannot be loaded or has no surface (a strand-based hair's
    // guide curves) is left out with a line in `skipped`; with no piece fitted the load throws.
    UriResolver              resolver(contentRoots);
    std::vector<std::string> pieces = fittedFigureNodes(FigureDocument::loadFromFile(path).root());
    if (pieces.empty()) {
        throw FigureImportError(FigureImportError::Kind::NotAFigure, "the wearable " + path + " names no figure fitted onto another");
    }
    FigureData out;
    out.bones = basis.bones;
    out.figureScale = basis.figureScale;
    bool fitted = false;
    for (const std::string& piece : pieces) {
        // A scene of one fitted figure is loaded as it always was (by its first figure node).
        const std::string node = pieces.size() > 1 ? piece : std::string();
        const std::string what = pieces.size() > 1 ? "the wearable " + path + " (" + piece + ")" : "the wearable " + path;
        try {
            FigureData data = loadFigureFile(path, resolver, false, node);
            if (data.meshes.empty()) {
                out.skipped.push_back(what + ": it has no surface");
                continue;
            }
            for (FigureMesh& mesh : data.meshes) {
                mesh.wearable = path;
            }
            // (The parts the wearable's file hides were left out at its load: reported with the fit.)
            out.shape.hidden.insert(out.shape.hidden.end(), data.shape.hidden.begin(), data.shape.hidden.end());
            // (A populated graft is a vendor's fit in place, as for a follower: not projected. A
            // wearable stands off her skin, so its follow is the SMOOTH one: followWearableShape.)
            if (basis.anyDelta && !data.graftPopulated) {
                followWearableShape(data, basis.baseCage, basis.cageDeltas, basis.eligibleCageVerts,
                                    &basis.surface); // (... and no vertex nearer her skin than modelled)
            }
            mergeAddonFigure(out, std::move(data));
            fitted = true;
        } catch (const std::exception& e) {
            out.skipped.push_back(what + ": " + e.what());
        }
    }
    if (fitted) {
        // THE COVER (wearablecover.h): a zone that lies on her skin — a cap — given a margin over
        // it and her skinning at the spot it lies over, so that her skin never shows through it.
        coverHerSkin(out, basis);
    }
    if (!fitted) {
        std::string why = "no part of the wearable " + path + " could be fitted";
        for (const std::string& line : out.skipped) {
            why += "; " + line;
        }
        throw std::runtime_error(why);
    }
    return out;
}

std::string FigureImporter::contentRootOf(const std::string& path) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dir = fs::absolute(fs::path(path), ec).parent_path();
    // The cap bounds the walk on a pathological path (a file filed absurdly deep, a filesystem
    // whose parent_path never converges); real libraries are three to six levels deep.
    for (int level = 0; level < 16 && !dir.empty(); ++level) {
        if (fs::exists(dir / "data", ec)) {
            return dir.string();
        }
        const fs::path parent = dir.parent_path();
        if (parent == dir) {
            break; // the filesystem root
        }
        dir = parent;
    }
    return std::string();
}

} // namespace pose
