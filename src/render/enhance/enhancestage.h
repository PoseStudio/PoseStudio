// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.

/**
 * @file enhancestage.h
 * @brief The AI Enhance pass as one render's last step: given the finished DISPLAY picture of a
 *        render, it runs the pass (EnhanceService) when asked and keeps what the window should show.
 *
 * THE PASS RUNS ONLY WHEN ASKED (run(): the Render window's Render AI button, since 2026-12-12 —
 * until then it ran by itself whenever a render finished with the pass on, and again at every
 * change of its settings). A picture handed over (setPicture) and a setting changed
 * (setSettings) run nothing.
 *
 * WHAT IS SHOWN (shown()): the ENHANCED picture once a run has made one — the pass's picture
 * brought to the render's size and given the render's tone back by the exposure keep
 * (exposurekeep.h; POSESTUDIO_ENHANCE_NO_KEEP=1 leaves it out), with the render's alpha — and the
 * render's own picture (the PLAIN one) before that, and while compare is held. A run that is
 * under way, fails or is stopped leaves the picture shown as it was.
 *
 * THE RESULTS (2026-12-16; until then ONE was kept): every result made of this picture — up to
 * kMostResults, the oldest let go — each with the Strength, the model, the PROMPT, the SEED and
 * whether it was made in tiles (FULL RESOLUTION, below) it was made at (EnhanceResult). One of
 * them is SHOWN (currentResult(); showResult() picks another). Asked again at the settings of
 * any of them, the stage shows it without a run; asked at others, it runs (the result shown until
 * the new one arrives); a new render (setPicture, clear()) lets them all go.
 *
 * VARIATIONS (runVariations, the Render window's Make 4): the pass run at several seeds one after
 * another with the same settings — the first shown when it is made, the others added to the
 * results without being shown, so the picture does not change under the user while they come
 * (variationIndex / variationCount say which is running). A seed already among the results is not
 * run again. Stopped, failed or interrupted, the sequence ends there, what was made kept.
 *
 * THE SEED (EnhanceSettings::seed, 2026-12-14; it was 42 for every run until then): the number
 * the model's noise is made from. The same render at the same settings and seed gives the same
 * picture to the pixel; another seed is another take on it. The whole pass and its close-ups run
 * at it.
 *
 * WHO RUNS IT. The process's EnhanceService, with this stage as the job's owner: another stage's
 * job, or a final render starting (the card released: THE CARD in enhanceservice.h), ends this
 * stage's job, which then says so (state Failed, its message). A stage running a job counts as a
 * running render (running(): RenderSession counts it in RenderActivity, so the viewport's
 * Rendered mode pauses and leaves the card to it).
 *
 * The picture handed to the pass is the render flattened onto the viewport's grey (a transparent
 * render's empty parts are no picture to it), written as a PNG to a temporary folder of the
 * stage's own, as the helper's result is read from one. Over an IMAGE BACKDROP the render is
 * already laid on the picture, and the pass sees the scene on it.
 *
 * THE BACKDROP KEPT (EnhanceSettings::keepBackdrop, a render over an image backdrop only — the
 * session hands the render's COVERAGE with its picture): the pass's picture is laid back over the
 * render's own by that coverage, feathered by a few pixels, so the figure is the pass's and the
 * backdrop — a photograph, and the floor's shadow on it — stays as it was rendered. Applied as
 * what is shown is built (rebuildShown): switching it runs nothing, and shows at once.
 *
 * THE CLOSE-UPS (EnhanceSettings::closeups, a model whose recipe has them: enhancemodels.h). The
 * session hands the render's HANDS AND FEET with its picture — masks of their own visible flesh
 * (renderparts.h). Once the whole picture's pass has finished, each part the whole pass saw at
 * less than two thirds of a close-up's size gets a pass of its own: a square 2.2 times its extent
 * cropped from the RENDER (not from the whole pass's picture, whose own flaws it would carry),
 * enlarged to the recipe's close-up size, run with the recipe's hand or foot prompt at its
 * close-up denoise, brought back, given the render crop's tone by the exposure keep, and laid into
 * the whole pass's picture over the part's mask, feathered — nothing but that part's flesh
 * changes. One result with them; a run stopped or failed among them keeps the whole pass's.
 * THE FACE (EnhanceSettings::faceCloseup, 2026-12-16; ON by default, and only for a model whose
 * recipe has a face prompt) is one more such part — the head's skin and the eyes' opaque surfaces
 * (renderparts.h: never the hair cards) — run with the recipe's face prompt at the face's own
 * denoise (closeupFaceDenoiseFor: a face changes character, younger or older, at a denoise a hand
 * takes in its stride). On by default because the whole pass, which sees a figure's face at a
 * hundred pixels, redraws the PERSON (skin tone, eyes, age: four characters measured), and the
 * close-up, cropped from the render, draws each one's own face back. POSESTUDIO_ENHANCE_SAVE_
 * CLOSEUPS=<folder> saves every close-up's input and picture there (how the face's prompt and
 * strength were chosen).
 *
 * FULL RESOLUTION (EnhanceSettings::fullResolution, 2026-12-16; on by default). The model works at
 * about a megapixel (its recipe's maxPixels), and a larger render was enhanced at that size and
 * enlarged: soft at 4K. A render of more than one and a half times the model's size is cut into
 * overlapping TILES of the model's own size instead (enhancetiles.h: the layout, the overlap, the
 * blend), each cropped from the flattened render, run at its own size with the whole pass's
 * prompt, denoise and seed, given its own crop's tone by the exposure keep, and laid together;
 * the close-ups then follow as after a whole pass (a part is closed up on only where the tiles saw
 * it at less than two thirds of a close-up's size). There is no whole pass: the tiles are the
 * pass. A run stopped or failed among the tiles has no picture, and the one shown stays. Off, or
 * for a render of the model's size, the one whole pass as before.
 *
 * THE NEGATIVE PROMPT (EnhanceSettings::negative): the model's own unless the settings say
 * another; a model run at cfg 1 is given its recipe's negativeCfg when there is one
 * (EnhanceRecipe::cfgFor).
 *
 * THE LORAS (EnhanceSettings::loras, 2026-12-13): the LoRAs chosen, each at its weight, applied to
 * the whole pass and to its close-ups alike. A LoRA made for another model than the run's, or no
 * longer in the models folder, is LEFT OUT of the run (leftOutLoras() says which, and why:
 * EnhanceService::lorasFor). They are part of what a result is made with, as the prompt is.
 *
 * GUI thread only. QtGui (QImage).
 */

