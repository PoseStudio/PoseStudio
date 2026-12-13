// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file toonpanel.h
 * @brief ToonPanel — the "Cartoon" properties tab: the cartoon renderer's settings
 *        (scene/toonsettings.h) as a style picker, sliders, swatches and switches.
 *
 * A TAB OF THE RENDER WINDOW (since 2026-12-12; it was the main window's): MenuManager::
 * openRenderWindow makes it with the viewport and hands it to the window (RenderWindow::
 * setCartoonPanel). It is a properties tab like the main window's, built from the same
 * builders, wherever it stands. It has no button of its own to render or to switch the viewport:
 * the Render window's Render button makes a Cartoon render while this tab is in front, and the
 * viewport's shading picker has the Cartoon Shaded mode.
 *
 * What the tab edits is what the viewport's "Cartoon Shaded" mode shows and what a Cartoon render
 * draws (Render → Render Image with the Cartoon engine): the two are one renderer, so the viewport
 * IS the preview. The settings are the scene's, like the Environment tab's dials: saved in a
 * project, back at their defaults after File → New, and undoable — one entry per completed
 * gesture (a scrub, a type-in, a switch, a style, a color pick), through the same bracket the
 * Environment tab uses (begin → mutate + push → commit, depth-counted). An undo or redo, a project
 * opened and a script's `toon` come back through ViewportWidget::toonRestored and are mirrored
 * into the widgets with their signals blocked.
 *
 * The scalar rows are TABLE-DRIVEN off kToonFields: a row is one addRow line (a label and a
 * tooltip for the field's key); its range, step, units and default are the table's and the
 * struct's, typed nowhere a second time.
 */

#ifndef TOONPANEL_H
#define TOONPANEL_H

#include "colorswatch.h"
#include "editbracket.h"
#include "propertyrows.h"
#include "toonsettings.h"

#include <QWidget>

#include <array>

class QCheckBox;
class QFormLayout;
class QLabel;
class QPushButton;
class QScrollArea;
class QToolButton;
class QVBoxLayout;

namespace pose {

class MenuPickerButton;
class ViewportWidget;

class ToonPanel : public QWidget {
    Q_OBJECT

public:
    /// @param viewport The viewport whose cartoon renderer this tab controls. Not owned.
    explicit ToonPanel(ViewportWidget* viewport, QWidget* parent = nullptr);

protected:
    void showEvent(QShowEvent* event) override;

private:
    /// One scalar row: a field of kToonFields and its widgets (propertyrows.h).
    struct Row {
        const ToonField*       field = nullptr;
        propertyrows::ScrubRow ui;
    };
    /// One color row: a color of kToonColors and its swatch.
    struct ColorRow {
        const ToonColor* color = nullptr;
        QLabel*          label = nullptr;
        QPushButton*     swatch = nullptr;
        QToolButton*     restore = nullptr; ///< greyed with the row (a greyed row's value is not to be changed unseen)
        QString          title; ///< the color dialog's title
    };

    /// The whole tab, top to bottom, through the group builders below.
    void buildUi();
    void buildStyleGroup(QVBoxLayout* col);   ///< Style: the style picker
    void buildShadingGroup(QVBoxLayout* col); ///< Shading: the level, the tones, the shadow and its pattern
    void buildLinesGroup(QVBoxLayout* col);   ///< Lines: the switch, the widths, what is outlined
    void buildEyesGroup(QVBoxLayout* col);    ///< Eyes: the custom iris color (the character's, not a style's)
    void buildPaperGroup(QVBoxLayout* col);   ///< Paper & Glow
    void buildFooter(QVBoxLayout* col);       ///< Restore Defaults and the hint
    /// A scrub row for the field named @p key, appended to @p form.
    void addRow(QFormLayout* form, const char* key, const QString& label, const QString& tip);
    /// A swatch row for the color named @p key. @p dialogTitle titles its color dialog where the
    /// label alone would not say which color it is (the Lines group's row is just "Color").
    void addColorRow(QFormLayout* form, const char* key, const QString& label, const QString& tip,
                     const QString& dialogTitle = QString());
    /// A switch bound to a bool member.
    QCheckBox* addSwitch(QFormLayout* form, const QString& label, const QString& tip, bool ToonSettings::*member,
                         const char* testId);

    /// m_settings into every control, signals blocked; what depends on a switch greyed.
    void refresh();
    /// The UI shot's developer lever (POSESTUDIO_CARTOON_SCROLL): the tab scrolled for a picture.
    void applyScrollLever();
    void pushSettings();
    // The undo bracket (EditBracket, shared with the Environment tab): one entry per outermost
    // gesture that changed something.
    void beginEdit();
    void commitEdit();
    /// A whole gesture in one call: @p change applied, pushed, registered, the controls refreshed.
    template <typename Change> void edit(Change change) {
        beginEdit();
        change(m_settings);
        pushSettings();
        commitEdit();
        refresh();
    }
    void applyRestored(const ToonSettings& settings);
    void pickColor(int row);

    ViewportWidget*           m_viewport = nullptr;
    QScrollArea*              m_scroll = nullptr; // the tab's scroll area (the UI shot's scroll lever)
    ToonSettings              m_settings;         // the source of truth pushed to the viewport
    EditBracket<ToonSettings> m_edit;             // the open gesture: its depth and the settings as it found them

    MenuPickerButton* m_style = nullptr;   // the styles (kToonPresetNames); "Custom" when none matches
    MenuPickerButton* m_pattern = nullptr; // how the shadow tone is drawn
    QCheckBox*        m_lines = nullptr;
    QCheckBox*        m_paper = nullptr;
    QCheckBox*        m_iris = nullptr;
    /// In kToonFields order — which is also the order the tab BUILDS the rows in, and so the
    /// scripts' `ui set toon.field <n>` (the `ui` hook counts widgets in the order they were made).
    std::array<Row, kToonFieldCount> m_rows{};
    /// In kToonColors order (shadow, line, paper, iris). The scripts' `ui click toon.color <n>`
    /// counts in the order the tab BUILDS the swatches instead: shadow, line, iris, paper.
    std::array<ColorRow, kToonColorCount> m_colors{};
    propertyrows::LabelColumn             m_labelColumn; // every row label: one column over the tab's forms

    colorswatch::ColorPick m_colorPick; // the one color dialog, while open
};

} // namespace pose

#endif // TOONPANEL_H
