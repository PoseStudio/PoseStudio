// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file rigroles.cpp
 * @brief The rig standard's role TABLE (see rigroles.h): the per-bone lookups — a bone's tag, the
 *        bone of a role, every bone of a role — the roles' and the sides' names in the report, and
 *        the conformance report itself.
 *
 * RigRoles is three translation units: this one; rigrolesinfer.cpp — the INFERENCE that fills the
 * table from a bind skeleton's structure (RigRoles::build, its Builder, and applyGiven for the
 * roles a file states itself); and rigrolenames.cpp — the two NAME GRAMMARS, the standard's own
 * names (standardName) and the reference generation's (canonicalTag). "Where is a bone named?" is
 * answered there, "how is a bone's role found?" in the inference, and nothing here knows either.
 * Qt-free (std + GLM).
 */

#include "rigroles.h"

#include <cstddef>
#include <sstream>
#include <string>
#include <vector>

namespace pose {

const RigRoleTag& RigRoles::tag(int bone) const {
    static const RigRoleTag kNone;
    return bone >= 0 && static_cast<std::size_t>(bone) < m_tags.size() ? m_tags[static_cast<std::size_t>(bone)] : kNone;
}

int RigRoles::find(RigRole role, RigSide side, int index, int joint) const {
    for (std::size_t i = 0; i < m_tags.size(); ++i) {
        const RigRoleTag& t = m_tags[i];
        if (t.role == role && t.side == side && (index == 0 || t.index == index) && (joint == 0 || t.joint == joint)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

std::vector<int> RigRoles::all(RigRole role) const {
    std::vector<int> out;
    for (std::size_t i = 0; i < m_tags.size(); ++i) {
        if (m_tags[i].role == role) {
            out.push_back(static_cast<int>(i));
        }
    }
    return out;
}

std::vector<int> RigRoles::all(RigRole role, RigSide side) const {
    std::vector<int> out;
    for (std::size_t i = 0; i < m_tags.size(); ++i) {
        if (m_tags[i].role == role && m_tags[i].side == side) {
            out.push_back(static_cast<int>(i));
        }
    }
    return out;
}

const char* RigRoles::roleName(RigRole role) {
    switch (role) {
    case RigRole::None: return "-";
    case RigRole::Hips: return "hips";
    case RigRole::Pelvis: return "pelvis";
    case RigRole::Spine: return "spine";
    case RigRole::Neck: return "neck";
    case RigRole::Head: return "head";
    case RigRole::Jaw: return "jaw";
    case RigRole::Eye: return "eye";
    case RigRole::Face: return "face";
    case RigRole::Pectoral: return "pectoral";
    case RigRole::Collar: return "collar";
    case RigRole::UpperArm: return "upper arm";
    case RigRole::UpperArmTwist: return "upper arm twist";
    case RigRole::Forearm: return "forearm";
    case RigRole::ForearmTwist: return "forearm twist";
    case RigRole::Hand: return "hand";
    case RigRole::Carpal: return "carpal";
    case RigRole::Finger: return "finger";
    case RigRole::Thigh: return "thigh";
    case RigRole::ThighTwist: return "thigh twist";
    case RigRole::Shin: return "shin";
    case RigRole::ShinTwist: return "shin twist";
    case RigRole::Foot: return "foot";
    case RigRole::Heel: return "heel";
    case RigRole::Metatarsal: return "metatarsal";
    case RigRole::Ball: return "ball";
    case RigRole::Toe: return "toe";
    case RigRole::Helper: return "helper";
    case RigRole::Other: return "other";
    case RigRole::Count: break;
    }
    return "?";
}

const char* RigRoles::sideName(RigSide side) {
    return side == RigSide::Left ? "L" : side == RigSide::Right ? "R" : "";
}

std::string RigRoles::report() const {
    std::ostringstream out;
    out << "[rig-roles] spine " << m_spineLinks << " link(s), neck " << m_neckLinks << " link(s)";
    const int head = find(RigRole::Head);
    out << ", head " << (head >= 0 ? m_names[static_cast<std::size_t>(head)] : std::string("(none)"));
    if (!m_missing.empty()) {
        out << "; MISSING:";
        for (const std::string& m : m_missing) {
            out << ' ' << m;
        }
    } else if (built()) {
        out << "; complete";
    }
    out << '\n';
    for (std::size_t i = 0; i < m_tags.size(); ++i) {
        const RigRoleTag& t = m_tags[i];
        if (t.role == RigRole::None) {
            continue;
        }
        out << "  " << i << ' ' << m_names[i] << " -> " << roleName(t.role);
        if (t.side != RigSide::Centre) {
            out << ' ' << sideName(t.side);
        }
        if (t.index != 0) {
            out << ' ' << static_cast<int>(t.index);
        }
        if (t.joint != 0) {
            out << " j" << static_cast<int>(t.joint);
        }
        const std::string standard = standardName(t);
        if (!standard.empty()) {
            out << "  [" << standard << ']';
        }
        out << '\n';
    }
    return out.str();
}

} // namespace pose
