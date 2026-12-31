// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file propertyrows.cpp
 * @brief Implementation of the shared properties-tab builders. See propertyrows.h.
 */

#include "propertyrows.h"

#include "preferencesmanager.h"

#include "dragnumberbox.h"

#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QImageReader>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStringList>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace pose::propertyrows {

ScrollColumn makeScrollColumn(QWidget* panel, const QString& contentName, int spacing) {
    auto* outer = new QVBoxLayout(panel);
    outer->setContentsMargins(0, 0, 0, 0);

    // (Before the panel is first polished: an attribute selector is matched when the style sheet
    // is applied to the widget.)
    panel->setProperty("propertyTab", true);

    ScrollColumn out;
    out.scroll = new QScrollArea(panel);
    out.scroll->setWidgetResizable(true);
    out.scroll->setFrameShape(QFrame::NoFrame);
    outer->addWidget(out.scroll);

    out.content = new QWidget;
    out.content->setObjectName(contentName);
    out.content->setProperty("propertyTab", true);
    out.column = new QVBoxLayout(out.content);
    out.column->setContentsMargins(12, 12, 12, 12);
    out.column->setSpacing(spacing);
    return out;
}

void ScrollColumn::finish() const {
    scroll->setWidget(content);
}

QFormLayout* addGroup(QVBoxLayout* parent, const QString& title) {
    auto* box = new QGroupBox(title);
    box->setObjectName(QStringLiteral("PropertyGroup"));
    auto* form = new QFormLayout(box);
    form->setLabelAlignment(Qt::AlignLeft);
    form->setFormAlignment(Qt::AlignTop);
    form->setHorizontalSpacing(10);
    form->setVerticalSpacing(8);
    parent->addWidget(box);
    return form;
}

CollapsibleGroup addCollapsibleGroup(QVBoxLayout* parent, const QString& title, bool expanded) {
    auto* box = new QFrame;
    box->setObjectName(QStringLiteral("PropertyCollapsible"));
    auto* col = new QVBoxLayout(box);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(0);

    auto* header = new QToolButton;
    header->setObjectName(QStringLiteral("PropertyCollapsibleHeader"));
    header->setText(title);
    header->setCheckable(true);
    header->setChecked(expanded);
    header->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
    header->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    header->setAutoRaise(true);
    header->setCursor(Qt::PointingHandCursor);
    header->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    col->addWidget(header);

    auto* body = new QWidget;
    body->setObjectName(QStringLiteral("PropertyCollapsibleBody"));
    auto* form = new QFormLayout(body);
    form->setLabelAlignment(Qt::AlignLeft);
    form->setFormAlignment(Qt::AlignTop);
    form->setHorizontalSpacing(10);
    form->setVerticalSpacing(8);
    form->setContentsMargins(8, 8, 8, 8);
    // In the layout FIRST, shown or hidden after: a widget shown while it has no parent is a
    // top-level window for that moment — a title bar that flashes on the screen and takes the
    // focus (twenty of them at startup, one an open group, until 2026-12-31).
    col->addWidget(body);
    body->setVisible(expanded);

    QObject::connect(header, &QToolButton::toggled, body, [header, body](bool on) {
        body->setVisible(on);
        header->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
    });
    parent->addWidget(box);

    CollapsibleGroup group;
    group.form = form;
    group.header = header;
    group.body = body;
    group.box = box;
    group.column = col;
    return group;
}

FoldMemory::FoldMemory(const char* prefKey, const char* testId) : m_key(prefKey), m_testId(testId) {
    bool      ok = false;
    const int stored = PreferencesManager::instance().getValue(QLatin1String(m_key), -1).toInt(&ok);
    m_state = ok ? stored : -1;
}

CollapsibleGroup FoldMemory::add(QVBoxLayout* parent, const QString& title) {
    const int              index = static_cast<int>(m_headers.size());
    const bool             open = index >= 31 || (m_state & (1 << index)) != 0;
    const CollapsibleGroup built = addCollapsibleGroup(parent, title, open);
    built.header->setProperty("testId", QString::fromLatin1(m_testId));
    m_headers.push_back(built.header);
    QObject::connect(built.header, &QToolButton::toggled, built.header, [this](bool) { store(); });
    return built;
}

void FoldMemory::setAllOpen(bool open) {
    for (QToolButton* header : m_headers) {
        header->setChecked(open);
    }
    store();
}

