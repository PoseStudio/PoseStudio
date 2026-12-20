// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file renderwindow_status.cpp
 * @brief What the Render window SAYS: the status line with its progress bar and the window's
 *        title, the Render button (its caption by the tab in front, greyed while what it would
 *        make is shown), Compare, and the picture area's content. The second translation unit
 *        of RenderWindow (renderwindow.h; the renders themselves are renderwindow.cpp).
 *
 * HOW OFTEN THIS RUNS: showStatus at every change of the session's status (a few times a second
 * while a render runs) and syncRenderButton four times a second while the window is shown (the
 * stamp's poll) — so nothing here asks the file system, a service or the engine: what is slow to
 * find out is asked once and kept (m_engineInstalled, m_engineName), and the tabs keep their own
 * controls in step on their own events.
 */

#include "renderwindow.h"

#include "cyclespanel.h"
#include "enhancepanel.h"
#include "enhancestage.h"
#include "renderimageview.h"
#include "renderwindow_detail.h"

#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QTabWidget>

namespace pose {

namespace {

/// The separator between the parts of the status line.
QString dot() {
    return QStringLiteral("   ·   ");
}

/// A RENDER'S TIME LEFT is said once the estimate means something: this much of the render done
/// and this long gone (a first second's rate is the scene's loading, not the sampling's).
constexpr float  kEtaLeastProgress = 0.04f;
constexpr double kEtaLeastSeconds = 4.0;

} // namespace

// =============================================================================================
// THE RENDER BUTTON
// =============================================================================================

bool RenderWindow::renderShown() const {
    if (busy() || !m_session.hasImage() || m_session.status().state != renderapi::State::Finished) {
        return false; // (nothing finished is shown: a render running, stopped or failed, or none)
    }
    if (currentTab() == Tab::Enhance) {
        // Render AI: the Cycles render shown is of the scene and settings as they are, and the
        // pass's picture shown was made with the AI Enhance tab's settings as they are.
        // (The result shown is any of THE RESULTS kept — the strip's pick — tagged with the key it
        // was asked at: EnhanceStage::currentTag.)
        return !m_session.cartoon() && m_cyclesKeyOfRender == cyclesKey() && m_stage->state() == EnhanceStage::State::Done &&
               m_stage->showsEnhanced() && m_stage->currentTag() == enhanceKey();
    }
    if (renderEngine() == Engine::Cartoon) {
        return m_session.cartoon() && m_cartoonKeyOfPicture == cartoonKey();
    }
    // (A Cycles render the AI Enhance pass was run on is still that render: the Cycles tab's
    // Render would make it again. Compare shows it as it was.)
    return !m_session.cartoon() && m_cyclesKeyOfRender == cyclesKey();
}

void RenderWindow::syncRenderButton() {
    if (m_render == nullptr) {
        return;
    }
    const bool helper = EnhancePanel::helperPresent();
    // THE RENDER BUTTON FOLLOWS THE TAB IN FRONT, and is greyed while anything renders (Esc stops
    // it) and while what it would make is shown. For Cycles it is live while an engine is
    // INSTALLED — also one that would not load, or has not been asked yet: pressing Render says
    // why it cannot. The Cartoon renderer needs none. Where it cannot render, its tooltip says why.
    const bool idle = !busy();
    bool       available = true;
    QString    caption;
    QString    tip;
    switch (currentTab()) {
    case Tab::Cartoon:
        caption = tr("Render Cartoon");
        tip = tr("Render the scene as a cartoon picture, with this tab's settings and the Cycles tab's size (F12).");
        break;
    case Tab::Enhance:
        caption = tr("Render AI");
        available = helper && m_engineInstalled;
        tip = !helper            ? tr("This copy of PoseStudio was built without the AI Enhance engine.")
              : !m_engineInstalled ? tr("AI Enhance works on a Cycles render, and this copy has no Cycles render engine.")
                                   : tr("Run the AI Enhance pass with this tab's settings on the Cycles render shown — or, "
                                        "when the picture shown is none, or the scene has changed since it was rendered, "
                                        "make one first with the Cycles tab's settings (F12, or Ctrl+Enter in a prompt "
                                        "box). Esc stops it.");
        break;
    case Tab::Cycles:
        caption = tr("Render");
        available = m_engineInstalled;
        tip = m_engineInstalled ? tr("Render the scene as the viewport shows it now, with this tab's settings (F12). Esc "
                                     "stops a running render.")
                                : tr("This copy of PoseStudio has no Cycles render engine. The Cartoon tab renders without "
                                     "one.");
        break;
    case Tab::Monitor:
        // (The Monitor renders nothing: the footer is hidden while it is in front.)
        caption = tr("Render");
        available = false;
        break;
    }
    const bool shown = idle && available && renderShown();
    if (!idle) {
        tip = tr("Rendering. Esc stops it.");
    } else if (shown) {
        tip = tr("Rendered: the picture shown is the scene as it is, with these settings. Change the scene or a setting, "
                 "or go to another tab, to render again.");
    }
    // (Four times a second: a widget is touched only where what it says has changed.)
    if (m_render->text() != caption) {
        m_render->setText(caption);
    }
    if (m_render->isEnabled() != (idle && available && !shown)) {
        m_render->setEnabled(idle && available && !shown);
    }
    if (m_render->toolTip() != tip) {
        m_render->setToolTip(tip);
    }
}

// =============================================================================================
// COMPARE, AND THE PICTURE
// =============================================================================================

int RenderWindow::comparable() const {
    if (m_session.cartoon()) {
        return (!m_session.running() && !m_session.comparisonImage().isNull()) ? 1 : 0;
    }
    return !m_stage->enhanced().isNull() ? 2 : 0;
}

void RenderWindow::holdCompare(int held) {
    const bool on = held != 0;
    // Over a Cartoon render its comparison is the window's to show; over a Cycles render the AI
    // Enhance pass shows the render's own picture (the stage's compare). A let-go ends both.
    const bool cartoon = comparable() == 1;
    m_stage->setComparing(on && !m_session.cartoon());
    if (m_comparingCartoon != (on && cartoon)) {
        m_comparingCartoon = on && cartoon;
        refreshPicture();
    }
    // (For a script's `uivalue.render.enhance.compare.0`: 1 while the comparison is what is shown.)
    m_compare->setProperty("testValue", (m_comparingCartoon || m_stage->comparing()) ? 1 : 0);
    showStatus();
}

void RenderWindow::refreshPicture() {
    // (Compare held over a Cartoon render: its comparison — the session's image() is the pass's
    // own business for a Cycles render, where the stage shows the render's own picture.)
    const bool comparison = m_comparingCartoon && comparable() == 1;
    m_view->setImage(comparison ? m_session.comparisonImage() : m_session.image(), m_session.options().transparent);
}

void RenderWindow::showZoom() {
    m_zoomText->setText(m_view->hasImage() ? (m_view->fitted() ? tr("Fit   ·   %1 %").arg(m_view->zoomPercent())
                                                               : tr("%1 %").arg(m_view->zoomPercent()))
                                           : QString());
}

void RenderWindow::syncControls() {
    const bool running = m_session.running();
    syncRenderButton();
    m_save->setEnabled(m_session.hasImage());
    // COMPARE: over a Cartoon render with its comparison, the same view in PBR Shaded; over a
    // Cycles render the AI Enhance pass has a result for, the render before the pass.
    const int compare = comparable();
    m_compare->setEnabled(compare != 0);
    m_compare->setToolTip(
        compare == 1   ? tr("Hold (or hold the C key) to see the same view as the viewport's PBR Shaded mode draws it, the "
                            "photoreal picture of what was cartooned")
        : compare == 2 ? tr("Hold (or hold the C key) to see the render as it was before the AI Enhance pass")
        : (m_session.cartoon() && m_session.hasImage())
            ? tr("This Cartoon render has no picture to compare with: the graphics card could not draw the photoreal "
                 "picture beside it at this size.")
            : tr("Hold to compare, once there is something to compare with: a Cartoon render with the photoreal picture "
                 "of the same view, an AI Enhance picture with the render before the pass."));
    if (m_comparingCartoon && compare != 1) {
        m_comparingCartoon = false; // (the picture it compared is gone: a render started, or another shown)
        m_compare->setProperty("testValue", m_stage->comparing() ? 1 : 0);
        refreshPicture();
    }
    // The engine named at the right of the status line is the engine of WHAT IS SHOWN — the render
    // running, else the picture in the window — and the tab's only while there is neither (the
    // Cartoon tab brought forward over a Cycles picture must not relabel that picture).
    const bool showsCycles = running || (m_session.hasImage() && !m_session.cartoon());
    const bool showsCartoon = !running && m_session.hasImage() && m_session.cartoon();
    if (showsCartoon || (!showsCycles && renderEngine() == Engine::Cartoon)) {
        m_engineText->setText(tr("PoseStudio Cartoon"));
    } else if (m_cycles->devicesAsked() || showsCycles) {
        // (engineName() ASKS the engine, which loads it: not before the Device list has been
        // built — and once, since the name is the library's and does not change.)
        if (m_engineName.isEmpty()) {
            m_engineName = RenderSession::engineName();
        }
        m_engineText->setText(m_engineName.isEmpty() ? tr("Cycles") : m_engineName);
    } else {
        m_engineText->setText(tr("Cycles"));
    }
    showZoom();
}

// =============================================================================================
// THE STATUS LINE
// =============================================================================================

QString RenderWindow::renderStatus() const {
    const renderapi::Status& status = m_session.status();
    QString                  text;
    switch (status.state) {
    case renderapi::State::Idle:
        if (renderEngine() != Engine::Cycles || m_cycles->hasDevices() || (m_engineInstalled && !m_cycles->devicesAsked())) {
            text = tr("Ready");
        } else if (m_engineInstalled) {
            // (Installed, asked, and no device: the library would not load — a file missing beside
            // it, an engine built for another version of the application. The loader's own words.)
            text = tr("The Cycles render engine could not be loaded: %1").arg(m_cycles->engineError());
        } else {
            text = tr("The Cycles render engine is not installed.");
        }
        break;
    case renderapi::State::Starting:
    case renderapi::State::Rendering:
        text = QString::fromUtf8(status.text);
        if (status.seconds > 0.5) {
            text += dot() + renderwindow::minutesSeconds(status.seconds);
        }
        // THE TIME LEFT, by the render's own pace so far (an estimate: adaptive sampling ends some
        // renders early, and the denoiser's pass comes at the end).
        if (status.state == renderapi::State::Rendering && status.progress >= kEtaLeastProgress && status.progress < 0.995f &&
            status.seconds >= kEtaLeastSeconds) {
            const double left = status.seconds * (1.0 - static_cast<double>(status.progress)) / static_cast<double>(status.progress);
            text += dot() + tr("about %1 left").arg(renderwindow::minutesSeconds(left));
        }
        text += dot() + tr("Esc stops");
        break;
    case renderapi::State::Finished:
        if (m_session.cartoon()) {
            text = tr("Cartoon render   ·   %1 × %2   ·   %3 s")
                       .arg(m_session.options().width)
                       .arg(m_session.options().height)
                       .arg(status.seconds, 0, 'f', 1);
            if (m_session.cartoonSupersample() < m_session.cartoonSupersampleAsked()) {
                // (The lines and edges are smoothed by drawing the picture larger and averaging it
                // down: at this size the graphics card had room for less of that than usual.)
                text += dot() + tr("drawn at %1× where %2× is usual: the graphics card has no room for more at this size")
                                    .arg(m_session.cartoonSupersample())
                                    .arg(m_session.cartoonSupersampleAsked());
            }
            if (m_comparingCartoon) {
                text += dot() + tr("Compare: the same view in PBR Shaded");
            }
            break;
        }
        text = tr("Finished in %1   ·   %2 × %3   ·   %4 samples")
                   .arg(renderwindow::minutesSeconds(status.seconds))
                   .arg(m_session.options().width)
                   .arg(m_session.options().height)
                   .arg(m_session.options().samples);
        break;
    case renderapi::State::Cancelled:
        text = tr("Stopped at sample %1 of %2").arg(status.sample).arg(status.samples);
        break;
    case renderapi::State::Failed:
        text = tr("The render failed: %1").arg(QString::fromUtf8(status.error));
        if (!m_session.cartoon() && !m_session.options().deviceId.isEmpty()) {
            // (On a graphics card, what most often fails a render is its memory: the engine's own
            // words seldom say what to do about it. On a second line: the status line's tooltip.)
            text += QChar(0x0A) + tr("If the graphics card ran out of memory: a smaller Size needs less, and the processor, "
                                     "chosen as the Device, renders any scene the computer's own memory holds.");
        }
        break;
    }
    if (m_skippedSplats > 0 && status.state != renderapi::State::Idle && !m_session.compositesSplats()) {
        // (The capture's layers could not be drawn at this size — the graphics card ran out of
        // room, most likely: the render went without it.)
        text += dot() + tr("The Gaussian splat scene could not be drawn at this size and was left out");
    }
    return text;
}

QString RenderWindow::enhanceStatus() const {
    switch (m_stage->state()) {
    case EnhanceStage::State::Idle:
        return QString();
    case EnhanceStage::State::Running: {
        QString what;
        if (m_stage->stage() == QLatin1String("loading")) {
            what = tr("loading the model…");
        } else if (m_stage->tileCount() > 0) {
            // (FULL RESOLUTION: a pass a tile.)
            what = m_stage->steps() > 0 ? tr("tile %1 of %2, step %3 of %4")
                                              .arg(m_stage->tileIndex())
                                              .arg(m_stage->tileCount())
                                              .arg(m_stage->step())
                                              .arg(m_stage->steps())
                                        : tr("tile %1 of %2").arg(m_stage->tileIndex()).arg(m_stage->tileCount());
        } else if (m_stage->closeupCount() > 0) {
            what = m_stage->steps() > 0 ? tr("close-up %1 of %2, step %3 of %4")
                                              .arg(m_stage->closeupIndex())
                                              .arg(m_stage->closeupCount())
                                              .arg(m_stage->step())
                                              .arg(m_stage->steps())
                                        : tr("close-up %1 of %2").arg(m_stage->closeupIndex()).arg(m_stage->closeupCount());
        } else if (m_stage->steps() > 0) {
            what = tr("step %1 of %2").arg(m_stage->step()).arg(m_stage->steps());
        } else {
            what = tr("starting…");
        }
        // (MAKE 4: which variation it is.)
        const QString text = m_stage->variationCount() > 1
                                 ? tr("AI Enhance, variation %1 of %2: %3").arg(m_stage->variationIndex()).arg(m_stage->variationCount()).arg(what)
                                 : tr("AI Enhance: %1").arg(what);
        return text + dot() + tr("Esc stops");
    }
    case EnhanceStage::State::Done: {
        if (m_stage->comparing()) {
            return tr("Showing the render without AI Enhance");
        }
        // (Against the own prompt of the model the RESULT was made with: another one chosen since
        // has another, and its result is not "with your prompt" for that.)
        QString text = (m_stage->enhancedPrompt() != m_enhance->defaultPromptOf(m_stage->enhancedModel())
                            ? tr("AI Enhanced in %1 s at Strength %2, seed %3, with your prompt")
                            : tr("AI Enhanced in %1 s at Strength %2, seed %3"))
                           .arg(m_stage->seconds(), 0, 'f', 1)
                           .arg(m_stage->enhancedStrength())
                           .arg(m_stage->enhancedSeed());
        if (m_stage->tilesMade() > 1) {
            text += tr(", at full resolution (%1 tiles)").arg(m_stage->tilesMade());
        }
        if (m_stage->closeupsMade() == 1) {
            text += tr(", with a close-up");
        } else if (m_stage->closeupsMade() > 1) {
            text += tr(", with %1 close-ups").arg(m_stage->closeupsMade());
        }
        if (m_stage->enhancedLoras().size() == 1) {
            text += tr(", with a LoRA");
        } else if (m_stage->enhancedLoras().size() > 1) {
            text += tr(", with %1 LoRAs").arg(m_stage->enhancedLoras().size());
        }
        if (m_stage->resultCount() > 1) {
            // (THE RESULTS: which of the strip's pictures this is.)
            text += tr(" (result %1 of %2)").arg(m_stage->currentResult() + 1).arg(m_stage->resultCount());
        }
        if (!m_stage->leftOutLoras().isEmpty()) {
            // (Its first line in the status bar; every one in its tooltip: showStatus.)
            text += QChar(0x0A) + tr("LoRAs left out (made for another model, or not in the loras folder):") + QChar(0x0A) +
                    m_stage->leftOutLoras().join(QChar(0x0A));
        }
        return text;
    }
    case EnhanceStage::State::Failed:
        return tr("AI Enhance failed: %1").arg(m_stage->message());
    case EnhanceStage::State::Stopped:
        return m_stage->showsEnhanced() ? tr("AI Enhance stopped: the picture made so far is shown")
                                        : tr("AI Enhance stopped: the render's own picture is shown");
    case EnhanceStage::State::Unavailable:
        return tr("AI Enhance: %1").arg(m_stage->message());
    case EnhanceStage::State::Interrupted:
        // (Its message is a sentence of its own: "A render started.")
        return tr("AI Enhance was interrupted: %1 Render AI runs it again.").arg(m_stage->message());
    }
    return QString();
}

void RenderWindow::showStatus() {
    const renderapi::Status& status = m_session.status();
    const bool               rendering = status.state == renderapi::State::Starting || status.state == renderapi::State::Rendering;
    QString                  text;
    QString                  title = tr("Render");
    if (m_cartoonPending) {
        // A Cartoon render waiting for its maps: how many of them are made.
        const int total = qMax(1, m_cartoonMapsTotal);
        const int left = m_sources.cartoonMaps ? qBound(0, m_sources.cartoonMaps(/*start=*/false), total) : 0;
        text = tr("Making the cartoon maps: %1 of %2").arg(total - left + (left > 0 ? 1 : 0)).arg(total) + dot() + tr("Esc stops");
        title = tr("Render — cartoon maps");
        m_progress->setRange(0, total);
        m_progress->setValue(total - left);
        m_progress->setVisible(true);
    } else {
        text = renderStatus();
        // The AI Enhance pass's own line, after the render's (and its progress while it runs).
        const QString enhanced = m_session.cartoon() ? QString() : enhanceStatus();
        if (!enhanced.isEmpty()) {
            text += dot() + enhanced;
        }
        if (m_stage->running()) {
            const int steps = m_stage->steps();
            if (m_stage->tileCount() > 1 && steps > 0) {
                // (Across every tile of a full-resolution pass, each its own steps.)
                m_progress->setRange(0, m_stage->tileCount() * steps);
                m_progress->setValue((m_stage->tileIndex() - 1) * steps + m_stage->step());
            } else {
                m_progress->setRange(0, steps > 0 ? steps : 0); // (0, 0: busy, steps unknown)
                m_progress->setValue(steps > 0 ? m_stage->step() : 0);
            }
            m_progress->setVisible(true);
            title = tr("Render — AI Enhance");
        } else {
            m_progress->setRange(0, 1000);
            m_progress->setValue(static_cast<int>(status.progress * 1000.0f + 0.5f));
            m_progress->setVisible(rendering);
            if (rendering) {
                // (The title is what the taskbar shows of a window that is behind another.)
                title = tr("Render — %1 %").arg(static_cast<int>(status.progress * 100.0f));
            }
        }
    }
    // ONE LINE: a pass whose helper died says so with the helper's last log lines under its message
    // (LocalEnhanceBackend), and shown whole they made the status bar eight lines tall and the
    // window as wide as the longest of them. The first line is shown; all of it is the tooltip.
    const qsizetype lineEnd = text.indexOf(QLatin1Char('\n'));
    const QString   line = lineEnd < 0 ? text : text.left(lineEnd).trimmed() + QStringLiteral(" …");
    if (m_statusText->text() != line) {
        m_statusText->setText(line);
    }
    m_statusText->setToolTip(lineEnd < 0 ? QString() : text);
    if (windowTitle() != title) {
        setWindowTitle(title);
    }
    // (For the scripted tests: `uivalue.render.window.0` is 1 while anything renders.)
    if (property("testValue").toInt() != (busy() ? 1 : 0) || !property("testValue").isValid()) {
        setProperty("testValue", busy() ? 1 : 0);
    }
    syncControls(); // (Save, Compare and the Render button follow the session too)
    syncMonitor();  // (… and the Monitor's sampler: reading while anything renders, a render's ends marked)
}

} // namespace pose
