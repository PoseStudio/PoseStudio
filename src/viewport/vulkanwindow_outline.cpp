// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.

/*
 * VulkanWindow — THE SCENE OUTLINE (scene/sceneoutline.h; the Scene panel, src/outliner/).
 *
 * The outline is how the scene's objects are ORGANIZED: the collections they are filed in, the
 * order they are listed in, the name each is listed under, and its two visibility switches (the
 * viewport's and a render's). This file is the window's side of it:
 *
 *   WHERE IT LIVES   The collections in m_deferred (File → New resets them with the rest); a
 *                    model's name and place ON the Model; a light's and a camera's place in its
 *                    own struct (SceneLight::outline, SceneCamera::outline), so that it travels
 *                    with the object through the lights' and the cameras' own undo entries.
 *   EDITS            Each is one undo entry of the kind Outline, whose value is the WHOLE outline
 *                    before it (OutlineState: an absolute snapshot, as every entry is) — made
 *                    through beginning-and-end helpers here, never by a caller writing a slot.
 *                    A light's or a camera's NAME is its own list's edit (pushLightUndo /
 *                    pushCameraUndo).
 *   VISIBILITY       pushOutlineVisibility works out what is hidden ALL TOLD — an object's own
 *                    switch, a collection above it, a hair's figure — and hands it to those who
 *                    draw: Model::setHidden, the Scene's copy of the lights (lightsAsShown), the
 *                    camera markers. The viewport's passes read the viewport's switch; a Cartoon
 *                    render and a render's splat layers the render's (Scene::setDrawForRender);
 *                    a Cycles capture asks per object (vulkanwindow_render.cpp).
 *   THE PANEL        outlineView() is everything it shows; notifyOutline(), from every rendered
 *                    frame, says when that has changed by ANY means (an import, a delete, a tab's
 *                    edit, undo, a project) — no edit path has to remember the panel.
 *   SELECTION        A row clicked selects what a click in the viewport or a tab would
 *                    (selectOutlineItem). A camera has no selection in the scene: the panel's is
 *                    m_outlineCamera, which any other selection ends.
 *   THE SCRIPTS      `outline …` and `outline.<quantity>` (scriptOutline, scriptOutlineMetric).
 */

#include "vulkanwindow.h"
#include "ikscript.h"
#include "model.h"
#include "scene.h"
#include "sceneoutline.h"
#include "vulkanrenderer.h"
#include "vulkanwindow_script_detail.h"

#include <QFileInfo>
#include <QTimer>

#include <algorithm>
#include <functional>
#include <memory>

