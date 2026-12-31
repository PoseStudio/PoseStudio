// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file systeminfo.h
 * @brief WHAT AN ERROR REPORT SAYS OF THE COMPUTER AND THE SESSION — and nothing it must not.
 *
 * A fault is fixed by knowing where it happens: which version, which operating system, which
 * graphics card and driver, how much memory, what the scene held. This file gathers exactly
 * that, as the JSON objects a report carries (ErrorReporter), and it is the ONE place that
 * decides what is gathered — so that the privacy page of the manual, the preferences page's
 * wording and the server's field rules can each be checked against it.
 *
 * WHAT IS GATHERED: the application (version, installer or portable, Qt, which optional engines
 * are there, how long it has run); the system (operating system and version, processor name and
 * thread count, memory, the display's sizes and scale, the language setting, the graphics card
 * with its driver, the other graphics cards' names); the scene AS NUMBERS (how many figures,
 * objects, lights and cameras, the shading mode, whether VR is on); the process's memory; the
 * session's performance figures.
 *
 * WHAT IS NOT, by design: the account's or the computer's name, any file or folder name, any
 * serial number or hardware identifier (no MAC address, no disk or board id, no machine GUID),
 * the network address, anything OF the scene (no names, no geometry, no pictures), the list of
 * installed programs. The install ID a report carries is the random one the install ping uses
 * (core/installping.h): it says "the same copy of PoseStudio", not who.
 *
 * GUI thread, but for installKind().
 */

#ifndef POSESTUDIO_SYSTEMINFO_H
#define POSESTUDIO_SYSTEMINFO_H

#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <functional>

namespace SystemInfo {

/// "installer" where the uninstaller lies beside the executable, else "portable" (the zip, a
/// build from source). The install ping's rule.
QString installKind();

/// The graphics card the viewport runs on, as the viewport found it (plain values: this file
/// knows no Vulkan).
struct Gpu {
    QString     name;
    quint32     vendorId = 0;
    quint32     deviceId = 0;
    quint32     driverVersion = 0; ///< as the driver packs it (driverVersionText unpacks)
    quint32     apiVersion = 0;    ///< the Vulkan version the device offers, packed
    int         deviceType = 0;    ///< VkPhysicalDeviceType's number
    quint64     memoryBytes = 0;   ///< the card's own memory
    int         samples = 1;       ///< the viewport's anti-aliasing sample count
    QStringList others;            ///< every other graphics card's name
};
void setGpu(const Gpu& gpu);
/// A driver's version as its vendor writes it ("566.36" for NVIDIA, "31.0.101.5186"-style parts
/// for Intel on Windows, major.minor.patch otherwise).
QString driverVersionText(quint32 vendorId, quint32 packed);

/// The scene as numbers, asked for when a report is made (main.cpp sets it: it reads the
/// viewport). Returns an empty object where nothing is known.
using SceneProvider = std::function<QJsonObject()>;
void setSceneProvider(SceneProvider provider);

/// A fact of the session that a report should carry ("vr": true, "render": "cycles"): set by
/// whoever knows it, shown under "app".
void setSessionFact(const QString& key, const QJsonValue& value);

QJsonObject app();
QJsonObject system();
QJsonObject scene();
QJsonObject memory();
QJsonObject performance();

} // namespace SystemInfo

#endif // POSESTUDIO_SYSTEMINFO_H
