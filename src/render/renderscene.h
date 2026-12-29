// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file renderscene.h
 * @brief A scene description for a render engine together with everything it points at.
 *
 * renderapi::Scene is a tree of borrowed pointers (renderengineapi.h): whoever starts a render
 * must keep the meshes, materials and images alive until the render has ended. A
 * RenderSceneHolder is that promise as an object — the viewport makes one (a snapshot of the
 * scene as posed: ViewportWidget::captureRenderScene), and the render session holds it for as
 * long as its engine may read from it. What it holds is the holder's own business; the render
 * side sees only the description and what the viewport says about showing the image. Qt-free.
 */

#ifndef RENDERSCENE_H
#define RENDERSCENE_H

#include "cameralook.h" // CameraLook: a scene camera's white balance and lens, as a render applies them
#include "renderengineapi.h"
#include "renderparts.h"

#include <memory>
#include <vector>

namespace pose {

/// A scene's GAUSSIAN SPLATS for one render, drawn by the viewport's own splat renderer at the
/// render's size and through its camera (splatcomposite.h says what a render does with them).
/// Tightly packed floats, top row first.
struct RenderSplatLayers {
    int                width = 0;
    int                height = 0;
    std::vector<float> all;   ///< RGBA, premultiplied, DISPLAY-referred: every splat — the plate
    std::vector<float> front; ///< RGBA likewise: only the splats in front of the scene's surfaces and of the floor
    /// The backdrop a render draws behind everything, as RGB radiance a pixel (before the
    /// exposure) — for an ENVIRONMENT backdrop, or an IMAGE backdrop (the picture placed and
    /// adjusted for this render, taken back through the display transform: it comes out of the
    /// composite as it was shown); empty for the scene's flat backdropColor.
    std::vector<float> backdrop;
    /// The backdrop is an IMAGE BACKDROP's picture: the render is laid over the plate in the
    /// picture's OWN light (its display values decoded) — a photograph is a display picture, and
    /// laid on it in the render's light, the near-whites of a picture taken back through the ACES
    /// fit hid the floor's shadow (SplatComposite::compose).
    bool pictureBackdrop = false;
};

/// A CARTOON RENDER's picture (VulkanWindow::renderCartoon): made by the viewport's own cartoon
/// renderer — no engine, no scene description — and handed to the render side as an engine's
/// pixels are. LINEAR RGBA floats, top row first, display-referred (the cartoon renderer's colors
/// are the colors shown: no tonemap); with a transparent background the color is premultiplied
/// by the coverage in alpha.
struct CartoonPicture {
    int                width = 0;
    int                height = 0;
    int                supersample = 1; ///< the factor it was drawn at and averaged down from
    int                supersampleAsked = 1; ///< … and the factor asked for (more, where the device had no room for it)
    bool               transparent = false;
    double             seconds = 0.0;   ///< how long it took
    std::vector<float> linear;
    /// THE COMPARISON the Render window's Compare shows while it is held: the same view, at the
    /// same size, drawn as the viewport's PBR Shaded mode draws it — the photoreal picture of what
    /// was cartooned. Laid out as `linear`; display-referred (shown through the sRGB curve alone)
    /// unless `comparisonTonemap`, when it is linear light to be shown through the ACES fit, as a
    /// transparent engine render is (VulkanRenderer::CartoonImage says when). Empty: none.
    std::vector<float> comparison;
    bool               comparisonTonemap = false;
    /// THE PICTURE BEFORE POST PROCESSING, which the Render window's Compare shows on the Post
    /// Processing tab: the same Cartoon render drawn with the post processing switched off
    /// (scene/postsettings.h: postSettingsOff) — the camera's white balance and fisheye kept.
    /// Laid out and encoded as `linear`. Empty with `postApplied` false: the post processing
    /// changed nothing in this picture (it is at its defaults: the bloom is no part of a Cartoon
    /// render), and `linear` is that picture; empty with it true: none could be drawn.
    std::vector<float> unprocessed;
    bool               postApplied = false;
};

class RenderSceneHolder {
public:
    virtual ~RenderSceneHolder() = default;

    /// The description. Its pointers live as long as this object.
    virtual const renderapi::Scene& scene() const = 0;

    /// How the viewport shows this scene — what a render is given so that it comes out as the
    /// viewport's picture, path traced: the Exposure dial (a multiplier on the image), whether
    /// the filmic tonemap is on, the viewport's size in pixels (a render's default size), and
    /// THE CAMERA'S LOOK — the white balance and lens effects of the scene camera the viewport
    /// looks through (scene/cameralook.h; none through a view of the viewport's own), which the
    /// session applies to the engine's finished picture as the viewport's composite applies it
    /// to its own.
    struct View {
        float      exposure = 1.0f;
        bool       tonemap = true;
        int        width = 0;
        int        height = 0;
        CameraLook look;
        /// The scene's post processing as captured (what `look` was made with: scene/postsettings.h).
        /// A finished render is given another without rendering again (RenderSession::relook).
        PostSettings post;
    };
    virtual View view() const = 0;

    /// The Gaussian splat scenes in the scene (a render engine cannot draw them: see
    /// splatLayers).
    virtual int skippedSplatScenes() const = 0;

    /// The scene's splats as layers of a render of @p width × @p height pixels — drawn NOW, by
    /// the viewport that made this holder, so it is asked right after the capture and on the
    /// same thread. Null when the scene has none, or when they could not be drawn (the render
    /// then goes without them, as it did before there were layers).
    /// A scene with an IMAGE BACKDROP has layers too, with @p withBackdrop: no splat in them,
    /// the picture as their backdrop — the render is laid over it as over a capture (a
    /// transparent render asks without: the backdrop is left out of it).
    virtual std::shared_ptr<RenderSplatLayers> splatLayers(int width, int height, bool withBackdrop) {
        (void)width;
        (void)height;
        (void)withBackdrop;
        return nullptr;
    }

    /// The figures' HANDS and FEET as a render of @p width × @p height pixels shows them —
    /// masks of their own visible flesh (renderparts.h), what AI Enhance's close-ups are laid in
    /// by. Read from the scene as it was captured; empty for a scene with no figure.
    virtual std::vector<RenderPart> renderParts(int width, int height) const {
        (void)width;
        (void)height;
        return {};
    }
};

} // namespace pose

#endif // RENDERSCENE_H
