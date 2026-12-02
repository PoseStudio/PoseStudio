// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file renderwindow.cpp
 * @brief The Render window. See renderwindow.h.
 */

#include "renderwindow.h"

#include "constants.h"
#include "dragnumberbox.h"
#include "menupickerbutton.h"
#include "preferencesmanager.h"

#include <QCheckBox>
#include <QCloseEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QApplication>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>

#include <iterator>

namespace pose {

namespace {

/// The one Render window of the process (see RenderWindow::open).
QPointer<RenderWindow> g_window;

/// The size presets, in the picker's order; the first follows the viewport.
struct SizePreset {
    const char* label;
    int         width;
    int         height;
    bool        separatorAfter;
};
const SizePreset kSizes[] = {
    {QT_TRANSLATE_NOOP("pose::RenderWindow", "Viewport Size"), 0, 0, true},
    {QT_TRANSLATE_NOOP("pose::RenderWindow", "1280 × 720  (HD)"), 1280, 720, false},
    {QT_TRANSLATE_NOOP("pose::RenderWindow", "1920 × 1080  (Full HD)"), 1920, 1080, false},
    {QT_TRANSLATE_NOOP("pose::RenderWindow", "2560 × 1440  (QHD)"), 2560, 1440, false},
    {QT_TRANSLATE_NOOP("pose::RenderWindow", "3840 × 2160  (4K)"), 3840, 2160, true},
    {QT_TRANSLATE_NOOP("pose::RenderWindow", "1080 × 1080  (Square)"), 1080, 1080, false},
    {QT_TRANSLATE_NOOP("pose::RenderWindow", "2048 × 2048  (Square)"), 2048, 2048, true},
    {QT_TRANSLATE_NOOP("pose::RenderWindow", "1080 × 1350  (Portrait 4:5)"), 1080, 1350, false},
    {QT_TRANSLATE_NOOP("pose::RenderWindow", "1080 × 1920  (Portrait 9:16)"), 1080, 1920, false},
    {QT_TRANSLATE_NOOP("pose::RenderWindow", "2160 × 3840  (Portrait 4K)"), 2160, 3840, false},
};
constexpr int kSizeCount = static_cast<int>(sizeof(kSizes) / sizeof(kSizes[0]));

constexpr int kDefaultSamples = 256;

QString minutesSeconds(double seconds) {
    const int total = static_cast<int>(seconds + 0.5);
    return QStringLiteral("%1:%2").arg(total / 60).arg(total % 60, 2, 10, QLatin1Char('0'));
}

/// What the picture area says while there is nothing to show and nothing rendering.
QString idleHint() {
    return RenderWindow::tr("Press Render (F12) to render the scene as the viewport frames it.");
}

/// The busy pointer for as long as one of these lives: the window is at work on the GUI thread
/// (a capture, an engine being stopped, a large file being encoded) and takes no click meanwhile.
struct BusyPointer {
    BusyPointer() { QApplication::setOverrideCursor(Qt::BusyCursor); }
    ~BusyPointer() { QApplication::restoreOverrideCursor(); }
    BusyPointer(const BusyPointer&) = delete;
    BusyPointer& operator=(const BusyPointer&) = delete;
};

/// The engines' names in the preferences.
const char* const kEngineKeys[] = {"cycles", "cartoon"};

} // namespace

/// The picture, FITTED into the widget — reduced or enlarged to fill it with a margin, its
/// proportions kept (a small render reads better filling the view than at 1:1) — over the
/// window's dark field; a checkerboard shows through a transparent render.
class RenderImageView : public QWidget {
public:
    explicit RenderImageView(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("RenderImageView"));
        setMinimumSize(320, 200);
    }
    /// @p transparent: the picture has a transparent background (its alpha is coverage) — the
    /// checkerboard is drawn under it. (The picture's FORMAT cannot say: it always has an alpha
    /// channel, opaque for an ordinary render — and a checkerboard under an opaque picture is
    /// thousands of rectangles painted to be covered, at every repaint.)
    void setImage(const QImage& image, bool transparent = false) {
        m_image = image;
        m_transparent = transparent;
        update();
    }
    void setHint(const QString& hint) {
        m_hint = hint;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.fillRect(rect(), QColor(0x14, 0x15, 0x16));
        if (m_image.isNull()) {
            painter.setPen(QColor(0x8a, 0x8b, 0x8e));
            painter.drawText(rect().adjusted(24, 24, -24, -24), Qt::AlignCenter | Qt::TextWordWrap, m_hint);
            return;
        }
        const QSize  fitted = m_image.size().scaled(size() - QSize(16, 16), Qt::KeepAspectRatio);
        const QRect  target(QPoint((width() - fitted.width()) / 2, (height() - fitted.height()) / 2), fitted);
        if (m_transparent) {
            const int cell = 10;
            for (int y = target.top(); y <= target.bottom(); y += cell) {
                for (int x = target.left(); x <= target.right(); x += cell) {
                    const bool light = (((x - target.left()) / cell) + ((y - target.top()) / cell)) % 2 == 0;
                    painter.fillRect(QRect(x, y, cell, cell).intersected(target), light ? QColor(0x4a, 0x4b, 0x4d) : QColor(0x38, 0x39, 0x3b));
                }
            }
        }
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        painter.drawImage(target, m_image);
    }

private:
    QImage  m_image;
    bool    m_transparent = false;
    QString m_hint;
};

