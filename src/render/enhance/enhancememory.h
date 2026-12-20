// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file enhancememory.h
 * @brief Where the AI Enhance pass runs and how much of it fits there: the devices the helper
 *        lists, the memory a model needs, the cap that fits it to a card, and whether a loaded
 *        model may stay on the card through a Cycles render.
 *
 * THE DEVICES are the helper's own list (its `ready` event, enhanceprotocol.h): each graphics
 * card it can use ("Vulkan0", "Vulkan1", …) and the processor ("CPU"), with their total and free
 * memory as the runtime reads them when the helper starts. A job names one by `EnhanceModel::
 * backend`; "" is AUTOMATIC, the runtime's own pick — its first graphics card, else the
 * processor (enhanceDeviceFor).
 *
 * WHAT A PASS NEEDS (measured 2026-12-16, the standard model FLUX.2 klein 4B Q4 on an RTX 4090,
 * a picture of a megapixel; docs/AI_ENHANCE_PLAN.md, "The card"): its files' size stays on the
 * card between passes (4.7 GB of 5.1), and a pass takes 2.5 GB more at its peak (7.3 GB in all).
 * THE RUNTIME CAN BE CAPPED (`maxVramGiB`, the load's `max_vram`): what does not fit stays in the
 * computer's memory and is brought over as it is needed. Capped at 5, 4 and 3 GiB the picture is
 * the same to the pixel (peaks of 5.6, 4.5 and 3.5 GB; 4.5, 5.0 and 5.9 s a pass against 4.5);
 * at 2 GiB it is ANOTHER picture (4.4 levels on average) and at 1 GiB the runtime refuses. So a
 * card that cannot hold the whole peak gets the pass capped to what it has free, never below
 * kLeastVramGiB — and only one that cannot hold even that is SHORT: the user is warned, and the
 * processor is the way out (about thirty times slower: 4.5 minutes for a 512 × 288 picture on a
 * 2018 desktop processor).
 *
 * KEEPING A MODEL LOADED (enhanceKeepsLoaded): a Cycles render used to end the helper, which
 * freed the card and cost the next pass its model's load (3-8 s). A model that takes no more than
 * kKeepShare of its card stays loaded (the processor's memory is never the render's).
 *
 * QtCore only.
 */

#ifndef POSESTUDIO_ENHANCEMEMORY_H
#define POSESTUDIO_ENHANCEMEMORY_H

#include "enhancebackend.h"

#include <QString>
#include <QVector>

namespace pose {

/// The least cap the pass is run at: the picture is the uncapped one's from here up (measured).
inline constexpr double kLeastVramGiB = 3.0;
/// What a pass takes over its model's files at its peak, for a picture of a megapixel (measured:
/// 2.5 GB), scaled by the picture's pixels.
inline constexpr double kWorkBytesPerMegapixel = 2.5e9;
/// What a capped pass takes over its cap at its peak (measured: 0.4-0.6 GB).
inline constexpr double kCapOverheadBytes = 0.6e9;
/// What is left free on a card the pass is fitted to (the display, a browser: they grow).
inline constexpr double kCardMarginBytes = 0.5e9;
/// A model that takes no more than this share of its card's memory stays loaded through a render.
inline constexpr double kKeepShare = 0.35;

/// The device a job runs on: @p backend by name ("" = automatic: the first graphics card, else
/// the processor), or null when @p devices does not have it.
const EnhanceDevice* enhanceDeviceFor(const QVector<EnhanceDevice>& devices, const QString& backend);

/// The size of a model's files on disk: what it holds once loaded.
qint64 enhanceModelBytes(const EnhanceModel& model);

/// How a pass of a model fits its device.
struct EnhanceMemoryPlan {
    enum class Fit {
        Unknown,   ///< the device's memory is not known (no helper has said yet, or no such device)
        Fits,      ///< the whole peak fits: run as it is
        Fitted,    ///< it fits capped at capGiB (a little slower, the same picture)
        Short,     ///< not even the least cap fits: run at the least cap, warned
        Processor  ///< the processor: no cap, no card
    };
    Fit fit = Fit::Unknown;
    double capGiB = 0.0;         ///< the cap the load is given (0: none)
    qint64 needBytes = 0;        ///< the whole peak, uncapped
    qint64 leastBytes = 0;       ///< the peak at the least cap
    qint64 availableBytes = 0;   ///< what the device has for it
    EnhanceDevice device;        ///< the device (name "" when unknown)
};

/// How a pass of @p model at @p maxPixels fits its device among @p devices. @p heldBytes: what
/// the helper already holds on that device (a model loaded there, which the load replaces).
EnhanceMemoryPlan planEnhanceMemory(const EnhanceModel& model, qint64 maxPixels, const QVector<EnhanceDevice>& devices,
                                    qint64 heldBytes = 0);
/// The same, the model's bytes given (the tests' and the plan's own arithmetic).
EnhanceMemoryPlan planEnhanceMemory(qint64 modelBytes, qint64 maxPixels, const EnhanceDevice* device, qint64 heldBytes = 0);

/// Whether a model holding @p residentBytes on @p device may stay loaded through a render.
bool enhanceKeepsLoaded(qint64 residentBytes, const EnhanceDevice& device);

/// "4.5 GB" (gigabytes of 10^9, one decimal): how the Render window says memory.
QString enhanceMemoryText(qint64 bytes);

} // namespace pose

#endif // POSESTUDIO_ENHANCEMEMORY_H
