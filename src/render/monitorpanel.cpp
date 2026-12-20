// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file monitorpanel.cpp
 * @brief The Render window's Performance tab: the sampler's readings as six graphs. See
 *        monitorpanel.h.
 */

#include "monitorpanel.h"

#include "constants.h"
#include "resourcegraph.h"
#include "resourcesampler.h"

#include <QFontMetrics>
#include <QFrame>
#include <QLabel>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace pose {

namespace {

// The three subjects' colours, on every graph: the whole computer or card (the app's accent),
// PoseStudio, the AI helper.
QColor wholeColor() {
    return QColor(QLatin1String(Constants::COLOR_ACCENT));
}
const QColor kAppColor(0xe0, 0xa8, 0x4a);
const QColor kHelperColor(0x68, 0xc0, 0x8a);
const QColor kPlainColor(0x8b, 0x8d, 0x91); // a figure with no line of its own (what the disks read and write)

constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;
const double     kNone = std::numeric_limits<double>::quiet_NaN();

/// THE SPILL: the two processes' SHARED memory on the card from which the tab says so in words —
/// on a card that HAS memory of its own (kSpillLeastCardBytes: a built-in chip's memory is all
/// shared, and that is ordinary) and with this share of it in use. (A little shared memory is
/// ordinary on any card: the buffers a program and its card both read are counted there.)
///
/// THE SHARE IS A HALF, NOT "FULL" (measured 2026-12-16 on the user's own slow AI Enhance pass,
/// a 6 GB laptop card): the AI helper held 2.0 GB of the card's own memory and 6.6 GB of shared
/// while the card as a whole stood at 4.3 of 6 GB — 70 %. A program that is refused memory of
/// the card's own takes shared memory instead, and the card is never seen full. At the 80 %
/// this rule was first given, the very case the tab was built for said nothing.
constexpr double kSpillBytes = 1.0 * kGiB;
constexpr double kSpillCardShare = 0.5;
constexpr double kSpillLeastCardBytes = 1.0 * kGiB;

/// The Messages area's text is at least this many lines tall (monitorpanel.h).
constexpr int kMessageLines = 2; // the least the area holds; a longer text makes it taller
constexpr int kMessageTextPx = 12; // (the style sheet's size for its two labels: change them together)

QString percentText(double value) {
    return MonitorPanel::tr("%1 %").arg(static_cast<int>(std::lround(value)));
}

/// Bytes as "5.8 GB" (the unit a task manager shows: 1,024 megabytes).
QString gigabytes(double bytes) {
    return MonitorPanel::tr("%1 GB").arg(bytes / kGiB, 0, 'f', 1);
}

/// Watts as "48 W".
QString watts(double value) {
    return MonitorPanel::tr("%1 W").arg(static_cast<int>(std::lround(value)));
}

/// A disk's traffic as "0.4 MB/s" or "120 MB/s" (a megabyte here is a million bytes, as disks
/// are sold and as a task manager counts their speed).
QString megabytesPerSecond(double bytes) {
    const double value = bytes * 1.0e-6;
    return MonitorPanel::tr("%1 MB/s").arg(value, 0, 'f', value < 10.0 ? 1 : 0);
}

/// The top of a power scale that holds @p most watts: the next of a few round figures.
double niceTopWatts(double most) {
    for (const double top : {15.0, 25.0, 50.0, 75.0, 100.0, 150.0, 200.0, 300.0, 450.0, 600.0, 1000.0}) {
        if (most * 1.05 <= top) {
            return top;
        }
    }
    return 2000.0;
}

/// The top of a scale that holds @p most: the next of ¼, ½, 1, 2, 4 … gigabytes.
double niceTopBytes(double most) {
    double top = 0.25 * kGiB;
    while (top < most * 1.05 && top < 1024.0 * kGiB) {
        top *= 2.0;
    }
    return top;
}

} // namespace

