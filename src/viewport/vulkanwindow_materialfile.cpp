// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanwindow_materialfile.cpp
 * @brief VulkanWindow's side of a MATERIAL AS A FILE: the selected zone's material written to a
 *        `.psm` file (scene/materialfile.h), the picture of it on a ball that becomes the file's
 *        icon, and a material file put on the selected zone — a saved `.psm`, a material of a
 *        MaterialX document (`.mtlx`), or a content library's shader preset (`.duf`). (A
 *        MATERIAL preset — an object's surfaces, all at once — is handed on to
 *        vulkanwindow_materialpreset.cpp.)
 *        (A TU of VulkanWindow — see vulkanwindow.h for the class and its other TUs.)
 *
 * SAVING (saveMaterialFile) writes the zone's values and, for every slot that holds a map, the
 * map's file — by THE STANDARD of assets/assetstore.h: an asset's textures lie in a `.textures`
 * folder beside it and are named by paths relative to it, so the material's folder is all the
 * material needs. A map that already lies beside the material (or in its folder's store) is
 * named where it is; any other file is COPIED into `.textures/<material>/`, unless the same
 * bytes are in the store already; an image that has no file of its own — one that lives inside
 * the model's file (a GLB's), or ONE CHANNEL of a packed map (a glTF roughness in the green of
 * its metallic-roughness image: a chosen file is read from its red) — is WRITTEN there as a
 * PNG. Told not to copy (Preferences > Assets), the save names each file where it is — relative
 * if in or under the material's folder, else absolute — and leaves an image without a file out;
 * a map that is one channel of a packed file, or its file read inverted, is still written out
 * (there is no file that could be named for it: no material file holds a channel or an
 * inversion mark). The material's own file is opened before any texture is copied or written,
 * so a save that cannot write it leaves nothing behind in the store.
 * Overlays are an object's, not a surface's, and are never saved.
 *
 * THE ICON (renderMaterialIcon) is the material on a ball under a FIXED light — the ICON STUDIO
 * of scene/materialball.h, a room made for what a ball should show, never the scene's light nor
 * a panorama of the user's library — so every icon of a library is lit alike. Where there is a
 * render engine the ball is path traced through the same capture a render of the scene uses
 * (captureZoneMaterial: the same values and maps), with nothing behind it; where there is none,
 * materialball.h's built-in shader draws a plainer one. Either way the result is a square
 * picture with a transparent background.
 *
 * APPLYING (applyMaterialFile) is one undoable material edit on the zone the Materials tab
 * shows, in three steps. (1) THE FILE IS READ as the document a saved material gives, by one of
 * three readers: a `.psm` as it was written (readSavedMaterial); one material of a MATERIALX
 * document (readMaterialXAsDocument, scene/materialxfile.h: a map read from the green, blue or
 * alpha of a packed image carries the channel in its source, `?channel=g`); a content library's
 * SHADER PRESET (readPresetAsDocument, scene/shaderpresetfile.h: its maps found under the
 * content roots, a glossiness map carried as a roughness map read inverted, `?inverted` — and a
 * PARTIAL preset, one that names only part of a surface, read onto the zone's own material).
 * (2) THE MAPS ARE FOUND (resolveMaps): a map that is not where the file says is LOOKED FOR
 * (AssetStore::TextureResolver) by its name beside the material, in its store, and through the
 * library the material lies in. (3) THE EDIT: every slot becomes what the file says — a slot
 * the file does not list is emptied, the file being the whole surface, except under a partial
 * preset, which leaves the slots it does not name — then the values. The zone's overlays and
 * its smoothing stay. The slots change as one batch (applySlotSources), so a packed binding is
 * made once for all of its slots and a packed file decoded once.
 *
 * The scripted in-app test's `savematerial` and `applymaterial` are at the end of the file
 * (the rule of vulkanwindow.h: a feature's script commands live beside what they drive).
 */

#include "vulkanwindow.h"

#include "assetstore.h"
#include "environment.h"
#include "environmentsource.h" // loadEnvironmentImage (the POSESTUDIO_MATERIAL_ICON_HDRI lever)
#include "ikscript.h"
#include "importformats.h"
#include "librarypaths.h"
#include "lightingsettings.h"
#include "materialball.h"
#include "materialfile.h"
#include "materialparams.h"
#include "materialpresetfile.h" // isMaterialPresetFile: a .duf of an object's surfaces goes elsewhere
#include "materialxfile.h"
#include "shaderpresetfile.h"
#include "texturedecode.h" // raiseImageAllocationLimit
#include "uriresolver.h" // a shader preset's maps: content-root-relative URIs
#include "figureutils.h" // urlDecode
#include "figurecontentroots.h"
#include "colorcurves.h"
#include "assetlibraries.h"
#include "preferencesmanager.h"
#include "constants.h"
#include "model.h"
#include "renderexport.h"
#include "rendersession.h"
#include "rendersnapshot.h"
#include "scene.h"
#include "vulkanrenderer.h"
#include "vulkanwindow_script_detail.h" // say: the scripted `savematerial` / `applymaterial` write to the run's log

#include <QBuffer>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QSaveFile>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace pose {

namespace {

/// The ball: half a metre across at the origin, seen through a long lens (a short one bulges a
/// ball's reflections toward its rim).
constexpr float kBallRadius = 0.25f;
constexpr float kBallFovDeg = 18.0f;
/// The engine renders the icon at this many times its size and it is scaled down: cleaner
/// edges than the samples alone give, and an even size for the engine whatever the icon's.
constexpr int kIconSupersample = 2;
constexpr int kIconSamples = 192;
constexpr bool kIconDenoise = true;
/// A render that has not ended by now is given up on (the built-in shader then draws the icon).
constexpr int kIconTimeoutMs = 120000;

/// Whether two paths name ONE FILE, by the file system's own rule: names that differ only by
/// case are one file on Windows and on macOS's default volumes, and two files on Linux — the
/// rule the asset store states for its own comparisons (assets/assetstore_detail.h, kFileCase:
/// private to that module, hence said again here). Compared without case everywhere, as it was,
/// a material naming `wood.png` put on a zone that holds `Wood.png` changed nothing on Linux.
bool samePath(const QString& a, const QString& b) {
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    const Qt::CaseSensitivity fileCase = Qt::CaseInsensitive;
#else
    const Qt::CaseSensitivity fileCase = Qt::CaseSensitive;
#endif
    return QDir::cleanPath(a).compare(QDir::cleanPath(b), fileCase) == 0;
}

/// A slot's decoded image as the bytes of a PNG file, for a map that has no file of its own to
/// be saved with a material: the VALUE channel alone, as gray, where the slot reads one channel
/// of a packed image (a file chosen for a slot is read from its red); else the image as it is —
/// without its alpha where that is opaque throughout.
QByteArray slotImageAsPng(const DecodedImage& image, int channel) {
    const int width = static_cast<int>(image.width);
    const int height = static_cast<int>(image.height);
    if (width <= 0 || height <= 0 || image.pixels.size() < static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u) {
        return {};
    }
    QImage out;
    if (channel > 0 && channel < 4) {
        out = QImage(width, height, QImage::Format_Grayscale8);
        for (int y = 0; y < height; ++y) {
            const uint8_t* source = &image.pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) * 4u];
            uchar*         row = out.scanLine(y);
            for (int x = 0; x < width; ++x) {
                row[x] = source[static_cast<std::size_t>(x) * 4u + static_cast<std::size_t>(channel)];
            }
        }
    } else {
        bool opaque = true;
        for (std::size_t i = 3; i < image.pixels.size() && opaque; i += 4) {
            opaque = image.pixels[i] == 255;
        }
        const QImage rgba(image.pixels.data(), width, height, width * 4, QImage::Format_RGBA8888);
        out = opaque ? rgba.convertToFormat(QImage::Format_RGB888) : rgba.copy();
    }
    QByteArray bytes;
    QBuffer    buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    return out.save(&buffer, "PNG") ? bytes : QByteArray();
}

} // namespace

