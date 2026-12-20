// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armatureiksolvepinsknee.cpp
 * @brief The solve's PIN ROWS, part three (ikPinRowsEnd) — the rows that need every pin known: the
 *        unrolling knee's ceiling, the dragged knee's letting-go foot (its place spring and its hang,
 *        one row), the elbow drag's hand hold — and the geometry of a dragged knee's HANGING FOOT:
 *        where it hangs from the knee's goal (ikKneeHangOffset) and its eased target
 *        (ikKneeHangUnder).
 *
 * Runs after the per-pin loop of ikPinRows (armatureiksolvepins.cpp has the family's map). Qt-free
 * (std + GLM).
 */

#include "armature.h"
#include "armatureiksolvestate.h"
#include "armatureiksolvetuning.h"

#include "ikrig.h"
#include "jointsolver.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <tuple>

namespace pose {

namespace {
// A/B levers read at more than one site of this TU.
const double kKneeHangW = envOr("IK_JS_KNEEHANG", kKneeAnkleHangWeight);
const bool   kKneeHangFlat = std::getenv("IK_JS_KNEE_HANG_FLAT") != nullptr;                               // the hang in the floor's plane only
} // namespace

// THE FOOT SWINGS UNDER A LIFTED KNEE. Its hang was the ankle's offset from the knee AS THE
// DRAG FOUND IT — under it for a standing leg, and BEHIND it for a kneeling one, whose shin
// lies on the floor: a knee drawn up out of a kneel took its foot up behind it, trailing at
// knee height, where a half kneel wants the shin vertical and the foot planted under the
// knee. IK_JS_KNEE_HANG_AS_FOUND restores the found offset.
// The hang SWINGS ALONG THE FLOOR, at the shin's length (2026-09-22): the target is where a
// full-length shin from the knee's goal meets the ankle's floor height — behind the knee by
// sqrt(shin^2 - height^2), in the direction the drag found the ankle, and straight under it
// once the knee is a shin's length up. The swing was a LERP between the found offset and the
// vertical one (kKneeUnderLift), two 33cm vectors 100 degrees apart whose midpoint is 21cm
// long: mid-swing the ankle's spring (1e4-1e5 through the release) asked the ankle CLOSER
// to the knee than the shin is long, and the one answer is to FOLD the knee. Every rig
// folded (the base rig's knee flexion rose 103 -> 122 degrees and recovered as its foot
// slid out flat); a half-size character's ran to its 155-degree limit with the ankle and
// toes jammed at theirs, the leg twisted 33 degrees to get the folded foot's toes level, and
// the foot flipped up over the knee (the thigh at its 85-degree abduction limit at the end,
// a gimbal-lock trap: the foot 55cm up in the half kneel). A standing leg's shin is vertical
// and its knee a shin's length up: bit-for-bit what it was. (The lerp is gone.)
/// Where a dragged knee's foot HANGS from the knee's goal (the ankle's offset from it): on the floor's geometry, under the knee once the knee is a shin's length up.
glm::vec3 Armature::ikKneeHangOffset(const IkSolveScratch& s) const {
    const IkRig& rig = s.rig;
    const int effector = s.effector;
    const int& kneeAnkle = s.kneeAnkle;
    const glm::vec3& kneeGoal = s.kneeGoal;

    const glm::vec3 found = m_jsStartPos[static_cast<std::size_t>(kneeAnkle)] - m_jsStartPos[static_cast<std::size_t>(effector)];
    if (kHangAsFound) {
        return found;
    }
    const glm::vec3& lateral = s.lateral;
    const float     lat = glm::dot(found, lateral);
    const float     len = glm::length(found);
    const glm::vec3 vertical = lateral * lat - glm::vec3(0.0f, std::sqrt(std::max(0.0f, len * len - lat * lat)), 0.0f);
    glm::vec3 along = found - lateral * lat;
    along.y = 0.0f;
    const float alongLen = glm::length(along);
    const float floorAnkle = -m_transform[3][1] + rig.floorClearance(kneeAnkle);
    const float height = kneeGoal.y - floorAnkle; // the knee's goal over where the ankle rests on the floor
    const float reach2 = len * len - lat * lat - height * height;
    if (alongLen < 1.0e-4f || reach2 <= 0.0f) {
        return vertical; // (a vertical shin, or a knee a shin's length up: the ankle hangs under it)
    }
// (... and SWINGS UNDER the knee over the last of the reach — kKneeUnderReachFrom..To of
// the shin's length: a knee at hip height in a half kneel is a centimetre short of a
// shin's length up on every rig, and on the floor's geometry alone the foot rested
// 9-14cm behind it, the toes curled against the ankle's limit. Asked under, the ankle's
// floor contact lifts the knee its last centimetre — the foot lands under the knee, the
// shin vertical, and the sole flat.)
// (The floor's reach point at the goal's OWN height — the raised one — and nothing nearer:
// mixed toward "under" by the same share that ramps the goal's raise, the target lay
// INSIDE the shin's sphere while the raise was partial, unreachable with the knee held
// at its goal, and the foot waited 15cm behind it on the floor and caught up 8cm a tick
// when the last of the raise landed: 88-113mm at a toe on a short-legged character. The
// reach point comes under the knee by itself as the goal reaches a shin's length up.)
    const float reach = std::sqrt(reach2);
    return lateral * lat + along * (reach / alongLen) - glm::vec3(0.0f, std::max(height, 0.0f), 0.0f);
}

// ... AND IS EASED at the pins' pace (2026-09-23; IK_JS_KNEE_UNDER_NO_EASE): where the knee's
// goal reaches a shin's length up the reach point sqrt(shin^2 - height^2) collapses fastest,
// and the goal's raise takes the knee its last centimetres in two ticks — the ankle's target
// jumped 5cm in one tick on a short-legged character whose foot had slid along the floor
// the whole draw, and the foot followed: 112mm at a toe. Approached at kPinEaseStep, as a
// pin target the rig moves is (a memory of the drag, like the ball's).
/// The hanging foot's TARGET: the knee's goal plus ikKneeHangOffset, eased at the pins' pace (m_jsKneeUnderEased).
glm::vec3 Armature::ikKneeHangUnder(IkSolveScratch& s) {
    const float& legScale = s.legScale;
    glm::vec3& kneeGoal = s.kneeGoal;

    const glm::vec3 under = kneeGoal + ikKneeHangOffset(s);
    if (kNoUnderEase) {
        return under;
    }
    if (!m_jsKneeUnderValid) {
        m_jsKneeUnderEased = under;
        m_jsKneeUnderValid = 1;
        return under;
    }
    const glm::vec3 gap = under - m_jsKneeUnderEased;
    const float     len = glm::length(gap);
    m_jsKneeUnderEased = len > kPinEaseStep * legScale ? m_jsKneeUnderEased + gap * (kPinEaseStep * legScale / len) : under;
    // ... AND NEVER LEADS THE ANKLE BY MORE THAN TWO EASE STEPS (2026-10-28; IK_JS_KNEE_UNDER_NO_LEAD_CAP;
    // the palm lead cap's lesson): eased from where it WAS, the target walked on while a foot held
    // BACK by the floor's rows on its toes — a lying foot still pointing down under a drawn-up knee —
    // fell 16cm behind it, and the tick the foot levelled enough to clear, the hang row (300-400/m2)
    // took it the whole way in one solve: 22 degrees of shin, 141-197mm at a toe on the two heavy
    // bodies of the sweep, 55 on the base. (Taking the reach point at the foot's clearing height
    // instead, tried first, left the foot hanging behind the knee on three rigs under the harness's
    // larger draw: a foot that never levelled never came under.) Capped, the target waits for a foot
    // that cannot follow and leads it on at the pins' pace once it can.
    static const bool kNoLeadCap = std::getenv("IK_JS_KNEE_UNDER_NO_LEAD_CAP") != nullptr; // A/B probe
    if (!kNoLeadCap && s.kneeAnkle >= 0 && static_cast<std::size_t>(s.kneeAnkle) < m_poseGlobal.size()) {
        const glm::vec3 ankleNow(m_poseGlobal[static_cast<std::size_t>(s.kneeAnkle)][3]);
        const glm::vec3 lead = m_jsKneeUnderEased - ankleNow;
        const float     leadLen = glm::length(lead);
        const float     cap = 2.0f * kPinEaseStep * legScale;
        if (leadLen > cap) {
            m_jsKneeUnderEased = ankleNow + lead * (cap / leadLen);
        }
    }
    return m_jsKneeUnderEased;
}

/// The PIN ROWS, part three: the rows that need every pin known — the unrolling knee's ceiling, the
/// letting-go foot's spring and hang, the elbow drag's hand hold, the knee's hanging foot — and the
/// pins' bookkeeping for the tick: the eased targets of pins that went away forgotten, m_jsPinsEasing
/// published (the settle waits for it), the fingertip holds no contact kept this tick dropped.
void Armature::ikPinRowsEnd(IkSolveScratch& s) {
    const std::size_t n = s.n;
    const int effector = s.effector;
    // THE KNEE LIFTS AS ITS FOOT ROLLS ONTO ITS TOES (A KNEELING FOOT LIES FLAT, 2026-09-26): a knee
    // whose lying foot is still rolling back gets a ceiling that RISES with the roll's progress
    // (kKneeUnrollLift), so the knee comes up as the toes tuck under and no faster — with or without
    // the knee's pin (its planted height was recorded in ikPinRows while it stood; 2026-10-28) — and
    // goes on rising at the pins' pace for kKneeUnrollExtra after the handover, then is dropped.
    if (m_jsKneeUnrollBaseY.size() == n && m_jsFootUnrollProgress.size() == n) {
        static const bool kCeilingWithPin = std::getenv("IK_JS_KNEE_UNROLL_CEILING_WITH_PIN") != nullptr; // A/B probe
        for (std::size_t f = 0; f < n && f < m_jsFootKnee.size() && f < m_jsFootWasFlat.size() && f < m_jsFootUnrolled.size(); ++f) {
            if (!m_jsKneeUnrollBaseValid[f] || !m_jsFootWasFlat[f] || m_jsFootKnee[f] < 0) {
                continue;
            }
            const int knee = m_jsFootKnee[f];
            if (kCeilingWithPin) {
                bool pinned = false;
                for (const IkEffector& pin : s.pins) {
                    pinned = pinned || pin.node == knee;
                }
                if (!pinned || m_jsFootUnrolled[f]) {
                    continue;
                }
            }
            float lift = kKneeUnrollLift * s.rig.sizeScale();
            if (!m_jsFootUnrolled[f]) {
                lift *= m_jsFootUnrollProgress[f];
                m_jsKneeUnrollExtra[f] = 0.0f;
            } else {
                m_jsKneeUnrollExtra[f] += kPinEaseStep * s.legScale;
                if (m_jsKneeUnrollExtra[f] > kKneeUnrollExtra * s.rig.sizeScale()) {
                    m_jsKneeUnrollBaseValid[f] = 0; // (dropped: the knee is free)
                    continue;
                }
                lift += m_jsKneeUnrollExtra[f];
            }
            s.handCeilings.emplace_back(knee, m_jsKneeUnrollBaseY[f] + lift, 1.0f);
        }
    }
    const std::vector<IkEffector>& pins = s.pins;
    const float& legScale = s.legScale;
    bool& kneeDrag = s.kneeDrag;
    int& kneeAnkle = s.kneeAnkle;
    int& effectorFoldAxis = s.effectorFoldAxis;
    int& kneeFootPin = s.kneeFootPin;
    float& plant = s.plant;
    float& kneeLift = s.kneeLift;
    bool& elbowDrag = s.elbowDrag;
    int& elbowWrist = s.elbowWrist;
    int& elbowHeldPin = s.elbowHeldPin;
    glm::vec3& elbowGoal = s.elbowGoal;
    JointSolver::Problem& problem = s.problem;
    // (The ankle height at which every joint of the dragged knee's foot clears the floor, the foot
    // shaped as it is now: A KNEELING FOOT LIES FLAT, the lying foot under a drawn-up knee.)
    const auto lyingFootHangY = [&]() {
        float y = -1.0e9f;
        if (kneeAnkle < 0 || static_cast<std::size_t>(kneeAnkle) >= n) {
            return y;
        }
        const float ankleY = m_poseGlobal[static_cast<std::size_t>(kneeAnkle)][3].y;
        std::vector<int>& foot = s.subtreeBuf; // (the scratch's buffer)
        foot.clear();
        collectSubtree(kneeAnkle, foot);
        for (const int j : foot) {
            const float jointY = m_poseGlobal[static_cast<std::size_t>(j)][3].y;
            y = std::max(y, -m_transform[3][1] + s.rig.floorClearance(j) + (ankleY - jointY));
        }
        // (... plus a CLEARANCE while the foot still points down past level, fading as it comes
        // level so the landing is a landing: hung exactly at the height that put its lowest joint AT
        // the floor, the toes dragged and the floor's rows bent them up to their limits tick by
        // tick — the hang read off the shape the rows had just bent — and they sprang back 100mm
        // at a tip when the turning foot lifted them off.)
        y += kLyingFootHangClear * s.rig.sizeScale() *
             glm::smoothstep(kLyingFootHangClearFromDeg, kLyingFootHangClearToDeg, s.lyingFootPitchExcessDeg);
        return y;
    };
    // (... EASED at the pins' pace, 2026-10-28; IK_JS_LYING_HANG_NO_EASE: read fresh every tick, the
    // height drops 7cm a tick as the foot LEVELS — the sole's hold coming in over the trail's second
    // half turns it 22 degrees a tick on a heavy body — and the hang row, 300-400/m2 on a shin with no
    // price, pulls the ankle down and forward by that much; the shin swings 15-22 degrees a tick, and
    // the levelling foot drops the target further: 158-197mm at a toe on the two heavy bodies of the
    // sweep, 55 on the base. The horizontal target was already eased (ikKneeHangUnder).)
    const float lyingHangY = [&]() {
        static const bool kNoEase = std::getenv("IK_JS_LYING_HANG_NO_EASE") != nullptr; // A/B probe
        const float fresh = lyingFootHangY();
        if (kNoEase || fresh < -1.0e8f) {
            m_jsLyingHangYValid = 0;
            return fresh;
        }
        if (!m_jsLyingHangYValid) {
            m_jsLyingHangY = fresh;
            m_jsLyingHangYValid = 1;
            return fresh;
        }
        const float step = kPinEaseStep * legScale;
        m_jsLyingHangY += glm::clamp(fresh - m_jsLyingHangY, -step, step);
        return m_jsLyingHangY;
    }();
    std::vector<char>& pinned = s.pinned;
    bool& pinsEasing = s.pinsEasing;
    std::array<std::size_t, 4>& kneeFootRows = s.kneeFootRows;
    std::size_t& kneePlaceRow = s.kneePlaceRow;
    bool& kneeHangMerged = s.kneeHangMerged;
    std::vector<char>& handTipHeld = s.handTipHeld;

    for (std::size_t i = 0; i < n; ++i) {
        if (!pinned[i]) {
            m_jsPinTargetValid[i] = 0; // a pin that went away re-seeds if it comes back
            m_jsBallTargetValid[i] = 0;
        }
    }
    m_jsPinsEasing = pinsEasing || m_jsWeightEasing || s.flatEasing; // (... or the weight shift's home still on its way: ikPostureModel; or a foot still rolling onto its top, or back)
    // (A hand whose contact is gone lets go of its fingertip hold: the next landing plants it anew.)
    for (std::size_t i = 0; i < m_jsHandTipValid.size() && i < handTipHeld.size(); ++i) {
        if (!handTipHeld[i]) {
            m_jsHandTipValid[i] = 0;
        }
    }
    // The foot below a dragged knee holds by the PLANT: its rows fall by kKneeLiftDecades as the
    // knee's target is pulled up, and are gone when it is (the leg hangs from the knee).
    if (kneeFootPin >= 0 && plant < 1.0f) {
        if (static_cast<std::size_t>(kneeFootPin) + 1 == pins.size()) {
            kneeFootRows[1] = problem.positions.size();
            kneeFootRows[3] = problem.orientations.size();
        }
        const double fade = plant <= 0.0f ? 0.0 : std::pow(10.0, -kKneeLiftDecades * static_cast<double>(1.0f - plant));
        const float trail = glm::smoothstep(kKneeLiftFull * legScale, kKneeTrailFull * legScale, kneeLift);
        const double placeFade =
            trail >= 1.0f ? 0.0
                          : std::pow(10.0, -kKneePlaceSpringDecades * static_cast<double>(1.0f - plant) -
                                               (kKneeLiftDecades - kKneePlaceSpringDecades) * static_cast<double>(trail));
        for (std::size_t i = kneeFootRows[0]; i < kneeFootRows[1]; ++i) {
            problem.positions[i].weight *= i == kneePlaceRow ? placeFade : fade;
        }
        // The ankle's place and its hang under the knee are ONE row — two springs on one joint
        // are one spring at their weighted mean, and must be given as that: every row's ask of
        // a step is bounded (5cm), so two opposed rows that are both further than that from their
        // targets ask for equal and opposite steps and the model is stationary ANYWHERE between
        // them. The trailing foot stood wherever it had been left — by the spot on the way up, by
        // the knee on the way down — and jumped 9cm when one miss came under the bound.
        if (kneePlaceRow != static_cast<std::size_t>(-1) && kneeAnkle >= 0 &&
            static_cast<std::size_t>(kneeAnkle) < m_jsStartPos.size()) {
            JointPositionTask& place = problem.positions[kneePlaceRow];
            const double spring = place.weight;
            double hang = kKneeHangW * static_cast<double>(1.0f - plant);
            const glm::dvec3 under(ikKneeHangUnder(s));
            // (The PLACE spring's spot swings with the hang, by as much as the shin the drag found
            // was NOT vertical: a kneeling foot's spot is behind the knee on the floor, and held
            // there by the spring — still strong at 20cm of lift — the foot stayed tucked under the
            // hips while the knee went up and forward, the shin folded back; and left to the
            // spring's own fade the foot first followed the found offset UP behind the rising knee,
            // folded to the knee's limit, and flipped 25cm out of that basin in a tick. A standing
            // leg's shin is vertical: its spot stays, and the foot trails off it as it always did.
            // And such a foot's hang pulls kKneeSwingHangScale times harder: it has a swing to
            // make along the floor, against the floor's rows and the tucked toes' — at the
            // standing hang's 100/m^2 it rested 12cm behind the knee.)
            if (!kHangAsFound) {
                const glm::vec3 found = m_jsStartPos[static_cast<std::size_t>(kneeAnkle)] - m_jsStartPos[static_cast<std::size_t>(effector)];
                const float     len = glm::length(found);
                const float     notVertical = len > 1.0e-4f ? 1.0f - glm::clamp(-found.y / len, 0.0f, 1.0f) : 0.0f;
                const float     swung = glm::smoothstep(0.0f, kKneeUnderLift * legScale, kneeLift);
                place.target = glm::mix(place.target, under, static_cast<double>(notVertical * swung));
                hang *= 1.0 + static_cast<double>(kKneeSwingHangScale * notVertical);
            }
            if (spring + hang > 0.0) {
                place.target = (place.target * spring + under * hang) / (spring + hang);
                if (s.lyingKneeFoot) {
                    // (A LYING FOOT UNDER A DRAWN-UP KNEE hangs CLEAR: the ankle's target is never lower
                    // than what puts the foot's lowest joint at its clearance given the foot's shape
                    // NOW — its toes trail behind and below it until the pitch reference has turned it
                    // level, and hung at the standing ankle height meanwhile it came down onto them.)
                    place.target.y = std::max(place.target.y, static_cast<double>(lyingHangY));
                }
                // THE HANG PULLS DOWN TOO (2026-09-22): the row held the ankle in the floor's plane
                // only, its height left to the floor's rows — and a foot that lifts off behind a
                // rising knee had nothing to bring it down: on a half-size character the shin
                // FOLDED up along the thigh as the knee rose (the ankle 47cm up, 30cm behind, the
                // knee at its 155-degree limit), the x/z target met as well from above as from
                // the floor. The hang's target lies on the floor while the knee is lower than a
                // shin's length, straight under it once it is not (ikKneeHangOffset), so its pull
                // down is the leg's gravity, and safe: it never asks the ankle under the floor.
                // Given at the hang's share of the merged row — none while the planted spring
                // holds (the ankle's height is the ball's, and a tucked foot's ankle stands above
                // its healed spot), all of it once the spring is gone. IK_JS_KNEE_HANG_FLAT is the A/B.
                if (!kKneeHangFlat) {
                    place.axisScale.y = hang / (spring + hang);
                }
            }
            place.weight = spring + hang;
            kneeHangMerged = true;
            if (kKneeTrace) {
                const glm::vec3 ankleNow(m_poseGlobal[static_cast<std::size_t>(kneeAnkle)][3]);
                std::fprintf(stderr, "[knee]   foot: plant %.3f spring %.3g hang %.3g place(%.3f %.3f %.3f) ankle(%.3f %.3f %.3f) under(%.3f %.3f %.3f)", plant, spring, hang,
                             place.target.x, place.target.y, place.target.z, ankleNow.x, ankleNow.y, ankleNow.z, under.x, under.y, under.z);
                std::fputc(10, stderr);
            }
        }
        // (The sole and the toes stay LEVEL through the trail, going with the spring: a foot
        // that comes off the floor flat and lands flat. Let go of with the rest, the foot rode
        // its trailing shin toes-down, the toes dug into the floor's rows, and the foot broke
        // free of them — and, coming back down, caught on them — in one tick: 10cm at the toes.)
        // (... and KEEPS A HOLD at the end of the trail (2026-09-22): faded to exactly zero with
        // the spring, the foot was free the tick the trail completed, and the ankle's posture
        // pulled it back to the kneel's tucked value — the male rig's half kneel landed flat
        // and flipped onto its heel in the next tick, toes 18cm up (a 164mm pop). A share of
        // the hold stays: 400/rad^2 on the toes, enough to keep a hanging foot level and land it
        // flat, nothing beside the floor's rows.)
        static const double kTrailLevel = envOr("IK_JS_KNEE_TRAIL_LEVEL", kKneeTrailLevelShare);
        const double level = static_cast<double>(1.0f - trail) + kTrailLevel * static_cast<double>(trail);
        for (std::size_t i = kneeFootRows[2]; i < kneeFootRows[3]; ++i) {
            problem.orientations[i].weight *= level;
            problem.orientations[i].axisWeights *= level;
        }
    }
    // A dragged elbow's hand tends to stay where it is (when nothing already holds it).
    if (elbowDrag && elbowHeldPin < 0) {
        static const double kHandHold = envOr("IK_JS_ELBOWHOLD", kElbowHandHoldWeight);
        const float     forearm = chainLength(elbowWrist, effector);
        const glm::vec3 place = m_jsStartPos[static_cast<std::size_t>(elbowWrist)];
        const float excess = std::abs(glm::length(elbowGoal - place) - forearm);
        const float bend = effectorFoldAxis >= 0
                               ? std::abs(m_ikStartEuler[static_cast<std::size_t>(effector)][effectorFoldAxis])
                               : 0.0f;
        const double weight =
            kHandHold * static_cast<double>(glm::smoothstep(kElbowHoldBendFrom, kElbowHoldBendFull, bend)) *
            static_cast<double>(1.0f - glm::smoothstep(kElbowHoldFrom * legScale, kElbowHoldGone * legScale, excess));
        if (weight > 0.0) {
            JointPositionTask stay;
            stay.bone = elbowWrist;
            stay.target = glm::dvec3(place);
            stay.weight = weight;
            problem.positions.push_back(stay);
        }
    }

    // ... and a leg that hangs from the dragged knee hangs its ankle under it (a row of its own
    // when there is no place to merge it with: a leg that was already in the air).
    if (kneeDrag && !kneeHangMerged && plant < 1.0f && kneeAnkle >= 0 &&
        static_cast<std::size_t>(kneeAnkle) < m_jsStartPos.size()) {
        JointPositionTask hang;
        hang.bone = kneeAnkle;
        hang.target = glm::dvec3(ikKneeHangUnder(s));
        if (s.lyingKneeFoot) {
            hang.target.y = std::max(hang.target.y, static_cast<double>(lyingHangY)); // (see the merged row)
        }
        hang.weight = kKneeHangW * static_cast<double>(1.0f - plant);
        hang.axisScale = kKneeHangFlat ? glm::dvec3(1.0, 0.0, 1.0) : glm::dvec3(1.0, 1.0, 1.0);
        problem.positions.push_back(hang);
    }
}

} // namespace pose
