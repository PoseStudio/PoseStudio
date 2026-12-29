// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file viewpreset.h
 * @brief The named camera views the viewport's View picker lists and reports.
 *
 * Its own tiny header so the viewport strip (viewportstrip.h) can name the enum without pulling
 * in the Vulkan window's header — the input, IK and undo machinery the strip has no business
 * seeing. The strip and the window agree on exactly this one vocabulary: the window reports the
 * view it is in through VulkanWindow::viewPresetChanged, the strip asks for one through
 * ViewportStrip::viewSelected, and ViewportWidget wires the two.
 */

#ifndef VIEWPRESET_H
#define VIEWPRESET_H

namespace pose {

/// The views the viewport's View picker lists and reports:
///   - Perspective: the free view — orbit, pan, zoom — which REMEMBERS where it was left;
///   - the six flat (orthographic) axis views, each of which remembers its own pan and zoom and
///     never turns (a flat view is only slid and zoomed);
///   - Camera: the viewport looks through one of the scene's camera objects (scenecamera.h) —
///     WHICH one is the index that travels beside the preset (ViewChoice).
/// The Home button returns the view it is pressed in to that view's default.
enum class ViewPreset { Perspective, Top, Bottom, Front, Back, Left, Right, Camera };

/// The views that keep a framing of their own (everything but a scene camera, whose framing is
/// the camera's own placement), and a preset's slot among them (-1 for Camera).
inline constexpr int kViewSlotCount = 7;
inline constexpr int viewSlot(ViewPreset view) {
    return view == ViewPreset::Camera ? -1 : static_cast<int>(view);
}
/// A view's KEY — its word in a project file and the scripted test — by slot.
inline constexpr const char* kViewKeys[kViewSlotCount] = {"perspective", "top", "bottom", "front", "back", "left", "right"};
inline constexpr bool viewIsFlat(ViewPreset view) {
    return view != ViewPreset::Perspective && view != ViewPreset::Camera;
}

/// One entry of the View picker: a preset and, for ViewPreset::Camera, which camera.
struct ViewChoice {
    ViewPreset view = ViewPreset::Perspective;
    int        camera = -1;
    bool operator==(const ViewChoice& o) const { return view == o.view && camera == o.camera; }
    bool operator!=(const ViewChoice& o) const { return !(*this == o); }
};

} // namespace pose

#endif // VIEWPRESET_H
