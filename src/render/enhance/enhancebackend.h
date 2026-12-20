// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file enhancebackend.h
 * @brief What makes the AI Enhance pass of a render: the interface, and the job it is given.
 *
 * The pass takes the finished DISPLAY picture of a render (8 bit sRGB, written to a PNG file)
 * and gives a more realistic picture of the same scene (docs/AI_ENHANCE_PLAN.md). A backend
 * does that somewhere: LocalEnhanceBackend in a helper process on this machine; a cloud
 * backend may come later, behind the same interface. Driven from the GUI thread; its signals
 * come from the event loop, never from inside start() or cancel().
 *
 * QtCore only.
 */

#ifndef POSESTUDIO_ENHANCEBACKEND_H
#define POSESTUDIO_ENHANCEBACKEND_H

#include <QObject>
#include <QString>
#include <QVector>

namespace pose {

/// The model a job runs with: its files, and how the runtime is to run it.
struct EnhanceModel {
    QString diffusion;            ///< the diffusion model file; required
    QString textEncoder;          ///< its text encoder file, "" when the model carries its own
    QString vae;                  ///< its VAE file, "" when the model carries its own
    QString backend;              ///< the runtime's device name, "" = its best one
    bool    flashAttention = true;
    double  maxVramGiB = 0.0;     ///< 0 = no limit

    bool operator==(const EnhanceModel& other) const {
        return diffusion == other.diffusion && textEncoder == other.textEncoder && vae == other.vae
            && backend == other.backend && flashAttention == other.flashAttention && maxVramGiB == other.maxVramGiB;
    }
    bool operator!=(const EnhanceModel& other) const { return !(*this == other); }
};

/// A device the helper can run a pass on, as its `ready` event lists it (enhanceprotocol.h):
/// a graphics card ("Vulkan0", …) or the processor ("CPU"), with its memory as the runtime read
/// it when the helper started. `name` is what a job's EnhanceModel::backend names.
struct EnhanceDevice {
    QString name;
    QString description;     ///< for people: the card's or the processor's own name
    qint64  totalBytes = 0;
    qint64  freeBytes = 0;

    bool isProcessor() const { return name.compare(QLatin1String("CPU"), Qt::CaseInsensitive) == 0; }
    bool operator==(const EnhanceDevice& other) const {
        return name == other.name && description == other.description && totalBytes == other.totalBytes
            && freeBytes == other.freeBytes;
    }
    bool operator!=(const EnhanceDevice& other) const { return !(*this == other); }
};

/// A LoRA a job applies: its file and its weight (the runtime's multiplier: 1 = as trained).
struct EnhanceJobLora {
    QString path;
    double  weight = 1.0;

    bool operator==(const EnhanceJobLora& other) const { return path == other.path && weight == other.weight; }
    bool operator!=(const EnhanceJobLora& other) const { return !(*this == other); }
};

/// One pass: a picture in, a picture out, and the recipe's numbers (docs/AI_ENHANCE_PLAN.md).
struct EnhanceJob {
    EnhanceModel model;
    QString input;                ///< the PNG to enhance
    QString output;               ///< where the result is written as PNG (at the run's size)
    QString recipe = QStringLiteral("edit"); ///< "edit" or "img2img" (enhanceprotocol.h)
    QString prompt;
    QString negative;
    double  denoise = 0.6;        ///< 0 < denoise <= 1
    int     steps = 8;
    double  cfg = 1.0;
    QString sampler = QStringLiteral("euler");
    qint64  seed = 42;
    qint64  maxPixels = 1048576;
    QVector<EnhanceJobLora> loras; ///< applied for this pass alone
};

class EnhanceBackend : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;
    ~EnhanceBackend() override = default;

    /// Starts @p job. One job at a time: a job still running is cancelled first (and says
    /// nothing more). The job ends in finished() or failed(), never both, never neither — unless
    /// it is cancelled.
    virtual void start(const EnhanceJob& job) = 0;
    /// Ends the job in flight, if any. Nothing is emitted for it.
    virtual void cancel() = 0;
    /// Whether a job is in flight.
    virtual bool busy() const = 0;

signals:
    /// How far the job is: @p stage ("sampling", "loading", …), @p step of @p steps (0 = unknown).
    void progress(const QString& stage, int step, int steps);
    /// The job is done: the result is the PNG at @p output, @p width × @p height.
    void finished(const QString& output, int width, int height, double seconds);
    /// The job failed; @p message is for the user.
    void failed(const QString& message);
};

} // namespace pose

#endif // POSESTUDIO_ENHANCEBACKEND_H