#ifndef POSESTUDIO_ENHANCESTAGE_H
#define POSESTUDIO_ENHANCESTAGE_H

#include "enhancebackend.h"
#include "enhancemodels.h"
#include "enhancetiles.h"
#include "renderparts.h"

#include <QImage>
#include <QObject>
#include <QPair>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QVector>

#include <memory>
#include <utility>
#include <vector>

class QTemporaryDir;

namespace pose {

struct EnhanceModelChoice; // (enhancemodelstore.h: a model the store offers)

/// THE SEED's default — the seed every run had before it was a setting, so a picture made then is
/// made again — and its largest value: 32 bits, what every random generator of the runtime reads
/// (its CPU generators read no more; a seed past them would only repeat a smaller one's picture).
inline constexpr qint64 kDefaultEnhanceSeed = 42;
inline constexpr qint64 kMostEnhanceSeed = 4294967295LL;

struct EnhanceSettings {
    int strength = 50;  ///< 0-100 (the model's own mapping to a denoise: EnhanceRecipe::denoiseFor)
    qint64 seed = kDefaultEnhanceSeed; ///< 0..kMostEnhanceSeed: the model's noise (THE SEED, the file comment)
    QString modelKey;   ///< an EnhanceModelChoice::key; "" = the service's pick
    /// THE PROMPT the pass runs with (2026-12-12: the Render window's Prompt row). "" = the model's
    /// own, its recipe's (enhancemodels.h). A prompt equal to the model's own, but for the white
    /// space at its ends, is the model's own.
    QString prompt;
    /// THE NEGATIVE PROMPT: the model's own (negativeIsOwn), or this one — an empty one is none.
    QString negative;
    bool negativeIsOwn = true;
    /// Over an image backdrop: the pass's picture laid back over the render's own backdrop by
    /// the render's coverage (feathered); false: the backdrop is enhanced with the scene.
    bool keepBackdrop = true;
    /// THE CLOSE-UPS of the hands and feet (the file comment), for a model that makes them.
    bool closeups = true;
    /// THE FACE'S CLOSE-UP (the file comment), for a model that makes one. On by default.
    bool faceCloseup = true;
    /// FULL RESOLUTION (the file comment): a render larger than the model's size run in tiles of
    /// the model's size; false, enhanced at the model's size and enlarged.
    bool fullResolution = true;
    /// THE LORAS (the file comment): each a LoRA's key (its file's clean path; "" = an empty slot)
    /// and its weight in percent.
    QVector<QPair<QString, int>> loras;
    /// THE DEVICE the pass runs on: a device's name as the helper lists it (enhancememory.h;
    /// "Vulkan0", "CPU"), "" = automatic — the runtime's best. No part of a result: the same
    /// picture whichever device makes it. A device no longer listed is automatic.
    QString device;
};

/// A RESULT of the pass, as kept (THE RESULTS, the file comment): its picture, a small copy of it
/// for the Render window's strip, and what it was made with.
struct EnhanceResult {
    QImage picture;   ///< the enhanced picture, of the render's size, with the render's alpha
    QImage thumbnail; ///< the picture made small (kResultThumbnailHeight high)
    int strength = -1;
    qint64 seed = -1;
    QString model;    ///< the model's key (EnhanceModelChoice::key)
    QString prompt;
    QString negative;
    QVector<EnhanceJobLora> loras;
    QString recipe;   ///< the model's recipe as it was (EnhanceStage::recipeMark)
    int closeups = 0; ///< the close-ups it was made with (every one laid in; 0 for a partial result)
    bool partial = false; ///< stopped or failed among its close-ups: the result of no setting
    int closeupCount = 0; ///< how many close-ups were laid in
    bool tiled = false;   ///< made in tiles (FULL RESOLUTION)
    int tiles = 0;
    double seconds = 0.0; ///< the helper's time making it
    QString tag;      ///< the caller's own word for the settings it was asked at (the Render window's key)
};

class EnhanceStage final : public QObject {
    Q_OBJECT

public:
    enum class State {
        Idle,        ///< nothing has been asked of this picture (or there is none)
        Running,     ///< the pass is running
        Done,        ///< the enhanced picture is the result of the last run asked for
        Failed,      ///< the last run failed or was ended (message())
        Stopped,     ///< the user stopped the run (stop()): the picture shown is as it was
        Unavailable, ///< it cannot run: no engine, no model, the model not downloaded (message())
        Interrupted, ///< something else that needs the graphics card ended the run — a render that
                     ///< started, another pass (message() says which): nothing failed, and asked
                     ///< again the pass runs again
    };

