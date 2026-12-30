// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanwindow_hair.cpp
 * @brief VulkanWindow's HAIR: a native hair preset (a `.duf` whose figure is fitted onto another)
 *        fitted onto the figure being posed as an OBJECT OF ITS OWN, attached to her, and taken
 *        off again.
 *
 * One of the translation units of VulkanWindow — see vulkanwindow.h for the map.
 *
 * AN OBJECT OF ITS OWN, ATTACHED TO HER (2026-12-18). The hair is loaded against what her import
 * kept of her (FigureFitBasis: her cage, her shape's deltas, her bones — FigureImporter::
 * loadWearable): fitted to her shape by the projection her post-load followers are
 * (import/figure/followeraddons.h), its bones matched to hers by name, and brought into the scene
 * as a MODEL of its own ATTACHED to her (FigureImportService::attachInto → Scene::addModel's
 * attachTo). It wears her skeleton's pose (Armature::follow: the bones it shares with her are
 * hers, its own follow them), its zones are HAIR (modelhair.h) — guides that hang from her head
 * and lie on her skin — and SHE IS NOT TOUCHED: no re-import, her pose, morphs, pins, material
 * edits and selection stay exactly as they are, and taking the hair off deletes the hair's model
 * alone. The hair is selected, outlined and edited on the Materials tab as any object is: a click
 * on it selects it, a drag through it poses her (vulkanwindow_input.cpp); deleting her takes it
 * with her (deleteModel).
 *
 * AS MODELLED. A wearable is subdivided as its own file declares (figureimporter.cpp's
 * declaredSubdivisionLevels): most card hair is declared a plain polygon mesh and comes in card
 * for card as its artist made it, where smoothing it as the figure is smoothed cut every card into
 * four, rounded it and drew its tips in.
 *
 * ONE HAIRSTYLE. Fitting a HAIRSTYLE replaces the hair fitted before: a figure wears one, and
 * trying hairstyles one after another must not pile them up. An ACCESSORY of a hairstyle — a file
 * that reads as hair only by the folder it lies in: the sticks, the flower, the scalp that come
 * with one (WearableInfo::hairstyle) — is fitted BESIDE it. A preset of several fitted pieces (a
 * ponytail and its bun, a hairstyle and the cap it is fitted onto) comes in whole, as one object.
 * Fitting, taking off and deleting an attached piece are each ONE undo entry
 * (UndoEntry::Kind::Attachments) holding what she wore — each piece's file and its material edits;
 * undone, the pieces that differ are taken off or fitted again (setAttachments).
 *
 * WHAT IS REFUSED, each with a message (an interactive fit) and a line in the log: a wearable that
 * is no hair (clothing: fitting clothing is not built — the soft body and the collision would have
 * to know what is cloth); STRAND-BASED hair (its strands are generated from guide curves when the
 * scene is rendered: no surface to draw); no figure to fit onto; a figure imported from another
 * format (FBX, glTF, USD: its rig is conformed to the standard, not matched by name to the file the
 * hair was made for); the same file twice; a hair that cannot be loaded (she is left as she was).
 *
 * HAIR MADE FOR A SIMULATION. A few hairstyles are modelled spread out around the head, for a
 * cloth simulation to bring down (their preset carries a simulation modifier — as do hairstyles
 * modelled as they are meant to look, so the modifier says nothing of which kind a file is). Such a
 * hairstyle comes in as modelled; the Soft Body tab's Style Hold turned down lets it fall.
 */

#include "vulkanwindow.h"

#include "figureimporter.h" // FigureImporter::contentRootOf
#include "figureimportservice.h"
#include "figurescope.h"    // figureFileKind, hasGeneratedStrands
#include "hairbuild.h"      // hair::nameIsHair
#include "importformats.h"
#include "importprogress.h" // reportImportFailure
#include "pathrules.h"
#include "rendering/vulkanrenderer.h"
#include "scene/model.h"
#include "scene/scene.h"

