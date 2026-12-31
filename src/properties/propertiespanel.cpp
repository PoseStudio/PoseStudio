// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file propertiespanel.cpp
 * @brief Implementation of PropertiesPanel. See propertiespanel.h.
 */

#include "propertiespanel.h"

#include "camerapanel.h"
#include "jointpanel.h"
#include "jointtransform.h"
#include "lightspanel.h"
#include "objectpanel.h"
#include "propertyrows.h"
#include "sceneicons.h"
#include "scenelight.h"
#include "sceneoutline.h"
#include "viewportwidget.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace pose {

namespace {

/// A page of words alone, styled as the tabs are (the hint lines' grey).
QWidget* notePage(const QString& text, QLabel** label = nullptr) {
    auto* page = new QWidget;
    page->setProperty("propertyTab", true);
    auto* column = new QVBoxLayout(page);
    column->setContentsMargins(12, 12, 12, 12);
    auto* note = new QLabel(text);
    propertyrows::styleHint(note);
    note->setWordWrap(true);
    column->addWidget(note);
    column->addStretch(1);
    if (label) {
        *label = note;
    }
    return page;
}

bool isModelKind(OutlineKind kind) {
    return kind == OutlineKind::Figure || kind == OutlineKind::Object || kind == OutlineKind::Splat ||
           kind == OutlineKind::Hair || kind == OutlineKind::Null;
}

QString lightKindName(int detail) {
    switch (static_cast<LightKind>(detail)) {
    case LightKind::Spot:
        return PropertiesPanel::tr("Spot Light");
    case LightKind::Area:
        return PropertiesPanel::tr("Area Light");
    case LightKind::Sun:
        return PropertiesPanel::tr("Sun");
    case LightKind::Point:
    default:
        return PropertiesPanel::tr("Point Light");
    }
}

} // namespace

PropertiesPanel::PropertiesPanel(ViewportWidget* viewport, QWidget* parent) : QWidget(parent), m_viewport(viewport) {
    setObjectName(QStringLiteral("PropertiesPanel"));
    setProperty("propertyTab", true);
    setProperty("testId", QStringLiteral("properties.panel"));
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    // The heading: what is selected.
    m_heading = new QWidget;
    m_heading->setObjectName(QStringLiteral("PropertiesHeader"));
    m_heading->setProperty("propertyTab", true);
    auto* headingRow = new QHBoxLayout(m_heading);
    headingRow->setContentsMargins(12, 10, 12, 2);
    headingRow->setSpacing(8);
    m_icon = new QLabel;
    m_icon->setFixedSize(18, 18);
    headingRow->addWidget(m_icon, 0, Qt::AlignVCenter);
    auto* words = new QVBoxLayout;
    words->setSpacing(0);
    m_name = new QLabel;
    m_name->setObjectName(QStringLiteral("PropertiesName"));
    m_name->setProperty("testId", QStringLiteral("properties.name"));
    m_kind = new QLabel;
    m_kind->setObjectName(QStringLiteral("PropertiesKind"));
    words->addWidget(m_name);
    words->addWidget(m_kind);
    headingRow->addLayout(words, 1);
    outer->addWidget(m_heading);

    m_pages = new QStackedWidget;
    m_pages->addWidget(notePage(tr("Nothing is selected.\n\nClick a figure, an object, a light's or a camera's marker in the "
                                   "viewport, or a row of the Scene panel, to see its properties here. The Create menu makes "
                                   "primitives, nulls, cameras and lights.")));
    m_pages->addWidget(new ObjectPanel(viewport));
    m_pages->addWidget(notePage(QString(), &m_hairNote));
    m_pages->addWidget(new LightsPanel(viewport));
    m_pages->addWidget(new CameraPanel(viewport));
    m_pages->addWidget(new JointPanel(viewport));
    outer->addWidget(m_pages, 1);

    if (m_viewport) {
        connect(m_viewport, &ViewportWidget::sceneOutlineChanged, this, &PropertiesPanel::refresh);
        connect(m_viewport, &ViewportWidget::jointTransformChanged, this, &PropertiesPanel::refreshJointName);
    }
    refresh();
}

