// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file splatimportservice.cpp
 * @brief Implements the Gaussian splat import. See splatimportservice.h.
 */

#include "splatimportservice.h"

#include "model.h"
#include "importformats.h"
#include "importprogress.h"
#include "scene.h"
#include "splatimporter.h"
#include "vulkanrenderer.h"

#include <QDebug>
#include <QFileInfo>
#include <QObject>

#include <exception>
#include <stdexcept>

namespace pose {

bool SplatImportService::importInto(VulkanRenderer& renderer, const QString& givenPath, bool showProgress) {
    const QString path = ImportFormats::absolutePath(givenPath); // (the source path a project stores: importformats.h)
    try {
        // (The progress dialog lives INSIDE the try: built outside it, as it was, the modal busy
        // dialog was still up under the failure message.)
        ImportProgress progress(showProgress, QObject::tr("Importing Gaussian Splat"), QObject::tr("Reading the splats…"));
        SplatData      data = loadSplatFile(path.toStdString());
        progress.parsed();
        if (data.count() == 0) {
            throw std::runtime_error("the file holds no splats");
        }
        progress.phase(QObject::tr("Uploading to GPU…"));
        // A `.ply` or `.splat` is y-down (the reference implementation's camera convention):
        // turned over about x — in the DATA, so the model transform starts at the identity and
        // the Properties tab reads 0 for this orientation — the scene stands the way its
        // photographs did (an `.spz` is y-up as written). The user turns, tips, moves and
        // scales it from there.
        if (data.yDown) {
            turnOverYDown(data);
        }
        renderer.addSplatModel(data, glm::mat4(1.0f));
        Scene& scene = renderer.scene();
        scene.modelAt(scene.modelCount() - 1)->setSourcePath(path.toStdString());
        progress.done();
        qInfo().noquote() << QStringLiteral("[splat] %1: %2 splats (%3), spherical harmonics degree %4; read %5 ms, %6 ms in all")
                                 .arg(QFileInfo(path).fileName())
                                 .arg(static_cast<qulonglong>(data.count()))
                                 .arg(QString::fromStdString(data.format))
                                 .arg(data.shDegree)
                                 .arg(progress.parseMs())
                                 .arg(progress.elapsedMs());
        if (data.droppedNonFinite > 0) {
            qInfo().noquote() << QStringLiteral("[splat]   %1 splats with a value that is not a number (NaN or infinity) were left out")
                                     .arg(static_cast<qulonglong>(data.droppedNonFinite));
        }
        return true;
    } catch (const std::exception& e) {
        // (the reader's messages do not name the file: this line and the failure box do)
        qWarning().noquote() << QStringLiteral("[splat] import failed: %1 - %2").arg(path, QString::fromUtf8(e.what()));
        reportImportFailure(showProgress, QObject::tr("Import Gaussian Splat"), path, QString::fromUtf8(e.what()));
        return false;
    } catch (...) {
        // (An exception that is no std::exception — none of this code's own — must not unwind
        // through the viewport's import into the event loop.)
        qWarning().noquote() << QStringLiteral("[splat] import failed: %1 - an exception that is no std::exception").arg(path);
        reportImportFailure(showProgress, QObject::tr("Import Gaussian Splat"), path, QObject::tr("The reader failed in an unexpected way."));
        return false;
    }
}

} // namespace pose