RenderWindow* RenderWindow::open(QWidget* owner) {
    if (g_window.isNull()) {
        g_window = new RenderWindow(owner);
    }
    g_window->show();
    g_window->raise();
    g_window->activateWindow();
    return g_window;
}

RenderWindow::RenderWindow(QWidget* owner)
    : QWidget(owner, Qt::Window) {
    setObjectName(QStringLiteral("RenderWindow"));
    setWindowTitle(tr("Render"));
    setAttribute(Qt::WA_DeleteOnClose, false); // (one window per app: hidden, not destroyed, on close)
    resize(1280, 820);
    m_engineInstalled = RenderSession::engineInstalled(); // (a folder listing: nothing is loaded)

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    outer->addWidget(buildToolbar());
    m_view = new RenderImageView(this); // the picture
    outer->addWidget(m_view, 1);
    outer->addWidget(buildStatusBar());

    m_device->setItems({{QStringLiteral("—"), false, QString()}}); // (until the engine has been asked: ensureDevices)
    loadSettings();
    connectControls();

    m_view->setHint(idleHint());
    showStatus();
    // The engine's devices, if this window is for a Cycles render — asked from the event loop, so
    // that whoever opened the window can first say which engine it is for (MenuManager::
    // renderImage: a window opened by the Cartoon tab's Render button never loads Cycles).
    QTimer::singleShot(0, this, [this] {
        if (engine() == Engine::Cycles) {
            ensureDevices();
            showStatus();
        }
    });
}

