// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file cyclespanel.h
 * @brief The Render window's CYCLES tab: the path tracer's settings (Options — Samples, Device,
 *        Denoise) and what the picture is (Image — Size, Transparent background).
 *
 * The Image group is every render's: a Cartoon render is made at this tab's Size and
 * transparency too (the Cartoon tab has no Image group of its own), and the AI Enhance pass
 * works on the Cycles render these settings make.
 *
 * THE SIZE is one of the presets, the viewport's own pixels ("Viewport Size": the render is
 * exactly what the viewport frames), or — 2026-12-14 — a CUSTOM one: "Custom…" shows a Width and
 * a Height row. A render keeps the viewport's vertical field of view whatever its shape, as the
 * presets always did.
 *
 * THE ENGINE IS ASKED LATE. The Device list is the engine's, and the first question asked of the
 * engine LOADS it (its library and what that brings, then the devices' drivers): ensureDevices()
 * does that once — the window calls it when this tab is, or comes, in front, and before a Cycles
 * render — and never for a window opened on its Cartoon tab to make a Cartoon render, which
 * needs no engine. Until then the list shows a dash.
 *
 * The panel knows nothing of the session or the viewport: the window asks it for a render's
 * options() and for the KEYS of what it holds (cyclesKey, imageKey — the Render button is greyed
 * while what it would make is shown), and is told when anything changes (settingsChanged).
 * Every setting is stored as it is changed (PREF_RENDER_*).
 */

#ifndef CYCLESPANEL_H
#define CYCLESPANEL_H

#include "propertyrows.h"
#include "rendersession.h"
#include "rendertabpage.h"

#include <QSize>
#include <QString>
#include <QVector>

class QCheckBox;
class QFormLayout;
class QLabel;

namespace pose {

class DragNumberBox;
class MenuPickerButton;

class CyclesPanel : public RenderTabPage {
    Q_OBJECT

public:
    /// What the Samples row's restore button goes back to.
    static constexpr int kDefaultSamples = 256;
    /// A custom size's sides, each: the least a render is made at, and the most (the session
    /// bounds the picture's area besides: rendersession.cpp's clampRenderSize).
    static constexpr int kLeastSide = 16;
    static constexpr int kMostSide = 16384;

    explicit CyclesPanel(QWidget* parent);

    /// Loads the engine and fills the Device list, once (see THE ENGINE IS ASKED LATE).
    void ensureDevices();
    /// Whether the engine has been asked for its devices.
    bool devicesAsked() const { return m_devicesAsked; }
    /// Whether it offered any (false also before it was asked).
    bool hasDevices() const { return !m_devices.isEmpty(); }
    /// Why an INSTALLED engine offered no device: the loader's own words ("" otherwise).
    const QString& engineError() const { return m_engineError; }

    /// The size a render is made at: the preset chosen, the custom one, or — "Viewport Size" —
    /// @p viewport, the viewport's own pixels (brought to even numbers: every image format and
    /// encoder is happy with them).
    QSize renderSize(const QSize& viewport) const;
    /// A Cycles render's options as the tab stands, for a viewport of @p viewport pixels.
    RenderOptions options(const QSize& viewport) const;
    bool transparent() const;

    /// Everything of this tab a Cycles render is made with, as one piece of text.
    QString cyclesKey() const;
    /// What a Cartoon render reads of this tab — the Size and the transparency — likewise.
    QString imageKey() const;

    /// Stores the settings as they stand (a render's start: a Samples value still being typed).
    void store();

signals:
    /// A setting changed: what a render would make is no longer what it was.
    void settingsChanged();

private:
    void buildOptions(QFormLayout* form); ///< Samples, Device, Denoise
    void buildImage(QFormLayout* form);   ///< Size (with the custom size's rows), Transparent
    void load();                          ///< the stored settings into the controls
    void fillDevices();                   ///< ensureDevices's work
    bool customSize() const;              ///< the Size picker stands on "Custom…"
    void syncCustomRows();                ///< the Width and Height rows shown for "Custom…" only

    MenuPickerButton* m_size = nullptr;
    QFormLayout*      m_imageForm = nullptr;
    propertyrows::ScrubRow m_width;  // the custom size's rows
    propertyrows::ScrubRow m_height;
    QCheckBox*        m_transparent = nullptr;
    DragNumberBox*    m_samples = nullptr;
    MenuPickerButton* m_device = nullptr;
    QLabel*           m_deviceLabel = nullptr;
    QCheckBox*        m_denoise = nullptr;

    QVector<RenderDevice> m_devices;        // the engine's devices, once it has been asked
    bool                  m_devicesAsked = false;
    QString               m_engineError;
};

} // namespace pose

#endif // CYCLESPANEL_H
