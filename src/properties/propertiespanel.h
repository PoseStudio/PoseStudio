// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file propertiespanel.h
 * @brief The "Properties" tab — the first of the side tabs — showing the properties of WHATEVER
 *        IS SELECTED: a figure or an object, one of her joints, a light, a camera.
 *
 * (2026-12-30; the user: "a Properties tab … at the top of the Tab stack. This will change and
 * show properties for which ever object is selected", the Lights and the Camera tabs folded into
 * it.) A heading — the selected thing's kind icon, its name and what it is — over a stack of
 * PAGES, one shown at a time by what the scene's selection is (ViewportWidget::selectedOutlineItem,
 * re-read on sceneOutlineChanged):
 *
 *   nothing selected            a hint: how to select something
 *   a figure, an object, a      ObjectPanel — Transform (place, turn, scale) and Dimensions
 *   splat scene, a null           (sizes in metric, imperial or PoseStudio units)
 *   a joint of a figure         JointPanel — the joint's Bend / Side-Side / Twist dials (it was
 *                                 the Transform tab until 2026-12-30: the user, "These should go
 *                                 into the Properties tab when a joint is selected replacing the
 *                                 main figure's properties"); the heading names the joint and her
 *   a fitted hair               a note: it is fitted onto her and moves with her
 *   a light                     LightsPanel — the selected light's settings
 *   a camera                    CameraPanel — the selected camera's lens, focus, exposure …
 *
 * The pages are the panels they always were; this tab only chooses between them. A light or a
 * camera is selected in the Scene panel or by its marker in the viewport, made with the Create
 * menu, and renamed or deleted in the Scene panel.
 */

#ifndef PROPERTIESPANEL_H
#define PROPERTIESPANEL_H

#include <QWidget>

class QLabel;
class QStackedWidget;

namespace pose {

class ViewportWidget;

class PropertiesPanel : public QWidget {
    Q_OBJECT

public:
    /// The pages, in the stack's order (the panel's `testValue` for a script: which is shown).
    enum Page { None = 0, Object = 1, Hair = 2, Light = 3, Camera = 4, Joint = 5 };

    /// @param viewport The viewport whose selection this tab shows. Not owned.
    explicit PropertiesPanel(ViewportWidget* viewport, QWidget* parent = nullptr);

public slots:
    /// Re-reads the selection: the heading and the page shown.
    void refresh();

private:
    /// The Joint page's heading: the joint's name (and how many more are selected with it) — it
    /// follows the selected joint as the pose and the group change (jointTransformChanged).
    void refreshJointName();

    ViewportWidget* m_viewport = nullptr;
    QWidget*        m_heading = nullptr;   // the icon, the name and the kind (hidden with nothing selected)
    QLabel*         m_icon = nullptr;
    QLabel*         m_name = nullptr;
    QLabel*         m_kind = nullptr;
    QStackedWidget* m_pages = nullptr;
    QLabel*         m_hairNote = nullptr;  // the hair page's text (names her figure)
    Page            m_page = None;         // the page shown
};

} // namespace pose

#endif // PROPERTIESPANEL_H