#include <QDateTime>
#include <QDebug>
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QTimer>
#include <QtConcurrent>
#include <QFile>
#include <QFileInfo>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace pose {

namespace {

/// The names a wearable file's place says it by: the folders BELOW its content library (the folder
/// that holds "data": "People/<figure>/Hair/<vendor>/<product>") and its file's own name — never
/// the folders above the library, whose names are the user's (a user's own folder named for hair
/// must not make every jacket in the library hair). Where no library is found above it, the last
/// four folders.
QStringList placeNamesOf(const QString& path) {
    const QString clean = PathRules::cleanedPath(QFileInfo(path).absoluteFilePath());
    const QString root = PathRules::cleanedPath(QString::fromStdString(FigureImporter::contentRootOf(clean.toStdString())));
    QString below = clean;
    if (!root.isEmpty() && PathRules::isOrUnder(clean, root)) {
        below = clean.mid(root.size());
    }
    QStringList parts = below.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (root.isEmpty() && parts.size() > 5) {
        parts = parts.mid(parts.size() - 5); // (four folders and the file)
    }
    if (!parts.isEmpty()) {
        parts.back() = QFileInfo(parts.back()).completeBaseName();
    }
    return parts;
}

/// Whether two material-edit lists say the same: zone for zone, value for value, slot for slot
/// (setAttachments: a piece she wears is kept only if its edits are what the step wants).
bool sameMaterialEdits(const std::vector<ProjectMaterial>& a, const std::vector<ProjectMaterial>& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].zone != b[i].zone || a[i].occurrence != b[i].occurrence || !(a[i].params == b[i].params) ||
            a[i].textures.size() != b[i].textures.size()) {
            return false;
        }
        for (std::size_t t = 0; t < a[i].textures.size(); ++t) {
            if (a[i].textures[t].slot != b[i].textures[t].slot || a[i].textures[t].source != b[i].textures[t].source) {
                return false;
            }
        }
    }
    return true;
}

/// @p indices highest first: each model deleted leaves the lower ones where they are.
void highestFirst(std::vector<int>& indices) {
    std::sort(indices.begin(), indices.end(), std::greater<int>());
}

} // namespace