VulkanWindow::IconEnvironment VulkanWindow::iconEnvironment() {
    IconEnvironment light;
    EnvironmentImage studio;
    // (The lever the studio was designed with: POSESTUDIO_MATERIAL_ICON_HDRI=<panorama> lights
    // the icons of a run with that file INSTEAD, as it is — its own radiances, not normalized —
    // under the same dials. A studio drawn by a script is looked at on real balls that way
    // before its numbers go into makeIconStudio; and a photographed room shows what it does to
    // a mirror ball.)
    static const QString lever = qEnvironmentVariable("POSESTUDIO_MATERIAL_ICON_HDRI");
    if (!lever.isEmpty()) {
        if (std::optional<EnvironmentImage> loaded = loadEnvironmentImage(lever.toStdString());
            loaded && loaded->width > 0 && loaded->height > 0) {
            studio = std::move(*loaded);
        } else {
            qWarning().noquote() << "[materials] POSESTUDIO_MATERIAL_ICON_HDRI could not be read:" << lever;
        }
    }
    if (studio.pixels.empty()) {
        studio = makeIconStudio();
    }
    light.width = studio.width;
    light.height = studio.height;
    light.pixels = std::make_shared<const std::vector<glm::vec3>>(std::move(studio.pixels));
    return light;
}

bool VulkanWindow::saveMaterialFile(const QString& path, bool copyTextures, QString* error, MaterialSaveReport* report) {
    const auto fail = [error](const QString& why) {
        if (error != nullptr) {
            *error = why;
        }
        return false;
    };
    MaterialSaveReport counts;
    if (report != nullptr) {
        *report = counts;
    }
    if (!m_renderer) {
        return fail(tr("The viewport is not ready yet."));
    }
    const MaterialView view = materialView();
    if (!view.valid || view.zone < 0) {
        return fail(tr("No object is selected. Click an object in the viewport first: the material the Materials tab shows is what is saved."));
    }

    const QFileInfo  file(path);
    const QDir       folder = file.absoluteDir();
    MaterialDocument doc;
    doc.name = file.completeBaseName().toStdString();
    doc.params = view.params;
    // The file as it is named when nothing is collected: by its relative path where it lies in
    // or under the material's own folder (the pair can be moved together), else where it is.
    const auto named = [&folder](const QString& onDisk) {
        const QString absolute = QFileInfo(onDisk).absoluteFilePath();
        const QString relative = folder.relativeFilePath(absolute);
        const bool    inside = !relative.startsWith(QLatin1String("..")) && QDir::isRelativePath(relative);
        return inside ? relative : absolute;
    };
    // THE FILE IS OPENED FIRST, before a texture is copied or written. A material that cannot be
    // saved — its file read-only, or held open by another program — is refused here, with
    // nothing put into the folder's texture store for it: nothing ever takes a texture out of
    // the store again (the note at the end), so what a save collected before it found that its
    // file could not be written stayed there for good, named by no material. (QSaveFile writes
    // a temporary file and keeps it only at commit(): written whole or not at all, and a failed
    // save leaves the old file.)
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) {
        return fail(tr("The file could not be written:\n%1").arg(out.errorString()));
    }
    AssetStore::TextureCollector collector(folder.absolutePath(), file.completeBaseName());
    for (int i = 0; i < kMaterialMapCount; ++i) {
        const std::size_t slot = static_cast<std::size_t>(i);
        if (view.params.maps[slot].source.empty()) {
            continue; // no map in this slot
        }
        const MaterialMap map = static_cast<MaterialMap>(i);
        const QString     onDisk = QString::fromStdString(view.mapPaths[slot]);
        const bool        hasFile = !onDisk.isEmpty() && QFileInfo(onDisk).isFile();
        // HOW THE SLOT READS ITS FILE: the channel its value is taken from (the slot's decoded
        // image), the channel its SOURCE names (a cutout from a color image's alpha) and whether
        // it reads the file inverted (a glossiness map in the Roughness slot). A file can stand
        // for the slot AS IT IS — be named, or copied — only where the slot reads it as a chosen
        // file is read: its red, not inverted. Any other slot's map is one channel of its file,
        // or the file turned over: it HAS no file of its own, and is written out as one —
        // whatever the save was told about copying. (Told not to copy, such a map used to be
        // named by its file like any other; no material file holds a channel or an inversion
        // mark, so the material came back with the glossiness map as its roughness — glossy
        // where it was matte — or a packed image's red where its green was meant, and the save
        // counted the map as linked.)
        int                                       channel = 0;
        const std::shared_ptr<const DecodedImage> plain = materialSlotImage(map, &channel);
        int                                       named3 = 0;
        bool                                      turnedOver = false;
        textureSourcePath(view.params.maps[slot].source, &named3, &turnedOver);
        const bool                                asFile = hasFile && channel == 0 && named3 == 0 && !turnedOver;
        QString                                   written;
        AssetStore::Placed                        how = AssetStore::Placed::Failed;
        if (!copyTextures && asFile) {
            written = named(onDisk);
            ++counts.linked;
        } else if (!copyTextures && !hasFile) {
            ++counts.leftOut; // an image that lives inside the model's file: nothing on disk to name
            continue;
        } else if (asFile) {
            written = collector.addFile(onDisk, &how);
            switch (how) {
                case AssetStore::Placed::Linked: ++counts.linked; break;
                case AssetStore::Placed::Reused: ++counts.reused; break;
                case AssetStore::Placed::Copied: ++counts.copied; break;
                case AssetStore::Placed::Failed:
                    // (It could not be copied: named where it is, so the material is whole
                    // on this machine at least — and said.)
                    written = named(onDisk);
                    ++counts.linked;
                    ++counts.notCopied;
                    break;
            }
        } else {
            const QByteArray png = plain ? slotImageAsPng(*plain, channel) : QByteArray();
            if (!png.isEmpty()) {
                written = collector.addBytes(png, file.completeBaseName() + QLatin1Char('_') + QString::fromLatin1(materialMapName(map)) +
                                                      QStringLiteral(".png"), &how);
            }
            if (how == AssetStore::Placed::Reused) {
                ++counts.reused;
            } else if (how == AssetStore::Placed::Copied) {
                ++counts.written;
            } else if (hasFile) {
                written = named(onDisk); // (the packed file itself: better than nothing)
                ++counts.linked;
                ++counts.notCopied;
            } else {
                ++counts.leftOut;
                continue;
            }
        }
        doc.textures.push_back({materialMapName(map), written.toStdString()});
    }
    if (report != nullptr) {
        *report = counts;
    }

    const std::string text = materialFileText(doc);
    if (out.write(text.data(), static_cast<qint64>(text.size())) != static_cast<qint64>(text.size()) || !out.commit()) {
        return fail(tr("The file could not be written:\n%1").arg(out.errorString()));
    }
    // NOTHING IS TIDIED: a material saved over itself with other maps leaves the files its old
    // version named where they are. (Until 2026-11-14 a save moved them to the trash when no
    // material of the folder named them any more — and took maps the user still wanted: a map
    // out of a slot is not a map out of use. The files are the user's to manage.)
    return true;
}

