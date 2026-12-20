// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file whatsnewdialog.cpp
 * @brief The "What's New" window (see whatsnewdialog.h).
 */

#include "whatsnewdialog.h"

#include "constants.h"
#include "helpwindow.h"
#include "preferencesmanager.h"
#include "runmode.h"

#include <QApplication>
#include <QCheckBox>
#include <QDate>
#include <QDesktopServices>
#include <QTimer>
#include <QHBoxLayout>
#include <QPushButton>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextCursor>
#include <QTextList>
#include <QTextDocument>
#include <QUrl>
#include <QVBoxLayout>
#include <QtGlobal>

#include <algorithm>

namespace {

constexpr const char* kChangelogFile = "changelog.md";
/// THE RELEASES BEFORE THE RUNNING ONE that the window also shows, each under an "Also new in"
/// heading (see the constructor): at most kPreviousReleasesShown of them, and each only while it
/// FOLLOWED CLOSELY — it came out no more than kPreviousReleaseWithinDays before the release
/// shown above it (the dates are the changelog headings' own). A point release that follows a
/// big one by days — 0.4.1 (VR) a day after 0.4.0 (FBX characters), 0.4.3 (the Soft Body tab,
/// the group dials, the fixes) two days after 0.4.2 (glTF / USD / VRM, Gaussian splats, the soft
/// body), 0.4.4 (the Materials tab, the character shapes) three days after 0.4.3 — must not hide
/// the big one from whoever skips straight to the newest; a release that comes weeks after the
/// last shows itself alone, the one before it being old news by then. Decided by the dates, so
/// that nothing here has to be remembered and edited when a version is released (it was a
/// constant, "0 once the previous release is old news").
constexpr int kPreviousReleasesShown = 1;
constexpr int kPreviousReleaseWithinDays = 7;

/// The one window open at a time (Help → What's New… raises it instead of stacking a second).
QPointer<WhatsNewDialog> g_open;

/// The embedded changelog (the manual's copy, a third of a megabyte), as lines.
QStringList changelogLines() {
    HelpManual manual;
    return manual.markdownOf(QLatin1String(kChangelogFile)).split(QLatin1Char('\n'));
}

/// True when @p line (trimmed) is the heading of a release's section: @p heading — `## [x.y.z]`
/// — followed by nothing, or by something that is no letter or digit.
bool isReleaseHeading(const QString& line, const QString& heading) {
    return line.startsWith(heading) && (line.size() == heading.size() || !line.at(heading.size()).isLetterOrNumber());
}

/// The release the changelog lists right after @p version's section (the one before it in
/// time), or "" when @p version is the oldest or absent — the "Also new in" section's source.
QString releaseBeforeIn(const QStringList& lines, const QString& version) {
    // The changelog lists releases newest first: the next `## [x.y.z]` heading after @p version's.
    const QString heading = QStringLiteral("## [%1]").arg(version);
    bool          found = false;
    for (const QString& raw : lines) {
        const QString line = raw.trimmed();
        if (!line.startsWith(QLatin1String("## ["))) {
            continue;
        }
        if (!found) {
            found = isReleaseHeading(line, heading);
            continue;
        }
        const int close = line.indexOf(QLatin1Char(']'));
        const QString next = close > 4 ? line.mid(4, close - 4) : QString();
        if (!next.isEmpty() && next.at(0).isDigit()) { // (never "Unreleased")
            return next;
        }
    }
    return QString();
}

/// True when the release dated @p earlier came out closely before the one dated @p later (see
/// kPreviousReleaseWithinDays). The dates are a changelog heading's ("2026-11-10"); one that is
/// missing or does not read as a date says nothing, and the answer is no.
bool followedClosely(const QString& earlier, const QString& later) {
    const QDate from = QDate::fromString(earlier, Qt::ISODate);
    const QDate to = QDate::fromString(later, Qt::ISODate);
    return from.isValid() && to.isValid() && from <= to && from.daysTo(to) <= kPreviousReleaseWithinDays;
}

/// WhatsNewDialog::notesFor() on the changelog's lines.
QString notesIn(const QStringList& lines, const QString& version, QString* dateOut) {
    // The changelog keeps one `## [x.y.z] - date` section per release (Keep a Changelog); the
    // section runs to the next `## ` heading. The embedded copy is the manual's.
    const QString heading = QStringLiteral("## [%1]").arg(version);
    int from = -1;
    for (int i = 0; i < lines.size(); ++i) {
        const QString line = lines.at(i).trimmed();
        if (isReleaseHeading(line, heading)) {
            from = i;
            if (dateOut != nullptr) {
                const int dash = line.indexOf(QLatin1String(" - "), heading.size());
                *dateOut = dash >= 0 ? line.mid(dash + 3).trimmed() : QString();
            }
            break;
        }
    }
    if (from < 0) {
        return QString();
    }
    QStringList section;
    for (int i = from + 1; i < lines.size(); ++i) {
        if (lines.at(i).startsWith(QLatin1String("## "))) {
            break;
        }
        section.append(lines.at(i));
    }
    return section.join(QLatin1Char('\n')).trimmed();
}

} // namespace

