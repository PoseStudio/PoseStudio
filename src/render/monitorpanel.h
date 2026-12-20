// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file monitorpanel.h
 * @brief THE PERFORMANCE TAB of the Render window ("monitor" in the code's names and its test
 *        ids): what the computer is doing while it renders, as graphs over time — the processor,
 *        the memory, and a graphics card's load, memory and temperature — each with PoseStudio's
 *        own share and the AI helper's beside the whole.
 *
 * WHY IT IS THERE. A render that crawls or fails is nearly always the computer running out of
 * something, and nothing in the window said of what: a graphics card whose own memory is full
 * goes on working out of the computer's memory at a fraction of its speed (SHARED memory — the
 * tab says so in words when it sees it), a render on the wrong card shows as an idle one, an
 * AI Enhance pass that will not fit shows its helper's memory climbing to the card's top.
 *
 * WHAT IT DRAWS is the sampler's (monitor/resourcesampler.h): this tab reads its history and
 * owns no reading of its own. THE SAMPLER RUNS WHETHER OR NOT THIS TAB IS IN FRONT (the Render
 * window starts and stops it: while the window is shown or anything renders), so the graphs have
 * no gap for the time another tab was looked at; this tab only DRAWS while it is in front — a
 * hidden tab does nothing at a reading.
 *
 * THE TAB HAS NO RENDER OF ITS OWN: the window hides its footer (Render, Compare, Save Image)
 * while this tab is in front. Esc still stops what runs.
 *
 * WHAT THE TAB SAYS IN WORDS HAS A PLACE OF ITS OWN: the MESSAGES area, pinned under the graphs'
 * scroll column. It is as tall as its text asks (kMessageLines lines at least) and grows upward,
 * over the end of the scroll column — a warning that comes, goes or runs long moves no graph.
 * (It stood between two graphs first and pushed the ones below it down; then pinned at the bottom
 * at a fixed height; then as the tab's first group; the user's last word was the bottom, free to
 * grow.) Every warning is shown there, one under the other; with none, the area holds the tab's
 * one line about itself (how often it reads, what a reading took).
 *
 * HOW MUCH TIME THE GRAPHS SHOW IS NOT A SETTING: from a few seconds before the last render or
 * AI pass began until now, and before any, the last minute (resourceSpanShown, resourcesample.h).
 * A Span list of 1 / 5 / 30 minutes stood here first; it was one more thing to set for a question
 * the tab can answer itself.
 *
 * Three subjects, three colours, on every graph: the whole computer or card (the accent blue,
 * tinted underneath), PoseStudio (amber), the AI helper (green). A number the computer does not
 * give is "not available", never a guess.
 */

#ifndef MONITORPANEL_H
#define MONITORPANEL_H

#include "rendertabpage.h"

#include <QStringList>
#include <QVector>

class QFrame;
class QLabel;

namespace pose {

class MenuPickerButton;
class ResourceGraph;
class ResourceSampler;

class MonitorPanel : public RenderTabPage {
    Q_OBJECT

public:
    /// @p sampler: whose readings the tab draws (the window's; outlives the tab).
    MonitorPanel(ResourceSampler* sampler, QWidget* parent);

protected:
    void showEvent(QShowEvent* event) override;

private:
    void buildComputer(QFormLayout* form);
    void buildCard(QFormLayout* form);
    void buildMessages();
    /// The Messages area's text: @p warnings, or with none the tab's line about itself.
    void showMessages(const QStringList& warnings);
    /// The cards' list, from the sampler's cards (the one shown kept, by its place).
    void fillCards();
    /// The UI shot's developer lever (POSESTUDIO_MONITOR_SCROLL): the tab scrolled for a picture.
    void applyScrollLever();
    /// The graphs redrawn from the sampler's readings — nothing while the tab is not shown.
    void refresh();

    ResourceSampler*  m_sampler = nullptr;
    MenuPickerButton* m_card = nullptr;
    ResourceGraph*    m_cpu = nullptr;
    ResourceGraph*    m_cpuPower = nullptr;
    ResourceGraph*    m_memory = nullptr;
    ResourceGraph*    m_disk = nullptr;
    ResourceGraph*    m_cardBusy = nullptr;
    ResourceGraph*    m_cardMemory = nullptr;
    ResourceGraph*    m_cardShared = nullptr;
    ResourceGraph*    m_cardTemperature = nullptr;
    ResourceGraph*    m_cardPower = nullptr;
    QFrame*           m_messages = nullptr; // the Messages area, under the scroll column
    QLabel*           m_note = nullptr; // its warnings (shown when there is one)
    QLabel*           m_cost = nullptr; // what the monitoring itself takes (shown with no warning)
    int               m_cardIndex = 0;  // which of the sampler's cards the card graphs show
};

} // namespace pose

#endif // MONITORPANEL_H
