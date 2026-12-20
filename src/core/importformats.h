// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file importformats.h
 * @brief The one place that says which file extensions take which import route.
 *
 * Four routes exist: a static model (ModelImportService: `.obj`), a Gaussian splat scene
 * (SplatImportService: `.ply` / `.splat` / `.spz`), a native figure preset
 * (FigureImportService: `.duf` / `.dsf`), and a rigged character in an interchange format
 * (RiggedImportService: `.fbx`, `.glb` / `.gltf` / `.vrm`, `.usd` / `.usda` / `.usdc` /
 * `.usdz`), the last two sharing the "figure" entry points (ViewportWidget::importFigure, the
 * Asset Manager's importFigureRequested, the command line). The File → Import dialogs' filters,
 * the Asset Manager's double-click, the command line and the viewport's dispatch all read
 * these, so a new format is added here once. Each family's extensions are listed ONCE — the
 * `…Extensions()` functions — and both the `is…File()` tests and the dialogs' filters
 * (dialogFilter) are made from those lists. WHICH ROUTE A FILE TAKES is routeOf(): one answer
 * for every caller that has a path and must decide (a route decided again at each call site
 * was a rule in five places).
 */

#ifndef IMPORTFORMATS_H
#define IMPORTFORMATS_H

#include <QFileInfo>
#include <QString>
#include <QStringList>

namespace pose::ImportFormats {

/// True when @p path ends in one of @p extensions (lowercase, with the dot), whatever its case.
inline bool hasExtension(const QString& path, const QStringList& extensions) {
    for (const QString& ext : extensions) {
        if (path.endsWith(ext, Qt::CaseInsensitive)) {
            return true;
        }
    }
    return false;
}

/// The name patterns of @p extensions, as a directory listing or a file dialog takes them:
/// {".glb", ".gltf"} -> {"*.glb", "*.gltf"}.
inline QStringList namePatterns(const QStringList& extensions) {
    QStringList patterns;
    for (const QString& ext : extensions) {
        patterns << QLatin1Char('*') + ext;
    }
    return patterns;
}

/// A file dialog's filter for @p extensions under the name @p name:
/// ("glTF Files", {".glb", ".gltf"}) -> "glTF Files (*.glb *.gltf)".
inline QString dialogFilter(const QString& name, const QStringList& extensions) {
    return QStringLiteral("%1 (%2)").arg(name, namePatterns(extensions).join(QLatin1Char(' ')));
}

/// A static model file: Wavefront OBJ.
inline const QStringList& modelExtensions() {
    static const QStringList kExtensions = {QStringLiteral(".obj")};
    return kExtensions;
}
inline bool isModelFile(const QString& path) {
    return hasExtension(path, modelExtensions());
}

/// A native figure preset or data file (`.duf` / `.dsf`).
inline const QStringList& nativeFigureExtensions() {
    static const QStringList kExtensions = {QStringLiteral(".duf"), QStringLiteral(".dsf")};
    return kExtensions;
}
inline bool isNativeFigureFile(const QString& path) {
    return hasExtension(path, nativeFigureExtensions());
}

/// FBX (`.fbx`): among the rigged formats the one with no test of its own — the rigged import
/// service takes whatever is neither glTF nor USD for it.
inline const QStringList& fbxExtensions() {
    static const QStringList kExtensions = {QStringLiteral(".fbx")};
    return kExtensions;
}

/// glTF, binary or JSON (`.glb` / `.gltf`) …
inline const QStringList& gltfExtensions() {
    static const QStringList kExtensions = {QStringLiteral(".glb"), QStringLiteral(".gltf")};
    return kExtensions;
}
/// … and a VRM avatar (`.vrm`): a GLB with a humanoid map, read by the glTF reader.
inline const QStringList& vrmExtensions() {
    static const QStringList kExtensions = {QStringLiteral(".vrm")};
    return kExtensions;
}
/// What the glTF reader reads: glTF itself, or a VRM avatar.
inline bool isGltfFile(const QString& path) {
    return hasExtension(path, gltfExtensions()) || hasExtension(path, vrmExtensions());
}

/// USD in any of its encodings (`.usd` / `.usda` / `.usdc`) or a USDZ package.
inline const QStringList& usdExtensions() {
    static const QStringList kExtensions = {QStringLiteral(".usd"), QStringLiteral(".usda"),
                                            QStringLiteral(".usdc"), QStringLiteral(".usdz")};
    return kExtensions;
}
inline bool isUsdFile(const QString& path) {
    return hasExtension(path, usdExtensions());
}

/// The extensions of the rigged-character interchange formats, lowercase with the dot.
inline const QStringList& riggedExtensions() {
    static const QStringList kExtensions = fbxExtensions() + gltfExtensions() + vrmExtensions() + usdExtensions();
    return kExtensions;
}

/// A rigged character (or a plain mesh) in an interchange format: FBX, glTF / GLB / VRM, USD.
inline bool isRiggedFile(const QString& path) {
    return hasExtension(path, riggedExtensions());
}

/// A Gaussian splat scene: the trained `.ply`, the compact `.splat` or the compressed `.spz`
/// (SplatImportService).
inline const QStringList& splatExtensions() {
    static const QStringList kExtensions = {QStringLiteral(".ply"), QStringLiteral(".splat"), QStringLiteral(".spz")};
    return kExtensions;
}
inline bool isSplatFile(const QString& path) {
    return hasExtension(path, splatExtensions());
}

/// The extension of a saved material (scene/materialfile.h), lowercase with its dot.
inline QString materialFileExtension() {
    return QStringLiteral(".psm");
}

/// A saved material (`.psm`): not imported — APPLIED to the zone the Materials tab shows.
inline bool isMaterialFile(const QString& path) {
    return path.endsWith(materialFileExtension(), Qt::CaseInsensitive);
}

/// A MaterialX document (`.mtlx`): its materials are read (scene/materialxfile.h) and one is
/// APPLIED to the zone the Materials tab shows, as a saved material is.
inline bool isMaterialXFile(const QString& path) {
    return path.endsWith(QStringLiteral(".mtlx"), Qt::CaseInsensitive);
}

/// A file that is applied to a zone and not imported: a saved material or a MaterialX document.
inline bool isAppliedMaterialFile(const QString& path) {
    return isMaterialFile(path) || isMaterialXFile(path);
}

/// Anything the figure route imports: a native figure or a rigged interchange file.
inline bool isFigureRouteFile(const QString& path) {
    return isNativeFigureFile(path) || isRiggedFile(path);
}

// THREE KINDS OF FILE POSESTUDIO OPENS THAT ARE NO IMPORT — a pose, a project, a lighting
// panorama. The File menu and the Environment tab open them from their dialogs, a library tab
// from its grid, the command line by name; routeOf() below does not decide them (each caller
// has its own entry point for them), but what they ARE is said here like every other kind.

/// A saved pose (`.pose`, scene/posefile.h): applied to the figure being posed.
inline bool isPoseFile(const QString& path) {
    return path.endsWith(QStringLiteral(".pose"), Qt::CaseInsensitive);
}

/// A project (`.pss`, scene/projectfile.h): the whole scene, opened as File -> Open opens it.
inline bool isProjectFile(const QString& path) {
    return path.endsWith(QStringLiteral(".pss"), Qt::CaseInsensitive);
}

/// A lighting panorama: Radiance `.hdr` or OpenEXR `.exr` (viewport/environmentsource.h decodes
/// both) — what the HDRI menu lists and the Environment tab lights the scene with.
inline const QStringList& panoramaExtensions() {
    static const QStringList kExtensions = {QStringLiteral(".hdr"), QStringLiteral(".exr")};
    return kExtensions;
}
inline bool isPanoramaFile(const QString& path) {
    return hasExtension(path, panoramaExtensions());
}

/// A picture the Environment tab can show as the IMAGE BACKDROP behind the scene (2026-12-11):
/// what the Picture row's file dialog offers and the decode reads (QImageReader — WebP and TIFF through Qt's
/// image-format plugins, which a package ships beside the application).
inline const QStringList& backdropImageExtensions() {
    static const QStringList kExtensions = {QStringLiteral(".jpg"),  QStringLiteral(".jpeg"), QStringLiteral(".png"),
                                            QStringLiteral(".webp"), QStringLiteral(".bmp"),  QStringLiteral(".tif"),
                                            QStringLiteral(".tiff")};
    return kExtensions;
}
inline bool isBackdropImageFile(const QString& path) {
    return hasExtension(path, backdropImageExtensions());
}

/// @p path as an import works with it: ABSOLUTE. A path given relative to the working directory
/// (`PoseStudio.exe hero.fbx`, run from the file's own folder) is made absolute against it; one
/// that is absolute already comes back exactly as it was written. Three things depend on it: the
/// readers look for a model's textures beside it and under its folder (a path with no folder
/// part has none to look in); the model's source path is what a project file stores (a relative
/// one opens only from the directory it was saved in); and a glTF's buffer URIs are joined to
/// the model's folder by the parser, which with no folder opens them as the FILE wrote them.
inline QString absolutePath(const QString& path) {
    if (path.isEmpty()) {
        return path;
    }
    const QFileInfo info(path);
    return info.isRelative() ? info.absoluteFilePath() : path;
}

/// What a file is to the application, by its extension: the entry point that takes it.
enum class Route {
    None,     ///< Nothing PoseStudio imports or applies.
    Model,    ///< A static model (ViewportWidget::importObj -> ModelImportService).
    Splat,    ///< A Gaussian splat scene (importSplat -> SplatImportService).
    Figure,   ///< A native figure or a rigged interchange file (importFigure; the viewport then
              ///  takes the rigged or the native service by isRiggedFile).
    Material, ///< A saved material or a MaterialX document: applied to a zone, not imported.
};

/// The route @p path takes. The extension lists above are disjoint, so the order of the tests
/// says nothing. NOT decided here, because an extension cannot say it: a `.duf` that is a shader
/// preset and no figure (the Asset Manager asks the file itself first), a content-library script,
/// a `.pose` or a `.pss` — each caller's own.
inline Route routeOf(const QString& path) {
    if (isModelFile(path)) {
        return Route::Model;
    }
    if (isSplatFile(path)) {
        return Route::Splat;
    }
    if (isFigureRouteFile(path)) {
        return Route::Figure;
    }
    if (isAppliedMaterialFile(path)) {
        return Route::Material;
    }
    return Route::None;
}

} // namespace pose::ImportFormats

#endif // IMPORTFORMATS_H