// The toolbar: Render / Stop, what the render is chosen by, Save.
QWidget* RenderWindow::buildToolbar() {
    auto* toolbar = new QWidget(this);
    toolbar->setObjectName(QStringLiteral("RenderToolbar"));
    auto* bar = new QHBoxLayout(toolbar);
    bar->setContentsMargins(10, 8, 10, 8);
    bar->setSpacing(8);

    m_render = new QPushButton(tr("Render"), toolbar);
    m_render->setObjectName(QStringLiteral("RenderStartButton"));
    m_render->setToolTip(tr("Render the scene as the viewport shows it now (F12)"));
    m_render->setProperty("testId", QStringLiteral("render.start"));
    m_stop = new QPushButton(tr("Stop"), toolbar);
    m_stop->setObjectName(QStringLiteral("RenderStopButton"));
    m_stop->setToolTip(tr("Stop the render and keep the image so far (Esc)"));
    m_stop->setProperty("testId", QStringLiteral("render.stop"));
    bar->addWidget(m_render);
    bar->addWidget(m_stop);
    bar->addSpacing(10);

    const auto caption = [&](const QString& text) {
        auto* label = new QLabel(text, toolbar);
        label->setObjectName(QStringLiteral("RenderCaption"));
        bar->addWidget(label);
    };

    caption(tr("Engine"));
    m_engine = new MenuPickerButton(toolbar);
    m_engine->setObjectName(QStringLiteral("RenderEngineButton"));
    m_engine->setStyleSheet(MenuPickerButton::fieldStyle(QStringLiteral("RenderEngineButton"), 96)); // (the viewport strip's field)
    m_engine->setToolTip(tr("What renders the picture. Cycles traces light as it travels: a photograph of the scene. "
                            "Cartoon draws it as the viewport's Cartoon Shaded mode does — flat colors, stepped light "
                            "and ink lines, set on the Cartoon tab — at any size, in a moment."));
    m_engine->setProperty("testId", QStringLiteral("render.engine"));
    m_engine->setItems({
        {m_engineInstalled ? tr("Cycles") : tr("Cycles (not installed)"), false,
         tr("Path traced: photoreal light, shadows and materials")},
        {tr("Cartoon"), false, tr("Cartoon and line-drawing styles: the Cartoon tab's settings")},
    });
    m_engine->setCaptionPrefix(QStringLiteral("  "));
    bar->addWidget(m_engine);

    caption(tr("Size"));
    m_size = new MenuPickerButton(toolbar);
    m_size->setObjectName(QStringLiteral("RenderSizeButton"));
    m_size->setStyleSheet(MenuPickerButton::fieldStyle(QStringLiteral("RenderSizeButton"), 168));
    m_size->setToolTip(tr("The image's size in pixels. Viewport Size renders exactly what the viewport frames."));
    m_size->setProperty("testId", QStringLiteral("render.size"));
    QList<MenuPickerButton::Item> sizes;
    for (const SizePreset& preset : kSizes) {
        sizes.append({tr(preset.label), preset.separatorAfter, QString()});
    }
    m_size->setItems(sizes);
    m_size->setCaptionPrefix(QStringLiteral("  "));
    bar->addWidget(m_size);

    caption(tr("Samples"));
    m_samples = new DragNumberBox(toolbar);
    m_samples->setRange(1, 4096);
    m_samples->setDecimals(0);
    m_samples->setSingleStep(8);
    m_samples->setFineStep(1);
    m_samples->setScrubSpan(1024);
    m_samples->setFixedWidth(84);
    m_samples->setToolTip(tr("How many light paths are traced per pixel: more is cleaner and takes longer. "
                             "With denoising on, 64 to 256 is usually enough."));
    m_samples->setProperty("testId", QStringLiteral("render.samples"));
    bar->addWidget(m_samples);

    caption(tr("Device"));
    m_device = new MenuPickerButton(toolbar);
    m_device->setObjectName(QStringLiteral("RenderDeviceButton"));
    m_device->setStyleSheet(MenuPickerButton::fieldStyle(QStringLiteral("RenderDeviceButton"), 220));
    m_device->setToolTip(tr("What renders: a graphics card is many times faster than the processor."));
    m_device->setProperty("testId", QStringLiteral("render.device"));
    m_device->setCaptionPrefix(QStringLiteral("  "));
    bar->addWidget(m_device);

    m_denoise = new QCheckBox(tr("Denoise"), toolbar);
    m_denoise->setToolTip(tr("Clean the finished image of the grain that is left at this many samples"));
    m_denoise->setProperty("testId", QStringLiteral("render.denoise"));
    bar->addWidget(m_denoise);
    m_transparent = new QCheckBox(tr("Transparent"), toolbar);
    m_transparent->setToolTip(tr("Leave the background out: the saved image is transparent where the scene is not "
                                 "(PNG and EXR keep it)"));
    m_transparent->setProperty("testId", QStringLiteral("render.transparent"));
    bar->addWidget(m_transparent);

    bar->addStretch(1);
    m_save = new QPushButton(tr("Save Image…"), toolbar);
    m_save->setObjectName(QStringLiteral("RenderSaveButton"));
    m_save->setToolTip(tr("Save the image: PNG or JPEG as shown, or EXR with the renderer's full linear range (Ctrl+S)"));
    m_save->setProperty("testId", QStringLiteral("render.save"));
    bar->addWidget(m_save);
    return toolbar;
}

