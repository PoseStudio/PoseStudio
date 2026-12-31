// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file figureimportservice.cpp
 * @brief Implementation of FigureImportService. See figureimportservice.h.
 */

#include "figureimportservice.h"

#include "modeldata.h"
#include "importprogress.h"     // importDialogParent: the window an import's boxes go over
#include "modelimportservice.h" // ImportProgress + uploadModelData (shared with the model path)
#include "import/figure/figuredata.h"
#include "import/figure/figureimporter.h"
#include "import/figure/figuremodel.h" // toModelData: units, materials, the figure on the floor
#include "rendering/vulkanrenderer.h"
#include "ikrig.h"
#include "scene/model.h"
#include "scene/modelhair.h" // findHairRopes: a fitted hairstyle's braids
#include "scene/scene.h"

#include "errorreporter.h"      // a figure import that failed for no reason of the user's is reported (diagnostics/)
#include "figurecontentroots.h" // the content folders the user has located (core/)
#include "runmode.h"            // RunMode::scripted: no dialogs in a scripted run
#include "materialpresetfile.h" // isMaterialPresetFile: the failure message of a preset of materials
#include "shaderpresetfile.h"   // isShaderPresetFile: the failure message of a preset that is a material

#include <QDebug>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QPushButton>
#include <QStringList>
#include <QWidget>

#include <cmath>
#include <exception>
#include <string>
#include <utility>
#include <vector>

namespace pose {

namespace {

// The content root the imported file itself lies under — the first ancestor directory that
// contains a "data" folder (the anchor every "/data/..." and "/Runtime/..." URI resolves against)
// — as a list of none or one. The walk is the importer's own (FigureImporter::contentRootOf), so
// the application and the headless check tool cannot disagree about where a library begins.
// Empty when there is none (the importer then cannot resolve the base geometry, unless a
// configured root does: see below).
std::vector<std::string> detectContentRoots(const QString& path) {
    const std::string root = FigureImporter::contentRootOf(path.toStdString());
    return root.empty() ? std::vector<std::string>{} : std::vector<std::string>{root};
}

// --- Content-root resolution ---------------------------------------------------------------------
//
// A figure preset references its geometry/morphs/skin/UVs by root-relative URI ("/data/...#id"),
// resolved against a content root (a folder directly containing "data/"). detectContentRoots
// above finds that root by walking up from the imported file — which works for a self-contained
// library, but fails when the browsed folder holds only presets and the "data/" library lives
// elsewhere (a common content layout). To cover that, we also let the user configure/point at their
// content root(s) — FigureContentRoots (core/), the one reader and writer of that preference;
// those are unioned with the auto-detected one. A folder the "Locate Content Folder…" prompt
// returns is stored there once an import has succeeded with it (see importInto).

// The ordered candidate roots for a given file: the auto-detected co-located root first (most
// authoritative for a self-contained library), then the user-configured roots. Each folder ONCE
// (FigureContentRoots::sameFolder): the detected root is spelled as the file system spells it
// (backslashes on Windows) and a configured one cleaned (forward slashes) — compared as strings
// the same folder was listed twice, and every reference that resolves nowhere walked it twice.
std::vector<std::string> buildContentRoots(const QString& path, const std::vector<std::string>& wearables = {}) {
    std::vector<std::string> roots = detectContentRoots(path);
    const auto add = [&roots](const QString& folder) {
        bool listed = false;
        for (const std::string& root : roots) {
            listed = listed || FigureContentRoots::sameFolder(QString::fromStdString(root), folder);
        }
        if (!listed) {
            roots.push_back(folder.toStdString());
        }
    };
    for (const QString& configured : FigureContentRoots::configured()) {
        add(configured);
    }
    // … and the library each WEARABLE being fitted onto the figure lies in (a hair from another
    // library than the character's), after the configured ones.
    for (const std::string& wearable : wearables) {
        for (const std::string& root : detectContentRoots(QString::fromStdString(wearable))) {
            add(QString::fromStdString(root));
        }
    }
    return roots;
}

// (The window the service's boxes stand over is importDialogParent() — importprogress.h, the
// rule every import service's boxes share: the active window, or the application's main window
// while nothing is active, which is the case right after the import's progress dialog closed.)

// Interactive recovery: explain that the figure's "data" folder wasn't found and offer to browse
// for it. Returns the chosen folder, or empty if the user declined. The folder is NOT stored
// here: the caller tries the import with it and remembers it only when that import succeeds.
QString promptLocateContentFolder(const QString& path) {
    QMessageBox box(importDialogParent());
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(QObject::tr("Content Folder Needed"));
    box.setText(QObject::tr("PoseStudio couldn't find the geometry and morph data for:\n%1")
                    .arg(QFileInfo(path).fileName()));
    box.setInformativeText(
        QObject::tr("The folder you imported from contains the figure's presets but not its \"data\" folder "
                    "(where the mesh, skeleton, morphs and skin weights live).\n\n"
                    "Point PoseStudio at the figure's content folder — the folder that directly contains the "
                    "\"data\" folder — and it will be remembered for future imports once this one succeeds."));
    QPushButton* locateBtn =
        box.addButton(QObject::tr("Locate Content Folder…"), QMessageBox::AcceptRole);
    box.addButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() != locateBtn) {
        return QString();
    }