namespace {

/// A MaterialX document read from disk, its includes found relative to it.
bool loadMaterialXFile(const QString& path, MaterialXDocument& document, QString* error) {
    QFile in(path);
    if (!in.open(QIODevice::ReadOnly)) {
        if (error != nullptr) {
            *error = QObject::tr("The file could not be read:\n%1").arg(in.errorString());
        }
        return false;
    }
    const QByteArray bytes = in.readAll();
    const QDir       folder = QFileInfo(path).absoluteDir();
    std::string      why;
    const bool       ok = readMaterialXText(std::string(bytes.constData(), static_cast<std::size_t>(bytes.size())), document, why,
                                            [&folder](const std::string& href, std::string& text) {
                                                QFile included(folder.absoluteFilePath(QString::fromStdString(href)));
                                                if (!included.open(QIODevice::ReadOnly)) {
                                                    return false;
                                                }
                                                const QByteArray data = included.readAll();
                                                text.assign(data.constData(), static_cast<std::size_t>(data.size()));
                                                return true;
                                            });
    if (!ok && error != nullptr) {
        *error = QString::fromStdString(why);
    }
    return ok;
}

} // namespace

namespace {

/// Whether @p path is a content library's preset file by its name (`.duf`): which KIND of
/// preset is the reader's to say (shaderpresetfile.h).
bool isPresetFile(const QString& path) {
    return path.endsWith(QStringLiteral(".duf"), Qt::CaseInsensitive);
}

/// The mean color of the image at @p path, LINEAR, from a small decode of it (a JPEG is scaled
/// in its decode: milliseconds for a 4K map). False when it cannot be read.
bool imageMeanLinear(const QString& path, glm::vec3& mean) {
    raiseImageAllocationLimit(); // (a PNG is decoded at its full size before it is scaled: texturedecode.h)
    QImageReader reader(path);
    reader.setAutoTransform(false);
    const QSize size = reader.size();
    if (size.isValid() && (size.width() > 64 || size.height() > 64)) {
        reader.setScaledSize(size.scaled(64, 64, Qt::KeepAspectRatio));
    }
    const QImage image = reader.read().convertToFormat(QImage::Format_RGBA8888);
    if (image.isNull() || image.width() <= 0 || image.height() <= 0) {
        return false;
    }
    double sum[3] = {0.0, 0.0, 0.0};
    for (int y = 0; y < image.height(); ++y) {
        const uchar* row = image.constScanLine(y);
        for (int x = 0; x < image.width(); ++x) {
            for (int c = 0; c < 3; ++c) {
                sum[c] += colorcurves::srgbToLinear(row[x * 4 + c] / 255.0f);
            }
        }
    }
    const double count = static_cast<double>(image.width()) * image.height();
    mean = glm::vec3(static_cast<float>(sum[0] / count), static_cast<float>(sum[1] / count), static_cast<float>(sum[2] / count));
    return true;
}

} // namespace

QStringList VulkanWindow::materialNamesIn(const QString& path, QString* error) {
    QStringList names;
    if (pose::ImportFormats::isMaterialXFile(path)) {
        MaterialXDocument document;
        if (loadMaterialXFile(path, document, error)) {
            for (const MaterialXMaterial& material : document.materials) {
                names.append(QString::fromStdString(material.name));
            }
        }
    } else {
        names.append(QFileInfo(path).completeBaseName());
    }
    return names;
}