namespace pose {

namespace {

/// What a model is to the outline.
OutlineKind kindOfModel(const Model& model) {
    if (model.splats() != nullptr) {
        return OutlineKind::Splat;
    }
    if (model.isNull()) {
        return OutlineKind::Null;
    }
    if (model.isAttached()) {
        return OutlineKind::Hair;
    }
    return model.isFigure() ? OutlineKind::Figure : OutlineKind::Object;
}

/// @p base, or "@p base 2", "@p base 3" …: the first that @p taken does not say is in use.
template <typename Taken>
std::string uniqueName(const std::string& base, const Taken& taken) {
    if (!taken(base)) {
        return base;
    }
    for (int n = 2;; ++n) {
        const std::string name = base + " " + std::to_string(n);
        if (!taken(name)) {
            return name;
        }
    }
}

} // namespace

// ---- the outline as one value ----------------------------------------------------------------------

OutlineState VulkanWindow::captureOutline() const {
    OutlineState state;
    state.collections = m_deferred.collections;
    if (m_renderer) {
        const Scene& live = scene();
        for (std::size_t i = 0; i < live.modelCount(); ++i) {
            const Model* model = live.modelAt(i);
            state.models.push_back({model->serial(), model->displayName(), model->outlineSlot()});
        }
    }
    for (const SceneLight& light : m_deferred.lights) {
        state.lights.push_back(light.outline);
    }
    for (const SceneCamera& camera : m_deferred.cameras) {
        state.cameras.push_back(camera.outline);
    }
    return state;
}

void VulkanWindow::applyOutline(const OutlineState& state) {
    m_deferred.collections = state.collections;
    sanitizeCollections(m_deferred.collections);
    const std::vector<OutlineCollection>& collections = m_deferred.collections;
    if (m_renderer) {
        Scene& live = scene();
        for (std::size_t i = 0; i < live.modelCount(); ++i) {
            Model* model = live.modelOrNull(static_cast<int>(i));
            OutlineSlot slot = model->outlineSlot();
            for (const OutlineState::ModelEntry& entry : state.models) {
                if (entry.serial == model->serial()) {
                    slot = entry.slot;
                    if (!entry.name.empty()) {
                        model->setDisplayName(entry.name);
                    }
                    break;
                }
            }
            if (model->outlinePlaced() || slot != model->outlineSlot()) {
                model->setOutlineSlot(soundSlot(collections, slot));
            }
        }
    }
    for (std::size_t i = 0; i < m_deferred.lights.size(); ++i) {
        OutlineSlot& slot = m_deferred.lights[i].outline;
        slot = soundSlot(collections, i < state.lights.size() ? state.lights[i] : slot);
    }
    for (std::size_t i = 0; i < m_deferred.cameras.size(); ++i) {
        OutlineSlot& slot = m_deferred.cameras[i].outline;
        slot = soundSlot(collections, i < state.cameras.size() ? state.cameras[i] : slot);
    }
    ++m_camerasRevision; // (a camera's place is part of what the camera page shows)
    ++m_outlineRevision;
    pushOutlineVisibility();
    requestUpdate();
}

void VulkanWindow::finishOutlineEdit(const OutlineState& before) {
    // The slots made sound against the collections as they now are (one whose collection has
    // gone is in the root), then what is hidden handed on.
    const std::vector<OutlineCollection>& collections = m_deferred.collections;
    if (m_renderer) {
        Scene& live = scene();
        for (std::size_t i = 0; i < live.modelCount(); ++i) {
            Model* model = live.modelOrNull(static_cast<int>(i));
            if (model->outlinePlaced()) {
                model->setOutlineSlot(soundSlot(collections, model->outlineSlot()));
            }
        }
    }
    for (SceneLight& light : m_deferred.lights) {
        light.outline = soundSlot(collections, light.outline);
    }
    for (SceneCamera& camera : m_deferred.cameras) {
        camera.outline = soundSlot(collections, camera.outline);
    }
    if (captureOutline() == before) {
        return;
    }
    ++m_camerasRevision;
    ++m_outlineRevision;
    pushOutlineVisibility();
    UndoEntry entry;
    entry.kind = UndoEntry::Kind::Outline;
    entry.outline = std::make_shared<const OutlineState>(before);
    m_undoStack.push_back(std::move(entry));
    m_redoStack.clear();
    markProjectDirty(); // the outline is part of the document
    requestUpdate();
    if (!m_renderer) {
        // No frame will come to tell the panel (the renderer is built at the first expose).
        QTimer::singleShot(0, this, [this]() { notifyOutline(); });
    }
}

std::vector<SceneLight> VulkanWindow::shownLights() const {
    return lightsAsShown(m_deferred.lights, m_deferred.collections);
}

int VulkanWindow::nextOutlineOrder(int collection) const {
    // (Objects alone: collections are filed in nothing - they are flat, with an order of their own.)
    int next = 0;
    if (m_renderer) {
        const Scene& live = scene();
        for (std::size_t i = 0; i < live.modelCount(); ++i) {
            const Model* model = live.modelAt(i);
            if (!model->isAttached() && model->outlinePlaced() && model->outlineSlot().collection == collection) {
                next = std::max(next, model->outlineSlot().order + 1);
            }
        }
    }
    for (const SceneLight& light : m_deferred.lights) {
        if (light.outline.collection == collection) {
            next = std::max(next, light.outline.order + 1);
        }
    }
    for (const SceneCamera& camera : m_deferred.cameras) {
        if (camera.outline.collection == collection) {
            next = std::max(next, camera.outline.order + 1);
        }
    }
    return next;
}

// ---- new models, and what is hidden ----------------------------------------------------------------

void VulkanWindow::syncOutlineModels() {
    if (!m_renderer) {
        return;
    }
    Scene& live = scene();
    if (live.modelsRevision() == m_outlineModelsSeen) {
        return;
    }
    m_outlineModelsSeen = live.modelsRevision();
    for (std::size_t i = 0; i < live.modelCount(); ++i) {
        Model* model = live.modelOrNull(static_cast<int>(i));
        if (model->displayName().empty()) {
            // Its file's name, told apart from a model that has it already ("Chair", "Chair 2").
            std::string base = QFileInfo(QString::fromStdString(model->sourcePath())).completeBaseName().toStdString();
            if (base.empty()) {
                base = model->splats() != nullptr ? "Capture" : (model->hasSkeleton() ? "Figure" : "Object");
            }
            model->setDisplayName(uniqueName(base, [&live](const std::string& name) {
                for (std::size_t k = 0; k < live.modelCount(); ++k) {
                    if (live.modelAt(k)->displayName() == name) {
                        return true;
                    }
                }
                return false;
            }));
        }
        if (!model->outlinePlaced()) {
            // A new model is filed last in the root collection, shown (a hair has no place of its
            // own: it is listed under its figure, and only its two switches are read).
            OutlineSlot slot;
            if (!model->isAttached()) {
                slot.order = nextOutlineOrder(kRootCollection);
            }
            model->setOutlineSlot(slot);
        }
    }
    ++m_outlineRevision;
    pushOutlineVisibility();
}

void VulkanWindow::pushOutlineVisibility() {
    if (!m_renderer) {
        return;
    }
    Scene&                                live = scene();
    const std::vector<OutlineCollection>& collections = m_deferred.collections;
    for (std::size_t i = 0; i < live.modelCount(); ++i) {
        Model*             model = live.modelOrNull(static_cast<int>(i));
        const OutlineSlot& own = model->outlineSlot();
        bool               inViewport = false;
        bool               inRender = false;
        if (model->isAttached()) {
            // A hair: its own switch, or its figure hidden (by hers or by a collection above her).
            const Model* figure = model->attachedTo();
            inViewport = own.hiddenViewport || (figure != nullptr && slotHidden(collections, figure->outlineSlot(), false));
            inRender = own.hiddenRender || (figure != nullptr && slotHidden(collections, figure->outlineSlot(), true));
        } else {
            inViewport = slotHidden(collections, own, false);
            inRender = slotHidden(collections, own, true);
        }
        model->setHidden(inViewport, inRender, live.drawForRender());
        // … and whether a click passes over it: its own switch, its collection's, or - a hair - its
        // figure's (by hers or her collection's).
        const Model* figure = model->isAttached() ? model->attachedTo() : nullptr;
        model->setUnselectable(model->isAttached()
                                   ? own.unselectable || (figure != nullptr && slotUnselectable(collections, figure->outlineSlot()))
                                   : slotUnselectable(collections, own));
    }
    std::vector<SceneLight> shown = shownLights();
    if (shown != live.lights()) {
        live.setLights(std::move(shown));
    }
    syncCameraMarkers();
    pushHeadlamp(); // (Automatic reads whether the scene has a light of its own that is SHOWN)
    requestUpdate();
}

void VulkanWindow::restoreOutlinePlace(int modelIndex, const std::string& name, const OutlineSlot& slot, bool outlined) {
    Model* model = m_renderer ? scene().modelOrNull(modelIndex) : nullptr;
    if (model == nullptr) {
        return;
    }
    if (!name.empty()) {
        model->setDisplayName(name);
    }
    if (outlined) {
        model->setOutlineSlot(soundSlot(m_deferred.collections, slot));
    }
    ++m_outlineRevision;
}

// ---- what the panel is shown -----------------------------------------------------------------------

OutlineSelection VulkanWindow::outlineSelection() const {
    OutlineSelection selection;
    if (m_renderer) {
        const Scene& live = scene();
        if (const int light = live.selectedLight(); light >= 0) {
            selection.valid = true;
            selection.kind = OutlineKind::Light;
            selection.id = light;
            return selection;
        }
        if (const int index = live.selectedModelIndex(); index >= 0) {
            const Model* model = live.modelOrNull(index);
            selection.valid = true;
            selection.id = index;
            selection.kind = kindOfModel(*model);
            if (model->isFigure() && model->highlightBone() >= 0) {
                selection.kind = OutlineKind::Bone;
                selection.bone = model->highlightBone();
                for (const int member : model->groupBones()) { // (the joints selected with it)
                    if (member != selection.bone) {
                        selection.group.push_back(member);
                    }
                }
                std::sort(selection.group.begin(), selection.group.end());
            }
            return selection;
        }
    }
    if (m_outlineCamera >= 0 && static_cast<std::size_t>(m_outlineCamera) < m_deferred.cameras.size()) {
        selection.valid = true;
        selection.kind = OutlineKind::Camera;
        selection.id = m_outlineCamera;
    }
    return selection;
}

OutlineView VulkanWindow::outlineView() {
    syncOutlineModels();
    OutlineView                           view;
    const std::vector<OutlineCollection>& collections = m_deferred.collections;
    for (const OutlineCollection& c : collections) {
        OutlineItem item;
        item.kind = OutlineKind::Collection;
        item.id = c.id;
        item.name = c.name;
        item.collection = -1; // (collections are flat: filed in nothing)
        item.order = c.id == kRootCollection ? -1 : c.order; // (the first collection is first)
        item.hiddenViewport = c.hiddenViewport;
        item.hiddenRender = c.hiddenRender;
        item.unselectable = c.unselectable;
        view.items.push_back(std::move(item));
    }
    if (m_renderer) {
        const Scene& live = scene();
        for (std::size_t i = 0; i < live.modelCount(); ++i) {
            const Model* model = live.modelAt(i);
            OutlineItem  item;
            item.kind = kindOfModel(*model);
            item.id = static_cast<int>(i);
            item.serial = model->serial();
            item.name = model->displayName();
            item.hiddenViewport = model->outlineSlot().hiddenViewport;
            item.hiddenRender = model->outlineSlot().hiddenRender;
            item.unselectable = model->outlineSlot().unselectable;
            if (model->isAttached()) {
                const Model* figure = model->attachedTo();
                item.parentModel = live.attachedToIndex(static_cast<int>(i));
                item.collection = figure != nullptr ? figure->outlineSlot().collection : kRootCollection;
                item.order = static_cast<int>(i);
                item.dimmedViewport = figure != nullptr && slotHidden(collections, figure->outlineSlot(), false);
                item.dimmedRender = figure != nullptr && slotHidden(collections, figure->outlineSlot(), true);
                item.dimmedSelect = figure != nullptr && slotUnselectable(collections, figure->outlineSlot());
            } else {
                item.collection = model->outlineSlot().collection;
                item.order = model->outlineSlot().order;
                item.dimmedViewport = collectionHidden(collections, item.collection, false);
                item.dimmedRender = collectionHidden(collections, item.collection, true);
                item.dimmedSelect = collectionUnselectable(collections, item.collection);
                item.detail = model->isFigure() ? static_cast<int>(model->boneCount()) : 0;
            }
            view.items.push_back(std::move(item));
        }
    }
    for (std::size_t i = 0; i < m_deferred.lights.size(); ++i) {
        const SceneLight& light = m_deferred.lights[i];
        OutlineItem       item;
        item.kind = OutlineKind::Light;
        item.id = static_cast<int>(i);
        item.name = light.name;
        item.collection = light.outline.collection;
        item.order = light.outline.order;
        item.hiddenViewport = light.outline.hiddenViewport;
        item.hiddenRender = light.outline.hiddenRender;
        item.unselectable = light.outline.unselectable;
        item.dimmedViewport = collectionHidden(collections, item.collection, false);
        item.dimmedRender = collectionHidden(collections, item.collection, true);
        item.dimmedSelect = collectionUnselectable(collections, item.collection);
        item.detail = static_cast<int>(light.kind);
        view.items.push_back(std::move(item));
    }
    const int looked = viewCamera();
    for (std::size_t i = 0; i < m_deferred.cameras.size(); ++i) {
        const SceneCamera& camera = m_deferred.cameras[i];
        OutlineItem        item;
        item.kind = OutlineKind::Camera;
        item.id = static_cast<int>(i);
        item.name = camera.name;
        item.collection = camera.outline.collection;
        item.order = camera.outline.order;
        item.hiddenViewport = camera.outline.hiddenViewport;
        item.hiddenRender = camera.outline.hiddenRender;
        item.unselectable = camera.outline.unselectable;
        item.dimmedViewport = collectionHidden(collections, item.collection, false);
        item.dimmedRender = collectionHidden(collections, item.collection, true);
        item.dimmedSelect = collectionUnselectable(collections, item.collection);
        item.active = static_cast<int>(i) == looked;
        view.items.push_back(std::move(item));
    }
    view.selection = outlineSelection();
    return view;
}

std::vector<OutlineBone> VulkanWindow::outlineBones(int index) const {
    std::vector<OutlineBone> bones;
    const Model*             model = m_renderer ? scene().modelOrNull(index) : nullptr;
    if (model == nullptr || !model->isFigure()) {
        return bones;
    }
    bones.reserve(model->boneCount());
    for (std::size_t b = 0; b < model->boneCount(); ++b) {
        bones.push_back({model->armature().boneName(b), model->boneParent(b), true});
    }
    // THE FIGURE'S OWN NODE IS NOT LISTED: a figure's skeleton begins with a node that stands for
    // the figure herself - at the origin, with her hips as its child, and beside them the root of
    // whatever is fitted into her skeleton (lashes, brows). Her row in the panel IS that node, so
    // listed again under it the tree read as two roots, one inside the other. What hangs from it
    // is listed directly under her row. (The bones above the rig's root: none on a skeleton whose
    // first bone is its hips.)
    for (int b = model->armature().figureRoot(); b >= 0 && static_cast<std::size_t>(b) < bones.size();) {
        b = bones[static_cast<std::size_t>(b)].parent;
        if (b >= 0 && static_cast<std::size_t>(b) < bones.size()) {
            bones[static_cast<std::size_t>(b)].listed = false;
        }
    }
    return bones;
}

std::string VulkanWindow::outlineKey() {
    // Everything outlineView() is made of changes one of these: an outline edit its own count; a
    // model the Scene's; a light's name the lights'; a camera's name, or the camera looked through,
    // the cameras'. And the selection.
    const OutlineSelection selection = outlineSelection();
    std::string            key = std::to_string(m_outlineRevision) + '/' + std::to_string(m_camerasRevision) + '/';
    if (m_renderer) {
        key += std::to_string(scene().modelsRevision()) + '/' + std::to_string(scene().lightsRevision());
    }
    key += '/' + std::to_string(selection.valid ? static_cast<int>(selection.kind) : -1) + '/' +
           std::to_string(selection.id) + '/' + std::to_string(selection.bone) + '/' + std::to_string(viewCamera());
    for (const int member : selection.group) {
        key += '+' + std::to_string(member);
    }
    return key;
}

void VulkanWindow::notifyOutline() {
    syncOutlineModels();
    if (m_renderer && (scene().selectedLight() >= 0 || scene().selectedModelIndex() >= 0)) {
        setOutlineCamera(-1); // (a model or a light selected by any means: the camera is not)
    }
    if (m_outlineCamera >= static_cast<int>(m_deferred.cameras.size())) {
        m_outlineCamera = -1;
    }
    std::string key = outlineKey();
    if (key != m_announcedOutline) {
        m_announcedOutline = std::move(key);
        emit sceneOutlineChanged();
    }
}

// ---- selection -------------------------------------------------------------------------------------

void VulkanWindow::selectOutlineItem(OutlineKind kind, int id, int bone) {
    if (dragInFlight() || kind == OutlineKind::Collection) {
        return; // (a posing drag owns the selection until its release; a collection selects nothing)
    }
    if (kind == OutlineKind::Camera) {
        if (id < 0 || static_cast<std::size_t>(id) >= m_deferred.cameras.size()) {
            return;
        }
        closeSettlingEdits();
        showCamera(id); // (selected: the Properties tab shows it, and its marker is the bright one)
        return;
    }
    if (!m_renderer) {
        return;
    }
    Scene& live = scene();
    if (kind == OutlineKind::Light) {
        setOutlineCamera(-1);
        selectLight(id);
        return;
    }
    Model* model = live.modelOrNull(id);
    if (model == nullptr) {
        return;
    }
    closeSettlingEdits();
    setOutlineCamera(-1);
    if (live.selectedLight() >= 0) {
        live.setSelectedLight(-1);
    }
    if (model->isFigure()) {
        live.setActiveFigure(id); // (the figure being posed is the selection)
        if (kind == OutlineKind::Bone && bone >= 0 && static_cast<std::size_t>(bone) < model->boneCount()) {
            // The bone ITSELF, whatever it is: a row of the face rig or a carpal selects that bone
            // (a click in the viewport selects the head or the hand it belongs to), so that every
            // bone the tree lists can be reached and turned by its own dials.
            model->selectBoneExact(bone);
        } else {
            model->setSelectedBone(-1); // the figure itself: no joint of hers
        }
    } else {
        live.setSelectedModel(id);
    }
    requestUpdate();
}

void VulkanWindow::selectOutlineBones(int model, int primary, const std::vector<int>& others) {
    selectOutlineItem(OutlineKind::Bone, model, primary);
    Model* figure = m_renderer && !dragInFlight() ? scene().modelOrNull(model) : nullptr;
    if (figure == nullptr || !figure->isFigure() || others.empty()) {
        return;
    }
    const int selected = figure->selectedBone();
    if (selected < 0 || figure->boneClass(selected) == BoneClass::Digit) {
        return; // (a finger's or a toe's joint is posed alone: no group about it)
    }
    // Each other row's own bone, once, never the primary, never a digit's (a drag takes only the
    // body's joints of a group along: the others are lit and turned by the dials with it).
    std::vector<int> group;
    for (const int other : others) {
        if (other < 0 || static_cast<std::size_t>(other) >= figure->boneCount()) {
            continue;
        }
        const int member = other;
        if (member < 0 || member == selected || figure->boneClass(member) == BoneClass::Digit ||
            std::find(group.begin(), group.end(), member) != group.end()) {
            continue;
        }
        group.push_back(member);
    }
    if (!group.empty()) {
        figure->restoreSelection(selected, group);
        requestUpdate();
    }
}

void VulkanWindow::clearOutlineSelection() {
    clearSelection(); // (a model's or a light's: as Esc clears it)
    setOutlineCamera(-1);
}

// ---- the edits -------------------------------------------------------------------------------------

int VulkanWindow::addOutlineCollection() {
    if (dragInFlight()) {
        return -1;
    }
    closeSettlingEdits();
    const OutlineState before = captureOutline();
    OutlineCollection  added;
    added.id = nextCollectionId(m_deferred.collections);
    added.name = nextCollectionName(m_deferred.collections);
    added.order = nextCollectionOrder(m_deferred.collections); // (beside the others, after the last)
    m_deferred.collections.push_back(added);
    finishOutlineEdit(before);
    return added.id;
}

void VulkanWindow::renameOutlineItem(OutlineKind kind, int id, const QString& name) {
    const std::string text = name.trimmed().toStdString();
    if (text.empty() || dragInFlight()) {
        return;
    }
    closeSettlingEdits();
    if (kind == OutlineKind::Light) {
        // A light's name is its own list's (the Lights tab shows it): that list's undo entry.
        if (id < 0 || static_cast<std::size_t>(id) >= m_deferred.lights.size() ||
            m_deferred.lights[static_cast<std::size_t>(id)].name == text) {
            return;
        }
        const std::vector<SceneLight> before = m_deferred.lights;
        std::vector<SceneLight>       list = before;
        list[static_cast<std::size_t>(id)].name = text;
        applyLights(std::move(list));
        pushLightUndo(before);
        return;
    }
    if (kind == OutlineKind::Camera) {
        if (id < 0 || static_cast<std::size_t>(id) >= m_deferred.cameras.size() ||
            m_deferred.cameras[static_cast<std::size_t>(id)].name == text) {
            return;
        }
        const std::vector<SceneCamera> before = m_deferred.cameras;
        std::vector<SceneCamera>       list = before;
        list[static_cast<std::size_t>(id)].name = text;
        applyCameras(std::move(list));
        announceView(); // (the View list names its cameras)
        pushCameraUndo(before);
        return;
    }
    const OutlineState before = captureOutline();
    if (kind == OutlineKind::Collection) {
        if (OutlineCollection* c = findCollection(m_deferred.collections, id)) {
            c->name = text;
        }
    } else if (Model* model = m_renderer ? scene().modelOrNull(id) : nullptr) {
        model->setDisplayName(text);
    }
    finishOutlineEdit(before);
}

void VulkanWindow::removeOutlineCollection(int id) {
    if (dragInFlight() || id == kRootCollection || findCollection(m_deferred.collections, id) == nullptr) {
        return;
    }
    closeSettlingEdits();
    const OutlineState before = captureOutline();
    // What was in it goes to the first collection, after what is there, in the order it had.
    const int parent = kRootCollection;
    const int base = nextOutlineOrder(parent);
    const auto moveUp = [id, parent, base](OutlineSlot slot) {
        if (slot.collection == id) {
            slot.collection = parent;
            slot.order += base;
        }
        return slot;
    };
    if (m_renderer) {
        for (std::size_t i = 0; i < scene().modelCount(); ++i) {
            Model* model = scene().modelOrNull(static_cast<int>(i));
            if (model->outlinePlaced()) {
                model->setOutlineSlot(moveUp(model->outlineSlot()));
            }
        }
    }
    for (SceneLight& light : m_deferred.lights) {
        light.outline = moveUp(light.outline);
    }
    for (SceneCamera& camera : m_deferred.cameras) {
        camera.outline = moveUp(camera.outline);
    }
    removeCollection(m_deferred.collections, id);
    finishOutlineEdit(before);
}

void VulkanWindow::setOutlineHidden(OutlineKind kind, int id, bool forRender, bool hidden) {
    setOutlineHiddenOf({OutlineRef{kind, id}}, forRender, hidden);
}

void VulkanWindow::setOutlineHiddenOf(const std::vector<OutlineRef>& rows, bool forRender, bool hidden) {
    setOutlineSwitchOf(rows, forRender ? OutlineSwitch::Render : OutlineSwitch::Viewport, hidden);
}

void VulkanWindow::setOutlineSwitchOf(const std::vector<OutlineRef>& rows, OutlineSwitch which, bool off) {
    // @p off: hidden in the viewport, left out of renders, or NOT selectable - each switch is
    // stored as what it takes away, so that a new object has all three on.
    if (dragInFlight() || rows.empty()) {
        return;
    }
    closeSettlingEdits();
    const OutlineState before = captureOutline();
    const bool         forRender = which == OutlineSwitch::Render;
    const auto set = [which, off](OutlineSlot slot) {
        (which == OutlineSwitch::Render ? slot.hiddenRender
                                        : which == OutlineSwitch::Select ? slot.unselectable : slot.hiddenViewport) = off;
        return slot;
    };
    for (const OutlineRef& row : rows) {
        const OutlineKind kind = row.kind;
        const int         id = row.id;
        if (kind == OutlineKind::Bone || (forRender && kind == OutlineKind::Camera)) {
            continue; // (a joint has no switch; a camera is never in a picture)
        }
        if (kind == OutlineKind::Collection) {
            if (OutlineCollection* c = findCollection(m_deferred.collections, id)) {
                (forRender ? c->hiddenRender : which == OutlineSwitch::Select ? c->unselectable : c->hiddenViewport) = off;
            }
        } else if (kind == OutlineKind::Light) {
            if (id >= 0 && static_cast<std::size_t>(id) < m_deferred.lights.size()) {
                OutlineSlot& slot = m_deferred.lights[static_cast<std::size_t>(id)].outline;
                slot = set(slot);
            }
        } else if (kind == OutlineKind::Camera) {
            if (id >= 0 && static_cast<std::size_t>(id) < m_deferred.cameras.size()) {
                OutlineSlot& slot = m_deferred.cameras[static_cast<std::size_t>(id)].outline;
                slot = set(slot);
            }
        } else if (Model* model = m_renderer ? scene().modelOrNull(id) : nullptr) {
            model->setOutlineSlot(set(model->outlineSlot()));
        }
    }
    finishOutlineEdit(before);
}

void VulkanWindow::arrangeOutline(const std::vector<OutlinePlacement>& placements) {
    if (dragInFlight()) {
        return;
    }
    closeSettlingEdits();
    const OutlineState before = captureOutline();
    // A collection's placement is its order among the collections (they are flat; the first one
    // stays first whatever is asked).
    for (const OutlinePlacement& p : placements) {
        if (p.kind != OutlineKind::Collection || p.id == kRootCollection) {
            continue;
        }
        if (OutlineCollection* c = findCollection(m_deferred.collections, p.id)) {
            c->order = std::max(p.order, 1);
        }
    }
    const auto placed = [this](OutlineSlot slot, const OutlinePlacement& p) {
        if (findCollection(m_deferred.collections, p.collection) != nullptr) {
            slot.collection = p.collection;
            slot.order = p.order;
        }
        return slot;
    };
    for (const OutlinePlacement& p : placements) {
        if (p.kind == OutlineKind::Light) {
            if (p.id >= 0 && static_cast<std::size_t>(p.id) < m_deferred.lights.size()) {
                OutlineSlot& slot = m_deferred.lights[static_cast<std::size_t>(p.id)].outline;
                slot = placed(slot, p);
            }
        } else if (p.kind == OutlineKind::Camera) {
            if (p.id >= 0 && static_cast<std::size_t>(p.id) < m_deferred.cameras.size()) {
                OutlineSlot& slot = m_deferred.cameras[static_cast<std::size_t>(p.id)].outline;
                slot = placed(slot, p);
            }
        } else if (p.kind != OutlineKind::Collection && p.kind != OutlineKind::Bone) {
            Model* model = m_renderer ? scene().modelOrNull(p.id) : nullptr;
            if (model != nullptr && !model->isAttached()) { // (a hair stays with its figure)
                model->setOutlineSlot(placed(model->outlineSlot(), p));
            }
        }
    }
    finishOutlineEdit(before);
}

void VulkanWindow::deleteOutlineItem(OutlineKind kind, int id) {
    switch (kind) {
    case OutlineKind::Collection: removeOutlineCollection(id); break;
    case OutlineKind::Light: removeLight(id); break;
    case OutlineKind::Camera:
        removeCamera(id); // (the selection with it: an undo brings it back selected)
        break;
    case OutlineKind::Bone: break; // (a joint is no object)
    default: deleteModel(id); break;
    }
    requestUpdate();
}

void VulkanWindow::deleteOutlineItems(const std::vector<OutlineRef>& rows) {
    // A delete moves the indices after it down by one (and a figure's takes her fitted hair, which
    // always comes after her): the LAST of each list goes first, so every index named is still the
    // row meant when its turn comes. A hair named beside its figure goes with her at the latest.
    std::vector<int> models;
    std::vector<int> lights;
    std::vector<int> cameras;
    std::vector<int> collections;
    for (const OutlineRef& row : rows) {
        switch (row.kind) {
        case OutlineKind::Collection: collections.push_back(row.id); break;
        case OutlineKind::Light: lights.push_back(row.id); break;
        case OutlineKind::Camera: cameras.push_back(row.id); break;
        case OutlineKind::Bone: break;
        default: models.push_back(row.id); break;
        }
    }
    const auto lastFirst = [](std::vector<int>& ids) {
        std::sort(ids.begin(), ids.end(), std::greater<int>());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    };
    lastFirst(models);
    lastFirst(lights);
    lastFirst(cameras);
    lastFirst(collections);
    // Several rows deleted together are ONE step: every entry the deletes push shares a group.
    const std::size_t entriesBefore = m_undoStack.size();
    for (const int id : models) {
        // (Every index still to come is below this one, and what a figure's delete takes with her
        // lies above her: the index is good, unless her hair, named too, went with her already.)
        if (m_renderer && id >= 0 && static_cast<std::size_t>(id) < scene().modelCount()) {
            deleteOutlineItem(OutlineKind::Object, id);
        }
    }
    for (const int id : lights) {
        deleteOutlineItem(OutlineKind::Light, id);
    }
    for (const int id : cameras) {
        deleteOutlineItem(OutlineKind::Camera, id);
    }
    for (const int id : collections) {
        deleteOutlineItem(OutlineKind::Collection, id); // (never the first: removeOutlineCollection refuses it)
    }
    if (m_undoStack.size() > entriesBefore + 1) {
        const int group = m_nextUndoGroup++;
        for (std::size_t n = entriesBefore; n < m_undoStack.size(); ++n) {
            if (m_undoStack[n].group == 0) {
                m_undoStack[n].group = group;
            }
        }
    }
}

// ---- the scripts -----------------------------------------------------------------------------------

namespace {

/// A row's kind by the word a script names it with; false for a word that is none.
bool outlineKindOf(const QString& word, OutlineKind& kind) {
    const QString w = word.toLower();
    if (w == QLatin1String("collection")) {
        kind = OutlineKind::Collection;
    } else if (w == QLatin1String("model")) {
        kind = OutlineKind::Object;
    } else if (w == QLatin1String("light")) {
        kind = OutlineKind::Light;
    } else if (w == QLatin1String("camera")) {
        kind = OutlineKind::Camera;
    } else {
        return false;
    }
    return true;
}

} // namespace

void VulkanWindow::scriptOutline(const QStringList& w, const QString& line) {
    // outline collection add | collection remove <id>
    //       | rename <kind> <id> <name…> | hide <kind> <id> <viewport|render> <0|1>
    //       | selectable <kind> <id> <0|1>
    //       | move <kind> <id> <collection id> [<order>] | select <kind> <id> [<bone name>]
    //       | delete <kind> <id>
    // <kind>: collection | model | light | camera; <id>: a collection's id, else the index.
    Q_UNUSED(line);
    const auto note = [](const QString& text) { scriptdetail::say("[ikscript]   outline: %s\n", qPrintable(text)); };
    const QString verb = w[1].toLower();
    OutlineKind   kind = OutlineKind::Object;
    if (verb == QLatin1String("collection") && w.value(2).toLower() == QLatin1String("add")) {
        const int id = addOutlineCollection();
        note(QStringLiteral("collection %1 added").arg(id));
    } else if (verb == QLatin1String("collection") && w.value(2).toLower() == QLatin1String("remove") && w.size() > 3) {
        removeOutlineCollection(w[3].toInt());
    } else if (verb == QLatin1String("rename") && w.size() > 4 && outlineKindOf(w[2], kind)) {
        renameOutlineItem(kind, w[3].toInt(), QStringList(w.mid(4)).join(QLatin1Char(' ')));
    } else if (verb == QLatin1String("hide") && w.size() > 5 && outlineKindOf(w[2], kind)) {
        setOutlineHidden(kind, w[3].toInt(), w[4].toLower() == QLatin1String("render"), w[5].toInt() != 0);
    } else if (verb == QLatin1String("selectable") && w.size() > 4 && outlineKindOf(w[2], kind)) {
        setOutlineSwitchOf({OutlineRef{kind, w[3].toInt()}}, OutlineSwitch::Select, w[4].toInt() == 0);
    } else if (verb == QLatin1String("move") && w.size() > 4 && outlineKindOf(w[2], kind)) {
        OutlinePlacement p;
        p.kind = kind;
        p.id = w[3].toInt();
        p.collection = w[4].toInt();
        // (A collection's `move` is `outline move collection <id> <order>`: its place among the others.)
        p.order = kind == OutlineKind::Collection ? p.collection
                                                  : (w.size() > 5 ? w[5].toInt() : nextOutlineOrder(p.collection));
        arrangeOutline({p});
    } else if (verb == QLatin1String("select") && w.size() > 3 && outlineKindOf(w[2], kind)) {
        const int id = w[3].toInt();
        int       bone = -1;
        if (kind == OutlineKind::Object && w.size() > 4 && m_renderer && scene().modelOrNull(id) != nullptr) {
            const Model*      model = scene().modelOrNull(id);
            const std::string name = scriptdetail::figureBoneName(&model->armature(), w[4].toStdString());
            for (std::size_t b = 0; b < model->boneCount(); ++b) {
                if (model->armature().boneName(b) == name) {
                    bone = static_cast<int>(b);
                }
            }
            if (bone < 0) {
                note(QStringLiteral("no bone '%1'").arg(w[4]));
            }
            kind = OutlineKind::Bone;
        }
        selectOutlineItem(kind, id, bone);
    } else if (verb == QLatin1String("delete") && w.size() > 3 && outlineKindOf(w[2], kind)) {
        deleteOutlineItem(kind, w[3].toInt());
    } else {
        note(QStringLiteral("unknown command"));
        if (m_script) {
            ++m_script->failures;
        }
    }
    notifyOutline();
    requestUpdate();
}

bool VulkanWindow::scriptOutlineMetric(const QString& name, double& value) {
    // outline.collections | outline.rows | outline.selected (0 none, else the kind + 1: 1 collection,
    // 2 figure, 3 object, 4 splat, 5 hair, 6 light, 7 camera, 8 bone, 9 null) | outline.selectedid |
    // outline.selectedbone | outline.bones.<model> |
    // outline.<collection|model|light|camera>.<id>.<collection|order|hiddenviewport|hiddenrender|
    //         shown|rendered|unselectable|selectable|kind> | outline.named.<kind>.<id>.<name, _ for a space>
    const OutlineView view = outlineView();
    const QStringList parts = name.toLower().split(QLatin1Char('.'));
    if (parts.size() < 2 || parts[0] != QLatin1String("outline")) {
        return false;
    }
    if (parts.size() == 2) {
        if (parts[1] == QLatin1String("collections")) {
            value = static_cast<double>(m_deferred.collections.size());
        } else if (parts[1] == QLatin1String("rows")) {
            value = static_cast<double>(view.items.size());
        } else if (parts[1] == QLatin1String("selected")) {
            value = view.selection.valid ? static_cast<int>(view.selection.kind) + 1 : 0;
        } else if (parts[1] == QLatin1String("selectedid")) {
            value = view.selection.valid ? view.selection.id : -1;
        } else if (parts[1] == QLatin1String("selectedbone")) {
            value = view.selection.valid ? view.selection.bone : -1;
        } else {
            return false;
        }
        return true;
    }
    if (parts[1] == QLatin1String("boneis") && parts.size() == 3) {
        // outline.boneis.<name>: the selected row is that very bone (a face-rig row is its own
        // bone, not the head it is posed by).
        value = 0.0;
        if (view.selection.valid && view.selection.kind == OutlineKind::Bone) {
            const std::vector<OutlineBone> bones = outlineBones(view.selection.id);
            if (view.selection.bone >= 0 && static_cast<std::size_t>(view.selection.bone) < bones.size()) {
                const QString bone = QString::fromStdString(bones[static_cast<std::size_t>(view.selection.bone)].name);
                value = bone.compare(name.section(QLatin1Char('.'), 2), Qt::CaseInsensitive) == 0 ? 1.0 : 0.0;
            }
        }
        return true;
    }
    if (parts[1] == QLatin1String("bones") && parts.size() == 3) { // (the bones LISTED: the rows under her)
        value = 0.0;
        for (const OutlineBone& bone : outlineBones(parts[2].toInt())) {
            value += bone.listed ? 1.0 : 0.0;
        }
        return true;
    }
    const bool  named = parts[1] == QLatin1String("named");
    OutlineKind kind = OutlineKind::Object;
    if (!outlineKindOf(parts.value(named ? 2 : 1), kind) || parts.size() < (named ? 5 : 4)) {
        return false;
    }
    bool      ok = false;
    const int id = parts[named ? 3 : 2].toInt(&ok);
    for (const OutlineItem& item : view.items) {
        const bool sameKind = kind == OutlineKind::Object ? outlineKindIsModel(item.kind) : item.kind == kind;
        if (!ok || !sameKind || item.id != id) {
            continue;
        }
        if (named) {
            // (The name as the script writes it: the metric's own case, a space as an underscore.)
            const QString wanted = name.section(QLatin1Char('.'), 4).replace(QLatin1Char('_'), QLatin1Char(' '));
            value = QString::fromStdString(item.name).compare(wanted, Qt::CaseInsensitive) == 0 ? 1.0 : 0.0;
            return true;
        }
        const QString& field = parts[3];
        if (field == QLatin1String("collection")) {
            value = item.collection;
        } else if (field == QLatin1String("order")) {
            value = item.order;
        } else if (field == QLatin1String("hiddenviewport")) {
            value = item.hiddenViewport ? 1.0 : 0.0;
        } else if (field == QLatin1String("hiddenrender")) {
            value = item.hiddenRender ? 1.0 : 0.0;
        } else if (field == QLatin1String("shown")) {
            value = item.hiddenViewport || item.dimmedViewport ? 0.0 : 1.0;
        } else if (field == QLatin1String("rendered")) {
            value = item.hiddenRender || item.dimmedRender ? 0.0 : 1.0;
        } else if (field == QLatin1String("unselectable")) {
            value = item.unselectable ? 1.0 : 0.0;
        } else if (field == QLatin1String("selectable")) { // (all told: its own switch and its collection's)
            value = item.unselectable || item.dimmedSelect ? 0.0 : 1.0;
        } else if (field == QLatin1String("kind")) {
            value = static_cast<int>(item.kind) + 1;
        } else {
            return false;
        }
        return true;
    }
    return false;
}

} // namespace pose
