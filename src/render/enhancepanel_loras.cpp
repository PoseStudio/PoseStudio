// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file enhancepanel_loras.cpp
 * @brief The AI Enhance tab's LORAS group: kLoraSlots slots, each a LoRA of the models folder's
 *        loras folder and its weight. See enhancepanel.h.
 *
 * A SLOT holds a LoRA's KEY — its file's path, "" for none — and a weight in percent. Which
 * LoRAs there are, and which model each fits, is the service's to say (EnhanceService::loras,
 * loraFit: read from the files by a helper): a LoRA made for another model than the chosen one
 * is greyed in the lists, and one chosen for a model since changed is LEFT OUT of a run — the
 * slot's caption says so in its tooltip. The lists are filled again when a list is opened, when
 * the model changes and when the service has read the folders again.
 */

#include "enhancepanel.h"

#include "dragnumberbox.h"
#include "enhancepanel_detail.h"
#include "enhanceservice.h"
#include "menupickerbutton.h"
#include "pathrules.h"

#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSignalBlocker>
#include <QToolButton>

namespace pose {

EnhancePanel::LoraSettings EnhancePanel::lorasFromJson(const QJsonArray& array) {
    LoraSettings loras;
    for (const QJsonValue& value : array) {
        const QJsonObject o = value.toObject();
        loras.push_back({o.value(QStringLiteral("path")).toString(), o.value(QStringLiteral("weight")).toInt(100)});
    }
    return loras;
}

QJsonArray EnhancePanel::lorasToJson(const LoraSettings& loras) {
    QJsonArray array;
    for (const QPair<QString, int>& slot : loras) {
        array.append(QJsonObject{{QStringLiteral("path"), slot.first}, {QStringLiteral("weight"), slot.second}});
    }
    return array;
}

// The slots' rows — a picker (None, the LoRAs of the loras folder) and a weight row each — and
// the two links under them.
void EnhancePanel::buildLoraGroup(QFormLayout* form) {
    for (int i = 0; i < kLoraSlots; ++i) {
        LoraSlot& slot = m_loraSlots[static_cast<std::size_t>(i)];
        slot.picker = new MenuPickerButton(this);
        slot.picker->setToolTip(tr("A LoRA the pass is run with: a small file that teaches the AI model a style, a look or a "
                                   "subject. Put LoRA files in the loras folder (Open LoRAs Folder, below). Only a LoRA made "
                                   "for the chosen model can be chosen; the list is looked through again each time it is "
                                   "opened."));
        slot.picker->setProperty("testId", QStringLiteral("render.enhance.lora"));
        slot.picker->pickerMenu()->setProperty("uishot", QStringLiteral("loramenu%1").arg(i + 1));
        slot.caption = pickerRow(form, tr("LoRA %1").arg(i + 1), slot.picker);

        propertyrows::ScrubRow weight =
            propertyrows::makeScrubRow(tr("Weight (%)"),
                                       tr("How strongly the LoRA acts: 100 is as it was trained (an author's weight of 0.8 is "
                                          "80 here). Lower it when the LoRA changes the picture too much."),
                                       0, kMostLoraWeightPercent, 5, 0);
        slot.weight = weight.box;
        slot.weight->setFineStep(1);
        slot.weight->setValue(100);
        slot.weight->setProperty("testId", QStringLiteral("render.enhance.loraweight"));
        slot.weightCaption = weight.label;
        slot.weightRestore = weight.restore;
        scrubRow(form, weight);
    }
    // THE LORAS FOLDER (the models folder's `loras`, enhancemodelstore.h): the LoRA lists' files
    // are in it. A link opens it.
    auto* loraActions = new QWidget(this);
    auto* loraRow = new QHBoxLayout(loraActions);
    loraRow->setContentsMargins(0, 0, 0, 0);
    m_openLoras = new QPushButton(tr("Open LoRAs Folder"), loraActions);
    m_openLoras->setObjectName(QStringLiteral("RenderLinkButton"));
    m_openLoras->setCursor(Qt::PointingHandCursor);
    m_openLoras->setToolTip(tr("Open the AI models folder's loras folder, where the LoRA lists' LoRAs are. Put a LoRA file in "
                               "it (.safetensors or .gguf) and it is in the lists the next time a list is opened."));
    m_openLoras->setProperty("testId", QStringLiteral("render.enhance.openloras"));
    loraRow->addWidget(m_openLoras);
    loraRow->addStretch(1);
    // ACROSS FROM IT, where to get more: Civitai's LoRAs for the model chosen (its tooltip, set
    // with the model, says which base models those are).
    m_findLoras = new QPushButton(tr("Find LoRAs on Civitai"), loraActions);
    m_findLoras->setObjectName(QStringLiteral("RenderLinkButton"));
    m_findLoras->setCursor(Qt::PointingHandCursor);
    m_findLoras->setProperty("testId", QStringLiteral("render.enhance.findloras"));
    loraRow->addWidget(m_findLoras);
    form->addRow(loraActions);
}

void EnhancePanel::connectLoraControls() {
    connect(m_openLoras, &QPushButton::clicked, this, &EnhancePanel::openLorasFolder);
    connect(m_findLoras, &QPushButton::clicked, this, &EnhancePanel::findLorasOnline);
    // The LoRAs: a pick puts the LoRA in the slot at its own weight; the weight is stored when its
    // gesture ends (a value set from outside a gesture is a whole gesture). Choosing runs nothing.
    for (int i = 0; i < kLoraSlots; ++i) {
        LoraSlot& slot = m_loraSlots[static_cast<std::size_t>(i)];
        connect(slot.picker, &MenuPickerButton::currentChanged, this, [this, i](int index) {
            const LoraSlot& s = m_loraSlots[static_cast<std::size_t>(i)];
            if (index >= 0 && index < s.keys.size() && (index == 0 || !s.keys[index].isEmpty())) {
                setLora(i, s.keys[index]);
            }
        });
        // (The folder is looked through again whenever a list is opened, as the Model list's is.)
        connect(slot.picker->pickerMenu(), &QMenu::aboutToShow, this, [this] {
            if (EnhanceService* service = enhanceService()) {
                service->refresh();
            }
            fillLoraPickers();
        });
        connect(slot.weight, &DragNumberBox::editingStarted, this, [this, i] { m_loraSlots[static_cast<std::size_t>(i)].weightEditing = true; });
        connect(slot.weight, &DragNumberBox::valueChanged, this, [this, i](double) {
            if (!m_loraSlots[static_cast<std::size_t>(i)].weightEditing) {
                store();
                applySettings();
            }
        });
        connect(slot.weight, &DragNumberBox::editingFinished, this, [this, i] {
            m_loraSlots[static_cast<std::size_t>(i)].weightEditing = false;
            store();
            applySettings();
        });
        connect(slot.weightRestore, &QToolButton::clicked, this, [this, i] {
            const LoraSlot& s = m_loraSlots[static_cast<std::size_t>(i)];
            EnhanceService* service = existingEnhanceService();
            const EnhanceLoraChoice* lora = service != nullptr ? service->lora(s.key) : nullptr;
            s.weight->setValue(lora != nullptr ? lora->weight : 100);
        });
    }
}

EnhancePanel::LoraSettings EnhancePanel::loraSettings() const {
    LoraSettings out;
    for (const LoraSlot& slot : m_loraSlots) {
        out.push_back({slot.key, static_cast<int>(slot.weight->value())});
    }
    return out;
}

QString EnhancePanel::loraKeyText() const {
    QStringList parts;
    for (const QPair<QString, int>& slot : loraSettings()) {
        parts << (slot.first.isEmpty() ? QString() : slot.first + QLatin1Char('@') + QString::number(slot.second));
    }
    return parts.join(QLatin1Char('+'));
}

void EnhancePanel::applyLoraSettings(const LoraSettings& settings) {
    for (int i = 0; i < kLoraSlots; ++i) {
        LoraSlot& slot = m_loraSlots[static_cast<std::size_t>(i)];
        const QPair<QString, int> wanted = i < settings.size() ? settings[i] : QPair<QString, int>();
        slot.key = wanted.first.trimmed();
        const QSignalBlocker quiet(slot.weight);
        slot.weight->setValue(slot.key.isEmpty() ? 100 : qBound(0, wanted.second, kMostLoraWeightPercent));
    }
    fillLoraPickers();
}

void EnhancePanel::setLora(int slotIndex, const QString& key) {
    if (slotIndex < 0 || slotIndex >= kLoraSlots) {
        return;
    }
    LoraSlot& slot = m_loraSlots[static_cast<std::size_t>(slotIndex)];
    slot.key = key.trimmed();
    // (A LoRA chosen is put in at its own weight: its settings file's, else 100.)
    EnhanceService* service = existingEnhanceService();
    const EnhanceLoraChoice* lora = service != nullptr && !slot.key.isEmpty() ? service->lora(slot.key) : nullptr;
    {
        const QSignalBlocker quiet(slot.weight);
        slot.weight->setValue(lora != nullptr ? lora->weight : 100);
    }
    fillLoraPickers();
    store();
    applySettings();
}

void EnhancePanel::fillLoraPickers() {
    EnhanceService* service = existingEnhanceService();
    const QString modelKey = service != nullptr ? service->pickChoice(m_modelKey) : QString();
    const QVector<EnhanceLoraChoice> loras = service != nullptr ? service->loras() : QVector<EnhanceLoraChoice>();
    const int unread = service != nullptr ? static_cast<int>(service->store().unprobedFiles().size()) : 0;
    const QVector<EnhanceRefusedFile> refused =
        service != nullptr ? service->store().refusedLoraFiles() : QVector<EnhanceRefusedFile>();
    m_openLoras->setToolTip(tr("Open the loras folder, where the LoRA lists' LoRAs are: %1\n\nPut a LoRA file in it "
                               "(.safetensors or .gguf) and it is in the lists the next time a list is opened.")
                                .arg(QDir::toNativeSeparators(lorasFolder())));
    for (LoraSlot& slot : m_loraSlots) {
        QList<MenuPickerButton::Item> items;
        slot.keys.clear();
        items.append({tr("None"), true, tr("No LoRA in this slot")});
        slot.keys << QString();
        int chosen = slot.key.isEmpty() ? 0 : -1;
        for (const EnhanceLoraChoice& lora : loras) {
            const EnhanceLoraFit fit = service->loraFit(lora.key, modelKey);
            QStringList tip;
            if (!fit.note.isEmpty()) {
                tip << fit.note;
            }
            if (!lora.triggerWords.isEmpty()) {
                tip << tr("Trigger words, for the prompt: %1").arg(lora.triggerWords);
            }
            if (lora.weight != 100) {
                tip << tr("Its weight: %1").arg(lora.weight);
            }
            if (!lora.note.isEmpty()) {
                tip << lora.note;
            }
            items.append({fit.usable() ? lora.name : tr("%1 (for another model)").arg(lora.name), false,
                          tip.join(QChar(0x0A)), fit.usable()});
            slot.keys << lora.key;
            if (chosen < 0 && PathRules::samePath(lora.key, slot.key)) {
                chosen = static_cast<int>(items.size()) - 1;
            }
        }
        if (chosen < 0) {
            // The LoRA chosen is not in the list: not read yet, or no longer in the folder. Its
            // entry says which; a run leaves it out meanwhile (EnhanceService::lorasFor).
            const bool there = QFileInfo(slot.key).isFile() && unread > 0;
            items.append({there ? tr("%1 (being read…)").arg(QFileInfo(slot.key).completeBaseName())
                                : tr("%1 (not in the loras folder)").arg(QFileInfo(slot.key).completeBaseName()),
                          false,
                          there ? tr("PoseStudio is reading the file; it can be used once it has been read.")
                                : tr("The LoRA %1 is not in the loras folder: a run leaves it out.")
                                      .arg(QDir::toNativeSeparators(slot.key)),
                          false});
            slot.keys << QString();
            chosen = static_cast<int>(items.size()) - 1;
        }
        if (unread > 0) {
            items.append({enhancepanel::readingLine(unread), false,
                          tr("New files in the folders are being looked at; the ones that are LoRAs appear here."),
                          false});
            slot.keys << QString();
        } else if (loras.isEmpty()) {
            items.append({tr("No LoRA in the loras folder"), false,
                          tr("Put a LoRA (.safetensors) made for the chosen model in the AI models folder's loras folder "
                             "(Open LoRAs Folder, below), and it is in this list the next time the list is opened."),
                          false});
            slot.keys << QString();
        }
        if (!refused.isEmpty()) {
            // (What else the loras folder holds — a model put there, a file that is no LoRA — greyed,
            // so a file put in it is never simply missing from the list.)
            items.append({refused.size() == 1 ? tr("1 other file is no LoRA") : tr("%1 other files are no LoRA").arg(refused.size()),
                          false, enhancepanel::listedRefused(refused), false});
            slot.keys << QString();
        }
        slot.picker->setItems(items);
        slot.picker->setCurrentIndex(chosen); // (silent)
    }
    syncLoraControls();
}

void EnhancePanel::syncLoraControls() {
    const bool helper = helperPresent();
    EnhanceService* service = existingEnhanceService();
    const QString modelKey = service != nullptr ? service->pickChoice(m_modelKey) : QString();
    for (LoraSlot& slot : m_loraSlots) {
        const bool chosen = !slot.key.isEmpty();
        slot.caption->setEnabled(helper);
        slot.picker->setEnabled(helper);
        slot.weightCaption->setEnabled(helper && chosen);
        slot.weight->setEnabled(helper && chosen);
        slot.weightRestore->setEnabled(helper && chosen);
        const EnhanceLoraChoice* lora = service != nullptr && chosen ? service->lora(slot.key) : nullptr;
        slot.weightRestore->setToolTip(tr("Back to %1").arg(lora != nullptr ? lora->weight : 100));
        // (The caption says why a LoRA chosen will be left out: made for another model than the one
        // chosen since, or gone from the folder.)
        QString why;
        if (chosen && service != nullptr) {
            const EnhanceLoraFit fit = service->loraFit(slot.key, modelKey);
            if (!fit.usable()) {
                why = tr("Left out of a run: %1").arg(fit.note);
            }
        }
        slot.caption->setToolTip(why.isEmpty() ? slot.picker->toolTip() : why);
    }
}

QString EnhancePanel::lorasFolder() {
    EnhanceService* service = existingEnhanceService();
    return service != nullptr ? service->lorasFolder()
                              : QDir(EnhanceModelStore::defaultModelsFolder())
                                    .filePath(QLatin1String(EnhanceModelStore::kLorasFolderName));
}

void EnhancePanel::findLorasOnline() {
    const QUrl url = lorasPageForModel();
    if (!url.isEmpty()) {
        enhancepanel::openPage("the LoRAs page:", url);
    }
}

void EnhancePanel::openLorasFolder() {
    enhanceService(); // (made if it is not there: the folder is the service's to name)
    enhancepanel::openFolder("the LoRAs folder:", lorasFolder());
}

} // namespace pose
