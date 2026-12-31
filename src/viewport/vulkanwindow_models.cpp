// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanwindow_models.cpp
 * @brief VulkanWindow: DELETING A MODEL, AND BRINGING IT BACK — a delete is an undo step.
 *
 * One of the translation units of VulkanWindow — see vulkanwindow.h for the map.
 *
 * A DELETED MODEL IS PARKED, NOT DESTROYED. deleteModel takes the model out of the scene whole
 * (Scene::takeModels) — a figure with every piece fitted onto her — and hands it to the delete's
 * undo entry (UndoEntry::Kind::Models, a ParkedModels: parkedmodels.h). Undo puts the same
 * models back at the scene indices they had (putBackModels); Redo takes them out again
 * (takeOutModels). Nothing is re-imported: the pose, the pins, the material edits, the fitted
 * hair, the name and the place in the Scene panel are the model's own and come back with it.
 *
 * WHY THE OTHER ENTRIES OF THE HISTORY NEED NO RE-INDEXING. An undo entry names its model by its
 * scene INDEX, and a delete moves the indices after it. But the history is walked in order: an
 * entry made BEFORE the delete is reached again only after the delete has been undone, when its
 * index means what it meant; one made AFTER it is redone only after the delete has been redone.
 * So every entry is read in the index space of its own moment, and a parked delete changes none.
 * (What still changes the indices for good is a model that is DESTROYED — a fitted hair taken
 * off, an import that failed half way: eraseModel. Its entries go and the others follow, in each
 * entry's own index space: historyModelErased.)
 *
 * WHAT A PARKED MODEL COSTS is its graphics memory, for as long as its entry is in the history.
 * The latest delete is always kept; older ones while everything parked stays within a budget
 * (kParkedBudgetMiB) — past it the history is cut below the delete that no longer fits
 * (trimParkedHistory), as an undo limit would. File → New, a project opened and the renderer's
 * release let them all go (the stacks are cleared; releaseParkedModels before the device goes).
 *
 * A/B: POSESTUDIO_DELETE_FOR_GOOD=1 is the delete as it was — the model destroyed, its own
 * entries pruned, no undo step.
 */

#include "vulkanwindow.h"

#include "parkedmodels.h"
#include "rendering/vulkanrenderer.h"
#include "scene/model.h"
#include "scene/scene.h"
#include "scene/scenecamera.h"

#include "envlever.h"

#include <QDebug>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace pose {

namespace {

/// The delete as it was before it became an undo step (the A/B).
const bool kDeleteForGood = envSet("POSESTUDIO_DELETE_FOR_GOOD");
/// The most graphics memory the history may hold in deleted models, in MiB, beyond the latest
/// delete (which is always kept). A figure with 4K maps is a gigabyte and more.
const double kParkedBudgetMiB = static_cast<double>(envNonEmptyOr("POSESTUDIO_PARKED_MODELS_MB", 2048.0f));

bool contains(const std::vector<int>& list, int value) {
    return std::find(list.begin(), list.end(), value) != list.end();
}

} // namespace

void VulkanWindow::deleteModel(int index) {
    if (!m_renderer || scene().modelOrNull(index) == nullptr) {
        return;
    }
    // Deleting the dragged figure mid-gesture (left button still held while the context menu
    // opened), or with a release settle / fall still animating or a dial edit open: end them cleanly
    // first — a settle or fall would otherwise keep ticking past the delete and retarget to
    // whatever figure remains.
    closeOpenPoseEdits();
    // A piece ATTACHED to a figure — her hair — is taken off her: one undo entry, as the context
    // menu's Remove Hair is (vulkanwindow_hair.cpp). She stays.
    if (scene().attachedToIndex(index) >= 0) {
        removeAttachment(index);
        return;
    }
    if (kDeleteForGood) {
        // A FIGURE goes with every piece attached to her — the highest index first, so each
        // removal leaves the ones still to go where they are.
        std::vector<int> doomed = scene().attachmentsOf(index);
        doomed.push_back(index);
        std::sort(doomed.begin(), doomed.end(), std::greater<int>());
        for (const int i : doomed) {
            eraseModel(i);
        }
        return;
    }
    // The model — a figure with what is fitted onto her — out of the scene and into the step
    // that brings it back.
    auto set = std::make_shared<ParkedModels>();
    set->indices = {index};
    takeOutModels(*set);
    if (!set->parked()) {
        return;
    }
    UndoEntry entry;
    entry.kind = UndoEntry::Kind::Models;
    entry.models = std::move(set);
    m_undoStack.push_back(std::move(entry));
    m_redoStack.clear();
    trimParkedHistory();
}

void VulkanWindow::takeOutModels(ParkedModels& set) {
    if (!m_renderer || set.parked()) {
        return;
    }
    Scene& live = scene();
    // What goes: each model named that is attached to none, with every piece attached to it AS
    // IT IS NOW (a figure whose hair was changed between an undo and its redo goes with the hair
    // she wears then), in scene order.
    std::vector<int> doomed;
    for (const int index : set.indices) {
        const Model* model = live.modelOrNull(index);
        if (model == nullptr || model->isAttached()) {
            continue;
        }
        doomed.push_back(index);
        for (const int piece : live.attachmentsOf(index)) {
            doomed.push_back(piece);
        }
    }
    std::sort(doomed.begin(), doomed.end());
    doomed.erase(std::unique(doomed.begin(), doomed.end()), doomed.end());
    set.indices = doomed;
    if (doomed.empty()) {
        return;
    }
    set.selectedBefore = contains(doomed, live.selectedModelIndex()) ? live.selectedModelIndex() : -1;
    set.activeBefore = contains(doomed, live.activeFigureIndex()) ? live.activeFigureIndex() : -1;
    // A camera aimed at a model knows it by its place among the models attached to none
    // (SceneCamera::aimModel): one aimed at a model that goes is aimed at the last place it had,
    // one aimed at a model after it follows that model's new place. What they were is kept: the
    // way back aims them again.
    set.aimsBefore.clear();
    for (const SceneCamera& camera : m_deferred.cameras) {
        set.aimsBefore.push_back(camera.aimModel);
    }
    std::vector<int> ordinals;
    for (const int index : doomed) {
        if (const int ordinal = modelOrdinalOf(index); ordinal >= 0) {
            ordinals.push_back(ordinal);
        }
    }
    bool aimsMoved = false;
    for (std::size_t n = ordinals.size(); n-- > 0;) {
        for (SceneCamera& camera : m_deferred.cameras) {
            if (camera.aimModel == ordinals[n]) {
                camera.aimModel = -1;
                aimsMoved = true;
            } else if (camera.aimModel > ordinals[n]) {
                --camera.aimModel;
                aimsMoved = true;
            }
        }
    }
    if (aimsMoved) {
        ++m_camerasRevision;
    }
    for (std::size_t n = doomed.size(); n-- > 0;) {
        softTailModelRemoved(doomed[n]); // (the soft tail's indices follow the models')
    }
    set.models = m_renderer->takeModels(doomed);
    set.gpuBytes = 0;
    for (const std::unique_ptr<Model>& model : set.models) {
        set.gpuBytes += model ? model->approximateGpuBytes() : 0;
    }
    requestUpdate();
    markProjectDirty(); // the scene's contents changed
}

void VulkanWindow::putBackModels(ParkedModels& set) {
    if (!m_renderer || !set.parked()) {
        return;
    }
    Scene& live = scene();
    for (const int index : set.indices) {
        softTailModelInserted(index); // (ascending: each makes room where the next will stand)
    }
    m_renderer->putModels(set.indices, set.models);
    // The cameras' aims as they were before the take — the history is walked in order, so the
    // cameras are the ones of that moment; were they not (their number differs), each aim
    // follows the model it names to its new place.
    if (set.aimsBefore.size() == m_deferred.cameras.size()) {
        for (std::size_t c = 0; c < m_deferred.cameras.size(); ++c) {
            m_deferred.cameras[c].aimModel = set.aimsBefore[c];
        }
    } else {
        for (const int index : set.indices) {
            const int ordinal = modelOrdinalOf(index);
            for (SceneCamera& camera : m_deferred.cameras) {
                if (ordinal >= 0 && camera.aimModel >= ordinal) {
                    ++camera.aimModel;
                }
            }
        }
    }
    ++m_camerasRevision;
    // What is back is selected again, and posed again, where it was.
    const int selectedModel = live.selectedModelIndex();
    const int selectedLight = live.selectedLight();
    if (set.activeBefore >= 0) {
        live.setActiveFigure(set.activeBefore); // (selects her too)
    }
    if (set.selectedBefore >= 0) {
        live.setSelectedModel(set.selectedBefore);
    } else if (set.activeBefore >= 0) {
        if (selectedLight >= 0) {
            live.setSelectedLight(selectedLight);
        } else {
            live.setSelectedModel(selectedModel);
        }
    }
    requestUpdate();
    markProjectDirty();
}

void VulkanWindow::trimParkedHistory() {
    // From the latest delete down: the first parked set is kept whatever it weighs, and the
    // history ends below the first one that takes the total past the budget.
    const double budget = kParkedBudgetMiB * 1024.0 * 1024.0;
    double       held = 0.0;
    bool         latest = true;
    for (std::size_t n = m_undoStack.size(); n-- > 0;) {
        const UndoEntry& e = m_undoStack[n];
        if (e.kind != UndoEntry::Kind::Models || !e.models || !e.models->parked()) {
            continue;
        }
        held += static_cast<double>(e.models->gpuBytes);
        if (!latest && held > budget) {
            qInfo("[undo] the history before an earlier delete was let go: the deleted models it kept held %.0f MiB of graphics memory",
                  held / (1024.0 * 1024.0));
            m_undoStack.erase(m_undoStack.begin(), m_undoStack.begin() + static_cast<std::ptrdiff_t>(n) + 1);
            return;
        }
        latest = false;
    }
}

void VulkanWindow::releaseParkedModels() {
    for (std::vector<UndoEntry>* stack : {&m_undoStack, &m_redoStack}) {
        for (UndoEntry& e : *stack) {
            if (e.kind == UndoEntry::Kind::Models && e.models) {
                e.models->models.clear();
                e.models->indices.clear();
            }
        }
    }
}

int VulkanWindow::parkedModelCount() const {
    int count = 0;
    for (const UndoEntry& e : m_undoStack) {
        if (e.kind == UndoEntry::Kind::Models && e.models) {
            count += static_cast<int>(e.models->models.size());
        }
    }
    return count;
}

void VulkanWindow::eraseModel(int index) {
    if (!m_renderer || scene().modelOrNull(index) == nullptr) {
        return;
    }
    softTailModelRemoved(index); // (the soft tail's indices follow the models')
    // A camera aimed at a model knows it by its place among the models attached to none
    // (SceneCamera::aimModel): one aimed at this model is aimed at the last place it had from now
    // on, and one aimed at a model after it follows its model's new place — in the scene's
    // cameras and in every camera snapshot of the history. (An attached piece has no place.)
    const int ordinal = modelOrdinalOf(index);
    const auto followOrdinals = [ordinal](std::vector<SceneCamera>& cameras) {
        for (SceneCamera& camera : cameras) {
            if (camera.aimModel == ordinal) {
                camera.aimModel = -1;
            } else if (camera.aimModel > ordinal) {
                --camera.aimModel;
            }
        }
    };
    if (ordinal >= 0) {
        followOrdinals(m_deferred.cameras);
        for (std::vector<UndoEntry>* stack : {&m_undoStack, &m_redoStack}) {
            for (UndoEntry& e : *stack) {
                if (e.kind == UndoEntry::Kind::Cameras) {
                    followOrdinals(e.cameras);
                }
            }
        }
    }
    m_renderer->deleteModel(static_cast<std::size_t>(index));
    historyModelErased(index);
    requestUpdate();
    markProjectDirty(); // the scene's contents changed
}

void VulkanWindow::historyModelErased(int index) {
    // THE HISTORY KEEPS WHAT IS NOT THE ERASED MODEL'S. Its own entries — its poses, its material
    // edits — are meaningless now and go; an entry of a model listed after it follows the index
    // its model moved to; and everything else stays. That is safe because every entry is an
    // ABSOLUTE snapshot of what it replaces, never a delta — removing some cannot make another
    // wrong.
    //
    // IN EACH ENTRY'S OWN INDEX SPACE: each stack is walked away from NOW, and crossing a delete's
    // entry changes what an index means — beyond a PARKED set the scene has those models again
    // (the erased model stands further down the list by each one put back before it), beyond a
    // set that is IN PLACE they are gone. The sets' own indices follow the erased model too.
    const auto ofAModel = [](const UndoEntry& e) {
        return e.kind == UndoEntry::Kind::Pose || e.kind == UndoEntry::Kind::Material ||
               e.kind == UndoEntry::Kind::Attachments;
    };
    const auto walk = [&ofAModel, index](std::vector<UndoEntry>& stack) {
        int               at = index; // the erased model's index in the space of the entry visited (-1: it is not there)
        std::vector<char> gone(stack.size(), 0);
        for (std::size_t n = stack.size(); n-- > 0 && at >= 0;) {
            UndoEntry& e = stack[n];
            if (e.kind == UndoEntry::Kind::Models && e.models) {
                std::vector<int>& indices = e.models->indices;
                if (e.models->parked()) {
                    for (const int i : indices) {
                        if (at >= i) {
                            ++at; // (put back before it: it stands one further down)
                        }
                    }
                    for (int& i : indices) {
                        if (i > at) {
                            --i;
                        }
                    }
                } else {
                    int  before = 0;
                    bool among = false;
                    for (const int i : indices) {
                        among = among || i == at;
                        before += i < at ? 1 : 0;
                    }
                    indices.erase(std::remove(indices.begin(), indices.end(), at), indices.end());
                    for (int& i : indices) {
                        if (i > at) {
                            --i;
                        }
                    }
                    at = among ? -1 : at - before;
                }
                continue;
            }
            if (!ofAModel(e)) {
                continue;
            }
            if (e.figure == at) {
                gone[n] = 1;
            } else if (e.figure > at) {
                --e.figure;
            }
        }
        std::size_t kept = 0;
        for (std::size_t n = 0; n < stack.size(); ++n) {
            if (gone[n] == 0) {
                if (kept != n) {
                    stack[kept] = std::move(stack[n]);
                }
                ++kept;
            }
        }
        stack.resize(kept);
    };
    walk(m_undoStack);
    walk(m_redoStack);
}

} // namespace pose
