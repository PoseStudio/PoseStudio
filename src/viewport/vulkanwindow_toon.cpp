// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanwindow_toon.cpp
 * @brief THE CARTOON RENDERER, the window's side (a translation unit of VulkanWindow): its
 *        settings as a remembered, undoable part of the scene, the CARTOON MAPS made off the
 *        GUI thread (scene/toonmap.h) — a preview first while a dial moves, and the strip's
 *        status line saying how far they have come —, a Cartoon render made by the viewport's
 *        own renderer, and the scripted test's `toon` command.
 *
 * The renderer itself is the viewport's — the "Cartoon Shaded" mode's passes (scene/
 * toonsettings.h has the model; mesh.frag's mode 5, toonedge.frag, toonline.frag) — so a Cartoon
 * render needs no engine and no scene description: VulkanRenderer::renderCartoon draws the live
 * scene offscreen, at the picture's size, supersampled, and this file hands the pixels to the
 * render side (render/renderscene.h: CartoonPicture) the way a render engine's are handed.
 */

#include "vulkanwindow.h"

#include "colorcurves.h" // the sRGB curve: the settings hold colors linear, a map and a script speak display values
#include "ikscript.h"
#include "perflog.h" // a Cartoon render, timed for the session's log
#include "renderscene.h"
#include "rendersession.h" // RenderSession::showPicture: how a Cartoon render becomes the picture shown and saved
#include "scene.h"
#include "modeldata.h" // DecodedImage
#include "toonmap.h"
#include "toonsettings.h"
#include "vulkancommon.h" // VulkanError
#include "vulkanrenderer.h"
#include "vulkanwindow_script_detail.h" // say: a line of the run's log; channelIndex: a metric's channel letter

#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFutureWatcher>
#include <QImage>
#include <QTimer>
#include <QtConcurrent>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <utility>
#include <vector>

namespace pose {

namespace {

/// A Cartoon render is drawn at twice its size each way and averaged down, unless told otherwise
/// (POSESTUDIO_CARTOON_SUPERSAMPLE=<1..4>: the measuring lever).
int cartoonSupersample() {
    bool      ok = false;
    const int asked = qEnvironmentVariableIntValue("POSESTUDIO_CARTOON_SUPERSAMPLE", &ok);
    return ok ? std::clamp(asked, 1, 4) : 2;
}

// THE CARTOON MAPS.

/// A PREVIEW's longest side, in texels (ToonMapOptions::maxSize): a sixteenth of a full map's
/// texels and of its work. The filter's reach is a share of the image, so it is the same
/// picture, softer — sharp enough to judge a Color Merge by while the dial is still in the hand.
constexpr std::uint32_t kToonPreviewSize = 512;

/// How long the settings a cartoon map is made with must have STOOD before the full maps are
/// made, in milliseconds: under it they are taken to be moving still (a dial being scrubbed, a
/// color being picked), and nothing but previews is made. Long enough to span the pauses of a
/// hand on a dial, short enough that the full maps of a single change start before anyone waits
/// for them.
constexpr qint64 kToonSettleMs = 400;

/// kToonSettleMs, unless POSESTUDIO_TOON_SETTLE_MS=<milliseconds> says otherwise (the measuring
/// lever: a long one holds the previews on screen, to be looked at — see makeToonMapsNow's own).
qint64 toonSettleMs() {
    static const qint64 ms = []() {
        bool      ok = false;
        const int asked = qEnvironmentVariableIntValue("POSESTUDIO_TOON_SETTLE_MS", &ok);
        return ok && asked >= 0 ? static_cast<qint64>(asked) : kToonSettleMs;
    }();
    return ms;
}

/// POSESTUDIO_TOON_NO_PREVIEW=1 (the A/B lever): no preview pass — a run of map-making (the mode
/// entered, a setting the maps are made with moved) makes the full maps at once, the largest
/// first, as before there were previews.
bool toonPreviews() {
    static const bool off = qEnvironmentVariableIsSet("POSESTUDIO_TOON_NO_PREVIEW");
    return !off;
}

/// What the settings ask of a cartoon map (the eye flag is each map's own) — the full map, or
/// with @p preview its small stand-in.
ToonMapOptions toonMapOptionsOf(const ToonSettings& toon, bool preview = false) {
    ToonMapOptions options;
    options.colorMerge = toon.colorMerge;
    options.boldFeatures = toon.boldFeatures;
    // (The iris's set color: the settings hold it linear, a map is made of display values.)
    options.irisCustom = toon.irisCustom;
    options.irisColor[0] = colorcurves::linearToSrgb(toon.irisColor.x);
    options.irisColor[1] = colorcurves::linearToSrgb(toon.irisColor.y);
    options.irisColor[2] = colorcurves::linearToSrgb(toon.irisColor.z);
    options.maxSize = preview ? kToonPreviewSize : kToonMapMaxSize;
    return options;
}

/// Whether @p a and @p b ask for the same cartoon maps — of a surface of either kind (a skin's
/// key and an eye's hold different settings: toonMapKey).
bool sameToonMaps(const ToonSettings& a, const ToonSettings& b) {
    ToonMapOptions first = toonMapOptionsOf(a);
    ToonMapOptions second = toonMapOptionsOf(b);
    for (const bool eye : {false, true}) {
        first.eye = eye;
        second.eye = eye;
        if (toonMapKey(first) != toonMapKey(second)) {
            return false;
        }
    }
    return true;
}

/// Whether the settings the maps are made with moved less than the settle time ago (@p movedAt:
/// when they last did; never started = never).
bool toonSettingsMoving(const QElapsedTimer& movedAt) {
    return movedAt.isValid() && movedAt.elapsed() < toonSettleMs();
}

/// A source's longer side, and its texel count (what "the largest first" goes by).
std::uint32_t longestSide(const ToonMapOf& one) { return std::max(one.source->width, one.source->height); }
std::uint64_t texelsOf(const ToonMapOf& one) { return static_cast<std::uint64_t>(one.source->width) * one.source->height; }

// A batch: each wanted map made (null where none could be), and the settings they were made with.
struct ToonMapBatch {
    std::vector<ToonMapOf> maps;
    ToonMapOptions         options;
    double                 seconds = 0.0;
};

/// Makes each of the @p wanted cartoon maps, one after the other (each bake runs across the
/// cores itself, and a map in the making holds a hundred megabytes: side by side they would hold
/// that many times over). Touches nothing but the images: safe on a worker thread.
ToonMapBatch makeToonMaps(std::vector<ToonMapOf> wanted, const ToonMapOptions& options) {
    ToonMapBatch  batch;
    QElapsedTimer clock;
    clock.start();
    batch.options = options;
    batch.maps = std::move(wanted);
    for (ToonMapOf& one : batch.maps) {
        try {
            ToonMapOptions own = options;
            own.eye = one.eye;
            one.map = makeToonMap(*one.source, own, one.parts.empty() ? nullptr : &one.parts);
        } catch (const std::exception& e) {
            // (Out of memory on a huge map: that zone keeps the map as painted — recorded as
            // tried, so it is not asked for again at every frame.)
            qWarning() << "[cartoon] a cartoon map could not be made:" << e.what();
        }
    }
    batch.seconds = static_cast<double>(clock.nsecsElapsed()) * 1.0e-9;
    return batch;
}

/// POSESTUDIO_TOON_MAP_TRACE=1 (a diagnostic lever): every batch of cartoon maps as it is bound —
/// how many maps it held, the seconds their bake took, the first one's size (and, for a PREVIEW,
/// the size it was made at), how many zones they were bound to, and how far INTO THE RUN it
/// landed (milliseconds since the run of map-making began — the mode entered, a model imported —
/// or since the settings last moved under it) — on stderr, in the scripted test's log format:
/// what a Color Merge change or a first switch to the Cartoon Shaded mode costs, and how soon
/// the picture follows. Its twin for WHICH zones the cartoon renderer takes for eyes, lashes and
/// brows is POSESTUDIO_TOON_TRACE (scene/model.cpp).
bool toonMapTrace() {
    static const bool on = qEnvironmentVariableIsSet("POSESTUDIO_TOON_MAP_TRACE");
    return on;
}

} // namespace

int VulkanWindow::toonMapsPending() const {
    if (!m_renderer || !(m_renderer->scene().isCartoon() || m_toonMapsForRender)) {
        return 0;
    }
    // (A map in the making is still among the scene's wanted ones until it is bound — but one
    // being made with settings the dial has since left is not: it counts all the same.)
    const int waiting = static_cast<int>(m_renderer->scene().toonMapSources(toonMapOptionsOf(m_deferred.toon)).size());
    return std::max(waiting, m_toonMapWatcher != nullptr ? m_toonMapsInMaking : 0);
}

// THE STATUS LINE. A character has a dozen base color maps and a cartoon map takes a third of a
// second and more, so entering the Cartoon Shaded mode, or moving a setting the maps are made
// with (Color Merge, Bold Features, the iris's color), changes the picture map by map over
// several seconds — and nothing used to say that work was in progress, or when it was done: the
// user moved the dial again, or took the half-made picture for the result. The line under the
// viewport strip (the Rendered mode's; the strip keeps the two apart) counts the maps through —
// and through a run's preview pass says that what shows is a preview.
void VulkanWindow::announceToonMaps(int waiting, bool preview) {
    if (m_renderer && !m_renderer->scene().isCartoon()) {
        waiting = 0; // (maps made for a Cartoon RENDER from another mode: the Render window's line counts them)
    }
    QString text;
    if (waiting > 0) {
        // "of N": the most that waited at once since the run began (a run ends when none waits,
        // and begins anew when the settings move: setToonSettings). The map counted is the one
        // in the making, so the line runs "1 of 12" … "12 of 12".
        m_toonMapsTotal = std::max(m_toonMapsTotal, waiting);
        text = preview ? tr("Cartoon maps: preview") : tr("Cartoon maps: %1 of %2").arg(m_toonMapsTotal - waiting + 1).arg(m_toonMapsTotal);
    } else {
        m_toonMapsTotal = 0;
    }
    if (text != m_toonStatus) {
        m_toonStatus = text;
        emit toonStatusChanged(text);
    }
}

// A frame — a scan — once the settings the maps are made with have stood (in @p ms): the moment
// the previews give way to the full maps, which nothing else would wake the window for. ONE
// single-shot timer, started only while previews stand in: nothing ticks once the maps are made.
void VulkanWindow::wakeWhenToonSettingsStand(qint64 ms) {
    if (m_toonMapsSettle == nullptr) {
        m_toonMapsSettle = new QTimer(this);
        m_toonMapsSettle->setSingleShot(true);
        connect(m_toonMapsSettle, &QTimer::timeout, this, [this]() {
            if (m_renderer) {
                syncToonMaps(); // (the first full map goes into the making; a batch still out lands first and goes on from there)
            } else {
                announceToonMaps(0, false);
            }
        });
    }
    m_toonMapsSettle->start(static_cast<int>(std::max<qint64>(ms, 1)));
}

void VulkanWindow::syncToonMaps() {
    if (!m_renderer) {
        return;
    }
    const bool shown = m_renderer->scene().isCartoon();
    if (!shown && !m_toonMapsForRender) {
        // Another mode shows no cartoon map: none is put in the making — unless a Cartoon render
        // has asked for them (cartoonMapsForRender) — and the status line is the mode's no
        // longer. (Costs a comparison of two empty strings a frame.)
        m_toonMapsIdle = true;
        m_toonPreviewPass = false;
        announceToonMaps(0, false);
        return;
    }
    if (m_toonMapWatcher != nullptr) {
        // One batch at a time: what changed meanwhile is the next batch's. The line stands as
        // the batch's start left it — said again here for a mode left and entered again while
        // the batch was in the making (leaving had cleared it), and for a dial that has begun
        // to move under it. No scan of the scene per frame.
        announceToonMaps(m_toonMapsWaiting, m_toonPreviewPass);
        return;
    }
    const ToonMapOptions         full = toonMapOptionsOf(m_deferred.toon);
    const std::vector<ToonMapOf> wanted = m_renderer->scene().toonMapSources(full);
    m_toonMapsWaiting = static_cast<int>(wanted.size());
    if (wanted.empty()) {
        m_toonMapsIdle = true;
        m_toonPreviewPass = false;
        m_toonMapsForRender = false; // (a render's maps are all made: it asks again when it needs more)
        announceToonMaps(0, false);
        return;
    }
    if (m_toonMapsIdle) {
        // A RUN BEGINS — the mode entered, a model imported into it, a map repainted — as it
        // does when a setting moves under one (setToonSettings): with a preview pass.
        m_toonMapsIdle = false;
        m_toonPreviewPass = toonPreviews();
        m_toonMapsRunClock.start();
    }
    if (!shown) {
        // (Nobody looks at these maps until the render is drawn, and a render never shows a
        // preview: the full maps at once.)
        m_toonPreviewPass = false;
    }
    // ONE MAP A BATCH, THE LARGEST FIRST: a map takes most of a second and a character has a
    // dozen, so made as one batch the whole figure stood in her photographed textures for
    // seconds and then changed at once. One at a time each is bound as it lands — her skin
    // first (the large maps are what is seen), her teeth and nails last — and a Color Merge
    // moved meanwhile is picked up after one map, not after twelve.
    const auto       larger = [](const ToonMapOf* a, const ToonMapOf* b) { return texelsOf(*a) > texelsOf(*b); };
    const ToonMapOf* pick = nullptr;
    ToonMapOptions   options = full;
    if (m_toonPreviewPass) {
        // A PREVIEW FIRST. A setting the maps are made with has moved (setToonSettings) — a dial
        // being scrubbed, as likely as not —: a full map made now is made for a setting the
        // dial will have left by the time it lands, a third of a second and more behind the
        // hand, and the dozen of a character seconds behind. And a run that begins with no
        // setting moved — the mode entered on a new character — shows her in her photographed
        // textures, turning into a cartoon one map at a time over those same seconds. So what
        // is made first is each map's PREVIEW (kToonPreviewSize: a sixteenth of the work) — the
        // PREVIEW PASS — and the full maps once the settings have STOOD for kToonSettleMs and
        // the pass is through:
        // every map then shows the settings as they stand, softly, before the first is made in
        // full (ending the pass with the wait alone left the maps it had not reached — half of
        // a twelve-map character's — on the settings from before the move until their full
        // maps came, seconds later, and the picture was of two settings at once meanwhile).
        // A preview has a key of its own (toonMapKey), so the scene goes on listing its map as
        // lacking the full one, and the preview stays bound until that lands: nothing here has
        // to remember which map shows which. A picture never shows one: a render and a
        // scripted `shot` make the full maps first (makeToonMapsNow).
        const bool moving = toonSettingsMoving(m_toonMapsMovedAt);
        if (moving) {
            wakeWhenToonSettingsStand(toonSettleMs() - m_toonMapsMovedAt.elapsed());
        }
        const std::vector<ToonMapOf>  unshown = m_renderer->scene().toonMapSources(toonMapOptionsOf(m_deferred.toon, /*preview=*/true));
        std::vector<const ToonMapOf*> turn;
        for (const ToonMapOf& one : wanted) {
            // (A source no larger than a preview IS its preview: the full map is made, as quickly.)
            const bool small = longestSide(one) <= kToonPreviewSize;
            const bool previewShown = !small && std::none_of(unshown.begin(), unshown.end(), [&](const ToonMapOf& lacking) {
                return lacking.source == one.source && lacking.eye == one.eye;
            });
            if (!previewShown) {
                turn.push_back(&one);
            }
        }
        if (!turn.empty()) {
            // IN TURN, the largest first: while the dial moves faster than previews are made,
            // every preview that lands is of a setting already left, and all the maps lack
            // theirs again — "the largest first" alone would then make the largest map's
            // preview over and over and the others' never (her torso following the dial, her
            // face not). So the next map made is the one AFTER the last one made, in that
            // order; with the dial still, the last one made is no longer among them and the
            // order is simply the largest first.
            std::stable_sort(turn.begin(), turn.end(), larger);
            const auto last = std::find_if(turn.begin(), turn.end(), [&](const ToonMapOf* one) {
                return one->source.get() == m_toonPreviewLast && one->eye == m_toonPreviewLastEye;
            });
            pick = last != turn.end() && std::next(last) != turn.end() ? *std::next(last) : turn.front();
            m_toonPreviewLast = pick->source.get();
            m_toonPreviewLastEye = pick->eye;
            if (longestSide(*pick) > kToonPreviewSize) {
                options = toonMapOptionsOf(m_deferred.toon, /*preview=*/true);
            }
        } else if (moving) {
            announceToonMaps(m_toonMapsWaiting, true);
            return; // (every map shows its preview of these settings: the full ones wait for the dial to stand)
        } else {
            m_toonPreviewPass = false; // (the pass is through and the dial stands: the full maps)
        }
    }
    announceToonMaps(m_toonMapsWaiting, m_toonPreviewPass);
    if (pick == nullptr) {
        for (const ToonMapOf& one : wanted) {
            if (pick == nullptr || larger(&one, pick)) {
                pick = &one; // (the first of equals, as the scene lists them)
            }
        }
    }
    const std::vector<ToonMapOf> sources = {*pick};
    auto* watcher = new QFutureWatcher<ToonMapBatch>(this);
    m_toonMapWatcher = watcher;
    m_toonMapsInMaking = static_cast<int>(sources.size());
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher]() { finishToonMaps(watcher); });
    // The task holds the images by shared_ptr and touches no window or renderer state, so it is
    // safe whatever happens to either before it ends.
    watcher->setFuture(QtConcurrent::run([sources, options]() { return makeToonMaps(sources, options); }));
}

