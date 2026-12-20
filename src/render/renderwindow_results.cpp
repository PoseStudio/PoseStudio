// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.

/**
 * @file renderwindow_results.cpp
 * @brief The Render window's STRIP OF RESULTS and MAKE 4 (2026-12-16): the AI Enhance pass keeps
 *        every result it has made of the render shown (EnhanceStage, THE RESULTS), and a row of
 *        small pictures under the render shows them once there are two — clicking one shows it,
 *        and puts the Strength and seed it was made at in the AI Enhance tab, so that the Render
 *        button reads it as what the tab would make. Make 4 (the tab's Variations) runs the pass
 *        at four seeds in a row (EnhanceStage::runVariations), which fill the strip as they come.
 *
 * A fixed row of buttons, one a result the stage can keep (EnhanceStage::kMostResults): the ones
 * with no result are hidden. Never made anew, so a click's own button is never deleted under it,
 * and the scripts' `render.enhance.result` n is the n-th result.
 */

#include "renderwindow.h"

#include "enhancepanel.h"
#include "enhancestage.h"

#include <QHBoxLayout>
#include <QIcon>
#include <QPixmap>
#include <QToolButton>

namespace pose {

namespace {

/// How high a result's picture is shown in the strip, in pixels.
constexpr int kStripPictureHeight = 72;

} // namespace

QWidget* RenderWindow::buildResultStrip() {
    m_strip = new QWidget(this);
    m_strip->setObjectName(QStringLiteral("RenderResultStrip"));
    auto* layout = new QHBoxLayout(m_strip);
    layout->setContentsMargins(8, 6, 8, 6);
    layout->setSpacing(6);
    for (int i = 0; i < EnhanceStage::kMostResults; ++i) {
        auto* button = new QToolButton(m_strip);
        button->setObjectName(QStringLiteral("RenderResultButton"));
        button->setCheckable(true);
        button->setToolButtonStyle(Qt::ToolButtonIconOnly);
        button->setProperty("testId", QStringLiteral("render.enhance.result"));
        button->setVisible(false);
        connect(button, &QToolButton::clicked, this, [this, i] { pickResult(i); });
        layout->addWidget(button);
        m_stripButtons.push_back(button);
    }
    layout->addStretch(1);
    m_strip->setVisible(false);
    return m_strip;
}

void RenderWindow::refreshStrip() {
    if (m_strip == nullptr) {
        return;
    }
    const int count = m_stage->resultCount();
    for (int i = 0; i < m_stripButtons.size(); ++i) {
        QToolButton*         button = m_stripButtons[i];
        const EnhanceResult* made = m_stage->result(i);
        button->setVisible(made != nullptr);
        if (made == nullptr) {
            continue;
        }
        const QImage& small = made->thumbnail;
        const int     width = small.height() > 0 ? qMax(1, small.width() * kStripPictureHeight / small.height()) : kStripPictureHeight;
        button->setIcon(QIcon(QPixmap::fromImage(small)));
        button->setIconSize(QSize(width, kStripPictureHeight));
        button->setChecked(i == m_stage->currentResult());
        QString tip = tr("Seed %1, Strength %2").arg(made->seed).arg(made->strength);
        if (made->partial) {
            tip += tr(" (stopped among its close-ups)");
        }
        tip += QChar(0x0A) + tr("Shows this result, and puts its seed and Strength in the AI Enhance tab.");
        button->setToolTip(tip);
    }
    // (One result is the picture itself: a strip of one says nothing.)
    m_strip->setVisible(count >= 2);
}

void RenderWindow::pickResult(int index) {
    const EnhanceResult* made = m_stage->result(index);
    if (made == nullptr) {
        refreshStrip(); // (the button's state put back: there is nothing to show)
        return;
    }
    const int    strength = made->strength; // (copied: the tab's settings changing is the stage's word)
    const qint64 seed = made->seed;
    m_enhance->showResultSettings(strength, seed);
    m_stage->showResult(index);
    showStatus();
}

void RenderWindow::startVariations() {
    if (busy() || !EnhancePanel::helperPresent()) {
        return;
    }
    startAiRender(4);
}

} // namespace pose