    explicit EnhanceStage(QObject* parent = nullptr);
    ~EnhanceStage() override;

    /// The Strength, the model, the prompt and the backdrop the NEXT run is made with. Runs
    /// nothing; the backdrop's choice is applied to the result shown at once.
    void setSettings(const EnhanceSettings& settings);
    const EnhanceSettings& settings() const { return m_settings; }

    /// A finished render's display picture: 8-bit RGBA, straight alpha. A job in flight is ended
    /// and the last result let go; nothing runs until run().
    /// @p coverage: over an IMAGE BACKDROP, the render's coverage (8-bit grey, the picture's size:
    /// the scene and its floor's shadow over the picture) — what the backdrop is kept by; null
    /// for any other render.
    /// @p parts: the render's hands and feet (renderparts.h), at the picture's size — what the
    /// close-ups are made of.
    void setPicture(const QImage& plain, const QImage& coverage = QImage(),
                    const std::vector<RenderPart>& parts = {});
    /// Whether the picture has a backdrop to keep (setPicture's coverage).
    bool hasBackdropMatte() const { return !m_coverage.isNull(); }
    /// Whether there is a render to run the pass on (setPicture, and no clear() since).
    bool hasPicture() const { return !m_plain.isNull(); }
    /// Runs the pass on the picture with the settings (Render AI). A result of these settings
    /// kept is shown with no run, a run of them in flight goes on; a run at other settings in
    /// flight is ended first (and a sequence of variations with it). False — nothing asked — when
    /// there is no picture. @p tag is kept with the result (currentTag()).
    bool run(const QString& tag = QString());
    /// VARIATIONS: the pass run at each of @p seeds in turn, with the settings otherwise as they
    /// are (the file comment). @p tags, one a seed, are kept with the results. False when there is
    /// no picture or the two lists differ in length.
    bool runVariations(const QVector<qint64>& seeds, const QStringList& tags);
    /// The variation running (1-based) and how many were asked for: 0 when no sequence runs.
    int variationIndex() const { return m_variationCount > 0 ? m_variationIndex : 0; }
    int variationCount() const { return m_variationCount; }

