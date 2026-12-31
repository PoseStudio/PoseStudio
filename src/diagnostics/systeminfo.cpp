// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
#include "systeminfo.h"

#include "constants.h"
#include "diagplatform.h"
#include "perflog.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QLibraryInfo>
#include <QLocale>
#include <QScreen>
#include <QSysInfo>
#include <QThread>

#include <algorithm>

namespace SystemInfo {

namespace {

struct State {
    Gpu           gpu;
    bool          hasGpu = false;
    SceneProvider scene;
    QJsonObject   facts;
};
State& state() {
    static State instance;
    return instance;
}

double megabytes(std::uint64_t bytes) {
    return static_cast<double>(bytes / (1024ull * 1024ull));
}

QString vendorName(quint32 vendorId) {
    switch (vendorId) {
    case 0x10DE: return QStringLiteral("NVIDIA");
    case 0x1002: return QStringLiteral("AMD");
    case 0x8086: return QStringLiteral("Intel");
    case 0x106B: return QStringLiteral("Apple");
    case 0x13B5: return QStringLiteral("ARM");
    case 0x5143: return QStringLiteral("Qualcomm");
    case 0x1414: return QStringLiteral("Microsoft");
    case 0x10005: return QStringLiteral("Mesa");
    default: return QStringLiteral("0x%1").arg(vendorId, 4, 16, QLatin1Char('0'));
    }
}

QString deviceTypeName(int type) {
    switch (type) {
    case 1: return QStringLiteral("integrated");
    case 2: return QStringLiteral("discrete");
    case 3: return QStringLiteral("virtual");
    case 4: return QStringLiteral("cpu");
    default: return QStringLiteral("other");
    }
}

} // namespace

QString installKind() {
    const QDir appDir(QCoreApplication::applicationDirPath());
    return QFile::exists(appDir.filePath(QStringLiteral("unins000.exe"))) ? QStringLiteral("installer")
                                                                           : QStringLiteral("portable");
}

void setGpu(const Gpu& gpu) {
    state().gpu = gpu;
    state().hasGpu = true;
}

QString driverVersionText(quint32 vendorId, quint32 packed) {
    if (vendorId == 0x10DE) {
        // NVIDIA: 10 bits major, 8 minor, 8 patch, 6 build.
        return QStringLiteral("%1.%2").arg(packed >> 22).arg((packed >> 14) & 0xFF, 2, 10, QLatin1Char('0'));
    }
    if (vendorId == 0x8086 && QSysInfo::productType() == QLatin1String("windows")) {
        // Intel on Windows: 18 bits major, 14 minor (the driver's last two numbers).
        return QStringLiteral("%1.%2").arg(packed >> 14).arg(packed & 0x3FFF);
    }
    return QStringLiteral("%1.%2.%3").arg(packed >> 22).arg((packed >> 12) & 0x3FF).arg(packed & 0xFFF);
}

void setSceneProvider(SceneProvider provider) {
    state().scene = std::move(provider);
}

void setSessionFact(const QString& key, const QJsonValue& value) {
    state().facts.insert(key, value);
}

QJsonObject app() {
    QJsonObject  out = state().facts;
    const QDir   appDir(QCoreApplication::applicationDirPath());
    out.insert(QStringLiteral("version"), QLatin1String(Constants::APP_VERSION));
    out.insert(QStringLiteral("kind"), installKind());
    out.insert(QStringLiteral("qt"), QLibraryInfo::version().toString());
    out.insert(QStringLiteral("build_arch"), QSysInfo::buildCpuArchitecture());
    out.insert(QStringLiteral("uptime_s"), static_cast<qint64>(PerfLog::sinceStartMs() / 1000.0));
    out.insert(QStringLiteral("engine_cycles"), appDir.exists(QStringLiteral("engines/cycles")));
    out.insert(QStringLiteral("engine_enhance"), appDir.exists(QStringLiteral("engines/enhance")));
    return out;
}

QJsonObject system() {
    QJsonObject out;
    out.insert(QStringLiteral("os"), QSysInfo::productType());
    out.insert(QStringLiteral("os_version"), QSysInfo::prettyProductName());
    out.insert(QStringLiteral("kernel"), QSysInfo::kernelType() + QLatin1Char(' ') + QSysInfo::kernelVersion());
    out.insert(QStringLiteral("arch"), QSysInfo::currentCpuArchitecture());
    out.insert(QStringLiteral("cpu"), QString::fromStdString(DiagPlatform::processorName()));
    out.insert(QStringLiteral("threads"), QThread::idealThreadCount());
    out.insert(QStringLiteral("ram_mb"), megabytes(DiagPlatform::memory().systemBytes));
    // The language and region setting ("en_US"): which translation of a system message a log
    // line is in, and how numbers were written.
    out.insert(QStringLiteral("locale"), QLocale::system().name());

    QJsonArray screens;
    if (qobject_cast<QGuiApplication*>(QCoreApplication::instance()) != nullptr) {
        for (const QScreen* screen : QGuiApplication::screens()) {
            QJsonObject one;
            one.insert(QStringLiteral("w"), screen->size().width());
            one.insert(QStringLiteral("h"), screen->size().height());
            one.insert(QStringLiteral("scale"), screen->devicePixelRatio());
            one.insert(QStringLiteral("hz"), qRound(screen->refreshRate()));
            screens.append(one);
        }
    }
    out.insert(QStringLiteral("screens"), screens);

    const State& s = state();
    if (s.hasGpu) {
        QJsonObject gpu;
        gpu.insert(QStringLiteral("name"), s.gpu.name);
        gpu.insert(QStringLiteral("vendor"), vendorName(s.gpu.vendorId));
        gpu.insert(QStringLiteral("device"), QStringLiteral("0x%1").arg(s.gpu.deviceId, 4, 16, QLatin1Char('0')));
        gpu.insert(QStringLiteral("driver"), driverVersionText(s.gpu.vendorId, s.gpu.driverVersion));
        gpu.insert(QStringLiteral("vulkan"), QStringLiteral("%1.%2.%3")
                                                 .arg(s.gpu.apiVersion >> 22)
                                                 .arg((s.gpu.apiVersion >> 12) & 0x3FF)
                                                 .arg(s.gpu.apiVersion & 0xFFF));
        gpu.insert(QStringLiteral("type"), deviceTypeName(s.gpu.deviceType));
        gpu.insert(QStringLiteral("memory_mb"), megabytes(s.gpu.memoryBytes));
        gpu.insert(QStringLiteral("samples"), s.gpu.samples);
        out.insert(QStringLiteral("gpu"), gpu);
        if (!s.gpu.others.isEmpty()) {
            out.insert(QStringLiteral("other_gpus"), QJsonArray::fromStringList(s.gpu.others));
        }
    }
    return out;
}

QJsonObject scene() {
    const State& s = state();
    return s.scene ? s.scene() : QJsonObject();
}

QJsonObject memory() {
    const DiagPlatform::Memory m = DiagPlatform::memory();
    QJsonObject out;
    out.insert(QStringLiteral("process_mb"), megabytes(m.processBytes));
    out.insert(QStringLiteral("process_peak_mb"), megabytes(m.processPeakBytes));
    out.insert(QStringLiteral("system_free_mb"), megabytes(m.systemFreeBytes));
    return out;
}

QJsonObject performance() {
    QJsonObject out;
    // The operations that took the most time in all: the top dozen say how the session went.
    std::vector<PerfLog::Stat> stats = PerfLog::stats();
    std::sort(stats.begin(), stats.end(), [](const PerfLog::Stat& a, const PerfLog::Stat& b) { return a.totalMs > b.totalMs; });
    QJsonArray operations;
    for (size_t i = 0; i < stats.size() && i < 12; ++i) {
        QJsonObject one;
        one.insert(QStringLiteral("name"), QString::fromStdString(stats[i].name));
        one.insert(QStringLiteral("count"), static_cast<qint64>(stats[i].count));
        one.insert(QStringLiteral("total_ms"), qRound64(stats[i].totalMs));
        one.insert(QStringLiteral("max_ms"), qRound64(stats[i].maxMs));
        operations.append(one);
    }
    out.insert(QStringLiteral("operations"), operations);
    const PerfLog::Frames frames = PerfLog::frames();
    if (frames.count > 0) {
        QJsonObject f;
        f.insert(QStringLiteral("count"), static_cast<qint64>(frames.count));
        f.insert(QStringLiteral("mean_ms"), qRound(frames.totalMs / static_cast<double>(frames.count) * 100.0) / 100.0);
        f.insert(QStringLiteral("max_ms"), qRound64(frames.maxMs));
        f.insert(QStringLiteral("over_33ms"), static_cast<qint64>(frames.over33));
        f.insert(QStringLiteral("over_100ms"), static_cast<qint64>(frames.over100));
        f.insert(QStringLiteral("over_1s"), static_cast<qint64>(frames.over1000));
        out.insert(QStringLiteral("frames"), f);
    }
    return out;
}

} // namespace SystemInfo