namespace {

// --- APPLYING, step 1: THE THREE READERS. Each turns a file into the MaterialDocument a saved
// material gives — the values, and per slot the source of its map — so that everything after
// (the maps found, the slots and values applied as one edit) is one path for all three. False
// with @p error when the file cannot be read or is not what its name says; @p notes takes what
// the file says that a PoseStudio material does not carry.

/// A content library's SHADER PRESET (a one-surface `.duf`: scene/shaderpresetfile.h), read as a
/// material — onto @p standing, the zone's own material, where the preset names only PART of a
/// surface: @p partial then says so and @p named which slots it names (the others keep their
/// maps). Its maps are found under the content roots (FigureContentRoots::forFile); a GLOSSINESS map is
/// carried as a roughness map read inverted (the source's `?inverted` mark).
bool readPresetAsDocument(const QString& path, const MaterialView& standing, MaterialDocument& doc, bool& partial,
                          std::array<bool, kMaterialMapCount>& named, QStringList* notes, QString* error) {
    const auto fail = [error](const QString& why) {
        if (error != nullptr) {
            *error = why;
        }
        return false;
    };
    QFile in(path);
    if (!in.open(QIODevice::ReadOnly)) {
        return fail(VulkanWindow::tr("The file could not be read:\n%1").arg(in.errorString()));
    }
    const QByteArray                raw = in.readAll();
    const std::vector<std::uint8_t> bytes(raw.constBegin(), raw.constEnd());
    const std::vector<std::string>  roots = FigureContentRoots::forFile(path);
    const UriResolver               uris(roots);
    std::unordered_map<std::string, std::pair<bool, glm::vec3>> means; // (a map's mean is asked for once)
    const auto mapMean = [&uris, &means](const std::string& uri, glm::vec3& mean) {
        auto it = means.find(uri);
        if (it == means.end()) {
            glm::vec3         value(1.0f);
            const ResolvedUri file = uris.resolve(uri);
            const bool        ok = file.resolved() && imageMeanLinear(QString::fromStdString(file.path), value);
            it = means.emplace(uri, std::make_pair(ok, value)).first;
        }
        mean = it->second.second;
        return it->second.first;
    };
    ShaderPresetMaterial preset;
    std::string          why;
    if (!readShaderPreset(bytes, standing.valid && standing.zone >= 0 ? standing.params : MaterialParams(), preset, why, mapMean)) {
        return fail(QString::fromStdString(why));
    }
    doc.name = QFileInfo(path).completeBaseName().toStdString();
    doc.params = preset.params;
    partial = preset.partial;
    for (const ShaderPresetTexture& texture : preset.textures) {
        named[static_cast<std::size_t>(texture.slot)] = true;
        if (texture.uri.empty()) {
            continue; // (a partial preset empties the slot)
        }
        // Where the map is; a map found under no root keeps the place it should have been
        // at, so that it is looked for by its name and, failing that, counted as missing.
        std::string file = uris.resolve(texture.uri).path;
        if (file.empty()) {
            const std::string base = roots.empty() ? QFileInfo(path).absolutePath().toStdString() : roots.front();
            file = base + urlDecode(texture.uri);
        }
        doc.textures.push_back({materialMapName(texture.slot), textureSourceWithChannel(file, 0, texture.inverted)});
    }
    qInfo().noquote() << "[materials]" << QFileInfo(path).fileName() << ": a shader preset read as"
                      << QString::fromStdString(preset.reading) << "(" << preset.settings << "settings," << preset.textures.size() << "maps )";
    for (const std::string& said : preset.notes) {
        qInfo().noquote() << "[materials]" << QFileInfo(path).fileName() << ":" << QString::fromStdString(said);
        if (notes != nullptr) {
            notes->append(QString::fromStdString(said));
        }
    }
    return true;
}

/// A MATERIALX document (`.mtlx`: scene/materialxfile.h): the material named @p material — the
/// first where the name is empty — as the values and maps of a saved one (a map read from
/// another channel than the red carries the channel in its source: `?channel=g`).
bool readMaterialXAsDocument(const QString& path, const QString& material, MaterialDocument& doc, QStringList* notes, QString* error) {
    const auto fail = [error](const QString& why) {
        if (error != nullptr) {
            *error = why;
        }
        return false;
    };
    MaterialXDocument document;
    QString           why;
    if (!loadMaterialXFile(path, document, &why)) {
        return fail(why);
    }
    const MaterialXMaterial* chosen = &document.materials.front();
    if (!material.isEmpty()) {
        chosen = nullptr;
        for (const MaterialXMaterial& candidate : document.materials) {
            if (QString::fromStdString(candidate.name).compare(material, Qt::CaseInsensitive) == 0) {
                chosen = &candidate;
                break;
            }
        }
        if (chosen == nullptr) {
            return fail(VulkanWindow::tr("The file has no material named \"%1\".").arg(material));
        }
    }
    doc.name = chosen->name;
    doc.params = chosen->params;
    for (const MaterialXTexture& texture : chosen->textures) {
        // (… and INVERTED where the document inverts the image — a glossiness map wired through an
        // `invert` node as the roughness: the slot's source says so, as a shader preset's does.)
        doc.textures.push_back({materialMapName(texture.slot), textureSourceWithChannel(texture.file, texture.channel, texture.inverted)});
    }
    for (const std::string& said : chosen->notes) {
        qInfo().noquote() << "[materials]" << QFileInfo(path).fileName() << "/" << QString::fromStdString(chosen->name) << ":"
                          << QString::fromStdString(said);
        if (notes != nullptr) {
            notes->append(QString::fromStdString(said));
        }
    }
    return true;
}

/// A SAVED MATERIAL (`.psm`: scene/materialfile.h), as it was written.
bool readSavedMaterial(const QString& path, MaterialDocument& doc, QString* error) {
    const auto fail = [error](const QString& why) {
        if (error != nullptr) {
            *error = why;
        }
        return false;
    };
    QFile in(path);
    if (!in.open(QIODevice::ReadOnly)) {
        return fail(VulkanWindow::tr("The file could not be read:\n%1").arg(in.errorString()));
    }
    const QByteArray bytes = in.readAll();
    std::string      why;
    if (!readMaterialFileText(std::string(bytes.constData(), static_cast<std::size_t>(bytes.size())), doc, why)) {
        return fail(QString::fromStdString(why));
    }
    return true;
}

// --- APPLYING, step 2: where the maps are --------------------------------------------------------

/// What each slot is to hold when @p doc — read from the file @p path — is applied: the file of
/// its map (with the source's channel / inversion marks put back), or "" for a slot the document
/// has no map for. @p missingMaps counts the maps found nowhere, @p relocatedMaps those found by
/// name and not where the file says (both may be null; both are logged).
std::array<QString, kMaterialMapCount> resolveMaps(const MaterialDocument& doc, const QString& path, int* missingMaps, int* relocatedMaps) {
    // What each slot is to hold: the file's map, or nothing — the file is the whole surface, so a
    // slot it does not list is emptied. A map is where the file says (relative to the material's
    // folder), or is LOOKED FOR: through the material's library, and by its name (assetstore.h).
    const QString                          folder = QFileInfo(path).absolutePath();
    const QString                          library = LibraryPaths::libraryRootOf(folder);
    AssetStore::TextureResolver            resolver(folder, library); // (one walk of the library serves all of the material's maps)
    std::array<QString, kMaterialMapCount> wanted;
    for (const ProjectTexture& texture : doc.textures) {
        MaterialMap map = MaterialMap::BaseColor;
        if (!materialMapByName(texture.slot, map) || texture.source.empty()) {
            continue;
        }
        int           channel = 0;      // (a MaterialX map may be one channel of a packed image)
        bool          inverted = false; // (a shader preset's glossiness map is a roughness map read inverted)
        const QString source = QString::fromStdString(textureSourcePath(texture.source, &channel, &inverted));
        bool          viaName = false;
        const QString found = resolver.resolve(source, &viaName);
        if (found.isEmpty()) {
            qWarning().noquote() << "[materials] a map of" << QFileInfo(path).fileName() << "is missing:" << QDir::toNativeSeparators(source);
            if (missingMaps != nullptr) {
                ++*missingMaps;
            }
            continue;
        }
        if (viaName) {
            qInfo().noquote() << "[materials] a map of" << QFileInfo(path).fileName() << "was not at" << QDir::toNativeSeparators(source)
                              << "and was found at" << QDir::toNativeSeparators(found);
            if (relocatedMaps != nullptr) {
                ++*relocatedMaps;
            }
        }
        wanted[static_cast<std::size_t>(map)] = QString::fromStdString(textureSourceWithChannel(found.toStdString(), channel, inverted));
    }
    return wanted;
}

} // namespace