    // Browse starting near the imported file (the library root is often an ancestor of the presets).
    const QString dir = QFileDialog::getExistingDirectory(
        importDialogParent(),
        QObject::tr("Select the Content Folder (the one containing \"data\")"),
        QFileInfo(path).absolutePath());
    if (dir.isEmpty()) {
        return QString();
    }
    if (!QDir(dir).exists(QStringLiteral("data"))) {
        // Not fatal — try it anyway, but warn so a still-failing retry isn't a mystery.
        QMessageBox::information(
            importDialogParent(), QObject::tr("No \"data\" Folder"),
            QObject::tr("The selected folder doesn't directly contain a \"data\" folder, so the "
                        "figure's geometry may still not be found. It is tried for this import, and "
                        "remembered only if the import succeeds — pick the folder that directly "
                        "contains \"data\" if it fails."));
    }
    return dir;
}

// Final failure message, phrased to match the actual cause.
void showImportFailureMessage(const QString& path, const QString& detail, bool notAFigure,
                              bool missingContent) {
    QString body;
    if (isMaterialPresetFile(path.toStdString())) {
        body = QObject::tr("\"%1\" is a material preset: the materials of an object's surfaces, not a figure.\n\nImport the object "
                           "it is for first, then import the preset - or double-click it in a library.")
                   .arg(QFileInfo(path).fileName());
    } else if (isShaderPresetFile(path.toStdString())) {
        body = QObject::tr("\"%1\" is a shader preset: a material, not a figure.\n\nTo use it, select an object, open the "
                           "Materials tab and choose Import - or double-click the preset in a library.")
                   .arg(QFileInfo(path).fileName());
    } else if (notAFigure) {
        body = QObject::tr("Could not import a character figure from:\n%1\n\nThis file may be a "
                           "pose, material, or other preset rather than a figure.\n\nDetails: %2")
            .arg(QFileInfo(path).fileName(), detail);
    } else if (missingContent) {
        body = QObject::tr("Could not import a character figure from:\n%1\n\nThe figure's geometry "
                           "and morph data (its \"data\" folder) couldn't be found. Import again "
                           "and choose \"Locate Content Folder…\" to point PoseStudio at the folder "
                           "that contains \"data\".\n\nDetails: %2")
            .arg(QFileInfo(path).fileName(), detail);
    } else {
        body = QObject::tr("Could not import a character figure from:\n%1\n\nDetails: %2")
            .arg(QFileInfo(path).fileName(), detail);
        // (The one branch that is the importer's failure and not the file's kind or a folder the
        // user has yet to point to: reported — what the reader said, never the file's name.)
        ErrorReporter::report(ErrorReporter::Kind::Failure, QStringLiteral("import.figure"),
                              detail.section(QLatin1Char('\n'), 0, 0), detail);
    }
    QMessageBox::warning(importDialogParent(), QObject::tr("Import Failed"), body);
}

// What became of the character's dialed shape, in the log: the morphs that were applied, and — a
// warning — the ones that could not be, each with its reason (its file is not under any content
// folder; its file does not define it; it was made for another geometry). A character that comes
// out as the base figure, or with a base head on her own body, then says which file is missing.
void logShape(const ShapeReport& shape) {
    constexpr int kListed = 12;
    if (!shape.applied.empty()) {
        QStringList names;
        for (const ShapeReport::Morph& morph : shape.applied) {
            if (names.size() == kListed) {
                names << QStringLiteral("and %1 more").arg(static_cast<int>(shape.applied.size()) - kListed);
                break;
            }
            names << QStringLiteral("%1 %2").arg(QString::fromStdString(morph.id)).arg(morph.weight, 0, 'f', 2);
        }
        qInfo().noquote() << QStringLiteral("[figure] shape: %1 morphs applied (%2); %3 joints follow")
                                 .arg(shape.applied.size())
                                 .arg(names.join(QStringLiteral(", ")))
                                 .arg(shape.jointsMoved);
    }
    for (const std::string& missing : shape.missing) {
        qWarning().noquote() << "[figure] shape: NOT applied —" << QString::fromStdString(missing);
    }
    if (!shape.hidden.empty()) {
        // The parts the preset hides (a hairstyle's unused styles): left out, and said.
        QStringList parts;
        for (const ShapeReport::HiddenPart& part : shape.hidden) {
            parts << QStringLiteral("%1 (%2 polygons)").arg(QString::fromStdString(part.id)).arg(part.polygons);
        }
        qInfo().noquote() << QStringLiteral("[figure] parts the file hides, left out: %1").arg(parts.join(QStringLiteral(", ")));
    }
}

// One import attempt with a fixed set of content roots: roots -> FigureImporter::load ->
// toModelData (import/figure/figuremodel) -> the shared post-parse pipeline (ModelImportService::uploadModelData: texture
// decode, AO + tangents, GPU upload, timing log). Throws std::runtime_error on failure; drives
// the modal staged progress dialog when showProgress is set.
void runFigureImport(VulkanRenderer& renderer, const QString& path,
                     const std::vector<std::string>& roots, bool showProgress) {
    ImportProgress progress(showProgress, QObject::tr("Importing Figure"), QObject::tr("Reading figure…"));

    if (roots.empty()) {
        qWarning() << "[viewport] Figure import: no content root (a folder containing 'data') "
                      "auto-detected above"
                   << path << "and none configured";
    }

    FigureImporter importer;
    FigureData     figure = importer.load(path.toStdString(), roots);
    progress.parsed();
    logShape(figure.shape);

    // (Read before the geometry is moved out of the figure.)
    const int                      zonesOnOwnUvSet = figure.zonesOnOwnUvSet;
    const std::vector<std::string> skippedParts = std::move(figure.skipped);

    FigureModelReport modelReport;
    ModelData         data = toModelData(std::move(figure), &modelReport);
    if (modelReport.grounded) {
        const float lowest = modelReport.restedAboveFloor;
        qInfo("[figure] rests %.1f mm %s the floor as authored: put on it (mesh and skeleton together)",
              std::abs(lowest) * 1000.0f, lowest > 0.0f ? "above" : "below");
    }
    if (zonesOnOwnUvSet > 0) {
        qInfo("[figure] %d material zones read their maps through the UV set their material names, not the geometry's default",
              zonesOnOwnUvSet);
    }
    for (const std::string& skipped : skippedParts) {
        qWarning("[figure] left out: %s", skipped.c_str());
    }
    // (A suffix of the import's LOG line, not interface text: never translated.)
    const QString counts = QStringLiteral(", %1 zones, %2 pose correctives")
                               .arg(data.meshes.size())
                               .arg(data.correctives.size());
    ModelImportService::uploadModelData(renderer, data, progress, "figure ", path, counts);
}

} // namespace