// The status line: what the render is doing, the engine's name, the progress bar.
QWidget* RenderWindow::buildStatusBar() {
    auto* statusBar = new QWidget(this);
    statusBar->setObjectName(QStringLiteral("RenderStatusBar"));
    auto* statusLayout = new QHBoxLayout(statusBar);
    statusLayout->setContentsMargins(12, 6, 12, 6);
    statusLayout->setSpacing(12);
    m_statusText = new QLabel(statusBar);
    m_statusText->setObjectName(QStringLiteral("RenderStatusText"));
    m_engineText = new QLabel(statusBar);
    m_engineText->setObjectName(QStringLiteral("RenderEngineText"));
    m_progress = new QProgressBar(statusBar);
    m_progress->setObjectName(QStringLiteral("RenderProgress"));
    m_progress->setRange(0, 1000);
    m_progress->setTextVisible(false);
    m_progress->setFixedWidth(220);
    m_progress->setFixedHeight(8);
    statusLayout->addWidget(m_statusText, 1);
    statusLayout->addWidget(m_engineText);
    statusLayout->addWidget(m_progress);
    return statusBar;
}

// The controls' and the session's signals. (After loadSettings: putting the stored settings into
// the controls must not store them again.)
void RenderWindow::connectControls() {
    connect(m_render, &QPushButton::clicked, this, &RenderWindow::startRender);
    connect(m_stop, &QPushButton::clicked, this, &RenderWindow::stopRender);
    connect(m_save, &QPushButton::clicked, this, &RenderWindow::saveImage);
    connect(m_engine, &MenuPickerButton::currentChanged, this, [this](int) {
        if (engine() == Engine::Cycles) {
            ensureDevices();
        }
        storeSettings();
        showStatus(); // (what the engine does not use greys; the status line names the engine)
    });
    connect(m_size, &MenuPickerButton::currentChanged, this, [this](int) { storeSettings(); });
    connect(m_device, &MenuPickerButton::currentChanged, this, [this](int) { storeSettings(); });
    connect(m_samples, &DragNumberBox::editingFinished, this, [this] { storeSettings(); });
    connect(m_denoise, &QCheckBox::toggled, this, [this](bool) { storeSettings(); });
    connect(m_transparent, &QCheckBox::toggled, this, [this](bool) { storeSettings(); });

    connect(&m_session, &RenderSession::imageChanged, this, &RenderWindow::refreshPicture);
    connect(&m_session, &RenderSession::statusChanged, this, &RenderWindow::showStatus);
    connect(&m_session, &RenderSession::ended, this, [this] {
        // A render that ended before its first pixels — it failed while loading, or was stopped
        // there — leaves the picture area showing its hint, which said "Rendering…": it says what
        // happened instead (the status line has the reason).
        if (!m_session.hasImage()) {
            m_view->setHint(m_session.status().state == renderapi::State::Failed ? tr("The render failed.") : idleHint());
        }
        showStatus();
    });
}

void RenderWindow::refreshPicture() {
    m_view->setImage(m_session.image(), m_session.options().transparent);
}

void RenderWindow::ensureDevices() {
    if (m_devicesBuilt) {
        return;
    }
    m_devicesBuilt = true;
    // (A moment to a few seconds, once: the busy pointer says the window is at work.)
    QApplication::setOverrideCursor(Qt::BusyCursor);
    buildDevices();
    QApplication::restoreOverrideCursor();
}