MonitorPanel::MonitorPanel(ResourceSampler* sampler, QWidget* parent)
    : RenderTabPage(QStringLiteral("RenderMonitorPanel"), parent), m_sampler(sampler) {
    setProperty("testId", QStringLiteral("render.monitor.panel"));
    setProperty("testValue", 0);
    // (The card first: it is what renders, and its Shared Memory graph is the one that explains
    // a slow pass. The user's order; the computer's group stood first until 2026-12-16.)
    buildCard(group(tr("Graphics Card")));
    buildComputer(group(tr("Computer")));
    finish();
    buildMessages();
    fillCards();
    connect(m_sampler, &ResourceSampler::sampled, this, &MonitorPanel::refresh);
    connect(m_sampler, &ResourceSampler::adaptersChanged, this, [this] {
        fillCards();
        refresh();
    });
}

// COMPUTER: the processor and the memory.
void MonitorPanel::buildComputer(QFormLayout* form) {
    m_cpu = new ResourceGraph(tr("Processor"), this);
    m_cpu->setToolTip(tr("How busy the processor is, all its cores together: the whole computer, and of that PoseStudio "
                         "(a Cycles render on the processor runs in it) and the AI Enhance helper."));
    m_cpu->setProperty("testId", QStringLiteral("render.monitor.graph"));
    form->addRow(m_cpu);

    m_cpuPower = new ResourceGraph(tr("CPU Power"), this);
    m_cpuPower->setToolTip(tr("The power the processor draws, in watts, where the computer keeps a meter of it. A render "
                              "on the processor takes it to its limit; a processor held well under that while it renders "
                              "is being slowed down: by heat, by a power plan, or by a laptop running on its battery."));
    m_cpuPower->setProperty("testId", QStringLiteral("render.monitor.graph"));
    form->addRow(m_cpuPower);

    m_memory = new ResourceGraph(tr("Memory"), this);
    m_memory->setToolTip(tr("The computer's memory in use, of all it has: by every program, by PoseStudio and by the AI "
                            "Enhance helper."));
    m_memory->setProperty("testId", QStringLiteral("render.monitor.graph"));
    form->addRow(m_memory);

    m_disk = new ResourceGraph(tr("Disk"), this);
    m_disk->setToolTip(tr("How busy the busiest disk is (the share of the time it is at work), and what is read from "
                          "and written to all the disks. A model being loaded reads a great deal for a few seconds. A "
                          "disk that stays busy while a render crawls and the memory is full means the computer has "
                          "run out of memory and is using the disk in its place."));
    m_disk->setProperty("testId", QStringLiteral("render.monitor.graph"));
    form->addRow(m_disk);
}

// GRAPHICS CARD: which card, how busy it is, its own memory, the computer's memory it borrows,
// its temperature, the power it draws.
void MonitorPanel::buildCard(QFormLayout* form) {
    m_card = new MenuPickerButton(this);
    m_card->setToolTip(tr("The graphics card the graphs below show. The card with the most memory of its own is first."));
    m_card->setProperty("testId", QStringLiteral("render.monitor.card"));
    m_card->setItems({{QStringLiteral("—"), false, QString()}});
    // (No label beside it: the group is named "Graphics Card", and the list reads as a card.)
    propertyrows::stylePickerField(m_card);
    form->addRow(m_card);
    connect(m_card, &MenuPickerButton::currentChanged, this, [this](int index) {
        m_cardIndex = index;
        refresh();
    });

    m_cardBusy = new ResourceGraph(tr("Load"), this);
    m_cardBusy->setToolTip(tr("How busy the card is: its busiest part, as a task manager shows it. A render on this card "
                              "keeps it near 100 %; a card that stays idle while a render runs is not the one rendering."));
    m_cardBusy->setProperty("testId", QStringLiteral("render.monitor.graph"));
    form->addRow(m_cardBusy);

    m_cardMemory = new ResourceGraph(tr("Video Memory"), this);
    m_cardMemory->setToolTip(tr("The card's own memory in use, of all it has: by every program, by PoseStudio (the "
                                "viewport, a Cycles render) and by the AI Enhance helper (its model)."));
    m_cardMemory->setProperty("testId", QStringLiteral("render.monitor.graph"));
    form->addRow(m_cardMemory);

    m_cardShared = new ResourceGraph(tr("Shared Memory"), this);
    m_cardShared->setToolTip(tr("The computer's memory the card is using in place of its own. A little is ordinary. A lot, "
                                "with the card's own memory full, means the work no longer fits the card: it goes on, many "
                                "times slower."));
    m_cardShared->setProperty("testId", QStringLiteral("render.monitor.graph"));
    form->addRow(m_cardShared);

    m_cardTemperature = new ResourceGraph(tr("GPU Temperature"), this);
    m_cardTemperature->setToolTip(tr("The temperature of the card's graphics processor, where its driver says it."));
    m_cardTemperature->setProperty("testId", QStringLiteral("render.monitor.graph"));
    form->addRow(m_cardTemperature);

    m_cardPower = new ResourceGraph(tr("GPU Power"), this);
    m_cardPower->setToolTip(tr("The power the card draws, in watts, where its driver says it."));
    m_cardPower->setProperty("testId", QStringLiteral("render.monitor.graph"));
    form->addRow(m_cardPower);
}

