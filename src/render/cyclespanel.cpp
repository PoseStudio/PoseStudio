// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file cyclespanel.cpp
 * @brief The Render window's Cycles tab. See cyclespanel.h.
 */

#include "cyclespanel.h"

#include "constants.h"
#include "dragnumberbox.h"
#include "menupickerbutton.h"
#include "renderprefs.h"

#include <QApplication>
#include <QCheckBox>
#include <QFormLayout>
#include <QLabel>
#include <QSignalBlocker>
#include <QStringList>
#include <QToolButton>

#include <algorithm>

namespace pose {

namespace {

/// The Size picker's entries, in its order. A stored choice is an INDEX of this table
/// (PREF_RENDER_SIZE), so entries are only ever appended.
struct SizePreset {
    const char* label;
    int         width;  ///< 0: the viewport's own size; -1: the custom size's rows
    int         height;
    bool        separatorAfter;
};
const SizePreset kSizes[] = {
    {QT_TRANSLATE_NOOP("pose::CyclesPanel", "Viewport Size"), 0, 0, true},
    {QT_TRANSLATE_NOOP("pose::CyclesPanel", "1280 × 720  (HD)"), 1280, 720, false},
    {QT_TRANSLATE_NOOP("pose::CyclesPanel", "1920 × 1080  (Full HD)"), 1920, 1080, false},
    {QT_TRANSLATE_NOOP("pose::CyclesPanel", "2560 × 1440  (QHD)"), 2560, 1440, false},
    {QT_TRANSLATE_NOOP("pose::CyclesPanel", "3840 × 2160  (4K)"), 3840, 2160, true},
    {QT_TRANSLATE_NOOP("pose::CyclesPanel", "1080 × 1080  (Square)"), 1080, 1080, false},
    {QT_TRANSLATE_NOOP("pose::CyclesPanel", "2048 × 2048  (Square)"), 2048, 2048, true},
    {QT_TRANSLATE_NOOP("pose::CyclesPanel", "1080 × 1350  (Portrait 4:5)"), 1080, 1350, false},
    {QT_TRANSLATE_NOOP("pose::CyclesPanel", "1080 × 1920  (Portrait 9:16)"), 1080, 1920, false},
    {QT_TRANSLATE_NOOP("pose::CyclesPanel", "2160 × 3840  (Portrait 4K)"), 2160, 3840, true},
    {QT_TRANSLATE_NOOP("pose::CyclesPanel", "Custom…"), -1, -1, false},
};
constexpr int kSizeCount = static_cast<int>(sizeof(kSizes) / sizeof(kSizes[0]));

/// What the custom size's rows hold until the user sets them, and go back to.
constexpr int kDefaultCustomWidth = 1920;
constexpr int kDefaultCustomHeight = 1080;
constexpr int kMostSamples = 4096;

/// A side brought to what a render is made at: within the range, an even number.
int evenSide(int side) {
    return std::clamp(side, CyclesPanel::kLeastSide, CyclesPanel::kMostSide) & ~1;
}

} // namespace

CyclesPanel::CyclesPanel(QWidget* parent) : RenderTabPage(QStringLiteral("RenderSettingsPanel"), parent) {
    buildOptions(group(tr("Options")));
    buildImage(group(tr("Image")));
    finish();
    load();
    syncCustomRows();
}

// OPTIONS: the path tracer's own settings.
void CyclesPanel::buildOptions(QFormLayout* form) {
    propertyrows::ScrubRow samples =
        propertyrows::makeScrubRow(tr("Samples"),
                                   tr("How many light paths are traced per pixel: more is cleaner and takes longer. "
                                      "With denoising on, 64 to 256 is usually enough."),
                                   1, kMostSamples, 8, 0);
    m_samples = samples.box;
    m_samples->setFineStep(1);
    m_samples->setScrubSpan(1024);
    m_samples->setProperty("testId", QStringLiteral("render.samples"));
    samples.restore->setToolTip(tr("Back to %1").arg(kDefaultSamples));
    connect(samples.restore, &QToolButton::clicked, this, [this] {
        m_samples->setValue(kDefaultSamples);
        store();
    });
    // (Stored when the gesture ends: a scrub is a value a pixel.)
    connect(m_samples, &DragNumberBox::valueChanged, this, [this](double) { emit settingsChanged(); });
    connect(m_samples, &DragNumberBox::editingFinished, this, &CyclesPanel::store);
    scrubRow(form, samples);

    m_device = new MenuPickerButton(this);
    m_device->setToolTip(tr("What renders: a graphics card is many times faster than the processor."));
    m_device->setProperty("testId", QStringLiteral("render.device"));
    m_device->setItems({{QStringLiteral("—"), false, QString()}}); // (until the engine has been asked: ensureDevices)
    m_device->setEnabled(false);
    m_deviceLabel = pickerRow(form, tr("Device"), m_device);
    m_deviceLabel->setEnabled(false);
    connect(m_device, &MenuPickerButton::currentChanged, this, [this](int) {
        store();
        emit settingsChanged();
    });

    m_denoise = new QCheckBox(tr("Denoise"), this);
    m_denoise->setToolTip(tr("Clean the finished image of the grain that is left at this many samples"));
    m_denoise->setProperty("testId", QStringLiteral("render.denoise"));
    form->addRow(m_denoise);
    connect(m_denoise, &QCheckBox::toggled, this, [this](bool) {
        store();
        emit settingsChanged();
    });
}

// IMAGE: what the picture is — a Cycles render's and a Cartoon render's alike.
void CyclesPanel::buildImage(QFormLayout* form) {
    m_imageForm = form;
    m_size = new MenuPickerButton(this);
    m_size->setToolTip(tr("The image's size in pixels — a Cycles render's and a Cartoon render's. Viewport Size renders "
                          "exactly what the viewport frames; Custom… lets you type a width and a height."));
    m_size->setProperty("testId", QStringLiteral("render.size"));
    QList<MenuPickerButton::Item> sizes;
    for (const SizePreset& preset : kSizes) {
        sizes.append({tr(preset.label), preset.separatorAfter, QString()});
    }
    m_size->setItems(sizes);
    pickerRow(form, tr("Size"), m_size);
    connect(m_size, &MenuPickerButton::currentChanged, this, [this](int) {
        syncCustomRows();
        store();
        emit settingsChanged();
    });

    // THE CUSTOM SIZE's rows, shown while the picker stands on "Custom…".
    const auto sideRow = [this, form](const QString& label, const QString& tip, int fallback, const char* testId) {
        propertyrows::ScrubRow side = propertyrows::makeScrubRow(label, tip, kLeastSide, kMostSide, 8, 0);
        side.box->setFineStep(1);
        side.box->setScrubSpan(2048);
        side.box->setProperty("testId", QLatin1String(testId));
        side.restore->setToolTip(tr("Back to %1").arg(fallback));
        side.form = form;
        DragNumberBox* box = side.box;
        connect(side.restore, &QToolButton::clicked, this, [this, box, fallback] {
            box->setValue(fallback);
            store();
        });
        connect(box, &DragNumberBox::valueChanged, this, [this](double) { emit settingsChanged(); });
        connect(box, &DragNumberBox::editingFinished, this, &CyclesPanel::store);
        scrubRow(form, side);
        return side;
    };
    m_width = sideRow(tr("Width"), tr("The image's width in pixels (an odd number is rendered one pixel narrower)."),
                      kDefaultCustomWidth, "render.width");
    m_height = sideRow(tr("Height"), tr("The image's height in pixels (an odd number is rendered one pixel lower)."),
                       kDefaultCustomHeight, "render.height");

    m_transparent = new QCheckBox(tr("Transparent background"), this);
    m_transparent->setToolTip(tr("Leave the background out: the saved image is transparent where the scene is not "
                                 "(PNG and EXR keep it). For a Cartoon render too."));
    m_transparent->setProperty("testId", QStringLiteral("render.transparent"));
    form->addRow(m_transparent);
    connect(m_transparent, &QCheckBox::toggled, this, [this](bool) {
        store();
        emit settingsChanged();
    });
}

// The stored settings into the controls — silently: nothing here is a change the user made.
// (The device chosen last is put into its picker when the engine's list is: fillDevices.)
void CyclesPanel::load() {
    const QSignalBlocker quietSize(m_size), quietSamples(m_samples), quietDenoise(m_denoise), quietTransparent(m_transparent),
        quietWidth(m_width.box), quietHeight(m_height.box);
    m_size->setCurrentIndex(renderprefs::number(Constants::PREF_RENDER_SIZE, 0, 0, kSizeCount - 1));
    m_samples->setValue(renderprefs::number(Constants::PREF_RENDER_SAMPLES, kDefaultSamples, 1, kMostSamples));
    m_denoise->setChecked(renderprefs::flag(Constants::PREF_RENDER_DENOISE, true));
    m_transparent->setChecked(renderprefs::flag(Constants::PREF_RENDER_TRANSPARENT, false));
    m_width.box->setValue(renderprefs::number(Constants::PREF_RENDER_CUSTOM_WIDTH, kDefaultCustomWidth, kLeastSide, kMostSide));
    m_height.box->setValue(renderprefs::number(Constants::PREF_RENDER_CUSTOM_HEIGHT, kDefaultCustomHeight, kLeastSide, kMostSide));
}

void CyclesPanel::store() {
    renderprefs::put(Constants::PREF_RENDER_SIZE, qMax(m_size->currentIndex(), 0));
    renderprefs::put(Constants::PREF_RENDER_SAMPLES, static_cast<int>(m_samples->value()));
    renderprefs::put(Constants::PREF_RENDER_DENOISE, m_denoise->isChecked());
    renderprefs::put(Constants::PREF_RENDER_TRANSPARENT, m_transparent->isChecked());
    renderprefs::put(Constants::PREF_RENDER_CUSTOM_WIDTH, static_cast<int>(m_width.box->value()));
    renderprefs::put(Constants::PREF_RENDER_CUSTOM_HEIGHT, static_cast<int>(m_height.box->value()));
    const int device = m_device->currentIndex();
    if (device >= 0 && device < m_devices.size()) {
        renderprefs::put(Constants::PREF_RENDER_DEVICE, m_devices[device].id);
    }
}

bool CyclesPanel::customSize() const {
    return kSizes[qBound(0, m_size->currentIndex(), kSizeCount - 1)].width < 0;
}

void CyclesPanel::syncCustomRows() {
    const bool custom = customSize();
    m_imageForm->setRowVisible(m_width.field, custom);
    m_imageForm->setRowVisible(m_height.field, custom);
}

void CyclesPanel::ensureDevices() {
    if (m_devicesAsked) {
        return;
    }
    m_devicesAsked = true;
    // (A moment to a few seconds, once: the busy pointer says the window is at work.)
    QApplication::setOverrideCursor(Qt::BusyCursor);
    fillDevices();
    QApplication::restoreOverrideCursor();
    emit settingsChanged(); // (the device is part of what a render is made with)
}

void CyclesPanel::fillDevices() {
    m_engineError.clear();
    RenderSession::engine(&m_engineError); // (kept: why an INSTALLED engine has no device to offer)
    m_devices = RenderSession::devices();
    QList<MenuPickerButton::Item> items;
    for (const RenderDevice& device : std::as_const(m_devices)) {
        // (A line under the processor, which is listed first, when there is a card after it.)
        items.append({device.label(), device.type == renderapi::DeviceType::Cpu && m_devices.size() > 1, QString()});
    }
    if (items.isEmpty()) {
        items.append({tr("No render engine"), false, QString()});
    }
    m_device->setItems(items);

    // The device chosen last, if it is still there; else the best one there is.
    const auto indexOf = [this](const QString& id) {
        for (int i = 0; i < m_devices.size(); ++i) {
            if (m_devices[i].id == id) {
                return i;
            }
        }
        return -1;
    };
    int index = indexOf(renderprefs::text(Constants::PREF_RENDER_DEVICE));
    if (index < 0) {
        index = indexOf(RenderSession::defaultDeviceId());
    }
    m_device->setCurrentIndex(qMax(index, 0));
    // The list is the engine's: greyed while the engine offers none.
    m_device->setEnabled(hasDevices());
    m_deviceLabel->setEnabled(hasDevices());
}

QSize CyclesPanel::renderSize(const QSize& viewport) const {
    const SizePreset& preset = kSizes[qBound(0, m_size->currentIndex(), kSizeCount - 1)];
    if (preset.width > 0) {
        return QSize(preset.width, preset.height);
    }
    if (preset.width < 0) {
        return QSize(evenSide(static_cast<int>(m_width.box->value())), evenSide(static_cast<int>(m_height.box->value())));
    }
    return QSize(evenSide(viewport.width()), evenSide(viewport.height()));
}

RenderOptions CyclesPanel::options(const QSize& viewport) const {
    RenderOptions options;
    const QSize   size = renderSize(viewport);
    const int     device = m_device->currentIndex();
    options.width = size.width();
    options.height = size.height();
    options.samples = static_cast<int>(m_samples->value());
    // (The processor is the engine's device when none is named.)
    options.deviceId = (device >= 0 && device < m_devices.size() && m_devices[device].type != renderapi::DeviceType::Cpu)
                           ? m_devices[device].id
                           : QString();
    options.denoise = m_denoise->isChecked();
    options.transparent = m_transparent->isChecked();
    return options;
}

bool CyclesPanel::transparent() const {
    return m_transparent->isChecked();
}

QString CyclesPanel::imageKey() const {
    QStringList parts{QString::number(m_size->currentIndex()), QString::number(m_transparent->isChecked() ? 1 : 0)};
    if (customSize()) {
        parts << QString::number(static_cast<int>(m_width.box->value())) << QString::number(static_cast<int>(m_height.box->value()));
    }
    return parts.join(QLatin1Char('|'));
}

QString CyclesPanel::cyclesKey() const {
    const int     device = m_device->currentIndex();
    const QString deviceId = (device >= 0 && device < m_devices.size()) ? m_devices[device].id : QString();
    return QStringList{imageKey(), QString::number(static_cast<int>(m_samples->value())), deviceId,
                       QString::number(m_denoise->isChecked() ? 1 : 0)}
        .join(QLatin1Char('|'));
}

} // namespace pose