bool VulkanWindow::applyMaterialFile(const QString& path, QString* error, int* missingMaps, int* relocatedMaps, const QString& material,
                                     QStringList* notes) {
    const auto fail = [error](const QString& why) {
        if (error != nullptr) {
            *error = why;
        }
        return false;
    };
    if (missingMaps != nullptr) {
        *missingMaps = 0;
    }
    if (relocatedMaps != nullptr) {
        *relocatedMaps = 0;
    }
    if (!m_renderer) {
        return fail(tr("The viewport is not ready yet."));
    }
    // A MATERIAL PRESET is an object's surfaces, not one zone's: each goes on the zone of its name
    // of the object it is for (vulkanwindow_materialpreset.cpp).
    if (isPresetFile(path) && isMaterialPresetFile(path.toStdString())) {
        return applyMaterialPreset(path, error, missingMaps, relocatedMaps, notes);
    }
    // 1. READ the file as a material document, by what kind of file it is.
    MaterialDocument                    doc;
    bool                                partial = false; // a shader preset that changes PART of the surface: the other slots stay
    std::array<bool, kMaterialMapCount> named{};         // … the slots it names
    QString                             why;
    const bool                          read = isPresetFile(path) ? readPresetAsDocument(path, materialView(), doc, partial, named, notes, &why)
                                               : pose::ImportFormats::isMaterialXFile(path)
                                                   ? readMaterialXAsDocument(path, material, doc, notes, &why)
                                                   : readSavedMaterial(path, doc, &why);
    if (!read) {
        return fail(why);
    }
    const MaterialView view = materialView();
    if (!view.valid || view.zone < 0) {
        return fail(tr("No object is selected. Click an object in the viewport first: a material is put on the materials the Materials tab has selected."));
    }

    // 2. FIND its maps (resolveMaps: where the file says, else looked for by name).
    const std::array<QString, kMaterialMapCount> wanted = resolveMaps(doc, path, missingMaps, relocatedMaps);

    // 3. APPLY, ON EVERY SELECTED MATERIAL: the slots of all of them as one batch, then the
    // values. A preset that changes PART of a surface is read onto each material's own values (a
    // tiling preset on a skin and its nails keeps each one's maps and colors); a whole surface is
    // the same file for each. ONE undoable edit (its own bracket, or the one already open).
    const bool opened = !m_materialEdit;
    if (opened && !beginMaterialEdit()) {
        return fail(tr("The material could not be applied while another edit is in progress."));
    }
    const int                   model = scene().selectedModelIndex();
    const std::vector<int>      zones = scene().selectedZones();
    std::vector<MaterialParams> materials = scene().captureMaterials(model);
    std::vector<MaterialParams> values;  // per selected material, the values it is to carry
    std::vector<std::pair<int, std::vector<std::pair<MaterialMap, std::string>>>> zoneSlots;
    for (const int zone : zones) {
        if (zone < 0 || static_cast<std::size_t>(zone) >= materials.size()) {
            continue;
        }
        const MaterialParams& standing = materials[static_cast<std::size_t>(zone)];
        MaterialDocument      own = doc;
        if (zone != view.zone && isPresetFile(path)) {
            MaterialView                        onto = view;
            bool                                ownPartial = false;
            std::array<bool, kMaterialMapCount> ownNamed{};
            onto.zone = zone;
            onto.params = standing;
            if (!readPresetAsDocument(path, onto, own, ownPartial, ownNamed, nullptr, nullptr)) {
                own = doc;
            }
        }
        // Every slot that changes, as ONE batch: the slots that share a packed binding — the
        // parameter map's four, the layer map's four, the base color and its cutout — then make
        // and upload it once, not once a slot (applySlotSources); a file several materials read
        // is decoded once (applyZoneSlots).
        std::vector<std::pair<MaterialMap, std::string>> changes;
        for (int i = 0; i < kMaterialMapCount; ++i) {
            const std::size_t slot = static_cast<std::size_t>(i);
            const MaterialMap map = static_cast<MaterialMap>(i);
            const bool        has = !standing.maps[slot].source.empty();
            const QString     want = wanted[slot];
            if (partial && !named[slot]) {
                continue; // (part of a surface: a slot the preset does not name keeps its map)
            }
            if (want.isEmpty()) {
                if (has) {
                    changes.emplace_back(map, std::string());
                }
            } else if (!has || !samePath(QString::fromStdString(standing.maps[slot].source), want)) {
                changes.emplace_back(map, want.toStdString());
            }
        }
        // The values: the file's, all of them (the detail layer's too, which a detail map chosen
        // on the tab would have brought defaults for) — all but THE SMOOTHING and THE EYE, which
        // are the object's: each material keeps its own.
        MaterialParams next = own.params;
        next.smoothByAngle = standing.smoothByAngle;
        next.smoothAngle = standing.smoothAngle;
        next.hidden = standing.hidden;
        if (!changes.empty()) {
            zoneSlots.emplace_back(zone, std::move(changes));
        }
        values.push_back(next);
    }
    // (Decoded for the material the file brings — its Tiling decides the maps' gutter fill —
    // since the values are set after the slots.)
    std::vector<MaterialParams> carried = materials;
    for (std::size_t k = 0, v = 0; k < zones.size(); ++k) {
        if (zones[k] >= 0 && static_cast<std::size_t>(zones[k]) < carried.size()) {
            carried[static_cast<std::size_t>(zones[k])] = values[v++];
        }
    }
    OverlayBake                                 bake;
    const std::vector<std::vector<MaterialMap>> unread = applyZoneSlots(model, zoneSlots, carried, bake);
    // A map that was FOUND and could not be READ — a truncated file, a format the decoder does
    // not have (an .exr) — is a missing map like one that was not found: its slot is emptied and
    // it is counted, once a map whatever the number of materials. (Left as it was, the slot kept
    // the PREVIOUS material's map under the new material's values, and the message after
    // applying said nothing.)
    std::vector<std::pair<int, std::vector<std::pair<MaterialMap, std::string>>>> emptied;
    std::array<bool, kMaterialMapCount>                                           counted{};
    for (std::size_t k = 0; k < zoneSlots.size(); ++k) {
        if (unread[k].empty()) {
            continue;
        }
        std::vector<std::pair<MaterialMap, std::string>> cleared;
        for (const MaterialMap map : unread[k]) {
            cleared.emplace_back(map, std::string());
            if (!counted[static_cast<std::size_t>(map)]) {
                counted[static_cast<std::size_t>(map)] = true;
                qWarning().noquote() << "[materials] a map of" << QFileInfo(path).fileName() << "could not be read: the"
                                     << materialMapName(map) << "slot is left empty";
                if (missingMaps != nullptr) {
                    ++*missingMaps;
                }
            }
        }
        emptied.emplace_back(zoneSlots[k].first, std::move(cleared));
    }
    applyZoneSlots(model, emptied, carried, bake);
    // The values last.
    std::vector<int> targets;
    for (const int zone : zones) {
        if (zone >= 0 && static_cast<std::size_t>(zone) < materials.size()) {
            targets.push_back(zone);
        }
    }
    if (scene().setZoneMaterials(targets, values)) {
        syncChosenMapFills(model);
        syncOverlayBakes(model);
    }
    if (opened) {
        endMaterialEdit();
    }
    requestUpdate();
    return true;
}