    /// THE RESULTS kept of this picture, oldest first (THE RESULTS, the file comment).
    static constexpr int kMostResults = 8;
    static constexpr int kResultThumbnailHeight = 96;
    int resultCount() const { return static_cast<int>(m_results.size()); }
    const EnhanceResult* result(int index) const;
    /// The result shown (-1: none).
    int currentResult() const { return m_current; }
    /// The tag of the result shown ("" without one).
    QString currentTag() const;
    /// Shows result @p index (the Render window's strip). False for none such.
    bool showResult(int index);
    /// A new render begins: the job in flight ended, the picture and the result let go.
    void clear();
    /// Stops a run in flight (the Render window's Esc): the helper's job is ended and the picture
    /// shown stays as it was (a result kept from an earlier run, else the render's own). Nothing
    /// when no run is in flight.
    void stop();
    /// While held, the render's own picture is shown.
    void setComparing(bool comparing);
    bool comparing() const { return m_comparing; }

    /// What the window shows (null: no picture).
    const QImage& shown() const { return m_shown; }
    /// Whether shown() is other than the render's own picture.
    bool showsEnhanced() const { return m_showsEnhanced; }
    /// The last result at the picture's size (null: none).
    const QImage& enhanced() const { return m_enhanced; }
    int enhancedStrength() const { return m_enhancedStrength; }
    /// The seed the last result was made with (-1: none).
    qint64 enhancedSeed() const { return m_enhancedSeed; }
    QString enhancedModel() const { return m_enhancedModel; }
    /// The prompt the last result was made with, as the helper was given it.
    QString enhancedPrompt() const { return m_enhancedPrompt; }
    /// The prompt of the run in flight, or of the last run started ("" before any).
    QString runPrompt() const { return m_runPrompt; }
    /// The prompt @p settings would run @p recipe with: theirs, or the recipe's own when theirs is
    /// empty — what the helper is given.
    static QString effectivePrompt(const EnhanceSettings& settings, const EnhanceRecipe& recipe);
    /// The negative prompt likewise: theirs, or the recipe's own while negativeIsOwn.
    static QString effectiveNegative(const EnhanceSettings& settings, const EnhanceRecipe& recipe);
    /// EVERYTHING OF A MODEL'S OWN SETTINGS a pass is made with, as one piece of text: its recipe
    /// (steps, guidance, sampler, the denoise range, the close-ups' prompts and size) and its
    /// files. A result is kept with it — a model whose settings file was edited since makes
    /// another — and the Render window's key of "what Render AI would make" holds it too
    /// (recipeMarkFor: of the model @p modelKey names, "" where there is none).
    static QString recipeMark(const EnhanceModelChoice& choice);
    static QString recipeMarkFor(const QString& modelKey);
    /// The negative prompt of the last result, as the helper was given it.
    QString enhancedNegative() const { return m_enhancedNegative; }
    /// The LoRAs the last result was made with, as the helper was given them.
    const QVector<EnhanceJobLora>& enhancedLoras() const { return m_enhancedLoras; }
    /// The LoRAs chosen that the run in flight, or the last run started, left out: "<name>: <why>".
    QStringList leftOutLoras() const { return m_leftOutLoras; }
    /// The hands and feet the picture has (setPicture's parts).
    int parts() const { return static_cast<int>(m_parts.size()); }
    /// How many close-ups the last result was made with.
    int closeupsMade() const { return m_enhancedCloseupCount; }
    /// While a run is making its close-ups: which (1-based) and how many; 0 otherwise.
    int closeupIndex() const { return m_phase == Phase::Closeup ? m_closeupIndex + 1 : 0; }
    int closeupCount() const { return m_phase == Phase::Closeup ? static_cast<int>(m_closeupQueue.size()) : 0; }
    /// While a run is making its tiles (FULL RESOLUTION): which (1-based) and how many; 0 otherwise.
    int tileIndex() const { return m_phase == Phase::Tile ? m_tileIndex + 1 : 0; }
    int tileCount() const { return m_phase == Phase::Tile ? m_tileGrid.count() : 0; }
    /// How many tiles the last result was made of (0: one whole pass).
    int tilesMade() const { return m_enhancedTiles; }
    /// Whether a run of @p settings on a picture of @p width × @p height, with a model run at
    /// @p maxPixels, is made in tiles (FULL RESOLUTION).
    static bool runsInTiles(const EnhanceSettings& settings, int width, int height, qint64 maxPixels);
    /// … and whether a run now — these settings, the picture held, the chosen model — would be. The
    /// Render window's key for Render AI reads it: "Full resolution" is another setting only for a
    /// render it would tile.
    bool runsInTilesNow() const;