// MESSAGES: what the tab says in words, in an area pinned under the scroll column. It is as tall
// as its text asks (kMessageLines lines at least) and grows UPWARD, over the end of the scroll
// column: a warning that comes, goes or runs long moves no graph.
void MonitorPanel::buildMessages() {
    m_messages = new QFrame(this);
    m_messages->setObjectName(QStringLiteral("RenderMonitorMessages"));
    m_messages->setProperty("testId", QStringLiteral("render.monitor.messages"));
    auto* column = new QVBoxLayout(m_messages);
    column->setContentsMargins(14, 8, 14, 10);
    column->setSpacing(4);

    auto* title = new QLabel(tr("Messages"), m_messages);
    title->setObjectName(QStringLiteral("RenderMonitorMessagesTitle"));
    column->addWidget(title);

    m_note = new QLabel(m_messages);
    m_note->setObjectName(QStringLiteral("RenderMonitorNote"));
    m_note->setWordWrap(true);
    m_note->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_note->setProperty("testId", QStringLiteral("render.monitor.note"));
    m_note->setProperty("testValue", 0);
    m_note->setVisible(false);
    column->addWidget(m_note, 1);

    m_cost = new QLabel(m_messages);
    m_cost->setObjectName(QStringLiteral("RenderMonitorStatus"));
    m_cost->setWordWrap(true);
    m_cost->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    column->addWidget(m_cost, 1);

    // (Its title and kMessageLines lines of text at the least; its layout's height for its width
    // beyond that, since its two labels wrap.)
    QFont text = font();
    text.setPixelSize(kMessageTextPx);
    const QFontMetrics metrics(text);
    m_messages->setMinimumHeight(column->contentsMargins().top() + column->contentsMargins().bottom() + metrics.height() +
                                 column->spacing() + kMessageLines * metrics.lineSpacing());
    // (Under the scroll column, in the page's own layout: it does not scroll.)
    // No taller than its text asks: the graphs' column takes all the rest.
    m_messages->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    if (auto* page = qobject_cast<QVBoxLayout*>(layout())) {
        page->setStretch(0, 1);
        page->addWidget(m_messages, 0);
    }
}

void MonitorPanel::showMessages(const QStringList& warnings) {
    const bool any = !warnings.isEmpty();
    m_note->setText(warnings.join(QStringLiteral("\n")));
    m_note->setVisible(any);
    m_note->setProperty("testValue", static_cast<int>(warnings.size()));
    m_cost->setVisible(!any);
}

void MonitorPanel::fillCards() {
    const std::vector<ResourceAdapter>& adapters = m_sampler->adapters();
    QList<MenuPickerButton::Item>       items;
    for (const ResourceAdapter& adapter : adapters) {
        QString label = QString::fromStdString(adapter.name);
        if (adapter.dedicatedBytes > 0) {
            label = tr("%1  (%2)").arg(label, gigabytes(static_cast<double>(adapter.dedicatedBytes)));
        }
        items.push_back({label, false, QString()});
    }
    if (items.isEmpty()) {
        items.push_back({QStringLiteral("—"), false, QString()});
    }
    m_card->setItems(items);
    m_cardIndex = std::clamp(m_cardIndex, 0, static_cast<int>(items.size()) - 1);
    m_card->setCurrentIndex(m_cardIndex);
    // (One card: the list names it and has nothing to choose.)
    m_card->setEnabled(adapters.size() > 1);
}

