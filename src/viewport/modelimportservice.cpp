// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file modelimportservice.cpp
 * @brief Implementation of ModelImportService. See modelimportservice.h.
 */

#include "modelimportservice.h"

#include "importformats.h"
#include "texturedecode.h"

#include "aobaker.h"
#include "smoothnormals.h"
#include "tangentgen.h"

#include "import/importerregistry.h"
#include "import/meshimporter.h"
#include "import/modeldata.h"
#include "rendering/vulkanrenderer.h"
#include "scene/model.h"
#include "scene/modelhair.h" // roundHairCards
#include "scene/scene.h"

#include <QDebug>
#include <QObject>

#include <exception>
#include <stdexcept>
#include <string>

namespace pose {

// --- The shared post-parse pipeline -----------------------------------------------------------

void ModelImportService::uploadModelData(VulkanRenderer& renderer, ModelData& data,
                                         ImportProgress& progress, const char* kindPrefix,
                                         const QString& path, const QString& logSuffix, int attachTo) {
    // Decode every unique texture once — shared across the meshes that sample it — with the
    // decodes running across cores (see decodeModelTextures). Qt layer, so the importers and
    // the renderer stay codec-free.
    progress.phase(QObject::tr("Decoding textures…"));
    decodeModelTextures(data);
    const qint64 msDecode = progress.elapsedMs();

    // THE SMOOTHING's default (smoothnormals.h): a mesh whose file brings no smoothing of its own
    // — a normal per face, or none — is smoothed by angle, before the occlusion and the tangents
    // are made for it. (POSESTUDIO_NO_IMPORT_SMOOTHING: every file as it is, the A/B.)
    static const bool noImportSmoothing = qEnvironmentVariableIsSet("POSESTUDIO_NO_IMPORT_SMOOTHING");
    // (POSESTUDIO_IMPORT_TRACE=1: each step's time, "[import-time]" — and the Model's own steps.)
    static const bool importTrace = qEnvironmentVariableIsSet("POSESTUDIO_IMPORT_TRACE");
    qint64            lapAt = progress.elapsedMs();
    const auto        lap = [&](const char* step) {
        if (importTrace) {
            const qint64 now = progress.elapsedMs();
            qDebug().noquote().nospace() << "[import-time] " << step << " " << (now - lapAt) << " ms";
            lapAt = now;
        }
    };
    // THE HAIR'S CARDS ROUNDED (scene/modelhair.h, hair/hairround.h): a curl modelled as a few
    // straight pieces is cut finer along its length, on the curve through its points — before the
    // smoothing, the occlusion and the tangents, which are then made for the rounded cards.
    roundHairCards(data);
    lap("hair rounding");
    if (!noImportSmoothing) {
        applyImportSmoothing(data);
    }
    lap("smoothing");

    // Bake per-vertex ambient occlusion (skipped internally for very large meshes; parallel
    // across cores) + UV tangents on the FINAL render mesh — post-morph, post-subdivision, all
    // zones together. See aobaker.h / tangentgen.h.
    progress.phase(QObject::tr("Baking ambient occlusion…"));
    // A WEARABLE's bake counts the figure it is fitted onto (aobaker.h): her opaque skin as she
    // was uploaded — her bind, in the space toModelData fitted the wearable into — so the scalp
    // cap under a hair and its inner locks lie in her head's shade, not in an open room.
    // Her skin says which side of it is in her: a ray that leaves it from inside started in her
    // head and is no ray in the open (a scalp cap within the rays' start offset of her skull).
    std::vector<glm::vec3> figureOccluders;
    std::vector<glm::vec3> figureOutward;
    if (attachTo >= 0) {
        if (const Model* figure = renderer.scene().modelAt(static_cast<std::size_t>(attachTo))) {
            figureOccluders = figure->opaqueBindTriangles(&figureOutward);
        }
    }
    // (A wearable past the bake's ordinary size limit is left open here and baked after it is
    // shown, in the background: Model::occlusionStale, VulkanWindow::syncHairShade.)
    bakeVertexAO(data, figureOccluders, figureOutward);
    lap("ambient occlusion");
    computeTangents(data);
    lap("tangents");

    // Show "Uploading…" below the max so the dialog stays up during the blocking GPU upload,
    // then jump to the max afterwards to auto-close it.
    progress.phase(QObject::tr("Uploading to GPU…"));
    if (!renderer.addModel(data, attachTo)) {
        // Nothing was added (Scene::addModel): reported like any failed import — and the source
        // path below must not be stamped on the model that was imported before this one.
        throw std::runtime_error(
            QObject::tr("The file holds nothing that can be drawn: no mesh in it has a face.").toStdString());
    }
    // Remember where this model came from — the .pss project file references its figures by this
    // path (the importer is the only place that knows it).
    Scene& scene = renderer.scene();
    if (scene.modelCount() > 0) {
        scene.modelAt(scene.modelCount() - 1)->setSourcePath(path.toStdString());
    }
    const qint64 msUpload = progress.elapsedMs();
    progress.done();

    // Per-phase import timing — for high-res maps the texture decode/upload dominates.
    const qint64 msParse = progress.parseMs();
    qDebug().nospace() << "[viewport] imported " << kindPrefix << path << " in " << msUpload
                       << "ms (parse " << msParse << ", decode " << (msDecode - msParse)
                       << ", upload " << (msUpload - msDecode) << ")" << qUtf8Printable(logSuffix);
    for (const std::string& note : data.notes) {
        qInfo("[viewport]   %s", note.c_str()); // a reader's note: a conversion it made, a channel it could not read
    }
}

bool ModelImportService::importInto(VulkanRenderer& renderer, const QString& givenPath,
                                    bool showProgress) {
    const QString path = ImportFormats::absolutePath(givenPath); // (see there for what depends on it)
    // Pick the importer for this file up front — if the format is unsupported, bail before we put
    // any progress UI on screen.
    const QString       failed = QObject::tr("Import Model"); // (the failure box's title)
    const MeshImporter* importer = ImporterRegistry::instance().forPath(path.toStdString());
    if (!importer) {
        qWarning() << "[viewport] No importer for file (unsupported format):" << path;
        reportImportFailure(showProgress, failed, path, QObject::tr("PoseStudio has no importer for this kind of file."));
        return false;
    }

    try {
        // (The progress dialog lives INSIDE the try: it is gone before a failure is reported.)
        ImportProgress progress(showProgress, QObject::tr("Importing Model"),
                                QObject::tr("Reading model file…"));
        ModelData data = importer->load(path.toStdString()); // geometry + resolved texture sources
        progress.parsed();
        uploadModelData(renderer, data, progress, "", path);
        return true;
    } catch (const std::exception& e) {
        // An interactive import SAYS that it failed and why (a file the reader refuses, a file
        // with nothing to draw): until this was reported, File → Import of such a file flashed
        // the progress dialog and then nothing, the reason in the log alone.
        qWarning() << "[viewport] Model import failed:" << path << "-" << e.what();
        reportImportFailure(showProgress, failed, path, QString::fromUtf8(e.what()));
        return false;
    } catch (...) {
        // (An exception that is no std::exception — none of this code's own — must not unwind
        // through the viewport's import into the event loop.)
        qWarning() << "[viewport] Model import failed:" << path << "- an exception that is no std::exception";
        reportImportFailure(showProgress, failed, path, QObject::tr("The reader failed in an unexpected way."));
        return false;
    }
}

} // namespace pose
