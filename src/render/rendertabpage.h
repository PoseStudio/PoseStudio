// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file rendertabpage.h
 * @brief The scaffold of one settings tab of the Render window: a page built as the main window's
 *        properties tabs are (properties/propertyrows.h).
 *
 * A page is a scroll column marked as a properties tab — so the style sheet's pane, labels and
 * checkboxes apply (_environment.qss's propertyTab rules) — holding titled groups, with ONE LABEL
 * COLUMN over all of them, aligned at the page's first show (propertyrows::alignLabelColumn says
 * why then and not at construction).
 *
 * The Render window's own tabs derive from it (cyclespanel.h, enhancepanel.h): a tab's constructor
 * adds its groups and rows through the builders below and ends with finish(). The Cartoon tab is
 * the ToonPanel (properties/toonpanel.h), which was a tab of the main window first and has its
 * own scaffold of the same parts.
 *
 * Header only, and no Q_OBJECT: it has no signals or slots of its own (a tab that derives from
 * it declares Q_OBJECT for its own).
 */

#ifndef RENDERTABPAGE_H
#define RENDERTABPAGE_H

#include "menupickerbutton.h"
#include "propertyrows.h"

#include <QFormLayout>
#include <QLabel>
#include <QShowEvent>
#include <QString>
#include <QVBoxLayout>
#include <QWidget>

namespace pose {

class RenderTabPage : public QWidget {
public:
    /// @p name: the page's object name (the scroll content is named "<name>Content").
    RenderTabPage(const QString& name, QWidget* parent) : QWidget(parent) {
        setObjectName(name);
        m_scroll = propertyrows::makeScrollColumn(this, name + QStringLiteral("Content"), 12);
    }

protected:
    /// A titled group (#PropertyGroup) with a form inside, appended to the page.
    QFormLayout* group(const QString& title) { return propertyrows::addGroup(m_scroll.column, title); }

    /// A labelled row of @p form; the label takes the field's tooltip and joins the page's label
    /// column. Returns the label (a caller greys it with its row).
    QLabel* row(QFormLayout* form, const QString& label, QWidget* field) {
        auto* caption = new QLabel(label);
        caption->setToolTip(field->toolTip());
        m_labels.add(caption);
        form->addRow(caption, field);
        return caption;
    }

    /// A picker row: @p picker given the properties tabs' picker-field look (the Cartoon tab's
    /// Style, the Environment tab's Mode), under @p label. Returns the label.
    QLabel* pickerRow(QFormLayout* form, const QString& label, MenuPickerButton* picker) {
        propertyrows::stylePickerField(picker);
        return row(form, label, picker);
    }

    /// A scrub row (propertyrows::makeScrubRow) added to @p form, its label in the column.
    void scrubRow(QFormLayout* form, const propertyrows::ScrubRow& scrub) {
        m_labels.add(scrub.label);
        form->addRow(scrub.label, scrub.field);
    }

    /// The page's scroll area (a tab's developer lever scrolls it for a picture:
    /// propertyrows::scrollToFraction).
    QScrollArea* scrollArea() const { return m_scroll.scroll; }

    /// The page's last step: the groups pushed up, the content handed to the scroll area.
    void finish() {
        m_scroll.column->addStretch(1);
        m_scroll.finish();
    }

    void showEvent(QShowEvent* event) override {
        QWidget::showEvent(event);
        m_labels.alignOnce();
    }

private:
    propertyrows::ScrollColumn m_scroll;
    propertyrows::LabelColumn  m_labels;
};

} // namespace pose

#endif // RENDERTABPAGE_H
