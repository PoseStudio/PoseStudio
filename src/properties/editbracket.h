// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file editbracket.h
 * @brief EditBracket — the depth-counted UNDO BRACKET of a properties tab that owns a whole
 *        settings struct (the Environment tab's LightingSettings, the Cartoon tab's ToonSettings).
 *
 * Such a tab keeps the settings itself and pushes them to the viewport at every change; what goes
 * on the viewport's undo stack is ONE entry per completed gesture — a scrub, a type-in, a switch,
 * a restore button, a color pick, restore-all — holding the settings as the gesture FOUND them.
 * Every gesture is wrapped
 *
 *     bracket.begin(settings);            // the outermost begin snapshots the settings
 *     ... mutate the settings, push them to the viewport ...
 *     bracket.commit(settings, register); // the outermost commit registers the snapshot, if
 *                                         // anything changed
 *
 * and the bracket COUNTS its depth, so a composite gesture — restore-all sets every widget, and
 * each widget's own handler runs its own begin / commit — folds into the one outermost entry.
 *
 * A STATE THAT LANDS UNDER AN OPEN GESTURE and is no part of it — an undo pressed in the middle
 * of a scrub, the key light re-aimed by a panorama that finished baking while a dial was being
 * dragged — must not be taken back by that gesture's undo entry: the tab folds what the restore
 * changed into the snapshot (openSnapshot), so the entry holds the gesture's own change alone.
 *
 * (The tabs that edit through the viewport — Transform, Materials, Lights — have no bracket of
 * their own: the viewport keeps theirs, begin…Edit / end…Edit.)
 *
 * Header-only; `Settings` needs a copy and an operator!=.
 */

#ifndef EDITBRACKET_H
#define EDITBRACKET_H

#include <utility>

namespace pose {

template <class Settings>
class EditBracket {
public:
    /// Opens a gesture. The OUTERMOST begin keeps @p now as the pre-edit snapshot; a nested one
    /// only counts.
    void begin(const Settings& now) {
        if (m_depth++ == 0) {
            m_before = now;
        }
    }

    /// Closes one level. At the outermost level, when @p now differs from the snapshot,
    /// @p registerUndo is called with the snapshot (the tab hands it to the viewport's undo
    /// stack). An unbalanced commit — none open — does nothing: the depth never underflows.
    template <class Register>
    void commit(const Settings& now, Register&& registerUndo) {
        if (m_depth == 0) {
            return;
        }
        if (--m_depth == 0 && now != m_before) {
            std::forward<Register>(registerUndo)(m_before);
        }
    }

    /// Whether a gesture is open (a value that arrives while none is — a scripted `ui set` — is a
    /// whole gesture of its own to its tab).
    bool open() const { return m_depth > 0; }

    /// Forgets an open gesture without registering anything: what it was editing has been
    /// replaced under it (a color pick abandoned because an undo landed).
    void drop() { m_depth = 0; }

    /// The open gesture's pre-edit snapshot, to be corrected by the tab when the settings are
    /// replaced under the gesture by something that is no part of it (see the file comment);
    /// null while no gesture is open.
    Settings* openSnapshot() { return m_depth > 0 ? &m_before : nullptr; }

private:
    Settings m_before{}; ///< the settings as the outermost gesture found them
    int      m_depth = 0;
};

} // namespace pose

#endif // EDITBRACKET_H