namespace {

/// A render of @p snapshot RUN TO ITS END, here and now: a RenderSession of its own (on an
/// engine instance of its own while another session's render is on the shared one), waited for
/// in a LOCAL EVENT LOOP (RenderSession::waitUntilEnded, the scripted `render`'s wait too), given
/// up on after @p timeoutMs. The finished picture, or a null image with @p error.
///
/// THE ONE PLACE THIS FILE WAITS IN A NESTED EVENT LOOP, and its rule: while it runs, everything
/// else of the application runs too — another frame, another edit, the window closing. The caller
/// reads what it needs of the scene BEFORE the call and touches none of it after, and must keep
/// the user from starting the same thing again meanwhile (the Materials tab's Save holds a
/// window-modal busy note over it; a script runs nothing else).
QImage traceToEnd(const std::shared_ptr<RenderSnapshot>& snapshot, const RenderOptions& options, int timeoutMs, QString* error) {
    RenderSession session;
    QString       why;
    if (session.start(snapshot, options, &why)) {
        if (session.waitUntilEnded(timeoutMs)) {
            return session.image();
        }
        why = QString::fromUtf8(session.status().error);
    }
    if (error != nullptr) {
        *error = why;
    }
    return QImage();
}

/// The icon WITHOUT a render engine: materialball.h's built-in shader on the ball, from the
/// material and the maps read beforehand, under the same studio and dials.
QImage builtInBallIcon(const MaterialParams& material, const BallMaps& maps, int studioWidth, int studioHeight,
                       const std::vector<glm::vec3>& studioPixels, const LightingSettings& lighting, int size) {
    EnvironmentImage studio;
    studio.width = studioWidth;
    studio.height = studioHeight;
    studio.pixels = studioPixels;
    const std::vector<std::uint8_t> pixels = shadeMaterialBall(material, maps, studio, lighting, size);
    QImage                          icon(size, size, QImage::Format_RGBA8888);
    for (int y = 0; y < size; ++y) {
        std::copy_n(&pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(size) * 4u], static_cast<std::size_t>(size) * 4u, icon.scanLine(y));
    }
    return icon.convertToFormat(QImage::Format_ARGB32);
}

} // namespace

