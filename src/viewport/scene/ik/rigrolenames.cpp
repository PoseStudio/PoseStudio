// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file rigrolenames.cpp
 * @brief The rig standard's two NAME GRAMMARS (see rigroles.h): THE STANDARD'S NAMES — what a
 *        figure authored to the standard calls each bone (RigRoles::standardName writes one from a
 *        tag, standardTag reads one back) — and THE REFERENCE GENERATION'S NAMES, the first naming
 *        convention the standard knew and the one the test tools speak (RigRoles::canonicalTag
 *        reads both: the standard's first).
 *
 * Nothing here infers anything: a name is turned into a tag, or a tag into a name, by its words
 * and numbers alone (the one fact of the rig canonicalTag asks is the spine's length, for the
 * reference generation's `chest`). The inference is rigrolesinfer.cpp; the table, rigroles.cpp.
 * Characters are read as ASCII (namerules.h), whatever the process locale. Qt-free (std + GLM).
 */

#include "rigroles.h"

#include "namerules.h"

#include <algorithm>
#include <cstddef>
#include <string>

namespace pose {

namespace {

/// The standard's word for a role that has one (the part of its name before the number and the
/// side), or "" for a role whose bones keep their own names.
const char* standardWord(RigRole role) {
    switch (role) {
    case RigRole::Hips: return "hips";
    case RigRole::Pelvis: return "pelvis";
    case RigRole::Spine: return "spine";
    case RigRole::Neck: return "neck";
    case RigRole::Head: return "head";
    case RigRole::Jaw: return "jaw";
    case RigRole::Eye: return "eye";
    case RigRole::Pectoral: return "pectoral";
    case RigRole::Collar: return "collar";
    case RigRole::UpperArm: return "upper_arm";
    case RigRole::UpperArmTwist: return "upper_arm_twist";
    case RigRole::Forearm: return "forearm";
    case RigRole::ForearmTwist: return "forearm_twist";
    case RigRole::Hand: return "hand";
    case RigRole::Carpal: return "carpal";
    case RigRole::Thigh: return "thigh";
    case RigRole::ThighTwist: return "thigh_twist";
    case RigRole::Shin: return "shin";
    case RigRole::ShinTwist: return "shin_twist";
    case RigRole::Foot: return "foot";
    case RigRole::Heel: return "heel";
    case RigRole::Metatarsal: return "metatarsal";
    case RigRole::Ball: return "ball";
    default: return "";
    }
}

/// The fingers' and the toes' words, by digit 1..5.
const char* const kFingerWords[6] = {"", "thumb", "index", "middle", "ring", "pinky"};
const char* const kToeWords[6] = {"", "bigtoe", "indextoe", "middletoe", "ringtoe", "pinkytoe"};

/// Which roles carry a number, and what it is.
bool numberIsIndex(RigRole role) {
    return role == RigRole::Spine || role == RigRole::Neck || role == RigRole::UpperArmTwist ||
           role == RigRole::ForearmTwist || role == RigRole::Carpal || role == RigRole::ThighTwist ||
           role == RigRole::ShinTwist || role == RigRole::Metatarsal;
}
bool isCentreRole(RigRole role) {
    return role == RigRole::Hips || role == RigRole::Pelvis || role == RigRole::Spine || role == RigRole::Neck ||
           role == RigRole::Head || role == RigRole::Jaw;
}

/// The most a number in a bone's name is read as. A digit run of any length is accepted — an
/// index is clamped to a byte anyway — but it is never ACCUMULATED past this (std::atoi on a long
/// run is undefined, and n * 10 + d overflows): 1000 and 123456789012 both read 999.
constexpr int kNameNumberMax = 999;

/// The number written by the digit run of @p text at @p p (0 for none), @p p moved past it.
int readNameNumber(const std::string& text, std::size_t& p) {
    int number = 0;
    while (p < text.size() && namerules::isAsciiDigit(text[p])) {
        number = std::min(kNameNumberMax, number * 10 + (text[p] - '0'));
        ++p;
    }
    return number;
}

/// THE STANDARD'S GRAMMAR, read back: `<word><number>_<side>` or `<word><number>` for a centre
/// role; a None tag for anything else (the reference generation's grammar is tried after it).
RigRoleTag standardTag(const std::string& name) {
    RigRoleTag tag;
    std::string body = name;
    RigSide     side = RigSide::Centre;
    if (body.size() > 2 && body[body.size() - 2] == '_' && (body.back() == 'l' || body.back() == 'r')) {
        side = body.back() == 'l' ? RigSide::Left : RigSide::Right;
        body.resize(body.size() - 2);
    }
    std::size_t end = body.size();
    while (end > 0 && namerules::isAsciiDigit(body[end - 1])) {
        --end;
    }
    if (end == 0) {
        return tag;
    }
    const std::string word = body.substr(0, end);
    std::size_t       digits = end;
    const int         number = readNameNumber(body, digits);
    for (const char c : word) {
        if (!(namerules::isAsciiLower(c) || c == '_')) {
            return tag; // (the standard's names are lowercase words)
        }
    }
    const auto make = [&](RigRole role, int index, int joint) {
        tag.role = role;
        tag.side = side;
        tag.index = static_cast<unsigned char>(std::max(0, std::min(255, index)));
        tag.joint = static_cast<unsigned char>(std::max(0, std::min(255, joint)));
        return tag;
    };
    for (int d = 1; d <= 5; ++d) {
        if (word == kFingerWords[d]) {
            return side == RigSide::Centre || number < 1 ? tag : make(RigRole::Finger, d, number);
        }
        if (word == kToeWords[d]) {
            return side == RigSide::Centre || number < 1 ? tag : make(RigRole::Toe, d, number);
        }
    }
    for (int r = 1; r < static_cast<int>(RigRole::Count); ++r) {
        const RigRole role = static_cast<RigRole>(r);
        const char*   w = standardWord(role);
        if (w[0] == '\0' || word != w) {
            continue;
        }
        if (isCentreRole(role) != (side == RigSide::Centre)) {
            return tag; // (a centre role takes no side; a side role needs one)
        }
        if (numberIsIndex(role)) {
            return number < 1 ? tag : make(role, number, 0);
        }
        return number != 0 ? tag : make(role, 0, 0);
    }
    return tag;
}

} // namespace

std::string RigRoles::standardName(const RigRoleTag& tag) {
    std::string out;
    if (tag.role == RigRole::Finger || tag.role == RigRole::Toe) {
        if (tag.index < 1 || tag.index > 5 || tag.joint < 1 || tag.side == RigSide::Centre) {
            return out;
        }
        out = (tag.role == RigRole::Finger ? kFingerWords : kToeWords)[tag.index];
        out += std::to_string(static_cast<int>(tag.joint));
    } else {
        const char* w = standardWord(tag.role);
        if (w[0] == '\0') {
            return out;
        }
        if (isCentreRole(tag.role) != (tag.side == RigSide::Centre)) {
            return out;
        }
        out = w;
        if (numberIsIndex(tag.role)) {
            if (tag.index < 1) {
                return std::string();
            }
            out += std::to_string(static_cast<int>(tag.index));
        }
    }
    if (tag.side == RigSide::Left) {
        out += "_l";
    } else if (tag.side == RigSide::Right) {
        out += "_r";
    }
    return out;
}

RigRoleTag RigRoles::canonicalTag(const std::string& canonical) const {
    RigRoleTag tag;
    if (canonical.empty()) {
        return tag;
    }
    // The standard's own names first (`upper_arm_twist1_l`, `spine3`, `index2_r`).
    tag = standardTag(canonical);
    if (tag.role != RigRole::None) {
        return tag;
    }
    // The side prefix: `l`/`r` before an uppercase letter or an underscore.
    std::string rest = canonical;
    RigSide     side = RigSide::Centre;
    if (canonical.size() >= 2 && (canonical[0] == 'l' || canonical[0] == 'r') &&
        ((canonical[1] >= 'A' && canonical[1] <= 'Z') || canonical[1] == '_')) {
        side = canonical[0] == 'l' ? RigSide::Left : RigSide::Right;
        rest = canonical.substr(canonical[1] == '_' ? 2 : 1);
    }
    // The base (letters) and the number after it (`Index3` -> 3, `SmallToe2_2` -> 2 and `_2`).
    std::string base;
    std::size_t p = 0;
    while (p < rest.size() && namerules::isAsciiLetter(rest[p])) {
        base.push_back(namerules::asciiLower(rest[p]));
        ++p;
    }
    const int number = readNameNumber(rest, p);
    int       second = 0;
    if (p < rest.size() && rest[p] == '_') {
        ++p;
        second = readNameNumber(rest, p);
    }
    const auto make = [&](RigRole role, int index = 0, int joint = 0, RigSide s = RigSide::Centre) {
        tag.role = role;
        tag.side = s;
        tag.index = static_cast<unsigned char>(std::max(0, std::min(255, index)));
        tag.joint = static_cast<unsigned char>(std::max(0, std::min(255, joint)));
        return tag;
    };
    const int links = m_spineLinks;
    if (side == RigSide::Centre) {
        if (base == "hip" || base == "hips") return make(RigRole::Hips);
        if (base == "pelvis") return make(RigRole::Pelvis);
        if (base == "abdomenlower" || (base == "abdomen" && number <= 1 && second == 0)) return make(RigRole::Spine, 1);
        if (base == "abdomenupper" || (base == "abdomen" && (number == 2 || second == 2))) return make(RigRole::Spine, 2);
        if (base == "chest" && number == 0 && second == 0) return make(RigRole::Spine, links >= 4 ? links - 1 : std::max(1, links));
        if (base == "chestlower") return make(RigRole::Spine, links >= 4 ? links - 1 : std::max(1, links));
        if ((base == "chest" && (number == 2 || second == 2)) || base == "chestupper") return make(RigRole::Spine, std::max(1, links));
        if (base == "neck" && number == 0 && second == 0) return make(RigRole::Neck, 1);
        if (base == "necklower") return make(RigRole::Neck, 1);
        if ((base == "neck" && (number == 2 || second == 2)) || base == "neckupper") return make(RigRole::Neck, 2);
        if (base == "head") return make(RigRole::Head);
        if (base == "lowerjaw") return make(RigRole::Jaw);
        return tag;
    }
    const int joint = second > 0 ? second : number;
    if (base == "collar") return make(RigRole::Collar, 0, 0, side);
    if (base == "shldr" || base == "shldrbend" || base == "upperarm") return make(RigRole::UpperArm, 0, 0, side);
    if (base == "shldrtwist" || base == "upperarmtwist") return make(RigRole::UpperArmTwist, std::max(1, number), 0, side);
    if (base == "forearm" || base == "forearmbend") return make(RigRole::Forearm, 0, 0, side);
    if (base == "wrist" || base == "forearmtwist") return make(RigRole::ForearmTwist, std::max(1, number), 0, side);
    if (base == "hand") return make(RigRole::Hand, 0, 0, side);
    if (base == "carpal") return make(RigRole::Carpal, std::max(1, number), 0, side);
    if (base == "thumb") return make(RigRole::Finger, 1, std::max(1, joint), side);
    if (base == "index") return make(RigRole::Finger, 2, std::max(1, joint), side);
    if (base == "mid") return make(RigRole::Finger, 3, std::max(1, joint), side);
    if (base == "ring") return make(RigRole::Finger, 4, std::max(1, joint), side);
    if (base == "pinky") return make(RigRole::Finger, 5, std::max(1, joint), side);
    if (base == "thigh" || base == "thighbend") return make(RigRole::Thigh, 0, 0, side);
    if (base == "thightwist") return make(RigRole::ThighTwist, std::max(1, number), 0, side);
    if (base == "shin") return make(RigRole::Shin, 0, 0, side);
    if (base == "foot") return make(RigRole::Foot, 0, 0, side);
    if (base == "metatarsals" || base == "metatarsal") return make(RigRole::Metatarsal, std::max(1, number), 0, side);
    if (base == "toe" && number == 0) return make(RigRole::Ball, 0, 0, side);
    if (base == "bigtoe") return make(RigRole::Toe, 1, std::max(1, joint), side);
    if (base == "smalltoe") return make(RigRole::Toe, number + 1, std::max(1, second), side);
    if (base == "heel") return make(RigRole::Heel, 0, 0, side);
    if (base == "pectoral") return make(RigRole::Pectoral, 0, 0, side);
    if (base == "eye") return make(RigRole::Eye, 0, 0, side);
    return tag;
}

} // namespace pose