void VulkanWindow::finishToonMaps(QObject* finished) {
    if (!takeToonMaps(finished)) {
        return;
    }
    // What is still missing goes into the making AT ONCE — not at the frame asked for below,
    // which shows what was just bound — and the status line counts on, or clears, with the
    // batch that landed: its word and `toon.mapspending` never disagree for a frame's length.
    syncToonMaps();
    requestUpdate();
}

bool VulkanWindow::takeToonMaps(QObject* finished) {
    if (finished != m_toonMapWatcher) {
        return false; // (already taken in by makeToonMapsNow)
    }
    auto* watcher = static_cast<QFutureWatcher<ToonMapBatch>*>(finished);
    m_toonMapWatcher = nullptr;
    m_toonMapsInMaking = 0;
    watcher->deleteLater();
    ToonMapBatch batch;
    try {
        batch = watcher->result();
    } catch (...) {
        // (Nothing is in the making any more and nothing was bound: the status line must not go
        // on counting, and a frame — whose scan puts the next map in the making — is asked for.)
        qWarning() << "[cartoon] the cartoon maps could not be made";
        announceToonMaps(0, false);
        requestUpdate();
        return false;
    }
    if (!m_renderer) {
        announceToonMaps(0, false); // (the renderer went meanwhile, its meshes with it: nothing is being made for it)
        return false;
    }
    try {
        // Bound to every mesh that still shows the image a map was made of — one whose base
        // color changed meanwhile is simply not among them, and is asked for again below. A
        // batch made with settings the dial has since left is bound all the same: it is nearer
        // than what shows, and the next batch is on its way —
        // — UNLESS WHAT SHOWS IS ALREADY RIGHT: the dial went out and came back to where its
        // full map stands (35, 36, 35), and the batch for the value between lands after. Bound,
        // it took the right map away for a wrong one — a preview, at that — and the right one
        // had then to be made again, twice over. So a map that is not the full map of the
        // settings as they stand is bound only where that full map is lacking.
        // (What the worker made, for the trace — as numbers: the thinning below may let a map go.)
        const int           madeCount = static_cast<int>(batch.maps.size());
        const DecodedImage* firstSource = batch.maps.empty() ? nullptr : batch.maps.front().source.get();
        const DecodedImage* firstMap = batch.maps.empty() ? nullptr : batch.maps.front().map.get();
        const unsigned      sourceSize[2] = {firstSource != nullptr ? firstSource->width : 0u, firstSource != nullptr ? firstSource->height : 0u};
        const unsigned      mapSize[2] = {firstMap != nullptr ? firstMap->width : 0u, firstMap != nullptr ? firstMap->height : 0u};
        const ToonMapOptions full = toonMapOptionsOf(m_deferred.toon);
        const auto           keyOf = [](ToonMapOptions options, bool eye) {
            options.eye = eye;
            return toonMapKey(options);
        };
        const auto isFullMap = [&](const ToonMapOf& one) { return keyOf(batch.options, one.eye) == keyOf(full, one.eye); };
        if (!std::all_of(batch.maps.begin(), batch.maps.end(), isFullMap)) {
            const std::vector<ToonMapOf> lacking = m_renderer->scene().toonMapSources(full);
            const auto                   rightAlready = [&](const ToonMapOf& one) {
                return !isFullMap(one) && std::none_of(lacking.begin(), lacking.end(), [&](const ToonMapOf& other) {
                    return other.source == one.source && other.eye == one.eye;
                });
            };
            batch.maps.erase(std::remove_if(batch.maps.begin(), batch.maps.end(), rightAlready), batch.maps.end());
        }
        const int taken = m_renderer->scene().setToonMaps(batch.maps, batch.options);
        if (toonMapTrace()) {
            const bool preview = batch.options.maxSize < kToonMapMaxSize;
            scriptdetail::say("[ikscript]   [cartoon] %d cartoon map(s) made in %.2f s (%u x %u%s), bound to %d zone(s)", madeCount,
                              batch.seconds, sourceSize[0], sourceSize[1], preview ? ", a PREVIEW" : "", taken);
            if (static_cast<int>(batch.maps.size()) < madeCount) {
                scriptdetail::say(" (what shows was right already)");
            }
            if (preview && mapSize[0] > 0) {
                scriptdetail::say(" at %u x %u", mapSize[0], mapSize[1]);
            }
            if (m_toonMapsRunClock.isValid()) {
                scriptdetail::say(", %lld ms into the run", static_cast<long long>(m_toonMapsRunClock.elapsed()));
            }
            scriptdetail::say("\n");
        }
    } catch (const VulkanError& e) {
        failDevice("Cartoon map upload", e);
        announceToonMaps(0, false); // (the renderer is gone: so is the work the line spoke of)
        return false;
    }
    return true;
}

