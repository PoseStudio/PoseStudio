// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file propertyrows.h
 * @brief The builders every properties tab shares (Transform, Materials, Soft Body Physics,
 *        Environment, Lights, Cartoon and the Materials tab's overlay cards): the scroll column a
 *        tab stands in, a titled group and a collapsible one with a form inside, a scrub-field
 *        row (and the one call that greys it), the small restore-default button, the picker
 *        field's look, the label column a tab's forms share, and the developer lever that
 *        scrolls a tab for a picture.
 *
 * One set of builders — and one set of object names, styled once in _environment.qss
 * (#PropertyGroup, #PropertyCollapsible*, #PropertyRowRestore, #PropertyResetButton,
 * #EnvironmentHdriButton) — so the tabs cannot drift apart in margins, spacing or look. The
 * color row's parts are colorswatch.h's; the undo bracket of the two tabs that edit one settings
 * struct (Environment, Cartoon) is editbracket.h's.
 *
 * WRITING A NEW PROPERTIES TAB: a QWidget with an object name of its own, makeScrollColumn for
 * the scaffold (which also marks the tab for the style sheet: no line of _environment.qss is
 * needed for the tab's background, labels and checkboxes), addGroup /
 * addCollapsibleGroup for its sections, makeScrubRow for every number (keep the ScrubRow: it is
 * what setRowEnabled greys), colorswatch.h for every color, a LabelColumn its row labels are
 * added to and aligned at the first show, and a `testId` dynamic property on every control a
 * scripted test should reach (tools/ikscripts/README.md, `ui`).
 */

#ifndef PROPERTYROWS_H
#define PROPERTYROWS_H

#include <vector>

class QFormLayout;
class QFrame;
class QLabel;
class QPushButton;
class QScrollArea;
class QString;
class QToolButton;
class QVBoxLayout;
class QWidget;

namespace pose {
class DragNumberBox;
}

namespace pose::propertyrows {

/// THE SCAFFOLD A TAB STANDS IN: a frameless scroll area filling @p panel, and the content
/// widget (named @p contentName) whose 12 px-margined column the tab's groups are added to,
/// @p spacing apart. The panel and the content are MARKED AS A PROPERTIES TAB — the dynamic
/// property `propertyTab`, which _environment.qss writes the tab-wide rules against (the pane's
/// background, the row labels, the checkboxes): what makes a new tab look like the others.
struct ScrollColumn {
    QScrollArea* scroll = nullptr;
    QWidget*     content = nullptr;
    QVBoxLayout* column = nullptr;
    /// Hands the filled content to the scroll area: the LAST step of a tab's construction.
    void finish() const;
};
ScrollColumn makeScrollColumn(QWidget* panel, const QString& contentName, int spacing);

/// Builds a titled QGroupBox (#PropertyGroup) with a QFormLayout inside, appended to @p parent;
/// returns the form.
QFormLayout* addGroup(QVBoxLayout* parent, const QString& title);

/// What addCollapsibleGroup built.
struct CollapsibleGroup {
    QFormLayout* form = nullptr;   ///< the body's form: add rows to it as to addGroup's
    QToolButton* header = nullptr; ///< the fold button: an arrow and the title (#PropertyCollapsibleHeader)
    QWidget*     body = nullptr;   ///< what the header shows and hides (#PropertyCollapsibleBody)
    QFrame*      box = nullptr;    ///< the whole group (#PropertyCollapsible)
    QVBoxLayout* column = nullptr; ///< the box's layout: the header over the body
};
/// A COLLAPSIBLE group (the Materials tab's sections): a header button with an arrow and the
/// title over a body holding a QFormLayout; clicking the header shows or hides the body.
/// Appended to @p parent, open or closed as @p expanded says.
CollapsibleGroup addCollapsibleGroup(QVBoxLayout* parent, const QString& title, bool expanded);

/// A tab's COLLAPSIBLE GROUPS WITH A MEMORY: each group add() makes opens as the user last left
/// it — the fold state kept as a bitmask in the preference @p prefKey, a bit a group in the order
/// they are added (every group open until the user folds one) — and stores it when its header is
/// clicked. Each header carries the `testId` @p testId (`ui click <testId> <n>`: the n-th group).
class FoldMemory {
public:
    FoldMemory(const char* prefKey, const char* testId);
    /// The next group: addCollapsibleGroup's, open or closed as remembered.
    CollapsibleGroup add(QVBoxLayout* parent, const QString& title);
    /// Opens or closes every group (and stores it).
    void setAllOpen(bool open);

private:
    void store();

    const char*               m_key;
    const char*               m_testId;
    int                       m_state = -1; // bit i: group i is open
    std::vector<QToolButton*> m_headers;
};

/// The small restore-default icon button (#PropertyRowRestore) that sits right of a row. The
/// caller wires clicked to the row's own restore behaviour.
QToolButton* makeRestoreButton();

/// A form row's field widget: the row's main control stretched, its restore button snug on the
/// right.
QWidget* rowWithRestore(QWidget* main, QToolButton* restore);

/// One SCRUB-FIELD row's widgets: the label and the DragNumberBox (both with @p tip), the box
/// given its range, step and decimals, a restore button, and the field holding box + button.
/// The row's meaning is the caller's: it sets the box's origin or scrub span where it wants
/// one, connects the box's edit bracket and valueChanged and the restore button's clicked,
/// gives the restore button its tooltip, and adds label + field to its form. A tab KEEPS the
/// struct as its record of the row (the tabs' `Row` types are this one).
struct ScrubRow {
    QLabel*        label = nullptr;
    DragNumberBox* box = nullptr;
    QToolButton*   restore = nullptr;
    QWidget*       field = nullptr; ///< rowWithRestore(box, restore): a map's small thumbnail is inserted before the two
    QFormLayout*   form = nullptr;  ///< The form the caller added the row to (set by the caller: a row shown for
                                    ///< some subjects only is hidden through it — QFormLayout::setRowVisible).
};
ScrubRow makeScrubRow(const QString& label, const QString& tip, double min, double max, double step, int decimals);

/// A row LIVE or GREYED, all of it: the box (which shows no fill and a dimmed value, and ends a
/// gesture it is in the middle of), its label and its restore button. A row that is not built
/// (no box) is skipped.
void setRowEnabled(const ScrubRow& row, bool enabled);

/// A GREY HINT LINE: @p label given the one object name the style sheet colors a tab's hint
/// lines by (#PropertyHint — the how-to under a tab's rows, a note beside a control).
void styleHint(QLabel* label);

/// THE PICKER FIELD'S LOOK on a button that opens a menu (the HDRI selector, a MenuPickerButton):
/// the #EnvironmentHdriButton object name the style sheet styles, the pointing-hand cursor, and
/// the caption's left inset — a transparent 10 px spacer icon, because Qt's style engine ignores
/// QSS padding-left on a left-aligned button label (the text is laid out from the border box).
/// With @p inset false the caption starts at the field's edge (the Materials tab's zone picker,
/// an overlay's Blend: fields in a narrow column, whose captions are long).
void stylePickerField(QPushButton* button, bool inset = true);

/// ONE LABEL COLUMN for a tab of several forms: left to themselves the forms' label columns
/// differ by the longest label each holds, so the fields would start at a different x from group
/// to group — every label of @p labels (null entries skipped) is given the widest one's width.
/// To be called at the tab's FIRST SHOW, when the style sheet's font is on the labels: measured
/// at construction they still wear the application's larger default font, and the column comes
/// out half again too wide.
void alignLabelColumn(const std::vector<QLabel*>& labels);

/// A TAB'S LABEL COLUMN, kept as the tab is built: every row label is add()ed as its row is made
/// (null: skipped), and alignOnce() — called from the tab's showEvent — runs alignLabelColumn
/// over them at the FIRST show and never again.
class LabelColumn {
public:
    void add(QLabel* label);
    void alignOnce();

private:
    std::vector<QLabel*> m_labels;
    bool                 m_aligned = false;
};

/// THE IMAGE FILES A PROPERTIES TAB'S FILE DIALOG OFFERS (a texture slot's, an overlay's image):
/// "Images (*.png *.jpg …);;All files (*)", listing — of the formats textures are published in —
/// those THIS BUILD CAN DECODE (QImageReader::supportedImageFormats: `.tif`, `.tga` and `.webp`
/// come with Qt's optional Image Formats add-on, and a build without it would offer files it
/// then answers "could not be read" to). One definition: the two dialogs each typed a list of
/// their own, and the lists had drifted apart.
QString imageFileFilter();

/// THE UI SHOT'S SCROLL (a developer lever's body: POSESTUDIO_MATERIALS_SCROLL,
/// POSESTUDIO_CARTOON_SCROLL — a tab is taller than a window, and a scripted `uishot` is to show
/// its lower parts): @p scroll taken @p fraction (0..1) of the way down, from the event loop —
/// after the layout pass that follows whatever the caller has just changed.
void scrollToFraction(QScrollArea* scroll, float fraction);

} // namespace pose::propertyrows

#endif // PROPERTYROWS_H
