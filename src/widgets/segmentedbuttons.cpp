// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file segmentedbuttons.cpp
 * @brief Implementation of SegmentedButtons. See segmentedbuttons.h.
 */

#include "segmentedbuttons.h"

#include <QHBoxLayout>
#include <QToolButton>

#include <algorithm>

namespace pose {

SegmentedButtons::SegmentedButtons(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("SegmentedButtons"));
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0); // (the segments share their borders: the style sheet draws a middle one's left edge none)
}

void SegmentedButtons::setItems(const QStringList& labels, const QStringList& toolTips) {
    for (QToolButton* button : m_buttons) {
        button->deleteLater();
    }
    m_buttons.clear();
    auto* row = static_cast<QHBoxLayout*>(layout());
    for (int i = 0; i < labels.size(); ++i) {
        auto* button = new QToolButton(this);
        button->setText(labels[i]);
        button->setCheckable(true);
        button->setCursor(Qt::PointingHandCursor);
        button->setToolButtonStyle(Qt::ToolButtonTextOnly);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed); // (the field's width shared)
        if (i < toolTips.size()) {
            button->setToolTip(toolTips[i]);
        }
        const char* segment = labels.size() == 1 ? "only" : i == 0 ? "first" : i == labels.size() - 1 ? "last" : "middle";
        button->setProperty("segment", QString::fromLatin1(segment));
        connect(button, &QToolButton::clicked, this, [this, i]() { choose(i); });
        row->addWidget(button, 1);
        m_buttons.push_back(button);
    }
    m_current = -1;
    setCurrentIndex(0);
}

void SegmentedButtons::setCurrentIndex(int index) {
    if (m_buttons.empty()) {
        m_current = 0;
        return;
    }
    index = std::clamp(index, 0, count() - 1);
    m_current = index;
    for (int i = 0; i < count(); ++i) {
        m_buttons[static_cast<std::size_t>(i)]->setChecked(i == index); // (setChecked emits toggled, not clicked)
    }
}

void SegmentedButtons::choose(int index) {
    if (index < 0 || index >= count()) {
        return;
    }
    const bool changed = index != m_current;
    setCurrentIndex(index); // (a click on the lit one unchecks it: lit again)
    if (changed) {
        emit currentChanged(index);
    }
}

} // namespace pose