void VulkanWindow::makeToonMapsNow() {
    if (!m_renderer) {
        return;
    }
    // POSESTUDIO_TOON_MAPS_AS_THEY_ARE=1 (a lever for LOOKING, never for a picture that is kept):
    // nothing is made here, so a scripted `shot` shows the viewport as a user at the dial sees
    // it in the middle of a run — the previews, a character half made — which a shot otherwise
    // never does. With POSESTUDIO_TOON_SETTLE_MS=<long> the previews stand long enough to shoot.
    static const bool asTheyAre = qEnvironmentVariableIsSet("POSESTUDIO_TOON_MAPS_AS_THEY_ARE");
    if (asTheyAre) {
        return;
    }
    // A batch in the making is waited for and taken in here (its finished signal, queued, then
    // finds it gone) — taken, and no next one started: what is still missing is made below.
    if (m_toonMapWatcher != nullptr) {
        auto* watcher = static_cast<QFutureWatcher<ToonMapBatch>*>(m_toonMapWatcher);
        watcher->waitForFinished();
        takeToonMaps(watcher);
    }
    if (!m_renderer) {
        return; // (a failed upload took the renderer down)
    }
    const ToonMapOptions         options = toonMapOptionsOf(m_deferred.toon);
    const std::vector<ToonMapOf> sources = m_renderer->scene().toonMapSources(options);
    if (sources.empty()) {
        return;
    }
    const ToonMapBatch batch = makeToonMaps(sources, options);
    try {
        const int taken = m_renderer->scene().setToonMaps(batch.maps, batch.options);
        if (toonMapTrace()) {
            scriptdetail::say("[ikscript]   [cartoon] %d cartoon map(s) made in %.2f s (waited for), bound to %d zone(s)\n",
                              static_cast<int>(batch.maps.size()), batch.seconds, taken);
        }
    } catch (const VulkanError& e) {
        failDevice("Cartoon map upload", e);
    }
}