void RenderWindow::buildDevices() {
    m_engineError.clear();
    RenderSession::engine(&m_engineError); // (kept: why an INSTALLED engine has no device to offer)
    m_devices = RenderSession::devices();
    QList<MenuPickerButton::Item> items;
    for (const RenderDevice& device : m_devices) {
        items.append({device.label(), device.type == renderapi::DeviceType::Cpu && m_devices.size() > 1, QString()});
    }
    if (items.isEmpty()) {
        items.append({tr("No render engine"), false, QString()});
    }
    m_device->setItems(items);

    // The device chosen last, if it is still there; else the best one there is.
    QString wanted = PreferencesManager::instance().getValue(Constants::PREF_RENDER_DEVICE).toString();
    int     index = -1;
    for (int pass = 0; pass < 2 && index < 0; ++pass) {
        for (int i = 0; i < m_devices.size(); ++i) {
            if (m_devices[i].id == wanted) {
                index = i;
                break;
            }
        }
        wanted = RenderSession::defaultDeviceId();
    }
    m_device->setCurrentIndex(qMax(index, 0));
}

void RenderWindow::setEngine(Engine engine) {
    if (m_engine->currentIndex() != static_cast<int>(engine)) {
        m_engine->setCurrentIndex(static_cast<int>(engine)); // (silent: no currentChanged)
        if (engine == Engine::Cycles) {
            ensureDevices();
        }
        storeSettings();
        showStatus();
    }
}

RenderWindow::Engine RenderWindow::engine() const {
    return m_engine->currentIndex() == static_cast<int>(Engine::Cartoon) ? Engine::Cartoon : Engine::Cycles;
}

void RenderWindow::loadSettings() {
    const PreferencesManager& prefs = PreferencesManager::instance();
    bool                      ok = false;
    const int size = prefs.getValue(Constants::PREF_RENDER_SIZE).toString().toInt(&ok);
    m_size->setCurrentIndex(ok ? qBound(0, size, kSizeCount - 1) : 0);
    const int samples = prefs.getValue(Constants::PREF_RENDER_SAMPLES).toString().toInt(&ok);
    m_samples->setValue(ok ? qBound(1, samples, 4096) : kDefaultSamples);
    m_denoise->setChecked(prefs.getValue(Constants::PREF_RENDER_DENOISE, QStringLiteral("1")).toString() != QStringLiteral("0"));
    m_transparent->setChecked(prefs.getValue(Constants::PREF_RENDER_TRANSPARENT).toString() == QStringLiteral("1"));
    // The engine chosen last; a copy without Cycles starts on the engine it has.
    const QString engineKey = prefs.getValue(Constants::PREF_RENDER_ENGINE).toString();
    const bool    cartoon = engineKey == QLatin1String(kEngineKeys[1]) || (engineKey.isEmpty() && !m_engineInstalled);
    m_engine->setCurrentIndex(cartoon ? 1 : 0);
    // (The device chosen last is put into its picker when the engine's list is: buildDevices.)
}

void RenderWindow::storeSettings() {
    PreferencesManager& prefs = PreferencesManager::instance();
    prefs.setValue(Constants::PREF_RENDER_SIZE, QString::number(qMax(m_size->currentIndex(), 0)));
    prefs.setValue(Constants::PREF_RENDER_SAMPLES, QString::number(static_cast<int>(m_samples->value())));
    prefs.setValue(Constants::PREF_RENDER_DENOISE, m_denoise->isChecked() ? QStringLiteral("1") : QStringLiteral("0"));
    prefs.setValue(Constants::PREF_RENDER_TRANSPARENT, m_transparent->isChecked() ? QStringLiteral("1") : QStringLiteral("0"));
    prefs.setValue(Constants::PREF_RENDER_ENGINE, QString::fromLatin1(kEngineKeys[engine() == Engine::Cartoon ? 1 : 0]));
    const int device = m_device->currentIndex();
    if (device >= 0 && device < m_devices.size()) {
        prefs.setValue(Constants::PREF_RENDER_DEVICE, m_devices[device].id);
    }
}

QSize RenderWindow::renderSize(const RenderSceneHolder::View& view) const {
    const SizePreset& preset = kSizes[qBound(0, m_size->currentIndex(), kSizeCount - 1)];
    if (preset.width > 0) {
        return QSize(preset.width, preset.height);
    }
    // The viewport's own pixels (even numbers: every image format and encoder is happy with them).
    return QSize(qMax(16, view.width & ~1), qMax(16, view.height & ~1));
}