    State state() const { return m_state; }
    bool running() const { return m_state == State::Running; }
    /// Why it failed or cannot run; empty otherwise.
    QString message() const { return m_message; }
    /// The running pass's stage ("loading", "sampling", …) and steps (0 = unknown).
    QString stage() const { return m_stage; }
    int step() const { return m_step; }
    int steps() const { return m_steps; }
    /// How long the last finished run took, in seconds (the helper's own time).
    double seconds() const { return m_seconds; }
    /// The standard model a download would make runnable when the state is Unavailable for
    /// want of its files ("" otherwise): the window offers that download.
    QString wantsDownload() const { return m_wantsDownload; }

signals:
    void shownChanged();
    void stateChanged();
    void runningChanged(bool running);
    /// A result was added, let go or shown (resultCount, currentResult).
    void resultsChanged();

private:
    enum class Phase { Whole, Tile, Closeup };
    /// One close-up to make: the part, and the square it is cropped from (picture pixels).
    struct Closeup {
        int   part = 0;
        QRect crop;
    };

    /// What a run at @p settings would be made with: what decides whether a result is of them.
    struct RunIdentity {
        QString key; ///< the model's ("" without one)
        int strength = 0;
        qint64 seed = 0;
        QString prompt;
        QString negative;
        int closeups = 0;
        bool tiled = false;
        QString recipe;
        QVector<EnhanceJobLora> loras;
        bool matches(const EnhanceResult& result) const;
    };
    RunIdentity identityOf(const EnhanceSettings& settings, QStringList* leftOut) const;
    /// The result kept of @p identity (never a partial one); -1 for none.
    int findResult(const RunIdentity& identity) const;
    /// @p made added to the results (or in place of one of the same settings), shown when @p show.
    void storeResult(EnhanceResult made, bool show);
    /// Result @p index made the one shown: the enhanced* values are its.
    void adopt(int index);
    /// The sequence of variations goes on with its next seed — or ends, Done.
    void startNextVariation();
    /// The sequence of variations ends where it is (nothing more is run).
    void endVariations();
    bool runWith(const EnhanceSettings& settings, const QString& tag);
    void start(const EnhanceSettings& settings);
    /// The close-ups the run makes, by the parts and the recipe (nothing for a model without them),
    /// for a pass that saw the render at @p passScale of its size (1 for tiles).
    std::vector<Closeup> planCloseups(const EnhanceRecipe& recipe, double passScale) const;
    /// Starts the next tile, or — the last laid — goes on to the close-ups (FULL RESOLUTION).
    void startNextTile();
    /// A tile's picture, kept to its crop's tone, laid on the canvas.
    bool layTile(const QString& output);
    /// The picture the tiles make, once all are laid: on to the close-ups, or the run's end.
    void tilesDone();
    /// Starts the next close-up of the queue, or finishes the run with the picture made so far.
    void startNextCloseup();
    /// A close-up's picture laid into m_working over its part's mask.
    bool layCloseup(const QString& output);
    /// THE RUN IS OVER: @p result is the result, made with the run's settings — with every
    /// close-up of the run (@p complete) or with @p closeupsMade of them laid in (a run stopped
    /// or failed among them: a result of neither setting, see run()) — and the state becomes
    /// @p end with @p message, said once.
    void finishRun(QImage result, bool complete, int closeupsMade, State end, const QString& message = QString());
    /// The close-ups a run at @p settings with @p recipe makes: kCloseupsLimbs | kCloseupsFace.
    static int closeupsWanted(const EnhanceSettings& settings, const EnhanceRecipe& recipe);
    static constexpr int kCloseupsLimbs = 1; ///< the hands and feet
    static constexpr int kCloseupsFace = 2;  ///< the face
    /// The result kept and everything made of the picture are let go (setPicture, clear).
    void forgetResult();
    /// The whole pass's picture brought to the render's size and tone (the keep).
    QImage broughtBack(const QString& output) const;
    void connectService();
    void setState(State state, const QString& message = QString());
    void rebuildShown();
    void jobFinished(const QString& output, double seconds);
    /// The job in flight ended without a picture: it failed (@p end Failed) or was ended by
    /// something else (Interrupted), and @p message says why.
    void jobEnded(const QString& message, State end = State::Failed);

