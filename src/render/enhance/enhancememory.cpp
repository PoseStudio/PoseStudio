// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file enhancememory.cpp
 * @brief The devices, the memory a pass needs and the cap that fits it (enhancememory.h).
 */

#include "enhancememory.h"

#include <QFileInfo>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace pose {

namespace {

constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;

} // namespace

const EnhanceDevice* enhanceDeviceFor(const QVector<EnhanceDevice>& devices, const QString& backend) {
    if (!backend.isEmpty()) {
        for (const EnhanceDevice& device : devices) {
            if (device.name == backend) {
                return &device;
            }
        }
        return nullptr;
    }
    // Automatic: the runtime's own pick, its first graphics card — else the processor.
    for (const EnhanceDevice& device : devices) {
        if (!device.isProcessor()) {
            return &device;
        }
    }
    for (const EnhanceDevice& device : devices) {
        if (device.isProcessor()) {
            return &device;
        }
    }
    return nullptr;
}

qint64 enhanceModelBytes(const EnhanceModel& model) {
    qint64 bytes = 0;
    QSet<QString> counted; // (a file named twice — a checkpoint as its own VAE — is held once)
    for (const QString& file : {model.diffusion, model.textEncoder, model.vae}) {
        if (file.isEmpty() || counted.contains(file)) {
            continue;
        }
        counted.insert(file);
        bytes += std::max<qint64>(0, QFileInfo(file).size());
    }
    return bytes;
}

EnhanceMemoryPlan planEnhanceMemory(qint64 modelBytes, qint64 maxPixels, const EnhanceDevice* device, qint64 heldBytes) {
    EnhanceMemoryPlan plan;
    const double work = kWorkBytesPerMegapixel * static_cast<double>(std::max<qint64>(0, maxPixels)) / 1048576.0;
    plan.needBytes = std::max<qint64>(0, modelBytes) + static_cast<qint64>(work);
    plan.leastBytes = static_cast<qint64>(kLeastVramGiB * kGiB + kCapOverheadBytes);
    if (device == nullptr || device->name.isEmpty()) {
        return plan;
    }
    plan.device = *device;
    if (device->isProcessor()) {
        plan.fit = EnhanceMemoryPlan::Fit::Processor;
        plan.availableBytes = device->freeBytes;
        return plan;
    }
    if (device->totalBytes <= 0) {
        return plan; // (a device that says nothing of its memory: Unknown)
    }
    plan.availableBytes =
        std::max<qint64>(0, device->freeBytes + std::max<qint64>(0, heldBytes) - static_cast<qint64>(kCardMarginBytes));
    if (plan.needBytes <= plan.availableBytes) {
        plan.fit = EnhanceMemoryPlan::Fit::Fits;
        return plan;
    }
    if (plan.leastBytes <= plan.availableBytes) {
        // (In half gibibytes, the most that leaves the cap's own overhead free.)
        const double room = (static_cast<double>(plan.availableBytes) - kCapOverheadBytes) / kGiB;
        plan.capGiB = std::max(kLeastVramGiB, std::floor(room * 2.0) / 2.0);
        plan.fit = EnhanceMemoryPlan::Fit::Fitted;
        return plan;
    }
    plan.capGiB = kLeastVramGiB;
    plan.fit = EnhanceMemoryPlan::Fit::Short;
    return plan;
}

EnhanceMemoryPlan planEnhanceMemory(const EnhanceModel& model, qint64 maxPixels, const QVector<EnhanceDevice>& devices,
                                    qint64 heldBytes) {
    return planEnhanceMemory(enhanceModelBytes(model), maxPixels, enhanceDeviceFor(devices, model.backend), heldBytes);
}

bool enhanceKeepsLoaded(qint64 residentBytes, const EnhanceDevice& device) {
    if (device.isProcessor()) {
        return true; // (the computer's memory: never what a Cycles render on the card needs)
    }
    if (device.totalBytes <= 0) {
        return false;
    }
    return static_cast<double>(residentBytes) <= kKeepShare * static_cast<double>(device.totalBytes);
}

QString enhanceMemoryText(qint64 bytes) {
    return QStringLiteral("%1 GB").arg(static_cast<double>(std::max<qint64>(0, bytes)) / 1.0e9, 0, 'f', 1);
}

} // namespace pose
