// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file envlever.h
 * @brief THE reader of an environment LEVER, once: a tuning number or a switch that a developer
 *        sets in the environment to look at another value without a rebuild (the IK_* and
 *        POSESTUDIO_* probes; CLAUDE.md lists them where each is described). Pure std, like
 *        everything in util/.
 *
 * A lever is a DEVELOPER's instrument, not a setting: nothing a user sees reads one, and each has
 * a default that is the shipped behaviour. The project keeps a rejected variant behind a lever
 * rather than deleting it (the A/B stays runnable), so there are hundreds, and three files had
 * each typed their own reader of a numeric one — with two different answers to "the variable is
 * set, but to nothing". Both rules are kept, each under its own name, because a lever's parse
 * rule is part of what a recorded experiment meant:
 *
 *   envOr(name, fallback)          set = read (std::atof): a variable set to NOTHING, or to text
 *                                  that is no number, reads 0. The IK's levers (IK_JS_*, …).
 *   envNonEmptyOr(name, fallback)  a variable set to nothing counts as NOT SET. The soft body's
 *                                  and the fold contact's levers (POSESTUDIO_BREAST_*, _FOLD_*, …).
 *   envIntOr(name, fallback)       a whole number, read with std::atoi ("3.9" is 3, "1e2" is 1).
 *   envSet(name)                   the switch: set to ANYTHING — "0" and nothing included — is on.
 *
 * READ A LEVER ONCE: into a namespace-scope `const` or a function's `static const`, never per
 * call — std::getenv walks the whole environment, and a lever that changed in the middle of a
 * run would be an experiment nobody can describe. (Most switches in the tree are still spelled
 * `std::getenv("NAME") != nullptr` at such a site; that is envSet, written out.)
 *
 * The decimal separator: std::atof follows the C numeric locale, and that is "C" (a dot)
 * whenever a lever is read — a namespace-scope constant is read before main(), under the C
 * default, and main.cpp pins LC_NUMERIC back to "C" right after Qt has installed the desktop's.
 */

#ifndef ENVLEVER_H
#define ENVLEVER_H

#include <cstdlib>

namespace pose {

/// Whether the switch @p name is set — to anything, the empty string and "0" included.
inline bool envSet(const char* name) {
    return std::getenv(name) != nullptr;
}

/// The number the lever @p name is set to, or @p fallback where the variable is not set. A
/// variable that IS set reads as std::atof reads it: nothing, or text that is no number, is 0.
template <typename T> T envOr(const char* name, T fallback) {
    const char* env = std::getenv(name);
    return env != nullptr ? static_cast<T>(std::atof(env)) : fallback;
}

/// The number the lever @p name is set to, or @p fallback where the variable is not set OR is
/// set to nothing (`NAME=`): for a lever whose 0 is a meaningful value nobody should get by
/// clearing a variable the lazy way.
inline float envNonEmptyOr(const char* name, float fallback) {
    const char* env = std::getenv(name);
    return (env != nullptr && *env != '\0') ? static_cast<float>(std::atof(env)) : fallback;
}

/// The whole number the lever @p name is set to (std::atof is not used: std::atoi stops at the
/// first character that is no digit), or @p fallback where the variable is not set.
inline int envIntOr(const char* name, int fallback) {
    const char* env = std::getenv(name);
    return env != nullptr ? std::atoi(env) : fallback;
}

} // namespace pose

#endif // ENVLEVER_H
