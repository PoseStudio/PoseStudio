// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanwindow_materialpreset.cpp
 * @brief VulkanWindow's side of a content library's MATERIAL PRESET: a `.duf` file of an
 *        object's named surfaces (scene/materialpresetfile.h) put on the scene — each surface on
 *        the zone of that name of the object it is for, as ONE undo step.
 *        (A TU of VulkanWindow — see vulkanwindow.h for the class and its other TUs.)
 *
 * WHERE EACH SURFACE GOES. A TARGET is the zones of one figure node of one model: a figure's
 * body, the eyelashes merged into her model (their own node), a hair she wears (a model of its
 * own, attached to her), or a model with no figure nodes at all (an OBJ, an FBX: its zones as
 * one target). A target is a candidate for a preset's node only where at least one of the
 * node's surfaces names one of its zones; among the candidates —
 *
 *  - a PLAIN preset (`preset_material`: every surface is "the selection's") goes to ONE target:
 *    on the selected object the one with the most of its surfaces, the node of the selected zone
 *    breaking a tie (an eyelash preset on her lashes, where both have an "Eyelashes" zone), then
 *    the model's main node; with nothing of the selected object matching, the object in the
 *    selected figure's hierarchy, then anywhere in the scene, with the most of them. A preset of
 *    ONE surface that names no zone anywhere is put on the zone the Materials tab shows (a
 *    preset saved from a prop's one surface, put on anything — as a shader preset is);
 *  - a HIERARCHICAL preset (`preset_hierarchical_material`) is matched NODE BY NODE: its root
 *    (the figure it was saved from: "the selection") goes to the selected figure's body, its
 *    other nodes — her eyelashes, the hair or clothes she wore — to the target of that node's
 *    NAME in the selected figure's hierarchy (her model and what is attached to her), then
 *    anywhere. A node's name is compared as written, then as two instances of one figure spell
 *    it ("Longdrape Hair_622" and "LongdrapeHair": case, spaces and an instance number aside).
 *    A node that names no target takes none that an earlier node took (a geograft saved with a
 *    "Torso" surface of its own is not put on the body's Torso).
 *
 * Within a target a surface goes to every zone of its name (exact, else without regard to case).
 *
 * WHAT EACH ZONE BECOMES: its own material with the values the preset SETS put in
 * (materialWithNamedValues: a "strands off" preset changes the opacity alone), and each texture
 * slot the preset sets made what it says — a slot it sets to no map is emptied, one it does not
 * set keeps its map. The maps are found under the content roots
 * (FigureContentRoots::forFile), else by their names beside the preset and through its library
 * (AssetStore::TextureResolver), and DECODED AHEAD across the cores (decodeAhead): a
 * character's look is a few dozen 4K maps over a dozen zones. A file several zones read — the
 * face's atlas under the face, the lips and the ears — is decoded once and gutter-filled
 * against all of their islands (FillUnion), as the import fills it. A map that is found nowhere,
 * or cannot be read, leaves its slot EMPTY and is counted: the preset said the slot has a map,
 * and the zone's old one is not it. Two of the import's own rules follow a map that could not
 * be read: a specular weight read WITH a specular mask is the material's undiscounted weight
 * (MaterialPresetSurface::specularWithoutMask is the value without it), and a detail layer
 * without its map has no weight. A zone's overlays and its smoothing stay.
 *
 * THE UNDO STEP: an entry for each object whose materials changed (UndoEntry::Kind::Material),
 * all of one group (UndoEntry::group), so Ctrl+Z takes the whole preset back. The object that
 * changed most is selected afterwards, so the Materials tab shows what the preset did.
 */

#include "vulkanwindow.h"

#include "assetstore.h"         // AssetStore::TextureResolver
#include "figurecontentroots.h" // FigureContentRoots::forFile
#include "figureutils.h"        // urlDecode
#include "librarypaths.h"
#include "materialparams.h"
#include "materialpresetfile.h"
#include "pathrules.h"
#include "rendering/vulkancommon.h" // VulkanError
#include "rendering/vulkanrenderer.h"
#include "scene/model.h"
#include "scene/scene.h"
#include "uriresolver.h"

#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>

#include <algorithm>
#include <cctype>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace pose {

namespace {

/// The zones of one figure node of one model (see the file comment).
struct Target {
    int              model = -1;
    std::string      node;     ///< Mesh::figureNode ("" for a model with no figure nodes)
    std::string      nodeName; ///< Mesh::figureNodeName
    std::vector<int> meshes;
};

/// A figure node's name as two instances of one figure are compared: letters and digits alone, in
/// lower case, an instance number after a final '_' or '-' left out ("Longdrape Hair_622" and
/// "LongdrapeHair" are one; "BaseFemale" and "BaseFemaleEyelashes" are two).
std::string nodeKey(const std::string& name) {
    std::string base = name;
    const std::size_t cut = base.find_last_of("_-");
    if (cut != std::string::npos && cut + 1 < base.size() &&
        std::all_of(base.begin() + static_cast<std::ptrdiff_t>(cut) + 1, base.end(), [](unsigned char c) { return std::isdigit(c) != 0; })) {
        base.resize(cut);
    }
    std::string key;
    for (const unsigned char c : base) {
        if (std::isalnum(c) != 0) {
            key += static_cast<char>(std::tolower(c));
        }
    }
    return key;
}

/// How well target @p t's node is named @p id / @p name: 2 as written, 1 as nodeKey reads them,
/// 0 not at all.
int nameMatch(const Target& t, const std::string& id, const std::string& name) {
    if (t.node.empty() && t.nodeName.empty()) {
        return 0;
    }
    for (const std::string& said : {id, name}) {
        if (!said.empty() && (t.node == said || t.nodeName == said)) {
            return 2;
        }
    }
    for (const std::string& said : {id, name}) {
        const std::string key = nodeKey(said);
        if (!key.empty() && (nodeKey(t.node) == key || nodeKey(t.nodeName) == key)) {
            return 1;
        }
    }
    return 0;
}

bool sameZoneName(const std::string& a, const std::string& b, bool anyCase) {
    if (!anyCase) {
        return a == b;
    }
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](unsigned char x, unsigned char y) {
               return std::tolower(x) == std::tolower(y);
           });
}

/// The meshes of target @p t named @p zone: as written, else without regard to case.
std::vector<int> meshesNamed(const Scene& scene, const Target& t, const std::string& zone) {
    const Model* model = scene.modelOrNull(t.model);
    std::vector<int> found;
    if (model == nullptr) {
        return found;
    }
    for (const bool anyCase : {false, true}) {
        for (const int mesh : t.meshes) {
            if (sameZoneName(model->mesh(static_cast<std::size_t>(mesh)).name(), zone, anyCase)) {
                found.push_back(mesh);
            }
        }
        if (!found.empty()) {
            break;
        }
    }
    return found;
}

/// How many of @p zones name a zone of target @p t.
int overlapOf(const Scene& scene, const Target& t, const std::vector<std::string>& zones) {
    int count = 0;
    for (const std::string& zone : zones) {
        count += meshesNamed(scene, t, zone).empty() ? 0 : 1;
    }
    return count;
}

/// Every target of the scene, model by model, each model's nodes in the order its zones meet them.
std::vector<Target> targetsOf(const Scene& scene) {
    std::vector<Target> targets;
    for (std::size_t m = 0; m < scene.modelCount(); ++m) {
        const Model* model = scene.modelAt(m);
        if (model == nullptr) {
            continue;
        }
        const std::size_t first = targets.size();
        for (std::size_t z = 0; z < model->meshCount(); ++z) {
            const Mesh& mesh = model->mesh(z);
            auto        it = std::find_if(targets.begin() + static_cast<std::ptrdiff_t>(first), targets.end(),
                                          [&mesh](const Target& t) { return t.node == mesh.figureNode(); });
            if (it == targets.end()) {
                Target t;
                t.model = static_cast<int>(m);
                t.node = mesh.figureNode();
                t.nodeName = mesh.figureNodeName();
                targets.push_back(std::move(t));
                it = targets.end() - 1;
            }
            it->meshes.push_back(static_cast<int>(z));
        }
    }
    return targets;
}

/// A model's MAIN node: the one most of its zones are of (a figure's body, beside the eyelashes
/// merged into her model).
std::string mainNodeOf(const std::vector<Target>& targets, int model) {
    const Target* best = nullptr;
    for (const Target& t : targets) {
        if (t.model == model && (best == nullptr || t.meshes.size() > best->meshes.size())) {
            best = &t;
        }
    }
    return best != nullptr ? best->node : std::string();
}

} // namespace

