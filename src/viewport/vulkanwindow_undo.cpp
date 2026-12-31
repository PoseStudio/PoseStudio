// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanwindow_undo.cpp
 * @brief VulkanWindow's UNDO STACK: Edit → Undo / Redo over every kind of edit the scene has.
 *
 * One of the translation units of VulkanWindow — see vulkanwindow.h for the map. The stack is
 * ONE chronological list (m_undoStack, with m_redoStack its mirror) of six kinds of entry
 * (UndoEntry::Kind): a figure's POSE, the Environment tab's LIGHTING dials, an object's
 * MATERIALS, the LIGHT objects, the cartoon renderer's settings (TOON), and what a figure WEARS
 * (ATTACHMENTS: a hair fitted, taken off or deleted — each piece's file and its material edits),
 * and since then the scene cameras, the post processing, the Scene panel's OUTLINE and a DELETED
 * MODEL (MODELS: the model itself, kept alive by its entry — vulkanwindow_models.cpp)
 * — so Ctrl+Z steps back through all of them in the order the user made them.
 *
 * Every entry is an ABSOLUTE snapshot of what it replaces (a whole pose, the whole light list,
 * all of an object's zone materials, the whole dial set), never a delta: applying one cannot
 * depend on another. Each kind is PUSHED where its edit is made — commitPoseUndo
 * (vulkanwindow_pose.cpp), registerLightingUndo (vulkanwindow_environment.cpp),
 * commitMaterialUndo (vulkanwindow_materials.cpp), pushLightUndo (vulkanwindow_lights.cpp),
 * registerToonUndo (vulkanwindow_toon.cpp), pushAttachmentsUndo (vulkanwindow_hair.cpp) — and
 * APPLIED here, by the one body undo and redo
 * share (swapUndoEntry). Entries of ONE action over several objects (a material preset put on a
 * figure and the hair she wears) share a group number and are undone and redone together
 * (swapUndoGroup). To add a kind: the enum value and its snapshot member in UndoEntry
 * (vulkanwindow.h), a push in the feature's file, and a branch below.
 */

#include "vulkanwindow.h"

#include "parkedmodels.h"
#include "rendering/vulkancommon.h" // VulkanError
#include "rendering/vulkanrenderer.h"
#include "scene/model.h"
#include "scene/scene.h"

#include <memory>
#include <utility>
#include <vector>

namespace pose {

void VulkanWindow::swapUndoEntry(std::vector<UndoEntry>& from, std::vector<UndoEntry>& to) {
    if (dragInFlight()) {
        return; // mid-gesture (Ctrl+Z with the button held): the drag owns the pose right now
    }
    if (m_lightDrag.active) {
        // A light marker's drag holds an INDEX into the list of lights, which an undone add or
        // removal would leave pointing at another light: with the button held the drag owns the
        // list, as a posing drag owns the pose; a stale one (its release never reached this
        // window) ends here.
        if (m_pointer.activeDragButtons.testFlag(Qt::LeftButton)) {
            return;
        }
        endLightGesture();
    }
    closeOpenPoseEdits(); // a pending release settle / open dial edit must commit its own entry first
    if (!m_renderer || from.empty()) {
        return;
    }
    UndoEntry entry = std::move(from.back());
    from.pop_back();
    UndoEntry counter; // the state this entry replaces — what the opposite direction restores
    counter.kind = entry.kind;
    counter.group = entry.group; // (one action over several objects stays one step both ways)
    counter.groupLead = entry.groupLead;
    if (entry.kind == UndoEntry::Kind::Pose) {
        scene().setActiveFigure(entry.figure); // the snapshot belongs to that figure
        counter.figure = entry.figure;
        counter.pose = scene().capturePose();
        if (entry.hasTransform) {
            // (A figure's Scale: her transform back with the pose it shifted.)
            if (Model* figure = scene().modelOrNull(entry.figure)) {
                counter.hasTransform = true;
                counter.transform = figure->transform();
                figure->setTransform(entry.transform);
            }
        }
        scene().applyPose(entry.pose);
        scene().finalizePose(); // re-runs correctives, like any pose change
    } else if (entry.kind == UndoEntry::Kind::Material) {
        // The zones' materials of that object back to the snapshot — the object selected, so the
        // Materials tab shows what changed (the frame's notify tells it).
        counter.figure = entry.figure;
        counter.materials = scene().captureMaterials(entry.figure);
        try {
            applyMaterialTextures(entry.figure, entry.materials); // the slots first: the values keep the mesh's maps
            scene().applyMaterials(entry.figure, entry.materials);
            syncChosenMapFills(entry.figure); // (the values just applied: a chosen map's gutter fill follows the zone's Tiling)
            syncOverlayBakes(entry.figure);   // (… and an overlay's metal is baked for the zone's Metallic)
        } catch (const VulkanError& e) {
            // These re-create textures (and, for a smoothing change, vertex buffers) from a
            // shortcut's slot, where an escaping exception ends the application: the one
            // device-loss path instead. It releases the renderer and clears both stacks — the
            // vectors `from` and `to` name — so nothing more is touched here.
            failDevice("Undo", e);
            return;
        }
        scene().setSelectedModel(entry.figure);
    } else if (entry.kind == UndoEntry::Kind::Attachments) {
        // What the figure wore — the pieces attached to her and their material edits — by taking
        // off what differs and fitting again what is missing (setAttachments, vulkanwindow_hair.cpp).
        // She is not touched. A piece whose file is gone is left out, and the step is taken all
        // the same: the counter holds what she wore, so the other direction puts it back.
        const Model* model = scene().modelOrNull(entry.figure);
        if (model == nullptr || !model->isFigure() || !entry.attachments) {
            return; // (no such figure: the entry is dropped)
        }
        counter.figure = entry.figure;
        counter.attachments = std::make_shared<const std::vector<ProjectAttachment>>(captureAttachments(*model));
        if (!setAttachments(entry.figure, *entry.attachments, /*showProgress=*/true) && !m_renderer) {
            return; // (the device failed on the way: failDevice has cleared both stacks)
        }
    } else if (entry.kind == UndoEntry::Kind::Models) {
        // A delete: its models back in the scene where they stood, or — the step taken the
        // other way — out of it again, kept alive by the entry (vulkanwindow_models.cpp). The
        // one set serves both directions.
        if (!entry.models) {
            return;
        }
        counter.models = entry.models;
        if (entry.models->parked()) {
            putBackModels(*entry.models);
        } else {
            takeOutModels(*entry.models);
        }
    } else if (entry.kind == UndoEntry::Kind::Outline) {
        // The Scene panel's outline back to the snapshot: the collections, every object's name,
        // place and switches (the frame's notify tells the panel).
        counter.outline = std::make_shared<const OutlineState>(captureOutline());
        if (entry.outline) {
            applyOutline(*entry.outline);
        }
    } else if (entry.kind == UndoEntry::Kind::Lights) {
        // The light objects back to the snapshot (the frame's notify tells the Lights tab).
        counter.lights = m_deferred.lights;
        applyLights(entry.lights);
    } else if (entry.kind == UndoEntry::Kind::Cameras) {
        // The scene cameras back to the snapshot, and with them the camera that was selected
        // where no model or light is selected now (a figure selected since stays so). A
        // viewport that is looking through a camera looks through the one it looked through
        // then (Perspective, if it looked through none: the camera it is in may be the one this
        // step takes away); in any other view it stays where it is.
        counter.cameras = m_deferred.cameras;
        counter.cameraShown = shownCamera();
        counter.cameraLooked = viewCamera();
        const bool cameraSelectable = !m_renderer || (scene().selectedLight() < 0 && scene().selectedModelIndex() < 0);
        if (m_view.view == ViewPreset::Camera) {
            const bool there = entry.cameraLooked >= 0 && static_cast<std::size_t>(entry.cameraLooked) < entry.cameras.size();
            if (m_view.camera != entry.cameraLooked) {
                m_cameraPivotOf = -1;
            }
            m_view.camera = there ? entry.cameraLooked : -1; // (-1: applyCameras returns the viewport to Perspective)
        }
        applyCameras(entry.cameras);
        if (cameraSelectable) {
            setOutlineCamera(entry.cameraShown);
        }
        announceView();
    } else if (entry.kind == UndoEntry::Kind::Post) {
        counter.post = m_deferred.post; // the current post processing
        setPostSettings(entry.post);
        emit postRestored(m_deferred.post); // its tab syncs its widgets
    } else if (entry.kind == UndoEntry::Kind::Toon) {
        counter.toon = m_deferred.toon; // the current cartoon settings
        setToonSettings(entry.toon);
        emit toonRestored(m_deferred.toon); // the Cartoon tab syncs its widgets
    } else {
        counter.lighting = m_deferred.lighting; // the current dials
        counter.backdropImage = m_deferred.backdropImagePath; // … and the backdrop's picture
        setBackdropImage(entry.backdropImage);   // (first: the dials' sync below then decodes the right picture)
        setLightingSettings(entry.lighting);
        emit lightingRestored(entry.lighting); // the Environment panel syncs its widgets
        emit backdropImageRestored(entry.backdropImage);
    }
    to.push_back(std::move(counter));
    requestUpdate();
    markProjectDirty(); // undo/redo changes the scene
}

void VulkanWindow::swapUndoGroup(std::vector<UndoEntry>& from, std::vector<UndoEntry>& to) {
    // The entry on top, and while the next one down is of the same action (its group), that one
    // too. An entry that is not taken (a drag owns the pose, the device failed) ends the walk.
    const int group = from.empty() ? 0 : from.back().group;
    int       lead = -1; // the object the group's lead entry selects, once the group is stepped over
    while (!from.empty()) {
        const std::size_t before = from.size();
        const bool        isLead = from.back().groupLead;
        const int         object = from.back().figure;
        swapUndoEntry(from, to);
        if (from.size() == before) {
            return; // (not taken: nothing below it is either)
        }
        if (isLead) {
            lead = object;
        }
        if (group == 0 || from.empty() || from.back().group != group) {
            break;
        }
    }
    if (lead >= 0 && m_renderer && scene().modelOrNull(lead) != nullptr) {
        scene().setSelectedModel(lead);
    }
}

void VulkanWindow::undo() {
    swapUndoGroup(m_undoStack, m_redoStack);
}

void VulkanWindow::redo() {
    swapUndoGroup(m_redoStack, m_undoStack);
}

} // namespace pose
