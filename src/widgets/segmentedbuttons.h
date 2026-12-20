// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file segmentedbuttons.h
 * @brief A SEGMENTED CHOICE: a few words side by side in one rounded field, one of them lit —
 *        for a choice of two or three that reads best seen all at once (the Environment tab's
 *        backdrop fill: Solid | Linear | Radial), where a MenuPickerButton would hide the others.
 *
 * The buttons are checkable QToolButtons in an exclusive group, named #SegmentedButtons'
 * children and marked with the dynamic property `segment` (first / middle / last), which the
 * style sheet rounds the ends by (global.qss). setCurrentIndex is silent; a user's click — or
 * choose(), the same thing for a scripted test (`ui call <id> <n> choose <index>`) — emits
 * currentChanged.
 */

#ifndef SEGMENTEDBUTTONS_H
#define SEGMENTEDBUTTONS_H

#include <QStringList>
#include <QWidget>

#include <vector>

class QToolButton;

namespace pose {

class SegmentedButtons : public QWidget {
    Q_OBJECT
public:
    explicit SegmentedButtons(QWidget* parent = nullptr);

    /// Replaces the choices (each with its tooltip, by index; fewer tooltips than labels leave
    /// the rest without). The current index resets to 0 (no signal).
    void setItems(const QStringList& labels, const QStringList& toolTips = {});
    int  count() const { return static_cast<int>(m_buttons.size()); }

    /// Programmatic selection: lights the choice WITHOUT emitting currentChanged.
    void setCurrentIndex(int index);
    int  currentIndex() const { return m_current; }

public slots:
    /// As a click on choice @p index does (emits currentChanged when it changes the choice).
    void choose(int index);

signals:
    /// A user's pick of another choice.
    void currentChanged(int index);

private:
    std::vector<QToolButton*> m_buttons;
    int                       m_current = 0;
};

} // namespace pose

#endif // SEGMENTEDBUTTONS_H