WhatsNewDialog::WhatsNewDialog(QWidget* owner) : QDialog(owner), m_owner(owner) {
    setObjectName(QStringLiteral("WhatsNewDialog"));
    setWindowTitle(tr("What's New in PoseStudio %1").arg(QLatin1String(Constants::APP_VERSION)));
    setAttribute(Qt::WA_DeleteOnClose);
    setModal(false);
    resize(640, 560);
    m_manual.load(); // (the manifest: a link from the notes to a manual page opens that page)

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // THE NOTES: the running version's CHANGELOG section under a title, rendered and styled as
    // the manual renders its pages (the same headings, links, code and tables), scrollable.
    m_browser = new QTextBrowser(this);
    m_browser->setObjectName(QStringLiteral("WhatsNewBrowser"));
    m_browser->setFrameShape(QFrame::NoFrame);
    m_browser->setOpenLinks(false); // every link goes through onAnchorClicked
    m_browser->setOpenExternalLinks(false);
    m_browser->setReadOnly(true);
    m_browser->document()->setDocumentMargin(24.0);
    connect(m_browser, &QTextBrowser::anchorClicked, this, &WhatsNewDialog::onAnchorClicked);
    layout->addWidget(m_browser, 1);

    QString           date;
    const QString     version = QLatin1String(Constants::APP_VERSION);
    const QStringList changelog = changelogLines(); // (read once for everything the window shows)
    const QString     notes = notesIn(changelog, version, &date);
    QString           markdown = QStringLiteral("# %1\n\n").arg(tr("What's New in PoseStudio %1").arg(version));
    if (!date.isEmpty()) {
        markdown += tr("*Released %1*\n\n").arg(date);
    }
    if (notes.isEmpty()) {
        markdown += tr("This build has no release notes section in its changelog yet. "
                       "The full history is in the manual's *What's New* page.");
    } else {
        markdown += notes;
    }
    // THE RELEASES BEFORE IT, each under its own heading, while each followed closely (see
    // kPreviousReleasesShown): a point release that follows a big one by a day (0.4.1's VR after
    // 0.4.0's FBX characters) must not hide the big one from whoever skipped straight to it.
    QString previous = version;
    QString shownDate = date; // the date of the release last added to the window
    for (int i = 0; i < kPreviousReleasesShown; ++i) {
        previous = releaseBeforeIn(changelog, previous);
        if (previous.isEmpty()) {
            break;
        }
        QString       previousDate;
        const QString previousNotes = notesIn(changelog, previous, &previousDate);
        if (previousNotes.isEmpty() || !followedClosely(previousDate, shownDate)) {
            break;
        }
        shownDate = previousDate;
        markdown += QStringLiteral("\n\n---\n\n## ") + tr("Also new in %1").arg(previous) + QStringLiteral("\n\n");
        if (!previousDate.isEmpty()) {
            markdown += tr("*Released %1*\n\n").arg(previousDate);
        }
        // The section's own `### Added` / `### Changed` headings sit one level under this one.
        markdown += previousNotes;
    }
    m_manual.renderMarkdown(markdown, *m_browser->document());
    // Air between the entries: the notes are read, not scanned like a manual page — a little
    // more line height, and a gap after every paragraph and list item.
    for (QTextBlock block = m_browser->document()->begin(); block.isValid(); block = block.next()) {
        QTextBlockFormat format = block.blockFormat();
        if (format.headingLevel() > 0) {
            continue;
        }
        format.setLineHeight(118.0, QTextBlockFormat::ProportionalHeight);
        format.setBottomMargin(std::max(format.bottomMargin(), block.textList() != nullptr ? 5.0 : 10.0));
        QTextCursor cursor(block);
        cursor.setBlockFormat(format);
    }
    // The cursor stands at the end after a render, and a shown browser scrolls its cursor into
    // view — the window would open at the bottom of the notes. Start at the top.
    m_browser->moveCursor(QTextCursor::Start);
    m_browser->verticalScrollBar()->setValue(0);
    // ... and once more after the window is up: the document lays out as it is shown, and with
    // two releases' notes in it the browser's cursor-into-view scroll could land it partway
    // down (seen opening at the 0.4.1 "Changed" entries with 0.4.0's section below).
    QTimer::singleShot(0, this, [this]() {
        m_browser->moveCursor(QTextCursor::Start);
        m_browser->verticalScrollBar()->setValue(0);
    });

    // THE FOOTER: the toggle that Preferences → General also carries, the manual's full history,
    // Close (Enter / Esc).
    auto* footer = new QWidget(this);
    footer->setObjectName(QStringLiteral("WhatsNewFooter"));
    auto* row = new QHBoxLayout(footer);
    row->setContentsMargins(16, 10, 16, 10);
    row->setSpacing(10);
    auto* toggle = new QCheckBox(tr("Show this window after an update"), footer);
    toggle->setChecked(isEnabled());
    connect(toggle, &QCheckBox::toggled, this, [](bool enabled) { setEnabled(enabled); });
    row->addWidget(toggle);
    row->addStretch(1);
    auto* history = new QPushButton(tr("Release Notes"), footer);
    history->setToolTip(tr("The full release history, in the User Manual"));
    connect(history, &QPushButton::clicked, this, [this]() {
        if (m_owner) {
            HelpWindow::open(m_owner, QStringLiteral("whats-new"));
        }
    });
    row->addWidget(history);
    auto* close = new QPushButton(tr("Close"), footer);
    close->setDefault(true);
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    row->addWidget(close);
    layout->addWidget(footer);
}

