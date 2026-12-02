// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file toonpanel.h
 * @brief ToonPanel — the "Cartoon" properties tab: the cartoon renderer's settings
 *        (scene/toonsettings.h) as a style picker, sliders, swatches and switches.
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
#include "toonsettings.h"

#include <QWidget>

#include <array>
#include <vector>

class QCheckBox;
class QFormLayout;
class QLabel;
class QPushButton;
class QToolButton;

namespace pose {

class DragNumberBox;
class MenuPickerButton;
class ViewportWidget;

class ToonPanel : public QWidget {
    Q_OBJECT

public:
    /// @param viewport The viewport whose cartoon renderer this tab controls. Not owned.
    explicit ToonPanel(ViewportWidget* viewport, QWidget* parent = nullptr);

signals:
    /// The tab's Render button: a Cartoon render of the scene is asked for (the shell opens the
    /// Render window on the Cartoon engine and starts it).
    void renderRequested();

protected:
    void showEvent(QShowEvent* event) override;

private:
    /// One scalar row: a field of kToonFields and its widgets.
    struct Row {
        const ToonField* field = nullptr;
        QLabel*          label = nullptr;
        DragNumberBox*   box = nullptr;
        QToolButton*     restore = nullptr;
    };
    /// One color row: a color of kToonColors and its swatch.
    struct ColorRow {
        const ToonColor* color = nullptr;
        QLabel*          label = nullptr;
        QPushButton*     swatch = nullptr;
        QString          title; ///< the color dialog's title
    };

    void buildUi();
    /// A scrub row for the field named @p key, appended to @p form.
    void addRow(QFormLayout* form, const char* key, const QString& label, const QString& tip);
    /// A swatch row for the color named @p key.
    void addColorRow(QFormLayout* form, const char* key, const QString& label, const QString& tip);
    /// A switch bound to a bool member.
    QCheckBox* addSwitch(QFormLayout* form, const QString& label, const QString& tip, bool ToonSettings::*member,
                         const char* testId);

    /// m_settings into every control, signals blocked; what depends on a switch greyed.
    void refresh();
    /// The UI shot's developer lever (POSESTUDIO_CARTOON_SCROLL): the tab scrolled for a picture.
    void applyScrollLever();
    void pushSettings();
    // The undo bracket (the Environment tab's): one entry per outermost gesture that changed
    // something.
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

    ViewportWidget* m_viewport = nullptr;
    ToonSettings    m_settings;      // the source of truth pushed to the viewport
    ToonSettings    m_preEdit;       // … as the outermost gesture found it
    int             m_editDepth = 0;

    MenuPickerButton* m_style = nullptr;   // the styles (kToonPresetNames); "Custom" when none matches
    MenuPickerButton* m_pattern = nullptr; // how the shadow tone is drawn
    QCheckBox*        m_lines = nullptr;
    QCheckBox*        m_paper = nullptr;
    QCheckBox*        m_iris = nullptr;
    std::array<Row, kToonFieldCount>      m_rows{};   // in kToonFields order (the scripts' `ui set toon.field <n>`)
    std::array<ColorRow, kToonColorCount> m_colors{}; // in kToonColors order
    std::vector<QLabel*>                  m_plainLabels; // the picker rows' labels (the one label column)
    bool                                  m_labelsAligned = false;

    colorswatch::ColorPick m_colorPick;      // the one color dialog, while open
    int                    m_colorRow = -1;  // … and the row it edits
};

} // namespace pose

#endif // TOONPANEL_H