bool FigureImportService::importInto(VulkanRenderer& renderer, const QString& path, bool showProgress) {
    // Candidate content roots: auto-detected from the file's location, plus any the user has
    // configured or located before — and, for the second attempt, the folder located just now.
    std::vector<std::string> roots = buildContentRoots(path);
    // A folder the user pointed at for THIS import. The second attempt looks under it too, and it
    // is remembered only once that attempt has succeeded: stored at once, as it used to be, a mis-click stayed
    // among the content folders for good (no page lists or removes them) and every later figure
    // import, script link and shader-preset lookup searched it.
    QString located;

    for (int attempt = 0; attempt < 2; ++attempt) {
        // What went wrong, and of which kind. The KIND is the importer's own statement
        // (FigureImportError), never read out of the message: a `.duf` that isn't a figure
        // (pose / material / light presets share the extension and all appear in the asset grid)
        // is NotAFigure; a real figure whose "data/" library isn't on any known root is
        // ContentNotFound — the recoverable case. Everything else (a file that cannot be read or
        // parsed, a malformed geometry) is neither, whatever folders were or were not found: a
        // content folder cannot mend it, so none is asked for.
        QString detail;
        bool    notAFigure = false;
        bool    missingContent = false;
        try {
            runFigureImport(renderer, path, roots, showProgress); // throws on failure
            if (!located.isEmpty()) {
                FigureContentRoots::add(located); // it has proven itself: remembered for future imports
            }
            return true;
        } catch (const FigureImportError& e) {
            detail = QString::fromUtf8(e.what());
            notAFigure = e.kind() == FigureImportError::Kind::NotAFigure;
            missingContent = e.kind() == FigureImportError::Kind::ContentNotFound;
        } catch (const std::exception& e) {
            detail = QString::fromUtf8(e.what());
        }
        // (The import's progress dialog lived inside runFigureImport: it is gone by here.)
        qWarning() << "[viewport] Figure import failed:" << path << "-" << qUtf8Printable(detail);
        // No dialog for the startup / command-line drain (a modal box's event loop could
        // re-enter the expose path it is called from), and none in a SCRIPTED run: nobody is
        // there to answer "Locate Content Folder…", and the box — raised over a window that
        // opened behind the user's other windows — held the script until someone found it
        // (a scripted `openproject` imports interactively). The log line above is the report.
        if (!showProgress || RunMode::scripted()) {
            return false;
        }

        if (missingContent && attempt == 0) {
            located = promptLocateContentFolder(path);
            if (!located.isEmpty()) {
                // The located folder joins this attempt's roots (unless it is one of them already,
                // spelled another way), then retry.
                bool listed = false;
                for (const std::string& root : roots) {
                    listed = listed || FigureContentRoots::sameFolder(QString::fromStdString(root), located);
                }
                if (!listed) {
                    roots.push_back(QDir::cleanPath(located).toStdString());
                }
                continue;
            }
            // User declined — fall through to the explanatory message below.
        }
        showImportFailureMessage(path, detail, notAFigure, missingContent);
        return false;
    }
    return false;
}

