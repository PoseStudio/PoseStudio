// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file enhancepanel_device.cpp
 * @brief The AI Enhance tab's DEVICE row: where the pass runs, and whether the chosen model fits
 *        there (enhancepanel.h; the arithmetic is enhancememory.h's).
 *
 * The list is the helper's own: Automatic (the runtime's best — the first graphics card), each
 * graphics card it can use, and the processor, marked as very slow (about thirty times a card's
 * time). The helper lists them when it starts, so the list fills in the first time the tab is
 * shown or the list is opened (EnhanceService::readDevices starts a helper for that alone when
 * no pass has yet). A device whose free memory cannot hold the chosen model even fitted to it
 * says "(low memory)", its tooltip says what it needs and has, and Render AI asks first
 * (confirmMemory). The choice is stored (PREF_RENDER_ENHANCE_DEVICE) by the device's name; it is
 * no part of a result — the same picture whichever device makes it.
 */

#include "enhancepanel.h"

#include "constants.h"
#include "enhanceservice.h"
#include "enhancestage.h"
#include "menupickerbutton.h"
#include "renderprefs.h"
#include "runmode.h"

#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QShowEvent>
#include <QtDebug>

namespace pose {

namespace {

/// A device as the list says it: its own name, or the processor's.
QString deviceLabel(const EnhanceDevice& device) {
    if (device.isProcessor()) {
        return EnhancePanel::tr("Processor (very slow)");
    }
    return device.description.isEmpty() ? device.name : device.description;
}

} // namespace

void EnhancePanel::showEvent(QShowEvent* event) {
    RenderTabPage::showEvent(event);
    listenToDevices(); // (the tab shown: its Device list is read, once)
}

void EnhancePanel::listenToDevices() {
    EnhanceService* service = enhanceService();
    if (service == nullptr) {
        return;
    }
    if (!m_listeningDevices) {
        m_listeningDevices = true;
        connect(service, &EnhanceService::devicesChanged, this, [this] {
            fillDevices();
            emit settingsChanged(); // (Render AI's tooltip and the memory question follow the list)
        });
        fillDevices();
    }
    service->readDevices();
}

void EnhancePanel::fillDevices() {
    EnhanceService* service = existingEnhanceService();
    const QVector<EnhanceDevice> devices = service != nullptr ? service->devices() : QVector<EnhanceDevice>();
    QList<MenuPickerButton::Item> items;
    m_deviceNames.clear();

    // How the chosen model fits a device (its label says so where it is short).
    const EnhanceModelChoice* choice = chosenModel();
    const auto shortOn = [&](const QString& name) {
        if (choice == nullptr || service == nullptr) {
            return false;
        }
        EnhanceModel model = choice->model;
        model.backend = name;
        return service->memoryPlan(model, choice->recipe.maxPixels).fit == EnhanceMemoryPlan::Fit::Short;
    };

    // AUTOMATIC: the runtime's best, named once it is known.
    const EnhanceDevice* best = enhanceDeviceFor(devices, QString());
    QString automatic = best != nullptr ? tr("Automatic (%1)").arg(deviceLabel(*best)) : tr("Automatic");
    if (best != nullptr && shortOn(QString())) {
        automatic = tr("%1 (low memory)").arg(automatic);
    }
    items.append({automatic, !devices.isEmpty(),
                  tr("The best device there is: the first graphics card, else the processor.")});
    m_deviceNames << QString();
    for (const EnhanceDevice& device : devices) {
        QString label = deviceLabel(device);
        if (!device.isProcessor() && shortOn(device.name)) {
            label = tr("%1 (low memory)").arg(label);
        }
        const QString tip = device.isProcessor()
                                ? tr("%1: about thirty times slower than a graphics card — several minutes for a small "
                                     "picture, far longer for a large one. For a computer whose graphics card cannot "
                                     "run the model.")
                                      .arg(device.description.isEmpty() ? device.name : device.description)
                                : tr("%1 of memory, %2 free when it was last read.")
                                      .arg(enhanceMemoryText(device.totalBytes), enhanceMemoryText(device.freeBytes));
        items.append({label, false, tip});
        m_deviceNames << device.name;
    }
    // A device stored and not listed (a card taken out): said, and the pass runs on the best one.
    if (!m_deviceSetting.isEmpty() && !devices.isEmpty() && !m_deviceNames.contains(m_deviceSetting)) {
        items.append({tr("%1 (not found)").arg(m_deviceSetting), false,
                      tr("The device chosen before is not on this computer now: the pass runs on the best one."), false});
        m_deviceNames << m_deviceSetting;
    }
    if (devices.isEmpty()) {
        items.append({tr("Reading the devices…"), false,
                      tr("The devices are listed by the AI Enhance engine when it starts."), false});
        m_deviceNames << QString();
    }
    m_device->setItems(items);
    m_device->setCurrentIndex(qMax(0, static_cast<int>(m_deviceNames.indexOf(m_deviceSetting)))); // (silent)
    syncDeviceTip();
}

void EnhancePanel::setDevice(const QString& name) {
    if (m_deviceSetting == name) {
        return;
    }
    m_deviceSetting = name;
    renderprefs::put(Constants::PREF_RENDER_ENHANCE_DEVICE, m_deviceSetting);
    fillDevices();
    applySettings();
}

EnhanceMemoryPlan EnhancePanel::memoryPlan() const {
    EnhanceService* service = existingEnhanceService();
    const EnhanceModelChoice* choice = chosenModel();
    if (service == nullptr || choice == nullptr) {
        return EnhanceMemoryPlan();
    }
    EnhanceModel model = choice->model;
    model.backend = m_deviceSetting;
    if (!model.backend.isEmpty() && enhanceDeviceFor(service->devices(), model.backend) == nullptr) {
        model.backend.clear(); // (a device not listed: the pass runs on the best one)
    }
    return service->memoryPlan(model, choice->recipe.maxPixels);
}

void EnhancePanel::syncDeviceTip() {
    const QString where =
        tr("Where AI Enhance runs: Automatic is the best graphics card. The processor works without one, about "
           "thirty times more slowly.");
    const EnhanceMemoryPlan plan = memoryPlan();
    const QString device = plan.device.description.isEmpty() ? plan.device.name : plan.device.description;
    QString fit;
    switch (plan.fit) {
    case EnhanceMemoryPlan::Fit::Fits:
        fit = tr("The chosen model needs about %1 of graphics memory at its peak; %2 has %3 free.")
                  .arg(enhanceMemoryText(plan.needBytes), device, enhanceMemoryText(plan.device.freeBytes));
        break;
    case EnhanceMemoryPlan::Fit::Fitted:
        fit = tr("The chosen model needs about %1 of graphics memory at its peak, and %2 has %3 free: the pass is "
                 "fitted to it (%4 GiB) — the same picture, a little more slowly.")
                  .arg(enhanceMemoryText(plan.needBytes), device, enhanceMemoryText(plan.device.freeBytes))
                  .arg(plan.capGiB, 0, 'f', 1);
        break;
    case EnhanceMemoryPlan::Fit::Short:
        fit = tr("Not enough graphics memory: the chosen model needs at least %1, and %2 has %3 free. It may not "
                 "run. Choose the processor, or close other programs that use the card.")
                  .arg(enhanceMemoryText(plan.leastBytes), device, enhanceMemoryText(plan.device.freeBytes));
        break;
    case EnhanceMemoryPlan::Fit::Processor:
        fit = tr("On the processor a pass takes several minutes for a small picture, far longer for a large one.");
        break;
    case EnhanceMemoryPlan::Fit::Unknown:
        break;
    }
    const QString tip = fit.isEmpty() ? where : where + QStringLiteral("\n\n") + fit;
    m_device->setToolTip(tip);
    m_deviceCaption->setToolTip(tip);
}

bool EnhancePanel::confirmMemory() {
    const EnhanceMemoryPlan plan = memoryPlan();
    if (plan.fit != EnhanceMemoryPlan::Fit::Short) {
        return true;
    }
    const QString device = plan.device.description.isEmpty() ? plan.device.name : plan.device.description;
    const QString text = tr("The AI model needs at least %1 of graphics memory, and %2 has %3 free. It may fail to "
                            "run, or make the computer slow while it does.")
                             .arg(enhanceMemoryText(plan.leastBytes), device, enhanceMemoryText(plan.device.freeBytes));
    if (RunMode::isolated()) {
        qInfo().noquote() << "[enhance] short of memory, run anyway:" << text;
        return true;
    }
    EnhanceService* service = existingEnhanceService();
    const EnhanceDevice* processor = nullptr;
    if (service != nullptr) {
        for (const EnhanceDevice& d : service->devices()) {
            if (d.isProcessor()) {
                processor = &d;
            }
        }
    }
    QMessageBox box(QMessageBox::Warning, tr("AI Enhance"), text, QMessageBox::NoButton, this);
    box.setInformativeText(tr("Closing other programs that use the graphics card frees memory. The processor always "
                              "has room, but is about thirty times slower: minutes for a small picture."));
    QPushButton* useProcessor = processor != nullptr ? box.addButton(tr("Use the Processor"), QMessageBox::AcceptRole) : nullptr;
    QPushButton* anyway = box.addButton(tr("Render AI Anyway"), QMessageBox::DestructiveRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    if (useProcessor != nullptr && box.clickedButton() == useProcessor) {
        setDevice(processor->name);
        return true;
    }
    return box.clickedButton() == anyway;
}

} // namespace pose