bool VulkanWindow::isWearableFile(const QString& path, WearableInfo* info) {
    // (A preset: a base .dsf is a figure of its own, never fitted onto another — and costly to
    // parse for nothing.)
    if (!path.endsWith(QStringLiteral(".duf"), Qt::CaseInsensitive)) {
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray data = file.readAll();
    std::string      figureName;
    bool             strands = false;
    if (figureFileKind(std::vector<std::uint8_t>(data.cbegin(), data.cend()), &figureName, &strands) !=
        FigureFileKind::Wearable) {
        return false;
    }
    if (info != nullptr) {
        // HAIR by what the file is called where it lies, or by its figure's own name. A HAIRSTYLE
        // by its own name alone: the file's (the last of its place's names) or its figure's.
        const QStringList place = placeNamesOf(path);
        info->name = QString::fromStdString(figureName);
        info->strands = strands;
        // (… and not when that name is a thing worn IN the hair — "Hair Clip", "Hairband": hair to
        // the fit, an accessory to what it replaces. Read as a hairstyle it took her hair off.)
        const std::string fileName = place.isEmpty() ? std::string() : place.back().toStdString();
        const bool        named = hair::nameIsHair(figureName) || hair::nameIsHair(fileName);
        info->hairstyle = named && !hair::nameIsHairAccessory(figureName) && !hair::nameIsHairAccessory(fileName);
        info->hair = named;
        for (const QString& part : place) {
            info->hair = info->hair || hair::nameIsHair(part.toStdString());
        }
    }
    return true;
}

std::vector<ProjectAttachment> VulkanWindow::captureAttachments(const Model& figure) {
    std::vector<ProjectAttachment> out;
    for (const Model* attached : figure.attachments()) {
        if (attached == nullptr) {
            continue;
        }
        ProjectAttachment piece;
        piece.source = attached->sourcePath();
        piece.name = attached->displayName(); // (the Scene panel: its name and its two switches)
        piece.outline = attached->outlineSlot();
        piece.outlined = attached->outlinePlaced();
        piece.materials = captureMaterialEdits(*attached);
        out.push_back(std::move(piece));
    }
    return out;
}

int VulkanWindow::attachHairFile(int figure, const QString& path, bool showProgress, QString* failure) {
    if (!m_renderer) {
        return -1;
    }
    const std::size_t before = scene().modelCount();
    if (!FigureImportService::attachInto(*m_renderer, path, figure, showProgress, failure)) {
        // (A model that was added before the import failed is no hair of hers: it has no source a
        // project could name, and no undo entry.)
        while (m_renderer && scene().modelCount() > before) {
            eraseModel(static_cast<int>(scene().modelCount()) - 1);
        }
        return -1;
    }
    if (!m_renderer) {
        return -1; // (the device failed on the way: failDevice has released everything)
    }
    if (scene().modelCount() <= before) {
        if (failure != nullptr) {
            *failure = tr("The hair has nothing to show.");
        }
        return -1;
    }
    const int added = static_cast<int>(scene().modelCount()) - 1;
    if (scene().attachedToIndex(added) != figure) {
        // (The scene attaches a model onto a FIGURE alone, and one it did not attach is no hair of
        // hers: it goes again.)
        eraseModel(added);
        if (failure != nullptr) {
            *failure = tr("The hair could not be attached to the figure.");
        }
        return -1;
    }
    return added;
}

bool VulkanWindow::fitHairFile(const QString& path, bool showProgress, const WearableInfo* known) {
    if (!m_renderer) {
        return false;
    }
    const QString title = tr("Hair Not Fitted");
    WearableInfo  info;
    if (known != nullptr) {
        info = *known;
    } else if (!isWearableFile(path, &info)) {
        qWarning().noquote() << "[hair] not fitted: the file is no wearable that can be read:" << path;
        reportImportFailure(showProgress, title, path, tr("The file could not be read as a wearable."));
        return false;
    }
    if (!info.hair) {
        qWarning().noquote() << "[hair] not fitted: the wearable is no hair (clothing or an accessory):" << path;
        reportImportFailure(showProgress, title, path,
                            tr("This is a wearable that is not hair (clothing or an accessory). PoseStudio fits hair onto "
                               "a figure; clothing and accessories are not supported yet."));
        return false;
    }
    if (info.strands) {
        qWarning().noquote() << "[hair] not fitted: the hair is strand-based (its strands are generated at render time):" << path;
        reportImportFailure(showProgress, title, path,
                            tr("This hair is strand-based: its strands are generated from guide curves when the scene is "
                               "rendered. PoseStudio draws hair made of cards, and strand-based hair is not supported yet."));
        return false;
    }
    const int index = scene().activeFigureIndex();
    Model*    model = (index >= 0 ? scene().modelAt(static_cast<std::size_t>(index)) : nullptr);
    if (model == nullptr || !model->isFigure()) {
        qWarning().noquote() << "[hair] not fitted: there is no figure to fit it onto:" << path;
        reportImportFailure(showProgress, title, path,
                            tr("There is no figure to fit the hair onto. Import a character first, then the hair."));
        return false;
    }
    if (!ImportFormats::isNativeFigureFile(QString::fromStdString(model->sourcePath()))) {
        qWarning().noquote() << "[hair] not fitted: the figure being posed was imported from another format:"
                             << QString::fromStdString(model->sourcePath());
        reportImportFailure(showProgress, title, path,
                            tr("Hair of this kind is fitted onto a figure imported from the same kind of file (.duf). "
                               "The figure being posed was imported from another format."));
        return false;
    }
    const QString          file = ImportFormats::absolutePath(path);
    const std::vector<int> worn = scene().attachmentsOf(index);
    for (const int w : worn) {
        if (PathRules::samePath(QString::fromStdString(scene().modelAt(static_cast<std::size_t>(w))->sourcePath()), file)) {
            qInfo().noquote() << "[hair] already fitted:" << path;
            return false;
        }
    }
    // (A settle, a fall, an open dial edit: landed and committed first — the step's entry must
    // follow theirs.)
    closeOpenPoseEdits();
    std::vector<ProjectAttachment> before = captureAttachments(*model);
    QString                        failure;
    QElapsedTimer                  clock; // (the log says how long the fit took: the hair's own load)
    clock.start();
    if (attachHairFile(index, file, showProgress, &failure) < 0) {
        if (m_renderer) { // (gone: the device failed, and failDevice has said so)
            qWarning().noquote() << "[hair] not fitted:" << path << (failure.isEmpty() ? QString() : "- " + failure);
            reportImportFailure(showProgress, title, path,
                                failure.isEmpty()
                                    ? tr("The hair could not be fitted; the log says why. The figure is as it was.")
                                    : tr("The hair could not be fitted: %1\n\nThe figure is as it was.").arg(failure));
        }
        return false;
    }
    // ONE HAIRSTYLE: a hairstyle takes off what she wore before (every piece PoseStudio fits is
    // hair); an accessory of one is fitted beside it. (The new piece stands after them all, so
    // taking them off — the highest first — leaves it where it is in their order.)
    if (info.hairstyle) {
        std::vector<int> old = worn;
        highestFirst(old);
        for (const int w : old) {
            eraseModel(w);
        }
    }
    pushAttachmentsUndo(index, std::move(before));
    qInfo().noquote() << "[hair] fitted" << (info.name.isEmpty() ? path : info.name)
                      << (info.hairstyle ? "onto" : "beside the hair of")
                      << QString::fromStdString(scene().modelAt(static_cast<std::size_t>(index))->sourcePath()) << "in"
                      << clock.elapsed() << "ms";
    return true;
}

bool VulkanWindow::removeHairFrom(int index) {
    if (!m_renderer) {
        return false;
    }
    // (Asked of a piece attached to a figure: hers.)
    const int        attachedTo = scene().attachedToIndex(index);
    const int        figure = attachedTo >= 0 ? attachedTo : index;
    const Model*     model = figure >= 0 ? scene().modelAt(static_cast<std::size_t>(figure)) : nullptr;
    std::vector<int> worn = scene().attachmentsOf(figure);
    if (model == nullptr || worn.empty()) {
        return false;
    }
    closeOpenPoseEdits();
    std::vector<ProjectAttachment> before = captureAttachments(*model);
    highestFirst(worn);
    for (const int w : worn) {
        eraseModel(w);
    }
    pushAttachmentsUndo(figure, std::move(before));
    qInfo().noquote() << "[hair] taken off" << QString::fromStdString(scene().modelAt(static_cast<std::size_t>(figure))->sourcePath());
    return true;
}

bool VulkanWindow::removeAttachment(int index) {
    const int    figure = m_renderer ? scene().attachedToIndex(index) : -1;
    const Model* model = figure >= 0 ? scene().modelAt(static_cast<std::size_t>(figure)) : nullptr;
    if (model == nullptr) {
        return false;
    }
    closeOpenPoseEdits();
    std::vector<ProjectAttachment> before = captureAttachments(*model);
    const QString                  file = QString::fromStdString(scene().modelAt(static_cast<std::size_t>(index))->sourcePath());
    eraseModel(index);
    pushAttachmentsUndo(figure, std::move(before));
    qInfo().noquote() << "[hair] taken off:" << file;
    return true;
}

bool VulkanWindow::setAttachments(int figure, const std::vector<ProjectAttachment>& target, bool showProgress) {
    if (!m_renderer || scene().modelOrNull(figure) == nullptr) {
        return false;
    }
    // 1. KEPT: a piece she wears that the target wants as it is — its file and its material edits
    //    (one with other edits is fitted again: its own material entries may have left the history
    //    with an earlier step, and a fresh one given the target's edits is exactly what was asked).
    //    The rest of what she wears is taken off, the highest index first.
    std::vector<char> kept(target.size(), 0);
    std::vector<int>  gone;
    for (const int w : scene().attachmentsOf(figure)) {
        const Model* piece = scene().modelAt(static_cast<std::size_t>(w));
        bool         keep = false;
        for (std::size_t t = 0; t < target.size() && !keep; ++t) {
            if (!kept[t] && PathRules::samePath(QString::fromStdString(piece->sourcePath()), QString::fromStdString(target[t].source)) &&
                sameMaterialEdits(captureMaterialEdits(*piece), target[t].materials)) {
                kept[t] = 1;
                keep = true;
            }
        }
        if (!keep) {
            gone.push_back(w);
        }
    }
    highestFirst(gone);
    for (const int w : gone) {
        eraseModel(w);
    }
    // 2. FITTED: what the target wants that she does not wear — in the target's order, each given
    //    its material edits. A file no longer there, or that fails to load, is left out with a
    //    line in the log (the step goes on: the rest is what was asked).
    bool all = true;
    for (std::size_t t = 0; t < target.size(); ++t) {
        if (kept[t]) {
            continue;
        }
        const QString file = QString::fromStdString(target[t].source);
        QString       failure;
        const int     added = QFileInfo::exists(file) ? attachHairFile(figure, file, showProgress, &failure) : -1;
        if (!m_renderer) {
            return false; // (the device failed on the way: failDevice has released everything)
        }
        if (added < 0) {
            qWarning().noquote() << "[hair] could not be fitted again:" << file
                                 << (failure.isEmpty() ? QStringLiteral("- the file is not there") : "- " + failure);
            all = false;
            continue;
        }
        if (!target[t].materials.empty() && !restoreProjectMaterials(added, target[t].materials, "Hair")) {
            return false;
        }
        // (… and the name it was listed under in the Scene panel, hidden if it was.)
        restoreOutlinePlace(added, target[t].name, target[t].outline, target[t].outlined);
    }
    syncOutlineModels();
    pushOutlineVisibility();
    requestUpdate();
    markProjectDirty();
    return all;
}

void VulkanWindow::pushAttachmentsUndo(int figure, std::vector<ProjectAttachment> before) {
    UndoEntry entry;
    entry.kind = UndoEntry::Kind::Attachments;
    entry.figure = figure;
    entry.attachments = std::make_shared<const std::vector<ProjectAttachment>>(std::move(before));
    m_undoStack.push_back(std::move(entry));
    m_redoStack.clear();
    requestUpdate();
    markProjectDirty();
}

// ---- a fitted hair's shading, baked in the background (syncHairShade) -------------------------

namespace {
/// How long an attached model's cut-outs must have stood before its shading is baked for them:
/// a preset sets a hairstyle's masks zone by zone, and a bake begun at the first would be thrown
/// away at the second.
constexpr qint64 kHairShadeStandMs = 600;
} // namespace

bool VulkanWindow::hairShadeInBackground() const {
    // A scripted run bakes on the spot before its shots (the `shot` command) — unless it is run
    // to exercise this very path (POSESTUDIO_HAIR_SHADE_BACKGROUND=1, with `hairshadewait`).
    static const bool inScripts = qEnvironmentVariableIsSet("POSESTUDIO_HAIR_SHADE_BACKGROUND");
    return !m_script || inScripts;
}

bool VulkanWindow::hairShadePending() const {
    return m_renderer && (m_hairShade.watcher != nullptr || scene().attachedOcclusionStale());
}

void VulkanWindow::syncHairShade() {
    if (!m_renderer || !hairShadeInBackground()) {
        return;
    }
    Scene&     sc = scene();
    HairShade& hs = m_hairShade;
    if (hs.watcher != nullptr) {
        // One is under way: not worth finishing if its model has gone or its cut-outs changed.
        const Model* model = sc.modelOfSerial(hs.serial);
        if (model == nullptr || !model->occlusionBakeCurrent(*hs.bake)) {
            hs.cancel->store(true);
        }
        return;
    }
    Model* model = sc.staleAttachedModel();
    if (model == nullptr) {
        hs.seenSerial = 0;
        return;
    }
    const std::string wants = model->occlusionWants();
    if (hs.failedSerial == model->serial() && hs.failedWants == wants) {
        return; // (it could not be made for these cut-outs: not tried at every frame)
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (hs.seenSerial != model->serial() || hs.seenWants != wants) {
        hs.seenSerial = model->serial();
        hs.seenWants = wants;
        hs.seenAtMs = now;
    }
    const qint64 stood = now - hs.seenAtMs;
    if (stood < kHairShadeStandMs || m_materialEdit) {
        // Not yet: look again once they have stood (rendering is event-driven — no frame comes
        // by itself).
        if (hs.wake == nullptr) {
            hs.wake = new QTimer(this);
            hs.wake->setSingleShot(true);
            connect(hs.wake, &QTimer::timeout, this, [this] { requestUpdate(); });
        }
        if (!hs.wake->isActive()) {
            hs.wake->start(static_cast<int>(std::max<qint64>(kHairShadeStandMs - stood, 100)));
        }
        return;
    }
    std::shared_ptr<ModelOcclusionBake> bake = model->beginOcclusionBake();
    if (!bake) {
        return;
    }
    hs.serial = model->serial();
    hs.bake = bake;
    hs.cancel = std::make_shared<std::atomic<bool>>(false);
    auto* watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] { finishHairShade(watcher); });
    hs.watcher = watcher;
    // The worker reads the snapshot alone (Model::runOcclusionBake touches no Model); both
    // shared pointers keep what it reads alive whatever happens to the window meanwhile.
    watcher->setFuture(QtConcurrent::run([bake, cancel = hs.cancel]() -> bool {
        try {
            Model::runOcclusionBake(*bake, cancel.get());
            return true;
        } catch (...) {
            return false; // (out of memory on a very large hairstyle: left as it is)
        }
    }));
    qInfo().noquote() << "[hair] its shading is being baked in the background";
    emit hairShadeStatusChanged(tr("Shading the hair…"));
}