// A CARTOON RENDER'S MAPS, MADE AHEAD OF IT. A Cartoon render is of the textures as the cartoon
// settings draw them, and in any other shading mode none of those maps exists yet (the viewport
// is seldom in its Cartoon Shaded mode since the Cartoon tab moved into the Render window): made
// inside the render (makeToonMapsNow) a character's dozen froze the application for seconds with
// no word. The Render window asks for them here first — they are made as the mode makes them, one
// at a time in the background, the largest first, with no preview pass — and draws the picture
// when none is lacking.
int VulkanWindow::cartoonMapsForRender(bool start) {
    if (!m_renderer || vrModeActive()) {
        return 0; // (renderCartoon says why there is no picture)
    }
    const int lacking = static_cast<int>(m_renderer->scene().toonMapSources(toonMapOptionsOf(m_deferred.toon)).size());
    if (lacking == 0) {
        return 0;
    }
    if (start || m_toonMapWatcher == nullptr) {
        // (Asked again while none is in the making: a batch that failed, or maps a setting moved
        // meanwhile now lacks, must not leave the render waiting for nothing.)
        m_toonMapsForRender = true;
        syncToonMaps();
        if (m_toonMapWatcher == nullptr) {
            return 0; // (nothing could be put in the making: the render makes what it lacks itself)
        }
    }
    return lacking;
}