void RenderWindow::startCartoonRender() {
    if (!m_cartoonSource) {
        QMessageBox::information(this, tr("Render"), tr("The viewport is not ready to be rendered yet."));
        return;
    }
    RenderSceneHolder::View view;
    const QSize             viewport = m_viewportSize ? m_viewportSize() : QSize();
    view.width = viewport.width();
    view.height = viewport.height();
    const QSize size = renderSize(view);
    storeSettings();
    m_skippedSplats = 0;

    // A render still running is the one being replaced: it ends FIRST (as a Cycles render ends
    // the one before it), so that it does not hold the graphics card through the drawing below.
    m_session.stop();

    // The picture is made in one go by the viewport's renderer (a moment, a few seconds at the
    // largest sizes): the busy pointer says so, and the window's own controls take no click
    // meanwhile.
    m_view->setImage(QImage());
    m_view->setHint(tr("Rendering…"));
    m_view->repaint();
    QApplication::setOverrideCursor(Qt::BusyCursor);
    CartoonPicture picture;
    QString        error;
    bool           made = m_cartoonSource(size.width(), size.height(), m_transparent->isChecked(), picture, &error);
    QApplication::restoreOverrideCursor();
    if (made && !m_session.showPicture(std::move(picture))) {
        made = false;
        error = tr("The renderer returned no picture.");
    }
    if (!made) {
        // The session holds what it held — an earlier render's picture, or none — and that is
        // what Save Image saves: the view shows it again, under its own status line.
        refreshPicture();
        m_view->setHint(tr("The render could not be made."));
        QMessageBox::warning(this, tr("Render"), tr("The Cartoon render could not be made.\n\n%1").arg(error));
    }
    showStatus();
}

void RenderWindow::startRender() {
    if (engine() == Engine::Cartoon) {
        startCartoonRender();
        return;
    }
    ensureDevices(); // (the engine loaded, its devices listed, the stored one chosen: at the latest here)
    QString error;
    if (RenderSession::engine(&error) == nullptr) {
        showStatus();
        QMessageBox::information(this, tr("Render"),
                                 (m_engineInstalled ? tr("The Cycles render engine is installed but could not be used.\n\n%1\n\n"
                                                         "The Cartoon engine needs none: choose it in the Engine picker.")
                                                    : tr("This copy of PoseStudio has no Cycles render engine.\n\n%1\n\n"
                                                         "The Cartoon engine needs none: choose it in the Engine picker."))
                                     .arg(error));
        return;
    }
    // THE CAPTURE poses every mesh on the processor, paints the overlays into their maps and
    // displaces the zones that ask for it — a moment for a prop, seconds for a heavy scene — on
    // this thread: the status line says so first (repainted now: nothing else is until it is
    // done), under the busy pointer.
    std::shared_ptr<RenderSceneHolder> scene;
    {
        m_statusText->setText(tr("Capturing the scene…"));
        m_statusText->repaint();
        const BusyPointer busy;
        scene = m_source ? m_source() : nullptr;
    }
    if (!scene) {
        showStatus(); // (the status line back to what the session says)
        QMessageBox::information(this, tr("Render"), tr("The viewport is not ready to be rendered yet."));
        return;
    }
    if (scene->scene().meshCount == 0 && scene->skippedSplatScenes() == 0) {
        showStatus();
        QMessageBox::information(this, tr("Render"), tr("The scene is empty. Import a figure or a model to render it."));
        return;
    }
    m_skippedSplats = scene->skippedSplatScenes();

    RenderOptions     options;
    const QSize       size = renderSize(scene->view());
    const int         device = m_device->currentIndex();
    options.width = size.width();
    options.height = size.height();
    options.samples = static_cast<int>(m_samples->value());
    options.deviceId = (device >= 0 && device < m_devices.size() && m_devices[device].type != renderapi::DeviceType::Cpu)
                           ? m_devices[device].id
                           : QString();
    options.denoise = m_denoise->isChecked();
    options.transparent = m_transparent->isChecked();
    storeSettings();

    const QString rendering = tr("Rendering…");
    m_view->setImage(QImage());
    m_view->setHint(rendering);
    m_view->repaint();
    bool started = false;
    {
        // (Starting ends a render this one replaces — which waits for the engine's thread — and
        // draws a splat scene's layers at the render's size: still this thread's work.)
        const BusyPointer busy;
        started = m_session.start(scene, options, &error);
    }
    if (started) {
        // (Said again: a running render this one replaces ends on the way, and one that had no
        // picture yet puts its own word in the picture area as it does.)
        m_view->setHint(rendering);
    } else {
        // (What the session still holds — an earlier render's picture, if the engine was never
        // reached — is what Save Image would save: the view shows it again.)
        refreshPicture();
        m_view->setHint(tr("The render could not start."));
        QMessageBox::warning(this, tr("Render"), tr("The render could not start.\n\n%1").arg(error));
    }
    showStatus();
}

