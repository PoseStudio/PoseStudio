// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file rendersession.h
 * @brief One production render at a time, driven from the GUI thread: starts the engine on a
 *        captured scene, polls it, and keeps the image as it stands — the linear pixels the
 *        engine made, and the picture of them the viewport's display transform gives.
 *
 * The engine renders on its own threads (renderengineapi.h); nothing here blocks. A QTimer
 * polls its status a few times a second and, when the image has changed, copies it out and
 * re-makes the display picture: the engine's linear RGBA through the viewport's own last step
 * (the ACES fit where the scene's tonemap is on, then the sRGB curve), so a render looks like
 * the viewport's PBR mode, path traced. The scene the render was started with is HELD for as
 * long as the engine may read from it — that is this class's part of the interface's promise.
 *
 * The engine library itself is loaded on first use (RenderSession::engine): an application
 * started to pose pays nothing for the renderer.
 *
 * WHOSE ENGINE. An engine instance renders ONE thing at a time, and starting it ends what it was
 * rendering (renderengineapi.h). The process has one shared instance, which a session renders on
 * while no OTHER session's render is on it; while one is — the Render window's render running,
 * and a material saved meanwhile whose icon is a render of its own, or a script's `render` — the
 * session renders on an instance of its own instead (RenderEngineLibrary::createEngine), beside
 * the first. So no session's start ever ends another session's render, and a session reads the
 * status and the pixels of the engine ITS render runs on and of no other. (The viewport's
 * Rendered mode has an instance of its own from the start, and pauses for every final render:
 * activity().)
 */

#ifndef RENDERSESSION_H
#define RENDERSESSION_H

#include "renderengineapi.h"
#include "renderenginelibrary.h"
#include "renderscene.h"
#include "splatcomposite.h"

#include <QImage>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVector>

#include <memory>
#include <vector>

namespace pose {

class EnhanceStage;

/// What the user chooses for a render.
struct RenderOptions {
    int     width = 1920;
    int     height = 1080;
    int     samples = 256;
    QString deviceId;        ///< a RenderDevice::id; empty = the CPU
    bool    denoise = true;
    bool    transparent = false; ///< no backdrop: the image's alpha is the scene's coverage
};

struct RenderDevice {
    QString               id;
    QString               name;
    renderapi::DeviceType type = renderapi::DeviceType::Cpu;
    /// The name with its kind where one device is listed twice ("… (OptiX)", "… (CUDA)").
    QString label() const;
};

/// What RenderSession::activity() returns: changed(n) whenever the number of running final
/// renders does.
class RenderActivity : public QObject {
    Q_OBJECT
signals:
    void changed(int running);
};

class RenderSession : public QObject {
    Q_OBJECT

public:
    explicit RenderSession(QObject* parent = nullptr);
    ~RenderSession() override;

    /// The process's shared render engine, loaded on first call. Null — with @p error saying
    /// why — in a build without one, when it will not load, and once the application is about to
    /// quit (the engine is destroyed then, every session's render ended first: see
    /// rendersession.cpp's shutDownEngine — never hold the pointer). For what an engine can be ASKED
    /// (its name, its devices): a render is started through a session, which knows whether this
    /// instance is free (see the file comment).
    static renderapi::Engine* engine(QString* error = nullptr);
    /// A further engine of the same library, the caller's own (the viewport's interactive render:
    /// renderenginelibrary.h). Null without an engine.
    static std::unique_ptr<RenderEngineInstance> createEngine(QString* error = nullptr);
    /// Whether an engine is installed at all (nothing is loaded).
    static bool engineInstalled();
    /// How many final renders are running in the process now, and a signal (on the object
    /// returned) whenever that changes: the viewport's interactive render pauses for them — one
    /// device is not shared by two renders that each want all of it.
    static int             activeRenders();
    static RenderActivity* activity();
    /// "Cycles 5.3.0", or "" without an engine.
    static QString engineName();
    /// The engine's devices, the CPU first (empty without an engine).
    static QVector<RenderDevice> devices();
    /// The device a first render uses: the first GPU, preferring a hardware ray-tracing one,
    /// else the CPU.
    static QString defaultDeviceId();
    /// THE LARGEST PICTURE a render is made at, of either kind: @p width and @p height brought to
    /// no side over 16384 pixels and no more than 8192 × 8192 pixels' worth, in proportion (to
    /// even numbers), and to 16 at least. start() applies it; a Cartoon render's caller does.
    static void clampSize(int& width, int& height);

    /// Starts rendering @p scene (held until the render has ended). False with @p error when
    /// there is no engine or it refuses. A render THIS session is running is stopped first;
    /// another session's goes on, and this one renders beside it. The size asked for is bounded
    /// (clampSize) — options() says the size the render has.
    bool start(std::shared_ptr<RenderSceneHolder> scene, const RenderOptions& options, QString* error = nullptr);
    /// Stops the render (the image so far stays).
    void stop();
    /// STOPS AND FORGETS: the render this session runs is stopped (as stop()), the AI Enhance
    /// pass ended and its results let go, and every picture the session holds dropped — the
    /// render, its comparison, its picture before the post processing, what a relook starts from
    /// — so that image() is null and status() Idle. imageChanged() and statusChanged() are said.
    /// (What the Render window does when it is closed: a window opened again starts blank.)
    void clear();
    /// Waits for the render this session is running to END, in a LOCAL EVENT LOOP — the
    /// application's timers and events go on meanwhile, so never from the middle of a gesture —
    /// and, given a @p timeoutMs above 0, stops it once that has passed. True when the render
    /// finished with an image (status() says what happened otherwise). For a render made on the
    /// spot and waited for: a material's icon, the scripted test's `render`.
    bool waitUntilEnded(int timeoutMs = 0);
    /// Shows a picture that was made WITHOUT an engine — a Cartoon render, drawn by the viewport's
    /// own renderer (renderscene.h: CartoonPicture) — as a finished render: the image, the status
    /// (Finished, the picture's seconds), ended(). A render this session is running is stopped
    /// first. The picture's colors are display-referred: shown through the sRGB curve alone.
    /// False — and what the session held stays as it was, but for that stop — when @p picture
    /// is not a picture (an empty size, fewer pixels than its size says).
    bool showPicture(CartoonPicture picture);
    /// Whether the picture shown is a Cartoon render's (showPicture), not an engine's.
    bool cartoon() const { return m_cartoon; }
    /// A Cartoon render's SUPERSAMPLING: the factor the picture shown was drawn at and averaged
    /// down from, and the factor that was asked for (more than it was drawn at where the graphics
    /// device had no room: the picture's lines are a little less smooth). 1 and 1 for any other.
    int cartoonSupersample() const { return m_cartoonSupersample; }
    int cartoonSupersampleAsked() const { return m_cartoonSupersampleAsked; }
    /// A Cartoon render's COMPARISON (renderscene.h: CartoonPicture::comparison) as the 8-bit
    /// picture the Render window shows while Compare is held: the same view as the viewport's PBR
    /// Shaded mode draws it. Null for any other picture, and for a Cartoon render made without one.
    /// Not what Save writes.
    const QImage& comparisonImage() const { return m_comparison; }
    /// THE PICTURE BEFORE ITS POST PROCESSING (the Post Processing tab's Compare): the render as
    /// it is with every setting of that tab off — the camera's white balance and a fisheye's bend
    /// kept (they are the camera's), no bloom, no AI Enhance pass — as the 8-bit picture the window
    /// shows while Compare is held. hasUnprocessed(): there is one — a Cartoon render's, drawn
    /// beside it (renderscene.h: CartoonPicture::unprocessed), or an engine's render that has
    /// ended and is kept (canRelook), made from what is kept the first time it is asked for. It
    /// does not depend on the post processing chosen, so a relook leaves it as it is. Not what
    /// Save writes.
    bool          hasUnprocessed() const;
    const QImage& unprocessedImage() const;

    bool                     running() const { return m_running; }
    const renderapi::Status& status() const { return m_status; }
    const RenderOptions&     options() const { return m_options; }

    /// THE PICTURE SHOWN, and what Save writes: the render as displayed (8-bit sRGB; alpha kept
    /// for a transparent render) — or, once the AI Enhance pass has made one (enhanceStage()), the
    /// pass's picture (the render's own again while its compare is held). Null before a render's
    /// first pixels.
    const QImage& image() const;
    /// The render's own picture, whatever the AI Enhance pass shows.
    const QImage& plainImage() const { return m_image; }
    /// The AI Enhance pass of this session's renders (enhancestage.h), made on first use; it runs
    /// when it is asked to (EnhanceStage::run). A Cycles render that FINISHES is handed to it —
    /// before ended() is emitted — and a render that
    /// starts, or a cartoon picture shown, clears it. While it runs it counts as a running render
    /// (activeRenders(), activity()), so the viewport's Rendered mode pauses for it.
    EnhanceStage* enhanceStage();
    /// The pass if it has been made, else null.
    EnhanceStage* existingEnhanceStage() const { return m_stage.get(); }
    /// Whether this render's picture has the scene's Gaussian splats composited into it.
    bool compositesSplats() const { return m_composited; }
    /// Over an IMAGE BACKDROP: the render's coverage, 8-bit grey at its size (the scene and its
    /// floor's shadow over the picture) — the AI Enhance pass keeps the backdrop by it. Null for
    /// any other render.
    const QImage& backdropCoverage() const { return m_coverage; }
    bool          hasImage() const { return !m_image.isNull(); }

    /// THE POST PROCESSING OF A FINISHED RENDER, CHANGED WITHOUT RENDERING AGAIN. The lens
    /// effects, the bloom and the film grain (scene/postsettings.h) are applied to the engine's
    /// finished picture, so an engine's render that has ended is given other settings from the
    /// picture it keeps from before them: relook() makes the picture again under @p post — the
    /// camera's white balance and a fisheye's bend as rendered — says imageChanged(), and hands
    /// the new picture to the AI Enhance pass (whose results were of the old one, and go).
    /// postSettings() is what the picture shown was made with. canRelook(): an engine's picture
    /// that has ended and is kept (not a Cartoon picture, which the viewport's renderer draws
    /// with its look in; not while a render runs; not where there was no room to keep it).
    /// relook() is false where it cannot — the picture is then as it was.
    bool                canRelook() const;
    bool                relook(const PostSettings& post);
    const PostSettings& postSettings() const { return m_post; }

    /// Saves the image: `.exr` the engine's LINEAR pixels (32-bit float, before the tonemap —
    /// for compositing and grading), anything else the picture as displayed (PNG, JPEG, …).
    bool save(const QString& path, QString* error = nullptr) const;

signals:
    /// The status changed (progress, the engine's text, the state).
    void statusChanged();
    /// The image changed — also to NO image: a render that starts has none until its first
    /// pixels (image() is null then).
    void imageChanged();
    /// The render ended: finished, cancelled or failed (status().state says which).
    void ended();

private:
    void poll();
    void refreshImage();
    /// m_linear (premultiplied RGBA floats) as the 8-bit picture m_image, already of its size:
    /// through the display transform (@p tonemap: the ACES fit first), alpha kept or opaque.
    void makeDisplayPicture(bool tonemap, bool keepAlpha);
    /// Bends m_coverage as the camera's lens bends the picture (refreshImage).
    void bendCoverage();
    /// m_linear, holding the picture as it is BEFORE the look, given m_look (the bloom made of
    /// m_bloomSource), m_coverage made of m_coverageBase, and — unless @p displayMade says it
    /// stands and the look changes nothing — the display picture made of it.
    void applyLook(bool displayMade);
    /// The close-up parts as the AI Enhance pass may use them: none under a lens that bends.
    std::vector<RenderPart> partsForStage() const;
    /// The same for any linear picture @p linear of @p w × @p h into @p into (already of its size).
    /// With @p lightAsCoverage (a transparent Cartoon picture) light where nothing covers — a
    /// glow round the figure — is given the coverage it needs to be seen: see the definition.
    static void displayPictureOf(const float* linear, int w, int h, QImage& into, bool tonemap, bool keepAlpha,
                                 bool lightAsCoverage = false);
    void finishRun();

    QTimer                             m_timer;
    std::shared_ptr<RenderSceneHolder> m_scene; // held while the engine may read it
    // An engine instance of this session's own, made the first time the shared one was busy.
    // (Declared after m_scene: destroyed before the scene its last render read.)
    std::unique_ptr<RenderEngineInstance> m_ownEngine;
    renderapi::Engine*                 m_engine = nullptr; // the engine this session's render is running on (null: none is)
    RenderOptions                      m_options;
    QByteArray                         m_deviceId; // (the UTF-8 the engine is handed)
    renderapi::Status                  m_status;
    bool                               m_running = false;
    bool                               m_tonemap = true;
    CameraLook                         m_look;            // the camera's white balance and the post processing, applied to an engine's picture (refreshImage)
    PostSettings                       m_post;            // … the post processing it was made with (postSettings(), relook())
    std::vector<float>                 m_base;            // an engine's picture before the look (relook() starts from it); empty: not kept
    BloomSource                        m_bloomSource;     // … and what its bloom is made of (the engine's own picture, reduced)
    QImage                             m_coverageBase;    // m_coverage before the lens bent it
    bool                               m_cartoon = false; // the picture is showPicture's
    int                                m_cartoonSupersample = 1;      // … drawn at this factor
    int                                m_cartoonSupersampleAsked = 1; // … where this one was asked for
    quint64                            m_shownVersion = 0;
    std::vector<float>                 m_linear; // the picture's linear pixels: RGBA, row 0 = top
    QImage                             m_image;
    QImage                             m_comparison; // a Cartoon render's comparison (comparisonImage)
    mutable QImage                     m_unprocessed;      // unprocessedImage(): a Cartoon render's, or an engine's made when first asked for
    mutable bool                       m_unprocessedMade = false;    // … an engine's has been made of m_base (still null: no room for it)
    bool                               m_unprocessedIsImage = false; // a Cartoon render drawn with no post processing is its own
    std::unique_ptr<SplatComposite>    m_composite; // a scene with Gaussian splats, while its render runs (splatcomposite.h)
    bool                               m_composited = false; // … and whether the picture has them composited in (kept after it)
    QImage                             m_coverage;           // backdropCoverage()
    std::vector<RenderPart>            m_parts;              // the hands and feet the picture shows (AI Enhance's close-ups)
    std::unique_ptr<EnhanceStage>      m_stage; // the AI Enhance pass (made on first use)
    bool                               m_stageCounted = false; // its run counted in the running renders
};

} // namespace pose

#endif // RENDERSESSION_H