void VulkanWindow::setToonSettings(const ToonSettings& settings) {
    const ToonSettings before = m_deferred.toon;
    m_deferred.toon = clampedToonSettings(settings); // remembered: applies before first expose / after a device loss
    const ToonSettings& toon = m_deferred.toon;
    if (!sameToonMaps(before, toon)) {
        // A setting the cartoon maps are made with has moved (Color Merge, Bold Features, the
        // iris's color): the Cartoon Shaded mode makes PREVIEWS first, so the picture follows
        // the dial, and the full maps once the settings have stood for kToonSettleMs
        // (syncToonMaps) — and the status line counts a new run.
        m_toonMapsMovedAt.start();
        m_toonMapsRunClock.start();
        m_toonPreviewPass = toonPreviews();
        m_toonMapsTotal = 0;
    }
    withRenderer([&toon](VulkanRenderer& r) { r.scene().setToonSettings(toon); });
}

void VulkanWindow::registerToonUndo(const ToonSettings& preEdit) {
    UndoEntry entry;
    entry.kind = UndoEntry::Kind::Toon;
    entry.toon = preEdit;
    m_undoStack.push_back(std::move(entry));
    m_redoStack.clear();
    markProjectDirty(); // the cartoon settings are part of the document
}

bool VulkanWindow::renderCartoon(int width, int height, bool transparent, CartoonPicture& out, QString* error) {
    PerfLog::Scope timed("render.cartoon", 0.0);
    const auto fail = [&](const QString& why) {
        if (error != nullptr) {
            *error = why;
        }
        return false;
    };
    if (!m_renderer) {
        return fail(tr("The viewport is not ready to be rendered yet."));
    }
    if (vrModeActive()) {
        return fail(tr("Leave VR Mode to make a Cartoon render."));
    }
    // The picture is of the pose as it RESTS: a settle or a fall still running is landed first
    // (as a save lands it). It ends no gesture: a drag in flight keeps the pose it has, and a
    // scrub still open — a dial's, a material's, a light's — stays one undo entry.
    landAnimatedEdits();
    width = std::clamp(width, 16, 16384);
    height = std::clamp(height, 16, 16384);
    // The picture is of the textures as the settings draw them: the cartoon maps the scene still
    // lacks are made first — all of them, for a caller that did not have them made ahead
    // (cartoonMapsForRender: the Render window does; the scripted `render … cartoon` does not).
    makeToonMapsNow();
    if (!m_renderer) {
        return fail(tr("The viewport is not ready to be rendered yet."));
    }
    QElapsedTimer               clock;
    VulkanRenderer::CartoonImage image;
    clock.start();
    // THE PICTURE'S LOOK is a render's — the camera's share with the scene's post processing,
    // which the viewport leaves out — and where the post processing changes anything in a Cartoon
    // picture (anything but its defaults: the bloom is no part of one) the picture is drawn once
    // more with it switched off, for the Render window's Compare on its Post Processing tab.
    const CameraLook look = renderLook();
    const CameraLook unprocessed = lookWithPost(look, postSettingsOff());
    const bool       postApplied = !(m_deferred.post == PostSettings());
    // A RENDER's picture: what the Scene panel hides in renders is left out of it, and what it
    // hides in the viewport alone is in it (Scene::setDrawForRender, for this draw's length).
    const SceneRenderDraw forRender(scene());
    try {
        // (With its COMPARISON, the same view as the PBR Shaded mode draws it: the Render window's
        // Compare shows it while held. One more draw, a few hundredths of a second to a few tenths.)
        if (!m_renderer->renderCartoon(static_cast<uint32_t>(width), static_cast<uint32_t>(height), cartoonSupersample(),
                                       transparent, image, /*comparison=*/true, &look, postApplied ? &unprocessed : nullptr)) {
            return fail(tr("There is nothing to render."));
        }
    } catch (const VulkanError& e) {
        // (The device is as it was: the targets of a picture it could not hold are gone again.)
        requestUpdate();
        return fail(tr("The graphics device could not draw a picture of this size (%1).").arg(QString::fromUtf8(e.what())));
    }
    out.width = static_cast<int>(image.width);
    out.height = static_cast<int>(image.height);
    out.supersample = image.supersample;
    out.supersampleAsked = cartoonSupersample();
    out.transparent = transparent;
    out.seconds = static_cast<double>(clock.nsecsElapsed()) * 1.0e-9;
    out.linear = std::move(image.rgba);
    out.comparison = std::move(image.comparison);
    out.comparisonTonemap = image.comparisonTonemap;
    out.unprocessed = std::move(image.unprocessed);
    out.postApplied = postApplied;
    requestUpdate(); // (the viewport's own frame again: its frame slot was the picture's meanwhile)
    return true;
}