    EnhanceSettings m_settings;
    QImage m_plain;
    QImage m_coverage; ///< the render's coverage over a picture backdrop, as handed over (null: none to keep)
    QImage m_matte;    ///< m_coverage feathered (Grayscale8), made when a result is first shown by it
    QImage m_enhanced;
    QImage m_mixed;       ///< m_enhanced with the backdrop kept (the render's own beside the matte), once made
    qint64 m_mixedOf = 0; ///< … of the result with this cacheKey
    QString m_runRecipe;      ///< the model's recipe the run in flight was started with (recipeMark)
    QString m_enhancedRecipe; ///< … and the result kept was made with
    int m_enhancedStrength = -1;
    qint64 m_enhancedSeed = -1;
    QString m_enhancedModel;
    QString m_enhancedPrompt;
    QImage m_shown;
    bool m_showsEnhanced = false;
    bool m_comparing = false;

    State m_state = State::Idle;
    QString m_message;
    QString m_stage;
    int m_step = 0;
    int m_steps = 0;
    double m_seconds = 0.0;
    double m_runSeconds = 0.0; ///< the helper's time so far of the run in flight (m_seconds is the last result's)
    QString m_wantsDownload;

    int m_runStrength = 0;
    qint64 m_runSeed = kDefaultEnhanceSeed;
    QString m_runModel;
    QString m_runPrompt;
    QString m_runNegative;
    int m_runCloseups = 0; ///< closeupsWanted() of the run in flight
    QVector<EnhanceJobLora> m_runLoras;
    QVector<EnhanceJobLora> m_enhancedLoras;
    QStringList m_leftOutLoras;
    QString m_enhancedNegative;
    int m_enhancedCloseups = 0;   ///< … of the result kept, every one of them laid in
    bool m_enhancedPartial = false; ///< the result kept was stopped or failed among its close-ups
    int m_enhancedCloseupCount = 0;
    bool m_runTiled = false;   ///< the run in flight, or the last one started, is made in tiles
    bool m_enhancedTiled = false; ///< … and the result kept was (FULL RESOLUTION)
    int m_enhancedTiles = 0;   ///< how many tiles the result kept was made of
    enhance::EnhanceTileGrid m_tileGrid; ///< the run's tiles
    int m_tileIndex = 0;
    std::unique_ptr<enhance::EnhanceTileCanvas> m_canvas; ///< the tiles laid so far
    EnhanceJob m_tileBase;     ///< the job every tile is made from (its input, output and size set a tile)
    std::vector<RenderPart> m_parts;
    /// The render as the pass sees it — flattened onto the grey, RGBX8888 — made and written once a
    /// picture: what the pass is handed, what its picture is kept to, and the close-ups' crops.
    QImage m_input;
    QImage m_working; ///< the run's picture so far: the whole pass's, the close-ups laid in
    Phase m_phase = Phase::Whole;
    std::vector<Closeup> m_closeupQueue;
    int m_closeupIndex = 0;
    EnhanceJob m_closeupBase; ///< the whole pass's job, the close-ups' starting point
    QString m_closeupHand;    ///< the run's recipe's close-up prompts and size
    QString m_closeupFoot;
    QString m_closeupFace;
    double m_closeupFaceDenoise = 0.0; ///< the face's own denoise at the run's Strength
    int m_studyNumber = 0;             ///< the close-up in flight's number (POSESTUDIO_ENHANCE_SAVE_CLOSEUPS)
    int m_closeupSize = 512;
    int m_jobNumber = 0;
    bool m_connected = false;
    std::vector<EnhanceResult> m_results; ///< THE RESULTS (oldest first)
    int m_current = -1;                   ///< … the one shown
    QString m_runTag;                     ///< the tag of the run in flight
    bool m_runBackground = false;         ///< the run in flight is a variation not to be shown when made
    std::vector<std::pair<qint64, QString>> m_variationQueue; ///< the seeds (and tags) still to run
    EnhanceSettings m_variationSettings;  ///< the settings the sequence was asked at
    int m_variationIndex = 0;
    int m_variationCount = 0;
    std::unique_ptr<QTemporaryDir> m_temp;
};

} // namespace pose

#endif // POSESTUDIO_ENHANCESTAGE_H