void RenderWindow::stopRender() {
    if (!m_session.running()) {
        return;
    }
    // Stopping waits until the engine's thread has ended (Engine::cancel returns only then, so
    // that nothing of the engine still reads the scene): at once while it renders, seconds while
    // it is still creating its device or loading the scene. The status line says what the wait is.
    m_statusText->setText(tr("Stopping…"));
    m_statusText->repaint();
    const BusyPointer busy;
    m_session.stop(); // (statusChanged then puts the outcome in the status line)
}

void RenderWindow::saveImage() {
    if (!m_session.hasImage()) {
        return;
    }
    PreferencesManager& prefs = PreferencesManager::instance();
    const QString start = prefs.rememberedDirectory(Constants::PREF_LAST_RENDER_DIR,
                                                    QStandardPaths::writableLocation(QStandardPaths::PicturesLocation));
    // The kinds of file, in the dialog's order: the filter's text and the extension a name
    // typed WITHOUT one is given when that filter is the one chosen.
    const QString     filters[] = {tr("PNG image (*.png)"), tr("JPEG image (*.jpg *.jpeg)"), tr("OpenEXR image, linear (*.exr)")};
    const char* const suffixes[] = {".png", ".jpg", ".exr"};
    QString           filter;
    QString           path = QFileDialog::getSaveFileName(this, tr("Save Image"), QDir(start).filePath(tr("render.png")),
                                                          QStringList(std::begin(filters), std::end(filters)).join(QStringLiteral(";;")),
                                                          &filter);
    if (path.isEmpty()) {
        return;
    }
    // The file's kind is read off its extension (RenderSession::save). Windows' own dialog adds
    // the chosen filter's to a name typed without one; Qt's dialog and some desktops' do not —
    // there the name arrives bare, and is completed here (never doubled: only a name with NO
    // extension is touched).
    if (QFileInfo(path).suffix().isEmpty()) {
        int kind = 0;
        for (int i = 0; i < 3; ++i) {
            if (filter == filters[i]) {
                kind = i;
            }
        }
        path += QLatin1String(suffixes[kind]);
    }
    prefs.setValue(Constants::PREF_LAST_RENDER_DIR, QFileInfo(path).absolutePath());
    QString error;
    bool    saved = false;
    {
        const BusyPointer busy; // (a large OpenEXR file is over a hundred megabytes to encode)
        saved = m_session.save(path, &error);
    }
    if (!saved) {
        QMessageBox::warning(this, tr("Save Image"), tr("The image could not be saved.\n\n%1").arg(error));
    }
}