void MonitorPanel::showEvent(QShowEvent* event) {
    RenderTabPage::showEvent(event);
    refresh();
}

void MonitorPanel::applyScrollLever() {
    // (A developer lever for the UI shot — the tab is taller than a window:
    // POSESTUDIO_MONITOR_SCROLL=<0..1> scrolls it that fraction of the way down, after every
    // refresh. The Cartoon tab's POSESTUDIO_CARTOON_SCROLL is its twin.)
    static const float fraction =
        qEnvironmentVariableIsSet("POSESTUDIO_MONITOR_SCROLL") ? qEnvironmentVariable("POSESTUDIO_MONITOR_SCROLL").toFloat() : -1.0f;
    if (fraction >= 0.0f) {
        propertyrows::scrollToFraction(scrollArea(), fraction);
    }
}

void MonitorPanel::refresh() {
    // (A script's reading, whichever tab is in front: how many readings are kept.)
    setProperty("testValue", static_cast<int>(m_sampler->history().size()));
    if (!isVisible()) {
        return; // (a tab that is not in front draws nothing: the readings wait in the sampler)
    }
    applyScrollLever();
    ResourceGraph* const graphs[] = {m_cpu,      m_cpuPower,   m_memory,     m_disk,           m_cardBusy,
                                     m_cardMemory, m_cardShared, m_cardTemperature, m_cardPower};
    if (ResourceSampler::disabled()) {
        for (ResourceGraph* graph : graphs) {
            graph->setUnavailable(tr("Monitoring is switched off for this run"));
        }
        m_cost->setText(tr("Monitoring is switched off for this run of PoseStudio."));
        showMessages({});
        return;
    }
    const ResourceHistory& history = m_sampler->history();
    const double           step = m_sampler->intervalSeconds();
    m_cost->setText(tr("Nothing to report. Read %1 in the background; the last reading took %2 ms.")
                        .arg(std::abs(step - 1.0) < 1.0e-6 ? tr("once a second")
                                                           : tr("every %1 ms").arg(static_cast<int>(std::lround(step * 1000.0))))
                        .arg(m_sampler->lastReadMs(), 0, 'f', 1));
    if (history.empty()) {
        for (ResourceGraph* graph : graphs) {
            graph->setUnavailable(tr("Reading…"));
        }
        showMessages({});
        return;
    }

    // THE TIME SHOWN: from a little before the last render or pass began until now, and with
    // none the last minute (resourceSpanShown); the readings in it, with the one before (a line
    // enters the field from its left edge). The word at the left says how long that is.
    const ResourceSpan    span = resourceSpanShown(history);
    const double          to = span.to;
    const double          from = span.from;
    const double          shown = to - from;
    const QString         spanText = shown < 100.0 ? tr("%1 s").arg(static_cast<int>(std::lround(shown)))
                                                   : tr("%1 min").arg(shown / 60.0, 0, 'f', 1);
    const double          breakSeconds = step * 2.5;
    std::size_t           first = history.size() - 1;
    while (first > 0 && history.at(first).seconds >= from) {
        --first;
    }
    QVector<ResourceGraph::Marker> markers;
    for (const ResourceMarker& marker : history.markers()) {
        if (marker.seconds >= from && marker.seconds <= to) {
            markers.push_back({marker.seconds, QString::fromStdString(marker.text)});
        }
    }
    const ResourceSample& latest = history.newest();
    const int             card = m_cardIndex;
    const bool            hasCard = card >= 0 && card < latest.cardCount;

    // One line's points: @p value of every reading shown (not a number where it was not read).
    const auto points = [&](const std::function<double(const ResourceSample&)>& value) {
        QVector<QPointF> out;
        out.reserve(static_cast<qsizetype>(history.size() - first));
        for (std::size_t i = first; i < history.size(); ++i) {
            const ResourceSample& sample = history.at(i);
            out.push_back(QPointF(sample.seconds, value(sample)));
        }
        return out;
    };
    const auto anyNumber = [](const QVector<QPointF>& line) {
        return std::any_of(line.begin(), line.end(), [](const QPointF& point) { return std::isfinite(point.y()); });
    };
    const auto mostOf = [](const QVector<QPointF>& line) {
        double most = 0.0;
        for (const QPointF& point : line) {
            if (std::isfinite(point.y())) {
                most = std::max(most, point.y());
            }
        }
        return most;
    };
    // A graph of three lines — the whole, PoseStudio's, the helper's — or the word for none.
    const auto show = [&](ResourceGraph* graph, const QVector<QPointF>& whole, const QVector<QPointF>& app,
                          const QVector<QPointF>& helper, const QString& wholeNow, const QString& appNow,
                          const QString& helperNow, double top, const QString& topText) {
        if (!anyNumber(whole) && !anyNumber(app) && !anyNumber(helper)) {
            graph->setUnavailable(history.size() < 2 ? tr("Reading…") : tr("Not available on this computer"));
            return;
        }
        QVector<ResourceGraph::Line> lines;
        lines.push_back({wholeColor(), wholeNow, whole, true});
        lines.push_back({kAppColor, appNow, app, false});
        lines.push_back({kHelperColor, helperNow, helper, false});
        graph->setData(lines, from, to, top, topText, spanText, markers, breakSeconds);
    };
    // A graph of ONE line (a power, a temperature, the disks) with any figures that have no line
    // of their own under it, or @p none where nothing in the time shown was read.
    const auto showOne = [&](ResourceGraph* graph, const QVector<QPointF>& line, const QString& now, double top,
                             const QString& topText, const QString& none, const QStringList& figures = {}) {
        if (!anyNumber(line)) {
            graph->setUnavailable(history.size() < 2 ? tr("Reading…") : none);
            return;
        }
        QVector<ResourceGraph::Line> lines;
        lines.push_back({wholeColor(), now, line, true});
        for (const QString& figure : figures) {
            lines.push_back({kPlainColor, figure, {}, false});
        }
        graph->setData(lines, from, to, top, topText, spanText, markers, breakSeconds);
    };
    const QString appName = tr("PoseStudio %1");
    const QString helperName = tr("AI helper %1");

    // THE PROCESSOR.
    show(m_cpu, points([](const ResourceSample& s) { return s.cpuValid ? static_cast<double>(s.cpuPercent) : kNone; }),
         points([](const ResourceSample& s) { return s.app.valid ? static_cast<double>(s.app.cpuPercent) : kNone; }),
         points([](const ResourceSample& s) { return s.helper.valid ? static_cast<double>(s.helper.cpuPercent) : kNone; }),
         latest.cpuValid ? percentText(latest.cpuPercent) : QString(),
         latest.app.valid ? appName.arg(percentText(latest.app.cpuPercent)) : QString(),
         latest.helper.valid ? helperName.arg(percentText(latest.helper.cpuPercent)) : QString(), 100.0, percentText(100.0));

    // THE PROCESSOR'S POWER (its scale: a round figure over the most in the time shown).
    const QVector<QPointF> cpuPower =
        points([](const ResourceSample& s) { return s.cpuPowerValid ? static_cast<double>(s.cpuPowerWatts) : kNone; });
    showOne(m_cpuPower, cpuPower, latest.cpuPowerValid ? watts(latest.cpuPowerWatts) : QString(), niceTopWatts(mostOf(cpuPower)),
            watts(niceTopWatts(mostOf(cpuPower))), tr("This computer does not say"));

    // THE DISKS: the busiest one's active time, with what all of them read and write.
    showOne(m_disk, points([](const ResourceSample& s) { return s.diskValid ? static_cast<double>(s.diskBusyPercent) : kNone; }),
            latest.diskValid ? percentText(latest.diskBusyPercent) : QString(), 100.0, percentText(100.0),
            tr("Not available on this computer"),
            latest.diskValid ? QStringList{tr("Read %1").arg(megabytesPerSecond(latest.diskReadBytesPerSecond)),
                                           tr("Write %1").arg(megabytesPerSecond(latest.diskWriteBytesPerSecond))}
                             : QStringList());

    // THE MEMORY.
    const double memoryTop = latest.memoryValid && latest.memoryTotalBytes > 0 ? static_cast<double>(latest.memoryTotalBytes) : 0.0;
    const QVector<QPointF> memoryWhole =
        points([](const ResourceSample& s) { return s.memoryValid ? static_cast<double>(s.memoryBytes) : kNone; });
    show(m_memory, memoryWhole,
         points([](const ResourceSample& s) { return s.app.valid ? static_cast<double>(s.app.memoryBytes) : kNone; }),
         points([](const ResourceSample& s) { return s.helper.valid ? static_cast<double>(s.helper.memoryBytes) : kNone; }),
         latest.memoryValid ? tr("%1 / %2").arg(QString::number(static_cast<double>(latest.memoryBytes) / kGiB, 'f', 1),
                                               gigabytes(static_cast<double>(latest.memoryTotalBytes)))
                            : QString(),
         latest.app.valid ? appName.arg(gigabytes(static_cast<double>(latest.app.memoryBytes))) : QString(),
         latest.helper.valid ? helperName.arg(gigabytes(static_cast<double>(latest.helper.memoryBytes))) : QString(),
         memoryTop > 0.0 ? memoryTop : niceTopBytes(mostOf(memoryWhole)),
         gigabytes(memoryTop > 0.0 ? memoryTop : niceTopBytes(mostOf(memoryWhole))));

    // THE CARD.
    if (!hasCard) {
        for (ResourceGraph* graph : {m_cardBusy, m_cardMemory, m_cardShared, m_cardTemperature, m_cardPower}) {
            graph->setUnavailable(tr("No graphics card to read on this computer"));
        }
        showMessages({});
        return;
    }
    const ResourceCard&                 now = latest.cards[card];
    const std::vector<ResourceAdapter>& adapters = m_sampler->adapters();
    const double cardTotal = static_cast<std::size_t>(card) < adapters.size() ? static_cast<double>(adapters[static_cast<std::size_t>(card)].dedicatedBytes) : 0.0;
    const auto   ofCard = [card](const ResourceSample& s) -> const ResourceCard* { return card < s.cardCount ? &s.cards[card] : nullptr; };

    show(m_cardBusy,
         points([&](const ResourceSample& s) { const ResourceCard* c = ofCard(s); return c && c->busyValid ? static_cast<double>(c->busyPercent) : kNone; }),
         points([&](const ResourceSample& s) { const ResourceCard* c = ofCard(s); return c && c->busyValid && c->app.valid && c->app.busyValid ? static_cast<double>(c->app.busyPercent) : kNone; }),
         points([&](const ResourceSample& s) { const ResourceCard* c = ofCard(s); return c && c->busyValid && c->helper.valid && c->helper.busyValid ? static_cast<double>(c->helper.busyPercent) : kNone; }),
         now.busyValid ? percentText(now.busyPercent) : QString(),
         now.busyValid && now.app.valid && now.app.busyValid ? appName.arg(percentText(now.app.busyPercent)) : QString(),
         now.busyValid && now.helper.valid && now.helper.busyValid ? helperName.arg(percentText(now.helper.busyPercent)) : QString(), 100.0,
         percentText(100.0));

    const QVector<QPointF> dedicated =
        points([&](const ResourceSample& s) { const ResourceCard* c = ofCard(s); return c && c->memoryValid ? static_cast<double>(c->dedicatedBytes) : kNone; });
    const double dedicatedTop = cardTotal > 0.0 ? cardTotal : niceTopBytes(mostOf(dedicated));
    show(m_cardMemory, dedicated,
         points([&](const ResourceSample& s) { const ResourceCard* c = ofCard(s); return c && c->memoryValid && c->app.valid ? static_cast<double>(c->app.dedicatedBytes) : kNone; }),
         points([&](const ResourceSample& s) { const ResourceCard* c = ofCard(s); return c && c->memoryValid && c->helper.valid ? static_cast<double>(c->helper.dedicatedBytes) : kNone; }),
         now.memoryValid ? (cardTotal > 0.0 ? tr("%1 / %2").arg(QString::number(static_cast<double>(now.dedicatedBytes) / kGiB, 'f', 1), gigabytes(cardTotal))
                                            : gigabytes(static_cast<double>(now.dedicatedBytes)))
                         : QString(),
         now.memoryValid && now.app.valid ? appName.arg(gigabytes(static_cast<double>(now.app.dedicatedBytes))) : QString(),
         now.memoryValid && now.helper.valid ? helperName.arg(gigabytes(static_cast<double>(now.helper.dedicatedBytes))) : QString(),
         dedicatedTop, gigabytes(dedicatedTop));

    const QVector<QPointF> shared =
        points([&](const ResourceSample& s) { const ResourceCard* c = ofCard(s); return c && c->memoryValid ? static_cast<double>(c->sharedBytes) : kNone; });
    const double sharedTop = niceTopBytes(mostOf(shared));
    show(m_cardShared, shared,
         points([&](const ResourceSample& s) { const ResourceCard* c = ofCard(s); return c && c->memoryValid && c->app.valid ? static_cast<double>(c->app.sharedBytes) : kNone; }),
         points([&](const ResourceSample& s) { const ResourceCard* c = ofCard(s); return c && c->memoryValid && c->helper.valid ? static_cast<double>(c->helper.sharedBytes) : kNone; }),
         now.memoryValid ? gigabytes(static_cast<double>(now.sharedBytes)) : QString(),
         now.memoryValid && now.app.valid ? appName.arg(gigabytes(static_cast<double>(now.app.sharedBytes))) : QString(),
         now.memoryValid && now.helper.valid ? helperName.arg(gigabytes(static_cast<double>(now.helper.sharedBytes))) : QString(),
         sharedTop, gigabytes(sharedTop));

    // THE SPILL, said in words: PoseStudio's and the helper's work out of the card's own memory.
    const double spilled = (now.app.valid ? static_cast<double>(now.app.sharedBytes) : 0.0) +
                           (now.helper.valid ? static_cast<double>(now.helper.sharedBytes) : 0.0);
    const bool   spilling = now.memoryValid && cardTotal >= kSpillLeastCardBytes && spilled >= kSpillBytes &&
                            static_cast<double>(now.dedicatedBytes) >= kSpillCardShare * cardTotal;
    QStringList warnings;
    if (spilling) {
        warnings << tr("%1 of this work does not fit in the card's own memory and is running from the computer's "
                       "memory, many times slower. Render smaller, or untick Full resolution on the AI Enhance tab.")
                        .arg(gigabytes(spilled));
    }
    showMessages(warnings);

    // THE CARD'S TEMPERATURE, AND ITS POWER.
    showOne(m_cardTemperature,
            points([&](const ResourceSample& s) { const ResourceCard* c = ofCard(s); return c && c->temperatureValid ? static_cast<double>(c->temperatureC) : kNone; }),
            now.temperatureValid ? tr("%1 °C").arg(static_cast<int>(std::lround(now.temperatureC))) : QString(), 100.0,
            tr("100 °C"), tr("This card's driver does not say"));
    const QVector<QPointF> cardPower =
        points([&](const ResourceSample& s) { const ResourceCard* c = ofCard(s); return c && c->powerValid ? static_cast<double>(c->powerWatts) : kNone; });
    showOne(m_cardPower, cardPower, now.powerValid ? watts(now.powerWatts) : QString(), niceTopWatts(mostOf(cardPower)),
            watts(niceTopWatts(mostOf(cardPower))), tr("This card's driver does not say"));
}

} // namespace pose