// The scripted in-app test's `toon` (tools/ikscripts/README.md): the Cartoon tab's settings, set
// as the tab sets them (no undo entry; the tab is told, so a `uishot` shows them).
//   toon <key> <value>          a scalar, in the TAB's units (a percentage, steps, pixels)
//   toon <color key> <r> <g> <b> a color, as display (sRGB) values 0..1
//   toon style <index | name>    one of the styles
//   toon lines <0|1>, toon paper <0|1>, toon pattern <0|1|2|3>
//   toon undo                    registers what the settings were before the script's last
//                                `toon` line as one undo entry (the tab's gesture end)
//   toon wait [<max ticks>]      runs the application until no cartoon map is pending
void VulkanWindow::scriptToon(const QStringList& w) {
    const auto say = [](const QString& text) { scriptdetail::say("[ikscript]   toon: %s\n", qPrintable(text)); };
    if (w.size() < 2) {
        return;
    }
    const QString  key = w[1];
    const QString  lower = key.toLower();
    ToonSettings   toon = m_deferred.toon;
    const ToonSettings before = toon;
    if (lower == QLatin1String("undo")) {
        registerToonUndo(m_script->toonBefore);
        return;
    }
    if (lower == QLatin1String("wait")) {
        // toon wait [<max ticks>]: the application runs on — its event loop, here — until no
        // cartoon map is pending, as a user waits for the picture to finish, or until the budget
        // of sixtieths of a second is spent (18000, five minutes, unless given: on a machine at
        // work on something else a map that takes a third of a second has been seen to take
        // twenty, and a character has a dozen). What a script uses to look at the maps made IN
        // THE BACKGROUND (the status line, a preview): a `shot` makes them at once instead, and
        // a plain `wait` of a fixed length is a guess at how fast a worker thread is.
        const qint64  budgetMs = static_cast<qint64>(w.size() > 2 ? std::max(1, w[2].toInt()) : 18000) * 16;
        QElapsedTimer clock;
        QEventLoop    loop;
        QTimer        poll;
        clock.start();
        connect(&poll, &QTimer::timeout, &loop, [&]() {
            if (toonMapsPending() == 0 || clock.elapsed() >= budgetMs) {
                loop.quit();
            }
        });
        syncToonMaps(); // (the first batch, if a frame has not put it in the making yet)
        if (toonMapsPending() > 0) {
            poll.start(16);
            loop.exec();
        }
        if (toonMapsPending() > 0) {
            say(QStringLiteral("wait: %1 cartoon map(s) still pending when the wait ran out").arg(toonMapsPending()));
        }
        return;
    }
    if (lower == QLatin1String("style") && w.size() > 2) {
        bool ok = false;
        int  index = w[2].toInt(&ok);
        if (!ok) {
            index = -1;
            const QString name = QStringList(w.mid(2)).join(QLatin1Char(' '));
            for (int i = 0; i < kToonPresetCount; ++i) {
                if (name.compare(QLatin1String(kToonPresetNames[i]), Qt::CaseInsensitive) == 0) {
                    index = i;
                }
            }
        }
        if (index < 0 || index >= kToonPresetCount) {
            say(QStringLiteral("no style '%1'").arg(w[2]));
            return;
        }
        toon = toonStyle(index, toon);
    } else if (lower == QLatin1String("lines") && w.size() > 2) {
        toon.lines = w[2].toInt() != 0;
    } else if (lower == QLatin1String("iris") && w.size() > 2) {
        toon.irisCustom = w[2].toInt() != 0;
    } else if (lower == QLatin1String("paper") && w.size() == 3) {
        toon.paperBackground = w[2].toInt() != 0;
    } else if (lower == QLatin1String("pattern") && w.size() > 2) {
        toon.pattern = w[2].toInt();
    } else if (const ToonColor* color = toonColor(key.toStdString()); color != nullptr && w.size() > 4) {
        toon.*color->member = glm::vec3(colorcurves::srgbToLinear(w[2].toFloat()), colorcurves::srgbToLinear(w[3].toFloat()),
                                        colorcurves::srgbToLinear(w[4].toFloat()));
    } else if (const ToonField* field = toonField(key.toStdString()); field != nullptr && w.size() > 2) {
        toon.*field->member = w[2].toFloat() / field->display;
    } else {
        say(QStringLiteral("unknown setting '%1'").arg(key));
        return;
    }
    m_script->toonBefore = before;
    setToonSettings(toon);
    emit toonRestored(m_deferred.toon); // (the tab follows)
}