std::shared_ptr<RenderSnapshot> VulkanWindow::ballSnapshot(int model, int mesh, const IconEnvironment& light, const LightingSettings& lighting,
                                                           int pixels) {
    const Model* owner = model >= 0 ? scene().modelAt(static_cast<std::size_t>(model)) : nullptr;
    if (owner == nullptr || mesh < 0 || static_cast<std::size_t>(mesh) >= owner->meshCount()) {
        return nullptr;
    }
    auto        snapshot = std::make_shared<RenderSnapshot>();
    OverlayBake bake;
    snapshot->names.emplace_back("material ball");
    const char* name = snapshot->names.back().c_str();

    // (The same reading of the zone's model as a render of the scene makes: one rule for which
    // translucency is authored.)
    const RenderMaterialContext context = renderMaterialContext(*owner, lighting.subsurface);
    const renderapi::Material   material = captureZoneMaterial(*snapshot, bake, model, mesh, name, context, /*withOverlays=*/false);

    BallMesh ball = makeBallMesh(glm::vec3(0.0f), kBallRadius);
    snapshot->geometry.emplace_back();
    Model::PosedMesh& geometry = snapshot->geometry.back();
    geometry.positions = std::move(ball.positions);
    geometry.normals = std::move(ball.normals);
    geometry.uvs = std::move(ball.uvs);
    geometry.tangents = std::move(ball.tangents);
    geometry.indices = std::move(ball.indices);
    renderapi::Mesh out;
    out.name = name;
    out.material = 0;
    snapshot->materials.push_back(material);
    snapshot->meshes.push_back(out);

    // The icon studio, as it is (strength 1: its radiances are the light); nothing behind
    // the ball and no floor under it.
    snapshot->setEnvironmentPixels(RenderSnapshot::kIconStudioImageId, light.pixels, light.width, light.height, "icon studio");
    renderEnvironment(lighting, 1.0f, snapshot->description.environment);
    snapshot->description.floorShadows = 0;

    // The camera: on +Z, level with the ball, far enough that the ball fills the picture.
    const float     halfFov = glm::radians(kBallFovDeg) * 0.5f;
    const float     distance = kBallRadius / std::sin(std::atan(kMaterialBallShare * std::tan(halfFov)));
    const glm::mat4 cameraToWorld = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, distance));
    renderapi::Camera& camera = snapshot->description.camera;
    std::copy(glm::value_ptr(cameraToWorld), glm::value_ptr(cameraToWorld) + 16, camera.cameraToWorld);
    camera.fovY = glm::radians(kBallFovDeg);
    camera.orthoHeight = 0.0f;
    camera.nearClip = 0.05f;
    camera.farClip = 100.0f;

    snapshot->viewSettings.exposure = lighting.exposure;
    snapshot->viewSettings.tonemap = lighting.tonemap;
    snapshot->viewSettings.width = pixels;
    snapshot->viewSettings.height = pixels;
    snapshot->link();
    return snapshot;
}

