// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.

/*
 * VulkanWindow — THE POST PROCESSING (scene/postsettings.h; the Render window's Post Processing
 * tab). One of the class's translation units: vulkanwindow.h has the file map.
 *
 * The post processing is the SCENE's, not a camera's: one set of settings (m_deferred.post),
 * remembered across the lazy renderer build, undoable as one entry a gesture, saved in a project,
 * back at the defaults with File → New. IT IS THE RENDERED PICTURE'S ALONE (since 2026-12-28, at
 * the user's word: "Post Processing should only apply to the render view, not the viewport"):
 * renderLook() puts the camera's white balance and fisheye — where the viewport looks through a
 * scene camera — together with these settings, and a render's capture carries that to the Render
 * window (RenderSceneHolder::View::look) and a Cartoon render is drawn through it; the viewport's
 * own look (pushCameraLook) is the camera's share with the post processing at its defaults — the
 * bloom the photoreal viewport always had, and nothing else. The scripts' `postpreview on` makes
 * the viewport preview the scene's, so that the composite a Cartoon render is drawn through can
 * be read off viewport shots.
 *
 * Here: the settings set and undone, the two looks, and the scripts' `post` / `postpreview` with
 * their metrics.
 */

#include "vulkanwindow.h"

#include "colorlut.h" // colorLutFor (the scripts' post.lut)
#include "ikscript.h"
#include "librarypaths.h"
#include "vulkanrenderer.h"
#include "vulkanwindow_script_detail.h"

#include <QFileInfo>
#include <QString>
#include <QStringList>