/// `toon.<key>` (a scalar in the tab's units), `toon.<color key>.<r|g|b>` (display values),
/// `toon.lines`, `toon.paper`, `toon.pattern`, `toon.style` (the style the settings equal, -1 =
/// none), `toon.mapspending`, and `toon.eyezones` (how many zones of the scene's models are drawn
/// as an eyeball's surfaces: Mesh::isEyeSurface).
bool VulkanWindow::scriptToonMetric(const QString& name, double& value) const {
    const QStringList   parts = name.split(QLatin1Char('.'));
    const ToonSettings& toon = m_deferred.toon;
    if (parts.size() < 2) {
        return false;
    }
    const QString key = parts[1];
    const QString lower = key.toLower();
    if (lower == QLatin1String("mapspending")) {
        // toon.mapspending: the base color maps still waiting for their cartoon map (0 once the
        // Cartoon Shaded mode shows every texture as the settings say).
        value = toonMapsPending();
    } else if (lower == QLatin1String("eyezones")) {
        value = m_renderer ? m_renderer->scene().eyeSurfaceCount() : 0;
    } else if (lower == QLatin1String("lines")) {
        value = toon.lines ? 1.0 : 0.0;
    } else if (lower == QLatin1String("iris")) {
        value = toon.irisCustom ? 1.0 : 0.0;
    } else if (lower == QLatin1String("paper") && parts.size() == 2) {
        value = toon.paperBackground ? 1.0 : 0.0;
    } else if (lower == QLatin1String("pattern")) {
        value = toon.pattern;
    } else if (lower == QLatin1String("style")) {
        value = toonPresetOf(toon);
    } else if (const ToonColor* color = toonColor(key.toStdString()); color != nullptr && parts.size() > 2) {
        // (STRICT, as every metric with a channel is: a letter that is not r, g or b — a typo, an
        // "a" — is no metric, where it used to read the blue channel.)
        const int channel = scriptdetail::channelIndex(parts[2].toLower());
        if (channel < 0 || channel > 2) {
            return false;
        }
        value = colorcurves::linearToSrgb((toon.*color->member)[channel]);
    } else if (const ToonField* field = toonField(key.toStdString()); field != nullptr) {
        value = static_cast<double>(toon.*field->member) * field->display;
    } else {
        return false;
    }
    return true;
}