void VulkanWindow::finishHairShade(QObject* finished) {
    HairShade& hs = m_hairShade;
    auto*      watcher = static_cast<QFutureWatcher<bool>*>(finished);
    if (finished != hs.watcher) {
        watcher->deleteLater(); // (one that was cancelled and let go of: cancelHairShade)
        return;
    }
    const bool                                made = watcher->result();
    const std::shared_ptr<ModelOcclusionBake> bake = std::move(hs.bake);
    const std::uint64_t                       serial = hs.serial;
    const bool                                cancelled = hs.cancel && hs.cancel->load();
    hs.watcher = nullptr;
    hs.bake.reset();
    hs.cancel.reset();
    hs.serial = 0;
    watcher->deleteLater();
    emit hairShadeStatusChanged(QString());
    if (!m_renderer) {
        return;
    }
    try {
        if (!made && !cancelled) {
            hs.failedSerial = serial;
            hs.failedWants = hs.seenWants;
            qWarning().noquote() << "[hair] its shading could not be baked (too large for the memory there is)";
        } else if (made && bake) {
            scene().applyOcclusionBake(serial, *bake); // (false: the model went or changed since — the next frame asks again)
        }
    } catch (const VulkanError& e) {
        failDevice("hair shading", e);
        return;
    }
    requestUpdate(); // the frame that shows it — and the look for the next model that waits
}

void VulkanWindow::cancelHairShade() {
    HairShade& hs = m_hairShade;
    if (hs.cancel) {
        hs.cancel->store(true);
    }
    if (hs.watcher != nullptr) {
        hs.watcher = nullptr; // (its finished signal then finds it let go of: finishHairShade)
        emit hairShadeStatusChanged(QString());
    }
    hs.bake.reset();
    hs.cancel.reset();
    hs.serial = 0;
    hs.seenSerial = 0;
    hs.failedSerial = 0;
    if (hs.wake != nullptr) {
        hs.wake->stop();
    }
}

} // namespace pose
