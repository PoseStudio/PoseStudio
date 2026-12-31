// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanwindow_create.cpp
 * @brief VulkanWindow's side of the CREATE menu's objects that are MADE, not imported: the
 *        primitives (scene/primitives.h: a cube, a sphere, a cyclorama …) and the null (a place
 *        with nothing to draw), and the scripted tests' `create` command. (A TU of VulkanWindow —
 *        see vulkanwindow.h for the class and its other TUs. The Create menu's camera and lights
 *        are the Camera and Lights tabs' own: addCamera, addLight.)
 *
 * A MADE OBJECT IS A MODEL LIKE ANY OTHER. A primitive is a ModelData the code makes
 * (makePrimitive) and hands to the import's own second half (ModelImportService::uploadModelData:
 * the occlusion bake, the tangents, the upload), so it is drawn, lit, shaded, picked, given a
 * material and rendered as an imported object is. A null is a Model with nothing in it but its
 * transform (Model::NullObject). Both are STATIC models: the Properties tab's Transform group places,
 * turns and scales them, the Scene panel lists them, Delete removes them.
 *
 * WHAT A PROJECT REMEMBERS OF ONE is its SOURCE — "primitive:<key>" or "null:" in place of a
 * file's path (primitives.h: primitiveSource, kNullSource, isGeneratedSource) — with its
 * transform, its name and its material edits, as for any model. Opening the project makes the
 * object again from that source (createFromSource), and no file is looked for.
 *
 * WHERE A NEW ONE STANDS: at the origin, on the floor, whatever stands there already — where
 * the Home view looks, so what was just made is in the picture, selected and outlined; the
 * Properties tab's Transform rows move it from there. (Put BESIDE what the scene holds, as it was for an
 * hour, a cube made next to a figure with her arms out stood 1.6 m to the side: outside a
 * narrow viewport's picture, and "Create -> Cube" seemed to do nothing.)
 *
 * NOT UNDOABLE, as an import is not (the undo stack holds poses and settings, not models): a
 * made object is removed by Delete.
 */

#include "vulkanwindow.h"

#include "ikscript.h" // the scripted test's failure count
#include "importprogress.h"
#include "model.h"
#include "modeldata.h"
#include "modelimportservice.h"
#include "primitives.h"
#include "scene.h"
#include "vulkanrenderer.h"
#include "vulkanwindow_script_detail.h"

#include <QDebug>

#include <exception>
#include <string>

namespace pose {

std::string VulkanWindow::uniqueModelName(const std::string& base) const {
    const auto taken = [this](const std::string& name) {
        if (!m_renderer) {
            return false;
        }
        const Scene& live = scene();
        for (std::size_t i = 0; i < live.modelCount(); ++i) {
            if (live.modelAt(i)->displayName() == name) {
                return true;
            }
        }
        return false;
    };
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

int VulkanWindow::createFromSource(const std::string& source) {
    if (!m_renderer || m_deviceFailed) {
        return -1;
    }
    const std::size_t before = scene().modelCount();
    try {
        if (source == kNullSource) {
            // (The device is not touched: a null has no buffers.)
            m_renderer->addNullModel();
            scene().modelAt(scene().modelCount() - 1)->setSourcePath(source);
        } else {
            PrimitiveKind kind = PrimitiveKind::Cube;
            if (!primitiveFromSource(source, kind)) {
                qWarning().noquote() << "[create] not an object this version can make:" << QString::fromStdString(source);
                return -1;
            }
            ModelData data = makePrimitive(kind);
            // (No dialog: a primitive is made in milliseconds. The clock is the log line's.)
            ImportProgress progress(false, QString(), QString());
            progress.parsed();
            ModelImportService::uploadModelData(*m_renderer, data, progress, "primitive ", QString::fromStdString(source));
        }
    } catch (const std::exception& e) {
        qWarning().noquote() << "[create]" << QString::fromStdString(source) << "could not be made:" << e.what();
        return -1;
    }
    return scene().modelCount() > before ? static_cast<int>(scene().modelCount()) - 1 : -1;
}

int VulkanWindow::createObject(const std::string& source, const std::string& baseName) {
    if (!m_renderer || m_deviceFailed || dragInFlight()) {
        // (A posing drag owns the selection until its release, as for a new light.)
        return -1;
    }
    closeSettlingEdits();
    const std::string name = uniqueModelName(baseName);
    const int         index = createFromSource(source);
    if (index < 0) {
        return -1;
    }
    scene().modelOrNull(index)->setDisplayName(name);
    syncOutlineModels(); // (filed last in the first collection, shown)
    scene().setSelectedModel(index);
    markProjectDirty(); // a new object is a document change
    requestUpdate();
    qInfo().noquote() << "[create]" << QString::fromStdString(name) << "made";
    return index;
}

int VulkanWindow::createPrimitive(PrimitiveKind kind) {
    return createObject(primitiveSource(kind), primitiveName(kind));
}

int VulkanWindow::createNull() {
    return createObject(kNullSource, "Null");
}

// ---- the scripted tests ---------------------------------------------------------------------------

void VulkanWindow::scriptCreate(const QStringList& w) {
    // create <cube|wedge|sphere|cylinder|cone|torus|capsule|plane|cyclorama1|cyclorama2|null>:
    // what the Create menu's entry of that name does (a camera and a light are `camera add` and
    // `lamp add`).
    const std::string key = w.value(1).toLower().toStdString();
    int               index = -1;
    PrimitiveKind     kind = PrimitiveKind::Cube;
    if (key == "null") {
        index = createNull();
    } else if (primitiveFromKey(key, kind)) {
        index = createPrimitive(kind);
    } else {
        scriptdetail::say("[ikscript]   create: FAILED - '%s' is nothing the Create menu makes\n", key.c_str());
        ++m_script->failures;
        return;
    }
    if (index < 0) {
        scriptdetail::say("[ikscript]   create: FAILED - %s was not made\n", key.c_str());
        ++m_script->failures;
        return;
    }
    scriptdetail::say("[ikscript]   create: %s is model %d\n", scene().modelAt(static_cast<std::size_t>(index))->displayName().c_str(), index);
}

} // namespace pose