void RenderWindow::syncControls() {
    const bool running = m_session.running();
    const bool cartoon = engine() == Engine::Cartoon;
    const bool cycles = !m_devices.isEmpty();
    // Render is live for Cartoon always, and for Cycles while an engine is INSTALLED — also one
    // that would not load, or has not been asked yet: pressing Render says why it cannot.
    m_render->setEnabled(cartoon || m_engineInstalled);
    m_render->setText(running ? tr("Render Again") : tr("Render"));
    m_stop->setEnabled(running);
    m_save->setEnabled(m_session.hasImage());
    // What the path tracer is chosen by means nothing to the cartoon renderer: greyed, kept.
    m_device->setEnabled(cycles && !cartoon);
    m_samples->setEnabled(!cartoon);
    m_denoise->setEnabled(!cartoon);
    // The engine named at the right of the status line is the engine of WHAT IS SHOWN — the render
    // running, else the picture in the window — and the picker's only while there is neither (a
    // picker flipped to Cartoon over a Cycles picture must not relabel that picture).
    const bool showsCycles = running || (m_session.hasImage() && !m_session.cartoon());
    const bool showsCartoon = !running && m_session.hasImage() && m_session.cartoon();
    // (engineName() ASKS the engine, which loads it: not before the list has been built.)
    m_engineText->setText((showsCartoon || (!showsCycles && cartoon)) ? tr("PoseStudio Cartoon")
                          : (m_devicesBuilt || showsCycles)           ? RenderSession::engineName()
                                                                      : tr("Cycles"));
}

void RenderWindow::showStatus() {
    const renderapi::Status& status = m_session.status();
    QString                  text;
    switch (status.state) {
    case renderapi::State::Idle:
        if (engine() != Engine::Cycles || !m_devices.isEmpty() || (m_engineInstalled && !m_devicesBuilt)) {
            text = tr("Ready");
        } else if (m_engineInstalled) {
            // (Installed, asked, and no device: the library would not load — a file missing beside
            // it, an engine built for another version of the application. The loader's own words.)
            text = tr("The Cycles render engine could not be loaded: %1").arg(m_engineError);
        } else {
            text = tr("The Cycles render engine is not installed.");
        }
        break;
    case renderapi::State::Starting:
    case renderapi::State::Rendering: {
        text = QString::fromUtf8(status.text);
        if (status.seconds > 0.5) {
            text += QStringLiteral("   ·   %1").arg(minutesSeconds(status.seconds));
        }
        break;
    }
    case renderapi::State::Finished:
        if (m_session.cartoon()) {
            text = tr("Cartoon render   ·   %1 × %2   ·   %3 s")
                       .arg(m_session.options().width)
                       .arg(m_session.options().height)
                       .arg(status.seconds, 0, 'f', 1);
            break;
        }
        text = tr("Finished in %1   ·   %2 × %3   ·   %4 samples")
                   .arg(minutesSeconds(status.seconds))
                   .arg(m_session.options().width)
                   .arg(m_session.options().height)
                   .arg(m_session.options().samples);
        break;
    case renderapi::State::Cancelled:
        text = tr("Stopped at sample %1 of %2").arg(status.sample).arg(status.samples);
        break;
    case renderapi::State::Failed:
        text = tr("The render failed: %1").arg(QString::fromUtf8(status.error));
        break;
    }
    if (m_skippedSplats > 0 && status.state != renderapi::State::Idle && !m_session.compositesSplats()) {
        // (The capture's layers could not be drawn at this size — the graphics card ran out of
        // room, most likely: the render went without it.)
        text += QStringLiteral("   ·   ") + tr("The Gaussian splat scene could not be drawn at this size and was left out");
    }
    m_statusText->setText(text);
    m_progress->setValue(static_cast<int>(status.progress * 1000.0f + 0.5f));
    m_progress->setVisible(status.state == renderapi::State::Starting || status.state == renderapi::State::Rendering);
    syncControls(); // (Save, Stop and the Render button's caption follow the session too)
}

void RenderWindow::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        if (m_session.running()) {
            stopRender();
        } else {
            close();
        }
        return;
    }
    if (event->matches(QKeySequence::Save)) {
        saveImage();
        return;
    }
    if (event->key() == Qt::Key_F12 && event->modifiers() == Qt::NoModifier) {
        // The key the window's own button and idle hint name. Render → Render Image's shortcut is
        // the MAIN window's (a window shortcut is matched only while its own window is active),
        // so with this window in front the key arrives here and nowhere else.
        startRender();
        return;
    }
    QWidget::keyPressEvent(event);
}

void RenderWindow::closeEvent(QCloseEvent* event) {
    // Closing the window is not stopping the render: it goes on, and the window shows it again
    // when it is reopened. (Quitting the application ends it — the session is this window's.)
    event->accept();
}

} // namespace pose
