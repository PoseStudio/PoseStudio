// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file viewportwidget_testhooks.cpp
 * @brief ViewportWidget's side of the scripted in-app test (POSESTUDIO_IK_SCRIPT): the commands
 *        that reach OUTSIDE the viewport, to the application's widgets and its main window.
 *
 * The script runner lives on VulkanWindow (vulkanwindow_script.cpp), which knows nothing of the
 * widgets around it; what a script asks of them arrives here as the window's signals: `uishot`
 * (a picture of the widgets), `ui` (one widget driven through its own slot, and read back),
 * `app` (input as it arrives at the application with the viewport not focused) and `windowsize`.
 * A translation unit of its own so that the facade's file stays free of the widget classes a
 * test drives. The hooks are connected only when a script runs (nothing else emits the signals).
 */

#include "viewportwidget.h"

#include "dragnumberbox.h"
#include "menupickerbutton.h"
#include "viewportstrip.h"
#include "vulkanwindow.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QHelpEvent>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCoreApplication>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QTabWidget>
#include <QToolTip>
#include <QWindow>

#include <algorithm>
#include <cmath>

namespace pose {

void ViewportWidget::connectScriptHooks() {
    connect(m_window, &VulkanWindow::scriptWindowSizeRequested, this, &ViewportWidget::scriptResizeWindow);
    connect(m_window, &VulkanWindow::uiShotRequested, this, &ViewportWidget::scriptUiShot);
    connect(m_window, &VulkanWindow::uiActionRequested, this, &ViewportWidget::scriptUiAction);
    // (Direct: the runner reads the answer when its emit returns.)
    connect(m_window, &VulkanWindow::uiQueryRequested, this, &ViewportWidget::scriptUiQuery, Qt::DirectConnection);
    connect(m_window, &VulkanWindow::appInputRequested, this, &ViewportWidget::scriptAppInput);
}

/// The scripted test's `windowsize`: the main window takes that size (logical pixels), as when
/// the user resizes it — out of a maximized or full-screen state first, which would ignore it.
void ViewportWidget::scriptResizeWindow(int width, int height) {
    if (QWidget* top = window()) {
        if (top->isMaximized() || top->isFullScreen()) {
            top->showNormal();
        }
        top->resize(width, height);
    }
}

/// The scripted test's `uishot`: the main window's widgets as a picture (the panels beside the
/// viewport; the native viewport itself is not in a widget grab — `shot` reads that off the GPU),
/// and the floating strip, a window of its own, beside it as <name>_strip.png (its badge).
void ViewportWidget::scriptUiShot(const QString& path) {
    // The picture of the widgets AS LAID OUT: a tab that has just rebuilt or unfolded part of
    // itself (a section opening for the zone clicked a line earlier, an overlay's card) has
    // only POSTED its layout request — grabbed now it is drawn at its stale, squeezed
    // geometry. (Twice: a layout pass can post the next one up the hierarchy.)
    QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    if (QWidget* top = window()) {
        top->grab().save(path);
        // ... and an open DIALOG (the Preferences dialog a script opened with `prefs`), a
        // window of its own, beside it as <name>_dialog.png.
        if (QWidget* dialog = QApplication::activeModalWidget(); dialog != nullptr && dialog != top) {
            QString dialogPath = path;
            dialogPath.replace(QStringLiteral(".png"), QStringLiteral("_dialog.png"));
            dialog->grab().save(dialogPath);
        }
        // ... and the Render window, a window of its own too, as <name>_render.png.
        if (QWidget* render = top->findChild<QWidget*>(QStringLiteral("RenderWindow")); render != nullptr && render->isVisible()) {
            QString renderPath = path;
            renderPath.replace(QStringLiteral(".png"), QStringLiteral("_render.png"));
            render->grab().save(renderPath);
        }
        // ... and every widget that asks for a picture of its own with the dynamic property
        // `uishot` (its value the picture's suffix: <name>_<suffix>.png) — a MENU, which is no
        // part of the window's grab and is drawn here without being popped up, filled first
        // as opening it fills it (the Environment tab's HDRI menu, rebuilt at every open).
        // (The tagged ones are found FIRST: filling a menu deletes the widgets it held, which
        // a list of all the window's widgets taken beforehand would still name.)
        QList<QWidget*>       tagged;
        const QList<QWidget*> widgets = top->findChildren<QWidget*>();
        for (QWidget* widget : widgets) {
            if (!widget->property("uishot").toString().isEmpty()) {
                tagged.append(widget);
            }
        }
        for (QWidget* widget : std::as_const(tagged)) {
            const QString suffix = widget->property("uishot").toString();
            if (auto* menu = qobject_cast<QMenu*>(widget)) {
                emit menu->aboutToShow();
            }
            widget->ensurePolished();
            widget->adjustSize();
            QString ownPath = path;
            ownPath.replace(QStringLiteral(".png"), QLatin1Char('_') + suffix + QStringLiteral(".png"));
            widget->grab().save(ownPath);
        }
    }
    // ... and a TOOLTIP that is up (`ui tooltip`), a window of its own, as <name>_tooltip.png —
    // then put away, or it would stay up into the script's next pictures.
    const QList<QWidget*> tops = QApplication::topLevelWidgets();
    for (QWidget* tip : tops) {
        if (tip->inherits("QTipLabel") && tip->isVisible()) {
            QString tipPath = path;
            tipPath.replace(QStringLiteral(".png"), QStringLiteral("_tooltip.png"));
            tip->grab().save(tipPath);
            QToolTip::hideText();
            break;
        }
    }
    if (m_strip) {
        QString stripPath = path;
        stripPath.replace(QStringLiteral(".png"), QStringLiteral("_strip.png"));
        m_strip->grab().save(stripPath);
    }
}

/// The scripted test's `ui`: a widget of the application, addressed by its `testId` dynamic
/// property, driven through its own slot (a click, a scrub value, a check, a picker entry)
/// and read back — how a script checks that a panel's CONTROLS do what its commands do.
/// findTestWidget is the address: the @p index-th widget (in creation order) carrying that id.
QWidget* ViewportWidget::findTestWidget(const QString& id, int index) const {
    QWidget* top = window();
    if (top == nullptr || index < 0) {
        return nullptr;
    }
    int seen = 0;
    const QList<QWidget*> all = top->findChildren<QWidget*>();
    for (QWidget* widget : all) {
        if (widget->property("testId").toString() == id && seen++ == index) {
            return widget;
        }
    }
    return nullptr;
}

namespace {
/// THE TOOLTIP a widget shows when the pointer rests on it: the ToolTip event a resting pointer
/// makes, sent to the widget's middle through the application's event filters (as a real one
/// goes), and the tooltip window that is then shown — Qt's own, a top-level QTipLabel — or none.
QLabel* showToolTipOf(QWidget* target) {
    const QPoint middle = target->rect().center();
    QHelpEvent help(QEvent::ToolTip, middle, target->mapToGlobal(middle));
    QApplication::sendEvent(target, &help);
    const QList<QWidget*> tops = QApplication::topLevelWidgets();
    for (QWidget* top : tops) {
        if (top->inherits("QTipLabel") && top->isVisible()) {
            return qobject_cast<QLabel*>(top);
        }
    }
    return nullptr;
}
} // namespace

/// `ui <verb> <id> <n> ...`: the widget driven (see VulkanWindow::uiActionRequested for the verbs).
/// What it could NOT do goes back to the runner (VulkanWindow::scriptUiProblem), which prints it
/// in the run's log: a widget that is not there, one of another kind than the verb drives, a
/// slot or an entry it does not have and a verb there is none of FAIL the run — the script's
/// line did nothing, and it used to pass without a word; a DISABLED widget is said and left
/// alone (a script may be showing that it is disabled: `uienabled.` asserts it).
void ViewportWidget::scriptUiAction(const QString& verb, const QString& id, int index, double value, const QString& text) {
    const QString which = QStringLiteral("'%1' #%2").arg(id).arg(index);
    const auto    failed = [this](const QString& why) { m_window->scriptUiProblem(why, /*failure=*/true); };
    QWidget*      target = findTestWidget(id, index);
    if (target == nullptr) {
        failed(QStringLiteral("no widget %1").arg(which));
        return;
    }
    // A widget of another kind than the verb drives.
    const auto wrongKind = [&](const char* wanted) { failed(QStringLiteral("%1 is no %2").arg(which, QLatin1String(wanted))); };
    // Whether the widget can be driven at all: a disabled one is left alone, and said.
    const auto usable = [&]() {
        if (!target->isEnabled()) {
            m_window->scriptUiProblem(QStringLiteral("%1 is disabled: left as it is").arg(which), /*failure=*/false);
            return false;
        }
        return true;
    };
    if (verb == QLatin1String("tooltip")) {
        // The pointer resting on the widget (a disabled one too: its tooltip says why): its
        // tooltip shown, and kept for `uishot` (<name>_tooltip.png).
        if (showToolTipOf(target) == nullptr) {
            failed(QStringLiteral("%1 showed no tooltip").arg(which));
        }
    } else if (verb == QLatin1String("click")) {
        if (auto* button = qobject_cast<QAbstractButton*>(target); button == nullptr) {
            wrongKind("button");
        } else if (usable()) {
            button->click();
        }
    } else if (verb == QLatin1String("set")) {
        if (auto* box = qobject_cast<DragNumberBox*>(target); box == nullptr) {
            wrongKind("scrub field");
        } else if (usable()) {
            box->setValue(value);
        }
    } else if (verb == QLatin1String("check")) {
        if (auto* box = qobject_cast<QCheckBox*>(target); box == nullptr) {
            wrongKind("checkbox");
        } else if (usable()) {
            box->setChecked(value >= 0.5);
        }
    } else if (verb == QLatin1String("call") || verb == QLatin1String("post")) {
        // One of the widget's own slots / invokables — what a context menu's entry runs (a
        // menu's exec() cannot be driven from here): "<method> [int]", or "<method> <text…>"
        // for a slot taking a QString (what is not a whole number is text: the rest of the line,
        // a saved prompt's name); "<method>" alone is a slot taking nothing, else one taking 0. `post` runs it from the event loop instead of here and now:
        // for a slot that opens a MODAL dialog, whose exec() would otherwise hold the script that
        // is to look at it.
        const QStringList part = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        const auto        how = verb == QLatin1String("post") ? Qt::QueuedConnection : Qt::DirectConnection;
        bool              whole = part.size() <= 1;
        const int         number = part.size() > 1 ? part[1].toInt(&whole) : 0;
        if (part.isEmpty()) {
            failed(QStringLiteral("%1: no slot was named").arg(verb));
        } else if (part.size() == 1 && QMetaObject::invokeMethod(target, part[0].toLatin1().constData(), how)) {
            // (a slot taking nothing: done)
        } else if (whole) {
            if (!QMetaObject::invokeMethod(target, part[0].toLatin1().constData(), how, Q_ARG(int, number))) {
                failed(QStringLiteral("%1 has no slot %2(int)").arg(which, part[0]));
            }
        } else {
            const QString argument = text.section(QLatin1Char(' '), 1, -1, QString::SectionSkipEmpty);
            if (!QMetaObject::invokeMethod(target, part[0].toLatin1().constData(), how, Q_ARG(QString, argument))) {
                failed(QStringLiteral("%1 has no slot %2(QString)").arg(which, part[0]));
            }
        }
    } else if (verb == QLatin1String("type")) {
        if (auto* edit = qobject_cast<QLineEdit*>(target)) {
            if (usable()) {
                edit->setText(text);
            }
        } else if (auto* box = qobject_cast<QPlainTextEdit*>(target)) {
            if (usable()) {
                box->setPlainText(text); // (a text box: the Render window's prompt)
            }
        } else {
            wrongKind("line edit or text box");
        }
    } else if (verb == QLatin1String("key")) {
        // A KEY to the widget itself, through its event filters: "enter" or "esc" (an inline
        // editor's commit and cancel), or any key as a shortcut is written — "F", "1", "Ctrl+Z",
        // "Ctrl+C", "F12" — pressed and let go; with a second word "down" or "up", only that half
        // (a key that is HELD: the Render window's C).
        const QStringList words = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        const QString     name = words.value(0);
        const QString     half = words.value(1).toLower();
        QKeyCombination   combination(Qt::Key_unknown);
        if (name.compare(QLatin1String("esc"), Qt::CaseInsensitive) == 0) {
            combination = QKeyCombination(Qt::Key_Escape);
        } else if (name.compare(QLatin1String("enter"), Qt::CaseInsensitive) == 0) {
            combination = QKeyCombination(Qt::Key_Return);
        } else if (const QKeySequence sequence = QKeySequence::fromString(name, QKeySequence::PortableText); sequence.count() == 1) {
            combination = sequence[0];
        }
        if (combination.key() == Qt::Key_unknown || (!half.isEmpty() && half != QLatin1String("down") && half != QLatin1String("up"))) {
            failed(QStringLiteral("key: '%1' is no key (enter, esc, or a key as a shortcut is written, then down or up)").arg(text));
        } else {
            if (half != QLatin1String("up")) {
                QKeyEvent press(QEvent::KeyPress, combination.key(), combination.keyboardModifiers());
                QCoreApplication::sendEvent(target, &press);
            }
            if (half.isEmpty() || half == QLatin1String("up")) {
                QKeyEvent release(QEvent::KeyRelease, combination.key(), combination.keyboardModifiers());
                QCoreApplication::sendEvent(target, &release);
            }
        }
    } else if (verb == QLatin1String("scrub")) {
        // A SCRUB of a field: a left press at its middle, mouse moves to @p value PERCENT OF ITS
        // WIDTH to the right of it (negative: left) and a release — with Shift held when the
        // text says so — sent to the widget itself, through its own mouse handlers (the snap to
        // the step, the fine scrub, the edit bracket). "<% of the width> [shift] [back]". A share
        // of the width, not pixels: a box sweeps its range across its width, so the value a scrub
        // lands on is the same however wide the panel happens to be. With "back" the drag goes
        // out and HOME AGAIN before the release — one gesture that ends where it began (what a
        // row must survive unchanged: the Materials tab's Roughness row and its two lobes).
        if (usable()) {
            const bool                  shift = text.contains(QLatin1String("shift"), Qt::CaseInsensitive);
            const bool                  back = text.contains(QLatin1String("back"), Qt::CaseInsensitive);
            const Qt::KeyboardModifiers mods = shift ? Qt::ShiftModifier : Qt::NoModifier;
            const QPointF               at(target->width() * 0.5, target->height() * 0.5);
            const double                dx = value / 100.0 * std::max(1, target->width());
            const auto send = [target, mods](QEvent::Type type, const QPointF& where, Qt::MouseButton button, Qt::MouseButtons held) {
                QMouseEvent e(type, where, target->mapToGlobal(where), button, held, mods);
                QCoreApplication::sendEvent(target, &e);
            };
            send(QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton);
            const int steps = std::max(1, static_cast<int>(std::ceil(std::abs(dx) / 4.0)));
            for (int k = 1; k <= steps; ++k) {
                send(QEvent::MouseMove, at + QPointF(dx * k / steps, 0.0), Qt::NoButton, Qt::LeftButton);
            }
            if (back) {
                for (int k = steps - 1; k >= 0; --k) {
                    send(QEvent::MouseMove, at + QPointF(dx * k / steps, 0.0), Qt::NoButton, Qt::LeftButton);
                }
            }
            send(QEvent::MouseButtonRelease, at + QPointF(back ? 0.0 : dx, 0.0), Qt::LeftButton, Qt::NoButton);
        }
    } else if (verb == QLatin1String("row")) {
        // A CLICK ON A ROW of a list — the widget's own, or the list inside it (the Materials
        // tab's material list): "<row> [shift] [ctrl]", the row as listed, a left press and a
        // release with those keys held, sent to the list's viewport through its own mouse
        // handlers (Qt's Ctrl toggle, the list's own Shift run). On the row's left part, away
        // from an eye at its right end.
        auto* view = qobject_cast<QAbstractItemView*>(target);
        if (view == nullptr) {
            view = target->findChild<QAbstractItemView*>();
        }
        if (view == nullptr || view->model() == nullptr) {
            wrongKind("list");
        } else if (usable()) {
            const QModelIndex row = view->model()->index(static_cast<int>(value), 0, view->rootIndex());
            if (!row.isValid()) {
                failed(QStringLiteral("%1 has no row %2").arg(which).arg(static_cast<int>(value)));
            } else {
                view->scrollTo(row);
                const QRect           rect = view->visualRect(row);
                const QPointF         at(rect.left() + std::min(24, rect.width() / 3), rect.center().y());
                Qt::KeyboardModifiers mods = Qt::NoModifier;
                if (text.contains(QLatin1String("shift"), Qt::CaseInsensitive)) {
                    mods |= Qt::ShiftModifier;
                }
                if (text.contains(QLatin1String("ctrl"), Qt::CaseInsensitive)) {
                    mods |= Qt::ControlModifier;
                }
                QWidget* port = view->viewport();
                QMouseEvent press(QEvent::MouseButtonPress, at, port->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, mods);
                QCoreApplication::sendEvent(port, &press);
                QMouseEvent release(QEvent::MouseButtonRelease, at, port->mapToGlobal(at), Qt::LeftButton, Qt::NoButton, mods);
                QCoreApplication::sendEvent(port, &release);
            }
        }
    } else if (verb == QLatin1String("pick")) {
        if (auto* tabs = qobject_cast<QTabWidget*>(target)) {
            // (A tab widget: its tab <k> brought to the front, as a click on the tab does — the
            // Render window's Render / AI Enhance / Cartoon.)
            if (static_cast<int>(value) < 0 || static_cast<int>(value) >= tabs->count()) {
                failed(QStringLiteral("%1 has no tab %2").arg(which).arg(static_cast<int>(value)));
            } else {
                tabs->setCurrentIndex(static_cast<int>(value));
            }
        } else if (auto* picker = qobject_cast<MenuPickerButton*>(target); picker == nullptr) {
            wrongKind("picker");
        } else if (usable()) {
            int  entry = 0;
            bool picked = false;
            for (QAction* action : picker->pickerMenu()->actions()) {
                if (!action->isSeparator() && entry++ == static_cast<int>(value)) {
                    action->trigger();
                    picked = true;
                    break;
                }
            }
            if (!picked) {
                failed(QStringLiteral("%1 has no entry %2").arg(which).arg(static_cast<int>(value)));
            }
        }
    } else {
        failed(QStringLiteral("unknown verb '%1'").arg(verb));
    }
}

/// The `uicount.` / `uivalue.` / `uienabled.` / `uivisible.` metrics: the widget read back.
void ViewportWidget::scriptUiQuery(const QString& what, const QString& id, int index, double* value, bool* ok) {
    if (what == QLatin1String("count")) {
        int count = 0;
        if (QWidget* top = window()) {
            const QList<QWidget*> all = top->findChildren<QWidget*>();
            for (QWidget* widget : all) {
                count += widget->property("testId").toString() == id ? 1 : 0;
            }
        }
        *value = count;
        *ok = true;
        return;
    }
    QWidget* target = findTestWidget(id, index);
    if (target == nullptr) {
        *ok = false;
        return;
    }
    *ok = true;
    if (what == QLatin1String("tipwidth") || what == QLatin1String("tiplines")) {
        // (The tooltip the widget shows: its window's width in pixels, or its lines; 0 for none.)
        const QLabel* tip = showToolTipOf(target);
        *value = tip == nullptr ? 0.0
                 : what == QLatin1String("tipwidth") ? static_cast<double>(tip->width())
                                                     : static_cast<double>(tip->text().count(QLatin1Char('\n')) + 1);
        return;
    }
    if (what == QLatin1String("enabled")) {
        *value = target->isEnabled() ? 1.0 : 0.0;
    } else if (what == QLatin1String("visible")) {
        *value = target->isVisibleTo(window()) ? 1.0 : 0.0;
    } else if (const QVariant own = target->property("testValue"); own.isValid()) {
        // (A widget that says its own number — the dynamic property `testValue`: the Render
        // window's picture area gives its zoom in percent, the window whether it is busy.)
        *value = own.toDouble(ok);
    } else if (auto* label = qobject_cast<QLabel*>(target)) {
        *value = label->text().toDouble(ok); // (a label that is a number: a count)
    } else if (auto* text = qobject_cast<QPlainTextEdit*>(target)) {
        *value = static_cast<double>(text->toPlainText().trimmed().size()); // (a text box: its length)
    } else if (auto* line = qobject_cast<QLineEdit*>(target)) {
        *value = static_cast<double>(line->text().size()); // (a one-line field: its length)
    } else if (auto* box = qobject_cast<DragNumberBox*>(target)) {
        *value = box->value();
    } else if (auto* check = qobject_cast<QCheckBox*>(target)) {
        *value = check->isChecked() ? 1.0 : 0.0;
    } else if (auto* picker = qobject_cast<MenuPickerButton*>(target)) {
        *value = picker->currentIndex();
    } else if (auto* tabs = qobject_cast<QTabWidget*>(target)) {
        *value = tabs->currentIndex(); // (a tab widget: the tab in front)
    } else if (auto* button = qobject_cast<QAbstractButton*>(target)) {
        *value = button->isChecked() ? 1.0 : 0.0;
    } else if (auto* menu = qobject_cast<QMenu*>(target)) {
        // (a menu: how many of its entries can be chosen — filled first, as opening it fills it)
        emit menu->aboutToShow();
        int choosable = 0;
        for (QAction* action : menu->actions()) {
            choosable += (action->isEnabled() && !action->isSeparator() && action->menu() == nullptr) ? 1 : 0;
        }
        *value = choosable;
    } else {
        *ok = false;
    }
}

/// The scripted test's `app`: the mode's input as it reaches the application with the viewport
/// NOT focused. The keys are the Edit menu's actions (found by their shortcut, and only if
/// enabled, as the shortcut map would); Esc, Enter, the clicks and the moves are events sent
/// to the main window, through the application's event filters like any other.
void ViewportWidget::scriptAppInput(const QString& what, const QPointF& delta, int steps) {
    QWidget* top = window();
    QWindow* handle = top ? top->windowHandle() : nullptr;
    if (!handle || !m_window) {
        return;
    }
    const auto sendKey = [handle](int key) {
        QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
        QCoreApplication::sendEvent(handle, &press);
    };
    const auto sendMouse = [this, handle](QEvent::Type type, Qt::MouseButton button, Qt::MouseButtons held) {
        QMouseEvent e(type, handle->mapFromGlobal(m_scriptCursor), m_scriptCursor, button, held, Qt::NoModifier);
        QCoreApplication::sendEvent(handle, &e);
    };
    if (what == QLatin1String("b") || what == QLatin1String("s") || what == QLatin1String("t")) {
        const QKeySequence key(what == QLatin1String("b") ? Qt::Key_B : what == QLatin1String("s") ? Qt::Key_S : Qt::Key_T);
        m_scriptCursor = m_window->mapToGlobal(QPointF(m_window->width() * 0.5, m_window->height() * 0.5));
        const QList<QAction*> actions = top->findChildren<QAction*>();
        for (QAction* action : actions) {
            if (action->shortcut() == key && action->isEnabled()) {
                action->trigger();
                break;
            }
        }
    } else if (what == QLatin1String("esc")) {
        sendKey(Qt::Key_Escape);
    } else if (what == QLatin1String("enter")) {
        sendKey(Qt::Key_Return);
    } else if (what == QLatin1String("click") || what == QLatin1String("rclick")) {
        const Qt::MouseButton button = what == QLatin1String("click") ? Qt::LeftButton : Qt::RightButton;
        sendMouse(QEvent::MouseButtonPress, button, button);
        sendMouse(QEvent::MouseButtonRelease, button, Qt::NoButton);
    } else if (what == QLatin1String("move")) {
        for (int k = 0; k < steps; ++k) {
            m_scriptCursor += delta / steps;
            sendMouse(QEvent::MouseMove, Qt::NoButton, Qt::NoButton);
        }
    } else {
        m_window->scriptUiProblem(QStringLiteral("unknown input '%1' (b | s | t | esc | enter | click | rclick | move)").arg(what), /*failure=*/true);
    }
}

} // namespace pose
