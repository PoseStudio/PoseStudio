// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanwindow_script_detail.h
 * @brief What the translation units of the scripted in-app test share: the log line, the bone
 *        lookup through the alias layer, the small parsers of a script's words, and the step
 *        driver's vocabulary.
 *
 * For the runner's three files — vulkanwindow_script.cpp (the step driver),
 * vulkanwindow_script_commands.cpp (the command families) and vulkanwindow_script_metrics.cpp
 * (the metrics) — and for a FEATURE's own translation unit that defines a script command or a
 * metric beside what it drives (vulkanwindow_materialfile.cpp's `savematerial` /
 * `applymaterial`): include it there for `say`, the one way a line reaches the run's log,
 * instead of typing fprintf + fflush again. See ikscript.h for the runner as a whole (and for
 * where a script's files are: IkScript::runPath, assetPath).
 */

#ifndef VULKANWINDOW_SCRIPT_DETAIL_H
#define VULKANWINDOW_SCRIPT_DETAIL_H

#include "scene/armature.h"
#include "scene/ik/bonealiases.h"

#include <QStringList>

#include <glm/glm.hpp>

#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <string>
#include <vector>

namespace pose {

/// What a command family tells the step driver (VulkanWindow::scriptStep) about a script line.
enum class ScriptFlow {
    NotMine,   ///< None of this family's commands: the next family is asked. A line NO family takes
               ///< is an unknown command, and FAILS the run.
    Next,      ///< Done: the next line runs.
    Wait,      ///< The line waits for the app — a drag's ticks, a release's settle, a shot's frame:
               ///< scriptStep returns, and the event that ends the wait calls it again.
    Malformed, ///< One of this family's commands with too few words to do anything: nothing was
               ///< done, and the run FAILS (a line that silently does nothing is a test that cannot fail).
    NoDrag,    ///< `drag` / `dragw` / `dragv` / `wheel` / `release` with no drag in flight — what follows
               ///< a `press` that began none: logged, not a failure (the press has already said so).
};

namespace scriptdetail {

/// One line of the run's log: stderr, flushed, so the runner sees it as it is written. The logs
/// of two runs are compared byte for byte — a line's text and its number formats are a baseline.
inline void say(const char* format, ...) {
    va_list args;
    va_start(args, format);
    std::vfprintf(stderr, format, args);
    va_end(args);
    std::fflush(stderr);
}

/// A script names bones the way the reference figure does; the other generations call the same
/// joints something else: the alias table the IK harness shares (scene/ik/bonealiases.h). The
/// name as given if the figure has it, else the first alternative it has, else the name.
inline std::string figureBoneName(const Armature* arm, const std::string& canonical) {
    return arm != nullptr ? aliasedBoneName(*arm, canonical) : canonical;
}
/// The index of the bone a script calls @p canonical on this figure (figureBoneName), or -1.
inline int scriptBone(const Armature* arm, const std::string& canonical) {
    return arm != nullptr ? arm->boneIndex(figureBoneName(arm, canonical)) : -1;
}
/// Every joint's world position (empty without a figure).
inline std::vector<glm::vec3> jointPositions(const Armature* arm) {
    std::vector<glm::vec3> out;
    if (arm != nullptr) {
        out.resize(arm->boneCount());
        for (std::size_t i = 0; i < out.size(); ++i) {
            out[i] = arm->boneWorldPosition(i);
        }
    }
    return out;
}

/// ONE FAMILY'S READING OF A LINE'S COMMAND. `is(name, words)` is true when the line's first
/// word is @p name and the line has at least @p words words, the command counted — and remembers
/// a line that names the command with FEWER: unclaimed() is then ScriptFlow::Malformed instead of
/// NotMine, which is what a family answers for a line none of its branches took. So a command's
/// name and the least it needs are said once, where the command is, and a short line cannot fall
/// through as "not mine".
class CommandWord {
public:
    CommandWord(const QString& cmd, const QStringList& words) : m_cmd(cmd), m_words(words.size()) {}
    bool is(const char* name, int words = 1) {
        if (m_cmd != QLatin1String(name)) {
            return false;
        }
        if (m_words < words) {
            m_short = true;
            return false;
        }
        return true;
    }
    ScriptFlow unclaimed() const { return m_short ? ScriptFlow::Malformed : ScriptFlow::NotMine; }

private:
    const QString& m_cmd;
    qsizetype      m_words;
    bool           m_short = false;
};

/// The Transform tab's dial a script names (`dial`, `modal`, `dial.<kind>`): `forward` or `bend`
/// 0, `sideways` or `side` 1, `twist` 2 — the code's names and the tab's. False for any other
/// name (it used to read as the twist).
inline bool dialByName(const QString& name, int& dial) {
    if (name == QLatin1String("forward") || name == QLatin1String("bend")) {
        dial = 0;
    } else if (name == QLatin1String("sideways") || name == QLatin1String("side")) {
        dial = 1;
    } else if (name == QLatin1String("twist")) {
        dial = 2;
    } else {
        return false;
    }
    return true;
}

/// `num(i)`: word @p i of a script line as a number — 0 where the line has no such word.
struct WordNumber {
    const QStringList& w;
    float operator()(int i) const { return i < w.size() ? w[i].toFloat() : 0.0f; }
};

/// A color channel by its letter, as the metrics name one (`mat.color.g`, `maticon.a.50.50`):
/// r 0, g 1, b 2, a 3 — and -1 for anything else (the caller says what an unknown one means).
inline int channelIndex(const QString& letter) {
    return letter == QLatin1String("r")   ? 0
           : letter == QLatin1String("g") ? 1
           : letter == QLatin1String("b") ? 2
           : letter == QLatin1String("a") ? 3
                                          : -1;
}

} // namespace scriptdetail

} // namespace pose

#endif // VULKANWINDOW_SCRIPT_DETAIL_H