// The scripted test's `render <name> cartoon [<width> <height>] [transparent]`: a Cartoon render
// of the scene as it stands, saved as render/<name>.png — through the path the Render window's
// Cartoon tab takes once its maps are made (renderCartoon, then RenderSession::showPicture and
// RenderSession::save: the display conversion and the file a user gets) — and read by the
// render metrics (render.ok / .seconds / .mean / .covered, `probe`).
void VulkanWindow::scriptRenderCartoon(const QStringList& words) {
    IkScript& s = *m_script;
    const auto note = [](const QString& text) { scriptdetail::say("[ikscript]   render: %s\n", qPrintable(text)); };
    const QSize  pixels = pixelExtent();
    int          width = pixels.width() & ~1;
    int          height = pixels.height() & ~1;
    bool         transparent = false;
    QVector<int> numbers;
    for (int i = 2; i < words.size(); ++i) {
        bool      isNumber = false;
        const int value = words[i].toInt(&isNumber);
        if (isNumber) {
            numbers.push_back(value);
        } else if (words[i].compare(QLatin1String("transparent"), Qt::CaseInsensitive) == 0) {
            transparent = true;
        }
    }
    if (numbers.size() >= 2) {
        width = numbers[0];
        height = numbers[1];
    }
    CartoonPicture picture;
    QString        error;
    if (!renderCartoon(width, height, transparent, picture, &error)) {
        note(QStringLiteral("cartoon: %1").arg(error));
        return;
    }
    // The picture as the Render window shows and saves it: handed to a render session exactly as
    // the window hands a Cartoon render over (the sRGB curve — the cartoon renderer's colors are
    // display-referred: no tonemap — and straight alpha for a transparent one), so what the
    // scripts read and compare is the picture a user gets. A session needs no engine for this.
    const int    pictureWidth = picture.width;
    const int    pictureHeight = picture.height;
    const int    pictureSupersample = picture.supersample;
    const double pictureSeconds = picture.seconds;
    RenderSession session;
    session.showPicture(std::move(picture));
    if (!session.hasImage()) {
        note(QStringLiteral("cartoon: the picture could not be shown"));
        return;
    }
    QDir(s.outDir).mkpath(QStringLiteral("render"));
    const QString path = s.runPath(QStringLiteral("render/") + words[1] + QStringLiteral(".png"));
    if (!session.save(path, &error)) {
        note(QStringLiteral("could not save %1 (%2)").arg(path, error));
        return;
    }
    const QImage image = session.image(); // (shared, not copied: the session lets go of its own at the end of this call)
    // A picture's mean display value and its covered share (pixels that differ from the top-left
    // corner's — the backdrop — alpha included).
    const auto measure = [](const QImage& picture, double& mean, double& coveredShare) {
        const QRgb corner = picture.pixel(0, 0);
        double     sum = 0.0;
        qint64     covered = 0;
        for (int y = 0; y < picture.height(); ++y) {
            for (int x = 0; x < picture.width(); ++x) {
                const QRgb p = picture.pixel(x, y);
                sum += (qRed(p) + qGreen(p) + qBlue(p)) / 3.0;
                if (qAbs(qRed(p) - qRed(corner)) + qAbs(qGreen(p) - qGreen(corner)) + qAbs(qBlue(p) - qBlue(corner)) +
                        qAbs(qAlpha(p) - qAlpha(corner)) > 12) {
                    ++covered;
                }
            }
        }
        const double count = static_cast<double>(picture.width()) * picture.height();
        mean = sum / count;
        coveredShare = 100.0 * static_cast<double>(covered) / count;
    };
    s.renderOk = 1.0;
    s.renderSeconds = pictureSeconds;
    measure(image, s.renderMean, s.renderCovered);
    s.renderImage = image;
    // THE COMPARISON (what the Render window's Compare shows): saved beside the picture as
    // <name>_compare.png, and read — its mean, its covered share and how far it differs from the
    // picture (the mean absolute difference per channel, in levels; the colors where both have
    // coverage, as the PNG stores them, straight).
    const QImage comparison = session.comparisonImage();
    if (!comparison.isNull() && comparison.size() == image.size()) {
        const QString comparePath = s.runPath(QStringLiteral("render/") + words[1] + QStringLiteral("_compare.png"));
        if (!comparison.save(comparePath)) {
            note(QStringLiteral("could not save %1").arg(comparePath));
        }
        s.renderCompare = 1.0;
        measure(comparison, s.renderCompareMean, s.renderCompareCovered);
        const QImage a = image.convertToFormat(QImage::Format_RGBA8888);
        const QImage b = comparison.convertToFormat(QImage::Format_RGBA8888);
        double       difference = 0.0;
        for (int y = 0; y < a.height(); ++y) {
            const uchar* p = a.constScanLine(y);
            const uchar* q = b.constScanLine(y);
            for (int x = 0; x < a.width() * 4; x += 4) {
                for (int c = 0; c < 3; ++c) {
                    difference += std::abs(static_cast<int>(p[x + c]) - static_cast<int>(q[x + c]));
                }
            }
        }
        s.renderCompareDiff = difference / (3.0 * static_cast<double>(a.width()) * a.height());
        note(QStringLiteral("comparison (PBR Shaded): mean %1, covered %2 %, differs by %3 -> %4")
                 .arg(s.renderCompareMean, 0, 'f', 1)
                 .arg(s.renderCompareCovered, 0, 'f', 1)
                 .arg(s.renderCompareDiff, 0, 'f', 1)
                 .arg(comparePath));
    }
    note(QStringLiteral("cartoon %1 x %2 at %3x: %4 s, mean %5, covered %6 % -> %7")
             .arg(pictureWidth)
             .arg(pictureHeight)
             .arg(pictureSupersample)
             .arg(pictureSeconds, 0, 'f', 2)
             .arg(s.renderMean, 0, 'f', 1)
             .arg(s.renderCovered, 0, 'f', 1)
             .arg(path));
}

} // namespace pose