bool VulkanWindow::applyMaterialPreset(const QString& path, QString* error, int* missingMaps, int* relocatedMaps, QStringList* notes) {
    const auto fail = [error](const QString& why) {
        if (error != nullptr) {
            *error = why;
        }
        return false;
    };
    m_presetReport = MaterialPresetReport{};
    if (missingMaps != nullptr) {
        *missingMaps = 0;
    }
    if (relocatedMaps != nullptr) {
        *relocatedMaps = 0;
    }
    if (!m_renderer) {
        return fail(tr("The viewport is not ready yet."));
    }
    endMaterialEdit(); // (an open edit of the tab's commits its own entry first)
    QElapsedTimer clock;
    clock.start();
    // POSESTUDIO_MATERIAL_PRESET_TRACE=1: the time each step took (what to read when a preset is slow).
    static const bool trace = qEnvironmentVariableIsSet("POSESTUDIO_MATERIAL_PRESET_TRACE");
    const auto        step = [&clock](const char* what) {
        if (trace) {
            qInfo().noquote() << "[material-preset-time]" << what << clock.elapsed() << "ms";
        }
    };

    // --- 1. READ the preset: its surfaces, as a figure import reads a zone.
    QFile in(path);
    if (!in.open(QIODevice::ReadOnly)) {
        return fail(tr("The file could not be read:\n%1").arg(in.errorString()));
    }
    const QByteArray                raw = in.readAll();
    const std::vector<std::uint8_t> bytes(raw.constBegin(), raw.constEnd());
    const std::vector<std::string>  roots = FigureContentRoots::forFile(path);
    UriResolver                     uris(roots);
    const std::string               folder = QFileInfo(path).absolutePath().toStdString();
    MaterialPreset                  preset;
    std::string                     why;
    if (!readMaterialPreset(bytes, preset, why, &uris, folder)) {
        return fail(QString::fromStdString(why));
    }
    const QString name = QFileInfo(path).fileName();
    step("read");
    for (const std::string& said : preset.notes) {
        qInfo().noquote() << "[materials]" << name << ":" << QString::fromStdString(said);
        if (notes != nullptr) {
            notes->append(QString::fromStdString(said));
        }
    }
    m_presetReport.surfaces = static_cast<int>(preset.surfaces.size());
    const Scene& scn = scene();
    if (scn.modelCount() == 0) {
        return fail(tr("There is nothing in the scene to put the material preset on. Import the object it is for first."));
    }

    // --- 2. WHERE each surface goes (the file comment's rules).
    const std::vector<Target> targets = targetsOf(scn);
    const int                 selModel = scn.selectedModelIndex();
    const int                 selZone = selModel >= 0 ? scn.selectedZoneIndex() : -1;
    // The selected figure's hierarchy: the figure the selection is (or is attached to, or the
    // figure being posed), and what is attached to her.
    int figure = selModel >= 0 && scn.attachedToIndex(selModel) >= 0 ? scn.attachedToIndex(selModel) : selModel;
    if (const Model* m = scn.modelOrNull(figure); m == nullptr || !m->isFigure()) {
        figure = scn.activeFigureIndex();
    }
    std::set<int> hierarchy;
    if (figure >= 0) {
        hierarchy.insert(figure);
        for (const int piece : scn.attachmentsOf(figure)) {
            hierarchy.insert(piece);
        }
    } else if (selModel >= 0) {
        hierarchy.insert(selModel);
    }
    const std::string selectedNode =
        selZone >= 0 && scn.modelOrNull(selModel) != nullptr ? scn.modelOrNull(selModel)->mesh(static_cast<std::size_t>(selZone)).figureNode() : std::string();

    // The preset's nodes in order: the hierarchical form's as listed (its root first), then any
    // a surface names that the list does not; a plain preset is one node, "".
    std::vector<MaterialPresetNode> nodes = preset.nodes;
    for (const MaterialPresetSurface& surface : preset.surfaces) {
        if (std::none_of(nodes.begin(), nodes.end(), [&surface](const MaterialPresetNode& n) { return n.id == surface.node; })) {
            nodes.push_back({surface.node, std::string()});
        }
    }
    // (A node with no surface is no node here: a bone a garment's hierarchy lists.)
    nodes.erase(std::remove_if(nodes.begin(), nodes.end(),
                               [&preset](const MaterialPresetNode& n) {
                                   return std::none_of(preset.surfaces.begin(), preset.surfaces.end(),
                                                       [&n](const MaterialPresetSurface& s) { return s.node == n.id; });
                               }),
                nodes.end());

    std::map<int, std::map<int, const MaterialPresetSurface*>> plan; // model → mesh → its surface
    std::set<std::pair<int, std::string>>                      taken; // targets an earlier node took
    std::vector<std::string>                                   unfound;
    for (std::size_t n = 0; n < nodes.size(); ++n) {
        const MaterialPresetNode&                 node = nodes[n];
        const bool                                root = n == 0;
        std::vector<const MaterialPresetSurface*> surfaces;
        std::vector<std::string>                  zones;
        for (const MaterialPresetSurface& surface : preset.surfaces) {
            if (surface.node == node.id) {
                surfaces.push_back(&surface);
                zones.push_back(surface.zone);
            }
        }
        // The candidates, ranked (the larger tuple wins; the earlier model on a tie).
        const Target* best = nullptr;
        std::tuple<int, int, int, int, int, int> bestRank{};
        for (const Target& t : targets) {
            const int overlap = overlapOf(scn, t, zones);
            if (overlap == 0) {
                continue;
            }
            const int  names = preset.hierarchical ? nameMatch(t, node.id, node.name) : 0;
            const bool inHierarchy = hierarchy.count(t.model) != 0;
            const bool selected = t.model == selModel;
            const bool mainNode = t.node == mainNodeOf(targets, t.model);
            if (preset.hierarchical && !root && names == 0 && taken.count({t.model, t.node}) != 0) {
                continue; // (another node's target, and not of this node's name)
            }
            std::tuple<int, int, int, int, int, int> rank;
            if (!preset.hierarchical) {
                // On the selected object first, with the most surfaces; then the selected zone's
                // node, the main node; then the selected figure's hierarchy.
                rank = {selected ? 1 : 0, inHierarchy ? 1 : 0, overlap, selected && t.node == selectedNode ? 1 : 0, mainNode ? 1 : 0, 0};
            } else if (root) {
                // The root is "the selection": the selected figure's body first.
                rank = {t.model == figure && mainNode ? 1 : 0, names, inHierarchy ? 1 : 0, overlap, selected ? 1 : 0, 0};
            } else {
                rank = {inHierarchy ? 1 : 0, names, overlap, selected ? 1 : 0, mainNode ? 0 : 1, 0};
            }
            if (best == nullptr || rank > bestRank) {
                best = &t;
                bestRank = rank;
            }
        }
        if (best == nullptr) {
            for (const std::string& zone : zones) {
                unfound.push_back(node.id.empty() ? zone : urlDecode(node.id) + " / " + zone);
            }
            continue;
        }
        taken.insert({best->model, best->node});
        for (const MaterialPresetSurface* surface : surfaces) {
            const std::vector<int> meshes = meshesNamed(scn, *best, surface->zone);
            if (meshes.empty()) {
                unfound.push_back(node.id.empty() ? surface->zone : urlDecode(node.id) + " / " + surface->zone);
                continue;
            }
            ++m_presetReport.matched;
            for (const int mesh : meshes) {
                plan[best->model][mesh] = surface;
            }
        }
    }
    // A preset of ONE surface that names no zone of anything: the zone the Materials tab shows.
    if (plan.empty() && preset.surfaces.size() == 1 && selModel >= 0 && selZone >= 0) {
        plan[selModel][selZone] = &preset.surfaces.front();
        unfound.clear();
        ++m_presetReport.matched;
    }
    m_presetReport.unmatched = static_cast<int>(unfound.size());
    if (plan.empty()) {
        QStringList names;
        for (const MaterialPresetSurface& surface : preset.surfaces) {
            names << QString::fromStdString(surface.zone);
        }
        names.removeDuplicates();
        const int shown = std::min<int>(static_cast<int>(names.size()), 8);
        return fail(tr("No surface of the material preset is a material of anything in the scene. It names %1%2. Import the object it is "
                       "for, or select one material and import a preset of one surface.")
                        .arg(names.mid(0, shown).join(QStringLiteral(", ")))
                        .arg(names.size() > shown ? tr(" and %n more", nullptr, static_cast<int>(names.size()) - shown) : QString()));
    }
    if (!unfound.empty()) {
        QStringList listed;
        for (std::size_t i = 0; i < unfound.size() && i < 8; ++i) {
            listed << QString::fromStdString(unfound[i]);
        }
        const QString said = tr("%n surface(s) of the preset are not a material of anything in the scene, and were left out: %1%2", nullptr,
                                static_cast<int>(unfound.size()))
                                 .arg(listed.join(QStringLiteral(", ")))
                                 .arg(unfound.size() > 8 ? QStringLiteral(", …") : QString());
        qInfo().noquote() << "[materials]" << name << ":" << said;
        if (notes != nullptr) {
            notes->append(said);
        }
    }

    // --- 3. WHERE the maps are: each map the plan's surfaces set, found once.
    const QString                  presetFolder = QFileInfo(path).absolutePath();
    AssetStore::TextureResolver    resolver(presetFolder, LibraryPaths::libraryRootOf(presetFolder));
    std::map<std::string, QString> found; // a surface's URI → the file ("" = found nowhere)
    int                            missing = 0;
    int                            relocated = 0;
    const auto                     fileOf = [&](const std::string& uri) -> const QString& {
        auto it = found.find(uri);
        if (it != found.end()) {
            return it->second;
        }
        // Where the URI says, under a content root; a map found under no root keeps the place it
        // should have been at, so that it is looked for by its name and, failing that, missing.
        std::string file = uris.resolve(uri, folder).path;
        if (file.empty()) {
            file = (roots.empty() ? folder : roots.front()) + urlDecode(uri);
        }
        bool          viaName = false;
        const QString at = resolver.resolve(QString::fromStdString(file), &viaName);
        if (at.isEmpty()) {
            qWarning().noquote() << "[materials] a map of" << name << "is missing:" << QDir::toNativeSeparators(QString::fromStdString(file));
            ++missing;
        } else if (viaName) {
            qInfo().noquote() << "[materials] a map of" << name << "was not at" << QDir::toNativeSeparators(QString::fromStdString(file))
                              << "and was found at" << QDir::toNativeSeparators(at);
            ++relocated;
        }
        return found.emplace(uri, at).first->second;
    };

    // Per model: the zones' materials as they are, as they will be (the named values put in), and
    // each zone's slot changes.
    struct ModelPlan {
        std::vector<MaterialParams>                                                   before;
        std::vector<MaterialParams>                                                   after;
        std::vector<std::pair<int, std::vector<std::pair<MaterialMap, std::string>>>> zoneSlots; ///< (mesh, its slot changes)
    };
    std::map<int, ModelPlan> work;
    for (const auto& [model, meshes] : plan) {
        ModelPlan& mp = work[model];
        mp.before = scn.captureMaterials(model);
        mp.after = mp.before;
        for (const auto& [mesh, surface] : meshes) {
            if (mesh < 0 || static_cast<std::size_t>(mesh) >= mp.after.size()) {
                continue;
            }
            MaterialParams& zone = mp.after[static_cast<std::size_t>(mesh)];
            zone = materialWithNamedValues(zone, surface->params, surface->named);
            std::vector<std::pair<MaterialMap, std::string>> changes;
            for (int i = 0; i < kMaterialMapCount; ++i) {
                const std::size_t slot = static_cast<std::size_t>(i);
                if (!surface->mapNamed[slot]) {
                    continue; // (a slot the preset does not set keeps its map)
                }
                const QString      want = surface->maps[slot].empty() ? QString() : fileOf(surface->maps[slot]);
                const std::string& has = zone.maps[slot].source;
                if (want.isEmpty()) {
                    if (!has.empty()) {
                        changes.emplace_back(static_cast<MaterialMap>(i), std::string());
                    }
                } else if (has.empty() || has == kImportedTexture || !PathRules::samePath(QString::fromStdString(has), want)) {
                    // (The import's own map is its file too, but it is the import's: a preset that
                    // names the very file the zone was imported with is no change worth a decode.)
                    const std::string imported =
                        has == kImportedTexture
                            ? scn.modelOrNull(model)->mesh(static_cast<std::size_t>(mesh)).slotPath(static_cast<MaterialMap>(i))
                            : std::string();
                    if (imported.empty() || !PathRules::samePath(QString::fromStdString(imported), want)) {
                        changes.emplace_back(static_cast<MaterialMap>(i), want.toStdString());
                    }
                }
            }
            if (!changes.empty()) {
                mp.zoneSlots.emplace_back(mesh, std::move(changes));
            }
        }
    }

    step("planned");
    // --- 4. APPLY: per model the slots (one batch a zone, the decodes shared across its zones),
    // then the values, then an undo entry.
    const bool busy = !scriptRunning();
    if (busy) {
        QGuiApplication::setOverrideCursor(Qt::BusyCursor);
    }
    const int group = m_nextUndoGroup++;
    int       changedMost = -1;
    int       changedMostZones = 0;
    int       changedSelected = 0;
    try {
        for (auto& [model, mp] : work) {
            const FillUnion fills = fillUnionOf(model, mp.zoneSlots, mp.after);
            DecodedSources  decoded;
            OverlayBake     bake;
            // The model's files DECODED AHEAD, across the cores (decodeAhead: decodeSlotSource then
            // takes them, a file several images are made of copied for all but the last).
            Predecoded ahead = decodeAhead(model, mp.zoneSlots, mp.after);
            step("decoded");
            m_predecoded = &ahead;
            for (const auto& [mesh, changes] : mp.zoneSlots) {
                MaterialParams&                zone = mp.after[static_cast<std::size_t>(mesh)];
                const MaterialPresetSurface*   surface = plan[model][mesh];
                const std::vector<MaterialMap> unread = applySlotSources(model, mesh, changes, bake, &zone, &decoded, &fills);
                if (!unread.empty()) {
                    // A map that was found and could not be read is a missing map: its slot
                    // emptied, counted (the warning names the file).
                    std::vector<std::pair<MaterialMap, std::string>> emptied;
                    for (const MaterialMap map : unread) {
                        emptied.emplace_back(map, std::string());
                        ++missing;
                    }
                    applySlotSources(model, mesh, emptied, bake, &zone, &decoded, &fills);
                }
                // The import's rules for a map that is not there (texturedecode.cpp): the specular
                // weight read with a mask the mask was to scale, and a detail layer's weight.
                const Mesh& now = scn.modelOrNull(model)->mesh(static_cast<std::size_t>(mesh));
                const auto  named = [surface](const char* key) {
                    return std::find(surface->named.begin(), surface->named.end(), key) != surface->named.end();
                };
                if (surface->mapNamed[static_cast<std::size_t>(MaterialMap::SpecularMask)] && named("specular") &&
                    !surface->maps[static_cast<std::size_t>(MaterialMap::SpecularMask)].empty() &&
                    !now.slotImage(MaterialMap::SpecularMask, /*imported=*/false)) {
                    zone.specular = surface->specularWithoutMask;
                }
                if (surface->mapNamed[static_cast<std::size_t>(MaterialMap::PoreDetail)] &&
                    !surface->maps[static_cast<std::size_t>(MaterialMap::PoreDetail)].empty() &&
                    !now.slotImage(MaterialMap::PoreDetail, /*imported=*/false)) {
                    zone.detailWeight = 0.0f;
                }
            }
            m_predecoded = nullptr;
            step("slots bound");
            scene().applyMaterials(model, mp.after);
            syncChosenMapFills(model);
            syncOverlayBakes(model);
            const std::vector<MaterialParams> now = scn.captureMaterials(model);
            int                               zones = 0;
            for (std::size_t z = 0; z < now.size() && z < mp.before.size(); ++z) {
                zones += now[z] == mp.before[z] ? 0 : 1;
            }
            if (zones > 0) {
                UndoEntry entry;
                entry.kind = UndoEntry::Kind::Material;
                entry.figure = model;
                entry.materials = mp.before;
                entry.group = group;
                m_undoStack.push_back(std::move(entry));
                m_presetReport.zones += zones;
                ++m_presetReport.models;
                if (zones > changedMostZones) {
                    changedMost = model;
                    changedMostZones = zones;
                }
                if (model == selModel) {
                    changedSelected = zones;
                }
            }
        }
    } catch (const VulkanError& e) {
        m_predecoded = nullptr;
        if (busy) {
            QGuiApplication::restoreOverrideCursor();
        }
        failDevice("Apply material preset", e);
        return fail(tr("The graphics device failed while the material preset was applied."));
    }
    m_predecoded = nullptr;
    if (busy) {
        QGuiApplication::restoreOverrideCursor();
    }
    // Matched surfaces that set nothing a PoseStudio material reads (an older renderer's own
    // settings): said, since the preset then seems to do nothing.
    for (const auto& [model, meshes] : plan) {
        for (const auto& [mesh, surface] : meshes) {
            const bool any = !surface->named.empty() || std::any_of(surface->mapNamed.begin(), surface->mapNamed.end(), [](bool b) { return b; });
            m_presetReport.inert += any ? 0 : 1;
        }
    }
    if (m_presetReport.zones == 0 && m_presetReport.inert > 0) {
        const QString said = tr("The preset sets only settings a PoseStudio material has no equal for (another renderer's own): nothing "
                                "was changed.");
        if (notes != nullptr) {
            notes->append(said);
        }
    }
    if (m_presetReport.zones > 0) {
        m_redoStack.clear();
        markProjectDirty();
    }
    // Select what the preset changed: the selected object where it changed (its zone kept, or the
    // first it changed), else the object it changed most.
    const int shown = changedSelected > 0 ? selModel : changedMost;
    if (shown >= 0) {
        // (… and the object an undo or a redo of the whole preset selects: the group's lead.)
        if (m_presetReport.models > 1) {
            for (auto it = m_undoStack.rbegin(); it != m_undoStack.rend() && it->group == group; ++it) {
                it->groupLead = it->figure == shown;
            }
        }
        int zone = shown == selModel ? selZone : -1;
        if (zone < 0 || plan[shown].count(zone) == 0) {
            zone = plan[shown].empty() ? -1 : plan[shown].begin()->first;
        }
        scene().setSelectedModel(shown);
        scene().setSelectedZone(zone);
    }
    if (missingMaps != nullptr) {
        *missingMaps = missing;
    }
    if (relocatedMaps != nullptr) {
        *relocatedMaps = relocated;
    }
    qInfo().noquote() << "[materials]" << name << ": a" << (preset.hierarchical ? "hierarchical" : "plain") << "material preset of"
                      << preset.surfaces.size() << "surfaces put on" << m_presetReport.zones << "zones of" << m_presetReport.models << "object(s);"
                      << m_presetReport.unmatched << "not found;" << missing << "maps missing," << relocated << "found by name;"
                      << clock.elapsed() << "ms";
    requestUpdate();
    return true;
}

} // namespace pose