bool FigureImportService::attachInto(VulkanRenderer& renderer, const QString& path, int figureIndex,
                                     bool showProgress, QString* failure) {
    const Model* figure =
        figureIndex >= 0 ? renderer.scene().modelAt(static_cast<std::size_t>(figureIndex)) : nullptr;
    if (figure == nullptr || !figure->fitBasis()) {
        if (failure != nullptr) {
            *failure = QObject::tr("The figure keeps nothing a wearable can be fitted onto.");
        }
        return false;
    }
    // The roots the figure's own references resolved against (her library, the configured ones)
    // and then the wearable's own library: a hair from another library than the character's.
    const std::vector<std::string> roots =
        buildContentRoots(QString::fromStdString(figure->sourcePath()), {path.toStdString()});
    // (Held: the figure's model stays where it is while this one is added.)
    const std::shared_ptr<const FigureFitBasis> basis = figure->fitBasis();
    try {
        ImportProgress progress(showProgress, QObject::tr("Fitting Hair"), QObject::tr("Reading the hair…"));
        FigureImporter importer;
        FigureData     wearable = importer.loadWearable(path.toStdString(), roots, *basis);
        progress.parsed();
        if (!wearable.shape.hidden.empty()) {
            QStringList parts;
            for (const ShapeReport::HiddenPart& part : wearable.shape.hidden) {
                parts << QStringLiteral("%1 (%2 polygons)").arg(QString::fromStdString(part.id)).arg(part.polygons);
            }
            qInfo().noquote() << QStringLiteral("[figure] parts the wearable's file hides, left out: %1")
                                     .arg(parts.join(QStringLiteral(", ")));
        }
        for (const std::string& skipped : wearable.skipped) {
            qWarning("[figure] left out of the wearable: %s", skipped.c_str());
        }
        ModelData data = toModelData(std::move(wearable), nullptr, basis.get());
        // A BRAID's chain of bones is a rope the braid hangs from (scene/modelhair.h): found now,
        // before the cards are rounded and the model made. (Her bones come first, in her order.)
        const IkRig* rig = figure->armature().ikRig();
        findHairRopes(data, basis->bones.size(), rig != nullptr ? rig->sizeScale() : 1.0f);
        // (A suffix of the import's LOG line, not interface text: never translated.)
        const QString counts = QStringLiteral(", %1 zones, fitted onto model %2").arg(data.meshes.size()).arg(figureIndex);
        ModelImportService::uploadModelData(renderer, data, progress, "hair ", path, counts, figureIndex);
    } catch (const std::exception& e) {
        qWarning() << "[viewport] Wearable not fitted:" << path << "-" << e.what();
        if (failure != nullptr) {
            *failure = QString::fromUtf8(e.what());
        }
        return false;
    }
    return true;
}

} // namespace pose
