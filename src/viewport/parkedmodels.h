// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
#pragma once

/**
 * @file parkedmodels.h
 * @brief The models a DELETE took out of the scene, kept ALIVE so that Undo can put them back.
 *
 * A deleted figure, object, null or Gaussian splat scene is not destroyed: it is taken out of
 * the scene whole — its device buffers, its textures, its pose, its pins, its material edits,
 * its place in the Scene panel, and with a figure every piece fitted onto her — and held here by
 * the delete's undo entry (VulkanWindow::UndoEntry::models). Undo puts the same models back at
 * the places they had; Redo takes them out again. Nothing is re-imported, so an undone delete is
 * instant and exact. vulkanwindow_models.cpp is the code; its file comment is the design.
 *
 * ONE object serves both directions: an undo entry and the redo entry it turns into share it
 * (a shared_ptr), and it is in one of two states —
 *
 *   PARKED    `models` holds the models, `indices` the scene index each had (ascending);
 *   IN PLACE  `models` is empty and `indices` names them where they stand in the scene.
 */

#include "scene/model.h"

#include <cstddef>
#include <memory>
#include <vector>

namespace pose {

struct ParkedModels {
    /// Ascending scene indices: where each parked model stood, or where each stands (see above).
    std::vector<int> indices;
    /// The models themselves while parked, in the order of `indices`; empty while in place.
    std::vector<std::unique_ptr<Model>> models;
    /// Each scene camera's aim target (SceneCamera::aimModel) before the models were taken: a
    /// camera aimed at one of them is aimed at it again once they are back.
    std::vector<int> aimsBefore;
    /// The selected model and the figure being posed before the take, where they were among the
    /// models taken (-1: not): what is back is selected again.
    int selectedBefore = -1;
    int activeBefore = -1;
    /// About how much graphics memory the parked models hold (Model::approximateGpuBytes): what
    /// the history keeps of deleted models is bounded by it (VulkanWindow::trimParkedHistory).
    std::size_t gpuBytes = 0;

    bool parked() const { return !models.empty(); }
};

} // namespace pose