namespace pose {

void VulkanWindow::setPostSettings(const PostSettings& settings) {
    m_deferred.post = clampedPostSettings(settings); // remembered: applies before first expose / after a device loss
    pushCameraLook();
    requestUpdate();
}

void VulkanWindow::registerPostUndo(const PostSettings& preEdit) {
    UndoEntry entry;
    entry.kind = UndoEntry::Kind::Post;
    entry.post = preEdit;
    m_undoStack.push_back(std::move(entry));
    m_redoStack.clear();
    markProjectDirty(); // the post processing is part of the document
}

void VulkanWindow::pushCameraLook() {
    if (!m_renderer) {
        return;
    }
    // The camera's share is the camera's the viewport LOOKS THROUGH (its white balance, a
    // fisheye's bend); the viewport's own views have none. The post processing is a render's.
    const int          index = viewCamera();
    const SceneCamera* camera = index >= 0 ? &m_deferred.cameras[static_cast<std::size_t>(index)] : nullptr;
    m_renderer->setCameraLook(cameraLookOf(camera, m_postInViewport ? m_deferred.post : PostSettings()));
}

CameraLook VulkanWindow::renderLook() const {
    const int          index = viewCamera();
    const SceneCamera* camera = index >= 0 && index < static_cast<int>(m_deferred.cameras.size())
                                    ? &m_deferred.cameras[static_cast<std::size_t>(index)]
                                    : nullptr;
    return cameraLookOf(camera, m_deferred.post);
}

// The scripted in-app test's `postpreview on|off`: whether the VIEWPORT previews the scene's post
// processing (a test hook: the post processing is the rendered picture's alone — but the
// composite a Cartoon render is drawn through is the viewport's own, and its effects are read off
// viewport shots, check_post.txt). Off by default.
void VulkanWindow::scriptPostPreview(const QStringList& w) {
    if (w.size() < 2) {
        return;
    }
    m_postInViewport = w[1].compare(QLatin1String("on"), Qt::CaseInsensitive) == 0 || w[1] == QLatin1String("1");
    scriptdetail::say("[ikscript]   postpreview: the viewport %s the post processing\n",
                      m_postInViewport ? "previews" : "leaves out");
    pushCameraLook();
    requestUpdate();
}

// The scripted in-app test's `post` (tools/ikscripts/README.md): the Post Processing tab's
// settings, set as the tab sets them (no undo entry; the tab is told, so a `uishot` shows them).
//   post <key> <value>   a setting by its key of kPostFields, in the TAB's units (a percentage;
//                        the grain's size in pixels)
//   post <color> r g b   a color of it (kPostColors: shadowTint, midtoneTint, highlightTint,
//                        bloomTint, halationTint), linear 0..1
//   post coloredGrain <0|1>
//   post lut <file|none> the color LUT: a file of the run's folder or the test assets, or a
//                        LUT of the libraries by its file name
//   post reset           every setting back at its default
//   post undo            registers what the settings were before the script's last `post` line
//                        as one undo entry (the tab's gesture end)
void VulkanWindow::scriptPost(const QStringList& w) {
    const auto say = [](const QString& text) { scriptdetail::say("[ikscript]   post: %s\n", qPrintable(text)); };
    if (w.size() < 2) {
        return;
    }
    const QString      key = w[1];
    const QString      lower = key.toLower();
    PostSettings       post = m_deferred.post;
    const PostSettings before = post;
    if (lower == QLatin1String("undo")) {
        registerPostUndo(m_script->postBefore);
        return;
    }
    if (lower == QLatin1String("reset")) {
        post = PostSettings();
    } else if (const PostField* field = postField(key.toStdString().c_str()); field != nullptr && w.size() > 2) {
        post.*field->member = w[2].toFloat() / field->display;
    } else if (const PostColor* color = postColor(key.toStdString().c_str()); color != nullptr && w.size() > 4) {
        post.*color->member = glm::vec3(w[2].toFloat(), w[3].toFloat(), w[4].toFloat()); // linear, 0..1
    } else if (lower == QString::fromLatin1(kPostColoredGrainKey).toLower() && w.size() > 2) {
        post.coloredGrain = w[2].toInt() != 0;
    } else if (lower == QLatin1String(kPostLutKey) && w.size() > 2) {
        // A file of the run's folder or the test assets, a LUT of the libraries by its file
        // name (with or without ".cube"), a path as it is; "none" takes the LUT off.
        const QString name = w.mid(2).join(QLatin1Char(' '));
        QString       path;
        if (name.compare(QLatin1String("none"), Qt::CaseInsensitive) != 0) {
            path = m_script->runOrAssetPath(name);
            if (!QFileInfo::exists(path)) {
                path = LibraryPaths::lutNamed(name);
            }
            if (path.isEmpty()) {
                path = LibraryPaths::lutNamed(name + QStringLiteral(".cube"));
            }
            if (path.isEmpty()) {
                path = name; // (as written: a table that is not there is no LUT, and post.lut reads 0)
            }
        }
        post.lutPath = path.toStdString();
    } else {
        say(QStringLiteral("unknown setting '%1'").arg(key));
        return;
    }
    m_script->postBefore = before;
    setPostSettings(post);
    emit postRestored(m_deferred.post); // (the tab follows)
}

/// `post.<key>`: a setting of the post processing in the tab's units (kPostFields).
bool VulkanWindow::scriptPostMetric(const QString& name, double& value) const {
    const QStringList parts = name.split(QLatin1Char('.'));
    if (parts.size() == 3) {
        // post.<color>.<r|g|b>: a color of the post processing, linear.
        const PostColor* color = postColor(parts[1].toStdString().c_str());
        const int        channel = QStringLiteral("rgb").indexOf(parts[2]);
        if (color == nullptr || channel < 0 || parts[2].size() != 1) {
            return false;
        }
        value = static_cast<double>((m_deferred.post.*color->member)[channel]);
        return true;
    }
    if (parts.size() != 2) {
        return false;
    }
    if (parts[1] == QLatin1String(kPostColoredGrainKey)) {
        value = m_deferred.post.coloredGrain ? 1.0 : 0.0;
        return true;
    }
    if (parts[1] == QLatin1String(kPostLutKey)) {
        // 1 while a color LUT is chosen AND could be read (the look has it).
        value = !m_deferred.post.lutPath.empty() && colorLutFor(m_deferred.post.lutPath) != nullptr ? 1.0 : 0.0;
        return true;
    }
    const PostField* field = postField(parts[1].toStdString().c_str());
    if (field == nullptr) {
        return false;
    }
    value = static_cast<double>(m_deferred.post.*field->member) * field->display;
    return true;
}

} // namespace pose