void WhatsNewDialog::showIfUpdated(QWidget* owner) {
    // A run that drives the app itself — a scripted posing test, the bench, a manual screenshot,
    // a skeleton dump — never sees the window: it would sit over the frames such a run reads.
    if (qEnvironmentVariableIsSet("POSESTUDIO_NO_WHATS_NEW") || RunMode::probing()) {
        return;
    }
    const bool    force = qEnvironmentVariableIsSet("POSESTUDIO_WHATS_NEW");
    const QString version = QLatin1String(Constants::APP_VERSION);
    const QString seen = PreferencesManager::instance().getValue(Constants::PREF_WHATS_NEW_SEEN_VERSION).toString();
    if (!force && seen == version) {
        return;
    }
    // Remembered as soon as the decision is taken, whichever way the window is closed — and
    // when the toggle is off, so that switching it on later never shows a stale version.
    PreferencesManager::instance().setValue(Constants::PREF_WHATS_NEW_SEEN_VERSION, version);
    if (!force && !isEnabled()) {
        qInfo("[whats-new] version %s first seen; the window is switched off", qPrintable(version));
        return;
    }
    if (notesFor(version).isEmpty()) {
        qInfo("[whats-new] version %s first seen, but the changelog has no section for it", qPrintable(version));
        return;
    }
    qInfo("[whats-new] version %s first seen (was %s): showing its release notes", qPrintable(version),
          seen.isEmpty() ? "nothing" : qPrintable(seen));
    showNow(owner);
}

WhatsNewDialog* WhatsNewDialog::showNow(QWidget* owner) {
    if (g_open) {
        g_open->raise();
        g_open->activateWindow();
        return g_open;
    }
    auto* dialog = new WhatsNewDialog(owner);
    g_open = dialog;
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
    return dialog;
}

bool WhatsNewDialog::isEnabled() {
    // Absent = on. Stored as "1"/"0" (the update check's convention).
    return PreferencesManager::instance().getValue(Constants::PREF_WHATS_NEW_ENABLED, true).toBool();
}

void WhatsNewDialog::setEnabled(bool enabled) {
    PreferencesManager::instance().setValue(Constants::PREF_WHATS_NEW_ENABLED,
                                            enabled ? QStringLiteral("1") : QStringLiteral("0"));
}

QString WhatsNewDialog::notesFor(const QString& version, QString* dateOut) {
    return notesIn(changelogLines(), version, dateOut);
}

void WhatsNewDialog::onAnchorClicked(const QUrl& url) {
    // A web link opens in the browser; a link to a manual page (`posing.md#joint-pins`, as the
    // pages link each other) opens the manual there; anything else the manual's What's New page.
    const QString scheme = url.scheme().toLower();
    if (scheme == QLatin1String("http") || scheme == QLatin1String("https") || scheme == QLatin1String("mailto")) {
        QDesktopServices::openUrl(url);
        return;
    }
    if (!m_owner) {
        return;
    }
    const QString   file = url.path().section(QLatin1Char('/'), -1);
    const ManualPage* page = file.endsWith(QLatin1String(".md")) ? m_manual.pageByFile(file) : nullptr;
    HelpWindow::open(m_owner, page != nullptr ? page->id : QStringLiteral("whats-new"));
}
