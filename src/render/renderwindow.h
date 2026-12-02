// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file renderwindow.h
 * @brief The Render window (Render → Render Image, F12): a production render of the scene as
 *        the viewport shows it, appearing as it renders, with what a render is chosen by — size,
 *        samples, device, denoising — and Save Image.
 *
 * One per process (RenderWindow::open), a window of its own owned by the main window, like the
 * User Manual: the viewport stays free, and posing goes on while a render runs — the render is
 * of the scene as it stood when Render was pressed (RenderSession holds that snapshot). The
 * window knows nothing of the viewport: it is given a function that captures the scene
 * (setSceneSource — main.cpp hands it ViewportWidget::captureRenderScene).
 */

#ifndef RENDERWINDOW_H
#define RENDERWINDOW_H

#include "rendersession.h"

#include <QPointer>
#include <QWidget>

#include <functional>
#include <memory>

class QCheckBox;
class QLabel;
class QProgressBar;
class QPushButton;

namespace pose {

class DragNumberBox;
class MenuPickerButton;
class RenderImageView;

class RenderWindow : public QWidget {
    Q_OBJECT

public:
    using SceneSource = std::function<std::shared_ptr<RenderSceneHolder>()>;
    /// A Cartoon render of the scene at a size (ViewportWidget::renderCartoon), and the viewport's
    /// own size in pixels (the Size picker's "Viewport Size").
    using CartoonSource = std::function<bool(int width, int height, bool transparent, CartoonPicture& out, QString* error)>;
    using ViewportSizeSource = std::function<QSize()>;

    /// WHAT RENDERS (the Engine picker): Cycles — the path tracer, a plugin a copy may be without
    /// — or Cartoon — the viewport's own cartoon renderer, always there.
    enum class Engine { Cycles = 0, Cartoon = 1 };

    /// The process's Render window, created on first call (owned by @p owner), shown and raised.
    static RenderWindow* open(QWidget* owner);

    /// Where a render's scene comes from. Set once, before the first render.
    void setSceneSource(SceneSource source) { m_source = std::move(source); }
    /// Where a Cartoon render comes from, and the viewport's size. Set once, with the scene's.
    void setCartoonSource(CartoonSource source, ViewportSizeSource viewportSize) {
        m_cartoonSource = std::move(source);
        m_viewportSize = std::move(viewportSize);
    }
    /// The engine the next render is made with (the picker follows; remembered).
    void   setEngine(Engine engine);
    Engine engine() const;

public slots:
    /// Captures the scene and starts a render with the window's settings (a running render is
    /// replaced). Tells the user why when it cannot.
    void startRender();
    void stopRender();
    void saveImage();

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    explicit RenderWindow(QWidget* owner);

    void buildDevices();
    void loadSettings();
    void storeSettings();
    void syncControls();
    void showStatus();
    /// The size a render is made at: the chosen preset, or the viewport's own (@p view).
    QSize renderSize(const RenderSceneHolder::View& view) const;

    /// A Cartoon render: made at once by the viewport's renderer and shown.
    void startCartoonRender();

    SceneSource        m_source;
    CartoonSource      m_cartoonSource;
    ViewportSizeSource m_viewportSize;
    RenderSession      m_session;

    QPushButton*      m_render = nullptr;
    QPushButton*      m_stop = nullptr;
    QPushButton*      m_save = nullptr;
    MenuPickerButton* m_engine = nullptr;
    MenuPickerButton* m_size = nullptr;
    MenuPickerButton* m_device = nullptr;
    DragNumberBox*    m_samples = nullptr;
    QCheckBox*        m_denoise = nullptr;
    QCheckBox*        m_transparent = nullptr;
    RenderImageView*  m_view = nullptr;
    QLabel*           m_statusText = nullptr;
    QLabel*           m_engineText = nullptr;
    QProgressBar*     m_progress = nullptr;

    QVector<RenderDevice> m_devices;
    int                   m_skippedSplats = 0;
};

} // namespace pose

#endif // RENDERWINDOW_H