void PropertiesPanel::refresh() {
    const OutlineView      view = m_viewport ? m_viewport->outlineView() : OutlineView{};
    const OutlineSelection& selection = view.selection;
    Page                   page = None;
    const OutlineItem*     item = nullptr;
    if (selection.valid) {
        for (const OutlineItem& candidate : view.items) {
            if (candidate.id != selection.id) {
                continue;
            }
            // A bone row is its figure's: the figure's item names it.
            const bool same = selection.kind == OutlineKind::Bone ? candidate.kind == OutlineKind::Figure
                              : isModelKind(selection.kind)       ? isModelKind(candidate.kind)
                                                                  : candidate.kind == selection.kind;
            if (same) {
                item = &candidate;
                break;
            }
        }
        switch (selection.kind) {
        case OutlineKind::Light:
            page = Light;
            break;
        case OutlineKind::Camera:
            page = Camera;
            break;
        case OutlineKind::Hair:
            page = Hair;
            break;
        case OutlineKind::Bone:
            page = Joint; // (one of her joints: its dials in place of her page)
            break;
        case OutlineKind::Figure:
        case OutlineKind::Object:
        case OutlineKind::Splat:
        case OutlineKind::Null:
            page = Object;
            break;
        case OutlineKind::Collection:
        default:
            page = None;
            break;
        }
    }
    if (page == None || !item) {
        page = None;
        m_heading->hide();
    } else {
        // (A joint's heading is drawn as a bone's: its name is the joint's, and her name its kind.)
        const OutlineKind kind = page == Joint ? OutlineKind::Bone : item->kind;
        QPixmap           pixmap(36, 36);
        pixmap.setDevicePixelRatio(2.0);
        pixmap.fill(Qt::transparent);
        {
            QPainter painter(&pixmap);
            painter.setRenderHint(QPainter::Antialiasing);
            sceneicons::paintKind(painter, QRectF(1, 1, 16, 16), kind, item->detail, sceneicons::kindColor(kind));
        }
        m_icon->setPixmap(pixmap);
        m_name->setText(QString::fromStdString(item->name));
        QString what;
        switch (kind) {
        case OutlineKind::Figure:
            what = tr("Figure");
            break;
        case OutlineKind::Splat:
            what = tr("Gaussian Splat Scene");
            break;
        case OutlineKind::Hair:
            what = tr("Hair");
            break;
        case OutlineKind::Light:
            what = lightKindName(item->detail);
            break;
        case OutlineKind::Camera:
            what = item->active ? tr("Camera (looked through)") : tr("Camera");
            break;
        case OutlineKind::Null:
            what = tr("Null");
            break;
        case OutlineKind::Bone:
            what = tr("Joint of %1").arg(QString::fromStdString(item->name));
            break;
        case OutlineKind::Object:
        default:
            what = tr("Object");
            break;
        }
        m_kind->setText(what);
        m_heading->show();
        if (page == Hair) {
            QString figure;
            for (const OutlineItem& candidate : view.items) {
                if (candidate.kind == OutlineKind::Figure && candidate.id == item->parentModel) {
                    figure = QString::fromStdString(candidate.name);
                }
            }
            m_hairNote->setText(
                (figure.isEmpty() ? tr("This hair is fitted onto a figure.") : tr("This hair is fitted onto %1.").arg(figure)) +
                QStringLiteral("\n\n") +
                tr("It moves with her: it has no place or size of its own. Its materials are on the Materials tab, and how "
                   "it hangs and sways is set on the Soft Body Physics tab (Hair)."));
        }
    }
    m_page = page;
    m_pages->setCurrentIndex(page);
    setProperty("testValue", static_cast<int>(page));
    refreshJointName();
}

void PropertiesPanel::refreshJointName() {
    if (m_page != Joint || !m_viewport) {
        return;
    }
    // With a Shift+click selection the dials turn every joint of it: the name says so.
    const JointTransform state = m_viewport->jointTransform();
    const QString        name = QString::fromStdString(state.name);
    m_name->setText(!state.valid            ? tr("Joint")
                    : state.groupCount == 1 ? tr("%1 + 1 more joint").arg(name)
                    : state.groupCount > 1 ? tr("%1 + %2 more joints").arg(name).arg(state.groupCount)
                                           : name);
}

} // namespace pose