QImage VulkanWindow::renderMaterialIcon(int size, QString* renderer) {
    if (renderer != nullptr) {
        renderer->clear();
    }
    if (!m_renderer || size < 8) {
        return QImage();
    }
    const int model = scene().selectedModelIndex();
    const int mesh = scene().selectedZoneIndex();
    Model*    owner = model >= 0 ? scene().modelAt(static_cast<std::size_t>(model)) : nullptr;
    if (owner == nullptr || mesh < 0 || static_cast<std::size_t>(mesh) >= owner->meshCount()) {
        return QImage();
    }
    const LightingSettings lighting = iconStudioLighting();
    const IconEnvironment  light = iconEnvironment();

    // What the built-in shader needs, read NOW: the engine's render below waits in a nested event
    // loop, in which the renderer can go (a device lost by a frame drawn meanwhile) — the
    // fallback after it must touch no scene state.
    const MaterialParams ballMaterial = owner->mesh(static_cast<std::size_t>(mesh)).material();
    BallMaps             maps;
    const auto           slot = [&](MaterialMap map, int* channel) {
        return scene().meshSlotImage(model, mesh, map, /*imported=*/false, channel);
    };
    maps.baseColor = slot(MaterialMap::BaseColor, nullptr);
    maps.roughness = slot(MaterialMap::Roughness, &maps.roughnessChannel);
    maps.metalness = slot(MaterialMap::Metalness, &maps.metalnessChannel);
    maps.specular = slot(MaterialMap::SpecularMask, &maps.specularChannel);
    maps.emission = slot(MaterialMap::Emission, nullptr);

    // --- With a render engine: the ball path traced --------------------------------------------
    static const bool builtInOnly = qEnvironmentVariableIsSet("POSESTUDIO_MATERIAL_ICON_BUILTIN");
    QString           engineError;
    if (!builtInOnly && RenderSession::engine(&engineError) != nullptr) {
        // (Levers for telling the renderer's part in an icon from the light's:
        // POSESTUDIO_MATERIAL_ICON_SUPERSAMPLE, _SAMPLES and _DENOISE=0|1 override the three
        // settings below for a run. They are how "the chrome ball looks fuzzy" was found to be
        // the room it mirrored and not the engine: none of them changed the picture.)
        const int  supersample = qBound(1, qEnvironmentVariableIntValue("POSESTUDIO_MATERIAL_ICON_SUPERSAMPLE") > 0
                                              ? qEnvironmentVariableIntValue("POSESTUDIO_MATERIAL_ICON_SUPERSAMPLE")
                                              : kIconSupersample, 8);
        const int  samples = qEnvironmentVariableIntValue("POSESTUDIO_MATERIAL_ICON_SAMPLES") > 0
                                 ? qEnvironmentVariableIntValue("POSESTUDIO_MATERIAL_ICON_SAMPLES")
                                 : kIconSamples;
        const bool denoise = qEnvironmentVariableIsSet("POSESTUDIO_MATERIAL_ICON_DENOISE")
                                 ? qEnvironmentVariableIntValue("POSESTUDIO_MATERIAL_ICON_DENOISE") != 0
                                 : kIconDenoise;
        const std::shared_ptr<RenderSnapshot> snapshot = ballSnapshot(model, mesh, light, lighting, size * supersample);

        RenderOptions options;
        options.width = size * supersample;
        options.height = size * supersample;
        options.samples = samples;
        options.denoise = denoise;
        options.transparent = true;
        options.deviceId = preferredRenderDevice(); // the Render window's, if it is still there

        QString      error;
        const QImage traced = snapshot ? traceToEnd(snapshot, options, kIconTimeoutMs, &error) : QImage();
        if (!traced.isNull()) {
            // Scaled down premultiplied (a straight-alpha average would bleed the transparent
            // pixels' color into the ball's edge), saved straight.
            const QImage full = traced.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            const QImage icon = full.scaled(size, size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                                    .convertToFormat(QImage::Format_ARGB32);
            if (renderer != nullptr) {
                *renderer = RenderSession::engineName();
            }
            return icon;
        }
        qWarning().noquote() << "[materials] the render engine did not make the material's icon (" << error
                             << "): the built-in ball shader draws it";
    }

    // --- Without one: the built-in ball shader (from what was read before the render) ------------
    if (renderer != nullptr) {
        *renderer = tr("the built-in ball shader");
    }
    return builtInBallIcon(ballMaterial, maps, light.width, light.height, *light.pixels, lighting, size);
}

// The scripted in-app test's `savematerial` and `applymaterial` (vulkanwindow_script.cpp;
// tools/ikscripts/README.md): the Materials tab's Save — the selected zone's material written
// and its icon rendered — and a library double-click, with the run's folder for the dialogs.
void VulkanWindow::scriptSaveMaterial(const QStringList& words) {
    IkScript& s = *m_script;
    s.matFileOk = 0.0;
    s.matFileEmbedded = 0.0;
    s.matFileCopied = s.matFileReused = s.matFileWritten = s.matFileLinked = 0.0;
    s.matIconOk = 0.0;
    s.matIconEngine = 0.0;
    s.matIcon = QImage();
    // savematerial <name.psm> [noicon] [link] [<size>]: into the run's folder (the name may
    // carry folders, which are made).
    const QString path = s.runPath(words[1]);
    QDir().mkpath(QFileInfo(path).absolutePath());
    bool          icon = true;
    bool          copy = true;
    int           size = 255;
    for (int i = 2; i < words.size(); ++i) {
        bool      number = false;
        const int value = words[i].toInt(&number);
        if (number) {
            size = value;
        } else if (words[i].compare(QLatin1String("noicon"), Qt::CaseInsensitive) == 0) {
            icon = false;
        } else if (words[i].compare(QLatin1String("link"), Qt::CaseInsensitive) == 0) {
            copy = false;
        }
    }
    QString            error;
    MaterialSaveReport report;
    const bool         saved = saveMaterialFile(path, copy, &error, &report);
    s.matFileOk = saved ? 1.0 : 0.0;
    s.matFileEmbedded = report.leftOut;
    s.matFileCopied = report.copied;
    s.matFileReused = report.reused;
    s.matFileWritten = report.written;
    s.matFileLinked = report.linked;
    scriptdetail::say("[ikscript]   material %s: %s%s\n", saved ? "saved" : "NOT saved", qPrintable(path),
                      saved ? "" : qPrintable(QStringLiteral(" (") + error + QLatin1Char(')')));
    if (saved) {
        scriptdetail::say("[ikscript]   textures: %d copied, %d reused, %d written, %d linked, %d left out\n", report.copied,
                          report.reused, report.written, report.linked, report.leftOut);
    }
    if (saved && icon) {
        QString       how;
        QElapsedTimer clock;
        clock.start();
        const QImage picture = renderMaterialIcon(size, &how);
        const double seconds = static_cast<double>(clock.elapsed()) / 1000.0;
        if (!picture.isNull()) {
            const QFileInfo file(path);
            const QString   iconPath = file.absoluteDir().filePath(file.completeBaseName() + QStringLiteral(".png"));
            s.matIconOk = picture.save(iconPath) ? 1.0 : 0.0;
            s.matIconEngine = how == RenderSession::engineName() && !how.isEmpty() ? 1.0 : 0.0;
            s.matIcon = picture;
            scriptdetail::say("[ikscript]   icon %d x %d by %s in %.2f s -> %s\n", picture.width(), picture.height(), qPrintable(how),
                              seconds, qPrintable(iconPath));
        } else {
            scriptdetail::say("[ikscript]   icon NOT rendered\n");
        }
    }
}

void VulkanWindow::scriptApplyMaterial(const QStringList& words) {
    IkScript& s = *m_script;
    s.matFileOk = 0.0;
    s.matFileMissing = 0.0;
    s.matFileRelocated = 0.0;
    m_presetReport = MaterialPresetReport{}; // (the matpreset.* metrics are the last preset's: none, for another file)
    // applymaterial <name.psm>: from the run's folder (a file `savematerial` wrote), else a test asset.
    // A script's line is split on spaces, and a content library's files have spaces in their
    // names: the file is the LONGEST run of the line's words that names one (so
    // `applymaterial Metal - Gold.duf` and a path of folders with spaces both work), and what
    // follows it is the material's name (a MaterialX document: `applymaterial <file.mtlx>
    // [<material name>]`). With no such file the first word is the path, as before.
    // `applymaterial $NAME`: the file an environment variable names (a content library's preset
    // is vendor content, no test asset, so a script names none of its own: `fithair`'s rule).
    const auto located = [&s](const QString& name) { return s.runOrAssetPath(name); };
    const bool byVariable = words[1].startsWith(QLatin1Char('$'));
    QString    path = byVariable ? qEnvironmentVariable(words[1].mid(1).toUtf8().constData()) : located(words[1]);
    int     pathWords = 1;
    for (int count = static_cast<int>(words.size()) - 1; count > 1 && !byVariable; --count) {
        const QString candidate = located(words.mid(1, count).join(QLatin1Char(' ')));
        if (QFileInfo(candidate).isFile()) {
            path = candidate;
            pathWords = count;
            break;
        }
    }
    const QString material = words.mid(1 + pathWords).join(QLatin1Char(' '));
    s.matFileMaterials = static_cast<double>(materialNamesIn(path).size());
    QString     error;
    int         missing = 0;
    int         relocated = 0;
    QStringList notes;
    const bool  applied = applyMaterialFile(path, &error, &missing, &relocated, material, &notes);
    s.matFileOk = applied ? 1.0 : 0.0;
    s.matFileMissing = missing;
    s.matFileRelocated = relocated;
    s.matFileNotes = static_cast<double>(notes.size());
    const MaterialPresetReport& preset = lastMaterialPresetReport();
    s.matPresetSurfaces = preset.surfaces;
    s.matPresetMatched = preset.matched;
    s.matPresetZones = preset.zones;
    s.matPresetModels = preset.models;
    s.matPresetUnmatched = preset.unmatched;
    s.matPresetInert = preset.inert;
    scriptdetail::say("[ikscript]   material %s: %s%s\n", applied ? "applied" : "NOT applied", qPrintable(path),
                      applied ? "" : qPrintable(QStringLiteral(" (") + error + QLatin1Char(')')));
}

} // namespace pose