void FoldMemory::store() {
    int state = m_state;
    for (std::size_t i = 0; i < m_headers.size() && i < 31; ++i) {
        if (m_headers[i]->isChecked()) {
            state |= 1 << i;
        } else {
            state &= ~(1 << i);
        }
    }
    if (state != m_state) {
        m_state = state;
        PreferencesManager::instance().setValue(QLatin1String(m_key), state);
    }
}

QToolButton* makeRestoreButton() {
    auto* restore = new QToolButton;
    restore->setObjectName(QStringLiteral("PropertyRowRestore"));
    restore->setIcon(QIcon(QStringLiteral(":/resources/icons/default.png")));
    restore->setIconSize(QSize(14, 14));
    restore->setToolTip(QObject::tr("Restore default"));
    restore->setCursor(Qt::PointingHandCursor);
    restore->setAutoRaise(true);
    return restore;
}

QWidget* rowWithRestore(QWidget* main, QToolButton* restore) {
    auto* field = new QWidget;
    auto* row = new QHBoxLayout(field);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(4);
    row->addWidget(main, 1);
    row->addWidget(restore, 0);
    return field;
}

ScrubRow makeScrubRow(const QString& label, const QString& tip, double min, double max, double step, int decimals) {
    ScrubRow row;
    row.label = new QLabel(label);
    row.label->setToolTip(tip);
    row.box = new DragNumberBox;
    row.box->setRange(min, max);
    row.box->setSingleStep(step);
    row.box->setDecimals(decimals);
    row.box->setToolTip(tip);
    row.restore = makeRestoreButton();
    row.field = rowWithRestore(row.box, row.restore);
    return row;
}

void setRowEnabled(const ScrubRow& row, bool enabled) {
    if (row.box == nullptr) {
        return;
    }
    // (The box first: disabling it mid-gesture ends the gesture, which closes the owner's edit.)
    row.box->setEnabled(enabled);
    row.label->setEnabled(enabled);
    row.restore->setEnabled(enabled);
}

void styleHint(QLabel* label) {
    label->setObjectName(QStringLiteral("PropertyHint"));
}

void stylePickerField(QPushButton* button, bool inset) {
    button->setObjectName(QStringLiteral("EnvironmentHdriButton"));
    button->setCursor(Qt::PointingHandCursor);
    if (!inset) {
        return;
    }
    // (Icon + icon/text spacing come to about a 16 px indent of the caption.)
    QPixmap spacer(10, 10);
    spacer.fill(Qt::transparent);
    button->setIcon(QIcon(spacer));
    button->setIconSize(QSize(10, 10));
}

void alignLabelColumn(const std::vector<QLabel*>& labels) {
    int widest = 0;
    for (QLabel* label : labels) {
        if (label == nullptr) {
            continue;
        }
        label->ensurePolished();
        widest = std::max(widest, label->fontMetrics().horizontalAdvance(label->text()) + 2);
    }
    for (QLabel* label : labels) {
        if (label != nullptr) {
            label->setMinimumWidth(widest);
        }
    }
}

void LabelColumn::add(QLabel* label) {
    if (label != nullptr) {
        m_labels.push_back(label);
    }
}

void LabelColumn::alignOnce() {
    if (!m_aligned) {
        m_aligned = true;
        alignLabelColumn(m_labels);
    }
}

QString imageFileFilter() {
    // The formats textures are published in, in the order the dialogs have always listed them.
    static const char* const kTextureFormats[] = {"png", "jpg", "jpeg", "tif", "tiff", "bmp", "tga", "webp", "gif"};
    const QList<QByteArray> readable = QImageReader::supportedImageFormats(); // (lower case)
    QStringList             patterns;
    for (const char* format : kTextureFormats) {
        if (readable.contains(QByteArray(format))) {
            patterns << QStringLiteral("*.") + QString::fromLatin1(format);
        }
    }
    if (patterns.isEmpty()) {
        return QObject::tr("All files (*)");
    }
    return QObject::tr("Images (%1);;All files (*)").arg(patterns.join(QLatin1Char(' ')));
}

void scrollToFraction(QScrollArea* scroll, float fraction) {
    if (scroll == nullptr) {
        return;
    }
    QTimer::singleShot(0, scroll, [scroll, fraction]() {
        QScrollBar* bar = scroll->verticalScrollBar();
        bar->setValue(static_cast<int>(std::lround(std::clamp(fraction, 0.0f, 1.0f) * static_cast<float>(bar->maximum()))));
    });
}

} // namespace pose::propertyrows
