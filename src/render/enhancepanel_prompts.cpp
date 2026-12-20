// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file enhancepanel_prompts.cpp
 * @brief The AI Enhance tab's PROMPT group: the prompt and negative prompt boxes, the model's own
 *        prompts they show until they are changed, and the prompts the user has saved. See
 *        enhancepanel.h.
 *
 * THREE THINGS ARE KEPT APART: what a box HOLDS (typed or not), the SETTING the pass runs with
 * (m_promptSetting, "" = the model's own; m_negativeOwn / m_negativeSetting) and the model's own
 * prompt as it was last put in a box (m_promptDefaultShown: how a box that still shows it is
 * recognised when another model is chosen). A box becomes the setting when it is TAKEN
 * (takeBoxPrompt: Render AI, a pick from the saved list, Reset, the window closing) — typing
 * alone changes no setting, and runs nothing.
 *
 * THE SAVED PROMPTS are stored as one JSON array (PREF_RENDER_ENHANCE_SAVED_PROMPTS): objects of
 * `name`, `prompt` and — where the prompt was saved with them — `negative` and `loras`.
 */

#include "enhancepanel.h"

#include "constants.h"
#include "enhanceservice.h"
#include "menupickerbutton.h"
#include "preferencesmanager.h"

#include <QAction>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>

#include <algorithm>

namespace pose {

QString EnhancePanel::defaultPrompt() const {
    return defaultPromptOf(m_modelKey);
}

QString EnhancePanel::defaultPromptOf(const QString& modelKey) const {
    const EnhanceModelChoice* choice = modelChoice(modelKey);
    return choice != nullptr ? choice->recipe.prompt.trimmed() : QString();
}

QString EnhancePanel::defaultNegative() const {
    const EnhanceModelChoice* choice = chosenModel();
    return choice != nullptr ? choice->recipe.negative.trimmed() : QString();
}

void EnhancePanel::setNegativeText(const QString& text) {
    m_settingPrompt = true;
    m_negative->setPlainText(text);
    m_settingPrompt = false;
    syncPromptControls();
}

bool EnhancePanel::promptsAtDefault() const {
    const QString box = m_prompt->toPlainText().trimmed();
    return (box.isEmpty() || box == defaultPrompt()) && m_negative->toPlainText().trimmed() == defaultNegative();
}

QString EnhancePanel::boxPromptSetting() const {
    const QString text = m_prompt->toPlainText().trimmed();
    return text == defaultPrompt() ? QString() : text;
}

void EnhancePanel::setPromptText(const QString& text) {
    m_settingPrompt = true;
    m_prompt->setPlainText(text);
    m_settingPrompt = false;
    syncPromptControls();
}

void EnhancePanel::followDefaultPrompt() {
    // (Each model has its own prompts — an editing model is given an instruction, a model that
    // redraws from noise a description of the picture — so boxes showing the model's own follow
    // the model; a prompt of the user's own stays as it is.)
    const QString ownNegative = defaultNegative();
    const QString negativeBox = m_negative->toPlainText().trimmed();
    if (m_negativeOwn && (negativeBox.isEmpty() || negativeBox == m_negativeDefaultShown.trimmed())) {
        m_negativeDefaultShown = ownNegative;
        setNegativeText(ownNegative);
    }
    m_negativeDefaultShown = ownNegative;
    const QString own = defaultPrompt();
    const QString box = m_prompt->toPlainText().trimmed();
    if (m_promptSetting.isEmpty() && (box.isEmpty() || box == m_promptDefaultShown.trimmed())) {
        m_promptDefaultShown = own;
        setPromptText(own);
        return;
    }
    m_promptDefaultShown = own;
    syncPromptControls();
}

int EnhancePanel::savedPromptInBox() const {
    const QString box = m_prompt->toPlainText().trimmed();
    const QString negative = m_negative->toPlainText().trimmed();
    // (Two saved prompts may hold the same text — one saved again under another name: the one that
    // was picked, or saved last, is the one in the box, and the first by name only otherwise.)
    int first = -1;
    for (int i = 0; i < m_savedPrompts.size(); ++i) {
        if (m_savedPrompts[i].prompt == box && (!m_savedPrompts[i].hasNegative || m_savedPrompts[i].negative == negative)) {
            if (m_savedPrompts[i].name == m_pickedPrompt) {
                return i;
            }
            first = first < 0 ? i : first;
        }
    }
    return first;
}

void EnhancePanel::fillPromptPicker() {
    QList<MenuPickerButton::Item> items;
    items.append({tr("Model's Own"), !m_savedPrompts.isEmpty(),
                  tr("The chosen model's own prompt and negative prompt: each model has its own")});
    for (const SavedPrompt& saved : std::as_const(m_savedPrompts)) {
        const QString shown = saved.prompt.size() > 300 ? saved.prompt.left(300) + QStringLiteral("…") : saved.prompt;
        items.append({saved.name, false, shown});
    }
    m_promptPicker->setItems(items);
    syncPromptControls();
}

void EnhancePanel::syncPromptControls() {
    const QString box = m_prompt->toPlainText().trimmed();
    const bool    atDefault = promptsAtDefault();
    const int     saved = savedPromptInBox();
    // The picker's caption says what is in the boxes: the model's own, a saved prompt, or neither.
    if (atDefault) {
        m_promptPicker->setCurrentIndex(0);
    } else if (saved >= 0) {
        m_promptPicker->setCurrentIndex(saved + 1);
    } else {
        m_promptPicker->setDetachedCaption(tr("Edited"));
    }
    const bool on = m_prompt->isEnabled();
    m_resetPrompt->setEnabled(on && !atDefault);
    m_savePromptAction->setEnabled(!box.isEmpty());
    m_deletePromptAction->setEnabled(saved >= 0);
}

void EnhancePanel::takeBoxPrompt() {
    m_promptSetting = boxPromptSetting();
    if (m_promptSetting.isEmpty()) {
        setPromptText(defaultPrompt()); // (an emptied box is the model's own)
    }
    // (The negative box: the model's own while it holds it; anything else — empty included, which
    // is no negative prompt — is the user's.)
    const QString negative = m_negative->toPlainText().trimmed();
    m_negativeOwn = negative == defaultNegative();
    m_negativeSetting = m_negativeOwn ? QString() : negative;
    store();
    applySettings();
    syncPromptControls();
}

void EnhancePanel::resetPrompt() {
    setPromptText(defaultPrompt());
    setNegativeText(defaultNegative());
    takeBoxPrompt();
}

void EnhancePanel::loadSavedPrompts() {
    m_savedPrompts.clear();
    const QByteArray json =
        PreferencesManager::instance().getValue(Constants::PREF_RENDER_ENHANCE_SAVED_PROMPTS).toString().toUtf8();
    const QJsonArray array = QJsonDocument::fromJson(json).array();
    for (const QJsonValue& value : array) {
        const QJsonObject o = value.toObject();
        const QString name = o.value(QStringLiteral("name")).toString().trimmed();
        const QString prompt = o.value(QStringLiteral("prompt")).toString().trimmed();
        if (!name.isEmpty() && !prompt.isEmpty()) {
            const QJsonValue negative = o.value(QStringLiteral("negative"));
            SavedPrompt saved{name, prompt, negative.toString().trimmed(), negative.isString()};
            const QJsonValue loras = o.value(QStringLiteral("loras"));
            if (loras.isArray()) {
                saved.hasLoras = true;
                saved.loras = lorasFromJson(loras.toArray());
            }
            m_savedPrompts.push_back(saved);
        }
    }
    std::sort(m_savedPrompts.begin(), m_savedPrompts.end(), [](const SavedPrompt& a, const SavedPrompt& b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
}

void EnhancePanel::storeSavedPrompts() {
    QJsonArray array;
    for (const SavedPrompt& saved : std::as_const(m_savedPrompts)) {
        QJsonObject o;
        o.insert(QStringLiteral("name"), saved.name);
        o.insert(QStringLiteral("prompt"), saved.prompt);
        if (saved.hasNegative) {
            o.insert(QStringLiteral("negative"), saved.negative);
        }
        if (saved.hasLoras) {
            o.insert(QStringLiteral("loras"), lorasToJson(saved.loras));
        }
        array.append(o);
    }
    PreferencesManager::instance().setValue(Constants::PREF_RENDER_ENHANCE_SAVED_PROMPTS,
                                            QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact)));
}

void EnhancePanel::askSavePrompt() {
    const int current = savedPromptInBox();
    bool      ok = false;
    const QString name = QInputDialog::getText(this, tr("Save Prompt"), tr("Save the prompt as:"), QLineEdit::Normal,
                                               current >= 0 ? m_savedPrompts[current].name : QString(), &ok)
                             .trimmed();
    if (!ok || name.isEmpty()) {
        return;
    }
    const QString box = m_prompt->toPlainText().trimmed();
    const QString negative = m_negative->toPlainText().trimmed();
    for (const SavedPrompt& saved : std::as_const(m_savedPrompts)) {
        if (saved.name.compare(name, Qt::CaseInsensitive) == 0 && (saved.prompt != box || saved.negative != negative)
            && QMessageBox::question(this, tr("Save Prompt"),
                                     tr("A prompt named \"%1\" is saved already. Replace it?").arg(saved.name))
                   != QMessageBox::Yes) {
            return;
        }
    }
    savePromptAs(name);
}

void EnhancePanel::savePromptAs(const QString& name) {
    const QString trimmed = name.trimmed();
    const QString prompt = m_prompt->toPlainText().trimmed();
    const QString negative = m_negative->toPlainText().trimmed();
    if (trimmed.isEmpty() || prompt.isEmpty()) {
        return;
    }
    bool replaced = false;
    for (SavedPrompt& saved : m_savedPrompts) {
        if (saved.name.compare(trimmed, Qt::CaseInsensitive) == 0) {
            saved.name = trimmed;
            saved.prompt = prompt;
            saved.negative = negative;
            saved.hasNegative = true;
            saved.loras = loraSettings();
            saved.hasLoras = true;
            replaced = true;
        }
    }
    if (!replaced) {
        m_savedPrompts.push_back({trimmed, prompt, negative, true, loraSettings(), true});
    }
    std::sort(m_savedPrompts.begin(), m_savedPrompts.end(), [](const SavedPrompt& a, const SavedPrompt& b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    m_pickedPrompt = trimmed;
    storeSavedPrompts();
    fillPromptPicker();
}

void EnhancePanel::askDeletePrompt() {
    const int current = savedPromptInBox();
    if (current < 0) {
        return;
    }
    const QString name = m_savedPrompts[current].name;
    if (QMessageBox::question(this, tr("Delete Saved Prompt"), tr("Delete the saved prompt \"%1\"?").arg(name))
        == QMessageBox::Yes) {
        deletePrompt(name);
    }
}

void EnhancePanel::deletePrompt(const QString& name) {
    const auto gone = std::remove_if(m_savedPrompts.begin(), m_savedPrompts.end(), [&](const SavedPrompt& saved) {
        return saved.name.compare(name.trimmed(), Qt::CaseInsensitive) == 0;
    });
    if (gone == m_savedPrompts.end()) {
        return;
    }
    m_savedPrompts.erase(gone, m_savedPrompts.end());
    storeSavedPrompts();
    fillPromptPicker();
}

} // namespace pose
