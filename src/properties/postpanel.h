// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file postpanel.h
 * @brief PostPanel — the Render window's "Post Processing" tab: the picture's color, grading,
 *        lens effects, glow, enhancement and film grain (scene/postsettings.h) in six groups that
 *        fold.
 *
 * A TAB OF THE RENDER WINDOW, made as the Cartoon tab is: MenuManager::openRenderWindow makes it
 * with the viewport and hands it to the window (RenderWindow::setPostPanel). It is a properties
 * tab like the main window's, built from the same builders.
 *
 * What the tab edits is part of EVERY picture: the viewport shows it in every view and shading
 * mode as the dials move — the viewport is the preview — a Cycles render and a Cartoon render
 * wear it, and a finished Cycles render shown in the window takes a change at once, with no new
 * render (RenderSession::relook). The settings are the scene's, like the Environment tab's dials
 * and the cartoon renderer's: saved in a project, back at their defaults after File → New, and
 * undoable — one entry per completed gesture (a scrub, a type-in, a color pick, a LUT chosen, a
 * restore button), through the same bracket the Environment tab uses. An undo or redo, a project
 * opened and a script's `post` come back through ViewportWidget::postRestored and are mirrored
 * into the widgets with their signals blocked.
 *
 * THE GROUPS (Color Adjustments, Color Grading, Lens Effects, Bloom & Glare, Image Enhancement,
 * Film Grain) are propertyrows' collapsible ones: a header with an arrow folds its rows away.
 * Which are open is the USER's and is remembered between sessions (PREF_POST_GROUPS_OPEN); the
 * heading's menu opens or folds them all.
 *
 * The number rows are TABLE-DRIVEN off kPostFields and the color rows off kPostColors: a row is
 * one addRow / addColorRow line (a label and a tooltip for the key); its range, step, units and
 * default are the table's and the struct's. THE COLOR LUT is a list of the `.cube` files in the
 * two libraries' LUTs folders (LibraryPaths::lutEntries), with Import LUT… under it.
 */

#ifndef POSTPANEL_H
#define POSTPANEL_H

#include "colorswatch.h"
#include "editbracket.h"
#include "postsettings.h"
#include "propertyrows.h"

#include <QString>
#include <QStringList>
#include <QWidget>

#include <array>

class QCheckBox;
class QFormLayout;
class QLabel;
class QPushButton;
class QScrollArea;
class QShowEvent;
class QToolButton;
class QVBoxLayout;

namespace pose {

class MenuPickerButton;
class ViewportWidget;

class PostPanel : public QWidget {
    Q_OBJECT

public:
    /// The tab's groups, top to bottom.
    enum class Group { Color, Grading, Lens, Bloom, Enhance, Grain, Count };
    static constexpr int kGroupCount = static_cast<int>(Group::Count);

    /// @param viewport The viewport whose pictures this tab processes. Not owned.
    explicit PostPanel(ViewportWidget* viewport, QWidget* parent = nullptr);

public slots:
    /// Every group opened / folded (the heading's menu; the scripted `ui call post.panel 0 …`).
    void expandAll();
    void collapseAll();
    /// THE WORK HALF OF Import LUT…: @p file checked as a `.cube` table, copied into the user
    /// library's LUTs folder (unless it lies in a library's already, or the run is isolated —
    /// a scripted run writes nothing into the user's library) and chosen. One undo entry.
    void importLut(const QString& file);
    /// What an ACCEPTED COLOR PICK runs, for the scripted `ui call post.panel 0 setColorRgb <n>`:
    /// @p packed is the swatch's index (kPostColors' order) times 0x1000000 plus the display
    /// color 0xRRGGBB, as a decimal number. One undo entry.
    void setColorRgb(int packed);

protected:
    void showEvent(QShowEvent* event) override;

private:
    /// One number row: a field of kPostFields and its widgets (propertyrows.h).
    struct Row {
        const PostField*       field = nullptr;
        propertyrows::ScrubRow ui;
    };
    /// One color row: a color of kPostColors, its swatch and its restore button.
    struct ColorRow {
        const PostColor* color = nullptr;
        QString          title; ///< the color dialog's title
        QLabel*          label = nullptr;
        QPushButton*     swatch = nullptr;
        QToolButton*     restore = nullptr;
    };

    // --- Construction, top to bottom ---
    void buildUi();
    void buildHeading(QVBoxLayout* col);
    /// A collapsible group, open as the stored fold state says; returns its form.
    QFormLayout* addGroup(QVBoxLayout* col, Group group, const QString& title);
    void buildColorGroup(QVBoxLayout* col);
    void buildGradingGroup(QVBoxLayout* col);
    void buildLensGroup(QVBoxLayout* col);
    void buildBloomGroup(QVBoxLayout* col);
    void buildEnhanceGroup(QVBoxLayout* col);
    void buildGrainGroup(QVBoxLayout* col);
    /// A scrub row for the field named @p key, appended to @p form; @p suffix is shown after its
    /// value (" EV", a degree sign).
    void addRow(QFormLayout* form, const char* key, const QString& label, const QString& tip, const QString& suffix = QString());
    /// A swatch row for the color named @p key, appended to @p form.
    void addColorRow(QFormLayout* form, const char* key, const QString& label, const QString& tip);

    // --- The color LUT ---
    /// The list filled again from the libraries' LUTs folders (and the chosen file, where it lies
    /// elsewhere), the chosen one marked.
    void fillLuts();
    void importLutWithDialog();
    void openLutFolder();

    /// The color dialog for the color at @p index of kPostColors: live while open, one undo entry.
    void pickColor(int index);

    /// m_settings into every control, signals blocked; what has no say greyed (a vignette's shape
    /// without a vignette, a glow's without it, a LUT's strength without a LUT, the grain's
    /// character without grain).
    void refresh();
    void pushSettings();
    // The undo bracket (EditBracket, shared with the Environment and Cartoon tabs): one entry per
    // outermost gesture that changed something.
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
    void applyRestored(const PostSettings& settings);

    /// Which groups are open, as the bits of one number (bit n = group n), stored when one folds.
    void storeFoldState();
    void applyScrollLever();

    ViewportWidget*           m_viewport = nullptr;
    PostSettings              m_settings; // the source of truth pushed to the viewport
    EditBracket<PostSettings> m_edit;     // the open gesture: its depth and the settings as it found them
    /// In kPostFields order — which is also the order the tab BUILDS the rows in, and so the
    /// scripts' `ui set post.field <n>` (the `ui` hook counts widgets in the order they were made).
    std::array<Row, kPostFieldCount>           m_rows{};
    std::array<ColorRow, kPostColorCount>      m_colors{}; // in kPostColors order (= the build order)
    std::array<QToolButton*, kGroupCount>      m_headers{}; // each group's fold button
    colorswatch::ColorPick                     m_colorPick;
    MenuPickerButton*                          m_lut = nullptr;
    QToolButton*                               m_lutRestore = nullptr;
    QStringList                                m_lutPaths; // the list's entries: "" (None), then a file each
    QCheckBox*                                 m_coloredGrain = nullptr;
    QScrollArea*                               m_scroll = nullptr; // (the UI shot's scroll lever)
    int                                        m_foldState = 0;
    propertyrows::LabelColumn                  m_labelColumn; // every row label: one column over the tab's forms
};

} // namespace pose

#endif // POSTPANEL_H
